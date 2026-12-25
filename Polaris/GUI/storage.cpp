#include "GUI/storage.hpp"
#include "Launcher/package.hpp"
#include "Simulation/environment.hpp"
#include "Simulation/fin_sets.hpp"
#include "Simulation/sil_codes.hpp"
#include <QDateTime>
#include <QVersionNumber>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDirIterator>
#include <algorithm>
#include <functional>
namespace polaris::desktop {
QString home_directory(){static const QString path=QDir::fromNativeSeparators(path_string(package::home_directory()));return path;}
QString user_directory(){return home_directory()+"/user";}
QString developer_folder(){return QDir::fromNativeSeparators(path_string(developer_directory()));}
namespace {
constexpr int file_format=1;
QString input_file(){return user_directory()+"/input.json";}
QString settings_file(){return user_directory()+"/settings.json";}
QString window_file(){return user_directory()+"/window.json";}
QString presets_file(){return user_directory()+"/output_presets.json";}
QString slots_directory(){return user_directory()+"/slots";}
// A slot without its id, which is the name of its file.
Json slot_content(const Json& slot){Json file={{"name",slot.at("name")},{"version",slot.at("version")},{"state",slot.at("state")}};if(auto newer=slot.find("newer");newer!=slot.end()&&!newer->empty())file["newer"]=*newer;return file;}
// What a file of inputs holds: "state", and in "newer" the items this version does not have, {"version","state"}, empty without them.
// Items a later version wrote are kept until it reads them again; those of an earlier version are retired and dropped.
Json saved_items(const StateSchema& schema,const Json& file){
    auto number=[](const std::string& version){return QVersionNumber::fromString(QString::fromStdString(version).mid(1));};
    if(!file.at("state").is_object())throw std::invalid_argument("Invalid state");auto state=file.at("state");auto version=file.value("version",std::string{});
    if(auto kept=file.find("newer");kept!=file.end()){
        if(!kept->at("state").is_object())throw std::invalid_argument("Invalid newer items");const auto writer=kept->at("version").get<std::string>();if(number(version)<number(writer))version=writer;
        for(const auto& [key,value]:kept->at("state").items())if(!state.contains(key))state[key]=value;}
    Json newer=Json::object();if(number(application_version)<number(version)){Json items=Json::object();for(const auto& [key,value]:state.items())if(!schema.has_field(key))items[key]=value;if(!items.empty())newer={{"version",version},{"state",std::move(items)}};}
    return {{"state",std::move(state)},{"newer",std::move(newer)}};
}
Json checked_presets(const Json& file){
    const auto& presets=file.at("presets");if(!presets.is_array())throw std::invalid_argument("Invalid output presets");
    for(const auto& preset:presets){if(!preset.at("name").is_string()||!preset.at("on").is_array())throw std::invalid_argument("Invalid output preset");for(const auto& key:preset.at("on"))if(!key.is_string())throw std::invalid_argument("Invalid output preset");}
    return presets;
}
// The debug specs that come with a development version; a build that is not installed takes them from the sources.
QString debug_source(){const QString own=developer_folder()+"/debugParameters";if(QFile::exists(own+"/slot.json")||!*development_resources)return own;return QDir::cleanPath(QString::fromUtf8(development_resources)+"/../../../dev/debugParameters");}
// The debug specs of a development version (dev/debugParameters/): the files go to user/debugParameters/, where they outlive the version, and "<debug>/" in the
// inputs becomes that folder. Files already there are kept.
void seed_debug_specs(const QString& path){
    const QString source=debug_source(),target=user_directory()+"/debugParameters";if(!QFile::exists(source+"/slot.json"))return;auto slot=read_json(file_path(source+"/slot.json"));
    if(!QDir().mkpath(target))throw std::runtime_error("Cannot make the folder of the debug specs");
    for(const auto& file:QDir(source).entryInfoList({"*.csv"},QDir::Files)){const auto copy=target+"/"+file.fileName();if(!QFile::exists(copy)&&!QFile::copy(file.absoluteFilePath(),copy))throw std::runtime_error("Cannot copy the debug specs");}
    std::function<void(Json&)> place=[&](Json& value){if(value.is_structured())for(auto& item:value)place(item);else if(value.is_string()){auto text=QString::fromStdString(value.get<std::string>());if(text.startsWith("<debug>/"))value=(target+text.mid(7)).toStdString();}};
    place(slot);package::replace_file(file_path(path),slot.dump(1)+'\n');
}
}
void add_debug_programs(Json& values,const Json& state)try{
    const QString source=debug_source();if(!QFile::exists(source+"/sil.json"))return;const auto bundled=read_json(file_path(source+"/sil.json"));auto codes=*sil_codes(state);bool changed=false;
    auto missing=[&](const Json& output){const auto id=output.value("target",std::string{});const auto surface=sil_surface(id);if(!surface||surface->set.empty())return sil_target(id)<0;const auto sets=fin_sets(values,surface->payload);for(const auto& set:*sets)if(set.at("id")==surface->set)return surface->index>=fin_count(set);return true;};
    for(auto program:bundled.at("programs")){
        auto kept=std::find_if(codes.begin(),codes.end(),[&](const Json& code){return code.at("id")==program.at("id");});
        if(kept!=codes.end()){const auto& outputs=kept->at("outputs");if(std::any_of(outputs.begin(),outputs.end(),missing)){(*kept)["outputs"]=program.at("outputs");changed=true;}continue;}
        for(auto& file:program["files"]){QFile text(source+"/"+QString::fromStdString(file.at("name").get<std::string>()));if(!text.open(QIODevice::ReadOnly))throw std::runtime_error("SIL program of the debug specs missing");file["text"]=QString::fromUtf8(text.readAll()).remove('\r').toStdString();}
        codes.push_back(std::move(program));changed=true;
    }
    if(changed)values["sil.codes"]=codes.dump();
}catch(const std::exception& error){qWarning()<<"Debug programs not added:"<<error.what();}
Storage::Storage(const StateSchema& schema):schema_(schema){
    data={{"state",Json::object()},{"newer",Json::object()},{"design_applied",Json::object()},{"settings",Json::object()},{"window",Json::object()},{"slots",Json::array()},{"output_presets",Json::array()}};
    auto load=[this](const QString& path,const std::function<void(const Json&)>& use){if(!QFile::exists(path))return;try{use(read(path));}catch(const std::exception& error){set_aside(path,error.what());}};
    load(input_file(),[this](const Json& file){auto items=saved_items(schema_,file);auto& saved=items.at("state");const bool broken=sil_drop_broken(saved);auto state=schema_.readable(saved,"cache");auto marks=file.value("design_applied",Json::object());if(!marks.is_object())throw std::invalid_argument("Invalid design marks");data["state"]=std::move(state);data["newer"]=std::move(items.at("newer"));data["design_applied"]=std::move(marks);if(broken)set_aside(input_file(),"Invalid SIL data",true);});
    load(settings_file(),[this](const Json& file){
        if(!file.value("ui_settings",Json::object()).is_object()||(file.contains("theme")&&!file.at("theme").is_string())||!file.value("slot_order",Json::array()).is_array())throw std::invalid_argument("Invalid settings");data["settings"]=file;});
    load(window_file(),[this](const Json& file){
        for(const char* key:{"sidebar_visible","quick_visible"})if(file.contains(key)&&!file.at(key).is_boolean())throw std::invalid_argument("Invalid panel visibility");if(file.contains("selected_slot")&&!file.at("selected_slot").is_string())throw std::invalid_argument("Invalid selection");data["window"]=file;});
    load(presets_file(),[this](const Json& file){data["output_presets"]=checked_presets(file);});
    // The order is a list of names: a slot it does not know follows at the end.
    std::map<std::string,Json> slots;std::vector<std::string> order;
    auto slot=[&](const std::string& id){load(slot_path(id),[&](const Json& file){auto items=saved_items(schema_,file);auto state=schema_.readable(items.at("state"),"settings");if(!file.at("name").is_string()||(file.contains("version")&&!file.at("version").is_string()))throw std::invalid_argument("Invalid slot");Json value={{"id",id},{"name",file.at("name")},{"version",file.value("version",std::string{})},{"state",std::move(state)},{"newer",std::move(items.at("newer"))}};written_[slot_path(id)]=slot_content(value).dump();slots.emplace(id,std::move(value));slot_files_.insert(id);});};
    for(const auto& file:QDir(slots_directory()).entryInfoList({"*.json"},QDir::Files,QDir::Time|QDir::Reversed)){auto id=file.completeBaseName().toStdString();if(!valid_slot_id(id)||id==StateStore::debug_id)continue;slot(id);order.push_back(id);}
    if(developer_version()){
        const auto path=slot_path(StateStore::debug_id);if(!QFileInfo::exists(path))try{seed_debug_specs(path);}catch(const std::exception& error){qWarning()<<"Debug specs not copied:"<<error.what();}
        slot(StateStore::debug_id);}
    auto add=[&](const std::string& id){if(auto found=slots.find(id);found!=slots.end()){data["slots"].push_back(std::move(found->second));slots.erase(found);}};
    add(StateStore::debug_id);for(const auto& id:data["settings"].value("slot_order",Json::array()))if(id.is_string())add(id.get<std::string>());for(const auto& id:order)add(id);
}
QString Storage::slot_path(const std::string& id)const{return id==StateStore::debug_id?user_directory()+"/debug_slot.json":slots_directory()+"/"+QString::fromStdString(id)+".json";}
Json Storage::read(const QString& path){
    auto value=read_json(file_path(path));
    // A file of a later format is neither used nor overwritten.
    if(auto format=value.find("format");format!=value.end()&&(!format->is_number_integer()||format->get<int>()>file_format)){locked_.insert(path);throw std::invalid_argument("The file was saved in a later format");}
    return value;
}
void Storage::set_aside(const QString& path,const std::string& reason,bool copy){
    qWarning()<<"User data:"<<path<<reason.c_str();if(locked_.count(path)){recovered<<path;return;}
    auto aside=path+".unreadable-"+QDateTime::currentDateTimeUtc().toString("yyyyMMddHHmmsszzz");if(copy?QFile::copy(path,aside):QFile::rename(path,aside))recovered<<aside;else{locked_.insert(path);recovered<<path;}
}
QString Storage::drop_input(const std::string& reason){
    if(!QFile::exists(input_file())||locked_.count(input_file()))return {};set_aside(input_file(),reason);data["state"]=data["newer"]=data["design_applied"]=Json::object();return locked_.count(input_file())?QString{}:recovered.back();
}
void Storage::write(const QString& path,const Json& value){
    if(locked_.count(path))return;auto text=value.dump();auto& last=written_[path];if(text==last&&QFile::exists(path))return;
    auto file=file_path(path);std::filesystem::create_directories(file.parent_path());auto content=value;content["format"]=file_format;package::replace_file(file,content.dump(1)+'\n');last=std::move(text);
}
void Storage::save(const Json& state,const Json& newer,const Json& design_applied,const Json& settings,const Json& window,const Json& slots){
    Json input={{"version",application_version},{"state",schema_.filter(state,"cache")},{"design_applied",design_applied}};if(!newer.empty())input["newer"]=newer;write(input_file(),input);
    std::set<std::string> present;Json order=Json::array();
    for(const auto& slot:slots){auto id=slot.at("id").get<std::string>();present.insert(id);if(id!=StateStore::debug_id)order.push_back(id);
        write(slot_path(id),slot_content(slot));slot_files_.insert(id);}
    // Only a slot this window had is removed; one another window added stays.
    for(auto it=slot_files_.begin();it!=slot_files_.end();){if(present.count(*it)){++it;continue;}auto path=slot_path(*it);if(QFile::exists(path)&&!QFile::remove(path))throw std::runtime_error("Cannot remove the saved slot: "+path.toStdString());written_.erase(path);it=slot_files_.erase(it);}
    auto shared=settings;shared["slot_order"]=std::move(order);write(settings_file(),shared);
    write(window_file(),window);
}
Json Storage::edit_output_presets(const std::function<void(Json&)>& edit){
    const auto path=presets_file();if(locked_.count(path))throw std::runtime_error("The output presets were saved in a later format");
    auto file=QFile::exists(path)?read(path):Json::object();auto presets=file.empty()?Json::array():checked_presets(file);edit(presets);
    file["format"]=file_format;file["presets"]=presets;QDir().mkpath(user_directory());package::replace_file(file_path(path),file.dump(1)+'\n');return presets;
}
void Storage::remove_inputs(){if(!locked_.count(input_file()))QFile::remove(input_file());}
void Storage::remove_settings(){if(!locked_.count(settings_file()))QFile::remove(settings_file());}
void Storage::remove_temporary(){
    for(const auto& folder:{user_directory(),slots_directory()})for(const auto& file:QDir(folder).entryInfoList({"*.tmp"},QDir::Files|QDir::NoSymLinks))if(!QFile::remove(file.absoluteFilePath()))throw std::runtime_error("Cannot remove a temporary file");
    for(const char* folder:{"maps","gsi","sil"})if(!QDir(user_directory()+"/"+folder).removeRecursively())throw std::runtime_error(std::string("Cannot remove the folder ")+folder);
}
}
