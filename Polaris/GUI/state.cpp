#include "GUI/state.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <locale>
#include <sstream>
#include <random>
#include <set>
#include <iomanip>
namespace polaris::app {
namespace {
const std::map<std::string,std::vector<std::string>> profiles={
    {"cache",{"startup"}},{"settings",{"save"}},{"export",{"export"}},{"single",{"single","case_mode"}},
    {"grid_case",{"single","case_mode"}},{"monte_carlo_case",{"montecarlo","case_mode"}}};
std::string lowered(std::string value){auto space=[](unsigned char c){return std::isspace(c)!=0;};value.erase(value.begin(),std::find_if_not(value.begin(),value.end(),space));value.erase(std::find_if_not(value.rbegin(),value.rend(),space).base(),value.end());std::transform(value.begin(),value.end(),value.begin(),[](unsigned char c){return char(std::tolower(c));});return value;}
bool simulation(const std::string& p){return p=="single"||p=="grid_case"||p=="monte_carlo_case";}
}
StateSchema::StateSchema(Json schema):schema_(std::make_shared<const Json>(std::move(schema))){
    if(schema_->at("format")!="polaris.settings-schema/1"||!schema_->at("fields").is_object())throw std::invalid_argument("Invalid settings schema");
    for(auto it=fields().begin();it!=fields().end();++it){const auto& scopes=it.value().at("state_scope");if(!scopes.is_array())throw std::invalid_argument("Invalid state scope: "+it.key());}
    auto index=std::make_shared<std::unordered_map<std::string,const Json*>>();index->reserve(fields().size());for(auto it=fields().begin();it!=fields().end();++it)index->emplace(it.key(),&it.value());field_index_=std::move(index);
}
const Json& StateSchema::field(const std::string& key)const{auto it=field_index_->find(key);return it==field_index_->end()?fields().at(key):*it->second;}
std::string position_reference(const Json& value,const std::string& key){if(value.is_string()){auto text=lowered(value.get<std::string>());if(text=="tail")return "Tail";if(text=="nose")return "Nose";}throw std::invalid_argument("Invalid position reference: "+key);}
Json StateSchema::filter(const Json& state,const std::string& raw_profile,const Json& case_values) const{
    auto profile=lowered(raw_profile);auto selected=profiles.find(profile);if(selected==profiles.end())throw std::invalid_argument("Unknown state profile: "+profile);
    Json result=Json::object();if(!state.is_object())return simulation(profile)?Json{{"sim.mode","Single"}}:result;auto& result_fields=result.get_ref<Json::object_t&>();result_fields.reserve(state.size());
    auto eligible=[&](const Json& field){for(const auto& scope:field.at("state_scope"))for(const auto& s:selected->second)if(scope==s)return true;return false;};
    const auto& definitions=fields();for(auto it=state.begin();it!=state.end();++it){
        const std::string& name=it.key();auto found=field_index_->find(name);if(found==field_index_->end()||!eligible(*found->second))continue;const auto& field=*found->second;
        auto value=it.value();if(profile=="grid_case"&&case_values.is_object()){
            const char* key=it.key()=="wind.single_direction"?"wind_direction_deg":it.key()=="wind.single_speed"?"wind_speed_m_s":nullptr;
            if(key&&case_values.contains(key)&&!case_values.at(key).is_null())value=case_values.at(key);
        }
        if(field.value("base_selector",false)&&value.is_string()){auto base=lowered(value.get<std::string>());if(base=="tail"||base=="nose")value=position_reference(value,name);}if(field.at("type")=="bool"&&!value.is_boolean())throw std::invalid_argument("Expected boolean: "+name);result_fields.emplace_back(name,std::move(value));
    }
    if(simulation(profile)&&eligible(definitions.at("sim.mode")))result["sim.mode"]="Single";
    return result;
}
bool StateSchema::in_profile(const std::string& key,const std::string& profile) const{
    for(const auto& scope:profiles.at(profile))if(in_scope(key,scope))return true;return false;
}
bool StateSchema::known_choice(const Json& field,const Json& value) const{
    auto choices=field.find("choices");if(choices==field.end())return true;const auto text=value.is_string()?value.get<std::string>():value.dump();
    for(const auto& choice:*choices)if((choice.is_string()?choice.get<std::string>():choice.dump())==text)return true;return false;
}
Json StateSchema::readable(const Json& saved,const std::string& profile) const{
    auto values=filter(saved,profile);Json::object_t result;result.reserve(values.size());
    // A value of another kind is damage: the caller sets the file aside. A text that holds a list is read once here, with the kind of its default.
    for(auto it=values.begin();it!=values.end();++it){
        const auto& item=field(it.key());const auto& value=it.value();const bool text=item.at("type")=="str";if(value.is_structured()||(text&&!value.is_string()))throw std::invalid_argument("Invalid value: "+it.key());
        if(!text||value.get_ref<const std::string&>().empty())continue;const auto standard=item.value("default",std::string{});if(standard.empty()||(standard[0]!='['&&standard[0]!='{'))continue;
        if(Json::parse(value.get_ref<const std::string&>()).type()!=Json::parse(standard).type())throw std::invalid_argument("Invalid value: "+it.key());
    }
    for(auto it=values.begin();it!=values.end();++it)if(known_choice(field(it.key()),it.value()))result.emplace_back(it.key(),it.value());return Json(std::move(result));
}
std::vector<std::string> StateSchema::missing(const Json& saved,const std::string& profile) const{
    const auto found=readable(saved,profile);std::vector<std::string> result;for(auto it=fields().begin();it!=fields().end();++it)if(in_profile(it.key(),profile)&&!found.contains(it.key()))result.push_back(it.key());return result;
}
Json StateSchema::complete(const Json& saved,const std::string& profile,const Json& defaults) const{
    Json::object_t result;result.reserve(fields().size());for(auto it=fields().begin();it!=fields().end();++it)if(in_profile(it.key(),profile))result.emplace_back(it.key(),defaults.at(it.key()));
    Json values(std::move(result));values.update(readable(saved,profile));return values;
}
Json StateSchema::extract(const Json& data,const std::filesystem::path& source,StateImportScope scope) const{
    if(!data.is_object()||!data.contains("polaris_gui")||data.at("polaris_gui")!=true||!data.contains("state")||!data.at("state").is_object())throw std::invalid_argument("Invalid Polaris GUI export");
    std::string profile="settings";
    if(data.contains("state_contract")&&data.at("state_contract").is_object()){
        auto p=lowered(data.at("state_contract").value("profile",std::string{}));if(simulation(p))profile=p;
    }
    auto result=filter(data.at("state"),profile,data.value("case_values",Json::object()));
    if(!source.empty()&&simulation(profile))for(const char* key:{"engine.thrust_file","wind.file","aero.cd_file","aero.cna_file","aero.cp_file","payload.engine.thrust_file","payload.aero.cd_file","payload.aero.cna_file","payload.aero.cp_file"}){
        if(!result.contains(key)||!result.at(key).is_string())continue;auto text=result.at(key).get<std::string>();if(text.empty())continue;
        auto file=input_path(text,std::filesystem::absolute(source).parent_path());if(!file.empty())result[key]=std::filesystem::weakly_canonical(file).u8string();
    }
    if(scope==StateImportScope::Settings&&simulation(profile))result=filter(result,"settings");
    // An export leaves out the saved file paths (they rarely exist on another computer): each is imported empty, so a File source asks for its file.
    if(data.value("state_profile",std::string{})=="export")for(const auto& [key,field]:*field_index_){if(field->at("type")!="path"||result.contains(key))continue;bool saved=false;for(const auto& s:field->at("state_scope"))saved|=s=="save";if(saved)result[key]="";}
    return result;
}
Json StateSchema::payload(const Json& state,const std::string& version,const std::string& raw_profile,const std::string& mode,const Json& id,const Json& cases) const{
    auto p=lowered(raw_profile);Json out={{"polaris_gui",true},{"version",version},{"state",filter(state,p,cases)}};if(p=="export")out["state_profile"]="export";
    if(simulation(p)){
        out["state_contract"]={{"version",schema_->at("state_contract_version")},{"purpose","simulation_case"},{"profile",p},{"mode",mode.empty()?p:mode},{"case_id",id}};
        if(!cases.empty())out["case_values"]=cases;
    }
    return out;
}
double StateSchema::numeric_value(const std::string& key,const Json& value) const{
    const auto& spec=field(key);auto type=spec.at("type").get<std::string>();if(type!="float"&&type!="int")throw std::invalid_argument("Not a numeric field: "+key);
    double number;
    if(spec.contains("blank")&&value.is_string()&&value.get_ref<const std::string&>().find_first_not_of(" \t")==std::string::npos)return spec.at("blank").get<double>();// An input that may be left empty.
    if(value.is_number())number=value.get<double>();
    else if(value.is_string()){
        std::istringstream stream(value.get<std::string>());stream.imbue(std::locale::classic());stream>>number;
        if(!stream||!(stream>>std::ws).eof())throw std::invalid_argument("Invalid numeric field: "+key);
    }else throw std::invalid_argument("Invalid numeric field: "+key);
    if(!std::isfinite(number)||(type=="int"&&std::floor(number)!=number))throw std::invalid_argument("Invalid numeric range: "+key);
    if(spec.contains("min")&&!spec.at("min").is_null()&&number<spec.at("min").get<double>())throw std::invalid_argument("Below minimum: "+key);
    if(spec.contains("max")&&!spec.at("max").is_null()&&number>spec.at("max").get<double>())throw std::invalid_argument("Above maximum: "+key);
    return number;
}
double StateSchema::length_metres(const std::string& key,const Json& value) const{
    auto unit=field(key).value("unit",std::string{});double n=numeric_value(key,value);
    if(unit=="mm")return 1.0e-3*n;if(unit=="m")return n;throw std::invalid_argument("Not a length field: "+key);
}
const StateSchema& settings_schema(){static const StateSchema schema(resource_json("settings_schema.json"));return schema;}
bool StateSchema::in_scope(const std::string& key,const std::string& scope) const{
    if(!has_field(key))return false;for(const auto& s:field(key).at("state_scope"))if(s==scope)return true;return false;
}
Json StateSchema::defaults(const std::string& now,const std::string& downloads) const{
    Json::object_t result;result.reserve(fields().size());for(auto it=fields().begin();it!=fields().end();++it){
        const auto& field=it.value();
        if(field.contains("default"))result.emplace_back(it.key(),field.at("default"));
        else {auto factory=field.at("default_factory").get<std::string>();
            if(factory=="now_datetime")result.emplace_back(it.key(),now);
            else if(factory=="downloads_dir")result.emplace_back(it.key(),downloads);
            else throw std::invalid_argument("Unknown default factory: "+factory);}
    }return Json(std::move(result));
}
}

namespace polaris::app {
namespace {
std::optional<double> history_number(const Json& value){
    if(value.is_number())return value.get<double>();
    if(!value.is_string())return {};
    std::istringstream stream(value.get<std::string>());stream.imbue(std::locale::classic());double number;
    if(!(stream>>number)||!(stream>>std::ws).eof()||!std::isfinite(number))return {};return number;
}
}
HistoryJournal::HistoryJournal(const StateSchema& schema,size_t limit):limit_(std::max(size_t(1),limit)){
    for(auto it=schema.fields().begin();it!=schema.fields().end();++it)if(schema.in_scope(it.key(),"history")){keys_.push_back(it.key());auto type=it.value().at("type");if(type=="float"||type=="int")numeric_keys_.insert(it.key());}
}
Json HistoryJournal::snapshot(const Json& values)const{
    Json::object_t out;if(!values.is_object())return Json(std::move(out));out.reserve(keys_.size());
    std::unordered_map<std::string_view,const Json*> index;index.reserve(values.size());
    for(auto it=values.begin();it!=values.end();++it)index.emplace(it.key(),&it.value());
    for(const auto& key:keys_){auto found=index.find(key);if(found!=index.end())out.emplace_back(key,*found->second);}
    return Json(std::move(out));
}
void HistoryJournal::reset(const Json& state){entries_.clear();edits_.clear();position_=0;committed_=snapshot(state);}
void HistoryJournal::begin_edit(const std::string& key){if(std::find(keys_.begin(),keys_.end(),key)!=keys_.end())edits_.insert(key);}
bool HistoryJournal::finish_edit(const std::string& key,const Json& state){if(!edits_.erase(key))return false;return commit(committed_,state,key);}
bool HistoryJournal::commit(const Json& before,const Json& after,const std::string& target){
    // Diff from the journal's last committed state, including any pending edit exactly once.
    auto first=committed_.empty()?snapshot(before):committed_,last=snapshot(after);HistoryEntry entry{Json::object(),Json::object(),"",quick};committed_=last;edits_.clear();
    for(const auto& key:keys_){auto old=first.value(key,Json(nullptr)),value=last.value(key,Json(nullptr));if(old==value)continue;
        if(numeric_keys_.count(key)){auto a=history_number(old),b=history_number(value);if(a&&b&&*a==*b)continue;}
        entry.before[key]=old;entry.after[key]=value;
    }
    if(entry.before.empty())return false;if(entry.after.contains(target))entry.target=target;
    entries_.erase(entries_.begin()+position_,entries_.end());entries_.push_back(std::move(entry));
    // SIL programs are kept as whole texts, so the size is limited as well as the number of steps.
    constexpr size_t byte_limit=64*1024*1024;auto bytes=[](const HistoryEntry& step){size_t size=0;for(const auto* side:{&step.before,&step.after})for(const auto& value:*side)if(value.is_string())size+=value.get_ref<const std::string&>().size();return size;};
    size_t first_kept=entries_.size()>limit_?1:0,size=0;for(size_t i=entries_.size();i-->first_kept;){size+=bytes(entries_[i]);if(size>byte_limit&&i+1<entries_.size()){first_kept=i+1;break;}}
    entries_.erase(entries_.begin(),entries_.begin()+first_kept);position_=entries_.size();return true;
}
std::optional<HistoryEntry> HistoryJournal::undo(){if(!can_undo())return {};edits_.clear();auto e=entries_[--position_];for(auto it=e.before.begin();it!=e.before.end();++it)committed_[it.key()]=it.value();return e;}
std::optional<HistoryEntry> HistoryJournal::redo(){if(!can_redo())return {};edits_.clear();auto e=entries_[position_++];for(auto it=e.after.begin();it!=e.after.end();++it)committed_[it.key()]=it.value();return e;}
Json HistoryJournal::cache_snapshot(const Json& live)const{Json result=live;if(!edits_.empty())for(auto it=committed_.begin();it!=committed_.end();++it)result[it.key()]=it.value();return result;}
}

namespace polaris::app {
namespace {
std::string uuid(){std::random_device random;unsigned char b[16];for(auto& v:b)v=static_cast<unsigned char>(random());b[6]=(b[6]&15)|64;b[8]=(b[8]&63)|128;std::ostringstream out;out<<std::hex<<std::setfill('0');for(size_t i=0;i<16;++i){if(i==4||i==6||i==8||i==10)out<<'-';out<<std::setw(2)<<unsigned(b[i]);}return out.str();}
}
StateStore::StateStore(StateSchema schema):schema_(std::move(schema)){}
size_t StateStore::index(const std::string& id)const{for(size_t i=0;i<slots_.size();++i)if(slots_[i].at("id")==id)return i;throw std::invalid_argument("Unknown save slot: "+id);}
bool valid_slot_id(const std::string& id){return !id.empty()&&id.size()<=64&&std::all_of(id.begin(),id.end(),[](unsigned char c){return std::isalnum(c)||c=='-';});}
void StateStore::restore(const Json& saved,const std::string& selected){
    Json slots=Json::array();std::set<std::string> ids;
    for(const auto& slot:saved){
        auto id=slot.value("id",std::string{});if(!valid_slot_id(id)||!ids.insert(id).second)continue;
        auto name=slot.value("name",std::string{});if(name.empty())name="Save "+std::to_string(slots.size()+1);
        slots.push_back({{"id",id},{"name",name},{"version",slot.value("version",std::string{})},{"state",slot.at("state")},{"newer",slot.value("newer",Json::object())}});
    }
    for(auto it=slots.begin();it!=slots.end();++it)if(it->at("id")==debug_id){std::rotate(slots.begin(),it,it+1);break;}
    slots_=std::move(slots);selected_=ids.count(selected)?selected:std::string{};
}
std::string StateStore::add(const std::string& name,const Json& state,const Json& newer){if(name.empty())throw std::invalid_argument("Save name is empty");auto id=uuid();slots_.push_back({{"id",id},{"name",name},{"version",application_version},{"state",schema_.filter(state,"settings")},{"newer",newer}});selected_=id;return id;}
std::string StateStore::duplicate(const std::string& source,const std::string& name){if(name.empty())throw std::invalid_argument("Save name is empty");auto slot=slots_[index(source)];auto id=uuid();slot["id"]=id;slot["name"]=name;slots_.push_back(std::move(slot));selected_=id;return id;}
void StateStore::add_debug(const std::string& name,const Json& state){if(!has_debug())slots_.insert(slots_.begin(),Json{{"id",debug_id},{"name",name},{"version",application_version},{"state",schema_.filter(state,"settings")}});}
void StateStore::overwrite(const std::string& id,const Json& state,const Json& newer){auto& slot=slots_[index(id)];slot["newer"]=newer;slot["state"]=schema_.filter(state,"settings");slot["version"]=application_version;}
void StateStore::rename(const std::string& id,const std::string& name){if(id==debug_id)return;if(name.empty())throw std::invalid_argument("Save name is empty");slots_[index(id)]["name"]=name;}
void StateStore::remove(const std::string& id){if(id==debug_id)return;auto i=index(id);slots_.erase(slots_.begin()+i);if(selected_==id)selected_.clear();}
void StateStore::move(const std::string& id,size_t target){if(id==debug_id||(target==0&&has_debug()))return;auto i=index(id);if(target>=slots_.size())throw std::out_of_range("Save target index");auto slot=slots_[i];slots_.erase(slots_.begin()+i);slots_.insert(slots_.begin()+target,std::move(slot));}
Json StateStore::load(const std::string& id,const Json& defaults)const{return schema_.complete(slots_[index(id)].at("state"),"settings",defaults);}
void StateStore::select(const std::string& id){if(!id.empty())index(id);selected_=id;}
void replace_json(const std::filesystem::path& file,const Json& value){write_bytes(file,value.dump()+'\n',FileMode::Replace);}
}
