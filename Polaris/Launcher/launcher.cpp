#include "Launcher/package.hpp"
#include <shellapi.h>

// Starts the version of the saved mode. Opened beside an unpacked package, it installs that package first.
namespace {
using namespace polaris::package;
std::wstring wide(const std::string& text){int n=MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),nullptr,0);std::wstring result(size_t(n),L'\0');MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),result.data(),n);return result;}
int message(const std::wstring& text,UINT type){return MessageBoxW(nullptr,text.c_str(),L"Polaris",type|MB_SETFOREGROUND);}
std::wstring error_text(const std::string& text){
    static const std::pair<const char*,const wchar_t*> known[]={{"#LOC_Update_Error_Package",L"Polarisのパッケージではありません。"},{"#LOC_Update_Error_Damaged",L"ファイルが壊れているか、不足しています。ZIPを展開し直してください。"},{"#LOC_Update_Error_Write",L"Polarisのフォルダーへ書き込めません。"},{"#LOC_Update_Error_InUse",L"同じ版が起動中です。終了してからやり直してください。"}};
    for(const auto& [key,value]:known)if(text==key)return value;return wide(text);
}
std::wstring mode_name(const std::string& channel){return channel=="dev"?L"開発者モード":L"通常モード";}
fs::path own_path(){std::wstring name(32768,L'\0');auto size=GetModuleFileNameW(nullptr,name.data(),DWORD(name.size()));if(!size||size>=name.size())fail("Cannot locate the launcher");name.resize(size);return name;}
std::wstring quoted(const std::wstring& text){std::wstring result=L"\"";size_t slashes=0;for(wchar_t c:text){if(c==L'\\'){++slashes;continue;}if(c==L'\"'){result.append(slashes*2+1,L'\\');result+=c;}else{result.append(slashes,L'\\');result+=c;}slashes=0;}result.append(slashes*2,L'\\');return result+L'\"';}
void start(const fs::path& program,const std::vector<std::wstring>& arguments,int show,PROCESS_INFORMATION& process){
    auto command=quoted(program.wstring());for(const auto& argument:arguments)command+=L" "+quoted(argument);STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=WORD(show);
    if(!CreateProcessW(program.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process))fail("Cannot start Polaris");
}
// True once the window is up; false when the program ended before that.
bool run(const fs::path& program,const std::vector<std::wstring>& arguments,int show){
    auto name=L"Local\\Polaris.ready."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64());Handle ready(CreateEventW(nullptr,TRUE,FALSE,name.c_str()));if(!ready.value)fail("Cannot prepare the start of Polaris");
    SetEnvironmentVariableW(L"POLARIS_READY_EVENT",name.c_str());PROCESS_INFORMATION process{};try{start(program,arguments,show,process);}catch(const std::exception&){return false;}
    Handle child(process.hProcess),thread(process.hThread);HANDLE waits[]={ready.value,child.value};return WaitForMultipleObjects(2,waits,FALSE,INFINITE)==WAIT_OBJECT_0;
}
bool same_file(const fs::path& a,const fs::path& b){std::error_code error;return fs::equivalent(a,b,error)&&!error;}
void install_beside(const fs::path& home,const fs::path& folder){
    auto manifest=read_manifest(read_file(folder/L"package.json",16*1024*1024));auto launch=read_launch(home);auto known=launch.next(manifest.version.channel());
    if(known){if(!(*known<manifest.version))return;if(message(L"Polarisを "+wide(known->text())+L" から "+wide(manifest.version.text())+L" に更新しますか？",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;}
    install(home,manifest,[&](const std::string& path){auto file=(folder/fs::u8path(path)).make_preferred();if(!is_file(file))throw std::runtime_error("#LOC_Update_Error_Damaged");auto text=read_file(file);return Bytes(text.begin(),text.end());});
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int show){
    try{
        int count=0;auto* values=CommandLineToArgvW(GetCommandLineW(),&count);std::vector<std::wstring> arguments;DWORD previous=0;
        for(int i=1;i<count;++i)if(std::wstring(values[i])==L"--after"&&i+1<count)previous=DWORD(std::wcstoul(values[++i],nullptr,10));else arguments.push_back(values[i]);LocalFree(values);
        const auto home=home_directory(),self=own_path(),own=home/launcher_name;const bool packaged=is_file(self.parent_path()/L"package.json");
        // A launcher moved or copied elsewhere hands over to the one kept up to date in the Polaris folder.
        if(!packaged&&is_file(own)&&!same_file(self,own)){if(previous){arguments.insert(arguments.begin(),{L"--after",std::to_wstring(previous)});}PROCESS_INFORMATION process{};start(own,arguments,show,process);Handle child(process.hProcess),thread(process.hThread);return 0;}
        // The window that asked for the restart closes first, so its version can be removed.
        if(previous){Handle window(OpenProcess(SYNCHRONIZE,FALSE,previous));if(window.value)WaitForSingleObject(window.value,60000);}
        if(packaged)install_beside(home,self.parent_path());
        {Lock lock(home);auto launch=read_launch(home);if(!is_file(own)&&(launch.installed("release")||launch.installed("dev"))&&CopyFileW(self.c_str(),own.c_str(),TRUE)){launch.data["launcher"]=launcher_revision;launch.save();}}
        for(;;){
            std::string mode;std::optional<Version> version;bool pending=false;
            {Lock lock(home);auto launch=read_launch(home);mode=launch.mode();if(!launch.next(mode)){mode=mode=="dev"?"release":"dev";if(!launch.next(mode))throw std::runtime_error("Polarisが配置されていません。ZIPを展開し、中のPolaris.exeを開いてください。");launch.data["mode"]=mode;launch.save();}else if(launch.rebuilt)launch.save();version=launch.next(mode);pending=launch.pending(mode).has_value();}
            const bool started=run(application(home,*version),arguments,show);const std::string other=mode=="dev"?"release":"dev";std::optional<Version> previous_version;bool alternative=false;
            {Lock lock(home);auto launch=read_launch(home);
                // The window may have been told to install something else meanwhile: only this version is settled here.
                if(pending&&launch.data.contains("pending")&&launch.data["pending"].value(mode,std::string{})==version->text()){if(started)launch.data["versions"][mode]=version->text();launch.erase_pending(mode);launch.save();}
                if(started){try{remove_unused(launch);}catch(const std::exception&){}return 0;}
                if(pending)previous_version=launch.installed(mode);alternative=launch.next(other).has_value();}
            if(previous_version){message(wide(version->text())+L" を起動できなかったため、"+wide(previous_version->text())+L" に戻します。",MB_OK|MB_ICONWARNING);continue;}
            if(!alternative){message(wide(version->text())+L" を起動できませんでした。",MB_OK|MB_ICONERROR);return 1;}
            if(message(wide(version->text())+L" を起動できませんでした。"+mode_name(other)+L"で開きますか？",MB_YESNO|MB_ICONWARNING)!=IDYES)return 1;
            Lock lock(home);auto launch=read_launch(home);launch.data["mode"]=other;launch.save();
        }
    }catch(const std::exception& error){message(error_text(error.what()),MB_OK|MB_ICONERROR);return 1;}
}
