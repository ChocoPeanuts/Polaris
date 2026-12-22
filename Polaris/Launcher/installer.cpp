#include "Launcher/launcher.hpp"
#include "Launcher/github.hpp"
#include <shobjidl.h>
#include <commctrl.h>
#include <atomic>
#include <thread>

// The installer window: the Polaris folder (first installation only) and where the version comes from.
namespace polaris::launcher {
namespace {
enum Control{FolderEdit=101,FolderBrowse,Progress=107,Install,Cancel,VersionChoice};
constexpr UINT progress_message=WM_APP+1,done_message=WM_APP+2,releases_message=WM_APP+3;
struct Window{
    InstallRequest request;HWND hwnd=nullptr;HFONT font=nullptr;bool finished=false,running=false;std::optional<fs::path> result;
    std::atomic<bool> cancel{false};std::thread worker,lister;fs::path home;
    // The unpacked package beside this program (listed first), and the published versions once listed; listing: still being read.
    std::optional<std::pair<fs::path,Manifest>> beside;std::vector<github::Release> releases;bool listing=false;
};
int scaled(HWND hwnd,int value){return MulDiv(value,int(GetDpiForWindow(hwnd)),96);}
std::wstring text_of(HWND hwnd,int id){auto control=GetDlgItem(hwnd,id);std::wstring value(size_t(GetWindowTextLengthW(control))+1,L'\0');value.resize(size_t(GetWindowTextW(control,value.data(),int(value.size()))));return value;}
std::wstring trimmed(std::wstring text){auto first=text.find_first_not_of(L" \t\""),last=text.find_last_not_of(L" \t\"");return first==std::wstring::npos?std::wstring{}:text.substr(first,last-first+1);}
// A folder chosen with the Windows dialog.
std::optional<fs::path> browse(HWND owner,const fs::path& start){
    IFileOpenDialog* dialog=nullptr;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return {};std::optional<fs::path> result;
    DWORD options=0;dialog->GetOptions(&options);dialog->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_PICKFOLDERS);
    for(auto place=start;!place.empty();place=place.parent_path()){if(is_folder(place)){IShellItem* item=nullptr;if(SUCCEEDED(SHCreateItemFromParsingName(place.c_str(),nullptr,IID_PPV_ARGS(&item)))){dialog->SetFolder(item);item->Release();}break;}if(place==place.parent_path())break;}
    if(SUCCEEDED(dialog->Show(owner))){IShellItem* item=nullptr;if(SUCCEEDED(dialog->GetResult(&item))){PWSTR path=nullptr;if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){result=fs::path(path);CoTaskMemFree(path);}item->Release();}}
    dialog->Release();return result;
}
bool polaris_folder(const fs::path& path){return is_file(path/L"launch.json")||is_folder(versions_directory(path));}
bool empty_folder(const fs::path& path){std::error_code error;return !is_folder(path)||fs::directory_iterator(path,error)==fs::directory_iterator();}
bool inside(const fs::path& path,const fs::path& folder){auto a=path.lexically_normal().wstring()+L"\\",b=folder.lexically_normal().wstring()+L"\\";return a.size()>=b.size()&&CompareStringOrdinal(a.c_str(),int(b.size()),b.c_str(),int(b.size()),TRUE)==CSTR_EQUAL;}
// The unpacked package this program came with (its ZIP unpacked and this Polaris.exe opened), if any.
std::optional<std::pair<fs::path,Manifest>> package_beside(){
    const auto folder=own_path().parent_path();if(!unpacked_package(folder))return {};try{return std::pair{folder,Source(folder).manifest};}catch(const std::exception&){return {};}
}
// Files of an earlier Polaris (an uninstalled one leaves user/) are kept or replaced by the new ones. A folder that holds
// something else is not mixed with Polaris: its Polaris/ is used.
fs::path chosen_home(fs::path path){
    if(path.is_absolute()&&!path.has_filename()&&path!=path.root_path())path=path.parent_path();
    const bool own=_wcsicmp(path.filename().c_str(),L"Polaris")==0||polaris_folder(path)||is_file(path/launcher_name);
    return path.is_absolute()&&!own&&!empty_folder(path)?path/L"Polaris":path;
}
// Checks the chosen folder. Empty when it can be used.
std::wstring folder_problem(HWND hwnd,const fs::path& path){
    if(!path.is_absolute()||path.wstring().rfind(L"\\\\",0)==0)return L"このPCのドライブのフォルダーを選んでください。";
    const auto root=path.root_path().wstring();const auto drive=GetDriveTypeW(root.c_str());if(drive!=DRIVE_FIXED&&drive!=DRIVE_REMOVABLE)return L"このPCのドライブのフォルダーを選んでください。";
    for(const auto& id:{FOLDERID_ProgramFiles,FOLDERID_ProgramFilesX86,FOLDERID_Windows})try{if(inside(path,known_folder(id)))return L"管理者の権限が要る場所は選べません。";}catch(const std::exception&){}
    if(is_file(path))return L"同じ名前のファイルがあります。フォルダーを選んでください。";
    // Files synchronized by OneDrive may be held or replaced while Polaris uses them.
    for(const wchar_t* name:{L"OneDrive",L"OneDriveConsumer",L"OneDriveCommercial"}){wchar_t value[MAX_PATH];auto length=GetEnvironmentVariableW(name,value,MAX_PATH);if(length&&length<MAX_PATH&&inside(path,fs::path(value))){
        if(message(hwnd,L"OneDriveで同期しているフォルダーです。同期中のファイルは読み書きに失敗することがあります。このフォルダーを使いますか？",MB_YESNO|MB_ICONWARNING)!=IDYES)return L"-";break;}}
    return {};
}
void set_running(Window& window,bool running){
    window.running=running;for(int id:{FolderEdit,FolderBrowse,Install})EnableWindow(GetDlgItem(window.hwnd,id),!running&&(window.request.choose_folder||(id!=FolderEdit&&id!=FolderBrowse)));
    EnableWindow(GetDlgItem(window.hwnd,VersionChoice),!running&&(window.beside||!window.releases.empty()));
    ShowWindow(GetDlgItem(window.hwnd,Progress),running?SW_SHOW:SW_HIDE);SendDlgItemMessageW(window.hwnd,Progress,PBM_SETPOS,0,0);
}
// The package beside this program first (and chosen), then the published versions, the newest release chosen when there is no such package.
void list_versions(Window& window){
    const auto choice=GetDlgItem(window.hwnd,VersionChoice);SendMessageW(choice,CB_RESETCONTENT,0,0);int selected=-1;
    auto label=[](const Version& version,bool developer){return wide(version.text())+(developer?L"（開発版）":L"");};
    if(window.beside){auto text=label(window.beside->second.version,window.beside->second.developer)+L"（このフォルダー）";SendMessageW(choice,CB_ADDSTRING,0,LPARAM(text.c_str()));selected=0;}
    bool latest=false;for(const auto& item:window.releases){auto text=label(item.version,item.developer);if(!item.developer&&!latest){latest=true;if(selected<0)selected=int(SendMessageW(choice,CB_GETCOUNT,0,0));text+=L"（最新）";}SendMessageW(choice,CB_ADDSTRING,0,LPARAM(text.c_str()));}
    if(window.releases.empty()&&window.listing)SendMessageW(choice,CB_ADDSTRING,0,LPARAM(L"GitHubを読み込み中..."));
    else if(window.releases.empty())SendMessageW(choice,CB_ADDSTRING,0,LPARAM(L"GitHubを読み込めませんでした"));
    SendMessageW(choice,CB_SETCURSEL,WPARAM(selected<0?0:selected),0);
}
// The folder is registered only once it holds a version.
void finish(Window& window,const fs::path& home){
    try{prepare_home(home,window.request.choose_folder&&!environment_home(),window.request.choose_folder);}catch(const std::exception& error){message(window.hwnd,error_text(error.what()),MB_OK|MB_ICONWARNING);return;}
    window.result=home;window.finished=true;
}
void start(Window& window){
    const auto hwnd=window.hwnd;fs::path home=window.request.home;
    if(window.request.choose_folder){home=chosen_home(fs::path(trimmed(text_of(hwnd,FolderEdit))));SetDlgItemTextW(hwnd,FolderEdit,home.c_str());if(auto problem=folder_problem(hwnd,home);!problem.empty()){if(problem!=L"-")message(hwnd,problem,MB_OK|MB_ICONWARNING);return;}}
    // The list holds the package beside this program first, then the published versions.
    const auto chosen=SendDlgItemMessageW(hwnd,VersionChoice,CB_GETCURSEL,0,0);const size_t first=window.beside?1:0;
    const bool local=window.beside&&chosen==0,online=chosen>=LRESULT(first)&&size_t(chosen)-first<window.releases.size();const auto source=local?window.beside->first:fs::path{};
    // An existing Polaris folder with a version needs no package; versions put into it by hand are added first.
    if(window.request.choose_folder&&polaris_folder(home))try{install_placed(home);}catch(const std::exception&){}
    const auto versions=installed_versions(home);const bool adopt=window.request.choose_folder&&polaris_folder(home)&&std::any_of(versions.begin(),versions.end(),[](const Installed& item){return item.intact;});
    if(!local&&!online&&!adopt){message(hwnd,window.listing?L"GitHubのバージョンを読み込んでいます。":L"GitHubからバージョンを読み込めませんでした。",MB_OK|MB_ICONWARNING);return;}
    try{fs::create_directories(home);auto probe=home/L".polaris-write-test";replace_file(probe,"");DeleteFileW(probe.c_str());}
    catch(const std::exception&){message(hwnd,L"このフォルダーへ書き込めません。別のフォルダーを選んでください。",MB_OK|MB_ICONWARNING);return;}
    if(source.empty()&&!online){finish(window,home);return;}
    window.home=home;window.cancel=false;set_running(window,true);std::optional<github::Release> release;if(online)release=window.releases[size_t(chosen)-first];
    window.worker=std::thread([&window,hwnd,home,source,release](){
        std::string error;try{auto cancelled=[&window]{return window.cancel.load();};auto progress=[hwnd](double done){PostMessageW(hwnd,progress_message,WPARAM(done*1000),0);};
            if(release)github::install_release(home,*release,cancelled,progress);else{Source package(source);install(home,package,cancelled,progress);}}catch(const std::exception& failure){error=failure.what();}
        PostMessageW(hwnd,done_message,0,reinterpret_cast<LPARAM>(new std::string(error)));});
}
HWND add(HWND parent,const wchar_t* type,const wchar_t* text,DWORD style,int id,int x,int y,int w,int h,HFONT font){
    auto control=CreateWindowExW(type==std::wstring(L"EDIT")?WS_EX_CLIENTEDGE:0,type,text,WS_CHILD|WS_VISIBLE|style,scaled(parent,x),scaled(parent,y),scaled(parent,w),scaled(parent,h),parent,HMENU(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
    SendMessageW(control,WM_SETFONT,WPARAM(font),TRUE);return control;
}
LRESULT CALLBACK procedure(HWND hwnd,UINT message_id,WPARAM wparam,LPARAM lparam){
    auto* window=reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    switch(message_id){
    case WM_NCCREATE:SetWindowLongPtrW(hwnd,GWLP_USERDATA,LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams));break;
    case WM_CREATE:{
        window=reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));window->hwnd=hwnd;NONCLIENTMETRICSW metrics{sizeof(metrics)};SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS,sizeof(metrics),&metrics,0,GetDpiForWindow(hwnd));window->font=CreateFontIndirectW(&metrics.lfMessageFont);
        const auto font=window->font;int y=16;
        if(!window->request.reason.empty()){add(hwnd,L"STATIC",window->request.reason.c_str(),0,0,16,y,488,22,font);y+=32;}
        add(hwnd,L"STATIC",L"保存先",SS_CENTERIMAGE,0,16,y,70,26,font);add(hwnd,L"EDIT",window->request.home.c_str(),ES_AUTOHSCROLL|WS_TABSTOP,FolderEdit,90,y,330,26,font);add(hwnd,L"BUTTON",L"参照...",BS_PUSHBUTTON|WS_TABSTOP,FolderBrowse,428,y,76,26,font);y+=40;
        add(hwnd,L"STATIC",L"バージョン",SS_CENTERIMAGE,0,16,y,70,26,font);{// Same left edge, width and height as the folder field above.
            auto combo=add(hwnd,WC_COMBOBOXW,L"",CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,VersionChoice,90,y,330,300,font);RECT edit{},box{};GetWindowRect(GetDlgItem(hwnd,FolderEdit),&edit);GetWindowRect(combo,&box);
            const auto item=SendMessageW(combo,CB_GETITEMHEIGHT,WPARAM(-1),0);if(item>0)SendMessageW(combo,CB_SETITEMHEIGHT,WPARAM(-1),LPARAM(item+(edit.bottom-edit.top)-(box.bottom-box.top)));}
        y+=40;
        add(hwnd,L"msctls_progress32",L"",0,Progress,16,y,488,16,font);SendDlgItemMessageW(hwnd,Progress,PBM_SETRANGE32,0,1000);y+=32;
        add(hwnd,L"BUTTON",L"インストール",BS_DEFPUSHBUTTON|WS_TABSTOP,Install,306,y,96,30,font);add(hwnd,L"BUTTON",L"キャンセル",BS_PUSHBUTTON|WS_TABSTOP,Cancel,408,y,96,30,font);y+=46;
        // The published versions are read in the background.
        window->beside=package_beside();window->listing=github::available();list_versions(*window);set_running(*window,false);
        if(window->listing){
            window->lister=std::thread([hwnd](){auto* found=new std::vector<github::Release>;try{*found=github::releases();}catch(const std::exception&){}if(!PostMessageW(hwnd,releases_message,0,reinterpret_cast<LPARAM>(found)))delete found;});}
        RECT rect{0,0,scaled(hwnd,520),scaled(hwnd,y)};AdjustWindowRectExForDpi(&rect,GetWindowLongW(hwnd,GWL_STYLE),FALSE,0,GetDpiForWindow(hwnd));
        const int w=rect.right-rect.left,h=rect.bottom-rect.top;MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTOPRIMARY),&monitor);
        SetWindowPos(hwnd,nullptr,(monitor.rcWork.left+monitor.rcWork.right-w)/2,(monitor.rcWork.top+monitor.rcWork.bottom-h)/2,w,h,SWP_NOZORDER);return 0;}
    case WM_COMMAND:
        switch(LOWORD(wparam)){
        case FolderBrowse:if(auto chosen=browse(hwnd,fs::path(trimmed(text_of(hwnd,FolderEdit))))){auto path=*chosen;if(_wcsicmp(path.filename().c_str(),L"Polaris")!=0&&!polaris_folder(path))path/=L"Polaris";SetDlgItemTextW(hwnd,FolderEdit,path.c_str());}return 0;
        case Install:if(!window->running){start(*window);if(window->finished)DestroyWindow(hwnd);}return 0;
        case Cancel:if(window->running)window->cancel=true;else DestroyWindow(hwnd);return 0;
        }break;
    case progress_message:SendDlgItemMessageW(hwnd,Progress,PBM_SETPOS,wparam,0);return 0;
    case releases_message:{std::unique_ptr<std::vector<github::Release>> found(reinterpret_cast<std::vector<github::Release>*>(lparam));window->listing=false;window->releases=std::move(*found);
        list_versions(*window);set_running(*window,window->running);return 0;}
    case done_message:{std::unique_ptr<std::string> error(reinterpret_cast<std::string*>(lparam));if(window->worker.joinable())window->worker.join();set_running(*window,false);
        if(error->empty()){finish(*window,window->home);if(window->finished)DestroyWindow(hwnd);}else if(*error!="#LOC_Update_Error_Cancelled")message(hwnd,error_text(*error),MB_OK|MB_ICONWARNING);return 0;}
    case WM_CLOSE:if(window->running){window->cancel=true;return 0;}DestroyWindow(hwnd);return 0;
    case WM_DESTROY:if(window->font)DeleteObject(window->font);window->finished=true;return 0;
    }
    return DefWindowProcW(hwnd,message_id,wparam,lparam);
}
}
std::optional<fs::path> run_installer(const InstallRequest& request){
    static const bool registered=[]{WNDCLASSEXW type{sizeof(type)};type.lpfnWndProc=procedure;type.hInstance=GetModuleHandleW(nullptr);type.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));type.hbrBackground=HBRUSH(COLOR_BTNFACE+1);
        type.hIcon=LoadIconW(GetModuleHandleW(nullptr),L"IDI_ICON1");type.lpszClassName=L"PolarisInstaller";return RegisterClassExW(&type)!=0;}();(void)registered;
    Window window;window.request=request;
    const auto title=request.choose_folder?std::wstring(L"Polaris のインストール"):std::wstring(L"Polaris");
    auto hwnd=CreateWindowExW(0,L"PolarisInstaller",title.c_str(),WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,CW_USEDEFAULT,CW_USEDEFAULT,100,100,nullptr,nullptr,GetModuleHandleW(nullptr),&window);
    if(!hwnd)return {};ShowWindow(hwnd,SW_SHOW);SetForegroundWindow(hwnd);MSG item;
    while(!window.finished&&GetMessageW(&item,nullptr,0,0)>0){if(!IsDialogMessageW(hwnd,&item)){TranslateMessage(&item);DispatchMessageW(&item);}}
    if(window.worker.joinable())window.worker.join();
    // A listing still running ends within its time-outs; its window is gone, so it posts nothing.
    if(window.lister.joinable())window.lister.detach();MSG left;while(PeekMessageW(&left,nullptr,releases_message,releases_message,PM_REMOVE))delete reinterpret_cast<std::vector<github::Release>*>(left.lParam);
    return window.result;
}
}
