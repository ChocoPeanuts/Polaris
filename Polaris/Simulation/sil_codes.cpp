#include "Simulation/sil_codes.hpp"
#include "Native/data/sil/board/protocol.hpp"
#include "Simulation/fin_sets.hpp"
#include "GUI/state.hpp"
#include "Simulation/sil_source.hpp"
#include <set>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
namespace polaris::app {
namespace {
// The fields are JSON text; each case of a collection reads them again, so the last text of each field stays parsed.
std::shared_ptr<const Json> parsed(const Json& state,const char* key){
    static thread_local std::map<std::string,std::pair<std::string,std::shared_ptr<const Json>>> last;
    static const auto empty=std::make_shared<const Json>(Json::array());auto found=state.find(key);if(found==state.end()||!found->is_string()||found->get_ref<const std::string&>().empty())return empty;
    const auto& text=found->get_ref<const std::string&>();auto& entry=last[key];if(entry.second&&entry.first==text)return entry.second;
    auto value=Json::parse(text);if(!value.is_array())throw std::invalid_argument("#LOC_SIL_Error_Data");entry={text,std::make_shared<const Json>(std::move(value))};return entry.second;
}
std::shared_ptr<const Json> presets(const Json& state,const char* key,const char* kind){
    auto found=state.find(key);if(found!=state.end()&&found->is_string()&&!found->get_ref<const std::string&>().empty())return parsed(state,key);
    return std::shared_ptr<const Json>(std::shared_ptr<const Json>(),&resource_json("sil/presets.json").at(kind));
}
}
const std::vector<std::string>& sil_target_ids(){static const std::vector<std::string> ids={"main","second","separation","ignition","payload_parachute","tvc_x","tvc_y","payload_tvc_x","payload_tvc_y"};return ids;}
std::string sil_fin_target(bool payload,const std::string& set,int number){return std::string(payload?"payload_fin/":"fin/")+set+"/"+std::to_string(number);}
std::optional<SilSurface> sil_surface(const std::string& id){
    static const std::map<std::string,SilSurface> gimbals={{"tvc_x",{false,"",0}},{"tvc_y",{false,"",1}},{"payload_tvc_x",{true,"",0}},{"payload_tvc_y",{true,"",1}}};
    if(auto found=gimbals.find(id);found!=gimbals.end())return found->second;const bool payload=id.rfind("payload_fin/",0)==0;if(!payload&&id.rfind("fin/",0)!=0)return {};
    const size_t start=payload?12:4,end=id.rfind('/');if(end<=start||end+2!=id.size()||id.back()<'1'||id.back()>'8')return {};return SilSurface{payload,id.substr(start,end-start),id.back()-'1'};
}
int sil_target(const std::string& id){if(auto surface=sil_surface(id);surface&&!surface->set.empty())return SilFin;const auto& ids=sil_target_ids();auto found=std::find(ids.begin(),ids.end(),id);return found==ids.end()?-1:int(found-ids.begin());}
bool sil_servo(const Json& output){return sil_surface(sil_target(output.value("target",std::string{})))||output.value("method",std::string("servo"))=="servo";}
std::shared_ptr<const Json> sil_codes(const Json& state){return parsed(state,"sil.codes");}
std::shared_ptr<const Json> sil_boards(const Json& state){return presets(state,"sil.boards","boards");}
std::shared_ptr<const Json> sil_sensors(const Json& state){return presets(state,"sil.sensors","sensors");}
std::shared_ptr<const Json> sil_libraries(const Json& state){return std::make_shared<const Json>(sil_all_libraries(*parsed(state,"sil.libraries")));}
// One folder per library, named as its main header.
const Json& sil_polaris_libraries(){
    static const Json libraries=[]{
        namespace fs=std::filesystem;std::map<std::string,std::map<std::pair<bool,std::string>,std::string>> folders;const auto root=resource_directory()/"sil"/"libraries";
        for(const auto& entry:fs::recursive_directory_iterator(root))if(entry.is_regular_file()){
            const auto path=entry.path().lexically_relative(root);const auto folder=path.begin()->string(),name=path.lexically_relative(folder).generic_string();std::ifstream file(entry.path(),std::ios::binary);if(!file)throw std::runtime_error("SIL library missing");
            folders[folder][{name!=folder+".h",name}]=std::string(std::istreambuf_iterator<char>(file),{});}
        Json result=Json::array();for(const auto& [folder,files]:folders){Json item={{"id","polaris."+folder},{"name",folder},{"files",Json::array()}};for(const auto& [key,text]:files)item["files"].push_back({{"name",key.second},{"text",text}});result.push_back(std::move(item));}
        return result;}();
    return libraries;
}
Json sil_all_libraries(const Json& own){
    Json result=Json::array();for(const auto& item:own)if(!sil_find(sil_polaris_libraries(),item.at("id").get<std::string>()))result.push_back(item);
    for(const auto& item:sil_polaris_libraries()){auto* kept=sil_find(own,item.at("id").get<std::string>());if(!kept)result.push_back(item);else if(!kept->value("removed",false))result.push_back(*kept);}return result;
}
Json sil_own_libraries(const Json& all){
    Json result=Json::array();for(const auto& item:all){auto* original=sil_find(sil_polaris_libraries(),item.at("id").get<std::string>());if(!original||original->at("name")!=item.at("name")||original->at("files")!=item.at("files"))result.push_back(item);}
    for(const auto& item:sil_polaris_libraries())if(!sil_find(all,item.at("id").get<std::string>()))result.push_back({{"id",item.at("id")},{"removed",true}});return result;
}
std::string sil_library_folder(const std::string& name){
    std::string result=name;for(auto& c:result)if(!std::isalnum(static_cast<unsigned char>(c))&&c!='_'&&c!='.'&&c!='-')c='_';if(result.empty()||result.front()=='.'||result.back()=='.')result="library_"+result+"_";return result;
}
std::map<std::string,SilConflict> sil_library_conflicts(const Json& libraries,const Json& programs){
    auto lower=[](std::string text){for(auto& c:text)c=char(std::tolower(static_cast<unsigned char>(c)));return text;};auto name=[](const Json& item){return item.at("name").get<std::string>();};
    std::map<std::string,SilConflict> result;auto add=[&](const std::vector<const Json*>& items,const std::string& value){if(items.size()>1)for(size_t i=0;i<items.size();++i)result.try_emplace(items[i]->at("id").get<std::string>(),SilConflict{value,name(*items[i?0:1])});};
    std::map<std::string,std::vector<const Json*>> names,headers;std::set<std::string> wanted;
    auto read=[&](const Json& item){std::set<std::string> own;for(const auto& file:item.at("files"))own.insert(lower(name(file)));for(const auto& file:item.at("files"))for(const auto& header:sil_includes(file.at("text").get_ref<const std::string&>()))if(auto key=lower(header);!own.count(key))wanted.insert(key);return own;};
    for(const auto& program:programs)read(program);
    for(const auto& item:libraries){names[lower(name(item))].push_back(&item);wanted.insert(lower(name(item))+".h");for(const auto& file:read(item))headers[file].push_back(&item);}
    for(const auto& [key,items]:names)add(items,name(*items[0]));for(const auto& key:wanted)if(auto found=headers.find(key);found!=headers.end())for(const auto& file:found->second.front()->at("files"))if(lower(name(file))==key)add(found->second,name(file));return result;
}
const Json* sil_find(const Json& items,const std::string& id){for(const auto& item:items)if(item.value("id",std::string{})==id)return &item;return nullptr;}
std::vector<std::string> sil_active(const Json& state){
    std::vector<std::string> result;auto active=parsed(state,"sil.active");if(active->empty())return result;auto codes=sil_codes(state);
    for(const auto& code:*codes)if(std::find(active->begin(),active->end(),code.at("id"))!=active->end())result.push_back(code.at("id").get<std::string>());return result;
}
SilUse sil_use(const Json& state){
    SilUse use;auto codes=sil_codes(state);for(const auto& id:sil_active(state)){use.any=true;for(const auto& row:sil_find(*codes,id)->at("outputs")){int target=sil_target(row.value("target",std::string{}));if(target==SilFin)use.fins.insert(row.at("target").get<std::string>());else if(target>=0)use.targets[target]=true;}}return use;
}
std::string sil_without_sources(const Json& state){auto codes=*sil_codes(state);for(auto& code:codes)for(auto& file:code["files"])file["text"]="";return codes.dump();}
double sil_unit_scale(const std::string& unit){
    if(unit=="m/s2"||unit=="rad/s"||unit=="Pa"||unit=="degC"||unit=="m"||unit=="m/s")return 1.;
    if(unit=="g")return 9.80665;if(unit=="mg")return .00980665;
    if(unit=="deg/s")return pi/180.;if(unit=="mdps")return pi/180000.;
    if(unit=="hPa")return 100.;if(unit=="kPa")return 1000.;if(unit=="bar")return 100000.;
    throw std::invalid_argument("#LOC_SIL_Error_Data");
}
bool sil_gives(const Json& sensor,const char* quantity){for(const auto& row:sensor.value("outputs",Json::array()))if(row.value("quantity",std::string{})==quantity)return true;return false;}
const Json* sil_range(const Json& sensor,const std::string& quantity){auto ranges=sensor.find("ranges");if(ranges!=sensor.end())for(const auto& range:*ranges)if(quantity.rfind(range.at("value").get<std::string>()+"_",0)==0)return &range;return nullptr;}
bool sil_signal(const Json& part){auto type=part.value("type",std::string{});return type=="flight"||type=="separation";}
bool sil_card(const Json& part){return part.value("type",std::string{})=="sd";}
bool sil_oriented(const Json& part,const Json& sensors){
    if(sil_signal(part))return false;auto* sensor=sil_find(sensors,part.value("type",std::string{}));if(!sensor)return false;
    for(const auto& row:sensor->value("outputs",Json::array())){auto quantity=row.value("quantity",std::string{});if(quantity.rfind("accel",0)==0||quantity.rfind("gyro",0)==0)return true;}return false;
}
const std::vector<SilNose>& sil_noses(){static const std::vector<SilNose> noses={{"+X","+Y",{1,2,0},{1,1,1}},{"-X","+Y",{1,2,0},{1,-1,-1}},{"+Y","+Z",{2,0,1},{1,1,1}},{"-Y","+Z",{2,0,1},{1,-1,-1}},{"+Z","+X",{0,1,2},{1,1,1}},{"-Z","+X",{0,1,2},{1,-1,-1}}};return noses;}
const SilNose& sil_nose(const Json& part){auto id=part.value("nose",std::string("+Z"));const auto& noses=sil_noses();auto found=std::find_if(noses.begin(),noses.end(),[&](const SilNose& nose){return nose.id==id;});if(found==noses.end())throw std::invalid_argument("#LOC_SIL_Error_Data");return *found;}
std::array<double,9> sil_mount(const Json& part){
    const auto& nose=sil_nose(part);double angle=part.value("angle",0.)*pi/180,c=std::cos(angle),s=std::sin(angle);const double directions[3][3]={{c,s,0},{-s,c,0},{0,0,1}};
    std::array<double,9> rows{};for(int i=0;i<3;++i)for(int k=0;k<3;++k)rows[size_t(3*nose.axes[i]+k)]=nose.signs[i]*directions[i][k];return rows;
}
std::vector<SilPin> sil_part_pins(const Json& part,const Json& sensors){
    if(sil_signal(part))return {{"PIN",""}};if(!sil_card(part)&&!sil_find(sensors,part.value("type",std::string{})))return {};
    auto bus=part.value("bus",std::string{});auto pins=[&](std::initializer_list<const char*> roles){std::vector<SilPin> result;for(auto role:roles)result.push_back({role,bus+" "+role});return result;};
    if(bus.rfind("I2C",0)==0)return pins({"SDA","SCL"});if(bus.rfind("SPI",0)==0)return pins({"CS","SCK","MISO","MOSI"});if(bus.rfind("UART",0)==0)return pins({"TX","RX"});return {};
}
namespace {
// Every number of the part's preset is complete.
bool sil_part_ready(const Json& part,const Json& sensors){
    if(sil_signal(part)||sil_card(part))return true;const auto& sensor=*sil_find(sensors,part.at("type").get<std::string>());for(const char* key:{"delay_ms","baud","rate_hz"})if(sensor.contains(key)&&!sensor.at(key).is_number())return false;
    for(const auto& row:sensor.value("outputs",Json::array()))if(!row.value("scale",Json(1)).is_number()||!row.value("noise",Json(0)).is_number())return false;
    for(const auto& range:sensor.value("ranges",Json::array())){
        for(const char* key:{"register","bit","bits"})if(!range.value(key,Json()).is_number_integer())return false;const int bits=range.at("bits").get<int>();std::set<int> codes;if(range.at("bit").get<int>()+bits>8||range.at("steps").empty())return false;
        for(const auto& step:range.at("steps"))if(!step[0].is_number_integer()||step[0].get<int>()>=1<<bits||!codes.insert(step[0].get<int>()).second||!step[1].is_number()||step[1].get<double>()<=0)return false;}
    for(const auto& row:sensor.value("identity",Json::array()))if(!row.value("register",Json()).is_number()||!row.value("value",Json()).is_number())return false;return true;
}
}
int sil_default_pin(const Json& board,const std::string& role,const std::set<int>& used){
    for(const char* side:{"left","right"})for(const auto& pin:board.value(side,Json::array()))if(pin.value("number",Json()).is_number_integer()&&!used.count(pin.at("number").get<int>()))for(const auto& function:pin.value("functions",Json::array()))if(function==role)return pin.at("number").get<int>();return -1;
}
bool sil_board_has(const Json& board,int number){for(const char* side:{"left","right"})for(const auto& pin:board.value(side,Json::array()))if(pin.value("number",Json())==number)return true;return false;}
Json sil_problems(const Json& state){
    Json result=Json::array();auto codes=sil_codes(state);auto boards=sil_boards(state),sensors=sil_sensors(state);auto on=[&](const char* key){return state.value(key,false);};
    const bool payload=on("payload.enabled"),parts_on[]={on("para.enabled"),on("para.enabled")&&on("para.second_enabled"),payload,payload&&on("payload.engine.enabled"),payload&&on("payload.para.enabled")};
    auto fitted=[&](const SilSurface& surface){if(surface.payload&&!payload)return false;if(surface.set.empty())return surface.payload?on("payload.engine.enabled")&&on("payload.control.tvc_enabled"):on("control.tvc_enabled");
        const auto sets=fin_sets(state,surface.payload);for(const auto& set:*sets)if(set.at("id")==surface.set)return fin_value(set,"control").get<bool>()&&surface.index<fin_count(set);return false;};
    for(const auto& id:sil_active(state)){
        const auto& code=*sil_find(*codes,id);auto add=[&](const char* key,const char* list="",size_t index=0,const std::string& value={}){result.push_back({{"code",id},{"name",code.value("name",std::string{})},{"key",key},{"list",list},{"index",index},{"value",value}});};
        bool source=false;for(const auto& file:code.at("files"))source|=!file.at("name").get<std::string>().empty();if(!source)add("#LOC_SIL_Error_Source");
        if(code.at("body")=="payload"&&!payload)add("#LOC_SIL_Error_PayloadDisabled");
        const auto& outputs=code.at("outputs");std::set<std::string> targets;auto number=[](const Json& object,const char* key){return object.value(key,Json()).is_number();};// Unfinished input is kept as text.
        if(!number(code.at("power"),"on_s"))add("#LOC_SIL_Error_Value");
        if(outputs.size()>size_t(polaris_sil::surface_count))add("#LOC_SIL_Error_OutputLimit","outputs",size_t(polaris_sil::surface_count),std::to_string(polaris_sil::surface_count));// The board reports 32 rows.
        for(size_t i=0;i<outputs.size();++i){int target=sil_target(outputs[i].value("target",std::string{}));if(target<0){add("#LOC_SIL_Error_Output","outputs",i);continue;}const auto name=outputs[i].at("target").get<std::string>();const auto surface=sil_surface(name);if(surface?!fitted(*surface):!parts_on[target])add("#LOC_SIL_Error_TargetDisabled","outputs",i);if(!targets.insert(name).second)add("#LOC_SIL_Error_TargetTwice","outputs",i);
            if(!sil_surface(target)&&(!number(outputs[i],"delay_ms")||(sil_servo(outputs[i])&&!number(outputs[i],"angle"))))add("#LOC_SIL_Error_Value","outputs",i);}
        auto board=sil_find(*boards,code.value("board",std::string{}));if(!board){add("#LOC_SIL_Error_Board");continue;}
        for(size_t i=0;i<outputs.size();++i)if(!outputs[i].value("pin",Json()).is_number_integer()||!sil_board_has(*board,outputs[i].at("pin").get<int>()))add("#LOC_SIL_Error_Pin","outputs",i);
        const auto& parts=code.at("parts");for(size_t i=0;i<parts.size();++i){
            auto pins=sil_part_pins(parts[i],*sensors);if(pins.empty()||!sil_part_ready(parts[i],*sensors)){add("#LOC_SIL_Error_Part","parts",i);continue;}
            auto given=parts[i].value("pins",Json::object());bool missing=false;for(const auto& pin:pins){auto value=given.value(pin.role,Json());missing|=!value.is_number_integer()||!sil_board_has(*board,value.get<int>());}if(missing)add("#LOC_SIL_Error_Pin","parts",i);
            if(pins[0].role=="SDA"&&!parts[i].value("address",Json()).is_number_integer())add("#LOC_SIL_Error_Address","parts",i);
            if(!parts[i].value("angle",Json(0)).is_number()||(!parts[i].value("failure",std::string{}).empty()&&!number(parts[i],"failure_s")))add("#LOC_SIL_Error_Value","parts",i);
        }
    }
    return result;
}
}
