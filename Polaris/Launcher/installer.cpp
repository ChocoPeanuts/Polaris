#include "Launcher/launcher.hpp"
#include <shobjidl.h>
#include <commctrl.h>
#include <atomic>
#include <thread>

// The installer window: the Polaris folder (first installation only) and where the version comes from.
namespace polaris::launcher {
namespace {
enum Control{FolderEdit=101,FolderBrowse,ZipRadio,ZipEdit,ZipBrowse,GitHubRadio,Progress,Install,Cancel};
constexpr UINT progress_message=WM_APP+1,done_message=WM_APP+2;
struct Window{
    InstallRequest request;HWND hwnd=nullptr;HFONT font=nullptr;bool finished=false,running=false;std::optional<fs::path> result;
    std::atomic<bool> cancel{false};std::thread worker;fs::path home;
};
int scaled(HWND hwnd,int value){return MulDiv(value,int(GetDpiForWindow(hwnd)),96);}
std::wstring text_of(HWND hwnd,int id){auto control=GetDlgItem(hwnd,id);std::wstring value(size_t(GetWindowTextLengthW(control))+1,L'\0');value.resize(size_t(GetWindowTextW(control,value.data(),int(value.size()))));return value;}
std::wstring trimmed(std::wstring text){auto first=text.find_first_not_of(L" \t\""),last=text.find_last_not_of(L" \t\"");return first==std::wstring::npos?std::wstring{}:text.substr(first,last-first+1);}
// A folder or file chosen with the Windows dialog.
std::optional<fs::path> browse(HWND owner,bool folder,const fs::path& start){
    IFileOpenDialog* dialog=nullptr;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return {};std::optional<fs::path> result;
    DWORD options=0;dialog->GetOptions(&options);dialog->SetOptions(options|FOS_FORCEFILESYSTEM|(folder?FOS_PICKFOLDERS:FOS_FILEMUSTEXIST));
    if(!folder){COMDLG_FILTERSPEC filter[]={{L"Polaris (*.zip)",L"*.zip"}};dialog->SetFileTypes(1,filter);}
    for(auto place=start;!place.empty();place=place.parent_path()){if(is_folder(place)){IShellItem* item=nullptr;if(SUCCEEDED(SHCreateItemFromParsingName(place.c_str(),nullptr,IID_PPV_ARGS(&item)))){dialog->SetFolder(item);item->Release();}break;}if(place==place.parent_path())break;}
    if(SUCCEEDED(dialog->Show(owner))){IShellItem* item=nullptr;if(SUCCEEDED(dialog->GetResult(&item))){PWSTR path=nullptr;if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){result=fs::path(path);CoTaskMemFree(path);}item->Release();}}
    dialog->Release();return result;
}
bool polaris_folder(const fs::path& path){return is_file(path/L"launch.json")||is_folder(versions_directory(path));}
bool empty_folder(const fs::path& path){std::error_code error;return !is_folder(path)||fs::directory_iterator(path,error)==fs::directory_iterator();}
bool inside(const fs::path& path,const fs::path& folder){auto a=path.lexically_normal().wstring()+L"\\",b=folder.lexically_normal().wstring()+L"\\";return a.size()>=b.size()&&CompareStringOrdinal(a.c_str(),int(b.size()),b.c_str(),int(b.size()),TRUE)==CSTR_EQUAL;}
// A package beside this program: its unpacked folder, or the newest Polaris ZIP.
fs::path package_beside(){
    const auto folder=own_path().parent_path();if(is_file(folder/L"package.json"))return folder;fs::path found;std::error_code error;
    for(const auto& entry:fs::directory_iterator(folder,error)){auto name=entry.path().filename().wstring();if(name.size()>4&&_wcsnicmp(name.c_str(),L"Polaris-v",9)==0&&_wcsicmp(entry.path().extension().c_str(),L".zip")==0&&(found.empty()||found.filename().wstring()<name))found=entry.path();}
    return found;
}
// Checks the chosen folder. Empty when it can be used.
std::wstring folder_problem(HWND hwnd,const fs::path& path){
    if(!path.is_absolute()||path.wstring().rfind(L"\\\\",0)==0)return L"このPCのドライブのフォルダーを選んでください。";
    const auto root=path.root_path().wstring();const auto drive=GetDriveTypeW(root.c_str());if(drive!=DRIVE_FIXED&&drive!=DRIVE_REMOVABLE)return L"このPCのドライブのフォルダーを選んでください。";
    for(const auto& id:{FOLDERID_ProgramFiles,FOLDERID_ProgramFilesX86,FOLDERID_Windows})try{if(inside(path,known_folder(id)))return L"管理者の権限が要る場所は選べません。";}catch(const std::exception&){}
    if(!empty_folder(path)&&!polaris_folder(path))return L"空のフォルダーか、Polarisのフォルダーを選んでください。";
    // Files synchronized by OneDrive may be held or replaced while Polaris uses them.
    for(const wchar_t* name:{L"OneDrive",L"OneDriveConsumer",L"OneDriveCommercial"}){wchar_t value[MAX_PATH];auto length=GetEnvironmentVariableW(name,value,MAX_PATH);if(length&&length<MAX_PATH&&inside(path,fs::path(value))){
        if(message(hwnd,L"OneDriveで同期しているフォルダーです。同期中のファイルは読み書きに失敗することがあります。このフォルダーを使いますか？",MB_YESNO|MB_ICONWARNING)!=IDYES)return L"-";break;}}
    return {};
}
void set_running(Window& window,bool running){
    window.running=running;for(int id:{FolderEdit,FolderBrowse,ZipRadio,ZipEdit,ZipBrowse,Install})EnableWindow(GetDlgItem(window.hwnd,id),!running&&(window.request.choose_folder||(id!=FolderEdit&&id!=FolderBrowse)));
    ShowWindow(GetDlgItem(window.hwnd,Progress),running?SW_SHOW:SW_HIDE);SendDlgItemMessageW(window.hwnd,Progress,PBM_SETPOS,0,0);
}
// The folder is registered only once it holds a version.
void finish(Window& window,const fs::path& home){
    try{prepare_home(home,window.request.choose_folder&&!environment_home(),window.request.choose_folder);}catch(const std::exception& error){message(window.hwnd,error_text(error.what()),MB_OK|MB_ICONWARNING);return;}
    window.result=home;window.finished=true;
}
void start(Window& window){
    const auto hwnd=window.hwnd;fs::path home=window.request.home;
    if(window.request.choose_folder){home=fs::path(trimmed(text_of(hwnd,FolderEdit)));if(auto problem=folder_problem(hwnd,home);!problem.empty()){if(problem!=L"-")message(hwnd,problem,MB_OK|MB_ICONWARNING);return;}}
    const auto source=fs::path(trimmed(text_of(hwnd,ZipEdit)));
    // An existing Polaris folder with a version needs no package.
    const auto versions=installed_versions(home);const bool adopt=window.request.choose_folder&&polaris_folder(home)&&std::any_of(versions.begin(),versions.end(),[](const Installed& item){return item.intact;});
    if(source.empty()&&!adopt){message(hwnd,L"PolarisのZIPを選んでください。",MB_OK|MB_ICONWARNING);return;}
    if(!source.empty()&&!is_file(source)&&!is_file(source/L"package.json")){message(hwnd,L"ZIPが見つかりません。",MB_OK|MB_ICONWARNING);return;}
    try{fs::create_directories(home);auto probe=home/L".polaris-write-test";replace_file(probe,"");DeleteFileW(probe.c_str());}
    catch(const std::exception&){message(hwnd,L"このフォルダーへ書き込めません。別のフォルダーを選んでください。",MB_OK|MB_ICONWARNING);return;}
    if(source.empty()){finish(window,home);return;}
    window.home=home;window.cancel=false;set_running(window,true);
    window.worker=std::thread([&window,hwnd,home,source](){
        std::string error;try{Source package(source);install(home,package,[&window]{return window.cancel.load();},[hwnd](double done){PostMessageW(hwnd,progress_message,WPARAM(done*1000),0);});}catch(const std::exception& failure){error=failure.what();}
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
        add(hwnd,L"STATIC",L"入手元",SS_CENTERIMAGE,0,16,y,70,26,font);add(hwnd,L"BUTTON",L"ZIP",BS_AUTORADIOBUTTON|WS_GROUP|WS_TABSTOP,ZipRadio,90,y,60,26,font);
        add(hwnd,L"EDIT",package_beside().c_str(),ES_AUTOHSCROLL|WS_TABSTOP,ZipEdit,150,y,270,26,font);add(hwnd,L"BUTTON",L"参照...",BS_PUSHBUTTON|WS_TABSTOP,ZipBrowse,428,y,76,26,font);y+=32;
        // Not published yet.
        EnableWindow(add(hwnd,L"BUTTON",L"GitHub",BS_AUTORADIOBUTTON,GitHubRadio,90,y,100,26,font),FALSE);y+=40;
        add(hwnd,L"msctls_progress32",L"",0,Progress,16,y,488,16,font);SendDlgItemMessageW(hwnd,Progress,PBM_SETRANGE32,0,1000);y+=32;
        add(hwnd,L"BUTTON",L"インストール",BS_DEFPUSHBUTTON|WS_TABSTOP,Install,306,y,96,30,font);add(hwnd,L"BUTTON",L"キャンセル",BS_PUSHBUTTON|WS_TABSTOP,Cancel,408,y,96,30,font);y+=46;
        CheckDlgButton(hwnd,ZipRadio,BST_CHECKED);set_running(*window,false);
        RECT rect{0,0,scaled(hwnd,520),scaled(hwnd,y)};AdjustWindowRectExForDpi(&rect,GetWindowLongW(hwnd,GWL_STYLE),FALSE,0,GetDpiForWindow(hwnd));
        const int w=rect.right-rect.left,h=rect.bottom-rect.top;MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTOPRIMARY),&monitor);
        SetWindowPos(hwnd,nullptr,(monitor.rcWork.left+monitor.rcWork.right-w)/2,(monitor.rcWork.top+monitor.rcWork.bottom-h)/2,w,h,SWP_NOZORDER);return 0;}
    case WM_COMMAND:
        switch(LOWORD(wparam)){
        case FolderBrowse:if(auto chosen=browse(hwnd,true,fs::path(trimmed(text_of(hwnd,FolderEdit))))){auto path=*chosen;if(_wcsicmp(path.filename().c_str(),L"Polaris")!=0&&!polaris_folder(path))path/=L"Polaris";SetDlgItemTextW(hwnd,FolderEdit,path.c_str());}return 0;
        case ZipBrowse:{auto current=fs::path(trimmed(text_of(hwnd,ZipEdit)));if(auto chosen=browse(hwnd,false,current.empty()?known_folder(FOLDERID_Downloads):current.parent_path()))SetDlgItemTextW(hwnd,ZipEdit,chosen->c_str());return 0;}
        case Install:if(!window->running){start(*window);if(window->finished)DestroyWindow(hwnd);}return 0;
        case Cancel:if(window->running)window->cancel=true;else DestroyWindow(hwnd);return 0;
        }break;
    case progress_message:SendDlgItemMessageW(hwnd,Progress,PBM_SETPOS,wparam,0);return 0;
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
    if(window.worker.joinable())window.worker.join();return window.result;
}
}
