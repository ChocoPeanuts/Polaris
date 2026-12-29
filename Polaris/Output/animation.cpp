#include "Output/animation.hpp"
#include "Simulation/fin_sets.hpp"
#include <optional>
#include <QFile>
#include <QCryptographicHash>
#include <QBuffer>
#include <QXmlStreamWriter>
#include <QtCore/private/qzipwriter_p.h>
#include "Simulation/environment.hpp"
#include <cstring>
#include <regex>
#include <limits>
#include <map>
#include <unordered_map>
#include "Design/barrowman.hpp"
#include <cmath>
#include <functional>
#include <set>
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
class Document{
public:
    std::vector<Block> blocks;std::vector<Layout> layouts;std::map<std::pair<size_t,uint64_t>,size_t> pointers;std::map<std::string,size_t> types;
    explicit Document(const QString& path){QFile file(path);if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("Animation template missing");auto bytes=file.readAll();if(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()!="1821d6f7600efc396a001eb1783fa3ca9059171a20de3b062a474085b778faf3")throw std::runtime_error("Animation template integrity failure");if(bytes.left(17)!="BLENDER17-01v0501")throw std::runtime_error("Unsupported animation template version");constexpr size_t header_size=32;size_t at=17,current_owner=0;bool ended=false;
        while(at<size_t(bytes.size())){if(at+header_size>size_t(bytes.size()))throw std::runtime_error("Truncated blend block");int64_t size=load<int64_t>(bytes,at+16),count=load<int64_t>(bytes,at+24);if(size<0||size>bytes.size()||at+header_size+size>size_t(bytes.size())||count<0)throw std::runtime_error("Invalid blend block size");Block b{bytes.mid(at,4),bytes.mid(at+header_size,size),load<uint64_t>(bytes,at+8),load<int32_t>(bytes,at+4),count};if(b.code!="DATA")current_owner=blocks.size();b.owner=current_owner;if(b.pointer){if(!pointers.emplace(std::make_pair(b.owner,b.pointer),blocks.size()).second)throw std::runtime_error("Duplicate template block pointer");}blocks.push_back(std::move(b));at+=header_size+size;if(blocks.back().code=="ENDB"){ended=true;break;}}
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
// position: the tail centre. cg: the body-fixed point at the dry CG, which is the Blender object
// origin of the vehicle (drawn_model), the flight path and the camera target. llh: the same point on the Earth.
struct Frame{double number;Vec3 position;Quat rotation;double time;Vec3 cg{},llh{};};
Block& attribute_data(Document& doc,const Block& mesh,const std::string& wanted){
    auto offset=doc.offset("Mesh","attribute_storage");auto pointer=load<uint64_t>(mesh.bytes,offset+doc.offset("AttributeStorage","*dna_attributes"));auto& attributes=doc.block(mesh,pointer);auto stride=doc.layout("Attribute").size;
    for(int64_t i=0;i<attributes.count;++i){size_t at=size_t(i)*stride;auto name=string(doc.block(attributes,load<uint64_t>(attributes.bytes,at+doc.offset("Attribute","*name"))).bytes);if(name==wanted){auto& array=doc.block(attributes,load<uint64_t>(attributes.bytes,at+doc.offset("Attribute","*data")));return doc.block(array,doc.get<uint64_t>(array,"*data"));}}
    throw std::invalid_argument("Blend mesh attribute missing: "+wanted);
}
// The template material of each ModelMesh material: body, nose, tail and fins.
constexpr std::array<const char*,4> material_names={"MAPolaris Rocket Body","MAPolaris Rocket Nose","MAPolaris Rocket Body","MAPolaris Rocket Fins"};
void replace_mesh(Document& doc,Block& mesh,const ModelMesh& geometry){
    if(geometry.vertices.empty()||geometry.faces.empty()||geometry.vertices.size()>10000000)throw std::invalid_argument("Invalid blend model geometry");
    // Edges are numbered in first-appearance order; a hash map keyed by the packed vertex pair keeps that order.
    size_t corners=0;for(const auto& face:geometry.faces)corners+=face.size();
    std::unordered_map<uint64_t,int32_t> edge_map;edge_map.reserve(corners);std::vector<std::array<int32_t,2>> edges;edges.reserve(corners/2+1);std::vector<int32_t> corner_vertices,corner_edges,offsets{0};corner_vertices.reserve(corners);corner_edges.reserve(corners);offsets.reserve(geometry.faces.size()+1);
    for(const auto& face:geometry.faces){if(face.size()<3)throw std::invalid_argument("Degenerate model face");for(size_t i=0;i<face.size();++i){auto a=face[i],b=face[(i+1)%face.size()];if(a>=geometry.vertices.size()||b>=geometry.vertices.size())throw std::invalid_argument("Invalid model vertex reference");auto edge=std::minmax(a,b);auto [found,inserted]=edge_map.try_emplace((uint64_t(edge.first)<<32)|edge.second,int32_t(edges.size()));if(inserted)edges.push_back({int32_t(edge.first),int32_t(edge.second)});corner_vertices.push_back(int32_t(a));corner_edges.push_back(found->second);}offsets.push_back(int32_t(corner_vertices.size()));}
    doc.set(mesh,"totvert",int32_t(geometry.vertices.size()));doc.set(mesh,"totedge",int32_t(edges.size()));doc.set(mesh,"totpoly",int32_t(geometry.faces.size()));doc.set(mesh,"totloop",int32_t(corner_vertices.size()));
    auto& poly_offsets=doc.block(mesh,doc.get<uint64_t>(mesh,"*poly_offset_indices"));poly_offsets.bytes=QByteArray(reinterpret_cast<const char*>(offsets.data()),qsizetype(offsets.size()*4));poly_offsets.count=int64_t(offsets.size());
    auto storage=doc.offset("Mesh","attribute_storage");auto& attributes=doc.block(mesh,load<uint64_t>(mesh.bytes,storage+doc.offset("AttributeStorage","*dna_attributes")));auto stride=doc.layout("Attribute").size;
    int material_slots=doc.get<int16_t>(mesh,"totcol");std::array<int,4> slot_map={0,0,0,0};if(material_slots){auto& slots=doc.block(mesh,doc.get<uint64_t>(mesh,"**mat"));for(int i=0;i<material_slots;++i){auto& material=doc.block(mesh,load<uint64_t>(slots.bytes,size_t(i)*8));auto name=string(material.bytes,doc.offset("ID","name[258]"));for(size_t k=0;k<slot_map.size();++k)if(name==material_names[k])slot_map[k]=i;}}
    for(int64_t i=0;i<attributes.count;++i){size_t at=size_t(i)*stride;auto name=string(doc.block(attributes,load<uint64_t>(attributes.bytes,at+doc.offset("Attribute","*name"))).bytes);auto& array=doc.block(attributes,load<uint64_t>(attributes.bytes,at+doc.offset("Attribute","*data")));auto& data=doc.block(array,doc.get<uint64_t>(array,"*data"));int8_t domain=load<int8_t>(attributes.bytes,at+doc.offset("Attribute","domain"));size_t count=domain==0?geometry.vertices.size():domain==1?edges.size():domain==2?geometry.faces.size():domain==3?corner_vertices.size():0;if(!count)throw std::invalid_argument("Unsupported template mesh attribute domain");bool single=doc.type(array)=="AttributeSingle";int64_t previous=single?1:doc.get<int64_t>(array,"size");size_t element=single?size_t(data.bytes.size()):previous>0?size_t(data.bytes.size())/size_t(previous):0;if(single){auto pointer=data.pointer;array.dna=int32_t(doc.types.at("AttributeArray"));array.bytes=QByteArray(qsizetype(doc.layout("AttributeArray").size),0);array.count=1;doc.set(array,"*data",pointer);put(attributes.bytes,at+doc.offset("Attribute","storage_type"),int8_t(0));}if(!element)throw std::runtime_error("Invalid template mesh attribute element");data.bytes=QByteArray(qsizetype(count*element),0);data.count=int64_t(count);doc.set(array,"size",int64_t(count));doc.set(array,"is_single",int8_t(0));
        if(name=="position"){if(element!=12)throw std::runtime_error("Invalid position element");for(size_t j=0;j<count;++j)for(size_t k=0;k<3;++k)put(data.bytes,j*12+k*4,float(geometry.vertices[j][k]));}
        else if(name==".edge_verts"){if(element!=8)throw std::runtime_error("Invalid edge element");std::memcpy(data.bytes.data(),edges.data(),edges.size()*8);}
        else if(name==".corner_vert"||name==".corner_edge"){if(element!=4)throw std::runtime_error("Invalid corner element");auto& values=name==".corner_vert"?corner_vertices:corner_edges;std::memcpy(data.bytes.data(),values.data(),values.size()*4);}
        else if(name=="material_index"&&element==4)for(size_t j=0;j<count;++j)put(data.bytes,j*4,int32_t(j<geometry.materials.size()?slot_map[size_t(std::clamp(geometry.materials[j],0,3))]:0));
    }
}
// Blender Z is the absolute height (0 m reference): the launch altitude, the height of the lower lug at rest, plus the
// launch-relative up position.
double site_height(const OutputContext& ctx){return settings_schema().numeric_value("launch.altitude",ctx.state.at("launch.altitude"));}
std::pair<Vec3,Quat> flight_pose(const OutputContext& ctx,const EvaluationRow& row){// East, north, height of the CG and the attitude quaternion.
    const auto& p=POLARIS_QUANTITY("position_ned");const auto& q=POLARIS_QUANTITY("quaternion");auto at=[&](size_t i){return row.sample.at(i);};
    return {{at(p.offset+1),at(p.offset),site_height(ctx)-at(p.offset+2)},{at(q.offset),at(q.offset+1),at(q.offset+2),at(q.offset+3)}};
}
Quat rotation(const Quat& q){const Mat3 enu={0,1,0,1,0,0,0,0,-1};auto matrix=mul(enu,transpose(ned_to_body(q)));auto result=body_to_quaternion(transpose(matrix));return {result[3],result[0],result[1],result[2]};}
// The point `offset` (east, north, up) away from the given one.
Vec3 moved_llh(const Vec3& llh,const Vec3& offset){return ecef_to_llh(add(llh_to_ecef(llh),mul(transpose(ecef_to_ned(llh)),Vec3{offset[1],offset[0],-offset[2]})));}
Vec3 row_llh(const EvaluationRow& row,const Vec3& offset){const auto& p=POLARIS_QUANTITY("position_llh");return moved_llh({row.sample.at(p.offset),row.sample.at(p.offset+1),row.sample.at(p.offset+2)},offset);}
Frame vehicle_frame(const OutputContext& ctx,double t,double number){
    const auto& row=ctx.cached_evaluation("hard",t,0,Coordinates|Orientation|MassEngine);if(row.status!=Valid)throw NumericalError("Animation trajectory query failed: "+row.error);auto [pos,raw]=flight_pose(ctx,row);
    // The camera target is the body-fixed point at the dry CG: it does not move along the body as the CG shifts.
    const auto& cgd=POLARIS_QUANTITY("cg_body");Vec3 cgv={row.sample.at(cgd.offset),row.sample.at(cgd.offset+1),row.sample.at(cgd.offset+2)};auto shift=mul(transpose(ned_to_body(raw)),sub(Vec3{0,0,ctx.config.flight->mass->dry_cg},cgv));const Vec3 ahead={shift[1],shift[0],-shift[2]};Vec3 cg=add(pos,ahead);
    // Model origins are the tail centre.
    auto c=ned_to_body(raw);pos=add(pos,scale(Vec3{c[7],c[6],-c[8]},-row.sample.at(POLARIS_QUANTITY("cg_tail").offset)));for(double x:pos)if(!std::isfinite(x))throw NumericalError("Nonfinite animation position");return {number,pos,rotation(raw),t,cg,row_llh(row,ahead)};
}
}
namespace {
struct Pose{Vec3 position{};Quat rotation={1,0,0,0};};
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
// The focal length [mm] for a picture 24 mm high that keeps the body in the frame from a fixed place.
State ground_lens(const std::vector<Frame>& frames,double radius,const Vec3& location){
    State desired;desired.reserve(frames.size());for(const auto& frame:frames){const double distance=norm(sub(frame.cg,location));desired.push_back(std::log(std::clamp(12*std::sqrt(std::max(1e-6,distance*distance-radius*radius))/radius*.42,1.,5000.)));}
    // Zero-phase smoothing and a single distance peak avoid repeated zoom pumping.
    State lens=desired;for(size_t i=1;i<lens.size();++i){double blend=1-std::exp(-(frames[i].time-frames[i-1].time)/.8);lens[i]=lens[i-1]+blend*(lens[i]-lens[i-1]);}
    for(size_t i=lens.size()-1;i-->0;){double blend=1-std::exp(-(frames[i+1].time-frames[i].time)/.8);lens[i]=lens[i+1]+blend*(lens[i]-lens[i+1]);}
    for(size_t i=0;i<lens.size();++i)lens[i]=std::min(lens[i],desired[i]);size_t peak=size_t(std::max_element(lens.begin(),lens.end())-lens.begin());for(size_t i=peak;i-->0;)lens[i]=std::min(lens[i],lens[i+1]);for(size_t i=peak+1;i<lens.size();++i)lens[i]=std::min(lens[i],lens[i-1]);
    for(auto& value:lens)value=std::exp(value);return lens;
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
    double farthest=0;State clip;clip.reserve(frames.size());for(const auto& frame:frames){double distance=norm(sub(frame.cg,location));farthest=std::max(farthest,distance);clip.push_back(std::max(.05,.5*(distance-reach)));}
    const State lens=ground_lens(frames,radius,location);
    if(cancel&&cancel())throw Cancelled();
    set_keys(doc,curve,find(doc.get<uint64_t>(curve,"*bezt")),frames,[&](size_t i){return lens[i];});
    auto& clipCurve=find(curves[1]);set_keys(doc,clipCurve,find(doc.get<uint64_t>(clipCurve,"*bezt")),frames,[&](size_t i){return clip[i];});
    auto& cameraData=find(camera);doc.set(cameraData,"type",int8_t(0));doc.set(cameraData,"sensor_fit",int8_t(2));doc.set(cameraData,"sensor_y",24.f);doc.set(cameraData,"lens",float(lens.front()));doc.set(cameraData,"clipsta",float(clip.front()));doc.set(cameraData,"clipend",float(std::max(1000.,farthest+reach*4)));
    auto& cameraObject=find(object);for(size_t i=0;i<3;++i)put(cameraObject.bytes,doc.offset("Object","loc[3]")+i*4,float(location[i]));
    auto constraint=track_constraint(doc,cameraObject,target,"Track Rocket");
    auto objectAt=std::find_if(copies.begin(),copies.end(),[&](const Block& b){return b.pointer==object;});copies.insert(objectAt+1,constraint.begin(),constraint.end());
    insert_blocks(doc,copies);append_objects(doc,{object});
}
void animate(Document& doc,size_t owner,const std::vector<Frame>& frames,const std::vector<Pose>& poses){
    for(auto& b:doc.blocks)if(b.owner==owner&&doc.type(b)=="FCurve"){auto property=string(doc.block(b,doc.get<uint64_t>(b,"*rna_path")).bytes);int c=doc.get<int32_t>(b,"array_index");if(c<0||c>=(property=="rotation_quaternion"?4:3))throw std::runtime_error("Invalid animation channel");
        if(property!="location"&&property!="rotation_quaternion")throw NumericalError("Invalid animation transform");
        set_keys(doc,b,doc.block(b,doc.get<uint64_t>(b,"*bezt")),frames,[&](size_t i){double v=property=="location"?poses[i].position[c]:poses[i].rotation[c];if(!std::isfinite(v))throw NumericalError("Invalid animation transform");return v;});
    }
}
// The template is read once per process.
const Document& animation_template(){static const Document original(path_string(resource_directory()/"animation_template.blend"));return original;}
// The body as entered on the structure page; empty while it has no nose and no fins there. `carried`: with the payload that stands on it.
std::optional<ModelMesh> entered_model(const OutputContext& ctx,bool payload,bool carried)try{
    const auto& schema=settings_schema();const auto front=app::body_front(schema,ctx.state,payload);if(!front)return {};const auto shape=app::body_shape(schema,ctx.state,payload,front->end,true);
    if(shape.fins.empty()&&!(shape.nose_length>0))return {};auto mesh=shaped_model(shape);if(!front->exposed||!carried)return mesh;
    auto top=entered_model(ctx,true,false);if(!top)return {};const auto base=uint32_t(mesh.vertices.size());for(auto v:top->vertices){v[2]+=*front->mount;mesh.vertices.push_back(v);}
    for(auto f:top->faces){for(auto& i:f)i+=base;mesh.faces.push_back(std::move(f));}mesh.materials.insert(mesh.materials.end(),top->materials.begin(),top->materials.end());return mesh;
}catch(const std::invalid_argument&){return {};}
ModelMesh animation_model(const OutputContext& ctx,bool payload,double length,double diameter,bool carried){
    if(auto mesh=entered_model(ctx,payload,carried))return *mesh;return payload?generated_payload_model(length,diameter):generated_model(length,diameter);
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
    auto c=ned_to_body(raw);Vec3 axis={c[7],c[6],-c[8]};const auto llh=row_llh(row,scale(axis,offset+initial));position=add(position,scale(axis,offset));auto cg=add(position,scale(axis,initial));
    return {number,position,rotation(raw),time,cg,llh};
}
// What the animations draw: the vehicle with the payload it carries, or the payload and the vehicle without it.
enum class Drawn{Whole,Payload,Vehicle};
Frame drawn_frame(const OutputContext& ctx,Drawn part,double time,double number){return part==Drawn::Whole?vehicle_frame(ctx,time,number):component_frame(ctx,time,number,part==Drawn::Payload);}
// The turn closest to that of the frame before.
void follow(Frame& frame,const Frame& before){if(std::inner_product(frame.rotation.begin(),frame.rotation.end(),before.rotation.begin(),0.)<0)for(auto& x:frame.rotation)x=-x;}
std::vector<Frame> drawn_frames(const OutputContext& ctx,Drawn part,const State& times,int fps){
    std::vector<Frame> out;out.reserve(times.size());for(double t:times){if(ctx.config.cancel&&ctx.config.cancel())throw Cancelled();auto frame=drawn_frame(ctx,part,t,1+(t-times.front())*fps);if(!out.empty())follow(frame,out.back());out.push_back(frame);}return out;
}
State frame_times(const OutputContext& ctx,bool payload,int fps){
    const auto [begin,landing]=ctx.range("hard");const double end=payload?ctx.range("payload_hard").second:landing;if(end<=begin)throw std::invalid_argument("Animation requires a nonempty trajectory");
    size_t count=size_t(std::ceil((end-begin)*fps));if(count>2000000)throw std::invalid_argument("Animation frame budget exceeded");
    std::set<double> times{begin,end};for(size_t i=1;i<count;++i)times.insert(begin+double(i)/fps);
    // Preserve separation and landing even when they fall between FPS samples.
    if(payload)for(double event:{ctx.range("payload_hard").first,landing})if(event>begin&&event<end)times.insert(event);
    return {times.begin(),times.end()};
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
void animate_vehicle(Document& doc,const std::vector<Frame>& samples,const std::vector<Frame>& vehicle){
    std::vector<Pose> poses;poses.reserve(vehicle.size());for(const auto& f:vehicle)poses.push_back({f.cg,f.rotation});
    animate(doc,named_id(doc,"bAction","ACVehicle Action"),samples,poses);
    auto& object=doc.blocks[named_id(doc,"Object","OBVehicle")];for(size_t i=0;i<3;++i)put(object.bytes,doc.offset("Object","loc[3]")+i*4,float(poses.front().position[i]));
    for(size_t i=0;i<4;++i)put(object.bytes,doc.offset("Object","quat[4]")+i*4,float(poses.front().rotation[i]));
    const auto& path=doc.blocks[named_id(doc,"Object","OBVehicle Flight Path")];auto owner=doc.block(path,doc.get<uint64_t>(path,"*data")).owner;
    for(auto& b:doc.blocks)if(b.owner==owner&&doc.type(b)=="Nurb"&&doc.get<uint64_t>(b,"*bp"))set_points(doc,b,poses.size(),[&](size_t i)->const Vec3&{return vehicle[i].cg;});
}
// The meshes use the tail centre as origin. The Blender object origin is the body-fixed point at
// the dry CG (structure.dry_cg) instead: the mesh is moved by -cg along the axis, the object is placed on that point, the
// flight path traces it and the cameras aim at the object itself.
ModelMesh drawn_model(const OutputContext& ctx,Drawn part){
    const bool payload=part==Drawn::Payload;const auto& schema=settings_schema();auto metres=[&](const char* key){return schema.numeric_value(key,ctx.state.at(key))*.001;};const double length=metres(payload?"payload.structure.length":"structure.length"),diameter=metres(payload?"payload.structure.diameter":"structure.diameter");
    if(length<=0||diameter<=0)throw std::invalid_argument("Invalid animation structure dimensions");auto mesh=animation_model(ctx,payload,length,diameter,part==Drawn::Whole);const double cg=(payload?ctx.config.payload_flight:ctx.config.flight)->mass->dry_cg;for(auto& vertex:mesh.vertices)vertex[2]-=cg;return mesh;
}
void track_payload(Document& doc,uint64_t target){
    size_t object=named_id(doc,"Object","OBFollow Camera");
    auto constraint=track_constraint(doc,doc.blocks[object],target,"Track Payload");
    size_t end=object+1;while(end<doc.blocks.size()&&doc.blocks[end].code=="DATA")++end;doc.blocks.insert(doc.blocks.begin()+end,constraint.begin(),constraint.end());reindex(doc);
}
// Google Earth Pro: a KMZ file with the models (COLLADA) and doc.kml, which holds the poses over time and the two cameras as tours.
constexpr const char* google_kml="http://www.google.com/kml/ext/2.2";
constexpr double earth_view_angle=60,least_view_angle=10,most_places=30,camera_delay=.0005; // [deg], the horizontal field of view Google Earth starts with and its lower limit; [1/s]; [s]
struct EarthView{double size,distance,angle;}; // [m], [m], [deg]
struct EarthBody{QString name,file;ModelMesh mesh;std::vector<Frame> frames;std::vector<Vec3> angles;}; // The frames of the Blender file
// The heading, tilt and roll [deg] of every pose: clockwise turns about z, x and y, the roll first.
// Google Earth Pro shows a model turned over while its y axis is within 3.6 deg of the vertical. The mesh is therefore turned about
// the body axis to where y stays away from the vertical in this flight; a rolling body that still gets there is held at 4 deg from it.
Mat3 frame_matrix(const Frame& frame){const auto [w,x,y,z]=frame.rotation;return {1-2*(y*y+z*z),2*(x*y-w*z),2*(x*z+w*y),2*(x*y+w*z),1-2*(x*x+z*z),2*(y*z-w*x),2*(x*z-w*y),2*(y*z+w*x),1-2*(x*x+y*y)};}
void set_earth_angles(EarthBody& body){
    std::vector<Mat3> poses;poses.reserve(body.frames.size());for(const auto& frame:body.frames)poses.push_back(frame_matrix(frame));
    double turn=0,least=INFINITY;for(int degree=0;degree<180;++degree){const double a=degree*pi/180,c=std::cos(a),s=std::sin(a);double worst=0;for(const auto& m:poses)worst=std::max(worst,std::abs(s*m[6]+c*m[7]));if(worst<least-1e-9){least=worst;turn=a;}}
    const double c=std::cos(turn),s=std::sin(turn),limit=std::cos(4*pi/180);for(auto& v:body.mesh.vertices)v={c*v[0]-s*v[1],s*v[0]+c*v[1],v[2]};
    for(const auto& pose:poses){const auto m=mul(pose,Mat3{c,s,0,-s,c,0,0,0,1});body.angles.push_back(scale(Vec3{std::atan2(m[1],m[4]),-std::asin(std::clamp(m[7],-limit,limit)),std::atan2(m[6],m[8])},180/pi));}
}
QString number_list(std::initializer_list<double> values,int decimals,char separator=' '){QString text;for(double value:values){if(!text.isEmpty())text+=separator;text+=QString::number(value,'f',decimals);}return text;}
// Google Earth Pro starts drawing at the distance the models had in the previous picture, which cuts off a model that comes nearer,
// and does not move a model whose bounds have left the view, which happens when a slow picture lets the camera run ahead by a few frames.
// Invisible triangles `reach` away from the origin widen the bounds of the model.
QByteArray collada(const ModelMesh& mesh,double reach){
    QByteArray bytes;QXmlStreamWriter xml(&bytes);auto open=[&](const char* name,std::initializer_list<std::pair<const char*,QString>> attributes={}){xml.writeStartElement(name);for(const auto& [key,value]:attributes)xml.writeAttribute(key,value);};auto close=[&](int count){while(count-->0)xml.writeEndElement();};
    auto id=[](const char* name,size_t i){return name+QString::number(i);};auto part=[](int material){return material==2?0:material;}; // The tail has the material of the body.
    // The colours of the Blender materials; Blender stores them linear.
    const auto& source=animation_template();auto color=[&](size_t k){const auto& material=source.blocks[named_id(source,"Material",material_names[k])];QString text;for(const char* channel:{"r","g","b"}){const double v=source.get<float>(material,channel);text+=QString::number(v<=.0031308?12.92*v:1.055*std::pow(v,1/2.4)-.055,'f',4)+' ';}return text+'1';};
    // The smooth shading of Blender: the normal of a vertex is that of the faces around it, weighted by their angles.
    auto vertices=mesh.vertices;std::vector<Vec3> normals(vertices.size());std::array<QString,4> triangles;std::array<int,4> counts{};
    auto direction=[](const Vec3& v){const double size=norm(v);return size>0?scale(v,1/size):Vec3{};};
    for(size_t f=0;f<mesh.faces.size();++f){const auto& face=mesh.faces[f];const size_t n=face.size(),k=size_t(part(mesh.materials.at(f)));Vec3 normal{};for(size_t i=2;i<n;++i)normal=add(normal,cross(sub(vertices[face[i-1]],vertices[face[0]]),sub(vertices[face[i]],vertices[face[0]])));normal=direction(normal);
        for(size_t i=0;i<n;++i){const auto& at=vertices[face[i]];const auto a=direction(sub(vertices[face[(i+n-1)%n]],at)),c=direction(sub(vertices[face[(i+1)%n]],at));normals[face[i]]=add(normals[face[i]],scale(normal,std::acos(std::clamp(a[0]*c[0]+a[1]*c[1]+a[2]*c[2],-1.,1.))));}
        for(size_t i=2;i<n;++i){for(auto v:{face[0],face[i-1],face[i]})triangles[k]+=QString::number(v)+' ';++counts[k];}}
    for(auto& normal:normals)normal=direction(normal);
    for(int axis=0;axis<3;++axis)for(double end:{-reach,reach}){for(int corner=0;corner<3;++corner){Vec3 v{};v[axis]=end;if(corner)v[(axis+corner)%3]=1e-4;triangles[0]+=QString::number(vertices.size())+' ';vertices.push_back(v);normals.push_back({0,0,1});}++counts[0];}
    xml.writeStartDocument();open("COLLADA",{{"xmlns","http://www.collada.org/2005/11/COLLADASchema"},{"version","1.4.1"}});
    open("asset");for(const char* date:{"created","modified"})xml.writeTextElement(date,"2000-01-01T00:00:00Z");open("unit",{{"name","meter"},{"meter","1"}});close(1);xml.writeTextElement("up_axis","Z_UP");close(1);
    open("library_effects");for(size_t k=0;k<4;++k)if(counts[k]){open("effect",{{"id",id("effect",k)}});open("profile_COMMON");open("technique",{{"sid","common"}});open("lambert");open("diffuse");xml.writeTextElement("color",color(k));close(5);}close(1);
    open("library_materials");for(size_t k=0;k<4;++k)if(counts[k]){open("material",{{"id",id("material",k)}});open("instance_effect",{{"url",id("#effect",k)}});close(2);}close(1);
    open("library_geometries");open("geometry",{{"id","body"}});open("mesh");
    for(const auto& [name,values]:{std::pair{QString("position"),&vertices},{QString("normal"),&normals}}){QString text;for(const auto& v:*values)text+=number_list({v[0],v[1],v[2]},6)+' ';open("source",{{"id",name}});open("float_array",{{"id",name+"_array"},{"count",QString::number(values->size()*3)}});xml.writeCharacters(text.trimmed());close(1);
        open("technique_common");open("accessor",{{"source",'#'+name+"_array"},{"count",QString::number(values->size())},{"stride","3"}});for(const char* axis:{"X","Y","Z"}){open("param",{{"name",axis},{"type","float"}});close(1);}close(3);}
    open("vertices",{{"id","vertices"}});open("input",{{"semantic","POSITION"},{"source","#position"}});close(1);open("input",{{"semantic","NORMAL"},{"source","#normal"}});close(2);
    for(size_t k=0;k<4;++k)if(counts[k]){open("triangles",{{"count",QString::number(counts[k])},{"material",id("surface",k)}});open("input",{{"semantic","VERTEX"},{"source","#vertices"},{"offset","0"}});close(1);xml.writeTextElement("p",triangles[k].trimmed());close(1);}close(3);
    open("library_visual_scenes");open("visual_scene",{{"id","scene"}});open("node",{{"id","node"}});open("instance_geometry",{{"url","#body"}});open("bind_material");open("technique_common");for(size_t k=0;k<4;++k)if(counts[k]){open("instance_material",{{"symbol",id("surface",k)},{"target",id("#material",k)}});close(1);}close(6);
    open("scene");open("instance_visual_scene",{{"url","#scene"}});close(2);xml.writeEndElement();xml.writeEndDocument();return bytes;
}
// The view of the Follow Camera of the Blender file: (3, -4, 2) times the size of the body away, 18/48 of the distance to either side.
// Distant land and sea flicker when Google Earth draws from nearer than about 8 m.
EarthView earth_view(const OutputContext& ctx){
    const double size=std::hypot(ctx.config.flight->length,settings_schema().numeric_value("structure.diameter",ctx.state.at("structure.diameter"))*.001);if(!std::isfinite(size)||size<=0)throw std::invalid_argument("Invalid animation camera bounds");
    const double blender=std::sqrt(29.)*size,distance=std::max(blender,15.);return {size,distance,std::max(least_view_angle,2*std::atan(blender*18/48/distance)*180/pi)};
}
QByteArray earth_animation(const OutputContext& ctx,const QString& title,const std::vector<EarthBody>& bodies,const EarthView& setting,const Vec3& location){
    const auto& samples=bodies.front().frames;const auto place=moved_llh(samples.front().llh,sub(location,samples.front().cg)),camera=llh_to_ecef(place);const auto lens=ground_lens(samples,.5*setting.size,location);
    // The Ground Camera zooms like that of the Blender file as far as Google Earth allows (`least_view_angle`).
    auto ground_angle=[&](size_t i){return std::clamp(2*std::atan(12/lens[i])*180/pi,least_view_angle,earth_view_angle);};
    const bool converted=bool(ctx.config.flight->height_datum);const auto geoid=converted?path_string(resource_directory()/"egm96_15.gtx"):QString{};auto height=[&](const Vec3& p){return converted?egm96_height(p[0],p[1],p[2],geoid):p[2];};
    QByteArray bytes;QXmlStreamWriter xml(&bytes);start_kml(xml,title,google_kml);xml.setAutoFormatting(false);auto text=[&](const char* name,double value,int decimals){xml.writeTextElement(name,QString::number(value,'f',decimals));};
    auto position=[&](const Vec3& p){text("longitude",p[1],9);text("latitude",p[0],9);text("altitude",height(p),4);};
    auto view=[&](bool ground,size_t i,double angle){
        const auto& p=ground?place:samples[i].llh;xml.writeStartElement(ground?"Camera":"LookAt");xml.writeTextElement(google_kml,"horizFov",QString::number(angle,'f',5));position(p);
        if(ground){const auto d=mul(ecef_to_ned(p),sub(llh_to_ecef(samples[i].llh),camera));text("heading",std::atan2(d[1],d[0])*180/pi,6);text("tilt",90-std::atan2(d[2],std::hypot(d[0],d[1]))*180/pi,6);}
        else{text("heading",std::atan2(-3.,4.)*180/pi,6);text("tilt",std::atan2(5.,2.)*180/pi,6);text("range",setting.distance,4);}
        xml.writeTextElement("altitudeMode","absolute");xml.writeEndElement();};
    auto pose=[&](size_t body,size_t i,const char* attribute){
        const auto& frame=bodies[body].frames[i];const auto& a=bodies[body].angles[i];const auto number=QString::number(body);
        xml.writeStartElement("Location");xml.writeAttribute(attribute,"location"+number);position(frame.llh);xml.writeEndElement();
        xml.writeStartElement("Orientation");xml.writeAttribute(attribute,"orientation"+number);text("heading",a[0],4);text("tilt",a[1],4);text("roll",a[2],4);xml.writeEndElement();};
    view(false,0,earth_view_angle);
    for(size_t k=0;k<bodies.size();++k){
        xml.writeStartElement("Placemark");xml.writeTextElement("name",bodies[k].name);xml.writeStartElement("Model");xml.writeTextElement("altitudeMode","absolute");pose(k,0,"id");xml.writeStartElement("Link");xml.writeTextElement("href",bodies[k].file);for(int i=0;i<3;++i)xml.writeEndElement();}
    // A clock of Google Earth (gx:Track, gx:TimeStamp) runs .1 to .5 ms apart from the camera of a tour, and a camera that flies has
    // another path than the bodies: a body followed at 100 m/s shakes by centimetres. The tour therefore puts the bodies and the camera
    // in their places and stands still until the next frame. For each picture Google Earth reads the places of the bodies .4 to .9 ms
    // before that of the camera. The camera follows by `camera_delay`, so a change between the two does not leave the bodies one place
    // behind. There are at most `most_places` a second.
    for(bool ground:{false,true}){
        xml.writeStartElement(google_kml,"Tour");xml.writeTextElement("name",ground?"Ground Camera":"Follow Camera");xml.writeStartElement(google_kml,"Playlist");
        auto fly=[&](size_t i,double duration,double angle){xml.writeStartElement(google_kml,"FlyTo");xml.writeTextElement(google_kml,"duration",QString::number(duration,'f',6));xml.writeTextElement(google_kml,"flyToMode","bounce");view(ground,i,angle);xml.writeEndElement();};
        auto wait=[&](double duration){xml.writeStartElement(google_kml,"Wait");xml.writeTextElement(google_kml,"duration",QString::number(duration,'f',6));xml.writeEndElement();};
        auto place_bodies=[&](size_t i){xml.writeStartElement(google_kml,"AnimatedUpdate");xml.writeTextElement(google_kml,"duration","0");xml.writeStartElement("Update");xml.writeTextElement("targetHref","");xml.writeStartElement("Change");for(size_t k=0;k<bodies.size();++k)pose(k,i,"targetId");for(int n=0;n<3;++n)xml.writeEndElement();};
        for(size_t i=0,next=0;i<samples.size();i=next){if(ctx.config.cancel&&ctx.config.cancel())throw Cancelled();
            next=i+1;while(next+1<samples.size()&&samples[next].time-samples[i].time<1/most_places-1e-6)++next;const double shown=next<samples.size()?samples[next].time-samples[i].time:0;
            place_bodies(i);wait(camera_delay);fly(i,0,ground?ground_angle(i):setting.angle);wait(std::max(shown-camera_delay,0.));}
        fly(samples.size()-1,1,earth_view_angle);place_bodies(samples.size()-1); // The field of view and the places stay in Google Earth after a tour.
        xml.writeEndElement();xml.writeEndElement();}
    xml.writeEndElement();xml.writeEndElement();xml.writeEndDocument();return bytes;
}
}
// The height is entered above the ground where the camera stands.
Vec3 ground_camera_location(const OutputContext& ctx){
    auto number=[&](const char* key){return settings_schema().numeric_value(key,ctx.state.at(key));};const double latitude=number("out.animation_camera_latitude"),longitude=number("out.animation_camera_longitude"),height=number("out.animation_camera_height"),site=site_height(ctx);
    if(latitude==0&&longitude==0)return {15,-15,site+height};// Not entered: beside the launch point.
    double ground=site;try{ground=coordinate_altitude(user_directory(),latitude,longitude,ctx.config.cancel);}catch(const Cancelled&){throw;}catch(const std::exception&){}// Offline, no elevation there or an unusable cache.
    const auto& launcher=*ctx.config.launcher;const auto ned=mul(launcher.site.ned,sub(llh_to_ecef({latitude,longitude,launcher.origin[2]+ground+height-site}),launcher.site.ecef));return {ned[1],ned[0],site-ned[2]};
}
void write_kmz(const OutputContext& ctx,const QString& path,const std::string& scope,const Vec3& camera_location){
    const bool payload=scope=="payload_hard";if(payload&&(!ctx.config.payload_flight||!ctx.available("payload_hard")))throw std::invalid_argument("Payload animation requires a separated payload trajectory");
    const int fps=int(settings_schema().numeric_value("out.animation_fps",ctx.state.at("out.animation_fps")));if(fps<1||fps>240)throw std::invalid_argument("Animation FPS outside 1..240");
    if((ctx.range(scope).second-ctx.range("hard").first)*fps>200*1024)throw std::invalid_argument("Animation exceeds 512 MiB; reduce animation FPS"); // About 2.5 KiB per frame before compression.
    std::vector<EarthBody> bodies;const auto times=frame_times(ctx,payload,fps);
    auto add=[&](Drawn part,const QString& name){bodies.push_back({name,name.toLower()+".dae",drawn_model(ctx,part),drawn_frames(ctx,part,times,fps),{}});set_earth_angles(bodies.back());};
    if(payload){add(Drawn::Payload,"Payload");add(Drawn::Vehicle,"Vehicle");}else add(Drawn::Whole,"Vehicle");
    const auto view=earth_view(ctx);double step=0;for(const auto& body:bodies)for(size_t i=1;i<body.frames.size();++i)step=std::max(step,norm(sub(body.frames[i].cg,body.frames[i-1].cg)));
    QByteArray bytes;{QBuffer buffer(&bytes);buffer.open(QIODevice::WriteOnly);QZipWriter zip(&buffer);zip.addFile("doc.kml",earth_animation(ctx,branch_caption(scope)+" Animation",bodies,view,camera_location));for(const auto& body:bodies)zip.addFile(body.file,collada(body.mesh,std::max(.26*view.distance,10*step*std::ceil(fps/most_places))));zip.close();if(zip.status()!=QZipWriter::NoError)throw std::runtime_error("Cannot create the KMZ file");}
    save_output_bytes(path,bytes);
}
void write_blend(const OutputContext& ctx,const QString& path,const std::string& scope,const Vec3& camera_location){const auto& schema=settings_schema();auto number=[&](const std::string& key){return schema.numeric_value(key,ctx.state.at(key));};
    next_pointer=first_pointer;bool payload=scope=="payload_hard";if(payload&&(!ctx.config.payload_flight||!ctx.available("payload_hard")))throw std::invalid_argument("Payload animation requires a separated payload trajectory");
    int fps=int(number("out.animation_fps"));if(fps<1||fps>240)throw std::invalid_argument("Animation FPS outside 1..240");double length=number(payload?"payload.structure.length":"structure.length")*.001,diameter=number(payload?"payload.structure.diameter":"structure.diameter")*.001;
    const auto& original=animation_template();Document doc=original;remove_template_ids(doc,{{"Object","OBLight"},{"Material","MAMaterial"}});strip_custom_properties(doc);
    const auto geometry=drawn_model(ctx,payload?Drawn::Payload:Drawn::Whole);
    // Frame cameras from the whole vehicle: payload-sized framing magnifies a small payload.
    double radius=payload?.5*std::hypot(ctx.config.flight->length,number("structure.diameter")*.001):.5*std::hypot(length,diameter);if(!std::isfinite(radius)||radius<=0)throw std::invalid_argument("Invalid animation camera bounds");
    const double camera_span=2*radius;
    for(auto& b:doc.blocks)if(doc.type(b)=="Mesh"&&string(b.bytes,doc.offset("ID","name[258]"))=="MERocket Mesh")replace_mesh(doc,b,geometry);
    if(payload)add_vehicle(doc,drawn_model(ctx,Drawn::Vehicle));
    // Bound the final keyframes before allocating/evaluating them, including the new lens channel.
    constexpr size_t budget=512*1024*1024;size_t fixed=17+1024*1024;for(const auto& block:doc.blocks){if(size_t(block.bytes.size())+32>budget-fixed)throw std::invalid_argument("Animation exceeds 512 MiB; reduce model size");fixed+=size_t(block.bytes.size())+32;}
    auto bounds=ctx.range(scope);if(payload)bounds.first=ctx.range("hard").first;
    double count=std::ceil((bounds.second-bounds.first)*fps)+1+(payload?2:0);size_t frameBytes=(payload?18:11)*doc.layout("BezTriple").size+(payload?2:1)*doc.layout("BPoint").size;if(!std::isfinite(count)||count<2)throw std::invalid_argument("Animation requires a finite nonempty trajectory");if(count>double((budget-fixed)/frameBytes))throw std::invalid_argument("Animation exceeds 512 MiB; reduce animation FPS");
    const auto times=frame_times(ctx,payload,fps);const auto samples=drawn_frames(ctx,payload?Drawn::Payload:Drawn::Whole,times,fps);double duration=samples.back().number;if(duration>std::numeric_limits<int32_t>::max())throw std::invalid_argument("Animation frame range overflow");int32_t last=std::max(2,int32_t(std::ceil(duration)));size_t channels=0,rocket_owner=0;uint64_t rocket_layers=0;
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
if(channels!=10)throw std::runtime_error("Incomplete animation template channels");if(payload)animate_vehicle(doc,samples,drawn_frames(ctx,Drawn::Vehicle,times,fps));
auto target=doc.blocks[named_id(doc,"Object","OBRocket")].pointer;
// Reach: how far the drawn assembly extends from the tracked CG point (the whole body either way).
double reach=1.2*length;
ground_camera(doc,original,samples,radius,reach,camera_location,target,ctx.config.cancel);
// The Follow Camera keeps a fixed offset from the CG point: its near clip is half the clearance to the assembly.
{auto& follow=doc.blocks[named_id(doc,"Camera","CAFollow Camera")];doc.set(follow,"clipsta",float(std::max(.1,.5*(norm(Vec3{3,-4,2})*camera_span-reach))));}
// The Follow Camera is the active camera; the Ground Camera stays available.
{auto follow=doc.blocks[named_id(doc,"Object","OBFollow Camera")].pointer;for(auto& b:doc.blocks)if(doc.type(b)=="Scene")doc.set(b,"*camera",follow);}
if(payload){track_payload(doc,target);text_field(doc,doc.blocks[named_id(doc,"Object","OBRocket")],"ID","name[258]","OBPayload");text_field(doc,doc.blocks[named_id(doc,"Mesh","MERocket Mesh")],"ID","name[258]","MEPayload Mesh");text_field(doc,doc.blocks[named_id(doc,"bAction","ACRocketAction")],"ID","name[258]","ACPayload Action");text_field(doc,doc.blocks[named_id(doc,"Object","OBFlight Path")],"ID","name[258]","OBPayload Flight Path");}
doc.write(path);
}
}

namespace polaris::desktop {
ModelMesh generated_payload_model(double length,double diameter){
    if(!std::isfinite(length)||!std::isfinite(diameter)||length<=0||diameter<=0)throw std::invalid_argument("Invalid payload cylinder dimensions");
    ModelMesh mesh;constexpr uint32_t sides=32;double radius=diameter*.5;
    for(double z:{0.,length})for(uint32_t i=0;i<sides;++i){double a=2*pi*i/sides;mesh.vertices.push_back({radius*std::cos(a),radius*std::sin(a),z});}
    std::vector<uint32_t> bottom,top;for(uint32_t i=0;i<sides;++i){auto next=(i+1)%sides;mesh.faces.push_back({i,next,sides+next,sides+i});bottom.push_back(sides-1-i);top.push_back(sides+i);}
    mesh.faces.push_back(bottom);mesh.faces.push_back(top);mesh.materials.resize(mesh.faces.size(),0);return mesh;
}
ModelMesh generated_model(double length,double diameter){ModelMesh mesh;double radius=diameter/2,nose_length=length*.2,tail_length=0,tail_radius=radius,thickness=std::max(diameter*.03,.001);int fin_count=4;std::string shape="cone";std::vector<std::array<double,2>> fin={{length*.3,radius},{length*.25,radius*2.4},{length*.1,radius*2.4},{length*.05,radius}};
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
}
