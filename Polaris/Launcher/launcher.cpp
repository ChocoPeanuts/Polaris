#include "Launcher/launcher.hpp"
#include "Launcher/host.hpp"
#include <shellapi.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <commctrl.h>

namespace polaris::launcher {
std::wstring wide(const std::string& text){int n=MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),nullptr,0);std::wstring result(size_t(n),L'\0');MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),result.data(),n);return result;}
std::wstring error_text(const std::string& text){
    static const std::pair<const char*,const wchar_t*> known[]={{"#LOC_Update_Error_Package",L"Polarisの配布物ではありません。"},{"#LOC_Update_Error_Damaged",L"ファイルが壊れているか、不足しています。"},
        {"#LOC_Update_Error_Write",L"Polarisのフォルダーへ書き込めません。"},{"#LOC_Update_Error_InUse",L"同じバージョンが起動中です。終了してからやり直してください。"},{"#LOC_Update_Error_Cancelled",L"中止しました。"},
        {"#LOC_Update_Error_Network",L"GitHubに接続できません。"},{"#LOC_Update_Error_Limit",L"GitHubへの接続回数が上限に達しました。しばらくしてからやり直してください。"}};
    for(const auto& [key,value]:known)if(text==key)return value;return wide(text);
}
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
// A question with its own buttons (TaskDialog).
Choice ask(const std::wstring& text,bool open,const wchar_t* open_label,bool other,bool install){
    std::vector<TASKDIALOG_BUTTON> buttons;if(open)buttons.push_back({int(Choice::Open)+100,open_label});if(other)buttons.push_back({int(Choice::Other)+100,L"別のバージョンで開く"});if(install)buttons.push_back({int(Choice::Install)+100,L"インストールし直す"});buttons.push_back({int(Choice::Close)+100,L"閉じる"});
    TASKDIALOGCONFIG config{};config.cbSize=sizeof(config);config.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_POSITION_RELATIVE_TO_WINDOW;config.pszWindowTitle=L"Polaris";config.pszMainIcon=TD_WARNING_ICON;config.pszContent=text.c_str();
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
    const auto problems=install_placed(home);if(problems.empty())return;std::wstring text=L"versions に置かれた次のものを追加できませんでした。";
    for(const auto& item:problems)text+=L"\n"+item.path.filename().wstring()+L"："+error_text(item.error);message(nullptr,text,MB_OK|MB_ICONWARNING);
}
int launch(const fs::path& home){
    std::optional<Version> failed;std::wstring problem;take_placed(home);
    for(;;){
        std::optional<Version> chosen;
        {Lock lock(home);auto launch=read_launch(home);finish_removals(launch);
            // A version that ended before its window opened, last time.
            if(auto starting=launch.data.find("starting");starting!=launch.data.end()){auto version=starting->is_object()?parse_version(starting->value("version",std::string{})):std::nullopt;const auto pid=starting->is_object()?starting->value("pid",0u):0u;
                if(!pid||!process_alive(DWORD(pid))){if(version&&!failed){failed=version;problem=L"前回、"+wide(version->text())+L" を開いている途中でPolarisが終了しました。";}launch.data.erase("starting");launch.save();}}
            chosen=launch.version();}
        const auto other=newest_intact(home,chosen);
        if(failed&&chosen&&*failed==*chosen){
            switch(ask(problem,true,L"もう一度開く",other.has_value(),true)){case Choice::Open:break;case Choice::Other:chosen=other;break;case Choice::Install:chosen.reset();break;default:return 1;}
            failed.reset();if(!chosen){if(!run_installer({home,false,L""}))return 1;continue;}
        }else if(chosen&&is_folder(version_directory(home,*chosen))&&!intact(version_directory(home,*chosen),*chosen)){
            switch(ask(wide(chosen->text())+L" のファイルが欠けています。",false,L"",other.has_value(),true)){case Choice::Other:chosen=other;break;case Choice::Install:if(!run_installer({home,false,wide(chosen->text())+L" をインストールし直します。"}))return 1;continue;default:return 1;}
        }else if(!chosen||!intact(version_directory(home,*chosen),*chosen))chosen=newest_intact(home);
        if(!chosen){message(nullptr,L"開けるバージョンがありません。インストールしてください。",MB_OK|MB_ICONWARNING);if(!run_installer({home,false,L"開けるバージョンがありません。"}))return 1;continue;}
        {Lock lock(home);auto launch=read_launch(home);launch.set_version(*chosen);launch.data["starting"]={{"version",chosen->text()},{"pid",GetCurrentProcessId()}};launch.save();}
        bool opened=false;const int code=open_version(home,*chosen,opened);if(opened)return code;
        {Lock lock(home);auto launch=read_launch(home);launch.data.erase("starting");launch.save();}
        failed=*chosen;problem=code==-2?wide(chosen->text())+L" はこのPolaris.exeでは開けません。":code==-1?wide(chosen->text())+L" を読み込めませんでした。":wide(chosen->text())+L" を開けませんでした。";
        // After Qt has run in this process, another version needs a new process.
        if(code>=0){auto next=newest_intact(home,*chosen);if(!next||ask(problem,false,L"",true,false)!=Choice::Other)return code;{Lock lock(home);auto launch=read_launch(home);launch.set_version(*next);launch.save();}
            PROCESS_INFORMATION process{};STARTUPINFOW startup{};startup.cb=sizeof(startup);auto command=quoted((home/launcher_name).wstring());if(CreateProcessW((home/launcher_name).c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process)){CloseHandle(process.hThread);CloseHandle(process.hProcess);}return code;}
    }
}
// ---- Uninstalling ----
int uninstall(const std::optional<fs::path>& home){
    TASKDIALOG_BUTTON buttons[]={{IDOK,L"アンインストール"},{IDCANCEL,L"キャンセル"}};TASKDIALOGCONFIG config{};config.cbSize=sizeof(config);config.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION;config.pszWindowTitle=L"Polaris";config.pszMainIcon=TD_WARNING_ICON;
    const std::wstring text=L"Polarisをアンインストールしますか？"+(home?L"\n"+home->wstring():std::wstring{});config.pszContent=text.c_str();config.pszVerificationText=L"入力・セーブデータも削除する";config.cButtons=2;config.pButtons=buttons;config.nDefaultButton=IDCANCEL;
    int pressed=0;BOOL data=FALSE;if(FAILED(TaskDialogIndirect(&config,&pressed,nullptr,&data))||pressed!=IDOK)return 1;
    std::wstring left;
    if(home&&is_folder(*home)){
        Lock lock(*home);for(const auto& item:installed_versions(*home))if(in_use(version_directory(*home,item.version))){message(nullptr,L"Polarisを閉じてからアンインストールしてください。",MB_OK|MB_ICONWARNING);return 1;}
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
    message(nullptr,L"Polarisをアンインストールしました。",MB_OK|MB_ICONINFORMATION);return 0;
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
        const auto test=environment_home();std::optional<fs::path> home=test?test:registered_home();
        if(remove)return uninstall(home);
        const bool fresh=!home||!is_folder(*home)||(!is_file(*home/L"launch.json")&&!is_folder(versions_directory(*home)));
        if(fresh){auto installed=run_installer({home.value_or(known_folder(FOLDERID_LocalAppData)/L"Polaris"),true,L""});if(!installed)return 0;home=installed;}
        else{
            // An older copy (a download, the desktop) hands over to the newer Polaris.exe of the Polaris folder.
            const auto own=*home/launcher_name;std::error_code error;
            if(is_file(own)&&!fs::equivalent(own,own_path(),error)&&read_launch(*home).launcher()>launcher_revision){
                auto command=std::wstring(L"\"")+own.wstring()+L"\"";PROCESS_INFORMATION process{};STARTUPINFOW startup{};startup.cb=sizeof(startup);
                if(CreateProcessW(own.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process)){CloseHandle(process.hThread);CloseHandle(process.hProcess);return 0;}}
            auto missing=prepare_home(*home,!test,false);
            if(!missing.empty()){std::wstring text=L"次のファイル・フォルダーが見つからなかったため、作り直しました。";for(const auto& item:missing)text+=L"\n"+item;message(nullptr,text,MB_OK|MB_ICONWARNING);}
        }
        return launch(*home);
    }catch(const std::exception& error){message(nullptr,error_text(error.what()),MB_OK|MB_ICONERROR);return 1;}
}
