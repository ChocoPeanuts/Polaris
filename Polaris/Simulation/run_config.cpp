#include "Output/io.hpp"
#include <cmath>
#include <set>
namespace polaris::app {
namespace {
void object(const Json& j,const char* name){if(!j.is_object())throw std::invalid_argument(std::string(name)+" must be an object");}
double number(const Json& j,const char* key){const auto& v=j.at(key);if(!v.is_number()||!std::isfinite(v.get<double>()))throw std::invalid_argument(std::string(key)+" must be a finite number");return v.get<double>();}
bool boolean(const Json& j,const char* key){if(!j.at(key).is_boolean())throw std::invalid_argument(std::string(key)+" must be boolean");return j.at(key).get<bool>();}
State values(const Json& j,const char* key){State out;for(const auto& v:j.at(key)){if(!v.is_number()||!std::isfinite(v.get<double>()))throw std::invalid_argument(std::string(key)+" must contain finite numbers");out.push_back(v.get<double>());}if(!j.at(key).is_array())throw std::invalid_argument(std::string(key)+" must be an array");return out;}
Vec3 vector(const Json& j,const char* key){auto v=values(j,key);if(v.size()!=3)throw std::invalid_argument(std::string(key)+" must have three components");return {v[0],v[1],v[2]};}
void positive(double v,const char* name,bool zero=false){if(!std::isfinite(v)||(zero?v<0:v<=0))throw std::invalid_argument(std::string(name)+" outside positive range");}
void mode(const std::string& value,std::initializer_list<const char*> allowed,const char* name){for(auto s:allowed)if(value==s)return;throw std::invalid_argument(std::string("Invalid mode: ")+name);}
Curve curve(const Json& j){if(j.is_number())return Curve(j.get<double>());object(j,"curve");return Curve(values(j,"knots"),values(j,"values"));}
std::shared_ptr<Wind> wind(const Json& j){if(j.is_null())return std::make_shared<Wind>(State{0},State{0},State{0});object(j,"wind");auto w=std::make_shared<Wind>(values(j,"heights"),values(j,"north"),values(j,"east"));
    if(auto air=j.find("air");air!=j.end())w->air=Atmosphere(number(*air,"altitude"),number(*air,"temperature"),number(*air,"pressure"));return w;}
std::shared_ptr<GeoidGrid> grid(const Json& j){object(j,"grid");auto r=number(j,"rows"),c=number(j,"columns");if(r<2||c<2||r>100000||c>100000||std::floor(r)!=r||std::floor(c)!=c)throw std::invalid_argument("Invalid grid dimensions");return std::make_shared<GeoidGrid>(number(j,"north"),number(j,"west"),number(j,"latitude_step"),number(j,"longitude_step"),size_t(r),size_t(c),values(j,"values"));}
std::shared_ptr<MassModel> mass(const Json& j){
    object(j,"mass");const auto& e=j.at("engine");object(e,"engine");
    double f0=number(e,"initial_fuel"),f1=number(e,"final_fuel"),o0=number(e,"initial_oxidizer"),o1=number(e,"final_oxidizer");
    positive(f0,"initial_fuel",true);positive(f1,"final_fuel",true);positive(o0,"initial_oxidizer",true);positive(o1,"final_oxidizer",true);
    if(f1>f0||o1>o0)throw std::invalid_argument("Final propellant exceeds initial propellant");
    positive(number(e,"exit_area"),"exit_area",true);positive(number(e,"reference_pressure"),"reference_pressure");
    auto engine=std::make_shared<Engine>(values(e,"times"),values(e,"thrust"),values(e,"fuel_rate"),values(e,"oxidizer_rate"),values(e,"cumulative_fuel"),values(e,"cumulative_oxidizer"),f0,f1,o0,o1,boolean(e,"altitude_correction"),number(e,"exit_area"),number(e,"reference_pressure"));
    if(engine->times.front()!=0)throw std::invalid_argument("Engine time must start at zero");
    if(e.contains("enabled"))engine->enabled=boolean(e,"enabled");
    // Resolved tables must retain component mass closure and cannot introduce
    // negative flow. Signed applied thrust itself is valid.
    auto closure=[](const State& t,const State& rate,const State& sum,double used){
        if(sum.front()!=0)throw std::invalid_argument("Cumulative consumption must start at zero");
        for(size_t i=0;i<rate.size();++i){if(rate[i]<0)throw std::invalid_argument("Negative mass flow");
            if(i){double expected=sum[i-1]+.5*(rate[i-1]+rate[i])*(t[i]-t[i-1]);if(std::abs(sum[i]-expected)>1e-10*std::max(1.,std::abs(expected)))throw std::invalid_argument("Inconsistent cumulative consumption");}}
        if(std::abs(sum.back()-used)>1e-10*std::max(1.,std::abs(used)))throw std::invalid_argument("Propellant mass closure mismatch");
    };
    closure(engine->times,engine->fuel_rate,engine->cumulative_fuel,f0-f1);closure(engine->times,engine->oxidizer_rate,engine->cumulative_oxidizer,o0-o1);
    auto inertia=vector(j,"dry_inertia");for(double v:inertia)positive(v,"dry_inertia");
    double dry=number(j,"dry_mass");positive(dry,"dry_mass");bool fi=boolean(j,"includes_fuel"),oi=boolean(j,"includes_oxidizer");
    positive(dry-(fi?f0:0)-(oi?o0:0),"structural_mass");positive(number(j,"payload_mass"),"payload_mass",true);
    positive(number(j,"fuel_roll_unit"),"fuel_roll_unit",true);positive(number(j,"fuel_pitch_unit"),"fuel_pitch_unit",true);positive(number(j,"exit_diameter"),"exit_diameter",true);
    auto result=std::make_shared<MassModel>(engine,dry,number(j,"dry_cg"),inertia,number(j,"fuel_cg"),number(j,"oxidizer_filled_cg"),number(j,"oxidizer_port"),number(j,"fuel_roll_unit"),number(j,"fuel_pitch_unit"),number(j,"exit_diameter"),fi,oi,number(j,"payload_mass"),number(j,"payload_cg"));
    if(j.contains("payload_inertia")){result->payload_inertia=vector(j,"payload_inertia");for(double v:result->payload_inertia)positive(v,"payload inertia",true);}
    return result;
}
std::shared_ptr<Flight> flight(const Json& j,const std::shared_ptr<HeightDatum>& datum){
    object(j,"flight");positive(number(j,"area"),"area");positive(number(j,"length"),"length");
    auto damping=[&](const char* key){auto c=curve(j.at(key));for(double v:c.values)if(!(v<=0))throw std::invalid_argument("Damping derivative must be nonpositive");return c;};
    auto a=vector(j,"thrust_axis");if(std::abs(norm(a)-1)>1e-10)throw std::invalid_argument("Resolved thrust axis must be a unit vector");
    auto f=std::make_shared<Flight>(mass(j.at("mass")),wind(j.at("wind")),curve(j.at("cd")),curve(j.at("cna")),curve(j.at("cp")),number(j,"area"),number(j,"length"),damping("clp"),damping("cmq"),damping("cnr"),number(j,"reference_altitude"),a);f->height_datum=datum;
    f->shaped=j.value("shape",false);
    if(j.contains("jet_relief"))f->jet_relief=curve(j.at("jet_relief"));
    if(j.contains("fin_asymmetry"))for(const auto& q:j.at("fin_asymmetry")){object(q,"fin asymmetry");const double twice=2*number(q,"azimuth_rad");f->asymmetry.push_back({curve(q.at("cna")),number(q,"cp"),number(q,"arm"),std::cos(twice),std::sin(twice)});}
    if(j.contains("thrust_point"))f->thrust_point=vector(j,"thrust_point");
    if(j.contains("gimbal")){const auto& q=j.at("gimbal");object(q,"gimbal");auto angles=q.at("angles_deg").get<State>();if(angles.size()!=2||!std::isfinite(angles[0])||!std::isfinite(angles[1]))throw std::invalid_argument("Invalid gimbal");
        f->gimbal=std::make_shared<Gimbal>(Gimbal{number(q,"pivot"),{vector(q,"axis"),vector(q,"point")},{angles[0]*(pi/180),angles[1]*(pi/180)}});const auto line=f->gimbal->line(0);f->thrust_axis=line.axis;f->thrust_point=line.point;}
    if(j.contains("control_fins"))for(const auto& q:j.at("control_fins")){object(q,"control fins");auto azimuths=q.at("azimuths_rad").get<State>(),angles=q.at("angles_deg").get<State>();if(azimuths.empty()||azimuths.size()!=angles.size())throw std::invalid_argument("Invalid control fins");
        auto fins=std::make_shared<ControlFins>(ControlFins{curve(q.at("cna")),number(q,"cp"),number(q,"radius"),{},number(q,"area"),boolean(q,"payload"),q.at("set").get<std::string>(),{}});positive(fins->radius,"control fin CP radius",true);positive(fins->area,"control fin area");
        for(size_t i=0;i<angles.size();++i){double angle=angles[i]*(pi/180);if(!std::isfinite(angle)||!std::isfinite(azimuths[i]))throw std::invalid_argument("Invalid control fins");fins->fins.push_back({std::cos(azimuths[i]),std::sin(azimuths[i]),std::sin(angle),std::cos(angle)});}f->fins.push_back(std::move(fins));}
    return f;
}
}
std::shared_ptr<MassModel> read_mass_model(const Json& j){return mass(j);}
Curve read_curve(const Json& j){return curve(j);}
RunConfig read_run_config(const Json& j,const TileLoader& tiles){
    object(j,"run config");
    RunConfig c;const auto& s=j.at("solver");object(s,"solver");std::set<std::string> known;
#define NUMBER(name) known.insert(#name);if(s.contains(#name))c.name=number(s,#name)
#define BOOLEAN(name) known.insert(#name);if(s.contains(#name))c.name=boolean(s,#name)
#define STRING(name) known.insert(#name);if(s.contains(#name))c.name=s.at(#name).get<std::string>()
    NUMBER(azimuth_deg);NUMBER(elevation_deg);NUMBER(roll_deg);BOOLEAN(tipoff_enabled);BOOLEAN(forced_end_enabled);
    NUMBER(time_step_s);NUMBER(min_time_step_s);NUMBER(output_step_s);NUMBER(relative_tolerance);NUMBER(position_absolute_tolerance_m);NUMBER(velocity_absolute_tolerance_m_s);
    NUMBER(angular_rate_absolute_tolerance_rad_s);NUMBER(quaternion_absolute_tolerance);NUMBER(tipoff_position_absolute_tolerance_m);NUMBER(tipoff_velocity_absolute_tolerance_m_s);
    NUMBER(end_time_s);NUMBER(hard_landing_speed_m_s);NUMBER(parachute_cds_m2);NUMBER(parachute_inflation_time_s);NUMBER(parachute_timer_after_ignition_s);NUMBER(parachute_deployment_timing_offset_s);STRING(parachute_deployment_mode);
    BOOLEAN(second_parachute_enabled);NUMBER(second_parachute_cds_m2);NUMBER(second_parachute_timer_after_first_s);NUMBER(second_parachute_inflation_time_s);NUMBER(second_parachute_open_altitude_m);NUMBER(second_parachute_deployment_timing_offset_s);STRING(second_parachute_mode);
    STRING(payload_separation_mode);STRING(payload_parachute_mode);BOOLEAN(payload_parachute_enabled);NUMBER(payload_separation_timer_after_ignition_s);NUMBER(payload_parachute_cds_m2);NUMBER(payload_parachute_inflation_time_s);NUMBER(payload_parachute_timer_after_separation_s);NUMBER(payload_parachute_open_altitude_m);
    BOOLEAN(payload_second_parachute_enabled);NUMBER(payload_second_parachute_cds_m2);NUMBER(payload_second_parachute_timer_after_first_s);NUMBER(payload_second_parachute_inflation_time_s);NUMBER(payload_second_parachute_open_altitude_m);NUMBER(payload_second_parachute_deployment_timing_offset_s);STRING(payload_second_parachute_mode);
#undef NUMBER
#undef BOOLEAN
#undef STRING
    for(auto it=s.begin();it!=s.end();++it)if(!known.count(it.key()))throw std::invalid_argument("Unknown solver field: "+it.key());
    if(c.elevation_deg<0||c.elevation_deg>90)throw std::invalid_argument("Elevation outside [0,90]");
    if(!(c.min_time_step_s>0&&c.min_time_step_s<=c.time_step_s))throw std::invalid_argument("Minimum time step outside (0, time step]");
    for(double v:{c.time_step_s,c.output_step_s,c.relative_tolerance,c.position_absolute_tolerance_m,c.velocity_absolute_tolerance_m_s,c.angular_rate_absolute_tolerance_rad_s,c.quaternion_absolute_tolerance,c.tipoff_position_absolute_tolerance_m,c.tipoff_velocity_absolute_tolerance_m_s,c.end_time_s,c.hard_landing_speed_m_s})positive(v,"solver positive value");
    for(double v:{c.parachute_cds_m2,c.parachute_inflation_time_s,c.parachute_timer_after_ignition_s,c.second_parachute_cds_m2,c.second_parachute_timer_after_first_s,c.second_parachute_inflation_time_s,c.second_parachute_open_altitude_m,c.payload_separation_timer_after_ignition_s,c.payload_parachute_cds_m2,c.payload_parachute_inflation_time_s,c.payload_parachute_timer_after_separation_s,c.payload_parachute_open_altitude_m,c.payload_second_parachute_cds_m2,c.payload_second_parachute_timer_after_first_s,c.payload_second_parachute_inflation_time_s,c.payload_second_parachute_open_altitude_m})positive(v,"solver nonnegative value",true);
    mode(c.parachute_deployment_mode,{"off","apogee","timer","sil"},"parachute_deployment");mode(c.second_parachute_mode,{"timer","altitude","absolute_altitude","sil"},"second_parachute");mode(c.payload_separation_mode,{"apogee","timer"},"payload_separation");mode(c.payload_parachute_mode,{"off","apogee","timer","altitude","absolute_altitude","sil"},"payload_parachute");mode(c.payload_second_parachute_mode,{"timer","altitude","absolute_altitude"},"payload_second_parachute");
    std::shared_ptr<HeightDatum> datum;
    if(j.contains("height_datum")&&!j.at("height_datum").is_null()){const auto& d=j.at("height_datum");datum=std::make_shared<HeightDatum>(grid(d.at("geoid")),grid(d.at("correction")));}
    c.flight=flight(j.at("flight"),datum);c.detached_flight=flight(j.at("detached_flight"),datum);
    auto recovery=[](const Json& r,RecoverySettings& s,const std::string& mode,double cds,std::initializer_list<std::shared_ptr<Flight>> bodies){
        object(r,"recovery");s.enabled=boolean(r,"enabled");if(!s.enabled)return;
        s.canopy_mass=number(r,"canopy_mass");s.canopy_diameter=number(r,"canopy_diameter");s.line_length=number(r,"line_length");s.stiffness=number(r,"stiffness");s.damping=number(r,"damping");s.attachment=vector(r,"attachment");
        for(double v:{s.canopy_mass,s.canopy_diameter,s.line_length,s.stiffness})if(v<=0)throw std::invalid_argument("#LOC_Recovery_Error_Positive");if(s.damping<0)throw std::invalid_argument("#LOC_Recovery_Error_Damping");
        if(mode=="off"||cds<=0)throw std::invalid_argument("#LOC_Recovery_Error_MainRequired");
        if(s.attachment[2]<0||s.attachment[2]>(*bodies.begin())->length)throw std::invalid_argument("#LOC_Recovery_Error_Attachment");
        for(const auto& f:bodies){auto m=f->mass;double structural=m->dry_mass-(m->includes_fuel?m->engine->initial_fuel:0)-(m->includes_oxidizer?m->engine->initial_oxidizer:0);if(s.canopy_mass>=structural)throw std::invalid_argument("#LOC_Recovery_Error_Mass");}
        for(const auto& f:bodies)for(double t:f->mass->engine->times)for(int side:{-1,1})recovery_mass_properties(*f,s,t,side);};
    if(j.contains("recovery"))recovery(j.at("recovery"),c.recovery,c.parachute_deployment_mode,c.parachute_cds_m2,{c.flight,c.detached_flight});
    const auto& l=j.at("launcher");object(l,"launcher");auto axis=vector(l,"axis");if(std::abs(norm(axis)-1)>1e-10)throw std::invalid_argument("Resolved rail axis must be a unit vector");
    double az=c.azimuth_deg*pi/180,el=c.elevation_deg*pi/180;Vec3 expected_axis={std::cos(az)*std::cos(el),std::sin(az)*std::cos(el),-std::sin(el)};
    if(norm(sub(axis,expected_axis))>1e-10)throw std::invalid_argument("Rail axis does not match solver angles");
    positive(number(l,"rail"),"rail");positive(number(l,"area"),"area");auto origin=vector(l,"origin");if(origin[0]<-90||origin[0]>90||origin[1]<-180||origin[1]>180)throw std::invalid_argument("Invalid origin coordinate");
    c.launcher=std::make_shared<Launcher>(mass(l.at("mass")),wind(l.at("wind")),origin,axis,number(l,"rail"),number(l,"upper_lug"),number(l,"lower_lug"),number(l,"area"),curve(l.at("cd")),number(l,"reference_altitude"));c.launcher->height_datum=datum;c.launcher->thrust_axial=c.flight->thrust_axis[2];c.launcher->fins=c.flight->fins;c.launcher->gimbal=c.flight->gimbal;if(l.contains("jet_relief"))c.launcher->jet_relief=curve(l.at("jet_relief"));
    // The lower lug rests at the launch point and must not lie ahead of the upper lug (positions beyond the body are
    // rejected when the request converts them to the tail reference).
    if(c.launcher->lower_lug>c.launcher->upper_lug||(c.tipoff_enabled&&c.launcher->upper_lug<=c.launcher->lower_lug))throw std::invalid_argument("#LOC_Input_LugOrder");
    c.surface=std::make_shared<Surface>();c.surface->height_datum=datum;const auto& surface=j.at("surface");
    if(surface.at("mode")=="gsi"){if(!tiles)throw std::invalid_argument("GSI terrain requires a native tile provider");c.surface->gsi=true;c.surface->load_tile=tiles;}
    else if(surface.at("mode")!="flat")throw std::invalid_argument("Invalid surface mode");c.surface->altitude=number(surface,"altitude");
    if(c.tipoff_enabled){const auto& t=j.at("tipoff");positive(number(t,"frequency"),"frequency");positive(number(t,"damping"),"damping",true);c.tipoff_launcher=std::make_shared<Tipoff>(c.flight,origin,axis,number(l,"rail"),number(l,"lower_lug"),number(t,"frequency"),number(t,"damping"));}
    if(j.contains("payload_flight")){
        c.payload_flight=flight(j.at("payload_flight"),datum);
        c.payload_ignition_delay_s=number(j,"payload_ignition_delay_s");positive(c.payload_ignition_delay_s,"payload ignition delay",true);
        if(j.contains("payload_parachute_timing_offset_s"))c.payload_parachute_timing_offset_s=number(j,"payload_parachute_timing_offset_s");
        c.payload_separation_velocity_m_s=vector(j,"payload_separation_velocity_m_s");
        if(j.contains("payload_recovery"))recovery(j.at("payload_recovery"),c.payload_recovery,c.payload_parachute_mode,c.payload_parachute_cds_m2,{c.payload_flight});
    }
    if(c.payload_parachute_enabled&&!c.payload_flight)throw std::invalid_argument("Payload recovery requires a payload");
    return c;
}
}
