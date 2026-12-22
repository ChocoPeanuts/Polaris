#pragma once
// The Polaris folder, its versions, launch.json and packages. Shared by Polaris.exe (no Qt) and polaris.dll.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <shellapi.h>
#include <nlohmann/json.hpp>
#include "Launcher/zip.hpp"
#include <algorithm>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <vector>

namespace polaris::package {
using Json=nlohmann::ordered_json;
namespace fs=std::filesystem;
using Bytes=std::vector<unsigned char>;
// Raised when Polaris.exe changes: the copy in the Polaris folder is replaced only by a higher revision.
constexpr int launcher_revision=4;
constexpr uint64_t size_limit=512ull*1024*1024;
constexpr const wchar_t* launcher_name=L"Polaris.exe";
constexpr const wchar_t* library_name=L"polaris.dll";
constexpr const wchar_t* registry_key=L"Software\\SPARK\\Polaris";

[[noreturn]] inline void fail(const char* message){throw std::system_error(int(GetLastError()),std::system_category(),message);}
struct Handle{
    HANDLE value;
    explicit Handle(HANDLE h=nullptr):value(h){}
    ~Handle(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;
};

// v<a>.<b>.<c>. Whether a version is a release or a development version is not in the number: see `developer`.
struct Version{
    unsigned major=0,minor=0,update=0;
    std::string text()const{return "v"+std::to_string(major)+"."+std::to_string(minor)+"."+std::to_string(update);}
    friend bool operator<(const Version& a,const Version& b){return std::tie(a.major,a.minor,a.update)<std::tie(b.major,b.minor,b.update);}
    friend bool operator==(const Version& a,const Version& b){return !(a<b)&&!(b<a);}
    friend bool operator!=(const Version& a,const Version& b){return !(a==b);}
};
inline std::optional<Version> parse_version(const std::string& text){
    if(text.empty()||text.front()!='v')return {};unsigned parts[3]={};size_t at=1;
    for(int i=0;i<3;++i){size_t begin=at;while(at<text.size()&&text[at]>='0'&&text[at]<='9'&&at-begin<6)parts[i]=parts[i]*10+unsigned(text[at++]-'0');if(at==begin||(text[begin]=='0'&&at-begin>1))return {};if(i<2&&(at>=text.size()||text[at++]!='.'))return {};}
    if(at!=text.size())return {};return Version{parts[0],parts[1],parts[2]};
}

// ---- The Polaris folder ----
// Chosen when Polaris is installed and kept in HKCU\Software\SPARK\Polaris (Home), so Polaris.exe finds it from anywhere.
// POLARIS_HOME (an absolute path) replaces it without touching the registry.
inline std::optional<fs::path>& home_override(){static std::optional<fs::path> value;return value;}
inline std::optional<fs::path> environment_home(){
    auto length=GetEnvironmentVariableW(L"POLARIS_HOME",nullptr,0);if(length<=1)return {};std::wstring value(length,L'\0');value.resize(GetEnvironmentVariableW(L"POLARIS_HOME",value.data(),length));
    fs::path path(value);if(!path.is_absolute())throw std::runtime_error("POLARIS_HOME must be an absolute path");return path.lexically_normal().make_preferred();
}
inline std::optional<fs::path> registered_home(){
    wchar_t value[32768];DWORD size=sizeof(value);if(RegGetValueW(HKEY_CURRENT_USER,registry_key,L"Home",RRF_RT_REG_SZ,nullptr,value,&size)!=ERROR_SUCCESS||!value[0])return {};
    fs::path path(value);if(!path.is_absolute())return {};return path.lexically_normal().make_preferred();
}
inline fs::path known_folder(const KNOWNFOLDERID& id){PWSTR value=nullptr;auto status=SHGetKnownFolderPath(id,KF_FLAG_DONT_VERIFY,nullptr,&value);if(FAILED(status)){CoTaskMemFree(value);throw std::runtime_error("Cannot locate a Windows folder");}fs::path path(value);CoTaskMemFree(value);return path;}
// A build that is not installed uses %LOCALAPPDATA%\Polaris when no Polaris folder is registered.
inline fs::path home_directory(){
    if(home_override())return *home_override();if(auto path=environment_home())return *path;if(auto path=registered_home())return *path;return known_folder(FOLDERID_LocalAppData)/L"Polaris";
}
inline fs::path versions_directory(const fs::path& home){return home/L"versions";}
inline fs::path version_directory(const fs::path& home,const Version& version){return versions_directory(home)/fs::path(version.text());}
inline fs::path user_directory(const fs::path& home){return home/L"user";}
inline bool is_file(const fs::path& path){auto attributes=GetFileAttributesW(path.c_str());return attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&FILE_ATTRIBUTE_DIRECTORY);}
inline bool is_folder(const fs::path& path){auto attributes=GetFileAttributesW(path.c_str());return attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY);}

inline std::string read_file(const fs::path& path,uint64_t limit=size_limit){
    std::ifstream stream(path,std::ios::binary);if(!stream)throw std::runtime_error("Cannot open: "+path.u8string());
    stream.seekg(0,std::ios::end);auto size=stream.tellg();if(size<0||uint64_t(size)>limit)throw std::runtime_error("Invalid file size: "+path.u8string());stream.seekg(0);
    std::string bytes(size_t(size),'\0');if(!stream.read(bytes.data(),std::streamsize(bytes.size())))throw std::runtime_error("Cannot read: "+path.u8string());return bytes;
}
// Written beside the destination and moved over it, so an interrupted write keeps the previous file.
inline void replace_file(const fs::path& path,std::string_view bytes){
    auto temporary=path;temporary+=L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    try{
        {Handle file(CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));if(file.value==INVALID_HANDLE_VALUE)fail("Cannot write a file");
            while(!bytes.empty()){DWORD done=0,n=DWORD(std::min<size_t>(bytes.size(),1024*1024));if(!WriteFile(file.value,bytes.data(),n,&done,nullptr)||!done)fail("Cannot write a file");bytes.remove_prefix(done);}
            if(!FlushFileBuffers(file.value))fail("Cannot write a file");}
        // A scanner or another window may hold the destination for a moment.
        for(int attempt=0;!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);++attempt){auto error=GetLastError();if(attempt>=20||(error!=ERROR_ACCESS_DENIED&&error!=ERROR_SHARING_VIOLATION)){SetLastError(error);fail("Cannot replace a file");}Sleep(25);}
    }catch(...){DeleteFileW(temporary.c_str());throw;}
}
inline std::string sha256(const void* data,size_t size){
    unsigned char digest[32];if(size>size_limit||BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,static_cast<PUCHAR>(const_cast<void*>(data)),ULONG(size),digest,32)<0)throw std::runtime_error("Cannot compute SHA-256");
    std::string text;for(auto byte:digest){text+="0123456789abcdef"[byte>>4];text+="0123456789abcdef"[byte&15];}return text;
}

// ---- Packages ----
// A package is a ZIP (or its unpacked folder) holding package.json, Polaris.exe and app/, the folder of the version.
// app/dev/ is in development versions only: without it the same build runs as a release.
struct File{std::string path,sha256;uint64_t size=0;};
struct Manifest{Version version;bool developer=false;int launcher=0,host=0;std::vector<File> files;};
inline bool safe_path(const std::string& path){
    if(path.empty()||path.size()>400||path.back()=='/')return false;size_t begin=0;
    for(size_t i=0;i<=path.size();++i){if(i<path.size()){unsigned char c=static_cast<unsigned char>(path[i]);if(c<32||c>126||std::string_view("\\:*?\"<>|").find(char(c))!=std::string_view::npos)return false;if(c!='/')continue;}
        auto part=path.substr(begin,i-begin);if(part.empty()||part.back()=='.'||part.back()==' ')return false;begin=i+1;}
    return true;
}
inline Manifest read_manifest(std::string_view text){
    auto invalid=[]{return std::runtime_error("#LOC_Update_Error_Package");};Json json;try{json=Json::parse(text);}catch(const std::exception&){throw invalid();}
    try{
        if(json.at("format")!="polaris.package/2")throw invalid();auto version=parse_version(json.at("version").get<std::string>());const auto kind=json.at("kind").get<std::string>();if(!version||(kind!="release"&&kind!="dev"))throw invalid();
        Manifest result{*version,kind=="dev",json.at("launcher").get<int>(),json.at("interface").get<int>(),{}};std::set<std::string> names;uint64_t total=0;bool dev=false;
        for(const auto& item:json.at("files")){File file{item.at("path").get<std::string>(),item.at("sha256").get<std::string>(),item.at("size").get<uint64_t>()};auto name=file.path;std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return char(std::tolower(c));});
            if(!safe_path(file.path)||(file.path!="Polaris.exe"&&file.path.rfind("app/",0)!=0)||file.path=="app/package.json"||!names.insert(name).second||file.size>size_limit||(total+=file.size)>size_limit||names.size()>4096)throw invalid();dev|=name.rfind("app/dev/",0)==0;result.files.push_back(std::move(file));}
        if(!names.count("polaris.exe")||!names.count("app/polaris.dll")||dev!=result.developer)throw invalid();return result;
    }catch(const Json::exception&){throw invalid();}
}
// The files of a package, from a ZIP or a folder. A ZIP packed again by hand may hold the package in one folder.
class Source{
    std::optional<Zip> zip_;fs::path folder_;std::string prefix_;
public:
    Manifest manifest;
    explicit Source(const fs::path& path){
        if(is_folder(path)){folder_=path;if(!is_file(path/L"package.json"))throw std::runtime_error("#LOC_Update_Error_Package");manifest=read_manifest(read_file(path/L"package.json",16*1024*1024));return;}
        zip_.emplace(path);std::string found;
        for(const auto& name:zip_->names()){auto slash=name.find('/');if((name=="package.json")||(slash!=std::string::npos&&name.substr(slash+1)=="package.json"&&name.find('/',slash+1)==std::string::npos))if(found.empty()||name.size()<found.size())found=name;}
        if(found.empty())throw std::runtime_error("#LOC_Update_Error_Package");prefix_=found.substr(0,found.size()-12);auto bytes=zip_->read(found,16*1024*1024);manifest=read_manifest(std::string_view(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
    }
    Bytes read(const std::string& path){
        if(zip_)return zip_->read(prefix_+path,size_limit);auto file=(folder_/fs::u8path(path)).make_preferred();if(!is_file(file))throw std::runtime_error("#LOC_Update_Error_Damaged");auto text=read_file(file);return Bytes(text.begin(),text.end());
    }
};

// ---- Installed versions ----
// A version folder keeps its package.json. It is intact when every file listed under app/ (app/dev/ aside) is there with its size.
inline std::optional<Manifest> version_manifest(const fs::path& folder){try{return read_manifest(read_file(folder/L"package.json",16*1024*1024));}catch(const std::exception&){return {};}}
inline bool intact(const fs::path& folder,const Version& version){
    auto manifest=version_manifest(folder);if(!manifest||manifest->version!=version)return false;
    for(const auto& file:manifest->files){if(file.path.rfind("app/",0)!=0||file.path.rfind("app/dev/",0)==0)continue;WIN32_FILE_ATTRIBUTE_DATA data;
        auto path=(folder/fs::u8path(file.path.substr(4))).make_preferred();if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data)||(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||((uint64_t(data.nFileSizeHigh)<<32)|data.nFileSizeLow)!=file.size)return false;}
    return true;
}
struct Installed{Version version;bool developer=false,intact=false;};
// Newest first.
inline std::vector<Installed> installed_versions(const fs::path& home){
    std::vector<Installed> result;std::error_code error;
    for(const auto& entry:fs::directory_iterator(versions_directory(home),error)){auto version=parse_version(entry.path().filename().u8string());if(!version||!is_folder(entry.path()))continue;result.push_back({*version,is_folder(entry.path()/L"dev"),intact(entry.path(),*version)});}
    std::sort(result.begin(),result.end(),[](const Installed& a,const Installed& b){return b.version<a.version;});return result;
}

// ---- launch.json ----
// {"format":2,"version":"v0.0.2","launcher":2,"starting":{"version":"v0.0.2","pid":123},"remove":["v0.0.1"]}
// version: the version Polaris.exe opens. starting: a version being opened (left behind when it ended before its window opened).
// remove: versions to remove once they are closed.
struct Launch{
    fs::path home;Json data=Json::object();bool rebuilt=false;
    std::optional<Version> version()const{auto found=data.find("version");if(found==data.end()||!found->is_string())return {};return parse_version(found->get<std::string>());}
    void set_version(const Version& version){data["version"]=version.text();}
    int launcher()const{auto found=data.find("launcher");return found!=data.end()&&found->is_number_integer()?found->get<int>():0;}
    std::vector<std::string> removals()const{std::vector<std::string> result;if(auto found=data.find("remove");found!=data.end()&&found->is_array())for(const auto& item:*found)if(item.is_string()&&parse_version(item.get<std::string>()))result.push_back(item.get<std::string>());return result;}
    void set_removals(const std::vector<std::string>& names){if(names.empty())data.erase("remove");else data["remove"]=names;}
    void save()const{fs::create_directories(home);replace_file(home/L"launch.json",data.dump(2)+'\n');}
};
inline Launch read_launch(const fs::path& home){
    Launch launch{home};
    if(is_file(home/L"launch.json"))try{launch.data=Json::parse(read_file(home/L"launch.json",1024*1024));if(launch.data.is_object()&&launch.data.value("format",0)==2)return launch;}catch(const std::exception&){}
    // Missing or damaged: the newest intact version.
    launch.rebuilt=true;launch.data={{"format",2}};for(const auto& item:installed_versions(home))if(item.intact){launch.set_version(item.version);break;}return launch;
}
// Serializes changes of launch.json and of the versions folder between windows and launchers.
class Lock{
    Handle mutex_;
public:
    explicit Lock(const fs::path& home,DWORD timeout=120000):mutex_([&]{auto name=home.wstring();CharUpperBuffW(name.data(),DWORD(name.size()));auto id=sha256(name.data(),name.size()*sizeof(wchar_t));return CreateMutexW(nullptr,FALSE,(L"Local\\Polaris.home."+std::wstring(id.begin(),id.end())).c_str());}()){
        if(!mutex_.value)fail("Cannot lock the Polaris folder");auto wait=WaitForSingleObject(mutex_.value,timeout);if(wait!=WAIT_OBJECT_0&&wait!=WAIT_ABANDONED)throw std::runtime_error("The Polaris folder is busy");}
    ~Lock(){ReleaseMutex(mutex_.value);}
};

// ---- Removal ----
// Links are removed themselves, never followed. Whatever is left is retried at a later launch.
inline void remove_tree(const fs::path& path){
    std::error_code error;std::vector<fs::path> children;for(const auto& entry:fs::directory_iterator(path,error))children.push_back(entry.path());
    for(const auto& child:children){auto attributes=GetFileAttributesW(child.c_str());if(attributes==INVALID_FILE_ATTRIBUTES)continue;
        if(attributes&FILE_ATTRIBUTE_DIRECTORY){if(attributes&FILE_ATTRIBUTE_REPARSE_POINT)RemoveDirectoryW(child.c_str());else remove_tree(child);}
        else{if(attributes&FILE_ATTRIBUTE_READONLY)SetFileAttributesW(child.c_str(),FILE_ATTRIBUTE_NORMAL);DeleteFileW(child.c_str());}}
    RemoveDirectoryW(path.c_str());
}
// A loaded DLL cannot be opened for writing.
inline bool in_use(const fs::path& version){
    auto file=CreateFileW((version/library_name).c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)return GetLastError()!=ERROR_FILE_NOT_FOUND&&GetLastError()!=ERROR_PATH_NOT_FOUND;CloseHandle(file);return false;
}
// Moved aside first, so a half-removed version never looks like one.
inline bool remove_folder(const fs::path& path){
    auto aside=path.parent_path()/(L".delete-"+path.filename().wstring());remove_tree(aside);
    for(int attempt=0;attempt<30;++attempt){if(MoveFileExW(path.c_str(),aside.c_str(),0)){remove_tree(aside);return true;}Sleep(100);}return false;
}
// Removes a version now, or once it is closed. Call under the lock; saves launch.json.
inline void remove_version(Launch& launch,const Version& version){
    auto folder=version_directory(launch.home,version);auto names=launch.removals();names.erase(std::remove(names.begin(),names.end(),version.text()),names.end());
    if(is_folder(folder)&&(in_use(folder)||!remove_folder(folder)))names.push_back(version.text());launch.set_removals(names);
    if(launch.version()==version){launch.data.erase("version");for(const auto& item:installed_versions(launch.home))if(item.intact&&item.version!=version&&std::find(names.begin(),names.end(),item.version.text())==names.end()){launch.set_version(item.version);break;}}
    launch.save();
}
// The removals left from before, and the leftovers of interrupted work. Call under the lock.
inline void finish_removals(Launch& launch){
    std::vector<std::string> left;for(const auto& name:launch.removals()){auto folder=versions_directory(launch.home)/fs::u8path(name);if(is_folder(folder)&&(in_use(folder)||!remove_folder(folder)))left.push_back(name);}
    if(left!=launch.removals()){launch.set_removals(left);launch.save();}
    std::error_code error;std::vector<fs::path> leftovers;for(const auto& entry:fs::directory_iterator(versions_directory(launch.home),error)){auto name=entry.path().filename().wstring();if(name.rfind(L".delete-",0)==0||name.rfind(L".incoming-",0)==0)leftovers.push_back(entry.path());}
    for(const auto& path:leftovers)remove_tree(path);DeleteFileW((launch.home/L"Polaris.exe.old").c_str());
}

// ---- Installing ----
// Puts Polaris.exe into the Polaris folder. A running Polaris.exe can be renamed but not overwritten.
inline void place_launcher(const fs::path& home,std::string_view bytes){
    auto own=home/launcher_name,old=home/L"Polaris.exe.old",fresh=home/L"Polaris.exe.new";
    for(const auto& file:{own,old})if(is_file(file))SetFileAttributesW(file.c_str(),FILE_ATTRIBUTE_NORMAL);DeleteFileW(old.c_str());replace_file(fresh,bytes);
    const bool moved=is_file(own);if(moved&&!MoveFileExW(own.c_str(),old.c_str(),MOVEFILE_REPLACE_EXISTING)){DeleteFileW(fresh.c_str());throw std::runtime_error("#LOC_Update_Error_Write");}
    if(!MoveFileExW(fresh.c_str(),own.c_str(),MOVEFILE_REPLACE_EXISTING)){if(moved)MoveFileExW(old.c_str(),own.c_str(),0);throw std::runtime_error("#LOC_Update_Error_Write");}
    DeleteFileW(old.c_str());
}
// Unpacks and checks a package into versions\<version>, then makes it the version Polaris.exe opens.
// Nothing is changed when a file is missing or damaged. `progress` gets the fraction done.
// choose: also make it the version Polaris.exe opens.
inline void install(const fs::path& home,Source& source,const std::function<bool()>& cancelled={},const std::function<void(double)>& progress={},bool choose=true){
    const auto& manifest=source.manifest;Lock lock(home);auto launch=read_launch(home);
    auto versions=versions_directory(home),staging=versions/(L".incoming-"+std::to_wstring(GetCurrentProcessId())),target=version_directory(home,manifest.version);Bytes launcher;
    fs::create_directories(versions);remove_tree(staging);struct Discard{fs::path path;~Discard(){remove_tree(path);}} discard{staging};uint64_t total=0,done=0;for(const auto& file:manifest.files)total+=file.size;
    for(const auto& file:manifest.files){
        if(cancelled&&cancelled())throw std::runtime_error("#LOC_Update_Error_Cancelled");auto bytes=source.read(file.path);if(bytes.size()!=file.size||sha256(bytes.data(),bytes.size())!=file.sha256)throw std::runtime_error("#LOC_Update_Error_Damaged");
        if(file.path=="Polaris.exe")launcher=std::move(bytes);
        else{auto path=(staging/fs::u8path(file.path.substr(4))).make_preferred();fs::create_directories(path.parent_path());std::ofstream stream(path,std::ios::binary);if(!stream.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size())).flush())throw std::runtime_error("#LOC_Update_Error_Write");}
        done+=file.size;if(progress)progress(total?double(done)/double(total):1.0);
    }
    {Json json;json["format"]="polaris.package/2";json["version"]=manifest.version.text();json["kind"]=manifest.developer?"dev":"release";json["launcher"]=manifest.launcher;json["interface"]=manifest.host;json["files"]=Json::array();
        for(const auto& file:manifest.files)json["files"].push_back({{"path",file.path},{"size",file.size},{"sha256",file.sha256}});replace_file(staging/L"package.json",json.dump(1)+'\n');}
    // What is already there is replaced.
    if(is_file(target)){SetFileAttributesW(target.c_str(),FILE_ATTRIBUTE_NORMAL);DeleteFileW(target.c_str());}
    if(is_folder(target)){if(in_use(target))throw std::runtime_error("#LOC_Update_Error_InUse");if(!remove_folder(target))throw std::runtime_error("#LOC_Update_Error_Write");}
    // A virus scanner may still read the new files.
    for(int attempt=0;!MoveFileExW(staging.c_str(),target.c_str(),0);++attempt){if(attempt>=50)throw std::runtime_error("#LOC_Update_Error_Write");Sleep(100);}
    if(!is_file(home/launcher_name)||launch.launcher()<manifest.launcher){place_launcher(home,{reinterpret_cast<const char*>(launcher.data()),launcher.size()});launch.data["launcher"]=manifest.launcher;}
    auto names=launch.removals();names.erase(std::remove(names.begin(),names.end(),manifest.version.text()),names.end());launch.set_removals(names);
    launch.data["format"]=2;if(choose||!launch.version())launch.set_version(manifest.version);launch.save();
}

// ---- Versions placed by hand ----
// A version is added by unpacking its ZIP into versions\ (a folder holding package.json and app\, or one more folder around them),
// or by putting the ZIP there. It is checked and installed as versions\<version> at the next start; the version chosen to open stays.
// Removing a version is deleting its folder.
inline bool unpacked_package(const fs::path& folder){return is_file(folder/L"package.json")&&is_folder(folder/L"app");}
inline std::vector<fs::path> placed_packages(const fs::path& home){
    std::vector<fs::path> result;std::error_code error;
    for(const auto& entry:fs::directory_iterator(versions_directory(home),error)){const auto path=entry.path();const auto name=path.filename().wstring();if(name.empty()||name[0]==L'.')continue;
        if(is_file(path)){if(_wcsicmp(path.extension().c_str(),L".zip")==0)result.push_back(path);continue;}
        if(!is_folder(path))continue;if(unpacked_package(path)){result.push_back(path);continue;}
        // An installed version keeps its package.json beside polaris.dll, not in app\.
        if(parse_version(path.filename().u8string()))continue;
        std::vector<fs::path> inner;for(const auto& child:fs::directory_iterator(path,error))if(is_folder(child.path())&&unpacked_package(child.path()))inner.push_back(child.path());
        result.push_back(inner.size()==1?inner.front():path);}
    std::sort(result.begin(),result.end());return result;
}
// To the Recycle Bin, as the user put it there.
inline void recycle(const fs::path& path){
    auto from=path.wstring();from.push_back(L'\0');SHFILEOPSTRUCTW operation{};operation.wFunc=FO_DELETE;operation.pFrom=from.c_str();operation.fFlags=FOF_ALLOWUNDO|FOF_NOCONFIRMATION|FOF_NOERRORUI|FOF_SILENT;
    if(SHFileOperationW(&operation)!=0||operation.fAnyOperationsAborted){if(is_folder(path))remove_tree(path);else DeleteFileW(path.c_str());}
}
// Installs what was placed. The items that could not be installed are left as they are and returned with their reasons.
struct PlacedProblem{fs::path path;std::string error;};
inline std::vector<PlacedProblem> install_placed(const fs::path& home){
    std::vector<PlacedProblem> problems;
    for(const auto& path:placed_packages(home)){
        // The folder put into versions\, not the one inside it.
        const auto top=path.parent_path()==versions_directory(home)?path:path.parent_path();
        bool same=false;
        try{Source source(path);const auto target=version_directory(home,source.manifest.version);std::error_code error;same=fs::equivalent(top,target,error);
            if(same||!intact(target,source.manifest.version))install(home,source,{},{},false);}
        catch(const std::exception& error){problems.push_back({top,error.what()});continue;}
        // Installed (or already there): what was placed goes, once the ZIP is closed. Placed as versions\<version>, it has become the version.
        if(!same)recycle(top);}
    return problems;
}
}
