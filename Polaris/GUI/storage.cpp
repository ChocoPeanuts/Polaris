#include "GUI/storage.hpp"
#include "Launcher/package.hpp"
#include "Simulation/environment.hpp"
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QDirIterator>
#include <QCoreApplication>
#include <functional>
#include <winioctl.h>
namespace polaris::desktop {
QString home_directory(){static const QString path=QDir::fromNativeSeparators(path_string(package::home_directory()));return path;}
QString shared_directory(){return home_directory()+"/shared";}
QString mode_directory(){return home_directory()+(developer_version()?"/dev":"/release");}
namespace {
constexpr int file_format=1;
QString input_file(){return shared_directory()+"/input.json";}
QString settings_file(){return shared_directory()+"/settings.json";}
QString window_file(){return mode_directory()+"/window.json";}
QString slots_directory(){return shared_directory()+"/slots";}
Json updated(const Json& saved,const Json& value){auto result=saved.is_object()?saved:Json::object();for(auto it=value.begin();it!=value.end();++it){auto& item=result[it.key()];if(item.is_object()&&it.value().is_object())item=updated(item,it.value());else item=it.value();}return result;}
}
Storage::Storage(const StateSchema& schema):schema_(schema){
    data={{"state",Json::object()},{"design_applied",Json::object()},{"settings",Json::object()},{"window",Json::object()},{"slots",Json::array()}};
    auto load=[this](const QString& path,const std::function<void(const Json&)>& use){if(!QFile::exists(path))return;try{use(read(path));}catch(const std::exception& error){set_aside(path,error.what());}};
    load(input_file(),[this](const Json& file){auto state=schema_.readable(file.at("state"),"cache");auto marks=file.value("design_applied",Json::object());if(!marks.is_object())throw std::invalid_argument("Invalid design marks");data["state"]=std::move(state);data["design_applied"]=std::move(marks);});
    load(settings_file(),[this](const Json& file){
        if(!file.value("ui_settings",Json::object()).is_object()||(file.contains("theme")&&!file.at("theme").is_string())||!file.value("slot_order",Json::array()).is_array())throw std::invalid_argument("Invalid settings");data["settings"]=file;});
    load(window_file(),[this](const Json& file){
        for(const char* key:{"sidebar_visible","quick_visible"})if(file.contains(key)&&!file.at(key).is_boolean())throw std::invalid_argument("Invalid panel visibility");if(file.contains("selected_slot")&&!file.at("selected_slot").is_string())throw std::invalid_argument("Invalid selection");data["window"]=file;});
    // The order is a list of names: a slot it does not know follows at the end.
    std::map<std::string,Json> slots;std::vector<std::string> order;
    auto slot=[&](const std::string& id){load(slot_path(id),[&](const Json& file){(void)schema_.readable(file.at("state"),"settings");if(!file.at("name").is_string()||(file.contains("version")&&!file.at("version").is_string()))throw std::invalid_argument("Invalid slot");Json value={{"id",id},{"name",file.at("name")},{"version",file.value("version",std::string{})},{"state",file.at("state")}};written_[slot_path(id)]=value.dump();slots.emplace(id,std::move(value));slot_files_.insert(id);});};
    for(const auto& file:QDir(slots_directory()).entryInfoList({"*.json"},QDir::Files,QDir::Time|QDir::Reversed)){auto id=file.completeBaseName().toStdString();if(!valid_slot_id(id)||id==StateStore::debug_id)continue;slot(id);order.push_back(id);}
    if(developer_version())slot(StateStore::debug_id);
    auto add=[&](const std::string& id){if(auto found=slots.find(id);found!=slots.end()){data["slots"].push_back(std::move(found->second));slots.erase(found);}};
    add(StateStore::debug_id);for(const auto& id:data["settings"].value("slot_order",Json::array()))if(id.is_string())add(id.get<std::string>());for(const auto& id:order)add(id);
}
QString Storage::slot_path(const std::string& id)const{return id==StateStore::debug_id?mode_directory()+"/debug_slot.json":slots_directory()+"/"+QString::fromStdString(id)+".json";}
Json Storage::read(const QString& path){
    auto value=read_json(file_path(path));
    // A file of a later format is neither used nor overwritten.
    if(auto format=value.find("format");format!=value.end()&&(!format->is_number_integer()||format->get<int>()>file_format)){locked_.insert(path);throw std::invalid_argument("The file was saved in a later format");}
    return value;
}
void Storage::set_aside(const QString& path,const std::string& reason){
    qWarning()<<"User data:"<<path<<reason.c_str();if(locked_.count(path)){recovered<<path;return;}
    auto aside=path+".unreadable-"+QDateTime::currentDateTimeUtc().toString("yyyyMMddHHmmsszzz");if(QFile::rename(path,aside))recovered<<aside;else{locked_.insert(path);recovered<<path;}
}
Json Storage::current(const QString& path)const{if(QFile::exists(path))try{return read_json(file_path(path));}catch(const std::exception&){}return Json::object();}
// `value` is the part this version writes; the file is read again first, as the other version or window may have written it.
void Storage::write(const QString& path,const Json& value,const std::function<Json(const Json&)>& merged){
    if(locked_.count(path))return;auto text=value.dump();auto& last=written_[path];if(text==last&&QFile::exists(path))return;
    auto file=file_path(path);std::filesystem::create_directories(file.parent_path());package::replace_file(file,merged(current(path)).dump(1)+'\n');last=std::move(text);
}
void Storage::save(const Json& state,const Json& design_applied,const Json& settings,const Json& window,const Json& slots){
    write(input_file(),{{"state",schema_.filter(state,"cache")},{"design_applied",design_applied}},[&](const Json& saved){return Json{{"format",file_format},{"version",application_version},{"state",schema_.preserve(saved.value("state",Json::object()),state,"cache")},{"design_applied",design_applied}};});
    std::set<std::string> present;Json order=Json::array();
    for(const auto& slot:slots){auto id=slot.at("id").get<std::string>();present.insert(id);if(id!=StateStore::debug_id)order.push_back(id);
        write(slot_path(id),slot,[&](const Json&){Json file={{"format",file_format}};for(const char* key:{"name","version","state"})file[key]=slot.at(key);return file;});slot_files_.insert(id);}
    // Only a slot this window had is removed; one another window added stays.
    for(auto it=slot_files_.begin();it!=slot_files_.end();){if(present.count(*it)){++it;continue;}auto path=slot_path(*it);if(QFile::exists(path)&&!QFile::remove(path))throw std::runtime_error("Cannot remove the saved slot: "+path.toStdString());written_.erase(path);it=slot_files_.erase(it);}
    auto shared=settings;shared["slot_order"]=std::move(order);write(settings_file(),shared,[&](const Json& saved){auto file=updated(saved,shared);file["format"]=file_format;return file;});
    write(window_file(),window,[&](const Json& saved){auto file=updated(saved,window);file["format"]=file_format;return file;});
}
void Storage::remove_inputs(){if(!locked_.count(input_file()))QFile::remove(input_file());}
void Storage::remove_settings(){if(!locked_.count(settings_file()))QFile::remove(settings_file());}
namespace {
const char* const data_folders[]={"shared","release","dev"};
// A mount-point reparse buffer (REPARSE_DATA_BUFFER is in the driver headers only).
struct MountPoint{DWORD tag;WORD length,reserved,substitute_offset,substitute_length,print_offset,print_length;wchar_t names[1];};
constexpr size_t mount_header=offsetof(MountPoint,names)-offsetof(MountPoint,substitute_offset);
std::wstring native(const QString& path){return QDir::toNativeSeparators(QDir::cleanPath(path)).toStdWString();}
bool is_junction(const QString& path){auto attributes=GetFileAttributesW(native(path).c_str());return attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY)&&(attributes&FILE_ATTRIBUTE_REPARSE_POINT);}
struct Handle{HANDLE value;~Handle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}};
QString junction_target(const QString& path){
    Handle file{CreateFileW(native(path).c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};if(file.value==INVALID_HANDLE_VALUE)return {};
    std::vector<char> buffer(MAXIMUM_REPARSE_DATA_BUFFER_SIZE);DWORD size=0;if(!DeviceIoControl(file.value,FSCTL_GET_REPARSE_POINT,nullptr,0,buffer.data(),DWORD(buffer.size()),&size,nullptr))return {};
    const auto* point=reinterpret_cast<const MountPoint*>(buffer.data());if(point->tag!=IO_REPARSE_TAG_MOUNT_POINT)return {};
    auto target=QString::fromWCharArray(point->names+point->substitute_offset/sizeof(wchar_t),point->substitute_length/sizeof(wchar_t));if(target.startsWith("\\??\\"))target=target.mid(4);return QDir::fromNativeSeparators(target);
}
void make_junction(const QString& link,const QString& target){
    const auto substitute=L"\\??\\"+native(target),print=native(target);if(!CreateDirectoryW(native(link).c_str(),nullptr))throw std::runtime_error("#LOC_DataLocation_Error_Switch");
    Handle file{CreateFileW(native(link).c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
    const WORD names=WORD((substitute.size()+1+print.size()+1)*sizeof(wchar_t));std::vector<char> buffer(offsetof(MountPoint,names)+names,0);auto* point=reinterpret_cast<MountPoint*>(buffer.data());
    point->tag=IO_REPARSE_TAG_MOUNT_POINT;point->length=WORD(mount_header+names);point->substitute_length=WORD(substitute.size()*sizeof(wchar_t));point->print_offset=WORD((substitute.size()+1)*sizeof(wchar_t));point->print_length=WORD(print.size()*sizeof(wchar_t));
    std::copy(substitute.begin(),substitute.end(),point->names);std::copy(print.begin(),print.end(),point->names+substitute.size()+1);DWORD size=0;
    if(file.value==INVALID_HANDLE_VALUE||!DeviceIoControl(file.value,FSCTL_SET_REPARSE_POINT,buffer.data(),DWORD(buffer.size()),nullptr,0,&size,nullptr)){if(file.value!=INVALID_HANDLE_VALUE){CloseHandle(file.value);file.value=INVALID_HANDLE_VALUE;}RemoveDirectoryW(native(link).c_str());throw std::runtime_error("#LOC_DataLocation_Error_Switch");}
}
bool inside(const QString& path,const QString& folder){const auto a=QDir::cleanPath(path)+"/",b=QDir::cleanPath(folder)+"/";return a.startsWith(b,Qt::CaseInsensitive);}
void remove_folder(const QString& path){if(is_junction(path))RemoveDirectoryW(native(path).c_str());else if(QFileInfo(path).isDir())package::remove_tree(std::filesystem::path(native(path)));}
}
DataLocation data_location(){
    const auto home=home_directory();for(const char* name:data_folders){const auto path=home+"/"+name;if(!is_junction(path))continue;
        const auto target=junction_target(path);const auto parent=QFileInfo(target).path();return {parent,true,!target.isEmpty()&&QFileInfo(target).isDir()};}
    return {home,false,true};
}
void forget_data_location(){package::Lock lock(std::filesystem::path(native(home_directory())),10000);for(const char* name:data_folders){const auto path=home_directory()+"/"+name;if(is_junction(path))RemoveDirectoryW(native(path).c_str());QDir().mkpath(path);}}
QStringList move_data(const QString& wanted,const std::function<bool()>& cancelled,const std::function<void(double)>& progress){
    const auto home=home_directory(),from=data_location().path,to=wanted.isEmpty()?home:QDir::cleanPath(QDir::fromNativeSeparators(wanted));const bool back=to.compare(home,Qt::CaseInsensitive)==0;
    if(to.compare(from,Qt::CaseInsensitive)==0)return {};
    if(!back){
        if(QDir::isRelativePath(to)||to.startsWith("//"))throw std::runtime_error("#LOC_DataLocation_Error_Drive");
        const auto root=QDir::toNativeSeparators(to.left(3)).toStdWString();const auto drive=GetDriveTypeW(root.c_str());if(drive!=DRIVE_FIXED&&drive!=DRIVE_REMOVABLE)throw std::runtime_error("#LOC_DataLocation_Error_Drive");
        if(inside(to,home)||inside(home,to)||inside(to,from)||inside(from,to))throw std::runtime_error("#LOC_DataLocation_Error_Inside");
        if(QDir(to).exists()&&!QDir(to).isEmpty(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System))throw std::runtime_error("#LOC_DataLocation_Error_NotEmpty");
    }
    // Another version that is open would go on writing to the old place.
    const auto own=QDir::cleanPath(QCoreApplication::applicationDirPath()+"/..");for(const auto& version:QDir(home+"/versions").entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot))
        if(version.absoluteFilePath().compare(own,Qt::CaseInsensitive)!=0&&package::in_use(std::filesystem::path(native(version.absoluteFilePath()))))throw std::runtime_error("#LOC_DataLocation_Error_Running");
    // Copy first; the old copy stays untouched until the switch has succeeded.
    auto staged=[&](const char* name){return back?home+"/.incoming-"+name:to+"/"+name;};
    struct Item{QString from,to;qint64 size;};std::vector<Item> files;qint64 total=0;
    for(const char* name:data_folders){const auto source=from+"/"+name;if(!QFileInfo(source).isDir())continue;QDirIterator it(source,QDir::Files|QDir::Hidden|QDir::System|QDir::NoSymLinks,QDirIterator::Subdirectories);
        while(it.hasNext()){it.next();const auto info=it.fileInfo();files.push_back({info.absoluteFilePath(),staged(name)+"/"+QDir(source).relativeFilePath(info.absoluteFilePath()),info.size()});total+=info.size();}}
    auto discard=[&]{for(const char* name:data_folders)remove_folder(staged(name));if(!back)QDir().rmdir(to);};
    try{
        for(const char* name:data_folders)if(!QDir().mkpath(staged(name)))throw std::runtime_error("#LOC_DataLocation_Error_Copy");
        qint64 done=0;for(const auto& file:files){if(cancelled())throw std::runtime_error("#LOC_DataLocation_Cancelled");
            if(!QDir().mkpath(QFileInfo(file.to).path())||!QFile::copy(file.from,file.to)||QFileInfo(file.to).size()!=file.size)throw std::runtime_error("#LOC_DataLocation_Error_Copy");done+=file.size;progress(total?double(done)/total:1);}
    }catch(...){discard();throw;}
    // The switch: every folder or none.
    package::Lock lock(std::filesystem::path(native(home)),10000);std::vector<std::function<void()>> undo;
    try{for(const char* name:data_folders){const auto link=home+"/"+name;const auto aside=home+"/.moved-"+QString(name);
            if(is_junction(link)){const auto previous=junction_target(link);if(!RemoveDirectoryW(native(link).c_str()))throw std::runtime_error("#LOC_DataLocation_Error_Switch");undo.push_back([=]{make_junction(link,previous);});}
            else if(QFileInfo(link).isDir()){remove_folder(aside);if(!QDir().rename(link,aside))throw std::runtime_error("#LOC_DataLocation_Error_Switch");undo.push_back([=]{QDir().rename(aside,link);});}
            if(back){if(!QDir().rename(staged(name),link))throw std::runtime_error("#LOC_DataLocation_Error_Switch");undo.push_back([=]{QDir().rename(link,staged(name));});}
            else{make_junction(link,staged(name));undo.push_back([=]{RemoveDirectoryW(native(link).c_str());});}}}
    catch(...){for(auto it=undo.rbegin();it!=undo.rend();++it)try{(*it)();}catch(...){}discard();throw;}
    // The old copy: the folders moved aside in the Polaris folder, or the previous chosen place.
    QStringList left;for(const char* name:data_folders){const auto old=from.compare(home,Qt::CaseInsensitive)==0?home+"/.moved-"+QString(name):from+"/"+name;remove_folder(old);if(QFileInfo::exists(old))left<<QDir::toNativeSeparators(old);}
    if(from.compare(home,Qt::CaseInsensitive)!=0)QDir().rmdir(from);return left;
}
int Storage::remove_temporary(){
    int removed=0;for(const auto& folder:{shared_directory(),slots_directory(),mode_directory()})for(const auto& file:QDir(folder).entryInfoList({"*.tmp"},QDir::Files|QDir::NoSymLinks)){if(!QFile::remove(file.absoluteFilePath()))throw std::runtime_error("Cannot remove a temporary file");++removed;}
    return removed;
}
}
