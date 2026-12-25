#pragma once
// Versions published as GitHub releases. Shared by Polaris.exe (no Qt) and polaris.dll.
// A release is tagged with its version and holds Polaris-<version>-Windows-x64.zip. A development version has 開発版 in its
// name (and is marked as a pre-release): the release feed, read when the API refuses, shows the name but not the mark.
#include "Launcher/package.hpp"
#include <winhttp.h>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#pragma comment(lib,"winhttp.lib")

namespace polaris::github {
using namespace polaris::package;
// owner/name of the repository. Empty: not published, GitHub is not offered.
constexpr const char* repository="ChocoPeanuts/Polaris";

struct Release{Version version;bool developer=false;std::string url;uint64_t size=0;};

namespace detail {
inline std::wstring wide(const std::string& text){if(text.empty())return {};int size=MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),nullptr,0);std::wstring value(size_t(size),L'\0');MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),value.data(),size);return value;}
inline std::string variable(const wchar_t* name){wchar_t value[2048];auto length=GetEnvironmentVariableW(name,value,2048);if(!length||length>=2048)return {};std::wstring text(value,length);std::string result;for(auto c:text){if(c>127)return {};result+=char(c);}return result;}
// A test folder (POLARIS_HOME) may name another server and repository.
inline bool test_mode(){return environment_home().has_value();}
inline std::string api(){if(test_mode())if(auto value=variable(L"POLARIS_GITHUB_API");!value.empty())return value;return "https://api.github.com";}
inline std::string web(){if(test_mode())if(auto value=variable(L"POLARIS_GITHUB_WEB");!value.empty())return value;return "https://github.com";}
inline std::string name(){if(test_mode())if(auto value=variable(L"POLARIS_GITHUB_REPOSITORY");!value.empty())return value;return repository;}
struct Handle{HINTERNET value=nullptr;Handle(HINTERNET handle=nullptr):value(handle){}Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;~Handle(){if(value)WinHttpCloseHandle(value);}explicit operator bool()const{return value!=nullptr;}};
inline std::runtime_error network(){return std::runtime_error("#LOC_Update_Error_Network");}
// Ends a request that waits for the server: closing its handle from another thread makes the waiting call fail.
class Canceller{
public:
    Canceller(Handle& request,const std::function<bool()>& cancelled){if(cancelled)thread_=std::thread([this,&request,cancelled](){std::unique_lock lock(mutex_);while(!done_.wait_for(lock,std::chrono::milliseconds(50),[this]{return ended_;}))if(cancelled()){WinHttpCloseHandle(request.value);request.value=nullptr;return;}});}
    Canceller(const Canceller&)=delete;Canceller& operator=(const Canceller&)=delete;
    ~Canceller(){if(!thread_.joinable())return;{std::lock_guard lock(mutex_);ended_=true;}done_.notify_one();thread_.join();}
private:
    std::mutex mutex_;std::condition_variable done_;bool ended_=false;std::thread thread_;
};
// Sends a GET request; `body` receives the response in parts. Redirects (to the file storage of GitHub) are followed.
inline void get(const std::string& url,const char* accept,const std::function<void(uint64_t total)>& start,const std::function<void(const char*,size_t)>& body,const std::function<bool()>& cancelled){
    auto address=wide(url);URL_COMPONENTS parts{sizeof(parts)};wchar_t host[256]{},path[4096]{};parts.lpszHostName=host;parts.dwHostNameLength=256;parts.lpszUrlPath=path;parts.dwUrlPathLength=4096;wchar_t extra[2048]{};parts.lpszExtraInfo=extra;parts.dwExtraInfoLength=2048;
    if(!WinHttpCrackUrl(address.c_str(),0,0,&parts))throw network();const bool secure=parts.nScheme==INTERNET_SCHEME_HTTPS;
    // Plain HTTP only for a test server on this PC.
    if(!secure&&!(test_mode()&&(std::wstring(host)==L"127.0.0.1"||std::wstring(host)==L"localhost")))throw network();
    Handle session(WinHttpOpen(L"Polaris",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));if(!session)throw network();
    WinHttpSetTimeouts(session.value,10000,10000,15000,30000);
    Handle connection(WinHttpConnect(session.value,host,parts.nPort,0));if(!connection)throw network();
    const auto target=std::wstring(path)+extra;Handle request(WinHttpOpenRequest(connection.value,L"GET",target.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,secure?WINHTTP_FLAG_SECURE:0));if(!request)throw network();
    Canceller canceller(request,cancelled);auto failure=[&]{return cancelled&&cancelled()?std::runtime_error("#LOC_Update_Error_Cancelled"):network();};
    const auto headers=L"Accept: "+wide(accept)+L"\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
    if(!WinHttpSendRequest(request.value,headers.c_str(),DWORD(-1),WINHTTP_NO_REQUEST_DATA,0,0,0)||!WinHttpReceiveResponse(request.value,nullptr))throw failure();
    DWORD status=0,size=sizeof(status);WinHttpQueryHeaders(request.value,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX);
    if(status==403||status==429)throw std::runtime_error("#LOC_Update_Error_Limit");if(status!=200)throw failure();
    wchar_t length[32]{};DWORD bytes=sizeof(length);uint64_t total=0;if(WinHttpQueryHeaders(request.value,WINHTTP_QUERY_CONTENT_LENGTH,WINHTTP_HEADER_NAME_BY_INDEX,length,&bytes,WINHTTP_NO_HEADER_INDEX))total=_wcstoui64(length,nullptr,10);if(start)start(total);
    std::vector<char> buffer(256*1024);
    for(;;){if(cancelled&&cancelled())throw std::runtime_error("#LOC_Update_Error_Cancelled");DWORD read=0;if(!WinHttpReadData(request.value,buffer.data(),DWORD(buffer.size()),&read))throw failure();if(!read)break;body(buffer.data(),read);}
}
}

// Whether versions can come from GitHub.
inline bool available(){return !detail::name().empty();}
namespace detail {
inline std::string text(const std::string& url,const char* accept,const std::function<bool()>& cancelled){std::string value;get(url,accept,{},[&](const char* data,size_t size){if(value.size()+size>16*1024*1024)throw network();value.append(data,size);},cancelled);return value;}
inline std::string unescape(std::string value){for(auto [from,to]:{std::pair<const char*,const char*>{"&lt;","<"},{"&gt;",">"},{"&quot;","\""},{"&#39;","'"},{"&amp;","&"}})for(size_t at=0;(at=value.find(from,at))!=std::string::npos;at+=std::strlen(to))value.replace(at,std::strlen(from),to);return value;}
// The release feed: the newest releases (about 10), without drafts. The ZIP is at its usual place; its size is not known.
inline std::vector<Release> feed(const std::function<bool()>& cancelled){
    const auto page=text(web()+"/"+name()+"/releases.atom","application/atom+xml",cancelled);std::vector<Release> result;
    for(size_t at=0;(at=page.find("<entry>",at))!=std::string::npos;){
        const auto end=page.find("</entry>",at);if(end==std::string::npos)break;const auto entry=page.substr(at,end-at);at=end;
        auto between=[&](const std::string& open,const std::string& close){auto a=entry.find(open);if(a==std::string::npos)return std::string{};a+=open.size();auto b=entry.find(close,a);return b==std::string::npos?std::string{}:entry.substr(a,b-a);};
        const auto link=between("/releases/tag/","\"");auto version=parse_version(link);if(!version)continue;const auto title=unescape(between("<title>","</title>"));
        result.push_back({*version,title.find("開発版")!=std::string::npos,web()+"/"+name()+"/releases/download/"+version->text()+"/Polaris-"+version->text()+"-Windows-x64.zip",0});
    }
    return result;
}
}
// The published versions, newest first. Drafts and releases without the Windows ZIP are left out.
// The API allows 60 requests an hour from one address without signing in; past that the feed is read.
inline std::vector<Release> releases(const std::function<bool()>& cancelled={}){
    if(!available())throw detail::network();std::string text;
    try{text=detail::text(detail::api()+"/repos/"+detail::name()+"/releases?per_page=100","application/vnd.github+json",cancelled);}
    catch(const std::runtime_error& error){if(std::string(error.what())!="#LOC_Update_Error_Limit")throw;
        std::vector<Release> result;try{result=detail::feed(cancelled);}catch(const std::runtime_error&){throw error;}
        std::sort(result.begin(),result.end(),[](const Release& a,const Release& b){return b.version<a.version;});return result;}
    std::vector<Release> result;
    try{
        for(const auto& item:Json::parse(text)){if(item.value("draft",false))continue;auto version=parse_version(item.value("tag_name",std::string{}));if(!version)continue;const auto asset_name="Polaris-"+version->text()+"-Windows-x64.zip";
            for(const auto& asset:item.value("assets",Json::array()))if(asset.value("name",std::string{})==asset_name){const auto title=item.contains("name")&&item["name"].is_string()?item["name"].get<std::string>():std::string{};result.push_back({*version,title.find("開発版")!=std::string::npos,asset.value("browser_download_url",std::string{}),asset.value("size",uint64_t(0))});break;}}
    }catch(const Json::exception&){throw detail::network();}
    std::sort(result.begin(),result.end(),[](const Release& a,const Release& b){return b.version<a.version;});
    result.erase(std::unique(result.begin(),result.end(),[](const Release& a,const Release& b){return a.version==b.version;}),result.end());
    return result;
}
// Downloads the ZIP of a release into `target`. `progress` gets the fraction done.
inline void download(const Release& release,const fs::path& target,const std::function<bool()>& cancelled={},const std::function<void(double)>& progress={}){
    if(release.url.rfind("https://",0)!=0&&!detail::test_mode())throw detail::network();
    fs::create_directories(target.parent_path());std::ofstream stream(target,std::ios::binary|std::ios::trunc);if(!stream)throw std::runtime_error("#LOC_Update_Error_Write");uint64_t total=release.size,done=0;
    try{
        detail::get(release.url,"application/octet-stream",[&](uint64_t length){if(length)total=length;if(total>size_limit)throw detail::network();},[&](const char* data,size_t size){
            if((done+=size)>size_limit)throw detail::network();if(!stream.write(data,std::streamsize(size)))throw std::runtime_error("#LOC_Update_Error_Write");if(progress&&total)progress(std::min(1.0,double(done)/double(total)));},cancelled);
        if(!stream.flush()||(total&&done!=total))throw detail::network();
    }catch(...){stream.close();DeleteFileW(target.c_str());throw;}
}
// Downloads and installs a release as the version Polaris.exe opens next. The kind and version must be what the release says.
inline void install_release(const fs::path& home,const Release& release,const std::function<bool()>& cancelled={},const std::function<void(double)>& progress={}){
    const auto file=versions_directory(home)/(L".download-"+std::to_wstring(GetCurrentProcessId())+L".zip");struct Discard{fs::path path;~Discard(){DeleteFileW(path.c_str());}} discard{file};
    download(release,file,cancelled,[&](double done){if(progress)progress(done*0.6);});
    Source source(file);if(!(source.manifest.version==release.version)||source.manifest.developer!=release.developer)throw std::runtime_error("#LOC_Update_Error_Package");
    install(home,source,cancelled,[&](double done){if(progress)progress(0.6+done*0.4);});
}
}
