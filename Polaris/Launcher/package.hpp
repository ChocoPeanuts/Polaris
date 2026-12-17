#pragma once
// Installed versions, launch settings and packages. Shared by the launcher (no Qt) and the application.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <nlohmann/json.hpp>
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
// Raised when the launcher itself changes: an installed launcher is replaced only by a newer one.
constexpr int launcher_revision=1;
constexpr uint64_t size_limit=512ull*1024*1024;
constexpr const wchar_t* launcher_name=L"Polaris.exe";
constexpr const char* channels[]={"release","dev"};

[[noreturn]] inline void fail(const char* message){throw std::system_error(int(GetLastError()),std::system_category(),message);}
struct Handle{
    HANDLE value;
    explicit Handle(HANDLE h=nullptr):value(h){}
    ~Handle(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;
};

// v<release>.<development>.<update>: development 0 is a release, any other number a development version.
struct Version{
    unsigned release=0,development=0,update=0;
    bool developer()const{return development>0;}
    const char* channel()const{return developer()?"dev":"release";}
    std::string text()const{return "v"+std::to_string(release)+"."+std::to_string(development)+"."+std::to_string(update);}
    friend bool operator<(const Version& a,const Version& b){return std::tie(a.release,a.development,a.update)<std::tie(b.release,b.development,b.update);}
    friend bool operator==(const Version& a,const Version& b){return !(a<b)&&!(b<a);}
};
inline std::optional<Version> parse_version(const std::string& text){
    if(text.empty()||text.front()!='v')return {};unsigned parts[3]={};size_t at=1;
    for(int i=0;i<3;++i){size_t begin=at;while(at<text.size()&&text[at]>='0'&&text[at]<='9'&&at-begin<6)parts[i]=parts[i]*10+unsigned(text[at++]-'0');if(at==begin||(text[begin]=='0'&&at-begin>1))return {};if(i<2&&(at>=text.size()||text[at++]!='.'))return {};}
    if(at!=text.size())return {};return Version{parts[0],parts[1],parts[2]};
}

// The one folder of Polaris: %LOCALAPPDATA%/Polaris, or POLARIS_HOME.
inline fs::path home_directory(){
    if(auto length=GetEnvironmentVariableW(L"POLARIS_HOME",nullptr,0);length>1){std::wstring value(length,L'\0');value.resize(GetEnvironmentVariableW(L"POLARIS_HOME",value.data(),length));fs::path path(value);if(!path.is_absolute())throw std::runtime_error("POLARIS_HOME must be an absolute path");return path.lexically_normal().make_preferred();}
    PWSTR value=nullptr;auto status=SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_DONT_VERIFY,nullptr,&value);if(FAILED(status)){CoTaskMemFree(value);throw std::runtime_error("Cannot locate LocalAppData");}
    fs::path path(value);CoTaskMemFree(value);return path/L"Polaris";
}
inline fs::path versions_directory(const fs::path& home){return home/L"versions";}
inline fs::path version_directory(const fs::path& home,const Version& version){return versions_directory(home)/fs::path(version.text());}
inline fs::path application(const fs::path& home,const Version& version){return version_directory(home,version)/L"bin"/L"polaris_desktop.exe";}
inline bool is_file(const fs::path& path){auto attributes=GetFileAttributesW(path.c_str());return attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&FILE_ATTRIBUTE_DIRECTORY);}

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

// ---- Launch settings: launch.json ----
// {"format":1,"mode":"release","launcher":1,"versions":{"release":"v1.0.0"},"pending":{"dev":"v1.1.0"}}
// A pending version has been unpacked but not started yet; the previous one stays until it has.
struct Launch{
    fs::path home;Json data=Json::object();bool rebuilt=false;// Not read from launch.json: saved by the launcher.
    std::optional<Version> read(const char* group,const std::string& channel)const{
        auto found=data.find(group);if(found==data.end()||!found->is_object())return {};auto value=found->find(channel);if(value==found->end()||!value->is_string())return {};
        auto version=parse_version(value->get<std::string>());if(!version||version->channel()!=channel||!is_file(application(home,*version)))return {};return version;
    }
    std::optional<Version> installed(const std::string& channel)const{return read("versions",channel);}
    std::optional<Version> pending(const std::string& channel)const{return read("pending",channel);}
    // What the mode would start now.
    std::optional<Version> next(const std::string& channel)const{auto version=pending(channel);return version?version:installed(channel);}
    std::string mode()const{return data.value("mode",std::string{})=="dev"?"dev":"release";}
    void erase_pending(const std::string& channel){if(auto found=data.find("pending");found!=data.end()&&found->is_object()){found->erase(channel);if(found->empty())data.erase("pending");}}
    void save()const{fs::create_directories(home);replace_file(home/L"launch.json",data.dump(2)+'\n');}
};
inline Launch read_launch(const fs::path& home){
    Launch launch{home};bool readable=false;
    if(is_file(home/L"launch.json"))try{launch.data=Json::parse(read_file(home/L"launch.json",1024*1024));readable=launch.data.is_object()&&(!launch.data.contains("mode")||launch.data.at("mode").is_string());}catch(const std::exception&){}
    if(readable)return launch;
    // Missing or damaged settings: the newest version found of each kind.
    launch.rebuilt=true;launch.data={{"format",1},{"mode","release"},{"versions",Json::object()}};std::error_code error;
    for(const auto& entry:fs::directory_iterator(versions_directory(home),error)){auto version=parse_version(entry.path().filename().u8string());if(!version||!is_file(application(home,*version)))continue;auto known=launch.installed(version->channel());if(!known||*known<*version)launch.data["versions"][version->channel()]=version->text();}
    if(!launch.installed("release")&&launch.installed("dev"))launch.data["mode"]="dev";return launch;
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
// The image of a running program cannot be opened for writing. (Windows lets its folder be renamed, so a rename is no test.)
inline bool in_use(const fs::path& version){
    std::error_code error;for(const auto& entry:fs::directory_iterator(version/L"bin",error)){if(_wcsicmp(entry.path().extension().c_str(),L".exe")!=0)continue;
        auto file=CreateFileW(entry.path().c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE){if(GetLastError()==ERROR_FILE_NOT_FOUND)continue;return true;}CloseHandle(file);}
    return false;
}
// Removes every version launch.json does not name, unless it is running. Other names are never touched. Call under the lock.
inline void remove_unused(const Launch& launch){
    std::set<std::string> kept;for(const char* group:{"versions","pending"})if(auto found=launch.data.find(group);found!=launch.data.end()&&found->is_object())for(const auto& value:*found)if(value.is_string())kept.insert(value.get<std::string>());
    std::error_code error;std::vector<fs::path> folders;for(const auto& entry:fs::directory_iterator(versions_directory(launch.home),error))folders.push_back(entry.path());
    for(const auto& path:folders){auto attributes=GetFileAttributesW(path.c_str());if(attributes==INVALID_FILE_ATTRIBUTES||!(attributes&FILE_ATTRIBUTE_DIRECTORY)||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))continue;
        auto name=path.filename().u8string();if(name.rfind(".delete-",0)==0||name.rfind(".incoming-",0)==0){remove_tree(path);continue;}
        if(!parse_version(name)||kept.count(name)||in_use(path))continue;auto aside=path.parent_path()/fs::u8path(".delete-"+name);remove_tree(aside);
        // A version just closed may still be read by a virus scanner.
        for(int attempt=0;attempt<30;++attempt){if(MoveFileExW(path.c_str(),aside.c_str(),0)){remove_tree(aside);break;}Sleep(100);}}
    DeleteFileW((launch.home/L"Polaris.exe.old").c_str());
}

// ---- Packages ----
// A package is a folder or ZIP holding package.json, Polaris.exe and app/.
struct File{std::string path,sha256;uint64_t size=0;};
struct Manifest{Version version;int launcher=0;std::vector<File> files;};
inline bool safe_path(const std::string& path){
    if(path.empty()||path.size()>400||path.back()=='/')return false;size_t begin=0;
    for(size_t i=0;i<=path.size();++i){if(i<path.size()){unsigned char c=static_cast<unsigned char>(path[i]);if(c<32||c>126||std::string_view("\\:*?\"<>|").find(char(c))!=std::string_view::npos)return false;if(c!='/')continue;}
        auto part=path.substr(begin,i-begin);if(part.empty()||part.back()=='.'||part.back()==' ')return false;begin=i+1;}
    return true;
}
inline Manifest read_manifest(std::string_view text){
    auto invalid=[]{return std::runtime_error("#LOC_Update_Error_Package");};Json json;try{json=Json::parse(text);}catch(const std::exception&){throw invalid();}
    try{
        if(json.at("format")!="polaris.package/1")throw invalid();auto version=parse_version(json.at("version").get<std::string>());if(!version)throw invalid();
        Manifest result{*version,json.at("launcher").get<int>(),{}};std::set<std::string> names;uint64_t total=0;
        for(const auto& item:json.at("files")){File file{item.at("path").get<std::string>(),item.at("sha256").get<std::string>(),item.at("size").get<uint64_t>()};auto name=file.path;std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return char(std::tolower(c));});
            if(!safe_path(file.path)||(file.path!="Polaris.exe"&&file.path.rfind("app/",0)!=0)||!names.insert(name).second||file.size>size_limit||(total+=file.size)>size_limit||names.size()>4096)throw invalid();result.files.push_back(std::move(file));}
        if(!names.count("polaris.exe")||!names.count("app/bin/polaris_desktop.exe"))throw invalid();return result;
    }catch(const Json::exception&){throw invalid();}
}
// Unpacks and checks a package, then names it in launch.json: as the version of its kind when there is none yet,
// otherwise as pending. Nothing is changed when a file is missing or damaged. `read` returns one file of the package.
inline void install(const fs::path& home,const Manifest& manifest,const std::function<Bytes(const std::string&)>& read,const std::function<bool()>& cancelled={}){
    Lock lock(home);auto launch=read_launch(home);const std::string channel=manifest.version.channel();auto current=launch.installed(channel);
    if(current&&*current==manifest.version){if(launch.data.contains("pending")){launch.erase_pending(channel);launch.save();}return;}
    auto versions=versions_directory(home),staging=versions/(L".incoming-"+std::to_wstring(GetCurrentProcessId())),target=version_directory(home,manifest.version);Bytes launcher;
    fs::create_directories(versions);remove_tree(staging);struct Discard{fs::path path;~Discard(){remove_tree(path);}} discard{staging};
    for(const auto& file:manifest.files){
        if(cancelled&&cancelled())throw std::runtime_error("#LOC_Update_Error_Cancelled");auto bytes=read(file.path);if(bytes.size()!=file.size||sha256(bytes.data(),bytes.size())!=file.sha256)throw std::runtime_error("#LOC_Update_Error_Damaged");
        if(file.path=="Polaris.exe"){launcher=std::move(bytes);continue;}
        auto path=(staging/fs::u8path(file.path.substr(4))).make_preferred();fs::create_directories(path.parent_path());std::ofstream stream(path,std::ios::binary);if(!stream.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size())).flush())throw std::runtime_error("#LOC_Update_Error_Write");
    }
    if(fs::exists(target)){if(in_use(target))throw std::runtime_error("#LOC_Update_Error_InUse");remove_tree(target);}
    // A virus scanner may still read the new files.
    for(int attempt=0;!MoveFileExW(staging.c_str(),target.c_str(),0);++attempt){if(attempt>=50)throw std::runtime_error("#LOC_Update_Error_Write");Sleep(100);}
    auto own=home/launcher_name;if(!is_file(own)||launch.data.value("launcher",0)<manifest.launcher){
        // A running launcher can be renamed but not overwritten.
        auto old=home/L"Polaris.exe.old",fresh=home/L"Polaris.exe.new";DeleteFileW(old.c_str());replace_file(fresh,{reinterpret_cast<const char*>(launcher.data()),launcher.size()});
        const bool moved=is_file(own);if(moved&&!MoveFileExW(own.c_str(),old.c_str(),MOVEFILE_REPLACE_EXISTING))throw std::runtime_error("#LOC_Update_Error_Write");
        if(!MoveFileExW(fresh.c_str(),own.c_str(),MOVEFILE_REPLACE_EXISTING)){if(moved)MoveFileExW(old.c_str(),own.c_str(),0);throw std::runtime_error("#LOC_Update_Error_Write");}
        launch.data["launcher"]=manifest.launcher;
    }
    const bool first=!launch.installed("release")&&!launch.installed("dev");if(!launch.data.contains("format"))launch.data["format"]=1;if(first)launch.data["mode"]=channel;
    launch.erase_pending(channel);launch.data[current?"pending":"versions"][channel]=manifest.version.text();launch.save();
}
}
