#include "Simulation/fin_sets.hpp"
#include "Simulation/request.hpp"
#include <algorithm>
#include <map>
namespace polaris::app {
const StateSchema& fin_schema(){static const StateSchema schema(resource_json("settings_schema.json").at("fin_set"));return schema;}
const char* fin_list_key(bool payload){return payload?"payload.structure.fins":"structure.fins";}
namespace {
Json fin_list(const std::string& text){
    auto value=Json::parse(text);if(!value.is_array())throw std::invalid_argument("Invalid fin sets");
    for(const auto& set:value)if(!set.is_object()||!set.contains("id")||!set.at("id").is_string())throw std::invalid_argument("Invalid fin sets");return value;
}
const Json* find_set(const Json& sets,const std::string& id){for(const auto& set:sets)if(set.at("id")==id)return &set;return nullptr;}
}
const char* fin_off_key(bool payload){return payload?"payload.structure.fins_off":"structure.fins_off";}
namespace {
// The sets that are switched off, as they were entered.
Json waiting_sets(const Json& state,bool payload){if(auto found=state.find(fin_off_key(payload));found!=state.end()&&found->is_string())try{return fin_list(found->get<std::string>());}catch(const std::exception&){}return Json::array();}
}
const std::vector<std::string>& fin_set_ids(){static const std::vector<std::string> ids={"lower","upper"};return ids;}
const char* fin_set_title(const std::string& id){return id=="lower"?"#LOC_Common_LowerFins_Title":"#LOC_Common_UpperFins_Title";}
std::shared_ptr<const Json> fin_sets(const Json& state,bool payload){
    // Every case of a collection reads the same text again.
    static thread_local std::pair<std::string,std::shared_ptr<const Json>> last[2];static const auto none=std::make_shared<const Json>(Json::array());
    auto found=state.find(fin_list_key(payload));if(found==state.end()||!found->is_string()||found->get_ref<const std::string&>().empty())return none;
    const auto& text=found->get_ref<const std::string&>();auto& entry=last[payload];if(entry.second&&entry.first==text)return entry.second;
    const auto given=fin_list(text);Json sets=Json::array();for(const auto& id:fin_set_ids())if(auto* set=find_set(given,id))sets.push_back(*set);
    entry={text,std::make_shared<const Json>(std::move(sets))};return entry.second;
}
bool fin_sets_unread(const Json& state,bool payload){auto found=state.find(fin_list_key(payload));if(found==state.end()||!found->is_string())return false;try{return Json::parse(found->get<std::string>()).size()!=fin_sets(state,payload)->size();}catch(const std::exception&){return true;}}
Json fin_changes(const Json& state,bool payload,const Json& sets){
    const auto waiting=waiting_sets(state,payload);Json off=Json::array();
    const auto on=fin_sets(state,payload);for(const auto& id:fin_set_ids()){if(find_set(sets,id))continue;auto* set=find_set(*on,id);if(!set)set=find_set(waiting,id);if(set)off.push_back(*set);}
    return {{fin_list_key(payload),sets.dump()},{fin_off_key(payload),off.dump()}};
}
Json fin_switch(const Json& state,bool payload,const std::string& id,bool on){
    const auto held=fin_sets(state,payload);Json sets=Json::array();for(const auto& each:fin_set_ids()){
        if(each!=id){if(auto* set=find_set(*held,each))sets.push_back(*set);continue;}if(!on)continue;
        Json added={{"id",id}};const auto waiting=waiting_sets(state,payload);if(auto* set=find_set(waiting,id))added=*set;
        if(auto* set=find_set(*held,id))added=*set;sets.push_back(std::move(added));}
    return fin_changes(state,payload,sets);
}
Json fin_value(const Json& set,const std::string& field){auto found=set.find(field);return found==set.end()?fin_schema().field(field).at("default"):*found;}
double fin_number(const Json& set,const std::string& field){return fin_schema().numeric_value(field,fin_value(set,field));}
int fin_count(const Json& set){try{return int(fin_number(set,"count"));}catch(const std::exception&){return 0;}}
std::optional<FinKey> fin_key(const std::string& key){
    for(bool payload:{false,true}){const std::string list=std::string(fin_list_key(payload))+"/";if(key.rfind(list,0)!=0)continue;
        const auto end=key.rfind('/');if(end<list.size())return {};return FinKey{payload,key.substr(list.size(),end-list.size()),key.substr(end+1)};}return {};
}
std::string fin_key(bool payload,const std::string& id,const std::string& field){return std::string(fin_list_key(payload))+"/"+id+"/"+field;}
bool has_setting(const Json& state,const std::string& key){auto fin=fin_key(key);return fin?fin_schema().has_field(fin->field)&&std::find(fin_set_ids().begin(),fin_set_ids().end(),fin->id)!=fin_set_ids().end():state.contains(key);}
std::string setting_store(const Json& state,const std::string& key){auto fin=fin_key(key);return !fin?key:find_set(*fin_sets(state,fin->payload),fin->id)?fin_list_key(fin->payload):fin_off_key(fin->payload);}
bool setting_defined(const StateSchema& schema,const std::string& key){auto fin=fin_key(key);return fin?fin_schema().has_field(fin->field):schema.has_field(key);}
const Json& setting_field(const StateSchema& schema,const std::string& key){auto fin=fin_key(key);return fin?fin_schema().field(fin->field):schema.field(key);}
Json setting_value(const Json& state,const std::string& key){
    auto fin=fin_key(key);if(!fin)return state.at(key);auto sets=fin_sets(state,fin->payload);if(auto* set=find_set(*sets,fin->id))return fin_value(*set,fin->field);
    const auto waiting=waiting_sets(state,fin->payload);auto* set=find_set(waiting,fin->id);return fin_value(set?*set:Json::object(),fin->field);
}
double setting_number(const StateSchema& schema,const Json& state,const std::string& key){auto fin=fin_key(key);return fin?fin_schema().numeric_value(fin->field,setting_value(state,key)):schema.numeric_value(key,state.at(key));}
void set_setting(Json& state,const std::string& key,const Json& value){
    auto fin=fin_key(key);if(!fin){state[key]=value;return;}auto sets=*fin_sets(state,fin->payload);for(auto& set:sets)if(set.at("id")==fin->id){set[fin->field]=value;state[fin_list_key(fin->payload)]=sets.dump();return;}
    auto waiting=waiting_sets(state,fin->payload);if(!find_set(waiting,fin->id))waiting.push_back({{"id",fin->id}});for(auto& set:waiting)if(set.at("id")==fin->id)set[fin->field]=value;state[fin_off_key(fin->payload)]=waiting.dump();
}
ShapeUse shape_use(const Json& state,bool payload){
    auto use=[&](const char* what){return state.value(std::string(payload?"payload.aero.":"aero.")+what+"_source",std::string{})=="Shape";};return {use("cd"),use("cna"),use("cp"),use("damping")};
}
bool fin_used(const Json& set){return fin_value(set,"control")==true||fin_count(set)==2||fin_count(set)==0;}
BodyShape body_shape(const StateSchema& schema,const Json& state,bool payload,double front,bool shape){
    const std::string prefix=payload?"payload.structure.":"structure.";auto m=[&](const char* key){return schema.length_metres(prefix+key,state.at(prefix+key));};
    BodyShape b;b.length=front;b.diameter=m("diameter");b.tail_length=m("tail_length");b.tail_diameter=m("tail_diameter");b.nose_diameter=b.diameter;
    if(shape){static const std::map<std::string,int> shapes={{"cone",0},{"ogive",1},{"parabolic",2},{"ellipse",3}};
        b.nose_shape=shapes.at(state.at(prefix+"nose_shape").get<std::string>());b.nose_diameter=m("nose_diameter");b.nose_length=m("nose_length");}
    else if(b.tail_length>front||b.tail_diameter>b.diameter)b.tail_length=0;
    const double length=m("length");const auto sets=fin_sets(state,payload);
    for(size_t i=0;i<sets->size();++i){const auto& set=(*sets)[i];if(!shape&&!fin_used(set))continue;auto f=[&](const char* key){const auto value=fin_value(set,key);try{return fin_schema().numeric_value(key,value)*(fin_schema().field(key).value("unit",std::string{})=="mm"?1e-3:1);}catch(const std::invalid_argument&){throw std::invalid_argument(input_error_prefix+fin_key(payload,set.at("id").get<std::string>(),key));}};
        FinShape fin;fin.entry=i;fin.count=int(f("count"));fin.thickness=f("thickness");fin.root=f("root");fin.tip=f("tip");fin.span=f("span");fin.azimuth=f("azimuth")*(pi/180);
        fin.offset=f("position");if(fin_value(set,"position_base")=="Nose")fin.offset=length-fin.offset;
        if(fin_value(set,"trailing_mode")=="angle"){const double angle=f("trailing_angle");fin.trailing=angle==90?0:-fin.span/std::tan(angle*(pi/180));}else fin.trailing=f("trailing");
        b.fins.push_back(fin);}
    try{check_shape(b);}catch(const ShapeError& e){
        const size_t at=e.fin>=0?b.fins[size_t(e.fin)].entry:0;const bool angle=e.fin>=0&&e.field=="trailing"&&fin_value((*sets)[at],"trailing_mode")=="angle";
        throw std::invalid_argument(input_error_prefix+(e.fin>=0?fin_key(payload,(*sets)[at].at("id").get<std::string>(),angle?"trailing_angle":e.field):prefix+e.field));}
    return b;
}
std::optional<BodyFront> body_front(const StateSchema& schema,const Json& state,bool payload){
    auto m=[&](const char* key){return schema.length_metres(key,state.at(key));};
    try{
        if(payload){const double length=m("payload.structure.length");return BodyFront{length,length,{},false};}
        BodyFront r{m("structure.length"),m("structure.length"),{},false};if(state.at("payload.enabled")!=true)return r;
        try{const double top=m("payload.structure.length");double mount=m("payload.mount_position");if(state.at("payload.mount_position_base")=="Nose")mount=r.length-mount;
            r.mount=mount;r.exposed=mount+top>=r.length*.99;if(r.exposed&&mount>0&&mount<r.length)r.end=mount;}catch(const std::exception&){}
        return r;
    }catch(const std::exception&){return {};}
}
}
