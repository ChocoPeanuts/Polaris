#include "Output/animation.hpp"
#include "Simulation/fin_sets.hpp"
#include <optional>
#include <QFile>
#include <QCryptographicHash>
#include <cstring>
#include <regex>
#include <limits>
#include <zlib.h>
#include <zstd.h>
#include <QFileInfo>
#include <mutex>
#include <future>
#include <map>
#include <unordered_map>
#include "Design/barrowman.hpp"
#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include <cmath>
#include <algorithm>
#include <numeric>
namespace polaris::desktop {
namespace {
template<class T>T load(const QByteArray& bytes,size_t offset){if(offset>size_t(bytes.size())||sizeof(T)>size_t(bytes.size())-offset)throw std::runtime_error("Truncated blend data");T value;std::memcpy(&value,bytes.constData()+offset,sizeof(T));return value;}
template<class T>void put(QByteArray& bytes,size_t offset,T value){if(offset>size_t(bytes.size())||sizeof(T)>size_t(bytes.size())-offset)throw std::runtime_error("Invalid blend field");std::memcpy(bytes.data()+offset,&value,sizeof(T));}
std::string string(const QByteArray& b,size_t offset=0){if(offset>=size_t(b.size()))throw std::runtime_error("Invalid blend string");auto end=b.indexOf('\0',qsizetype(offset));if(end<0)throw std::runtime_error("Unterminated blend string");return b.mid(offset,end-offset).toStdString();}
struct Field{size_t offset,size;std::string type;};
struct Layout{std::string name;size_t size;std::map<std::string,Field> fields;};
struct Block{QByteArray code,bytes;uint64_t pointer;int32_t dna;int64_t count;size_t owner=0;};
QByteArray decompressed(QByteArray bytes){
    constexpr qsizetype budget=512*1024*1024;
    if(bytes.size()>budget)throw std::invalid_argument("Blend input budget exceeded");
    if(bytes.left(7)=="BLENDER")return bytes;
    QByteArray output;std::array<char,65536> buffer{};
    if(bytes.size()>2&&uint8_t(bytes[0])==0x1f&&uint8_t(bytes[1])==0x8b){z_stream stream{};stream.next_in=reinterpret_cast<Bytef*>(bytes.data());stream.avail_in=uInt(bytes.size());if(inflateInit2(&stream,15+32)!=Z_OK)throw std::runtime_error("Gzip initialization failed");int status=Z_OK;try{while(status==Z_OK){stream.next_out=reinterpret_cast<Bytef*>(buffer.data());stream.avail_out=uInt(buffer.size());status=inflate(&stream,Z_NO_FLUSH);output.append(buffer.data(),qsizetype(buffer.size()-stream.avail_out));if(output.size()>budget)throw std::invalid_argument("Blend decompression budget exceeded");}if(status!=Z_STREAM_END||stream.avail_in)throw std::invalid_argument("Invalid compressed blend");}catch(...){inflateEnd(&stream);throw;}inflateEnd(&stream);}
    else{auto* stream=ZSTD_createDStream();if(!stream)throw std::runtime_error("Zstd allocation failure");size_t status=ZSTD_initDStream(stream);ZSTD_inBuffer input{bytes.constData(),size_t(bytes.size()),0};try{while(input.pos<input.size||status){ZSTD_outBuffer out{buffer.data(),buffer.size(),0};auto before=input.pos;status=ZSTD_decompressStream(stream,&out,&input);if(ZSTD_isError(status))throw std::invalid_argument("Invalid Zstd blend");output.append(buffer.data(),qsizetype(out.pos));if(output.size()>budget)throw std::invalid_argument("Blend decompression budget exceeded");if(input.pos==input.size&&status&&before==input.pos&&out.pos==0)throw std::invalid_argument("Truncated Zstd blend");}}catch(...){ZSTD_freeDStream(stream);throw;}ZSTD_freeDStream(stream);}
    if(output.left(7)!="BLENDER")throw std::invalid_argument("Input is not a blend document");return output;
}
class Document{
public:
    std::vector<Block> blocks;std::vector<Layout> layouts;std::map<std::pair<size_t,uint64_t>,size_t> pointers;std::map<std::string,size_t> types;
    explicit Document(const QString& path,bool trusted_template=true){QFile file(path);if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("Animation template missing");auto bytes=decompressed(file.readAll());if(trusted_template&&QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()!="1821d6f7600efc396a001eb1783fa3ca9059171a20de3b062a474085b778faf3")throw std::runtime_error("Animation template integrity failure");bool large=bytes.left(11)=="BLENDER17-0";if(trusted_template&&bytes.left(17)!="BLENDER17-01v0501")throw std::runtime_error("Unsupported animation template version");if(!large&&(bytes.size()<12||bytes[7]!='_'||bytes[8]!='v'))throw std::invalid_argument("Unsupported blend pointer size or endian");size_t header_size=large?32:24;size_t at=large?17:12,current_owner=0;bool ended=false;
        while(at<size_t(bytes.size())){if(at+header_size>size_t(bytes.size()))throw std::runtime_error("Truncated blend block");int64_t size=large?load<int64_t>(bytes,at+16):load<int32_t>(bytes,at+4),count=large?load<int64_t>(bytes,at+24):load<int32_t>(bytes,at+20);if(size<0||size>bytes.size()||at+header_size+size>size_t(bytes.size())||count<0)throw std::runtime_error("Invalid blend block size");Block b{bytes.mid(at,4),bytes.mid(at+header_size,size),load<uint64_t>(bytes,at+8),load<int32_t>(bytes,at+(large?4:16)),count};if(b.code!="DATA")current_owner=blocks.size();b.owner=current_owner;if(b.pointer){if(!pointers.emplace(std::make_pair(b.owner,b.pointer),blocks.size()).second)throw std::runtime_error("Duplicate template block pointer");}blocks.push_back(std::move(b));at+=header_size+size;if(blocks.back().code=="ENDB"){ended=true;break;}}
        if(!ended||at!=size_t(bytes.size()))throw std::runtime_error("Incomplete animation template");const QByteArray* dna=nullptr;for(const auto& b:blocks)if(b.code=="DNA1")dna=&b.bytes;if(!dna||dna->left(8)!="SDNANAME")throw std::runtime_error("Missing template DNA");
        at=8;auto strings=[&](){int32_t count=load<int32_t>(*dna,at);at+=4;if(count<0||count>100000)throw std::runtime_error("Invalid DNA table");std::vector<std::string> out;for(int i=0;i<count;++i){auto text=string(*dna,at);at+=text.size()+1;out.push_back(text);}at=(at+3)&~size_t(3);return out;};auto names=strings();if(dna->mid(at,4)!="TYPE")throw std::runtime_error("Missing DNA types");at+=4;auto names_type=strings();if(dna->mid(at,4)!="TLEN")throw std::runtime_error("Missing DNA lengths");at+=4;std::vector<uint16_t> sizes;for(size_t i=0;i<names_type.size();++i){sizes.push_back(load<uint16_t>(*dna,at));at+=2;}at=(at+3)&~size_t(3);if(dna->mid(at,4)!="STRC")throw std::runtime_error("Missing DNA structures");at+=4;int32_t count=load<int32_t>(*dna,at);at+=4;if(count<0||count>10000)throw std::runtime_error("Invalid DNA structure count");
        for(int i=0;i<count;++i){auto type=load<uint16_t>(*dna,at),fields=load<uint16_t>(*dna,at+2);at+=4;Layout layout{names_type.at(type),sizes.at(type),{}};size_t offset=0;for(int j=0;j<fields;++j){auto t=load<uint16_t>(*dna,at),n=load<uint16_t>(*dna,at+2);at+=4;auto declaration=names.at(n);size_t size=declaration.find('*')!=std::string::npos?8:sizes.at(t);std::regex dimensions("\\[([0-9]+)\\]");for(auto k=std::sregex_iterator(declaration.begin(),declaration.end(),dimensions);k!=std::sregex_iterator();++k)size*=std::stoul((*k)[1]);layout.fields.emplace(declaration,Field{offset,size,names_type.at(t)});offset+=size;}if(offset!=layout.size)throw std::runtime_error("Unrecognized DNA layout padding");types.emplace(layout.name,layouts.size());layouts.push_back(std::move(layout));}
    }
    const Layout& layout(const std::string& type)const{auto found=types.find(type);if(found==types.end())throw std::invalid_argument("Missing blend type: "+type);return layouts.at(found->second);}
    std::string type(const Block& b)const{return b.dna>=0&&size_t(b.dna)<layouts.size()?layouts[b.dna].name:std::string{};}
    size_t offset(const std::string& type,const std::string& field)const{auto& fields=layout(type).fields;auto found=fields.find(field);if(found==fields.end())throw std::invalid_argument("Missing blend field: "+type+"."+field);return found->second.offset;}
    template<class T>T get(const Block& b,const std::string& field)const{return load<T>(b.bytes,offset(type(b),field));}
    template<class T>void set(Block& b,const std::string& field,T value)const{put(b.bytes,offset(type(b),field),value);}
    Block& block(const Block& context,uint64_t ptr){auto found=pointers.find({context.owner,ptr});if(found!=pointers.end())return blocks.at(found->second);for(auto& b:blocks)if(b.pointer==ptr&&b.code!="DATA")return b;throw std::runtime_error("Missing referenced blend block");}
    std::string str(const Block& b,const std::string& field)const{return string(b.bytes,offset(type(b),field));}
    void write(const QString& path)const{qsizetype size=17;for(const auto& b:blocks){if(b.bytes.size()>512*1024*1024-size-32)throw std::runtime_error("Animation output budget exceeded");size+=32+b.bytes.size();}QByteArray bytes;bytes.reserve(size);bytes.append("BLENDER17-01v0501");for(const auto& b:blocks){QByteArray header(32,0);std::memcpy(header.data(),b.code.constData(),4);put(header,4,b.dna);put(header,8,b.pointer);put(header,16,int64_t(b.bytes.size()));put(header,24,b.count);bytes.append(header);bytes.append(b.bytes);}save_output_bytes(path,bytes);}
};
// position: the tail centre (the CG for Soft). cg: the body-fixed point at the dry CG, which is the Blender object
// origin of the vehicle (shift_to_initial_cg), the flight path and the camera target.
struct Frame{double number;Vec3 position;Quat rotation;double time;Vec3 cg{};};
Block& attribute_data(Document& doc,const Block& mesh,const std::string& wanted){
    auto offset=doc.offset("Mesh","attribute_storage");auto pointer=load<uint64_t>(mesh.bytes,offset+doc.offset("AttributeStorage","*dna_attributes"));auto& attributes=doc.block(mesh,pointer);auto stride=doc.layout("Attribute").size;
    for(int64_t i=0;i<attributes.count;++i){size_t at=size_t(i)*stride;auto name=string(doc.block(attributes,load<uint64_t>(attributes.bytes,at+doc.offset("Attribute","*name"))).bytes);if(name==wanted){auto& array=doc.block(attributes,load<uint64_t>(attributes.bytes,at+doc.offset("Attribute","*data")));return doc.block(array,doc.get<uint64_t>(array,"*data"));}}
    throw std::invalid_argument("Blend mesh attribute missing: "+wanted);
}
void replace_mesh(Document& doc,Block& mesh,const ModelMesh& geometry){
    if(geometry.vertices.empty()||geometry.faces.empty()||geometry.vertices.size()>10000000)throw std::invalid_argument("Invalid blend model geometry");
    // Edges are numbered in first-appearance order; a hash map keyed by the packed vertex pair keeps that order.
    size_t corners=0;for(const auto& face:geometry.faces)corners+=face.size();
    std::unordered_map<uint64_t,int32_t> edge_map;edge_map.reserve(corners);std::vector<std::array<int32_t,2>> edges;edges.reserve(corners/2+1);std::vector<int32_t> corner_vertices,corner_edges,offsets{0};corner_vertices.reserve(corners);corner_edges.reserve(corners);offsets.reserve(geometry.faces.size()+1);
    for(const auto& face:geometry.faces){if(face.size()<3)throw std::invalid_argument("Degenerate model face");for(size_t i=0;i<face.size();++i){auto a=face[i],b=face[(i+1)%face.size()];if(a>=geometry.vertices.size()||b>=geometry.vertices.size())throw std::invalid_argument("Invalid model vertex reference");auto edge=std::minmax(a,b);auto [found,inserted]=edge_map.try_emplace((uint64_t(edge.first)<<32)|edge.second,int32_t(edges.size()));if(inserted)edges.push_back({int32_t(edge.first),int32_t(edge.second)});corner_vertices.push_back(int32_t(a));corner_edges.push_back(found->second);}offsets.push_back(int32_t(corner_vertices.size()));}
    doc.set(mesh,"totvert",int32_t(geometry.vertices.size()));doc.set(mesh,"totedge",int32_t(edges.size()));doc.set(mesh,"totpoly",int32_t(geometry.faces.size()));doc.set(mesh,"totloop",int32_t(corner_vertices.size()));
    auto& poly_offsets=doc.block(mesh,doc.get<uint64_t>(mesh,"*poly_offset_indices"));poly_offsets.bytes=QByteArray(reinterpret_cast<const char*>(offsets.data()),qsizetype(offsets.size()*4));poly_offsets.count=int64_t(offsets.size());
    auto storage=doc.offset("Mesh","attribute_storage");auto& attributes=doc.block(mesh,load<uint64_t>(mesh.bytes,storage+doc.offset("AttributeStorage","*dna_attributes")));auto stride=doc.layout("Attribute").size;
    int material_slots=doc.get<int16_t>(mesh,"totcol");std::array<int,4> slot_map={0,0,0,0};if(material_slots){auto& slots=doc.block(mesh,doc.get<uint64_t>(mesh,"**mat"));for(int i=0;i<material_slots;++i){auto& material=doc.block(mesh,load<uint64_t>(slots.bytes,size_t(i)*8));auto name=string(material.bytes,doc.offset("ID","name[258]"));if(name=="MAPolaris Rocket Body")slot_map[0]=slot_map[2]=i;else if(name=="MAPolaris Rocket Nose")slot_map[1]=i;else if(name=="MAPolaris Rocket Fins")slot_map[3]=i;}}
    for(int64_t i=0;i<attributes.count;++i){size_t at=size_t(i)*stride;auto name=string(doc.block(attributes,load<uint64_t>(attributes.bytes,at+doc.offset("Attribute","*name"))).bytes);auto& array=doc.block(attributes,load<uint64_t>(attributes.bytes,at+doc.offset("Attribute","*data")));auto& data=doc.block(array,doc.get<uint64_t>(array,"*data"));int8_t domain=load<int8_t>(attributes.bytes,at+doc.offset("Attribute","domain"));size_t count=domain==0?geometry.vertices.size():domain==1?edges.size():domain==2?geometry.faces.size():domain==3?corner_vertices.size():0;if(!count)throw std::invalid_argument("Unsupported template mesh attribute domain");bool single=doc.type(array)=="AttributeSingle";int64_t previous=single?1:doc.get<int64_t>(array,"size");size_t element=single?size_t(data.bytes.size()):previous>0?size_t(data.bytes.size())/size_t(previous):0;if(single){auto pointer=data.pointer;array.dna=int32_t(doc.types.at("AttributeArray"));array.bytes=QByteArray(qsizetype(doc.layout("AttributeArray").size),0);array.count=1;doc.set(array,"*data",pointer);put(attributes.bytes,at+doc.offset("Attribute","storage_type"),int8_t(0));}if(!element)throw std::runtime_error("Invalid template mesh attribute element");data.bytes=QByteArray(qsizetype(count*element),0);data.count=int64_t(count);doc.set(array,"size",int64_t(count));doc.set(array,"is_single",int8_t(0));
        if(name=="position"){if(element!=12)throw std::runtime_error("Invalid position element");for(size_t j=0;j<count;++j)for(size_t k=0;k<3;++k)put(data.bytes,j*12+k*4,float(geometry.vertices[j][k]));}
        else if(name==".edge_verts"){if(element!=8)throw std::runtime_error("Invalid edge element");std::memcpy(data.bytes.data(),edges.data(),edges.size()*8);}
        else if(name==".corner_vert"||name==".corner_edge"){if(element!=4)throw std::runtime_error("Invalid corner element");auto& values=name==".corner_vert"?corner_vertices:corner_edges;std::memcpy(data.bytes.data(),values.data(),values.size()*4);}
        else if(name=="material_index"&&element==4)for(size_t j=0;j<count;++j)put(data.bytes,j*4,int32_t(j<geometry.materials.size()?slot_map[size_t(std::clamp(geometry.materials[j],0,3))]:0));
    }
}
ModelMesh read_modern_blend(const QString& path){
    Document doc(path,false);ModelMesh output;std::map<size_t,std::array<double,16>> matrices;
    auto object_matrix=[&](auto&& self,const Block& object,int depth)->std::array<double,16>{if(depth>32)throw std::invalid_argument("Blend object hierarchy exceeds depth budget");auto found=matrices.find(object.owner);if(found!=matrices.end())return found->second;auto fields=doc.layout("Object").fields;auto multiply=[](const auto& a,const auto& b){std::array<double,16> result{};for(int r=0;r<4;++r)for(int c=0;c<4;++c)for(int k=0;k<4;++k)result[r*4+c]+=a[r*4+k]*b[k*4+c];return result;};Vec3 location{},scales{},angles{};for(size_t i=0;i<3;++i){location[i]=load<float>(object.bytes,doc.offset("Object","loc[3]")+i*4);scales[i]=load<float>(object.bytes,doc.offset("Object","size[3]")+i*4);angles[i]=load<float>(object.bytes,doc.offset("Object","rot[3]")+i*4);if(fields.count("dloc[3]"))location[i]+=load<float>(object.bytes,doc.offset("Object","dloc[3]")+i*4);if(fields.count("dscale[3]"))scales[i]*=load<float>(object.bytes,doc.offset("Object","dscale[3]")+i*4);}
        int mode=doc.get<int16_t>(object,"rotmode");Mat3 rotation;
        if(mode==0){Quat q;auto at=doc.offset("Object","quat[4]");q={load<float>(object.bytes,at+4),load<float>(object.bytes,at+8),load<float>(object.bytes,at+12),load<float>(object.bytes,at)};rotation=transpose(ned_to_body(normalize(q)));}
        else if(mode>=1&&mode<=6){const std::array<std::string,6> orders={"XYZ","XZY","YXZ","YZX","ZXY","ZYX"};rotation={1,0,0,0,1,0,0,0,1};for(char axis:orders[size_t(mode-1)]){size_t i=size_t(axis-'X');double c=std::cos(angles[i]),s=std::sin(angles[i]);Mat3 part=axis=='X'?Mat3{1,0,0,0,c,-s,0,s,c}:axis=='Y'?Mat3{c,0,s,0,1,0,-s,0,c}:Mat3{c,-s,0,s,c,0,0,0,1};rotation=mul(part,rotation);}}
        else if(mode==-1){auto at=doc.offset("Object","rotAxis[3]");Vec3 axis={load<float>(object.bytes,at),load<float>(object.bytes,at+4),load<float>(object.bytes,at+8)};double angle=doc.get<float>(object,"rotAngle"),length=norm(axis);if(length<=1e-12&&angle!=0)throw std::invalid_argument("Invalid blend axis-angle rotation");if(length)axis=scale(axis,1/length);double c=std::cos(angle),s=std::sin(angle),d=1-c,x=axis[0],y=axis[1],z=axis[2];rotation={c+x*x*d,x*y*d-z*s,x*z*d+y*s,y*x*d+z*s,c+y*y*d,y*z*d-x*s,z*x*d-y*s,z*y*d+x*s,c+z*z*d};}
        else throw std::invalid_argument("Unsupported blend rotation mode");
        std::array<double,16> transform{};for(size_t r=0;r<3;++r){for(size_t c=0;c<3;++c)transform[r*4+c]=rotation[r*3+c]*scales[c];transform[r*4+3]=location[r];}transform[15]=1;auto parent=doc.get<uint64_t>(object,"*parent");if(parent){auto& parent_object=doc.block(object,parent);std::array<double,16> inverse{};auto at=doc.offset("Object","parentinv[4][4]");for(size_t r=0;r<4;++r)for(size_t c=0;c<4;++c)inverse[r*4+c]=load<float>(object.bytes,at+(c*4+r)*4);transform=multiply(multiply(self(self,parent_object,depth+1),inverse),transform);}matrices[object.owner]=transform;return transform;};
    for(const auto& object:doc.blocks)if(doc.type(object)=="Object"&&doc.get<int16_t>(object,"type")==1){auto& mesh=doc.block(object,doc.get<uint64_t>(object,"*data"));if(!doc.layout("Mesh").fields.count("attribute_storage"))throw std::invalid_argument("Blend mesh uses an unsupported attribute storage layout");auto& positions=attribute_data(doc,mesh,"position");auto& corners=attribute_data(doc,mesh,".corner_vert");auto& offsets=doc.block(mesh,doc.get<uint64_t>(mesh,"*poly_offset_indices"));auto count=doc.get<int32_t>(mesh,"totvert"),faces=doc.get<int32_t>(mesh,"totpoly");if(count<0||faces<0||count>10000000||faces>10000000)throw std::invalid_argument("Invalid blend mesh size");uint32_t base=uint32_t(output.vertices.size());auto matrix=object_matrix(object_matrix,object,0);for(int32_t i=0;i<count;++i){Vec3 p={load<float>(positions.bytes,i*12),load<float>(positions.bytes,i*12+4),load<float>(positions.bytes,i*12+8)},transformed{};for(size_t r=0;r<3;++r){transformed[r]=matrix[r*4+3];for(size_t c=0;c<3;++c)transformed[r]+=matrix[r*4+c]*p[c];}output.vertices.push_back(transformed);}for(int32_t i=0;i<faces;++i){auto begin=load<int32_t>(offsets.bytes,i*4),end=load<int32_t>(offsets.bytes,(i+1)*4);if(begin<0||end<begin||end>corners.bytes.size()/4)throw std::invalid_argument("Invalid blend face offsets");std::vector<uint32_t> face;for(int32_t j=begin;j<end;++j){auto index=load<int32_t>(corners.bytes,j*4);if(index<0||index>=count)throw std::invalid_argument("Invalid blend corner");face.push_back(base+uint32_t(index));}if(face.size()>=3){output.faces.push_back(face);output.materials.push_back(0);}}}
    if(output.faces.empty())throw std::invalid_argument("Blend has no supported mesh geometry");return output;
}
// Blender Z is the absolute height (0 m reference): the launch altitude, the height of the lower lug at rest, plus the
// launch-relative up position. The ground camera position is entered relative to the launch point, so it shifts too.
double site_height(const OutputContext& ctx){return settings_schema().numeric_value("launch.altitude",ctx.state.at("launch.altitude"));}
std::pair<Vec3,Quat> flight_pose(const OutputContext& ctx,const EvaluationRow& row){// East, north, height of the CG and the attitude quaternion.
    const auto& p=POLARIS_QUANTITY("position_ned");const auto& q=POLARIS_QUANTITY("quaternion");auto at=[&](size_t i){return row.sample.at(i);};
    return {{at(p.offset+1),at(p.offset),site_height(ctx)-at(p.offset+2)},{at(q.offset),at(q.offset+1),at(q.offset+2),at(q.offset+3)}};
}
Quat rotation(const Quat& q){const Mat3 enu={0,1,0,1,0,0,0,0,-1};auto matrix=mul(enu,transpose(ned_to_body(q)));auto result=body_to_quaternion(transpose(matrix));return {result[3],result[0],result[1],result[2]};}
std::vector<Frame> frames(const OutputContext& ctx,int fps,const std::string& scope){auto [begin,end]=ctx.range(scope);if(end<=begin)throw std::invalid_argument("Animation requires a nonempty trajectory");size_t count=size_t(std::ceil((end-begin)*fps));if(count>2000000)throw std::invalid_argument("Animation frame budget exceeded");State times;times.reserve(count+1);for(size_t i=0;i<count;++i)times.push_back(begin+double(i)/fps);times.push_back(end);std::vector<Frame> result;Vec3 cg0{};for(double t:times){if(ctx.config.cancel&&ctx.config.cancel())throw Cancelled();const auto& row=ctx.cached_evaluation(scope,t,0,Coordinates|Orientation|(scope=="soft"?MassEngine|Forces:MassEngine));if(row.status!=Valid)throw NumericalError("Animation trajectory query failed: "+row.error);auto [pos,raw]=flight_pose(ctx,row);auto rot=rotation(raw);/* The camera target is the body-fixed point at the dry CG: it does not move along the body as the CG shifts. */const auto& cgd=POLARIS_QUANTITY("cg_body");Vec3 cgv={row.sample.at(cgd.offset),row.sample.at(cgd.offset+1),row.sample.at(cgd.offset+2)};if(result.empty())cg0=Vec3{0,0,ctx.config.flight->mass->dry_cg};auto shift=mul(transpose(ned_to_body(raw)),sub(cg0,cgv));Vec3 cg=add(pos,Vec3{shift[1],shift[0],-shift[2]});
        // Model origins are the tail centre: Hard places the origin at the tail, as PayloadHard and Soft do; Soft keeps the CG here for recovery_objects.
        if(scope=="hard"){auto c=ned_to_body(raw);pos=add(pos,scale(Vec3{c[7],c[6],-c[8]},-row.sample.at(POLARIS_QUANTITY("cg_tail").offset)));}if(!result.empty()){double dot=0;for(size_t j=0;j<4;++j)dot+=rot[j]*result.back().rotation[j];if(dot<0)for(auto& x:rot)x=-x;}for(double x:pos)if(!std::isfinite(x))throw NumericalError("Nonfinite animation position");result.push_back({1+(t-begin)*fps,pos,rot,t,cg});}return result;}
}
namespace {
struct Pose{Vec3 position{},size={1,1,1};Quat rotation={1,0,0,0};};
void reindex(Document& doc){doc.pointers.clear();size_t owner=0;for(size_t i=0;i<doc.blocks.size();++i){auto& b=doc.blocks[i];if(b.code!="DATA")owner=i;b.owner=owner;if(b.pointer&&!doc.pointers.emplace(std::make_pair(owner,b.pointer),i).second)throw std::runtime_error("Duplicate animation pointer");}}
// New Blender pointers only need to be unique within one file. Each write_blend restarts this thread's sequence, so a
// file's bytes do not depend on other animation files or on earlier runs, and animation files can be written in parallel.
constexpr uint64_t first_pointer=0x7123450000000000ULL;
thread_local uint64_t next_pointer=first_pointer;
uint64_t new_pointer(){auto p=next_pointer;next_pointer+=16;return p;}
void text_field(const Document& doc,Block& b,const std::string& type,const std::string& field,const std::string& value,size_t base=0){auto f=doc.layout(type).fields.at(field);if(value.size()>=f.size)throw std::runtime_error("Animation name too long");std::memset(b.bytes.data()+base+f.offset,0,f.size);std::memcpy(b.bytes.data()+base+f.offset,value.data(),value.size());}
size_t named_id(const Document& doc,const std::string& type,const std::string& name){for(size_t i=0;i<doc.blocks.size();++i)if(doc.type(doc.blocks[i])==type&&string(doc.blocks[i].bytes,doc.offset("ID","name[258]"))==name)return i;throw std::runtime_error("Animation ID missing: "+name);}
void insert_blocks(Document& doc,const std::vector<Block>& added){auto end=std::find_if(doc.blocks.begin(),doc.blocks.end(),[](const Block& b){return b.code=="DNA1";});doc.blocks.insert(end,added.begin(),added.end());reindex(doc);}
// One prototype record per sample; fill(record offset, index) writes the sample's own fields.
template<class Fill>void resize_records(const Document& doc,QByteArray& bytes,const char* type,size_t count,Fill fill){
    auto stride=doc.layout(type).size;auto prototype=bytes.left(stride);bytes.resize(qsizetype(stride*count));for(size_t i=0;i<count;++i){std::memcpy(bytes.data()+i*stride,prototype.constData(),stride);fill(i*stride,i);}}
// Linear keyframes of one channel: value(i) at frames[i].
template<class Value>void set_keys(Document& doc,Block& curve,Block& keys,const std::vector<Frame>& frames,Value value){
    const auto interpolation=doc.offset("BezTriple","ipo");resize_records(doc,keys.bytes,"BezTriple",frames.size(),[&](size_t at,size_t i){const float number=float(frames[i].number),y=float(value(i));for(size_t handle=0;handle<3;++handle){put(keys.bytes,at+handle*12,number);put(keys.bytes,at+handle*12+4,y);}put<int8_t>(keys.bytes,at+interpolation,1);});
    keys.count=int64_t(frames.size());doc.set(curve,"totvert",int32_t(frames.size()));}
// Curve points through the given positions.
template<class Point>void set_points(Document& doc,Block& spline,size_t count,Point point){
    auto& points=doc.block(spline,doc.get<uint64_t>(spline,"*bp"));const auto position=doc.offset("BPoint","vec[4]");
    resize_records(doc,points.bytes,"BPoint",count,[&](size_t at,size_t i){const Vec3& p=point(i);for(size_t j=0;j<3;++j)put(points.bytes,at+position+j*4,float(p[j]));put(points.bytes,at+position+12,1.f);});points.count=int64_t(count);doc.set(spline,"pntsu",int32_t(count));}
// "Track To" constraint of a camera object towards `target`: the blocks to add after the object.
std::vector<Block> track_constraint(const Document& doc,Block& camera,uint64_t target,const char* name){
    auto block=[&](const char* type){return Block{"DATA",QByteArray(qsizetype(doc.layout(type).size),0),new_pointer(),int32_t(doc.types.at(type)),1};};
    auto tracking=block("bTrackToConstraint");doc.set(tracking,"*tar",target);doc.set(tracking,"reserved1",int32_t(5));doc.set(tracking,"reserved2",int32_t(1));
    auto constraint=block("bConstraint");doc.set(constraint,"*data",tracking.pointer);doc.set(constraint,"type",int16_t(2));doc.set(constraint,"enforce",1.f);text_field(doc,constraint,"bConstraint","name[64]",name);
    auto at=doc.offset("Object","constraints");put(camera.bytes,at,constraint.pointer);put(camera.bytes,at+8,constraint.pointer);return {constraint,tracking};
}
// Copy complete Blender ID owners; remap declared pointers and pointer arrays,
// never interpret vertex coordinates or other numeric arrays as addresses.
std::vector<Block> clone_assembly(const Document& doc,const std::vector<size_t>& roots){
    std::vector<Block> copy;std::map<std::pair<size_t,uint64_t>,uint64_t> local;std::map<uint64_t,uint64_t> ids;
    for(auto root:roots){size_t end=root+1;while(end<doc.blocks.size()&&doc.blocks[end].code=="DATA")++end;for(size_t i=root;i<end;++i){auto b=doc.blocks[i];auto p=new_pointer();local[{b.owner,b.pointer}]=p;if(i==root)ids[b.pointer]=p;b.pointer=p;copy.push_back(std::move(b));}}
    std::set<std::pair<size_t,uint64_t>> arrays;
    auto visit=[&](auto&& self,const Layout& layout,QByteArray& bytes,size_t base,size_t owner,bool collect)->void{for(const auto& [name,f]:layout.fields){if(name.find('*')!=std::string::npos){for(size_t at=base+f.offset;at<base+f.offset+f.size;at+=8){auto p=load<uint64_t>(bytes,at);if(collect){if(name.find("**")!=std::string::npos&&p)arrays.insert({owner,p});}else{auto it=local.find({owner,p});auto id=ids.find(p);if(it!=local.end())put(bytes,at,it->second);else if(id!=ids.end())put(bytes,at,id->second);}}}else if(doc.types.count(f.type)){const auto& nested=doc.layout(f.type);for(size_t at=base+f.offset;at<base+f.offset+f.size;at+=nested.size)self(self,nested,bytes,at,owner,collect);}}};
    for(auto& b:copy)if(doc.type(b)!="raw_data")for(int64_t i=0;i<b.count;++i)visit(visit,doc.layouts.at(b.dna),b.bytes,size_t(i)*doc.layouts.at(b.dna).size,b.owner,true);
    for(auto& b:copy){if(doc.type(b)=="raw_data"){auto original=std::find_if(local.begin(),local.end(),[&](const auto& x){return x.second==b.pointer;});if(original!=local.end()&&arrays.count(original->first))for(size_t at=0;at+8<=size_t(b.bytes.size());at+=8){auto p=load<uint64_t>(b.bytes,at);auto it=local.find({b.owner,p});auto id=ids.find(p);if(it!=local.end())put(b.bytes,at,it->second);else if(id!=ids.end())put(b.bytes,at,id->second);}}else for(int64_t i=0;i<b.count;++i)visit(visit,doc.layouts.at(b.dna),b.bytes,size_t(i)*doc.layouts.at(b.dna).size,b.owner,false);}
    return copy;
}
void append_objects(Document& doc,const std::vector<uint64_t>& objects){
    size_t collection=named_id(doc,"Collection","GRPolaris Flight");auto list=doc.offset("Collection","gobject");uint64_t previous=load<uint64_t>(doc.blocks[collection].bytes,list+8);std::vector<Block> links;
    for(auto object:objects){Block link{"DATA",QByteArray(qsizetype(doc.layout("CollectionObject").size),0),new_pointer(),int32_t(doc.types.at("CollectionObject")),1};doc.set(link,"*ob",object);doc.set(link,"*prev",previous);if(links.empty()){auto& tail=doc.block(doc.blocks[collection],previous);doc.set(tail,"*next",link.pointer);}else doc.set(links.back(),"*next",link.pointer);previous=link.pointer;links.push_back(std::move(link));}
    put(doc.blocks[collection].bytes,list+8,previous);size_t end=collection+1;while(end<doc.blocks.size()&&doc.blocks[end].code=="DATA")++end;doc.blocks.insert(doc.blocks.begin()+end,links.begin(),links.end());reindex(doc);
}
// Removes unused template IDs (an object together with its data ID), unlinking them from collections, view layers
// and every declared reference. The template overview camera is kept: it is the view camera of the template's 3D
// views, and Blender fails on load without it.
void remove_template_ids(Document& doc,const std::vector<std::pair<std::string,std::string>>& names){
    std::set<size_t> owners,removed;std::set<uint64_t> ids,objectPointers;
    for(const auto& [type,name]:names){auto id=named_id(doc,type,name);owners.insert(id);ids.insert(doc.blocks[id].pointer);
        if(type=="Object"){objectPointers.insert(doc.blocks[id].pointer);if(auto data=doc.get<uint64_t>(doc.blocks[id],"*data")){auto owner=doc.block(doc.blocks[id],data).owner;owners.insert(owner);ids.insert(doc.blocks[owner].pointer);}}}
    std::map<std::pair<size_t,uint64_t>,std::pair<uint64_t,uint64_t>> links;
    for(size_t i=0;i<doc.blocks.size();++i){auto& b=doc.blocks[i];auto type=doc.type(b);if(owners.count(b.owner))removed.insert(i);
        if((type=="CollectionObject"&&objectPointers.count(doc.get<uint64_t>(b,"*ob")))||(type=="Base"&&objectPointers.count(doc.get<uint64_t>(b,"*object")))){
            links[{b.owner,b.pointer}]={doc.get<uint64_t>(b,"*prev"),doc.get<uint64_t>(b,"*next")};removed.insert(i);
        }
    }
    // Unlink list nodes and clear declared references before erasing their owned data.
    std::set<std::pair<size_t,uint64_t>> arrays;
    auto remap=[&](size_t owner,uint64_t pointer,const std::string& name){auto link=links.find({owner,pointer});if(link!=links.end())return name=="*next"||name=="*first"?link->second.second:name=="*prev"||name=="*last"?link->second.first:uint64_t(0);return ids.count(pointer)?uint64_t(0):pointer;};
    auto visit=[&](auto&& self,const Layout& layout,QByteArray& bytes,size_t base,size_t owner)->void{for(const auto& [name,f]:layout.fields){
        if(name.find('*')!=std::string::npos)for(size_t at=base+f.offset;at<base+f.offset+f.size;at+=8){auto p=load<uint64_t>(bytes,at);if(name.find("**")!=std::string::npos&&p)arrays.insert({owner,p});put(bytes,at,remap(owner,p,name));}
        else if(doc.types.count(f.type)){const auto& nested=doc.layout(f.type);for(size_t at=base+f.offset;at<base+f.offset+f.size;at+=nested.size)self(self,nested,bytes,at,owner);}
    }};
    for(size_t i=0;i<doc.blocks.size();++i)if(!removed.count(i)){auto& b=doc.blocks[i];if(doc.type(b)!="raw_data"&&b.dna>=0&&size_t(b.dna)<doc.layouts.size())for(int64_t j=0;j<b.count;++j)visit(visit,doc.layouts.at(b.dna),b.bytes,size_t(j)*doc.layouts.at(b.dna).size,b.owner);}
    for(const auto& [owner,pointer]:arrays){auto& b=doc.block(doc.blocks.at(owner),pointer);for(size_t at=0;at+8<=size_t(b.bytes.size());at+=8)put(b.bytes,at,remap(owner,load<uint64_t>(b.bytes,at),""));}
    std::vector<Block> kept;kept.reserve(doc.blocks.size()-removed.size());for(size_t i=0;i<doc.blocks.size();++i)if(!removed.count(i))kept.push_back(std::move(doc.blocks[i]));doc.blocks=std::move(kept);reindex(doc);
}
// The template's custom properties are not part of the output (several described the template, not the run):
// detach every ID's property group and drop the property blocks and their value payloads.
void strip_custom_properties(Document& doc){
    // Only the groups hung from an ID's custom properties are removed; other structs (UI, tool settings) keep theirs.
    std::set<std::pair<size_t,uint64_t>> removed_pointers;
    const size_t data=doc.offset("IDProperty","data");
    auto collect=[&](auto&& self,size_t owner,uint64_t pointer,int depth)->void{
        if(!pointer||depth>64||!removed_pointers.insert({owner,pointer}).second)return;auto& property=doc.block(doc.blocks[owner],pointer);
        if(auto payload=load<uint64_t>(property.bytes,data+doc.offset("IDPropertyData","*pointer")))removed_pointers.insert({owner,payload});
        if(doc.get<int8_t>(property,"type")==6)for(auto child=load<uint64_t>(property.bytes,data+doc.offset("IDPropertyData","group")+doc.offset("ListBase","*first"));child;){
            self(self,owner,child,depth+1);child=doc.get<uint64_t>(doc.block(doc.blocks[owner],child),"*next");}};
    for(size_t i=0;i<doc.blocks.size();++i){auto& b=doc.blocks[i];if(b.code=="DATA"||b.dna<0||size_t(b.dna)>=doc.layouts.size()||!doc.layouts.at(b.dna).fields.count("id"))continue;
        auto base=doc.offset(doc.type(b),"id");
        for(const char* field:{"*properties","*system_properties"})if(doc.layout("ID").fields.count(field)){auto at=base+doc.offset("ID",field);collect(collect,i,load<uint64_t>(b.bytes,at),0);put(b.bytes,at,uint64_t(0));}}
    std::vector<Block> kept;kept.reserve(doc.blocks.size());for(auto& b:doc.blocks)if(!(b.code=="DATA"&&removed_pointers.count({b.owner,b.pointer})))kept.push_back(std::move(b));doc.blocks=std::move(kept);reindex(doc);
}
void ground_camera(Document& doc,const Document& original,const std::vector<Frame>& frames,double radius,double reach,const Vec3& location,uint64_t target,const std::function<bool()>& cancel){
    auto copies=clone_assembly(original,{named_id(original,"Object","OBFollow Camera"),named_id(original,"Camera","CAFollow Camera"),named_id(original,"bAction","ACFollow CameraAction")});
    uint64_t object=0,camera=0,animation=0,bag=0,group=0;std::vector<uint64_t> curves;
    for(auto& b:copies){auto type=doc.type(b);if(type=="Object"){object=b.pointer;animation=doc.get<uint64_t>(b,"*adt");doc.set(b,"*adt",uint64_t(0));doc.set(b,"*parent",uint64_t(0));text_field(doc,b,"ID","name[258]","OBGround Camera");}else if(type=="Camera"){camera=b.pointer;text_field(doc,b,"ID","name[258]","CAGround Camera");}else if(type=="bAction")text_field(doc,b,"ID","name[258]","ACGround Camera Lens");else if(type=="ActionChannelBag")bag=b.pointer;else if(type=="bActionGroup"){group=b.pointer;text_field(doc,b,"bActionGroup","name[64]","Ground Camera Lens");}else if(type=="FCurve")curves.push_back(b.pointer);else if(type=="ActionSlot"){doc.set(b,"idtype",int16_t('C'|('A'<<8)));text_field(doc,b,"ActionSlot","name[258]","CAGround Camera");}}
    if(!object||!camera||!animation||!bag||!group||curves.size()!=3)throw std::runtime_error("Unexpected ground camera template");
    auto find=[&](uint64_t pointer)->Block&{for(auto& b:copies)if(b.pointer==pointer)return b;throw std::runtime_error("Missing ground camera data");};
    // Lens animation belongs to the Camera ID, including its owned AnimData block.
    auto adt=find(animation);copies.erase(std::find_if(copies.begin(),copies.end(),[&](const Block& b){return b.pointer==animation;}));
    if(doc.layout("AnimData").fields.count("last_slot_identifier[258]"))text_field(doc,adt,"AnimData","last_slot_identifier[258]","CAGround Camera");
    auto cameraAt=std::find_if(copies.begin(),copies.end(),[&](const Block& b){return b.pointer==camera;});copies.insert(cameraAt+1,std::move(adt));doc.set(find(camera),"*adt",animation);
    std::set<uint64_t> discarded;for(size_t i=2;i<curves.size();++i){auto& curve=find(curves[i]);discarded.insert(curve.pointer);discarded.insert(doc.get<uint64_t>(curve,"*bezt"));discarded.insert(doc.get<uint64_t>(curve,"*rna_path"));}
    copies.erase(std::remove_if(copies.begin(),copies.end(),[&](const Block& b){return discarded.count(b.pointer)>0;}),copies.end());
    auto& channelbag=find(bag);auto& array=find(doc.get<uint64_t>(channelbag,"**fcurve_array"));array.bytes.resize(16);array.count=2;put(array.bytes,0,curves[0]);put(array.bytes,8,curves[1]);doc.set(channelbag,"fcurve_array_num",int32_t(2));doc.set(find(group),"fcurve_range_length",int32_t(2));
    // Two camera-data curves: the lens and the near clip. The near clip follows the distance so that the depth buffer keeps
    // sub-millimetre precision at long range; a fixed 5 cm near plane let parts just inside a detailed model show through.
    for(size_t i=0;i<2;++i){auto& c=find(curves[i]);doc.set(c,"*prev",i?curves[0]:uint64_t(0));doc.set(c,"*next",i?uint64_t(0):curves[1]);doc.set(c,"array_index",int32_t(0));
        auto& p=find(doc.get<uint64_t>(c,"*rna_path"));p.bytes=i?QByteArray("clip_start\0",11):QByteArray("lens\0",5);p.count=p.bytes.size();}
    auto& curve=find(curves[0]);
    State desired;desired.reserve(frames.size());double farthest=0;
    State clip;clip.reserve(frames.size());for(const auto& frame:frames){double distance=norm(sub(frame.cg,location));farthest=std::max(farthest,distance);clip.push_back(std::max(.05,.5*(distance-reach)));double safe=12*std::sqrt(std::max(1e-6,distance*distance-radius*radius))/radius;desired.push_back(std::log(std::clamp(safe*.42,1.,5000.)));}
    // Zero-phase smoothing and a single distance peak avoid repeated zoom pumping.
    State lens=desired;for(size_t i=1;i<lens.size();++i){double blend=1-std::exp(-(frames[i].time-frames[i-1].time)/.8);lens[i]=lens[i-1]+blend*(lens[i]-lens[i-1]);}
    for(size_t i=lens.size()-1;i-->0;){double blend=1-std::exp(-(frames[i+1].time-frames[i].time)/.8);lens[i]=lens[i+1]+blend*(lens[i]-lens[i+1]);}
    for(size_t i=0;i<lens.size();++i)lens[i]=std::min(lens[i],desired[i]);size_t peak=size_t(std::max_element(lens.begin(),lens.end())-lens.begin());for(size_t i=peak;i-->0;)lens[i]=std::min(lens[i],lens[i+1]);for(size_t i=peak+1;i<lens.size();++i)lens[i]=std::min(lens[i],lens[i-1]);
    if(cancel&&cancel())throw Cancelled();
    set_keys(doc,curve,find(doc.get<uint64_t>(curve,"*bezt")),frames,[&](size_t i){return std::exp(lens[i]);});
    auto& clipCurve=find(curves[1]);set_keys(doc,clipCurve,find(doc.get<uint64_t>(clipCurve,"*bezt")),frames,[&](size_t i){return clip[i];});
    auto& cameraData=find(camera);doc.set(cameraData,"type",int8_t(0));doc.set(cameraData,"sensor_fit",int8_t(2));doc.set(cameraData,"sensor_y",24.f);doc.set(cameraData,"lens",float(std::exp(lens.front())));doc.set(cameraData,"clipsta",float(clip.front()));doc.set(cameraData,"clipend",float(std::max(1000.,farthest+reach*4)));
    auto& cameraObject=find(object);for(size_t i=0;i<3;++i)put(cameraObject.bytes,doc.offset("Object","loc[3]")+i*4,float(location[i]));
    auto constraint=track_constraint(doc,cameraObject,target,"Track Rocket");
    auto objectAt=std::find_if(copies.begin(),copies.end(),[&](const Block& b){return b.pointer==object;});copies.insert(objectAt+1,constraint.begin(),constraint.end());
    insert_blocks(doc,copies);append_objects(doc,{object});
}
void add_scale_channels(Document& doc,std::vector<Block>& blocks){
    auto find=[&](uint64_t p)->Block&{for(auto& b:blocks)if(b.pointer==p)return b;throw std::runtime_error("Missing cloned animation data");};
    uint64_t bag=0,group=0;std::vector<uint64_t> curves;
    for(const auto& b:blocks){if(doc.type(b)=="ActionChannelBag")bag=b.pointer;if(doc.type(b)=="bActionGroup")group=b.pointer;if(doc.type(b)=="FCurve")curves.push_back(b.pointer);}
    if(curves.size()!=7||!bag||!group)throw std::runtime_error("Unexpected rocket action layout");auto prototype=find(curves.front());
    for(int i=0;i<3;++i){auto curve=prototype;curve.pointer=new_pointer();doc.set(curve,"array_index",int32_t(i));auto keys=find(doc.get<uint64_t>(prototype,"*bezt"));keys.pointer=new_pointer();auto path=find(doc.get<uint64_t>(prototype,"*rna_path"));path.pointer=new_pointer();path.bytes=QByteArray("scale\0",6);path.count=6;doc.set(curve,"*bezt",keys.pointer);doc.set(curve,"*rna_path",path.pointer);curves.push_back(curve.pointer);blocks.push_back(std::move(curve));blocks.push_back(std::move(keys));blocks.push_back(std::move(path));}
    auto& channelbag=find(bag);auto& array=find(doc.get<uint64_t>(channelbag,"**fcurve_array"));array.bytes.resize(qsizetype(curves.size()*8));array.count=curves.size();for(size_t i=0;i<curves.size();++i)put(array.bytes,i*8,curves[i]);doc.set(channelbag,"fcurve_array_num",int32_t(curves.size()));doc.set(find(group),"fcurve_range_length",int32_t(curves.size()));
    for(size_t i=0;i<curves.size();++i){auto& curve=find(curves[i]);doc.set(curve,"*prev",i?curves[i-1]:uint64_t(0));doc.set(curve,"*next",i+1<curves.size()?curves[i+1]:uint64_t(0));}
}
void animate(Document& doc,size_t owner,const std::vector<Frame>& frames,const std::vector<Pose>& poses){
    for(auto& b:doc.blocks)if(b.owner==owner&&doc.type(b)=="FCurve"){auto property=string(doc.block(b,doc.get<uint64_t>(b,"*rna_path")).bytes);int c=doc.get<int32_t>(b,"array_index");if(c<0||c>=(property=="rotation_quaternion"?4:3))throw std::runtime_error("Invalid animation channel");
        if(property!="location"&&property!="rotation_quaternion"&&property!="scale")throw NumericalError("Invalid recovery animation transform");
        set_keys(doc,b,doc.block(b,doc.get<uint64_t>(b,"*bezt")),frames,[&](size_t i){double v=property=="location"?poses[i].position[c]:property=="rotation_quaternion"?poses[i].rotation[c]:poses[i].size[c];if(!std::isfinite(v))throw NumericalError("Invalid recovery animation transform");return v;});
    }
}
// Importing a model file dominates animation output; reuse the mesh while the file is unchanged
// (the payload animation also loads the vehicle model, and later runs and cases reuse both).
// The template is read once per process; the background preload reads it early so the first animation need not.
const Document& animation_template(){static const Document original(path_string(resource_directory()/"animation_template.blend"));return original;}
ModelMesh model_file(const QString& input){
    // One load per file: a request that arrives while the same file is still loading (typically the background
    // preload started during the flight calculation) waits for that load instead of reading the file again.
    static std::mutex cache_mutex;static std::map<QString,std::shared_future<ModelMesh>> cache;QFileInfo info(input);
    auto key=info.absoluteFilePath()+'|'+QString::number(info.size())+'|'+QString::number(info.lastModified().toMSecsSinceEpoch());
    std::promise<ModelMesh> promise;std::shared_future<ModelMesh> result;bool load=false;
    {std::lock_guard<std::mutex> lock(cache_mutex);auto found=cache.find(key);if(found!=cache.end())result=found->second;else{if(cache.size()>=4)cache.clear();result=promise.get_future().share();cache.emplace(key,result);load=true;}}
    if(load){try{promise.set_value(info.suffix().compare("blend",Qt::CaseInsensitive)==0?read_blend_model(input):imported_model(input));}
        catch(...){promise.set_exception(std::current_exception());std::lock_guard<std::mutex> lock(cache_mutex);cache.erase(key);}} // a failed load is retried next time
    return result.get();
}
// The body as entered on the structure page; empty while it has no nose and no fins there. `carried`: with the payload that stands on it.
std::optional<ModelMesh> entered_model(const OutputContext& ctx,bool payload,bool carried)try{
    const auto& schema=settings_schema();const auto front=app::body_front(schema,ctx.state,payload);if(!front)return {};const auto shape=app::body_shape(schema,ctx.state,payload,front->end,true);
    if(shape.fins.empty()&&!(shape.nose_length>0))return {};auto mesh=shaped_model(shape);if(!front->exposed||!carried)return mesh;
    auto top=entered_model(ctx,true,false);if(!top)return {};const auto base=uint32_t(mesh.vertices.size());for(auto v:top->vertices){v[2]+=*front->mount;mesh.vertices.push_back(v);}
    for(auto f:top->faces){for(auto& i:f)i+=base;mesh.faces.push_back(std::move(f));}mesh.materials.insert(mesh.materials.end(),top->materials.begin(),top->materials.end());return mesh;
}catch(const std::invalid_argument&){return {};}
ModelMesh animation_model(const OutputContext& ctx,bool payload,double length,double diameter,bool carried=true){
    const auto prefix=payload?std::string("out.animation_payload_model_"):std::string("out.animation_model_");
    // The model multiplier and angles adjust an imported file only; the specification model is already built at true size and attitude.
    if(ctx.state.value(prefix+"source",std::string("Specifications"))!="File"){if(auto mesh=entered_model(ctx,payload,carried))return *mesh;return payload?generated_payload_model(length,diameter):generated_model(length,diameter,ctx.state.value("__barrowman",Json::object()));}
    auto mesh=model_file(path_string(input_path(ctx.state.at(prefix+"file").get<std::string>())));
    const auto& schema=settings_schema();auto number=[&](const std::string& suffix){return schema.numeric_value(prefix+suffix,ctx.state.at(prefix+suffix));};
    transform_model(mesh,number("scale"),Vec3{number("angle_x"),number("angle_y"),number("angle_z")});
    // The model origin is the tail centre. The origin correction (mm, model axes after scale and rotation) moves a
    // file whose authored origin is elsewhere: it is the shift that brings the tail centre to the origin.
    Vec3 shift={number("offset_x")*.001,number("offset_y")*.001,number("offset_z")*.001};
    if(shift!=Vec3{})for(auto& vertex:mesh.vertices){vertex=add(vertex,shift);for(double value:vertex)if(!std::isfinite(value)||std::abs(value)>std::numeric_limits<float>::max())throw std::invalid_argument("Transformed model coordinates exceed Blender limits");}
    return mesh;
}
Frame component_frame(const OutputContext& ctx,double time,double number,bool payload){
    auto payloadRange=ctx.range("payload_hard");bool attached=payload&&time<payloadRange.first;
    std::string scope=payload&&!attached?"payload_hard":"hard";auto bounds=ctx.range(scope);
    // Hold the vehicle at its own ground-contact pose while the payload continues.
    double query=std::clamp(time,bounds.first,bounds.second);
    const auto& row=ctx.cached_evaluation(scope,query,0,Coordinates|Orientation|MassEngine);
    if(row.status!=Valid)throw NumericalError("Component animation trajectory query failed: "+row.error);
    auto [position,raw]=flight_pose(ctx,row);
    // Model origins are the tail: place the origin at the tail of the vehicle or payload. An attached payload's tail
    // sits inside the vehicle (its CG at the vehicle's payload CG, both measured from the vehicle tail).
    double offset=-row.sample.at(POLARIS_QUANTITY("cg_tail").offset);
    if(attached)offset+=ctx.config.flight->mass->payload_cg-ctx.config.payload_flight->mass->at(-1.).cg;
    // The camera target is the body-fixed point at the dry CG of the component; it does not follow CG shifts.
    double initial=payload?ctx.config.payload_flight->mass->dry_cg:ctx.config.flight->mass->dry_cg;
    auto c=ned_to_body(raw);Vec3 axis={c[7],c[6],-c[8]};position=add(position,scale(axis,offset));auto cg=add(position,scale(axis,initial));
    return {number,position,rotation(raw),time,cg};
}
std::vector<Frame> payload_frames(const OutputContext& ctx,int fps){
    auto begin=ctx.range("hard").first,end=ctx.range("payload_hard").second;
    size_t count=size_t(std::ceil((end-begin)*fps));if(count>2000000)throw std::invalid_argument("Animation frame budget exceeded");
    std::set<double> times{begin,end};for(size_t i=1;i<count;++i)times.insert(begin+double(i)/fps);
    // Preserve separation and landing even when they fall between FPS samples.
    double separation=ctx.range("payload_hard").first;if(separation>begin&&separation<end)times.insert(separation);
    double landing=ctx.range("hard").second;if(landing>begin&&landing<end)times.insert(landing);
    std::vector<Frame> out;out.reserve(times.size());
    for(double t:times){if(ctx.config.cancel&&ctx.config.cancel())throw Cancelled();auto frame=component_frame(ctx,t,1+(t-begin)*fps,true);
        if(!out.empty()&&std::inner_product(frame.rotation.begin(),frame.rotation.end(),out.back().rotation.begin(),0.)<0)for(auto& x:frame.rotation)x=-x;
        out.push_back(frame);}
    return out;
}
void add_vehicle(Document& doc,const ModelMesh& geometry){
    auto copies=clone_assembly(doc,{named_id(doc,"Object","OBRocket"),named_id(doc,"Mesh","MERocket Mesh"),named_id(doc,"bAction","ACRocketAction")});
    uint64_t object=0;
    for(auto& b:copies){auto type=doc.type(b);if(b.code!="DATA"){
        text_field(doc,b,"ID","name[258]",type=="Object"?"OBVehicle":type=="Mesh"?"MEVehicle Mesh":"ACVehicle Action");
        if(type=="Object"){object=b.pointer;doc.set(b,"*parent",uint64_t(0));}}
        if(type=="bActionGroup")text_field(doc,b,"bActionGroup","name[64]","Vehicle Flight");}
    insert_blocks(doc,copies);append_objects(doc,{object});
    replace_mesh(doc,doc.blocks[named_id(doc,"Mesh","MEVehicle Mesh")],geometry);
    auto pathObject=named_id(doc,"Object","OBFlight Path");auto pathCurve=doc.block(doc.blocks[pathObject],doc.get<uint64_t>(doc.blocks[pathObject],"*data")).owner;
    auto pathCopies=clone_assembly(doc,{pathObject,pathCurve});uint64_t pathPointer=0;
    for(auto& b:pathCopies)if(b.code!="DATA"){bool isObject=doc.type(b)=="Object";text_field(doc,b,"ID","name[258]",isObject?"OBVehicle Flight Path":"CUVehicle Flight Path");if(isObject)pathPointer=b.pointer;}
    insert_blocks(doc,pathCopies);append_objects(doc,{pathPointer});
}
void animate_vehicle(Document& doc,const OutputContext& ctx,const std::vector<Frame>& samples){
    std::vector<Pose> poses;poses.reserve(samples.size());std::vector<Vec3> cg_path;cg_path.reserve(samples.size());
    for(const auto& sample:samples){if(ctx.config.cancel&&ctx.config.cancel())throw Cancelled();auto f=component_frame(ctx,sample.time,sample.number,false);
        if(!poses.empty()&&std::inner_product(f.rotation.begin(),f.rotation.end(),poses.back().rotation.begin(),0.)<0)for(auto& x:f.rotation)x=-x;
        poses.push_back({f.cg,{1,1,1},f.rotation});cg_path.push_back(f.cg);}
    animate(doc,named_id(doc,"bAction","ACVehicle Action"),samples,poses);
    auto& object=doc.blocks[named_id(doc,"Object","OBVehicle")];for(size_t i=0;i<3;++i)put(object.bytes,doc.offset("Object","loc[3]")+i*4,float(poses.front().position[i]));
    for(size_t i=0;i<4;++i)put(object.bytes,doc.offset("Object","quat[4]")+i*4,float(poses.front().rotation[i]));
    const auto& path=doc.blocks[named_id(doc,"Object","OBVehicle Flight Path")];auto owner=doc.block(path,doc.get<uint64_t>(path,"*data")).owner;
    for(auto& b:doc.blocks)if(b.owner==owner&&doc.type(b)=="Nurb"&&doc.get<uint64_t>(b,"*bp"))set_points(doc,b,poses.size(),[&](size_t i)->const Vec3&{return cg_path[i];});
}
// Model files and generated meshes use the tail centre as origin. The Blender object origin is the body-fixed point at
// the dry CG (structure.dry_cg) instead: the mesh is moved by -cg along the axis, the object is placed on that point, the
// flight path traces it and the cameras aim at the object itself.
void shift_to_dry_cg(ModelMesh& mesh,double cg){for(auto& vertex:mesh.vertices)vertex[2]-=cg;}
void track_payload(Document& doc,uint64_t target){
    size_t object=named_id(doc,"Object","OBFollow Camera");
    auto constraint=track_constraint(doc,doc.blocks[object],target,"Track Payload");
    size_t end=object+1;while(end<doc.blocks.size()&&doc.blocks[end].code=="DATA")++end;doc.blocks.insert(doc.blocks.begin()+end,constraint.begin(),constraint.end());reindex(doc);
}
void recovery_objects(Document& doc,const std::vector<Frame>& frames,const OutputContext& ctx){
    auto object=named_id(doc,"Object","OBRocket"),mesh=named_id(doc,"Mesh","MERocket Mesh"),action=named_id(doc,"bAction","ACRocketAction");
    ModelMesh canopy,line;constexpr uint32_t sectors=16,rings=4;
    for(uint32_t ring=0;ring<rings;++ring){double theta=(pi/2)*(1-double(ring)/rings);for(uint32_t i=0;i<sectors;++i){double a=2*pi*i/sectors;canopy.vertices.push_back({.5*std::sin(theta)*std::cos(a),.5*std::sin(theta)*std::sin(a),.3*std::cos(theta)});if(ring+1<rings)canopy.faces.push_back({ring*sectors+i,ring*sectors+(i+1)%sectors,(ring+1)*sectors+(i+1)%sectors,(ring+1)*sectors+i});else canopy.faces.push_back({ring*sectors+i,ring*sectors+(i+1)%sectors,rings*sectors});}}
    canopy.vertices.push_back({0,0,.3});canopy.materials.resize(canopy.faces.size(),3);
    for(int end=0;end<2;++end)for(int i=0;i<3;++i)line.vertices.push_back({.012*std::cos(2*pi*i/3),.012*std::sin(2*pi*i/3),double(end)});for(uint32_t i=0;i<3;++i)line.faces.push_back({i,(i+1)%3,3+(i+1)%3,3+i});line.materials.resize(line.faces.size(),1);
    std::array<uint64_t,2> objects{};
    for(size_t i=0;i<2;++i){auto copies=clone_assembly(doc,{object,mesh,action});add_scale_channels(doc,copies);for(auto& b:copies){auto type=doc.type(b);if(b.code!="DATA"){auto name=type=="Object"?(i?"OBRecovery Line":"OBRecovery Canopy"):type=="Mesh"?(i?"MERecovery Line":"MERecovery Canopy"):(i?"ACRecovery Line":"ACRecovery Canopy");text_field(doc,b,"ID","name[258]",name);if(type=="Object"){objects[i]=b.pointer;doc.set(b,"*parent",uint64_t(0));}}}
        insert_blocks(doc,copies);
        auto newmesh=named_id(doc,"Mesh",i?"MERecovery Line":"MERecovery Canopy");replace_mesh(doc,doc.blocks[newmesh],i?line:canopy);
    }
    append_objects(doc,{objects[0],objects[1]});
    std::array<std::vector<Pose>,3> poses;for(auto& p:poses)p.reserve(frames.size());
    for(const auto& frame:frames){if(ctx.config.cancel&&ctx.config.cancel())throw Cancelled();const auto& row=ctx.cached_evaluation("soft",frame.time,0,Coordinates|Orientation|MassEngine|Forces);const auto& q=POLARIS_QUANTITY("quaternion");Quat attitude;for(size_t i=0;i<4;++i)attitude[i]=row.sample.at(q.offset+i);const auto& p=POLARIS_QUANTITY("position_eci");const auto& v=POLARIS_QUANTITY("velocity_eci");auto k=kinematics(State6{row.sample.at(p.offset),row.sample.at(p.offset+1),row.sample.at(p.offset+2),row.sample.at(v.offset),row.sample.at(v.offset+1),row.sample.at(v.offset+2)},frame.time);auto toBody=mul(ned_to_body(attitude),mul(k.c_en,k.c_ie));const auto& cgDefinition=POLARIS_QUANTITY("cg_body");Vec3 cg={row.sample.at(cgDefinition.offset),row.sample.at(cgDefinition.offset+1),row.sample.at(cgDefinition.offset+2)};Quat bodyq={frame.rotation[1],frame.rotation[2],frame.rotation[3],frame.rotation[0]};auto toWorld=transpose(ned_to_body(bodyq));
        Vec3 attachment=sub(ctx.config.recovery.attachment,cg);Vec3 center=attachment;double factor=0;if(row.state.size()==19){center=mul(toBody,Vec3{row.state[13]-row.state[0],row.state[14]-row.state[1],row.state[15]-row.state[2]});factor=std::sqrt(std::clamp(row.sample.at(POLARIS_QUANTITY("canopy_factor").offset),0.,1.));}auto start=add(frame.position,mul(toWorld,attachment)),finish=add(frame.position,mul(toWorld,center));auto delta=sub(finish,start);double distance=norm(delta);Vec3 axis=distance>1e-12?scale(delta,1/distance):Vec3{0,0,1};auto u=cross(std::abs(axis[2])<.9?Vec3{0,0,1}:Vec3{0,1,0},axis);u=scale(u,1/norm(u));auto w=cross(axis,u);Mat3 basis={u[0],w[0],axis[0],u[1],w[1],axis[1],u[2],w[2],axis[2]};auto raw=body_to_quaternion(transpose(basis));Quat orientation={raw[3],raw[0],raw[1],raw[2]};if(!poses[1].empty()){double d=0;for(size_t i=0;i<4;++i)d+=orientation[i]*poses[1].back().rotation[i];if(d<0)for(auto& x:orientation)x=-x;}
        poses[0].push_back({frame.cg,{1,1,1},frame.rotation});double diameter=ctx.config.recovery.canopy_diameter*factor;poses[1].push_back({finish,{diameter,diameter,diameter},orientation});poses[2].push_back({start,{factor>0?1.:0.,factor>0?1.:0.,distance},orientation});
    }
    for(size_t i=0;i<3;++i){auto owner=named_id(doc,"bAction",i==0?"ACRocketAction":i==1?"ACRecovery Canopy":"ACRecovery Line");animate(doc,owner,frames,poses[i]);auto obj=named_id(doc,"Object",i==0?"OBRocket":i==1?"OBRecovery Canopy":"OBRecovery Line");auto& b=doc.blocks[obj];for(size_t c=0;c<3;++c){put(b.bytes,doc.offset("Object","loc[3]")+c*4,float(poses[i][0].position[c]));put(b.bytes,doc.offset("Object","size[3]")+c*4,float(poses[i][0].size[c]));}for(size_t c=0;c<4;++c)put(b.bytes,doc.offset("Object","quat[4]")+c*4,float(poses[i][0].rotation[c]));}
}

}
ModelMesh read_blend_model(const QString& path){try{return read_modern_blend(path);}catch(const std::exception& native_error){try{return imported_model(path);}catch(const std::exception& old_error){throw std::invalid_argument(std::string("Blend model import failed: ")+native_error.what()+"; "+old_error.what());}}}
void write_blend(const OutputContext& ctx,const QString& path,const std::string& scope){const auto& schema=settings_schema();auto number=[&](const std::string& key){return schema.numeric_value(key,ctx.state.at(key));};
    next_pointer=first_pointer;bool payload=scope=="payload_hard";if(payload&&(!ctx.config.payload_flight||!ctx.available("payload_hard")))throw std::invalid_argument("Payload animation requires a separated payload trajectory");
    int fps=int(number("out.animation_fps"));if(fps<1||fps>240)throw std::invalid_argument("Animation FPS outside 1..240");double length=number(payload?"payload.structure.length":"structure.length")*.001,diameter=number(payload?"payload.structure.diameter":"structure.diameter")*.001;if(length<=0||diameter<=0)throw std::invalid_argument("Invalid animation structure dimensions");
    double camera_span=scope=="soft"?length+ctx.config.recovery.line_length+ctx.config.recovery.canopy_diameter:length;const auto& original=animation_template();Document doc=original;remove_template_ids(doc,{{"Object","OBLight"},{"Material","MAMaterial"}});strip_custom_properties(doc);
    auto geometry=animation_model(ctx,payload,length,diameter);shift_to_dry_cg(geometry,payload?ctx.config.payload_flight->mass->dry_cg:ctx.config.flight->mass->dry_cg);
    // Frame cameras from the physical vehicle, not the display mesh. Mesh-based framing cancels the
    // display multiplier (the lens zooms with it), and payload-sized framing magnifies a small payload.
    double radius=payload?.5*std::hypot(ctx.config.flight->length,number("structure.diameter")*.001):.5*std::hypot(length,diameter);if(!std::isfinite(radius)||radius<=0)throw std::invalid_argument("Invalid animation camera bounds");
    camera_span=scope=="soft"?std::max(camera_span,2*radius):2*radius;
    Vec3 camera_location={number("out.animation_camera_x"),number("out.animation_camera_y"),site_height(ctx)+number("out.animation_camera_z")};
    for(auto& b:doc.blocks)if(doc.type(b)=="Mesh"&&string(b.bytes,doc.offset("ID","name[258]"))=="MERocket Mesh")replace_mesh(doc,b,geometry);
    if(payload){auto vehicle=animation_model(ctx,false,ctx.config.flight->length,number("structure.diameter")*.001,false);shift_to_dry_cg(vehicle,ctx.config.flight->mass->dry_cg);add_vehicle(doc,vehicle);}
    // Bound the final keyframes before allocating/evaluating them, including the new lens channel.
    constexpr size_t budget=512*1024*1024;size_t fixed=17+1024*1024;for(const auto& block:doc.blocks){if(size_t(block.bytes.size())+32>budget-fixed)throw std::invalid_argument("Animation exceeds 512 MiB; reduce model size");fixed+=size_t(block.bytes.size())+32;}
    auto bounds=ctx.range(scope);if(payload)bounds.first=ctx.range("hard").first;
    double count=std::ceil((bounds.second-bounds.first)*fps)+1+(payload?2:0);size_t frameBytes=(scope=="soft"?31:payload?18:11)*doc.layout("BezTriple").size+(payload?2:1)*doc.layout("BPoint").size;if(!std::isfinite(count)||count<2)throw std::invalid_argument("Animation requires a finite nonempty trajectory");if(count>double((budget-fixed)/frameBytes))throw std::invalid_argument("Animation exceeds 512 MiB; reduce animation FPS");
    auto samples=payload?payload_frames(ctx,fps):frames(ctx,fps,scope);double duration=samples.back().number;if(duration>std::numeric_limits<int32_t>::max())throw std::invalid_argument("Animation frame range overflow");int32_t last=std::max(2,int32_t(std::ceil(duration)));size_t channels=0,rocket_owner=0;uint64_t rocket_layers=0;
    for(auto& b:doc.blocks)if(doc.type(b)=="Object"&&string(b.bytes,doc.offset("ID","name[258]"))=="OBRocket"){
        auto& mesh=doc.block(b,doc.get<uint64_t>(b,"*data"));auto& layer=doc.block(mesh,load<uint64_t>(mesh.bytes,doc.offset("Mesh","attribute_storage")+doc.offset("AttributeStorage","*dna_attributes")));rocket_layers=layer.pointer;rocket_owner=layer.owner;
    }
    if(!rocket_layers)throw std::runtime_error("Rocket mesh missing from animation template");
    for(auto& b:doc.blocks){auto type=doc.type(b);
        if(type=="FCurve"){auto& group=doc.block(b,doc.get<uint64_t>(b,"*grp"));auto group_name=doc.str(group,"name[64]");if(group_name!="Flight"&&group_name!="Flight Camera")continue;auto property=string(doc.block(b,doc.get<uint64_t>(b,"*rna_path")).bytes);auto component=doc.get<int32_t>(b,"array_index");if((property!="location"&&property!="rotation_quaternion")||component<0||component>=(property=="location"?3:4))throw std::runtime_error("Unexpected animation template channel");const double shift=group_name=="Flight Camera"&&property=="location"?(component==0?3:component==1?-4:2)*camera_span:0.;
            set_keys(doc,b,doc.block(b,doc.get<uint64_t>(b,"*bezt")),samples,[&](size_t i){return property=="rotation_quaternion"?samples[i].rotation[component]:samples[i].cg[component]+shift;});++channels;}
        else if(type=="Nurb"&&doc.get<uint64_t>(b,"*bp"))set_points(doc,b,samples.size(),[&](size_t i)->const Vec3&{return samples[i].cg;});
        else if(type=="Scene"){size_t base=doc.offset("Scene","r");put(b.bytes,base+doc.offset("RenderData","cfra"),int32_t(1));put(b.bytes,base+doc.offset("RenderData","sfra"),int32_t(1));put(b.bytes,base+doc.offset("RenderData","efra"),last);put(b.bytes,base+doc.offset("RenderData","frs_sec"),int16_t(fps));put(b.bytes,base+doc.offset("RenderData","frs_sec_base"),1.f);text_field(doc,b,"RenderData","engine[32]","BLENDER_WORKBENCH",base);}
        else if(b.code=="REND"){put(b.bytes,0,int32_t(1));put(b.bytes,4,last);}
        else if(type=="Object"){auto name=string(b.bytes,doc.offset("ID","name[258]"));if(name=="OBFollow Camera"){for(int j=0;j<3;++j)put(b.bytes,doc.offset("Object","loc[3]")+j*4,float(samples.front().cg[j]+(j==0?3:j==1?-4:2)*camera_span));}if(name=="OBRocket"){for(int j=0;j<3;++j)put(b.bytes,doc.offset("Object","loc[3]")+j*4,float(samples.front().cg[j]));for(int j=0;j<4;++j)put(b.bytes,doc.offset("Object","quat[4]")+j*4,float(samples.front().rotation[j]));}}
    }
if(channels!=10)throw std::runtime_error("Incomplete animation template channels");if(scope=="soft")recovery_objects(doc,samples,ctx);if(payload)animate_vehicle(doc,ctx,samples);
// The ground camera follows the vehicle centre. With the detailed recovery the canopy hangs a line length above the
// attachment, so the zoom also covers the line and canopy; otherwise the canopy leaves the frame at a distance.
// The lens shows about radius/0.42 on each side of the centre, so radius = reach/2 keeps the canopy inside with margin.
double framing=scope=="soft"&&ctx.config.recovery.enabled?std::max(radius,.5*(.5*length+ctx.config.recovery.line_length+ctx.config.recovery.canopy_diameter)):radius;
auto target=doc.blocks[named_id(doc,"Object","OBRocket")].pointer;
// Reach: how far the drawn assembly extends from the tracked CG point (the whole body either way, plus line and canopy).
double reach=1.2*length+(scope=="soft"&&ctx.config.recovery.enabled?ctx.config.recovery.line_length+ctx.config.recovery.canopy_diameter:0.);
ground_camera(doc,original,samples,framing,reach,camera_location,target,ctx.config.cancel);
// The Follow Camera keeps a fixed offset from the CG point: its near clip is half the clearance to the assembly.
{auto& follow=doc.blocks[named_id(doc,"Camera","CAFollow Camera")];doc.set(follow,"clipsta",float(std::max(.1,.5*(norm(Vec3{3,-4,2})*camera_span-reach))));}
// The Follow Camera is the active camera; the Ground Camera stays available.
{auto follow=doc.blocks[named_id(doc,"Object","OBFollow Camera")].pointer;for(auto& b:doc.blocks)if(doc.type(b)=="Scene")doc.set(b,"*camera",follow);}
if(payload){track_payload(doc,target);text_field(doc,doc.blocks[named_id(doc,"Object","OBRocket")],"ID","name[258]","OBPayload");text_field(doc,doc.blocks[named_id(doc,"Mesh","MERocket Mesh")],"ID","name[258]","MEPayload Mesh");text_field(doc,doc.blocks[named_id(doc,"bAction","ACRocketAction")],"ID","name[258]","ACPayload Action");text_field(doc,doc.blocks[named_id(doc,"Object","OBFlight Path")],"ID","name[258]","OBPayload Flight Path");}
doc.write(path);
}
}

namespace polaris::desktop {
void transform_model(ModelMesh& mesh,double multiplier,const Vec3& angles_degrees){
    if(!std::isfinite(multiplier)||multiplier<=0)throw std::invalid_argument("Model multiplier must be finite and positive");
    for(double angle:angles_degrees)if(!std::isfinite(angle))throw std::invalid_argument("Model angles must be finite");
    // Visual calibration only. Scale about the authored origin, then apply X, Y, Z rotations.
    for(auto& vertex:mesh.vertices){
        if(multiplier!=1.)vertex=scale(vertex,multiplier);
        for(size_t axis=0;axis<3;++axis)if(angles_degrees[axis]!=0.){
            double a=angles_degrees[axis]*pi/180.,c=std::cos(a),s=std::sin(a),x=vertex[0],y=vertex[1],z=vertex[2];
            if(axis==0)vertex={x,c*y-s*z,s*y+c*z};
            else if(axis==1)vertex={c*x+s*z,y,-s*x+c*z};
            else vertex={c*x-s*y,s*x+c*y,z};
        }
        for(double value:vertex)if(!std::isfinite(value)||std::abs(value)>std::numeric_limits<float>::max())throw std::invalid_argument("Transformed model coordinates exceed Blender limits");
    }
}
ModelMesh generated_payload_model(double length,double diameter){
    if(!std::isfinite(length)||!std::isfinite(diameter)||length<=0||diameter<=0)throw std::invalid_argument("Invalid payload cylinder dimensions");
    ModelMesh mesh;constexpr uint32_t sides=32;double radius=diameter*.5;
    for(double z:{0.,length})for(uint32_t i=0;i<sides;++i){double a=2*pi*i/sides;mesh.vertices.push_back({radius*std::cos(a),radius*std::sin(a),z});}
    std::vector<uint32_t> bottom,top;for(uint32_t i=0;i<sides;++i){auto next=(i+1)%sides;mesh.faces.push_back({i,next,sides+next,sides+i});bottom.push_back(sides-1-i);top.push_back(sides+i);}
    mesh.faces.push_back(bottom);mesh.faces.push_back(top);mesh.materials.resize(mesh.faces.size(),0);return mesh;
}
ModelMesh generated_model(double length,double diameter,const Json& result){ModelMesh mesh;double radius=diameter/2,nose_length=length*.2,tail_length=0,tail_radius=radius,thickness=std::max(diameter*.03,.001);int fin_count=4;std::string shape="cone";std::vector<std::array<double,2>> fin={{length*.3,radius},{length*.25,radius*2.4},{length*.1,radius*2.4},{length*.05,radius}};
    if(result.value("success",false)){auto g=result.at("geometry"),f=result.at("best").at("fin");double axial=length/g["length"].get<double>(),radial=diameter/g["diameter"].get<double>();nose_length=g["nose_length"].get<double>()*axial;tail_length=g["tail_length"].get<double>()*axial;tail_radius=tail_length?g["tail_diameter"].get<double>()*radial/2:radius;shape=g["nose_shape"];fin_count=g["fin_count"];thickness=f["thickness_m"].get<double>()*radial;fin.clear();for(const auto& p:f["polygon_tail_m"])fin.push_back({p[0].get<double>()*axial,p[1].get<double>()*radial});}
    if(length<=0||diameter<=0||nose_length<=0||nose_length>=length||tail_length<0||tail_length>=length-nose_length||tail_radius<0||tail_radius>radius||thickness<=0||fin_count<3||fin_count>8)throw std::invalid_argument("Invalid animation geometry");std::array<std::string,4> names={"cone","ogive","parabolic","ellipse"};auto found=std::find(names.begin(),names.end(),shape);if(found==names.end())throw std::invalid_argument("Unknown animation nose");BodyGeometry body={length,diameter,nose_length,tail_length,tail_radius*2,double(fin_count),double(found-names.begin())};
    auto face=[&](std::vector<uint32_t> f,int material){mesh.faces.push_back(std::move(f));mesh.materials.push_back(material);};auto ring=[&](double x,double r){uint32_t offset=uint32_t(mesh.vertices.size());for(int i=0;i<32;++i)mesh.vertices.push_back({r*std::cos(2*pi*i/32),r*std::sin(2*pi*i/32),x});return offset;};uint32_t tip=uint32_t(mesh.vertices.size());mesh.vertices.push_back({0,0,length});uint32_t previous=0;for(int step=1;step<=32;++step){double f=double(step)/32;auto current=ring(length-nose_length*f,radius*nose_fraction(body,1-f));for(uint32_t side=0;side<32;++side){auto next=(side+1)%32;if(step==1)face({tip,current+next,current+side},1);else face({previous+side,previous+next,current+next,current+side},1);}previous=current;}
    auto tube=[&](double front,double rear,double front_radius,double rear_radius,int material){auto a=ring(front,front_radius),b=ring(rear,rear_radius);for(uint32_t i=0;i<32;++i)face({a+i,a+(i+1)%32,b+(i+1)%32,b+i},material);std::vector<uint32_t> cap;for(uint32_t i=0;i<32;++i)cap.push_back(b+i);face(cap,material);};tube(length-nose_length,tail_length,radius,radius,0);if(tail_length)tube(tail_length,0,radius,tail_radius,2);
    for(int i=0;i<fin_count;++i){double a=2*pi*i/fin_count,cy=std::cos(a),sz=std::sin(a);uint32_t base=uint32_t(mesh.vertices.size()),count=uint32_t(fin.size());for(double sign:{-1.,1.})for(auto p:fin)mesh.vertices.push_back({p[1]*cy-sign*thickness/2*sz,p[1]*sz+sign*thickness/2*cy,p[0]});std::vector<uint32_t> front,back;for(uint32_t j=0;j<count;++j){front.push_back(base+j);back.push_back(base+2*count-1-j);}face(front,3);face(back,3);for(uint32_t j=0;j<count;++j)face({base+j,base+(j+1)%count,base+(j+1)%count+count,base+j+count},3);}return mesh;
}
ModelMesh shaped_model(const BodyShape& b){
    ModelMesh mesh;constexpr uint32_t sides=32;const double radius=b.diameter/2;auto face=[&](std::vector<uint32_t> f,int material){std::reverse(f.begin(),f.end());mesh.faces.push_back(std::move(f));mesh.materials.push_back(material);};
    auto ring=[&](double x,double r){const auto offset=uint32_t(mesh.vertices.size());for(uint32_t i=0;i<sides;++i)mesh.vertices.push_back({r*std::cos(2*pi*i/sides),r*std::sin(2*pi*i/sides),x});return offset;};
    auto band=[&](uint32_t a,uint32_t c,int material){for(uint32_t i=0;i<sides;++i)face({a+i,a+(i+1)%sides,c+(i+1)%sides,c+i},material);};
    // The faces below are listed as seen from the inside; face() turns them outward. From the front end to the tail; a pointed nose begins at one vertex, any other front end is a flat face.
    const bool nose=b.nose_length>0;const double tip=nose?nose_radius(b,1):radius;const int material=nose?1:0;uint32_t last=0;bool pointed=tip<radius*1e-6;
    if(pointed)mesh.vertices.push_back({0,0,b.length});else{last=ring(b.length,tip);std::vector<uint32_t> cap;for(uint32_t i=0;i<sides;++i)cap.push_back(last+sides-1-i);face(cap,material);}
    if(nose)for(int step=1;step<=32;++step){const double f=step/32.;const auto next=ring(b.length-b.nose_length*f,nose_radius(b,1-f));if(pointed){for(uint32_t i=0;i<sides;++i)face({0,next+(i+1)%sides,next+i},material);pointed=false;}else band(last,next,material);last=next;}
    auto rear=ring(b.tail_length,radius);band(last,rear,0);if(b.tail_length>0){const auto end=ring(0,b.tail_diameter/2);band(rear,end,2);rear=end;}
    std::vector<uint32_t> cap;for(uint32_t i=0;i<sides;++i)cap.push_back(rear+i);face(cap,b.tail_length>0?2:0);
    for(const auto& fin:b.fins)for(int i=0;i<fin.count;++i){
        const double a=fin.azimuth+2*pi*i/fin.count,cy=std::cos(a),sz=std::sin(a),outer=radius+fin.span,back=fin.offset-fin.trailing;const std::array<std::array<double,2>,4> corners={{{fin.offset+fin.root,radius},{back+fin.tip,outer},{back,outer},{fin.offset,radius}}};
        const auto base=uint32_t(mesh.vertices.size());for(double sign:{-1.,1.})for(auto p:corners)mesh.vertices.push_back({p[1]*cy-sign*fin.thickness/2*sz,p[1]*sz+sign*fin.thickness/2*cy,p[0]});
        face({base,base+1,base+2,base+3},3);face({base+7,base+6,base+5,base+4},3);for(uint32_t j=0;j<4;++j)face({base+j+4,base+(j+1)%4+4,base+(j+1)%4,base+j},3);}
    return mesh;
}
ModelMesh imported_model(const QString& path){Assimp::Importer importer;auto suffix=QFileInfo(path).suffix().toLower();if(suffix!="obj"&&suffix!="fbx"&&suffix!="gltf"&&suffix!="glb"&&suffix!="stl"&&suffix!="blend")throw std::invalid_argument("Unsupported animation model format");auto scene=importer.ReadFile(file_path(path).u8string(),aiProcess_PreTransformVertices|aiProcess_JoinIdenticalVertices|aiProcess_ValidateDataStructure);if(!scene||!scene->HasMeshes())throw std::invalid_argument(std::string("Animation model import failed: ")+importer.GetErrorString());ModelMesh mesh;{size_t vertices=0,faces=0;for(unsigned i=0;i<scene->mNumMeshes;++i){vertices+=scene->mMeshes[i]->mNumVertices;faces+=scene->mMeshes[i]->mNumFaces;}if(vertices<=10000000){mesh.vertices.reserve(vertices);mesh.faces.reserve(faces);mesh.materials.reserve(faces);}}for(unsigned i=0;i<scene->mNumMeshes;++i){auto source=scene->mMeshes[i];uint32_t base=uint32_t(mesh.vertices.size());int material=0;if(source->mMaterialIndex<scene->mNumMaterials){std::string name=scene->mMaterials[source->mMaterialIndex]->GetName().C_Str();std::replace(name.begin(),name.end(),'_',' ');material=name=="Polaris Rocket Nose"?1:name=="Polaris Rocket Fins"?3:0;}for(unsigned j=0;j<source->mNumVertices;++j){auto p=source->mVertices[j];if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z))throw std::invalid_argument("Nonfinite model position");mesh.vertices.push_back({p.x,p.y,p.z});}for(unsigned j=0;j<source->mNumFaces;++j){auto f=source->mFaces[j];if(f.mNumIndices<3)continue;std::vector<uint32_t> face(f.mNumIndices);for(unsigned k=0;k<f.mNumIndices;++k){if(f.mIndices[k]>=source->mNumVertices)throw std::invalid_argument("Invalid model face");face[k]=base+f.mIndices[k];}mesh.faces.push_back(std::move(face));mesh.materials.push_back(material);}}if(mesh.faces.empty()||mesh.vertices.size()>10000000)throw std::invalid_argument("Animation model has no usable bounded mesh");return mesh;}
void preload_animation_models(const Json& state){
    try{animation_template();}catch(...){} // Errors surface when the animation itself is written.
    for(const char* prefix:{"out.animation_model_","out.animation_payload_model_"})try{
        if(state.value(std::string(prefix)+"source",std::string("Specifications"))!="File")continue;
        auto input=path_string(input_path(state.value(std::string(prefix)+"file",std::string{})));if(QFileInfo(input).isFile())model_file(input);
    }catch(...){} // Errors surface when the animation itself is written.
}
}