#include "Simulation/run_simulation.hpp"
#include "Output/writer.hpp"
#include "Simulation/monte_carlo.hpp"
#include "Simulation/custom_run.hpp"
#include "Simulation/sil.hpp"
#include "Simulation/sil_codes.hpp"
#include "Output/animation.hpp"
#include <deque>
#include <condition_variable>
#include <future>
#include <QDir>
#include <QFileInfo>
#include <QDateTime>
#include <QThread>
#include <QElapsedTimer>
#include <random>
#include <cmath>
#include <mutex>
#include <algorithm>
#include <sstream>
namespace polaris::desktop {
size_t simulation_workers(const Json& state){const auto runtime=state.value("__runtime",Json::object());return size_t(std::clamp(runtime.value("worker_limit",QThread::idealThreadCount()),1,std::max(1,QThread::idealThreadCount())));}
RunFiles::RunFiles(const Json& input,bool deferred):state(input),deferred_(deferred){}
bool RunFiles::developer()const{auto runtime=state.find("__runtime");return runtime!=state.end()&&runtime->value("developer_mode",false);}
void RunFiles::ensure(){if(!directory.isEmpty())return;if(state.contains("__output_directory")){auto target=QString::fromStdString(state.at("__output_directory"));if(QFileInfo::exists(target)||!QDir().mkpath(target))throw std::runtime_error("Cannot create job output directory");directory=std::move(target);}else directory=reserve_output_directory(QString::fromStdString(state.value("out.directory",std::string{})),simulation_output_name(state));}
void RunFiles::start(){if(developer()){ensure();debug_.open(file_path(directory+"/debug_log.txt"),std::ios::binary);if(!debug_)throw std::runtime_error("Cannot create debug_log.txt");log("START",state.value("sim.mode",std::string("Single"))+" Polaris "+application_version+" BODY "+body_axes_id);log("INPUT",state.dump());}}
void RunFiles::begin_output(){deferred_=false;}
void RunFiles::write_log(const std::string& stage,const std::string& detail){debug_<<QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString()<<" | "<<stage<<" | "<<detail<<'\n';debug_.flush();if(!debug_)throw std::runtime_error("Cannot write debug_log.txt");}
void RunFiles::log(const std::string& stage,const std::string& detail){if(!developer())return;std::lock_guard<std::mutex> lock(mutex_);write_log(stage,detail);}
void RunFiles::progress(const std::string& key,const std::string& detail){if(!developer())return;std::lock_guard<std::mutex> lock(mutex_);auto now=std::chrono::steady_clock::now();auto [it,first]=progress_times_.emplace(key,now);if(!first&&now-it->second<std::chrono::seconds(1))return;it->second=now;write_log("PROGRESS",key+" "+detail);}
Json RunFiles::result(Json value){
    if(state.value("sim.mode",std::string("Single"))!="Custom")value["deployment_modes"]=parachute_deployment_modes(state);
    if(sil){value["sil_execution"]=sil->report();std::string failed;if(value.contains("cases"))for(const auto& row:value.at("cases"))if(row.contains("sil_error")){failed=row.at("sil_session").get<std::string>();if(!value.contains("sil_error"))value["sil_error"]=row.at("sil_error");break;}value["sil_monitor"]=sil->monitor(failed);}
    if(sil&&!deferred_&&sil_output_selected(state,resource_json("application_schema.json"))){
        const auto& output=resource_json("application_schema.json").at("output");auto folder=output.at("sil_directory").get<std::string>(),result_name=output.at("sil_result_file").get<std::string>(),mode=state.value("sim.mode",std::string("Single"));const bool collection=mode!="Single";
        // Result folder -> flight. Cases that reuse a flight point at the flight they share.
        std::map<std::string,std::string> destinations;Json flights=Json::object();for(const auto& flight:value.at("sil_execution").at("flights")){auto label=flight.at("label").get<std::string>();flights[label]=flight;destinations[collection?label+"/"+folder:folder]=label;}
        std::map<std::string,size_t> rows;if(value.contains("cases"))for(size_t i=0;i<value.at("cases").size();++i){const auto& row=value.at("cases")[i];if(row.contains("sil_session")){auto target=row.at("case_id").get<std::string>()+"/"+folder;destinations[target]=row.at("sil_session").get<std::string>();rows[target]=i;}}
        value["sil_files"]=Json::array();const auto settings=value.at("sil_execution").at("programs").dump(2);const bool aborted=value.value("aborted",false);
        struct Item {std::string target,label;Json* outcome;QStringList files;std::string error;};std::vector<Item> items;for(const auto& [target,label]:destinations){auto row=rows.find(target);items.push_back({target,label,row==rows.end()?&value:&value["cases"][row->second],{},{}});}
        // The flights are written in parallel; the results they report into are changed afterwards.
        std::string blocked;if(!items.empty())try{ensure();}catch(const std::exception& error){blocked=error.what();}
        parallel_for(items.size(),simulation_workers(state),[&](size_t index){auto& item=items[index];const auto flight=item.target.substr(0,item.target.size()-std::min(item.target.size(),folder.size()+1));
            if(!blocked.empty()){item.error=blocked;return;}
            try{
                item.files=sil->writeArtifacts(directory,item.target,item.label);const auto error_text=item.outcome->value("error",std::string{});
                std::ostringstream report;report<<"Polaris SIL Result\n\nStatus: "<<(aborted?"CANCELLED":item.outcome->value("success",false)?"SUCCESS":"FAILED")<<"\nMode: "<<mode<<"\n";if(collection)report<<"Case: "<<flight<<"\n";if(!error_text.empty())report<<"Error: "<<error_text<<"\n";
                auto found=flights.find(item.label);if(found!=flights.end())for(const auto& program:found->at("programs"))report<<"\nProgram: "<<program.at("name").get<std::string>()<<"\n"<<program.dump(2)<<"\n";
                report<<"\nSettings\n"<<settings<<"\n";write_bytes(file_path(directory+"/"+QString::fromStdString(item.target+"/"+result_name)),report.str());
            }catch(const std::exception& error){item.error=error.what();}});
        for(auto& item:items){
            for(const auto& file:item.files)value["sil_files"].push_back(file.toStdString());const bool own=item.outcome!=&value;
            if(item.error.empty()){if(own)(*item.outcome)["directory"]=(directory+"/"+QString::fromStdString(item.target.substr(0,item.target.size()-folder.size()-1))).toStdString();continue;}
            for(auto* result:{&value,own?item.outcome:nullptr})if(result){auto& r=*result;r["success"]=false;r["sil_output_error"]=item.error;if(!r.contains("error"))r["error"]=item.error;if(!r.contains("failure_category"))r["failure_category"]="output";}value["output_file"]=item.target;
        }
        if(!destinations.empty()&&value.contains("generated_files")){auto generated=value.at("generated_files").get<std::string>();value["generated_files"]=generated.empty()?std::string("SIL"):generated+" | SIL";}
    }
    if(!directory.isEmpty())value["directory"]=directory.toStdString();else if(state.contains("__output_directory"))value["directory"]=state.at("__output_directory");
    try{log(value.value("aborted",false)?"ABORTED":value.value("success",false)?(deferred_?"CALCULATION_COMPLETE":"COMPLETE"):(deferred_?"CALCULATION_FAILED":"FAILED"),value.value("error",std::string{}));}
    catch(const std::exception& error){value["success"]=false;value["debug_log_error"]=error.what();if(!value.contains("error"))value["error"]=error.what();if(!value.contains("failure_category"))value["failure_category"]="debug_log";}
    return value;
}
namespace {
std::function<void(const std::string&,double)> debug_status(const std::shared_ptr<RunFiles>& files,std::string label={}){
    if(!files->developer())return {};
    return [files,label=std::move(label)](const std::string& phase,double time){files->progress(label.empty()?phase:label+" / "+phase,"simulation_time_s="+std::to_string(time));};
}
QString source_thrust(const Json& model,const char* branch="flight"){const auto& engine=model.at(branch).at("mass").at("engine");bool mdot=engine.value("mass_flow_source",std::string("thrust"))=="mdot",weighted=mdot||engine.at("mass_flow_weight")!=engine.at("thrust");QString text=mdot?"time[s],thrust[N],mdot[kg/s]\n":weighted?"time[s],thrust[N],original thrust[N]\n":"time[s],thrust[N]\n";auto n=[](const Json& x){return number_text(x.get<double>());};for(size_t i=0;i<engine.at("times").size();++i){text+=n(engine["times"][i])+","+n(engine["thrust"][i]);if(weighted)text+=","+n(engine["mass_flow_weight"][i]);text+='\n';}return text;}
bool custom_files(const Json& state){for(const auto& spec:Json::parse(state.value("out.custom_outputs",std::string("[]"))))if(spec.value("enabled",true))return true;return false;}
void stopped(const std::shared_ptr<std::atomic<bool>>& cancel){if(cancel->load(std::memory_order_relaxed))throw Cancelled();}
// Compiles the enabled programs; afterwards the settings no longer carry their source text.
void start_sil(const std::shared_ptr<RunFiles>& files,Json& state,const Json& output_source,const std::shared_ptr<std::atomic<bool>>& cancel,std::string& stage,const std::function<void(const Progress&)>& report){
    if(!sil_use(state).any)return;stage="sil_compile";report({"sil_compile"});files->sil=std::make_shared<SilProgram>(state,cancel,sil_output_selected(state,output_source));state["sil.codes"]=files->state["sil.codes"]=sil_without_sources(state);state["sil.libraries"]=files->state["sil.libraries"]="[]";stage="prepare";report({"prepare"});
}
using OutputWork=std::function<void(Json&,QString&)>;
Json finish_output(const std::shared_ptr<RunFiles>& files,Json result,DeferredOutput* deferred,OutputWork work={}){
    auto finish=[files,work=std::move(work)](Json value)mutable{QString currentFile;try{files->begin_output();if(work)work(value,currentFile);}catch(const Cancelled&){value["success"]=false;value["aborted"]=true;}catch(const std::exception& error){value["success"]=false;value["failure_category"]="output";value["error"]=error.what();value["output_file"]=currentFile.toStdString();}return files->result(std::move(value));};
    if(deferred){*deferred=[files,finish=std::move(finish),value=result](const QString& directory)mutable{files->state["__output_directory"]=directory.toStdString();return finish(std::move(value));};return files->result(std::move(result));}return finish(std::move(result));
}
// Inside a catch block: the result of a run that stopped before its output.
Json failed_output(const std::shared_ptr<RunFiles>& files,DeferredOutput* deferred,const std::string& stage,Json result=Json::object()){
    result["success"]=false;
    try{throw;}
    catch(const Cancelled&){result["aborted"]=true;}
    catch(const std::exception& error){result["error"]=error.what();result["failure_category"]=stage;if(auto* sil=dynamic_cast<const SilError*>(&error))result["sil_error"]=sil->detail;}
    return finish_output(files,std::move(result),deferred);
}
Json input_state(Json state,const Json& model){
    // Input snapshots reference resolved source curves beside state.json.
    const auto& engine=model.at("flight").at("mass").at("engine");
    if(state.at("engine.thrust_source")=="Constant"){state["engine.const_thrust"]=engine.at("thrust")[0];state["engine.burn_time"]=engine.at("times").back();}
    else state["engine.thrust_file"]="thrust.csv";
    for(const char* kind:{"cd","cna","cp"}){const auto& curve=model.at("flight").at(std::string(kind)=="cp"?"cp":kind);if(curve.is_number()){state[std::string("aero.const_")+kind]=curve.get<double>()*(std::string(kind)=="cp"?1000:1);if(std::string(kind)=="cp")state["aero.const_cp_base"]="Tail";}else{QString name=std::string(kind)=="cd"?"Cd.csv":std::string(kind)=="cna"?"CNa.csv":"CP.csv";state[std::string("aero.")+kind+"_file"]=name.toStdString();}}
    if(state.value("wind.enabled",false)){state["wind.model"]="File";state["wind.file"]="wind.csv";}
    return state;
}
void snapshot_aero(Json& state,const Json& flight,const std::string& prefix,const QString& stem,TextOutputs& sources){
    for(const char* kind:{"cd","cna","cp"}){
        const auto& curve=flight.at(std::string(kind)=="cp"?"cp":kind);auto key=prefix+kind;
        QString file=stem+(std::string(kind)=="cd"?"Cd.csv":std::string(kind)=="cna"?"CNa.csv":"CP.csv");
        if(curve.is_number()){state[prefix+"const_"+kind]=curve.get<double>()*(std::string(kind)=="cp"?1000:1);if(std::string(kind)=="cp")state[prefix+"const_cp_base"]="Tail";}
        else {state[key+"_source"]="File";state[key+"_file"]=file.toStdString();}
        QString text=QString("Mach[-],")+(std::string(kind)=="cd"?"Cd[-]":std::string(kind)=="cna"?"CNa[1/rad]":"CP_tail[m]")+"\n";
        if(curve.is_number()){auto v=number_text(curve.get<double>());text+="0,"+v+"\n100,"+v+"\n";}
        else for(size_t i=0;i<curve.at("knots").size();++i)text+=number_text(curve.at("knots")[i].get<double>())+","+number_text(curve.at("values")[i].get<double>())+"\n";
        sources[file]=std::move(text);
    }
}
TextOutputs input_files(const StateSchema& schema,Json state,const Json& resolved,const Core& core,const RunConfig& config,const Json& metadata,TextOutputs* shared=nullptr){
    state=input_state(std::move(state),resolved);state["out.custom_outputs"]="[]";
    OutputContext context{core,config,state,metadata};TextOutputs sources;if(shared&&!shared->empty())sources=*shared;else {
    write_outputs(context,QString{},{"wind.csv","Cd.csv","CNa.csv","CP.csv"},{},&sources);
    sources["thrust.csv"]=source_thrust(resolved);
    if(shared)*shared=sources;}
    if(resolved.contains("payload_flight")){
        snapshot_aero(state,resolved.at("flight"),"aero.",{},sources);
        snapshot_aero(state,resolved.at("payload_flight"),"payload.aero.","Payload_",sources);
        const auto& engine=resolved.at("payload_flight").at("mass").at("engine");
        if(state.value("payload.engine.enabled",false)&&state.at("payload.engine.thrust_source")=="Constant"){state["payload.engine.const_thrust"]=engine.at("thrust")[0];state["payload.engine.burn_time"]=engine.at("times").back();}
        else if(state.value("payload.engine.enabled",false))state["payload.engine.thrust_file"]="Payload_thrust.csv";
        sources["Payload_thrust.csv"]=source_thrust(resolved,"payload_flight");
    }
    for(const auto& set:resolved.at("flight").at("control_fins")){
        const bool of_payload=set.at("payload");const std::string prefix=of_payload?"payload.control.":"control.",name=of_payload?"Payload_Fin_CNa.csv":"Fin_CNa.csv";if(state.at(prefix+"fin_cna_source")!="File")continue;
        const auto& curve=set.at("cna");state[prefix+"fin_cna_file"]=name;QString text="Mach[-],CNa[1/rad]\n";
        for(size_t i=0;i<curve.at("knots").size();++i)text+=number_text(curve.at("knots")[i].get<double>())+","+number_text(curve.at("values")[i].get<double>())+"\n";sources[QString::fromStdString(name)]=std::move(text);
    }
    auto payload=schema.payload(state,application_version,state.value("__profile",std::string("single")),state.value("__mode",std::string{}),state.value("__case_id",Json(nullptr)),state.value("__case_values",Json::object()));payload["deployment_modes"]=parachute_deployment_modes(state);sources["state.json"]=QString::fromStdString(payload.dump(2));

    TextOutputs result;for(auto& [name,text]:sources)result.emplace("input/"+name,std::move(text));return result;
}
}
Json run_job(const StateSchema& schema,Json state,const Json& output_source,const QString& cache,std::shared_ptr<std::atomic<bool>> cancel,const std::function<void(const Progress&)>& report,const SingleCapture& capture,DeferredOutput* deferred){
    if(deferred)*deferred={};std::string stage="prepare";auto files=std::make_shared<RunFiles>(state,deferred!=nullptr);
    try{
        files->state=state;
        if(state.value("sim.mode",std::string("Single"))=="Custom")return run_custom(schema,std::move(state),output_source,cache,cancel,report);
        if(state.value("sim.mode",std::string("Single"))!="Single")return run_collection(schema,std::move(state),output_source,cache,cancel,report,deferred);
        files->start();stopped(cancel);report({"prepare"});start_sil(files,state,output_source,cancel,stage,report);auto output=active_output_metadata(output_source,state);auto environment=load_environment(cache,[cancel](){return cancel->load();});auto resolved=environment.resolve(schema,state);auto config=environment.config(resolved);if(files->sil)files->sil->configure(config,"single",true);
        // Model files for selected animations load in the background while the case computes (cached for output).
        bool animation=false;for(const auto& file:selected_files(state,output_source,"Single"))animation|=file.endsWith(".blend");
        auto preload=animation?std::async(std::launch::async,[state](){preload_animation_models(state);}):std::future<void>{};
        double computed=0;config.progress=[&](double value){computed=std::max(computed,std::clamp(value,0.,1.));report({"compute",0,0,computed});};
        config.status=debug_status(files);files->log("PREPARED");stage="simulation";
        // Show the calculation phase from its start; the integrator's first progress callback can come late.
        report({"compute",0,0,0.});auto core=run_complete(config,false,files->developer());config.progress={};config.status={};stopped(cancel);if(core->status=="ABORTED")throw Cancelled();
        if(core->status!="SUCCESS")return finish_output(files,{{"success",false},{"status",core->status},{"termination",core->termination},{"failure_category",stage},{"error",to_json(core->diagnostics).value("error",core->termination)}},deferred);
        if(files->developer())files->log("COMPUTED",to_json(core->diagnostics).dump()+" "+to_json(core->summary).dump());stage="output";auto selected=selected_files(state,output_source,"Single");
        Json result={{"success",true},{"summary",to_json(core->summary)},{"height_reference",environment.metadata}};
        return finish_output(files,std::move(result),deferred,[files,state=std::move(state),config=std::move(config),core,output=std::move(output),resolved=std::move(resolved),schema,selected,cancel,report,capture](Json&,QString& currentFile)mutable{
            stopped(cancel);bool writing=!selected.empty()||custom_files(state);if(!writing&&!capture)return;if(writing)files->ensure();state["__output_title"]=QFileInfo(files->directory).fileName().toStdString();OutputContext context{*core,config,state,output};report({"output"});
            // The input snapshot is built alongside the other files; it is saved (and its errors reported) after them, as before.
            std::future<TextOutputs> inputs;if(selected.contains("input"))inputs=std::async(std::launch::async,[&](){return input_files(schema,state,resolved,*core,config,output);});
            auto written=selected;written.removeAll("input");if(writing)write_outputs(context,files->directory,written,[&](const QString& file){stopped(cancel);currentFile=file;report({"output",0,0,0,file});});
            if(inputs.valid()){stopped(cancel);currentFile="input";report({"output",0,0,0,currentFile});persist_text_outputs(files->directory,inputs.get(),[cancel](){return cancel->load();});}
            if(capture){stopped(cancel);capture(context,selected);}
            stopped(cancel);
        });
    }catch(...){return failed_output(files,deferred,stage);}
}
namespace {
size_t axis_count(double span,double step){
    double n=span==0?0:span/step;if(!std::isfinite(n)||n>1001)throw std::invalid_argument("Grid axis budget exceeded");
    size_t count=size_t(std::floor(n+16*std::numeric_limits<double>::epsilon()*std::max(1.,n)))+1;if(count>1001)throw std::invalid_argument("Grid axis budget exceeded");return count;
}
std::vector<double> speed_axis(const StateSchema& schema,const Json& state){
    auto number=[&](const char* key){return schema.numeric_value(key,state.at(key));};double lo=number("wind.grid_speed_min"),hi=number("wind.grid_speed_max"),step=number("wind.grid_speed_step");
    if(lo<0||hi<lo||hi>150||step<0||(hi!=lo&&step==0))throw std::invalid_argument("Invalid grid axis");
    std::vector<double> values;for(size_t i=0,count=axis_count(hi-lo,step);i<count;++i){double x=lo+i*step;if(!(x>hi&&x-hi>16*std::numeric_limits<double>::epsilon()*std::max(1.,hi))&&(values.empty()||x>values.back()))values.push_back(x);}return values;
}
// Grid wind directions (spec 1.310): from Start clockwise over Span in Step increments, in that order, reduced to [0,360).
// Span 360 is the full circle; its end coincides with Start and is not repeated. Span 0 is Start alone.
std::vector<double> direction_axis(const StateSchema& schema,const Json& state){
    double start=schema.numeric_value("wind.grid_direction_start",state.at("wind.grid_direction_start")),span=schema.numeric_value("wind.grid_direction_span",state.at("wind.grid_direction_span")),step=schema.numeric_value("wind.grid_direction_step",state.at("wind.grid_direction_step"));
    if(!(start>=0&&start<=360&&span>=0&&span<=360&&step>=0)||(span>0&&step==0))throw std::invalid_argument("Invalid grid axis");
    const size_t count=axis_count(span,step);std::vector<double> values;const double close=1e-9;
    for(size_t i=0;i<count;++i){double offset=std::min(i*step,span),x=std::fmod(start+offset,360.);if(x<0)x+=360;if(360-x<close)x=0;
        if(std::none_of(values.begin(),values.end(),[&](double v){double d=std::abs(v-x);return std::min(d,360-d)<close;}))values.push_back(x);}
    return values;
}
struct Task{QString id;Json state,samples,ranges;Json deviations=Json::object();size_t searchRun=0,searchGeneration=0;};

}
size_t grid_case_count(const StateSchema& schema,const Json& state){auto count=direction_axis(schema,state).size()*speed_axis(schema,state).size();if(count>1000)throw std::invalid_argument("Grid exceeds 1000 cases");return count;}
Json run_collection(const StateSchema& schema,Json state,const Json& output_source,const QString& cache,std::shared_ptr<std::atomic<bool>> cancel,const std::function<void(const Progress&)>& report,DeferredOutput* deferred){
    if(deferred)*deferred={};auto files=std::make_shared<RunFiles>(state,deferred!=nullptr);Json records=Json::array();std::string stage="prepare";QElapsedTimer timer;timer.start();
    try{
        files->start();stopped(cancel);report({"prepare"});start_sil(files,state,output_source,cancel,stage,report);auto output=active_output_metadata(output_source,state);auto mode=state.at("sim.mode").get<std::string>();if(mode!="Grid"&&mode!="Monte Carlo")throw std::invalid_argument("Unknown collection mode");
        auto env=load_environment(cache,[cancel](){return cancel->load();});auto base=state;base["sim.mode"]="Single";if(mode=="Grid"){base["wind.enabled"]=true;base["wind.model"]="Power Law";base["wind.single_speed"]=0.;base["wind.single_direction"]=0.;}
        // The nominal configuration is built once here, so an input error (such as a launch point below the surface) stops the run before any case.
        auto model=env.resolve(schema,base);env.config(model);double declination=model.at("solver").at("azimuth_deg").get<double>()-schema.numeric_value("launch.azimuth",base.at("launch.azimuth"));std::vector<Task> tasks;uint64_t seed=0;bool identical=mode=="Monte Carlo";
        // Input-value comparison: the first 20% of the cases (at least 20) are the plain uniform draw; CMA-ES proposes the rest inside
        // nominal +/- width, with two overlapping generations so that the workers do not wait for each other. A seed is reproducible.
        std::unique_ptr<SamplingDomain> domain;std::unique_ptr<CmaSearch> search;size_t total=0,uniformCount=0;bool searching=false;if(identical)for(const auto& p:uncertainty_parameters())if(uncertainty_active(p,state))identical&=schema.numeric_value(p.width,state.at(p.width))==0.;
        if(mode=="Grid"){
            // Grid always sweeps the wind grid; the wind switch applies to Single and Monte Carlo only.
            auto directions=direction_axis(schema,state),speeds=speed_axis(schema,state);if(directions.size()*speeds.size()>1000)throw std::invalid_argument("Grid exceeds 1000 cases");
            size_t index=0;
            for(double speed:speeds)for(double direction:directions){stopped(cancel);auto input=base;input["wind.single_speed"]=speed;input["wind.single_direction"]=direction;Task task{QString("case_%1").arg(++index,4,10,QChar('0')),input,{{"wind_speed_m_s",speed},{"wind_direction_deg",direction}},Json::object()};
                tasks.push_back(std::move(task));}
        }else{
            size_t count=size_t(schema.numeric_value("sim.montecarlo_runs",state.at("sim.montecarlo_runs")));if(count<1||count>10000)throw std::invalid_argument("Monte Carlo requires 1..10000 cases");seed=state.value("uncertainty.fixed_seed_enabled",false)?uint64_t(schema.numeric_value("uncertainty.seed",state.at("uncertainty.seed"))):std::random_device{}();
            domain=std::make_unique<SamplingDomain>(schema,base,model);searching=count>=40&&comparison_search(schema,state);total=count;uniformCount=searching?std::max<size_t>(20,count/5):count;
        }
        auto add_case=[&](size_t index,const std::vector<double>* coordinates,size_t run,size_t generation){stopped(cancel);auto draw=domain->draw(seed,index,false,coordinates);tasks.push_back({QString("case_%1").arg(index,4,10,QChar('0')),Json::object(),std::move(draw.samples),std::move(draw.ranges)});auto& task=tasks.back();task.deviations=std::move(draw.deviations);task.searchRun=run;task.searchGeneration=generation;};
        if(domain)for(size_t index=1;index<=uniformCount;++index)add_case(index,nullptr,0,0);else total=uniformCount=tasks.size();
        auto selected=collection_files(state,selected_files(state,output_source,mode));QStringList case_files;for(const auto& name:selected)if(name=="input"||name=="landing_point.csv"||name=="case_result.txt")case_files<<name;
        double prepare_ms=timer.nsecsElapsed()/1e6;files->log("PREPARED",std::to_string(total)+" cases");stage="simulation";report({"cases",0,total,0});std::atomic<size_t> executed{0};
        auto calculate=[&](const Json& resolved,RunConfig* saved=nullptr,const std::string& label="nominal"){stopped(cancel);++executed;auto config=env.config(resolved);if(files->sil)files->sil->configure(config,label,label=="case_0001");files->log("FLIGHT_START",label);config.status=debug_status(files,label);auto core=run_complete(config,false,files->developer());config.status={};if(files->developer())files->log("FLIGHT_END",label+" "+core->status+" "+to_json(core->diagnostics).dump());if(saved)*saved=std::move(config);stopped(cancel);if(core->status=="ABORTED")throw Cancelled();if(core->status!="SUCCESS")throw NumericalError(to_json(core->diagnostics).value("error",core->termination));return core;};
        std::shared_ptr<Core> common;std::vector<std::vector<size_t>> groups;size_t commonGroup=SIZE_MAX;size_t groupCount=0;
        // Groups of the tasks [begin, tasks.size()); flights with identical inputs share one group.
        auto group_tasks=[&](size_t begin){groups.clear();commonGroup=SIZE_MAX;for(size_t i=begin;i<tasks.size();++i){bool reusable=identical||(mode=="Grid"&&tasks[i].samples.at("wind_speed_m_s")==0.);if(reusable){if(commonGroup==SIZE_MAX){commonGroup=groups.size();groups.push_back({});}groups[commonGroup].push_back(i);}else groups.push_back({i});}groupCount+=groups.size();};
        // Case snapshots often repeat the same source curves. Share their immutable
        // QString storage while retaining each case's own filenames and state.json.
        std::mutex input_text_mutex;std::set<QString> input_texts;size_t retained_input_text_bytes=0;
        auto share_input_text=[&](TextOutputs& sources){
            std::lock_guard<std::mutex> lock(input_text_mutex);
            constexpr size_t budget=32*1024*1024;
            for(auto& [name,text]:sources){
                if(name=="input/state.json")continue;
                auto found=input_texts.find(text);
                if(found!=input_texts.end()){text=*found;continue;}
                if(input_texts.size()<16&&size_t(text.size())<=(budget-retained_input_text_bytes)/sizeof(QChar)){
                    input_texts.insert(text);retained_input_text_bytes+=size_t(text.size())*sizeof(QChar);
                }
            }
        };
        std::vector<Json> outcomes(total);std::vector<TextOutputs> staged(total);std::atomic<size_t> finished{0};size_t workers=simulation_workers(state);bool parallel=workers>1;
        tasks.reserve(total);Task* const slots=tasks.data();// add_case never reallocates while flights run
        auto run_group=[&](const std::vector<size_t>& group,bool shared){stopped(cancel);const auto& first=slots[group.front()];std::shared_ptr<Core> core;RunConfig config;Json resolved,sil_error;std::string flightError;
            try{if(mode=="Monte Carlo")resolved=apply_samples(schema,base,model,first.samples);else{resolved=model;auto wind=resolve_wind(schema,first.state,declination);for(const char* branch:{"launcher","flight","detached_flight","payload","payload_flight"})if(resolved.contains(branch)&&!resolved[branch].is_null())resolved[branch]["wind"]=wind;}core=calculate(resolved,&config,first.id.toStdString());if(shared&&resolved==model)common=core;}catch(const Cancelled&){throw;}catch(const SilError& error){flightError=error.what();sil_error=error.detail;}catch(const std::exception& error){flightError=error.what();}
            TextOutputs sharedInputs;for(size_t index:group){stopped(cancel);auto& task=slots[index];Json record={{"case_id",task.id.toStdString()},{"samples",std::move(task.samples)},{"sampling_ranges",std::move(task.ranges)},{"deviations",std::move(task.deviations)},{"success",false}};if(searching){record["search_run"]=task.searchRun;record["search_generation"]=task.searchGeneration;}
            try{
                if(files->sil)record["sil_session"]=first.id.toStdString();if(!sil_error.is_null())record["sil_error"]=sil_error;if(!flightError.empty())throw NumericalError(flightError);
                record["simulation_success"]=true;record["summary"]=to_json(core->summary);record["events"]=Json::object();for(const auto& e:core->events){if(e.code=="PARACHUTE_2_DEPLOY")record["events"]["second_parachute_deploy_time_s"]=e.time;else if(e.code=="LIFTOFF"&&!record["events"].contains("liftoff_time_s"))record["events"]["liftoff_time_s"]=e.time;}record["status"]="SUCCESS";record["success"]=true;
                if(!case_files.empty()){auto input=mode=="Monte Carlo"?base:task.state;if(mode=="Monte Carlo")for(const auto& parameter:uncertainty_parameters())if(parameter.target[0]&&uncertainty_active(parameter,base))input[parameter.target]=record.at("samples").at(parameter.name);input["out.custom_outputs"]="[]";input["__profile"]=mode=="Grid"?"grid_case":"monte_carlo_case";input["__case_id"]=task.id.toStdString();input["__mode"]=mode=="Grid"?"grid":"monte_carlo";input["__case_values"]=record.at("samples");input["__output_title"]=task.id.toStdString();OutputContext stable{*core,config,input,output};auto text_files=case_files;text_files.removeAll("input");if(text_files.removeAll("case_result.txt"))text_files<<"result.txt";write_outputs(stable,QString{},text_files,{},&staged[index]);if(case_files.contains("input")){auto sources=input_files(schema,input,resolved,*core,config,output,&sharedInputs);share_input_text(sources);staged[index].merge(sources);}}
            }catch(const Cancelled&){throw;}catch(const std::exception& error){record["success"]=false;record["status"]="FAILED";record["failure_category"]=record.value("simulation_success",false)?"output":"simulation";record["error"]=error.what();}
            outcomes[index]=std::move(record);if(files->developer())files->log("CASE",outcomes[index].dump());size_t done=++finished;report({"cases",done,total,double(done)/total});
            }
        };
        auto run_tasks=[&](size_t begin){group_tasks(begin);parallel_for(groups.size(),workers,[&](size_t index){run_group(groups[index],index==commonGroup);});};
        run_tasks(0);
        if(searching){
            // Start from the closest uniform case. Without two scored cases there is no scale to search on, and the draw stays uniform.
            std::vector<const Json*> rows;for(size_t i=0;i<uniformCount;++i)rows.push_back(&outcomes[i]);auto scores=comparison_scores(schema,state,rows);
            size_t scored=0,best=0;for(size_t i=0;i<scores.size();++i)if(std::isfinite(scores[i])){if(!scored||scores[i]<scores[best])best=i;++scored;}
            if(scored>=2)search=std::make_unique<CmaSearch>(domain->dimension(),seed,domain->coordinates(outcomes[best].at("sampling_ranges"),outcomes[best].at("deviations")));
        }
        if(search){
            struct Generation{size_t begin,end,done;};std::deque<Generation> flying;std::mutex mutex;std::condition_variable wake;size_t next=uniformCount,generation=0,issued=uniformCount;bool failed=false;
            auto issue=[&]{const size_t size=std::min(CmaSearch::population,total-issued);if(!size)return;auto candidates=search->ask(size);++generation;for(const auto& candidate:candidates)add_case(++issued,&candidate,search->run(),generation);flying.push_back({issued-size,issued,0});};
            for(size_t k=0;k<CmaSearch::lead;++k)issue();
            auto work=[&](size_t){try{while(true){size_t index=0;{std::unique_lock<std::mutex> lock(mutex);wake.wait(lock,[&]{return failed||next<issued||issued==total;});if(failed||next>=issued)return;index=next++;}
                run_group({index},false);
                std::lock_guard<std::mutex> lock(mutex);for(auto& g:flying)if(index>=g.begin&&index<g.end){++g.done;break;}
                // Generations are told in order, and each one releases the next draw.
                while(!flying.empty()&&flying.front().done==flying.front().end-flying.front().begin){auto g=flying.front();flying.pop_front();std::vector<const Json*> rows;for(size_t i=0;i<uniformCount;++i)rows.push_back(&outcomes[i]);for(size_t i=g.begin;i<g.end;++i)rows.push_back(&outcomes[i]);
                    auto scores=comparison_scores(schema,state,rows);search->tell({scores.begin()+uniformCount,scores.end()});issue();wake.notify_all();}
            }}catch(...){{std::lock_guard<std::mutex> lock(mutex);failed=true;}wake.notify_all();throw;}};
            groupCount+=total-uniformCount;parallel_for(workers,workers,work);
        }else if(uniformCount<total){const size_t begin=tasks.size();for(size_t index=begin+1;index<=total;++index)add_case(index,nullptr,0,0);run_tasks(begin);}
        const bool searched=bool(search);
        for(auto& row:outcomes)records.push_back(std::move(row));stopped(cancel);double cases_ms=timer.nsecsElapsed()/1e6-prepare_ms;report({"aggregate"});std::shared_ptr<Core> nominal;Json nominal_record=Json::object();bool needNominal=false;
        // The nominal flight is the reference of the Nominal comparison mode; Grid only sweeps the given winds.
        if(mode=="Monte Carlo")needNominal=!selected.empty()&&state.value("comparison.mode",std::string("Nominal"))=="Nominal";
        if(needNominal)try{nominal=common?common:calculate(model);nominal_record={{"success",true},{"summary",to_json(nominal->summary)},{"events",Json::object()}};for(const auto& e:nominal->events)if(e.code=="LIFTOFF"&&!nominal_record["events"].contains("liftoff_time_s"))nominal_record["events"]["liftoff_time_s"]=e.time;}catch(const Cancelled&){throw;}catch(const std::exception& error){nominal_record={{"success",false},{"error",error.what()}};}
        Json uniform=Json::array();if(searched)for(size_t i=0;i<uniformCount;++i)uniform.push_back(records[i]);const Json& dispersion=searched?uniform:records;auto stats=collection_statistics(dispersion,nominal_record,output);stopped(cancel);double aggregate_ms=timer.nsecsElapsed()/1e6-prepare_ms-cases_ms;files->log("COMPUTED",std::to_string(executed.load())+" unique flights");stage="output";
        size_t success=0;for(const auto& row:records)success+=row.value("success",false);Json result={{"success",success==records.size()&&(!needNominal||nominal_record.value("success",false))},{"cases",std::move(records)},{"nominal",nominal_record},{"statistics",stats},{"performance",{{"prepare_ms",prepare_ms},{"cases_ms",cases_ms},{"aggregate_ms",aggregate_ms},{"output_ms",0.},{"unique_flights",executed.load()},{"workers",std::min(workers,groupCount)}}},{"sampler",{{"version","mt19937_64_splitmix_case_v1"},{"seed",seed},{"distribution",searched?"uniform_then_cma_es_toward_input_values":"uniform_on_admissible_input_intersection"},{"uniform_cases",searched?uniformCount:total},{"search_runs",searched?search->run():0},{"flight_failures","retained; never resampled"}}}};
        if(mode=="Monte Carlo"&&state.value("__custom_mc_comparison",false))result["landing_ellipses"]=landing_ellipses(searched?uniform:result.at("cases"));
        if(!result.at("success").get<bool>()){std::string error;for(const auto& row:result.at("cases"))if(!row.value("success",false)){error+=row.at("case_id").get<std::string>()+": "+row.value("error",std::string("failed"))+"\n";if(error.size()>2000)break;}if(needNominal&&!nominal_record.value("success",false))error+="Nominal: "+nominal_record.value("error",std::string("flight failed"));result["error"]=error;}
        std::vector<QString> ids;for(const auto& task:tasks)ids.push_back(task.id);
        return finish_output(files,std::move(result),deferred,[files,state=std::move(state),output=std::move(output),schema,seed,selected,ids=std::move(ids),staged=std::move(staged),parallel,workers,cancel,report](Json& result,QString& currentFile)mutable{
            QElapsedTimer timer;timer.start();stopped(cancel);report({"output"});
            if(files->sil&&sil_output_selected(state,resource_json("application_schema.json"))){files->ensure();for(auto& row:result.at("cases"))if(row.contains("sil_session"))row["directory"]=(files->directory+"/"+QString::fromStdString(row.at("case_id").get<std::string>())).toStdString();}
            if(!selected.empty()){files->ensure();auto& records=result.at("cases");
                // Per-case folders are small files whose cost is file creation, not data; use all simulation workers.
                parallel_for(ids.size(),parallel?workers:1,[&](size_t i){stopped(cancel);if(staged[i].empty())return;auto path=files->directory+"/"+ids[i];records[i]["directory"]=path.toStdString();persist_text_outputs(path,staged[i],[cancel](){return cancel->load();});staged[i].clear();});
                write_collection_outputs(schema,state,records,result.at("nominal"),output,seed,files->directory,selected,[&](const QString& file){stopped(cancel);currentFile=file;report({"output",0,0,0,file});},&result.at("statistics"),result.contains("landing_ellipses")?&result.at("landing_ellipses"):nullptr);
            }
            stopped(cancel);result["performance"]["output_ms"]=timer.nsecsElapsed()/1e6;
        });
    }catch(...){return failed_output(files,deferred,stage,Json::object({{"cases",records}}));}
}
}
