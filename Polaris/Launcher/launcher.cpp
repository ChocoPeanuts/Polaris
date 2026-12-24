#include "Launcher/launcher.hpp"
#include "Launcher/host.hpp"
#include "Launcher/log.hpp"
#include <shellapi.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <commctrl.h>

namespace polaris::launcher {
std::wstring wide(const std::string& text){int n=MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),nullptr,0);std::wstring result(size_t(n),L'\0');MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),result.data(),n);return result;}
namespace {
bool english_=false;std::ofstream log_;fs::path log_path_;
const Json& dictionary(){
    static Json loaded[2];auto& found=loaded[english_];if(!found.is_null())return found;
    const auto resource=FindResourceW(nullptr,english_?L"POLARIS_EN":L"POLARIS_JP",MAKEINTRESOURCEW(10));const auto held=resource?LoadResource(nullptr,resource):nullptr;if(!held)fail("The dictionary is missing");
    const auto* bytes=static_cast<const char*>(LockResource(held));return found=Json::parse(bytes,bytes+SizeofResource(nullptr,resource));
}
}
std::wstring text(const std::string& key,const std::wstring& value){const auto& values=dictionary();auto found=values.find(key);auto result=wide(found==values.end()?key:found->get<std::string>());if(auto at=result.find(L"<<1>>");at!=std::wstring::npos)result.replace(at,5,value);return result;}
void choose_language(const std::optional<fs::path>& home){
    english_=PRIMARYLANGID(GetUserDefaultUILanguage())!=LANG_JAPANESE;if(!home)return;
    try{const auto settings=Json::parse(read_file(user_directory(*home)/L"settings.json"));if(auto ui=settings.find("ui_settings");ui!=settings.end()&&ui->contains("language"))english_=ui->at("language")=="en";}catch(const std::exception&){}
}
void log(const std::string& stage,const std::string& detail){
    // The text of a Windows error is in the code page of Windows.
    auto line=detail;if(!line.empty()&&!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,line.data(),int(line.size()),nullptr,0)){std::wstring value(line.size(),L'\0');value.resize(size_t(MultiByteToWideChar(CP_ACP,0,line.data(),int(line.size()),value.data(),int(value.size()))));line=fs::path(value).u8string();}
    log_line(log_,stage,line);
}
std::wstring error_text(const std::string& error){if(error.rfind("#LOC_",0)==0)return text(error);log("error",error);return text("#LOC_Error_Internal",log_path_.wstring());}
int message(HWND owner,const std::wstring& text,UINT type){return MessageBoxW(owner,text.c_str(),L"Polaris",type|MB_SETFOREGROUND);}
fs::path own_path(){std::wstring name(32768,L'\0');auto size=GetModuleFileNameW(nullptr,name.data(),DWORD(name.size()));if(!size||size>=name.size())fail("Cannot locate Polaris.exe");name.resize(size);return name;}
namespace {
constexpr const wchar_t* uninstall_key=L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Polaris";
constexpr const wchar_t* application_id=L"SPARK.Polaris";
fs::path shortcut_path(){return known_folder(FOLDERID_Programs)/L"Polaris.lnk";}
std::wstring quoted(const std::wstring& text){std::wstring result=L"\"";size_t slashes=0;for(wchar_t c:text){if(c==L'\\'){++slashes;continue;}if(c==L'\"'){result.append(slashes*2+1,L'\\');result+=c;}else{result.append(slashes,L'\\');result+=c;}slashes=0;}result.append(slashes*2,L'\\');return result+L'\"';}
bool same_file(const fs::path& a,const fs::path& b){std::error_code error;return fs::equivalent(a,b,error)&&!error;}
void set_string(HKEY key,const wchar_t* name,const std::wstring& value){RegSetValueExW(key,name,0,REG_SZ,reinterpret_cast<const BYTE*>(value.c_str()),DWORD((value.size()+1)*sizeof(wchar_t)));}
void set_number(HKEY key,const wchar_t* name,DWORD value){RegSetValueExW(key,name,0,REG_DWORD,reinterpret_cast<const BYTE*>(&value),sizeof(value));}
std::wstring display_version(const fs::path& home){auto version=read_launch(home).version();return version?wide(version->text()):std::wstring{};}
// The entry of Polaris in Windows settings (Apps), with its uninstall command.
void write_uninstall_entry(const fs::path& home){
    HKEY key=nullptr;if(RegCreateKeyExW(HKEY_CURRENT_USER,uninstall_key,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)!=ERROR_SUCCESS)return;const auto exe=(home/launcher_name).wstring();
    set_string(key,L"DisplayName",L"Polaris");set_string(key,L"Publisher",L"SPARK");set_string(key,L"DisplayIcon",exe+L",0");set_string(key,L"InstallLocation",home.wstring());
    set_string(key,L"UninstallString",quoted(exe)+L" --uninstall");set_number(key,L"NoModify",1);set_number(key,L"NoRepair",1);if(auto version=display_version(home);!version.empty())set_string(key,L"DisplayVersion",version);RegCloseKey(key);
}
template<class T> struct Com{T* value=nullptr;~Com(){if(value)value->Release();}T** out(){return &value;}T* operator->(){return value;}};
// The Start menu entry. Its application ID groups the window and a taskbar pin with it.
void write_shortcut(const fs::path& home){
    Com<IShellLinkW> link;if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(link.out()))))return;const auto exe=(home/launcher_name).wstring();
    link->SetPath(exe.c_str());link->SetWorkingDirectory(home.c_str());link->SetIconLocation(exe.c_str(),0);link->SetDescription(L"Polaris");
    Com<IPropertyStore> store;if(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(store.out())))){PROPVARIANT value;if(SUCCEEDED(InitPropVariantFromString(application_id,&value))){store->SetValue(PKEY_AppUserModel_ID,value);store->Commit();PropVariantClear(&value);}}
    Com<IPersistFile> file;if(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(file.out()))))file->Save(shortcut_path().c_str(),TRUE);
}
bool process_alive(DWORD pid){Handle process(OpenProcess(SYNCHRONIZE,FALSE,pid));return process.value&&WaitForSingleObject(process.value,0)==WAIT_TIMEOUT;}
}
std::vector<std::wstring> prepare_home(const fs::path& home,bool register_it,bool fresh){
    std::vector<std::wstring> missing;Lock lock(home);auto launch=read_launch(home);
    for(const auto& folder:{home,versions_directory(home),user_directory(home)})if(!is_folder(folder)){fs::create_directories(folder);missing.push_back(folder.wstring());}
    // The slots folder may be empty and is made when it is used: not reported.
    fs::create_directories(user_directory(home)/L"slots");
    if(launch.rebuilt){launch.data["format"]=2;missing.push_back((home/L"launch.json").wstring());}
    // The copy in the Polaris folder is the one the shortcut opens; a newer Polaris.exe replaces it.
    const auto own=home/launcher_name,self=own_path();
    if(!is_file(own)||(launch.launcher()<launcher_revision&&!same_file(self,own))){if(!is_file(own))missing.push_back(own.wstring());place_launcher(home,read_file(self));launch.data["launcher"]=launcher_revision;}
    if(launch.rebuilt||!missing.empty())launch.save();
    if(register_it){HKEY key=nullptr;if(RegCreateKeyExW(HKEY_CURRENT_USER,registry_key,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)==ERROR_SUCCESS){set_string(key,L"Home",home.wstring());RegCloseKey(key);}
        if(!is_file(shortcut_path())||fresh)write_shortcut(home);write_uninstall_entry(home);}
    if(fresh)missing.clear();return missing;
}
namespace {
// ---- Choosing and opening a version ----
struct Started{fs::path home;std::string version;bool done=false;};
void ready(void* context){
    auto* started=static_cast<Started*>(context);started->done=true;
    try{Lock lock(started->home,5000);auto launch=read_launch(started->home);if(launch.data.contains("starting")){launch.data.erase("starting");launch.save();}}catch(const std::exception&){}
    if(!environment_home()){HKEY key=nullptr;if(RegOpenKeyExW(HKEY_CURRENT_USER,uninstall_key,0,KEY_SET_VALUE,&key)==ERROR_SUCCESS){set_string(key,L"DisplayVersion",wide(started->version));RegCloseKey(key);}}
}
enum class Choice{Open,Other,Install,Close};
std::string question_text(const std::wstring& question){return fs::path(question).u8string();}
// A question with its own buttons (TaskDialog).
Choice ask(const std::wstring& question,bool open,const std::wstring& open_label,bool other,bool install){
    const auto other_label=text("#LOC_Launcher_OtherVersion"),install_label=text("#LOC_Launcher_Reinstall"),close_label=text("#LOC_Launcher_Close");log("question",question_text(question));
    std::vector<TASKDIALOG_BUTTON> buttons;if(open)buttons.push_back({int(Choice::Open)+100,open_label.c_str()});if(other)buttons.push_back({int(Choice::Other)+100,other_label.c_str()});if(install)buttons.push_back({int(Choice::Install)+100,install_label.c_str()});buttons.push_back({int(Choice::Close)+100,close_label.c_str()});
    TASKDIALOGCONFIG config{};config.cbSize=sizeof(config);config.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_POSITION_RELATIVE_TO_WINDOW;config.pszWindowTitle=L"Polaris";config.pszMainIcon=TD_WARNING_ICON;config.pszContent=question.c_str();
    config.cButtons=UINT(buttons.size());config.pButtons=buttons.data();config.nDefaultButton=buttons.front().nButtonID;int pressed=0;
    if(FAILED(TaskDialogIndirect(&config,&pressed,nullptr,nullptr))||pressed<100)return Choice::Close;return Choice(pressed-100);
}
std::optional<Version> newest_intact(const fs::path& home,const std::optional<Version>& except={}){for(const auto& item:installed_versions(home))if(item.intact&&(!except||item.version!=*except))return item.version;return {};}
int open_version(const fs::path& home,const Version& version,bool& opened){
    const auto folder=version_directory(home,version);const auto canonical=home/launcher_name;
    // The DLLs of the version (Qt, the C++ runtime) are found beside polaris.dll; Windows folders after it.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);AddDllDirectory(folder.c_str());
    HMODULE module=LoadLibraryExW((folder/library_name).c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);if(!module)return -1;
    auto interface_revision=reinterpret_cast<PolarisInterface>(GetProcAddress(module,"polaris_interface"));auto run=reinterpret_cast<PolarisRun>(GetProcAddress(module,"polaris_run"));
    if(!interface_revision||!run||interface_revision()!=host_interface){FreeLibrary(module);return -2;}
    Started started{home,version.text()};const auto home_text=home.wstring(),launcher_text=canonical.wstring(),folder_text=folder.wstring();
    PolarisHost host{int(sizeof(PolarisHost)),home_text.c_str(),launcher_text.c_str(),folder_text.c_str(),&started,&ready};
    const int code=run(&host);opened=started.done;return code;
}
// Versions put into versions\ by hand.
void take_placed(const fs::path& home){
    const auto problems=install_placed(home);if(problems.empty())return;std::wstring list=text("#LOC_Launcher_NotAdded");
    for(const auto& item:problems)list+=L"\n"+item.path.filename().wstring()+L": "+error_text(item.error);message(nullptr,list,MB_OK|MB_ICONWARNING);
}
int launch(const fs::path& home){
    std::optional<Version> failed;std::wstring problem;take_placed(home);
    for(;;){
        std::optional<Version> chosen;
        {Lock lock(home);auto launch=read_launch(home);finish_removals(launch);
            // A version that ended before its window opened, last time.
            if(auto starting=launch.data.find("starting");starting!=launch.data.end()){auto version=starting->is_object()?parse_version(starting->value("version",std::string{})):std::nullopt;const auto pid=starting->is_object()?starting->value("pid",0u):0u;
                if(!pid||!process_alive(DWORD(pid))){if(version&&!failed){failed=version;problem=text("#LOC_Launcher_LastEnded",wide(version->text()));}launch.data.erase("starting");launch.save();}}
            chosen=launch.version();}
        const auto other=newest_intact(home,chosen);
        if(failed&&chosen&&*failed==*chosen){
            switch(ask(problem,true,text("#LOC_Launcher_OpenAgain"),other.has_value(),true)){case Choice::Open:break;case Choice::Other:chosen=other;break;case Choice::Install:chosen.reset();break;default:return 1;}
            failed.reset();if(!chosen){if(!run_installer({home,false,L""}))return 1;continue;}
        }else if(chosen&&is_folder(version_directory(home,*chosen))&&!intact(version_directory(home,*chosen),*chosen)){
            switch(ask(text("#LOC_Launcher_Missing",wide(chosen->text())),false,L"",other.has_value(),true)){case Choice::Other:chosen=other;break;case Choice::Install:if(!run_installer({home,false,text("#LOC_Launcher_ReinstallVersion",wide(chosen->text()))}))return 1;continue;default:return 1;}
        }else if(!chosen||!intact(version_directory(home,*chosen),*chosen))chosen=newest_intact(home);
        if(!chosen){message(nullptr,text("#LOC_Launcher_NoVersion"),MB_OK|MB_ICONWARNING);if(!run_installer({home,false,text("#LOC_Launcher_NoVersion")}))return 1;continue;}
        {Lock lock(home);auto launch=read_launch(home);launch.set_version(*chosen);launch.data["starting"]={{"version",chosen->text()},{"pid",GetCurrentProcessId()}};launch.save();}
        bool opened=false;log("open",chosen->text());log_.close();const int code=open_version(home,*chosen,opened);if(opened)return code;log_path_=open_log(log_,user_directory(home),log_path_);log("open.failed",chosen->text()+", code "+std::to_string(code));
        {Lock lock(home);auto launch=read_launch(home);launch.data.erase("starting");launch.save();}
        failed=*chosen;problem=code==-2?text("#LOC_Launcher_WrongInterface",wide(chosen->text())):code==-1?text("#LOC_Launcher_NotLoaded",wide(chosen->text())):text("#LOC_Launcher_NotOpened",wide(chosen->text()));
        // After Qt has run in this process, another version needs a new process.
        if(code>=0){auto next=newest_intact(home,*chosen);if(!next||ask(problem,false,L"",true,false)!=Choice::Other)return code;{Lock lock(home);auto launch=read_launch(home);launch.set_version(*next);launch.save();}
            PROCESS_INFORMATION process{};STARTUPINFOW startup{};startup.cb=sizeof(startup);auto command=quoted((home/launcher_name).wstring())+L" --after "+std::to_wstring(GetCurrentProcessId());if(CreateProcessW((home/launcher_name).c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process)){CloseHandle(process.hThread);CloseHandle(process.hProcess);}return code;}
    }
}
// ---- Uninstalling ----
int uninstall(const std::optional<fs::path>& home){
    const auto accept=text("#LOC_Launcher_Uninstall"),cancel=text("#LOC_Button_Cancel"),with_data=text("#LOC_Launcher_UninstallData");TASKDIALOG_BUTTON buttons[]={{IDOK,accept.c_str()},{IDCANCEL,cancel.c_str()}};TASKDIALOGCONFIG config{};config.cbSize=sizeof(config);config.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION;config.pszWindowTitle=L"Polaris";config.pszMainIcon=TD_WARNING_ICON;
    const std::wstring question=text("#LOC_Launcher_UninstallAsk")+(home?L"\n"+home->wstring():std::wstring{});config.pszContent=question.c_str();config.pszVerificationText=with_data.c_str();config.cButtons=2;config.pButtons=buttons;config.nDefaultButton=IDCANCEL;
    int pressed=0;BOOL data=FALSE;if(FAILED(TaskDialogIndirect(&config,&pressed,nullptr,&data))||pressed!=IDOK)return 1;
    std::wstring left;
    if(home&&is_folder(*home)){
        Lock lock(*home);for(const auto& item:installed_versions(*home))if(in_use(version_directory(*home,item.version))){message(nullptr,text("#LOC_Launcher_UninstallOpen"),MB_OK|MB_ICONWARNING);return 1;}
        // The folder may hold other files: only the versions and Polaris's own leftovers are removed.
        for(const auto& item:installed_versions(*home))remove_tree(version_directory(*home,item.version));auto launch=read_launch(*home);finish_removals(launch);RemoveDirectoryW(versions_directory(*home).c_str());DeleteFileW((*home/L"launch.json").c_str());if(data)remove_tree(user_directory(*home));
    }
    DeleteFileW(shortcut_path().c_str());RegDeleteTreeW(HKEY_CURRENT_USER,uninstall_key);RegDeleteTreeW(HKEY_CURRENT_USER,registry_key);RegDeleteKeyW(HKEY_CURRENT_USER,L"Software\\SPARK");
    if(home){const auto own=*home/launcher_name,self=own_path();
        // A running program cannot delete itself: a command deletes it and the folder once this one has ended.
        if(is_file(own)&&same_file(own,self)){wchar_t system[MAX_PATH];GetSystemDirectoryW(system,MAX_PATH);const auto shell=fs::path(system)/L"cmd.exe";
            auto command=quoted(shell.wstring())+L" /d /c ping -n 3 127.0.0.1 >nul & del /f /q "+quoted(own.wstring())+L" & rmdir "+quoted(home->wstring());
            PROCESS_INFORMATION process{};STARTUPINFOW startup{};startup.cb=sizeof(startup);if(CreateProcessW(shell.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,home->parent_path().c_str(),&startup,&process)){CloseHandle(process.hThread);CloseHandle(process.hProcess);}}
        else{DeleteFileW(own.c_str());RemoveDirectoryW(home->c_str());}}
    message(nullptr,text("#LOC_Launcher_Uninstalled"),MB_OK|MB_ICONINFORMATION);return 0;
}
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    using namespace polaris::launcher;
    SetCurrentProcessExplicitAppUserModelID(L"SPARK.Polaris");CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES|ICC_PROGRESS_CLASS};InitCommonControlsEx(&controls);
    try{
        int count=0;auto* values=CommandLineToArgvW(GetCommandLineW(),&count);DWORD previous=0;bool remove=false;
        for(int i=1;i<count;++i){std::wstring value=values[i];if(value==L"--after"&&i+1<count)previous=DWORD(std::wcstoul(values[++i],nullptr,10));else if(value==L"--uninstall")remove=true;}LocalFree(values);
        // The window that asked for the restart closes first, so its version can be removed.
        if(previous){Handle window(OpenProcess(SYNCHRONIZE,FALSE,previous));if(window.value)WaitForSingleObject(window.value,60000);}
        const auto test=environment_home();std::optional<fs::path> home=test?test:registered_home();choose_language(home);
        if(remove)return uninstall(home);
        const bool fresh=!home||!is_folder(*home)||(!is_file(*home/L"launch.json")&&!is_folder(versions_directory(*home)));
        const auto open=[&](const fs::path& folder){log_path_=open_log(log_,user_directory(folder),previous?given_log():fs::path{});SetEnvironmentVariableW(log_variable,log_path_.c_str());log("launcher","revision "+std::to_string(launcher_revision)+(previous?", restart":""));};
        if(!fresh)open(*home);
        if(fresh){auto installed=run_installer({home.value_or(known_folder(FOLDERID_LocalAppData)/L"Polaris"),true,L""});if(!installed)return 0;home=installed;open(*home);log("installed");}
        else{
            // An older copy (a download, the desktop) hands over to the newer Polaris.exe of the Polaris folder.
            const auto own=*home/launcher_name;std::error_code error;
            if(is_file(own)&&!fs::equivalent(own,own_path(),error)&&read_launch(*home).launcher()>launcher_revision){
                auto command=std::wstring(L"\"")+own.wstring()+L"\"";PROCESS_INFORMATION process{};STARTUPINFOW startup{};startup.cb=sizeof(startup);
                if(CreateProcessW(own.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process)){CloseHandle(process.hThread);CloseHandle(process.hProcess);return 0;}}
            auto missing=prepare_home(*home,!test,false);
            if(!missing.empty()){std::wstring list=text("#LOC_Launcher_Rebuilt");for(const auto& item:missing)list+=L"\n"+item;message(nullptr,list,MB_OK|MB_ICONWARNING);}
        }
        // A restart from within Polaris adds to the log; any other start replaces it.
        return launch(*home);
    }catch(const std::exception& error){message(nullptr,error_text(error.what()),MB_OK|MB_ICONERROR);return 1;}
}
