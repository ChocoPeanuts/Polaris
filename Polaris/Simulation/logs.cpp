#include "solver.hpp"
#include <algorithm>
#include <cmath>

namespace polaris {
namespace {
constexpr double missing=std::numeric_limits<double>::quiet_NaN();
struct Rows {State time;std::vector<State> states;};
void scalar(Logs& logs,const std::string& key,double value) {logs.columns[key].values.push_back(value);}
template<class T> void vector(Logs& logs,const std::string& key,const T& v) {auto& c=logs.columns[key];c.width=v.size();c.matrix=true;c.values.insert(c.values.end(),v.begin(),v.end());}
Rows concatenate(const std::vector<std::shared_ptr<Segment>>& segments) {
    Rows out;for(auto& s:segments)for(size_t i=0;i<s->times.size();++i) {
        if(!out.time.empty()&&std::abs(s->times[i]-out.time.back())<=1e-12){out.time.back()=s->times[i];out.states.back()=s->states[i];}
        else {out.time.push_back(s->times[i]);out.states.push_back(s->states[i]);}}
    return out;
}
Kinematics kine(const State& y,double t) {return kinematics(y,t);}
// The columns of a trajectory: the launcher, the descents and the payload have a prefix.
std::string column(const std::string& mode,const std::string& name){return (mode=="launcher"?"launcher_":mode=="soft"?"parachute_":mode=="payload"?"payload_":mode=="payload_soft"?"payload_parachute_":"")+name;}
void kinematics_row(Logs& out,const Kinematics& k,const Vec3& origin,const Vec3& reference,const Mat3& ce,const std::string& mode) {
    scalar(out,column(mode,"time"),k.time);vector(out,column(mode,"position_llh"),k.llh);vector(out,column(mode,"velocity_ned"),k.velocity_ned);
    auto p=mul(ce,sub(k.position_ecef,reference));scalar(out,column(mode,"downrange"),std::hypot(p[0],p[1]));
    {
        vector(out,column(mode,"position_eci"),k.position_eci);vector(out,column(mode,"position_ecef"),k.position_ecef);
        vector(out,column(mode,"position_ned"),mul(ce,sub(k.position_ecef,origin)));
        vector(out,column(mode,"velocity_eci"),k.velocity_eci);vector(out,column(mode,"velocity_ecef"),k.velocity_ecef);
    }
}
FlightDiagnostics body_diagnostic(const State& y,double t,std::shared_ptr<Flight> model){return model->diagnostics(fixed<13>(y),t);}
void body_fields(Logs& out,const FlightDiagnostics& d,const State& y,const Flight& model,const std::string& prefix,double override_thrust=missing) {
    auto key=[&](std::string name){return prefix+name;};
    double thrust=std::isfinite(override_thrust)?override_thrust:model.mass->engine->effective_thrust(d.sample,d.air.pressure);
    scalar(out,key("thrust"),thrust);scalar(out,key("original_thrust"),d.sample.thrust);
    {scalar(out,key("airspeed"),d.air.speed);
        scalar(out,key("mach"),d.air.mach);scalar(out,key("dynamic_pressure"),d.air.q);}
    
    auto& a=d.air;auto& m=d.mass;auto& e=d.sample;
    scalar(out,key("air_temperature"),a.temperature);scalar(out,key("air_pressure"),a.pressure);scalar(out,key("air_density"),a.density);scalar(out,key("sound_speed"),a.sound);
    scalar(out,key("fuel_flow"),e.fuel_rate);scalar(out,key("oxidizer_flow"),e.oxidizer_rate);scalar(out,key("propellant_flow"),e.total_rate());
    scalar(out,key("fuel_mass"),m.fuel);scalar(out,key("oxidizer_mass"),m.oxidizer);scalar(out,key("mass"),m.mass);scalar(out,key("propellant_cg"),m.propellant_cg);
    scalar(out,key("cg"),m.cg);scalar(out,key("cp"),d.cp);vector(out,key("inertia"),m.inertia);
    scalar(out,key("specific_impulse"),specific_impulse(thrust,e));
    scalar(out,key("static_stability"),stability_percent(m,d.cp,model.length));scalar(out,key("alpha"),a.alpha);scalar(out,key("beta"),a.beta);
    scalar(out,key("axial_force"),std::abs(d.aero[2]));scalar(out,key("normal_force"),std::hypot(d.aero[0],d.aero[1]));
    vector(out,key("air_velocity_body"),a.velocity_body);vector(out,key("attitude"),body_to_euler(d.c_nb));
    vector(out,key("angular_velocity"),State(y.begin()+6,y.begin()+9));vector(out,key("quaternion"),State(y.begin()+9,y.end()));
    vector(out,key("aero_moment"),d.aero_moment);vector(out,key("aero_damping_moment"),d.aero_damping);vector(out,key("jet_damping_moment"),d.jet_damping);
    vector(out,key("total_moment"),d.total_moment);vector(out,key("aero_force_body"),d.aero);vector(out,key("aero_force_wind"),mul(transpose(wind_to_body(a.alpha,a.beta)),d.aero));
    auto force=add(d.thrust,d.aero);vector(out,key("force_body"),force);vector(out,key("gravity_ned"),mul(d.kin.c_en,mul(d.kin.c_ie,d.gravity)));
    vector(out,key("acceleration_eci"),d.acceleration);vector(out,key("acceleration_body"),mul(d.c_nb,mul(d.kin.c_en,mul(d.kin.c_ie,d.acceleration))));
    if(prefix.empty()) {scalar(out,"propellant_mass",m.propellant);vector(out,"air_velocity_ned",a.velocity_ned);}
}
void thrust_output(Logs& logs,const Engine& profile) {
    struct Row {double time,value,original;};std::map<double,Row> rows;
    for(auto prefix:{std::string("launcher_"),std::string("")}) {
        auto ti=logs.columns.find(prefix+"time"),v=logs.columns.find(prefix+"thrust"),original=logs.columns.find(prefix+"original_thrust");
        if(ti==logs.columns.end()||v==logs.columns.end()||original==logs.columns.end())continue;
        for(size_t i=0;i<ti->second.values.size();++i) {double t=ti->second.values[i];if(t>=profile.times.front()-1e-12&&t<=profile.times.back()+1e-12)rows[std::round(t*1e12)/1e12]={t,v->second.values[i],original->second.values[i]};}
    }
    std::vector<Row> original;for(auto& row:rows)original.push_back(row.second);
    if(!original.empty())for(size_t i=0;i<profile.times.size();++i) {
        double t=profile.times[i];if(t<original.front().time-1e-12||t>original.back().time+1e-12)continue;
        auto it=std::upper_bound(original.begin(),original.end(),t,[](double value,const Row& row){return value<row.time;});
        double correction;
        if(it==original.begin())correction=original.front().value-original.front().original;
        else if(it==original.end())correction=original.back().value-original.back().original;
        else {auto& a=*(it-1);auto& b=*it;double fraction=(t-a.time)/(b.time-a.time);correction=(a.value-a.original)+fraction*((b.value-b.original)-(a.value-a.original));}
        rows[std::round(t*1e12)/1e12]={t,profile.thrust[i]+correction,profile.thrust[i]};
    }
    for(auto& row:rows) {scalar(logs,"thrust_output_time",row.second.time);scalar(logs,"thrust_output",row.second.value);scalar(logs,"original_thrust_output",row.second.original);}
    logs.metadata["thrust_altitude_correction_enabled"]=profile.altitude_correction;
}
}

Logs build_logs(Core& core,const RunConfig& c) {
    Logs logs;const auto& origin=c.launcher->site.ecef;const auto& ce=c.launcher->site.ned;
    logs.metadata["geoid_conversion_applied"]=bool(c.flight->height_datum);
    {logs.metadata["launch_altitude_m"]=c.launcher->origin[2];logs.metadata["surface_altitude_at_launch_m"]=c.surface->resolved_height(c.launcher->origin[0],c.launcher->origin[1]);
        logs.metadata["landing_altitude_m"]=c.surface->resolved_height(c.launcher->origin[0],c.launcher->origin[1]);logs.metadata["surface_model"]=c.surface->gsi?"gsi_dem":"flat";}
    struct LauncherRow {double time,tail,velocity,acceleration,thrust;State state;FlightDiagnostics diagnostic;};
    std::map<double,LauncherRow> launch;
    for(auto& segment:core.launcher)for(size_t i=0;i<segment->times.size();++i) {
        double t=segment->times[i];bool released=std::any_of(core.events.begin(),core.events.end(),[&](const FlightEvent& e){return e.code=="LAUNCH_CLEAR"&&t>=e.time;});if(released)continue;auto y=segment->states[i];double tail,velocity,acceleration,thrust;FlightDiagnostics d;
        if(y.size()==2) {auto on=c.launcher->diagnostics(fixed<2>(y),t);tail=on.position-c.launcher->lower_lug;velocity=on.velocity;acceleration=on.acceleration;thrust=on.thrust;
            y=rail_to_flight(t,y,c);d=body_diagnostic(y,t,c.flight);}
        else {auto on=c.tipoff_launcher->diagnostics(fixed<13>(y),t);tail=on.along-c.launcher->lower_lug;velocity=on.along_velocity;acceleration=on.along_acceleration;d=on.base;thrust=dot(d.thrust,c.flight->thrust_line(t).axis);}
        const auto row=core.evaluation->evaluate("launcher",t,0,Forces);if(row.status==Failed)throw NumericalError(row.error);if(row.status==Valid){const auto& a=POLARIS_QUANTITY("acceleration_eci");for(size_t j=0;j<3;++j)d.acceleration[j]=row.sample.at(a.offset+j);}
        launch[std::round(t*1e12)/1e12]={t,tail,velocity,acceleration,thrust,y,d};
    }
    for(auto& p:launch) {auto& row=p.second;
        {
            kinematics_row(logs,row.diagnostic.kin,origin,origin,ce,"launcher");
            vector(logs,"launcher_position",State{row.tail});vector(logs,"launcher_velocity",State{row.velocity});
            vector(logs,"launcher_acceleration",State{row.acceleration});
            scalar(logs,"launcher_tail_position",row.tail);scalar(logs,"launcher_upper_lug_position",row.tail+c.launcher->upper_lug);scalar(logs,"launcher_lower_lug_position",row.tail+c.launcher->lower_lug);
            vector(logs,"launcher_rail_position_ned",scale(c.launcher->axis,row.tail));vector(logs,"launcher_rail_velocity_ned",scale(c.launcher->axis,row.velocity));
        }
        body_fields(logs,row.diagnostic,row.state,*c.flight,"launcher_",row.thrust);
    }
    if(core.flight.empty())return logs;
    auto phases=core.flight;phases.insert(phases.end(),core.hard.begin(),core.hard.end());auto hard=concatenate(phases);
    std::vector<FlightDiagnostics> diagnostics;diagnostics.reserve(hard.time.size());
    for(size_t i=0;i<hard.time.size();++i) {
        auto model=hard.time[i]>=core.hard_separation-1e-12?c.detached_flight:c.flight;
        auto d=body_diagnostic(hard.states[i],hard.time[i],model);kinematics_row(logs,d.kin,origin,origin,ce,"hard");
        body_fields(logs,d,hard.states[i],*model,"");diagnostics.push_back(d);
    }
    thrust_output(logs,*c.flight->mass->engine);
    if(!core.soft.empty()&&!core.deployment_state.empty()) {
        Rows soft;std::vector<size_t> pre;
        for(size_t i=0;i<hard.time.size();++i)if(hard.time[i]<core.deployment-1e-12) {soft.time.push_back(hard.time[i]);soft.states.emplace_back(hard.states[i].begin(),hard.states[i].begin()+6);pre.push_back(i);}
        soft.time.push_back(core.deployment);soft.states.emplace_back(core.deployment_state.begin(),core.deployment_state.begin()+6);size_t common=soft.time.size();
        auto after=concatenate(core.soft);for(size_t i=0;i<after.time.size();++i)if(after.time[i]>core.deployment+1e-10){soft.time.push_back(after.time[i]);soft.states.push_back(after.states[i]);}
        auto boundary_flight=core.deployment>=core.hard_separation-1e-12?c.detached_flight:c.flight;
        auto boundary=body_diagnostic(core.deployment_state,core.deployment,boundary_flight);
        for(size_t i=0;i<soft.time.size();++i) {
            auto k=kine(soft.states[i],soft.time[i]);kinematics_row(logs,k,origin,origin,ce,"soft");
            double speed,q,mach,factor=0,cds=0,force=0;
            if(i<common) {auto& a=i+1<common?diagnostics[pre[i]].air:boundary.air;speed=a.speed;q=a.q;mach=a.mach;}
            else {auto atm=c.flight->wind->air.at(atmosphere_height(k.llh,c.flight->height_datum));auto air=sub(k.velocity_ned,c.flight->wind->at(std::max(0.,orthometric_height(k.llh,c.flight->height_datum)-c.flight->reference_altitude)));speed=norm(air);q=.5*atm[2]*speed*speed;mach=speed/atm[3];}
            {auto row=core.evaluation->evaluate("soft",soft.time[i],0,Forces|Orientation);if(row.status!=Valid)throw NumericalError("Recovery log evaluation failed");if(c.recovery.enabled)scalar(logs,"parachute_line_tension",row.sample.at(POLARIS_QUANTITY("line_tension").offset));
                if(i+1>=common){factor=row.sample.at(POLARIS_QUANTITY("canopy_factor").offset);cds=row.sample.at(POLARIS_QUANTITY("canopy_cds").offset);force=row.sample.value[CanopyDrag];}
                for(const auto& entry:std::array<std::pair<const char*,const char*>,2>{{{"parachute_quaternion","quaternion"},{"parachute_angular_velocity_body","angular_velocity_body"}}}){const auto& quantity=definition(entry.second);State v;for(size_t j=0;j<quantity.width;++j)v.push_back(row.sample.at(quantity.offset+j));vector(logs,entry.first,v);}}
            {
                scalar(logs,"parachute_airspeed",speed);scalar(logs,"parachute_dynamic_pressure",q);scalar(logs,"parachute_mach",mach);
                scalar(logs,"parachute_cds_factor",factor);scalar(logs,"parachute_effective_cds",cds);scalar(logs,"parachute_drag_force",force);
                scalar(logs,"parachute_mass",(soft.time[i]>=core.separation?c.detached_flight:c.flight)->mass->at(soft.time[i]).mass-(c.recovery.enabled&&soft.time[i]>=core.deployment?c.recovery.canopy_mass:0.));
            }
        }
        {logs.metadata["parachute_deploy_time_s"]=core.deployment;logs.metadata["trajectory_branch_common_sample_count"]=common;logs.metadata["trajectory_branch_predeployment_equal"]=true;}
    }
    for(bool soft:{false,true}) {
        auto rows=concatenate(soft?core.payload_soft:core.payload_hard);if(rows.time.empty())continue;
        auto reference=kine(rows.states[0],rows.time[0]).position_ecef;std::string mode=soft?"payload_soft":"payload";
        for(size_t i=0;i<rows.time.size();++i) {
            auto k=kine(rows.states[i],rows.time[i]);kinematics_row(logs,k,origin,reference,ce,mode);
            if(c.payload_flight){
                auto row=core.evaluation->evaluate(soft?"payload_soft":"payload_hard",rows.time[i],0,Forces|Orientation|MassEngine);
                if(row.status!=Valid)throw NumericalError("Payload rigid log evaluation failed");
                const auto& acceleration=POLARIS_QUANTITY("acceleration_ned");Vec3 a={row.sample.at(acceleration.offset),row.sample.at(acceleration.offset+1),row.sample.at(acceleration.offset+2)};
                vector(logs,soft?"payload_parachute_acceleration_ned":"payload_acceleration_ned",a);
                auto prefix=soft?std::string("payload_parachute_"):std::string("payload_");
                for(const char* id:{"mass","cg_tail","thrust","fuel_mass","oxidizer_mass"})scalar(logs,prefix+id,row.sample.at(definition(id).offset));
                for(const char* id:{"quaternion","angular_velocity_body","inertia"}){const auto& d=definition(id);State v;for(size_t j=0;j<d.width;++j)v.push_back(row.sample.at(d.offset+j));vector(logs,prefix+id,v);}
                if(soft){scalar(logs,"payload_parachute_cds_factor",row.sample.at(POLARIS_QUANTITY("canopy_factor").offset));scalar(logs,"payload_parachute_effective_cds",row.sample.at(POLARIS_QUANTITY("canopy_cds").offset));}
                continue;
            }

        }
    }
    return logs;
}
Data::Object summarize(Core& core,const RunConfig& config){
    Data::Object result;std::map<std::string,double> events;
    static const std::map<std::string,std::string> event_keys={{"LAUNCH_CLEAR","launch_clear_time_s"},{"APOGEE","apogee_time_s"},{"PARACHUTE_1_DEPLOY","parachute_deploy_time_s"},{"PAYLOAD_HARD_LANDING","payload_hard_landing_time_s"},{"PAYLOAD_SOFT_LANDING","payload_soft_landing_time_s"}};
    for(const auto& event:core.events){if(event.code=="HARD_LANDING"||event.code=="SOFT_LANDING")events[event.source=="parachute"?"soft_landing_time_s":"hard_landing_time_s"]=event.time;else {auto found=event_keys.find(event.code);if(found!=event_keys.end())events[found->second]=event.time;}}
    for(const char* key:{"launch_clear_time_s","apogee_time_s","hard_landing_time_s","soft_landing_time_s","parachute_deploy_time_s"})if(events.count(key))result[key]=events.at(key);
    auto transition=core.diagnostics.find("launch_clear_transition");
    if(transition!=core.diagnostics.end()){const auto* values=std::get_if<Data::Object>(&transition->second.value);if(values)for(const auto& key:std::vector<std::pair<const char*,const char*>>{{"velocity_m_s","launch_clear_velocity_m_s"},{"cg_acceleration_m_s2","launch_clear_acceleration_m_s2"}}){auto v=values->find(key.first);if(v!=values->end())result[key.second]=v->second;}}
    auto hard=core.flight;hard.insert(hard.end(),core.hard.begin(),core.hard.end());
    struct Point{double time=0;const State* state=nullptr;};
    auto nearest=[](const auto& segments,double time){Point best;double distance=INFINITY;for(const auto& segment:segments)for(size_t i=0;i<segment->times.size();++i){double t=segment->times[i],d=std::abs(t-time);if(d<distance||(best.state&&std::abs(t-best.time)<=1e-12)){best={t,&segment->states[i]};distance=d;}}return best;};
    const auto& origin=config.launcher->site.ecef;const auto& rotation=config.launcher->site.ned;
    if(!hard.empty()){
        if(events.count("apogee_time_s")){auto p=nearest(hard,events.at("apogee_time_s"));auto k=kine(*p.state,p.time);auto model=p.time>=core.hard_separation-1e-12?config.detached_flight:config.flight;Quat q={(*p.state)[9],(*p.state)[10],(*p.state)[11],(*p.state)[12]};auto air=air_data(k,ned_to_body(q),model->wind,model->reference_altitude,model->height_datum);auto displacement=mul(rotation,sub(k.position_ecef,origin));result["apogee_altitude_m"]=k.llh[2];result["apogee_latitude_deg"]=k.llh[0];result["apogee_longitude_deg"]=k.llh[1];result["apogee_downrange_m"]=std::hypot(displacement[0],displacement[1]);result["apogee_air_velocity_m_s"]=air.speed;}
        else result["maximum_observed_altitude_m"]=0.; // continuous_summary supplies the dense extremum.
    }
    auto landing=[&](const std::string& scope,const auto& segments){auto found=events.find(scope+"_landing_time_s");if(found==events.end()||segments.empty())return;auto p=nearest(segments,found->second);auto k=kine(*p.state,p.time);auto displacement=mul(rotation,sub(k.position_ecef,origin));result[scope+"_landing_time_s"]=found->second;result[scope+"_landing_latitude_deg"]=k.llh[0];result[scope+"_landing_longitude_deg"]=k.llh[1];result[scope+"_landing_altitude_m"]=k.llh[2];auto& v=k.velocity_ned;result[scope+"_landing_velocity_m_s"]=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);result[scope+"_landing_downrange_m"]=std::hypot(displacement[0],displacement[1]);};
    landing("hard",hard);landing("soft",core.soft);landing("payload_hard",core.payload_hard);landing("payload_soft",core.payload_soft);
    // Preserve trajectory validation, without constructing and discarding sampled log columns.
    Data::Array invalid;
    auto below=[&](const State& state,double time){if(config.cancel&&config.cancel())throw Cancelled();auto k=kine(state,time);return !std::isfinite(k.llh[0])||!std::isfinite(k.llh[1])||!std::isfinite(k.llh[2])||k.llh[2]<config.surface->resolved_height(k.llh[0],k.llh[1])-.001;};
    auto bad=[&](const auto& segments,double before=INFINITY){for(const auto& segment:segments)for(size_t i=0;i<segment->times.size();++i){double t=segment->times[i];if(!(t<before)||!below(segment->states[i],t))continue;
        // A landing is the first event-grid point past the surface (spec 1.312), so the last event step of a segment may end below it.
        double previous=std::max(segment->times.front(),segment->end_time-config.min_time_step_s*(1+1e-6));
        if(!(t>previous)||below(segment->at(previous),previous))return true;}return false;};
    auto record=[&](const char* key,bool failed){if(failed)invalid.emplace_back(std::string("Invalid trajectory: ")+key+" contains non-finite or below-ground positions");};
    record("pos_llh",bad(hard));if(!core.soft.empty())record("pos_descent_llh",bad(hard,core.deployment-1e-12)||(!core.deployment_state.empty()&&below(core.deployment_state,core.deployment))||bad(core.soft));record("payload_pos_llh",bad(core.payload_hard));record("payload_pos_descent_llh",bad(core.payload_soft));core.diagnostics["invalid_trajectories"]=std::move(invalid);return result;
}
}
