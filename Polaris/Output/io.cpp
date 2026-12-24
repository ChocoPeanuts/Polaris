#include "Output/io.hpp"
#include "Simulation/shape_aero.hpp"
#include <fstream>
#include <cmath>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <ctime>
#include <cstdlib>
#include <memory>
#include <thread>
#include <mutex>
#include <unordered_map>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
namespace polaris::app {
void parallel_for(size_t count,size_t workers,const std::function<void(size_t)>& task){
    workers=std::min(count,workers);if(workers<2){for(size_t i=0;i<count;++i)task(i);return;}
    std::atomic<size_t> next{0};std::atomic<bool> failed{false};std::exception_ptr error;std::mutex mutex;
    auto work=[&](){try{while(!failed.load()){size_t i=next.fetch_add(1);if(i>=count)break;task(i);}}catch(...){std::lock_guard<std::mutex> lock(mutex);if(!error)error=std::current_exception();failed=true;}};
    std::vector<std::thread> threads;try{for(size_t i=1;i<workers;++i)threads.emplace_back(work);}catch(...){failed=true;for(auto& thread:threads)thread.join();throw;}work();for(auto& thread:threads)thread.join();if(error)std::rethrow_exception(error);
}
const std::filesystem::path& module_directory(){
    static const std::filesystem::path directory=[](){
#ifdef _WIN32
    HMODULE module=nullptr;if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&module_directory),&module)){
        std::wstring filename(32768,L'\0');auto size=GetModuleFileNameW(module,filename.data(),DWORD(filename.size()));if(size&&size<filename.size()){filename.resize(size);return std::filesystem::path(filename).parent_path();}}
#endif
    return std::filesystem::current_path();
    }();return directory;
}
std::filesystem::path developer_directory(){return module_directory()/"dev";}
const std::filesystem::path& resource_directory(){
    static const std::filesystem::path directory=[](){
#ifdef _WIN32
    wchar_t* value=nullptr;size_t length=0;
    if(_wdupenv_s(&value,&length,L"POLARIS_RESOURCE_PATH")==0&&value){std::unique_ptr<wchar_t,decltype(&std::free)> owned(value,&std::free);if(*value){auto path=std::filesystem::path(value);if(!std::filesystem::is_regular_file(path/"settings_schema.json"))throw std::runtime_error("Configured Polaris resource directory is invalid");return path;}}
#else
    if(const auto* value=std::getenv("POLARIS_RESOURCE_PATH");value&&*value){auto path=std::filesystem::u8path(value);if(!std::filesystem::is_regular_file(path/"settings_schema.json"))throw std::runtime_error("Configured Polaris resource directory is invalid");return path;}
#endif
#ifdef _WIN32
    if(auto path=module_directory()/"data";std::filesystem::is_regular_file(path/"settings_schema.json"))return path;
#endif
    // Development fallback. A relocated build uses its adjacent data folder.
    auto path=std::filesystem::u8path(development_resources);if(!std::filesystem::is_regular_file(path/"settings_schema.json"))throw std::runtime_error("Polaris resources are missing");return path;
    }();return directory;
}
Json read_json(const std::filesystem::path& path){
    std::ifstream stream(path,std::ios::binary);
    if(!stream)throw std::runtime_error("Cannot open input: "+path.u8string());
    auto result=Json::parse(stream);
    if(!result.is_object())throw std::invalid_argument("JSON root must be an object");
    return result;
}
std::filesystem::path input_path(std::string text,const std::filesystem::path& base){
    auto trim=[&](){auto first=text.find_first_not_of(" \t\r\n"),last=text.find_last_not_of(" \t\r\n");text=first==std::string::npos?std::string{}:text.substr(first,last-first+1);};
    trim();if(text.size()>=2&&text.front()=='"'&&text.back()=='"'){text=text.substr(1,text.size()-2);trim();}
    if(text.empty())return {};
    if(text=="~"||text.rfind("~/",0)==0||text.rfind("~\\",0)==0){
        std::filesystem::path home;
#ifdef _WIN32
        wchar_t* value=nullptr;size_t length=0;if(_wdupenv_s(&value,&length,L"USERPROFILE")==0&&value){std::unique_ptr<wchar_t,decltype(&std::free)> owned(value,&std::free);home=value;}
#else
        if(const auto* value=std::getenv("HOME"))home=std::filesystem::u8path(value);
#endif
        if(home.empty())throw std::runtime_error("User home directory is unavailable");
        return text.size()==1?home:home/std::filesystem::u8path(text.substr(2));
    }
    auto path=std::filesystem::u8path(text);return path.is_absolute()?path:base/path;
}
void write_bytes(const std::filesystem::path& path,std::string_view bytes,FileMode mode){
#ifdef _WIN32
    auto file=CreateFileW(path.c_str(),mode==FileMode::Create?GENERIC_WRITE:GENERIC_READ|GENERIC_WRITE,0,nullptr,mode==FileMode::Create?CREATE_NEW:OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)throw std::system_error(GetLastError(),std::system_category(),"Cannot open output: "+path.u8string());
    bool created=mode==FileMode::Create||GetLastError()!=ERROR_ALREADY_EXISTS;std::string previous;
    auto seek=[&](){LARGE_INTEGER zero{};return SetFilePointerEx(file,zero,nullptr,FILE_BEGIN)!=0;};
    auto put=[&](std::string_view data){while(!data.empty()){DWORD written=0,n=DWORD(std::min(data.size(),size_t(1024*1024)));if(!WriteFile(file,data.data(),n,&written,nullptr)||!written)return false;data.remove_prefix(written);}return SetEndOfFile(file)!=0;};
    try{
        if(!created){LARGE_INTEGER size;if(!GetFileSizeEx(file,&size)||size.QuadPart<0||uint64_t(size.QuadPart)>previous.max_size())throw std::runtime_error("Cannot inspect output: "+path.u8string());previous.resize(size_t(size.QuadPart));size_t at=0;while(at<previous.size()){DWORD got=0,n=DWORD(std::min(previous.size()-at,size_t(1024*1024)));if(!ReadFile(file,previous.data()+at,n,&got,nullptr)||!got)throw std::runtime_error("Cannot preserve output: "+path.u8string());at+=got;}if(previous==bytes){CloseHandle(file);return;}if(!seek())throw std::runtime_error("Cannot seek output: "+path.u8string());}
        if(!put(bytes)){auto error=GetLastError();if(!created&&(!seek()||!put(previous)))throw std::runtime_error("Output write and in-memory rollback failed: "+path.u8string());throw std::system_error(error,std::system_category(),"Cannot write output: "+path.u8string());}
    }catch(...){CloseHandle(file);if(created)DeleteFileW(path.c_str());throw;}
    CloseHandle(file);
#else
    bool exists=std::filesystem::exists(path);if(exists&&mode==FileMode::Create)throw std::runtime_error("Output already exists: "+path.u8string());std::string previous;if(exists){std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("Cannot preserve output");previous.assign(std::istreambuf_iterator<char>(in),{});if(previous==bytes)return;}
    try{std::ofstream out(path,std::ios::binary|std::ios::trunc);if(!out)throw std::runtime_error("Cannot open output");out.write(bytes.data(),std::streamsize(bytes.size()));out.flush();if(!out)throw std::runtime_error("Cannot write output");}catch(...){if(exists){std::ofstream restore(path,std::ios::binary|std::ios::trunc);restore.write(previous.data(),std::streamsize(previous.size()));}else{std::error_code error;std::filesystem::remove(path,error);}throw;}
#endif
}
void write_json(const std::filesystem::path& path,const Json& value){write_bytes(path,value.dump(2)+'\n');}
namespace {
struct ResourceCache {
    std::mutex mutex;
    std::map<std::string,Json> values;
    std::unordered_map<const Json*,std::unordered_map<std::string,const Json*>> members;
};
ResourceCache& resource_cache(){static ResourceCache cache;return cache;}
}
const Json& resource_json(const std::string& filename){
    auto& cache=resource_cache();std::lock_guard<std::mutex> lock(cache.mutex);auto found=cache.values.find(filename);
    if(found==cache.values.end()){
        auto path=resource_directory()/filename;path.make_preferred();// A "\\?\" path, as used by the single file, takes no "/".
        found=cache.values.emplace(filename,read_json(path)).first;
        auto& index=cache.members[&found->second];index.reserve(found->second.size());
        for(auto it=found->second.begin();it!=found->second.end();++it)index.emplace(it.key(),&it.value());
    }
    return found->second;
}
const Json* resource_member(const Json& value,const std::string& key){
    auto& cache=resource_cache();{
        std::lock_guard<std::mutex> lock(cache.mutex);auto resource=cache.members.find(&value);
        if(resource!=cache.members.end()){auto member=resource->second.find(key);return member==resource->second.end()?nullptr:member->second;}
    }
    auto member=value.find(key);return member==value.end()?nullptr:&member.value();
}
Json to_json(const Data& data){
    return std::visit([](const auto& value)->Json{
        using T=std::decay_t<decltype(value)>;
        if constexpr(std::is_same_v<T,std::monostate>)return nullptr;
        else if constexpr(std::is_same_v<T,double>)return std::isfinite(value)?Json(value):Json(nullptr);
        else if constexpr(std::is_same_v<T,Data::Array>){Json a=Json::array();for(const auto& v:value)a.push_back(to_json(v));return a;}
        else if constexpr(std::is_same_v<T,Data::Object>){Json o=Json::object();for(const auto& v:value)o[v.first]=to_json(v.second);return o;}
        else return value;
    },data.value);
}
namespace {
// Report model inputs used outside their tabulated range: table end values are held, and the standard
// atmosphere above its last layer is an isothermal extension. This flags cases; it changes no result.
void range_warnings(Core& core,const RunConfig& c){
    Data::Array warnings;auto existing=core.diagnostics.find("model_warnings");if(existing!=core.diagnostics.end()&&std::holds_alternative<Data::Array>(existing->second.value))warnings=std::get<Data::Array>(existing->second.value);
    auto text=[](double v){std::ostringstream s;s<<std::setprecision(4)<<v;return s.str();};
    auto summary=[&](const char* key){auto found=core.summary.find(key);return found!=core.summary.end()&&std::holds_alternative<double>(found->second.value)?std::get<double>(found->second.value):-INFINITY;};
    // The explicit integrator resolves the line oscillation of the detailed recovery: once its period is shorter
    // than about two maximum steps, the step count follows the line stiffness instead of the configured step.
    for(auto [recovery,flown,line]:{std::tuple{&c.recovery,std::isfinite(core.deployment),"Recovery line"},{&c.payload_recovery,!core.payload_soft.empty(),"Payload recovery line"}})if(recovery->enabled&&flown&&recovery->canopy_mass>0&&recovery->stiffness>0){
        double frequency=std::sqrt(recovery->stiffness/recovery->canopy_mass)/(2*pi);
        if(frequency*c.time_step_s>.5)warnings.emplace_back(Data(std::string(line)+": natural period shorter than two maximum time steps (frequency "+text(frequency)+" Hz, maximum time step "+text(c.time_step_s)+" s)"));}
    // A warning needs no continuous extremum search: take the exact ascent maxima from the summary and
    // the stored output samples (air-data fast path) for the rest of the branch.
    auto check=[&](const std::string& body,const Flight& flight,const std::string& scope,const std::vector<std::shared_ptr<Segment>>& segments,double mach,double top){
        if(!core.evaluation)return;
        for(const auto& segment:segments)for(double t:segment->times){auto row=core.evaluation->evaluate(scope,t,0,(1u<<MachNumber)|(1u<<Altitude));if(row.status==Valid){mach=std::max(mach,row.sample.value[MachNumber]);top=std::max(top,row.sample.value[Altitude]);}}
        if(!std::isfinite(mach))mach=NAN;if(!std::isfinite(top))top=NAN;
        for(const auto& [name,curve]:std::vector<std::pair<const char*,const Curve*>>{{"Cd",&flight.cd},{"CNa",&flight.cna},{"CP",&flight.cp}})
            if(curve->knots.size()>1&&std::isfinite(mach)&&mach>curve->knots.back())warnings.emplace_back(Data(body+": maximum Mach "+text(mach)+" exceeds the "+name+" table end Mach "+text(curve->knots.back())+"; the end value is held."));
        if(flight.shaped&&std::isfinite(mach)&&mach>shape_mach_limit)warnings.emplace_back(Data(body+": maximum Mach "+text(mach)+" exceeds Mach "+text(shape_mach_limit)+", the limit of the coefficients calculated from the shape; wave drag is not included."));
        const auto& w=*flight.wind;double above=top-flight.reference_altitude;auto blows=[](const std::vector<double>& speeds){return std::any_of(speeds.begin(),speeds.end(),[](double v){return v!=0;});};
        if(w.heights.size()>1&&(blows(w.north)||blows(w.east))&&std::isfinite(above)&&above>w.heights.back())warnings.emplace_back(Data(body+": maximum height "+text(above)+" m above the reference exceeds the wind table top "+text(w.heights.back())+" m; the top wind is held."));
        if(std::isfinite(top)&&top>84852)warnings.emplace_back(Data(body+": maximum altitude "+text(top)+" m exceeds the 84852 m standard-atmosphere layer table; an isothermal extension is used."));
    };
    if(c.flight&&(!core.hard.empty()||!core.flight.empty())){auto segments=core.flight;segments.insert(segments.end(),core.hard.begin(),core.hard.end());check("Vehicle",*c.flight,"hard",segments,summary("max_mach"),summary("apogee_altitude_m"));}
    if(c.payload_flight&&!core.payload_hard.empty())check("Payload",*c.payload_flight,"payload_hard",core.payload_hard,-INFINITY,-INFINITY);
    if(!warnings.empty())core.diagnostics["model_warnings"]=std::move(warnings);
}
}
std::shared_ptr<Core> run_complete(const RunConfig& config,bool full_logs,bool detailed_diagnostics){
    auto started=std::chrono::system_clock::now();auto clock=std::chrono::steady_clock::now();
    auto core=run_flight(config);
    try{if(core->status!="ABORTED"){
        if(config.status)config.status("logs",core->events.empty()?0:core->events.back().time);
        if(full_logs)core->logs=std::make_shared<Logs>(build_logs(*core,config));
        if(config.cancel&&config.cancel())throw Cancelled();core->summary=summarize(*core,config);if(config.cancel&&config.cancel())throw Cancelled();continuous_summary(*core,detailed_diagnostics);
        if(config.cancel&&config.cancel())throw Cancelled();range_warnings(*core,config);
    }}catch(const Cancelled&){core->status="ABORTED";core->termination="cancelled";}
    auto timestamp=[](std::chrono::system_clock::time_point point){auto stamp=std::chrono::system_clock::to_time_t(point);std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc,&stamp);
#else
    gmtime_r(&stamp,&utc);
#endif
    std::ostringstream text;text<<std::put_time(&utc,"%Y-%m-%dT%H:%M:%S")<<'Z';return text.str();};
    static std::atomic<unsigned long long> sequence{0};
    core->diagnostics["run_metadata"]=Data::Object{{"executed_at_utc",timestamp(started)},{"completed_at_utc",timestamp(std::chrono::system_clock::now())},
        {"request_id",std::to_string(started.time_since_epoch().count())+"-"+std::to_string(++sequence)},
        {"calculation_duration_s",std::chrono::duration<double>(std::chrono::steady_clock::now()-clock).count()}};
    return core;
}
Json serialize_result(const Core& value){
    auto* core=&value;
    Json out={{"format","polaris.native-result/2"},{"body_axes",body_axes_id},{"status",core->status},{"termination",core->termination},
              {"summary",to_json(core->summary)},{"events",Json::array()},{"branches",Json::object()}};
    for(const auto& e:core->events)out["events"].push_back({{"code",e.code},{"time_s",e.time},{"source",e.source},{"details",to_json(e.details)},{"body",e.body},{"branch",e.branch}});
    auto segments=[&](const char* name,const auto& values){
        Json a=Json::array();for(const auto& s:values)a.push_back({{"times_s",s->times},{"states",s->states},{"end_time_s",s->end_time},{"end_state",s->end_state},{"termination",s->termination},{"nfev",s->nfev}});
        out["branches"][name]=std::move(a);
    };
    segments("launcher",core->launcher);segments("flight",core->flight);segments("hard",core->hard);segments("soft",core->soft);
    segments("payload_hard",core->payload_hard);segments("payload_soft",core->payload_soft);
    Json columns=Json::object();if(core->logs)for(const auto& item:core->logs->columns){
        const auto& c=item.second;Json values=Json::array();
        if(c.matrix){for(size_t i=0;i<c.values.size();i+=c.width){Json row=Json::array();for(size_t j=0;j<c.width;++j)row.push_back(std::isfinite(c.values[i+j])?Json(c.values[i+j]):Json(nullptr));values.push_back(std::move(row));}}
        else for(double v:c.values)values.push_back(std::isfinite(v)?Json(v):Json(nullptr));
        columns[item.first]=std::move(values);
    }
    out["logs"]=std::move(columns);return out;
}
Json run_result(const RunConfig& config,bool full_logs){return serialize_result(*run_complete(config,full_logs));}
void compare_results(const Json& expected,const Json& actual,const std::string& path,double relative,double absolute){
    if(expected.is_number()&&actual.is_number()){
        double a=expected.get<double>(),b=actual.get<double>();
        if(!std::isfinite(a)||!std::isfinite(b))throw std::runtime_error("Nonfinite numeric comparison: "+path);
        if(std::abs(a-b)>absolute+relative*std::max(std::abs(a),std::abs(b)))throw std::runtime_error("Numeric mismatch: "+path);
    }else if(expected.is_object()&&actual.is_object()){
        if(expected.size()!=actual.size())throw std::runtime_error("Object size mismatch: "+path);
        for(auto it=expected.begin();it!=expected.end();++it){if(!actual.contains(it.key()))throw std::runtime_error("Missing key: "+path+"/"+it.key());compare_results(it.value(),actual.at(it.key()),path+"/"+it.key(),relative,absolute);}
    }else if(expected.is_array()&&actual.is_array()){
        if(expected.size()!=actual.size())throw std::runtime_error("Array size mismatch: "+path);
        for(size_t i=0;i<expected.size();++i)compare_results(expected[i],actual[i],path+"/"+std::to_string(i),relative,absolute);
    }else if(expected!=actual)throw std::runtime_error("Value mismatch: "+path);
}
}
