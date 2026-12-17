#include "Bundle/bundle.hpp"
#include <shlobj.h>

namespace {
using namespace polaris::bundle;
View resource(int id){auto module=GetModuleHandleW(nullptr);auto found=FindResourceW(module,MAKEINTRESOURCEW(id),MAKEINTRESOURCEW(10));if(!found)fail("Embedded runtime is missing");auto size=SizeofResource(module,found);auto loaded=LoadResource(module,found);auto* bytes=static_cast<const unsigned char*>(LockResource(loaded));if(!bytes||!size)fail("Cannot access embedded runtime");return {bytes,size};}
std::filesystem::path cache_root(){
    auto length=GetEnvironmentVariableW(L"POLARIS_RUNTIME_CACHE",nullptr,0);if(length){std::wstring value(length,L'\0');if(GetEnvironmentVariableW(L"POLARIS_RUNTIME_CACHE",value.data(),length)!=length-1)throw std::runtime_error("Invalid runtime cache override");value.pop_back();auto path=std::filesystem::path(value);if(!path.is_absolute())throw std::runtime_error("Runtime cache path must be absolute");return path;}
    PWSTR value=nullptr;auto status=SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_CREATE,nullptr,&value);if(FAILED(status))throw std::runtime_error("Cannot locate LocalAppData");std::filesystem::path path(value);CoTaskMemFree(value);return path/L"Polaris"/L"runtime";
}
void safe_directory(const std::filesystem::path& root,const std::filesystem::path& relative){
    auto path=root;for(const auto& part:relative){path/=part;auto attrs=GetFileAttributesW(path.c_str());if(attrs==INVALID_FILE_ATTRIBUTES){if(!CreateDirectoryW(path.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)fail("Cannot create runtime directory");attrs=GetFileAttributesW(path.c_str());}if(attrs==INVALID_FILE_ATTRIBUTES||!(attrs&FILE_ATTRIBUTE_DIRECTORY)||(attrs&FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("Invalid runtime directory");}
}
struct Attributes{uint64_t size=0,time=0;bool exists=false;};
Attributes attributes(const std::filesystem::path& path){WIN32_FILE_ATTRIBUTE_DATA data{};if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data)){auto code=GetLastError();if(code==ERROR_FILE_NOT_FOUND||code==ERROR_PATH_NOT_FOUND)return {};fail("Cannot inspect runtime file");}if(data.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("Invalid runtime file");return {(uint64_t(data.nFileSizeHigh)<<32)|data.nFileSizeLow,(uint64_t(data.ftLastWriteTime.dwHighDateTime)<<32)|data.ftLastWriteTime.dwLowDateTime,true};}
std::filesystem::path extended_path(const std::filesystem::path& path){auto normalized=path.lexically_normal();normalized.make_preferred();auto name=normalized.wstring();if(name.compare(0,4,L"\\\\?\\")==0)return normalized;return std::filesystem::path(name.compare(0,2,L"\\\\")==0?L"\\\\?\\UNC\\"+name.substr(2):L"\\\\?\\"+name);}
struct Runtime{std::filesystem::path root,directory;std::wstring folder,lock_prefix;};
// "<major>.<minor>.<patch>-<64 lowercase hex>", exactly as prepare() names a runtime; id receives the hex part.
bool runtime_folder_name(const std::wstring& name,std::wstring& id){
    auto dash=name.rfind(L'-');if(dash==std::wstring::npos||name.size()-dash-1!=64)return false;id=name.substr(dash+1);for(wchar_t c:id)if(!((c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f')))return false;
    int dots=0;bool digit=false;for(wchar_t c:name.substr(0,dash)){if(c==L'.'){if(!digit)return false;++dots;digit=false;}else if(c>=L'0'&&c<=L'9')digit=true;else return false;}return dots==2&&digit;
}
std::vector<std::pair<std::wstring,DWORD>> entries(const std::filesystem::path& directory){
    std::vector<std::pair<std::wstring,DWORD>> result;WIN32_FIND_DATAW data{};auto find=FindFirstFileExW((directory/L"*").c_str(),FindExInfoBasic,&data,FindExSearchNameMatch,nullptr,FIND_FIRST_EX_LARGE_FETCH);if(find==INVALID_HANDLE_VALUE)return result;
    do{std::wstring name=data.cFileName;if(name!=L"."&&name!=L"..")result.push_back({name,data.dwFileAttributes});}while(FindNextFileW(find,&data));FindClose(find);return result;
}
// Links are removed themselves, never followed. Failures are left for a later launch.
void remove_tree(const std::filesystem::path& path){
    for(const auto& [name,attrs]:entries(path)){auto child=path/name;if(attrs&FILE_ATTRIBUTE_DIRECTORY){if(attrs&FILE_ATTRIBUTE_REPARSE_POINT)RemoveDirectoryW(child.c_str());else remove_tree(child);}else{if(attrs&FILE_ATTRIBUTE_READONLY)SetFileAttributesW(child.c_str(),FILE_ATTRIBUTE_NORMAL);DeleteFileW(child.c_str());}}
    RemoveDirectoryW(path.c_str());
}
// A running program's image cannot be opened for writing, so any running bin/*.exe of that runtime fails here.
// (Renaming the folder is no test: Windows allows renaming a directory that holds a running executable.)
bool runtime_in_use(const std::filesystem::path& directory){
    for(const auto& [name,attrs]:entries(directory/L"bin")){if(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))continue;auto extension=std::filesystem::path(name).extension().wstring();CharLowerBuffW(extension.data(),DWORD(extension.size()));if(extension!=L".exe")continue;
        auto file=CreateFileW((directory/L"bin"/name).c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE){if(GetLastError()==ERROR_FILE_NOT_FOUND)continue;return true;}CloseHandle(file);}
    return false;
}
// Runtimes of other versions/builds in the same cache root are removed once unused: only while that runtime's
// preparation lock is free and none of its programs is running. Unrelated names in the root are never touched.
void remove_old_runtimes(const Runtime& current){
    for(const auto& [name,attrs]:entries(current.root)){
        if(!(attrs&FILE_ATTRIBUTE_DIRECTORY)||(attrs&FILE_ATTRIBUTE_REPARSE_POINT)||name==current.folder)continue;std::wstring id;
        if(name.rfind(L".delete-",0)==0){if(runtime_folder_name(name.substr(8),id))remove_tree(current.root/name);continue;}
        if(!runtime_folder_name(name,id))continue;
        Handle lock(CreateMutexW(nullptr,FALSE,(current.lock_prefix+id).c_str()));if(!lock.value)continue;auto wait=WaitForSingleObject(lock.value,0);if(wait!=WAIT_OBJECT_0&&wait!=WAIT_ABANDONED)continue;
        if(runtime_in_use(current.root/name)){ReleaseMutex(lock.value);continue;}auto aside=current.root/(L".delete-"+name);if(MoveFileExW((current.root/name).c_str(),aside.c_str(),0))remove_tree(aside);ReleaseMutex(lock.value);
    }
}
Runtime prepare(){
    auto source=resource(202);auto manifest=parse(source);auto id=digest(source);auto root=extended_path(cache_root());std::filesystem::create_directories(root);root=extended_path(std::filesystem::canonical(root));auto folder=std::wstring(POLARIS_BUNDLE_VERSION_W)+L"-"+hex(id);auto directory=root/folder;
    auto rootName=root.wstring();CharUpperBuffW(rootName.data(),DWORD(rootName.size()));auto mutexHash=digest({reinterpret_cast<const unsigned char*>(rootName.data()),rootName.size()*sizeof(wchar_t)});auto prefix=L"Local\\Polaris.runtime."+hex(mutexHash)+L".";auto name=prefix+hex(id);
    Handle mutex(CreateMutexW(nullptr,FALSE,name.c_str()));if(!mutex.value)fail("Cannot lock runtime cache");auto wait=WaitForSingleObject(mutex.value,120000);if(wait!=WAIT_OBJECT_0&&wait!=WAIT_ABANDONED)throw std::runtime_error("Runtime cache is busy");struct Release{HANDLE mutex;~Release(){ReleaseMutex(mutex);}} release{mutex.value};safe_directory(root,folder);
    auto marker=directory/L"runtime.ready";std::vector<uint64_t> previous;bool complete=false;
    if(attributes(marker).exists){try{auto bytes=read(marker);Reader reader{{bytes.data(),bytes.size()}};auto hash=reader.take(32);if(std::memcmp(hash.data,id.data(),32))throw std::runtime_error("Different runtime marker");for(size_t i=0;i<manifest.files.size();++i)previous.push_back(reader.get<uint64_t>());complete=reader.at==bytes.size();}catch(const std::exception&){previous.clear();}}
    std::set<std::filesystem::path> verifiedDirectories;std::vector<size_t> repairs;Bytes markerBytes;append(markerBytes,{id.data(),id.size()});bool changed=!complete;
    for(size_t i=0;i<manifest.files.size();++i){const auto& file=manifest.files[i];if(verifiedDirectories.insert(file.path.parent_path()).second)safe_directory(directory,file.path.parent_path());auto path=directory/file.path;auto info=attributes(path);bool ready=info.exists&&info.size==file.size;if(ready&&(!complete||info.time!=previous[i])){ready=file_digest(path)==file.hash;changed=true;}if(!ready)repairs.push_back(i);append(markerBytes,info.time);}
    if(!repairs.empty()){
        auto data=decompress(resource(201),manifest);
        for(size_t i:repairs){const auto& file=manifest.files[i];View bytes{data.data()+size_t(file.offset),size_t(file.size)};if(digest(bytes)!=file.hash)throw std::runtime_error("Runtime member integrity failure");write(directory/file.path,bytes);auto info=attributes(directory/file.path);if(!info.exists||info.size!=file.size)throw std::runtime_error("Runtime file size mismatch");std::memcpy(markerBytes.data()+32+i*sizeof(uint64_t),&info.time,sizeof(uint64_t));}changed=true;
    }
    if(changed)write(marker,{markerBytes.data(),markerBytes.size()});return {root,directory,folder,prefix};
}
std::wstring quoted(const std::wstring& text){std::wstring result=L"\"";size_t slashes=0;for(wchar_t c:text){if(c==L'\\'){++slashes;continue;}if(c==L'\"'){result.append(slashes*2+1,L'\\');result+=c;}else{result.append(slashes,L'\\');result+=c;}slashes=0;}result.append(slashes*2,L'\\');return result+L'\"';}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR arguments,int show){
    try{
        auto runtime=prepare();auto executable=runtime.directory/L"bin"/L"polaris_desktop.exe";auto command=quoted(executable.wstring());if(arguments&&*arguments)command+=L" "+std::wstring(arguments);
        STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=WORD(show);PROCESS_INFORMATION process{};
        if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process))fail("Cannot start Polaris");Handle child(process.hProcess),thread(process.hThread);
        // Cleanup runs after Polaris has started, so it never delays startup; any failure is ignored.
        try{remove_old_runtimes(runtime);}catch(...){}
        if(WaitForSingleObject(child.value,INFINITE)!=WAIT_OBJECT_0)fail("Cannot wait for Polaris");DWORD code=1;if(!GetExitCodeProcess(child.value,&code))fail("Cannot obtain Polaris exit code");return int(code);
    }catch(const std::exception& error){std::wstring detail;try{detail=wide(error.what());}catch(...){int size=MultiByteToWideChar(CP_ACP,0,error.what(),-1,nullptr,0);if(size>0){detail.resize(size);MultiByteToWideChar(CP_ACP,0,error.what(),-1,detail.data(),size);detail.pop_back();}}auto text=L"Polarisの起動用ファイルを準備できませんでした。\n\n"+detail;MessageBoxW(nullptr,text.c_str(),L"Polaris",MB_OK|MB_ICONERROR);return 1;}
}
