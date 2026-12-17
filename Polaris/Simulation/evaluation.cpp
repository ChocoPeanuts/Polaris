#include "evaluation.hpp"
#include "solver.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <unordered_map>
namespace polaris {
const std::vector<QuantityDefinition>& quantity_registry(){
    static const auto registry=[]{
        std::vector<QuantityDefinition> r;size_t offset=0;
        auto add=[&](std::string id,std::string name,std::string unit,std::string frame,size_t width,unsigned mask,std::string requires,std::string phases,std::string undefined){
            size_t base=offset;r.push_back({id,name,unit,frame,width==1?"scalar":"vector",requires,phases,undefined,base,width,mask});offset+=width;
            r.back().has_norm=width==3&&id!="position_llh"&&id!="attitude";
            if(width>1){const char* axes=width==4?"xyzw":"xyz";
                for(size_t i=0;i<width;++i)r.push_back({id+"."+axes[i],name+" component "+axes[i],id=="position_llh"?(i==2?"m":"deg"):unit,frame,"component",requires,phases,undefined,base+i,1,mask});
                if(width==3&&id!="position_llh"&&id!="attitude")r.push_back({id+".norm",name+" magnitude",unit,frame,"norm",requires,phases,undefined,offset++,1,mask});
            }
        };
        const char* primary[]={"airspeed","mach","dynamic_pressure","groundspeed","alpha","acceleration","canopy_drag","altitude","press_air","eci_speed"};
        const char* names[]={"Air-relative speed","Mach number","Dynamic pressure","Ground-relative speed","Signed angle of attack","Free-model acceleration magnitude","Quasi-steady canopy drag","Ellipsoid altitude","Static pressure","Inertial speed"};
        const char* units[]={"m/s","1","Pa","m/s","rad","m/s^2","N","m","Pa","m/s"};
        for(size_t i=0;i<QuantityCount;++i)add(primary[i],names[i],units[i],i==ECISpeed||i==Acceleration?"ECI":i==Alpha?"BODY":"scalar",1,1u<<i,"state + phase diagnostic",i==Alpha?"rigid":i==CanopyDrag?"parachute":"all",i==Alpha?"translation-only has no attitude":i==CanopyDrag?"not a canopy phase":"non-finite model result");
        auto scalar=[&](const char* id,const char* name,const char* unit,unsigned group,const char* phases="all",const char* undefined="non-finite model result"){add(id,name,unit,"scalar",1,group,"state + phase model",phases,undefined);};
        auto vector=[&](const char* id,const char* name,const char* unit,const char* frame,unsigned group,const char* phases="all",size_t n=3){add(id,name,unit,frame,n,group,"state + phase model",phases,"absent in this phase");};
        scalar("time","Elapsed time","s",0);
        vector("position_eci","CG position","m","ECI",Coordinates);vector("position_ecef","CG position","m","ECEF",Coordinates);
        vector("position_llh","CG latitude longitude altitude","deg,deg,m","LLH",Coordinates);
        vector("position_ned","CG displacement from launch origin","m","launch NED",Coordinates);
        scalar("downrange","Horizontal distance from the launch point in launch NED","m",Coordinates);
        vector("velocity_eci","Inertial velocity","m/s","ECI",Coordinates);vector("velocity_ecef","Ground-relative velocity","m/s","ECEF",Coordinates);
        vector("velocity_ned","Ground-relative velocity","m/s","local NED",Coordinates);
        vector("wind_ned","Wind velocity","m/s","local NED",Atmospheric);
        vector("air_velocity_ned","Air-relative velocity","m/s","local NED",Atmospheric);
        vector("air_velocity_body","Air-relative velocity","m/s","BODY",Atmospheric,"rigid");
        scalar("temperature","Temperature","K",Atmospheric);scalar("density","Density","kg/m^3",Atmospheric);scalar("sound_speed","Sound speed","m/s",Atmospheric);
        scalar("beta","Signed sideslip angle","rad",Atmospheric,"rigid","translation-only has no attitude");
        vector("quaternion","Rotation NED to BODY","1","xyzw",Orientation,"rigid",4);
        vector("angular_velocity_body","Body angular velocity relative to ECI","rad/s","BODY",Orientation,"rigid");
        vector("angular_velocity_ned","Body angular velocity relative to NED","rad/s","BODY",Orientation,"rigid");
        vector("attitude","Azimuth elevation roll","deg","Euler",Orientation,"rigid");
        for(auto id:{"mass","dry_mass","fuel_mass","oxidizer_mass","propellant_mass"})scalar(id,id,"kg",MassEngine,id==std::string("mass")?"all":"rigid or attached-body parachute","no propulsion mass model");
        for(auto id:{"cg_tail","propellant_cg_tail","oxidizer_cg_tail","cp_tail"})scalar(id,id,"m",id==std::string("cp_tail")?Forces:MassEngine,id==std::string("cp_tail")?"rigid":"rigid or attached-body parachute","no applicable geometry model");
        vector("inertia","BODY diagonal inertia (principal only when products vanish)","kg*m^2","BODY",MassEngine,"rigid or attached-body parachute");
        vector("inertia_rate","Positive fuel-depletion inertia proxy (not full signed tensor derivative)","kg*m^2/s","BODY",MassEngine,"rigid or attached-body parachute");
        for(auto id:{"fuel_flow","oxidizer_flow","propellant_flow"})scalar(id,id,"kg/s",MassEngine,"rigid or attached-body parachute","no propulsion model");
        scalar("original_thrust","Reference-pressure thrust","N",MassEngine,"rigid");
        scalar("thrust","Pressure-corrected thrust","N",MassEngine,"rigid");
        scalar("isp","Specific impulse","s",MassEngine,"rigid","propellant flow <= 1e-12 kg/s");
        scalar("engine_active","Engine table activity","1",MassEngine,"rigid or attached-body parachute","no propulsion model");
        scalar("pressure_active","Nozzle pressure correction activity","1",MassEngine,"rigid or attached-body parachute","no propulsion model");
        for(auto id:{"acceleration_eci","acceleration_ned"})vector(id,"Free-model kinematic acceleration","m/s^2",id==std::string("acceleration_eci")?"ECI":"local NED",Forces);
        vector("acceleration_body","Free-model kinematic acceleration","m/s^2","BODY",Forces,"rigid");
        vector("specific_acceleration_eci","Non-gravitational acceleration","m/s^2","ECI",Forces);
        vector("gravity_ned","Gravity","m/s^2","local NED",Forces);
        vector("force_body","Thrust plus aerodynamic force","N","BODY",Forces,"rigid");
        vector("aero_body","Aerodynamic force","N","BODY",Forces,"rigid");
        vector("aero_wind","Aerodynamic force","N","WIND",Forces,"rigid");
        for(auto id:{"moment_aero","moment_aero_damping","moment_jet_damping","moment_total"})vector(id,id,"N*m","BODY",Forces,"rigid");
        vector("angular_acceleration_body","Free-model angular acceleration","rad/s^2","BODY",Forces,"rigid");
        scalar("drag","Axial aerodynamic force magnitude","N",Forces,"rigid");scalar("normal","Lateral aerodynamic force magnitude","N",Forces,"rigid");
        scalar("fst","Static stability fraction of length","%",Forces,"rigid");
        vector("drag_ned","Translation drag force","N","local NED",Forces,"translation");
        scalar("canopy_factor","First canopy inflation fraction","1",Forces,"parachute");
        scalar("canopy_cds","Combined effective canopy CdS","m^2",Forces,"parachute");
        scalar("line_tension","Suspension-line tension","N",Forces,"coupled recovery");
        scalar("line_length","Suspension-line length","m",Forces,"coupled recovery");
        scalar("line_extension","Suspension-line extension","m",Forces,"coupled recovery");
        scalar("line_extension_rate","Line length rate (signed)","m/s",Forces,"coupled recovery");
        scalar("line_inclination","Line angle from local upward vertical","deg",Forces,"coupled recovery");
        scalar("body_line_angle","Angle between body nose axis and suspension line","deg",Forces,"coupled recovery");
        scalar("line_elastic_energy","Elastic line energy","J",Forces,"coupled recovery");
        scalar("line_dissipation","Line dissipation rate","W",Forces,"coupled recovery");
        scalar("canopy_airspeed","Canopy airspeed","m/s",Atmospheric,"coupled recovery");
        vector("cg_body","Body CG from tail origin","m","BODY",MassEngine,"rigid");
        vector("inertia_products","Inertia tensor off-diagonal entries XY XZ YZ","kg*m^2","BODY",MassEngine,"coupled recovery");
        vector("line_force_body","Line force on vehicle","N","BODY",Forces,"coupled recovery");
        vector("line_moment_body","Line torque on vehicle CG","N*m","BODY",Forces,"coupled recovery");
        vector("canopy_velocity_ned","Canopy ground-relative velocity","m/s","local NED",Coordinates,"coupled recovery");
        vector("canopy_acceleration_eci","Canopy inertial acceleration","m/s^2","ECI",Forces,"coupled recovery");
        vector("canopy_air_velocity_ned","Canopy air-relative velocity","m/s","local NED",Atmospheric,"coupled recovery");
        vector("canopy_relative_body","Canopy displacement from vehicle CG","m","BODY",Coordinates,"coupled recovery");
        vector("canopy_position_eci","Canopy position","m","ECI",Coordinates,"coupled recovery");
        vector("canopy_velocity_eci","Canopy velocity","m/s","ECI",Coordinates,"coupled recovery");
        vector("attachment_position_eci","Attachment position","m","ECI",Coordinates,"coupled recovery");
        vector("constrained_acceleration_eci","Tipoff constrained acceleration","m/s^2","ECI",Constraint,"tipoff");
        vector("constraint_reaction_eci","Tipoff constraint reaction","N","ECI",Constraint,"tipoff");
        scalar("tail_position","Tail travel on rail","m",Constraint,"rail");
        scalar("tail_velocity","Tail velocity on rail","m/s",Constraint,"rail");
        scalar("tail_acceleration","Tail acceleration under phase constraint","m/s^2",Constraint,"rail");
        scalar("contact_reaction","Axial contact reaction","N",Constraint,"rail");
        scalar("upper_lug_position","Upper lug travel on rail","m",Constraint,"rail");
        scalar("lower_lug_position","Lower lug travel on rail","m",Constraint,"rail");
        scalar("altitude_msl","Orthometric altitude above mean sea level","m",Coordinates|HeightReferences);
        scalar("height_above_launch","Ellipsoid altitude relative to launch point","m",Coordinates|HeightReferences);
        scalar("height_agl","Vertical clearance above local terrain","m",Coordinates|TerrainClearance);
        // Output-only quantities are appended so the offsets above stay fixed.
        vector("specific_force_body","Non-gravitational acceleration","m/s^2","BODY",Forces,"rigid");
        scalar("alpha_total","Angle between body nose axis and airflow","rad",Atmospheric,"rigid","zero airspeed or translation-only");
        scalar("aero_drag","Aerodynamic force opposite to the airflow","N",Forces,"rigid");
        for(auto id:{"tvc_x_angle","tvc_y_angle"})scalar(id,"Gimbal angle of the thrust line","rad",Orientation,"rigid","no gimbal");
        for(auto id:{"fin_1_angle","fin_2_angle","fin_3_angle","fin_4_angle"})scalar(id,"Control fin deflection","rad",Orientation,"rigid","no such control fin");
        for(auto id:{"payload_fin_1_angle","payload_fin_2_angle","payload_fin_3_angle","payload_fin_4_angle"})scalar(id,"Payload control fin deflection","rad",Orientation,"rigid","no such control fin");
        return r;
    }();return registry;
}
const QuantityDefinition& definition(std::string_view name){
    static const auto lookup=[] {std::unordered_map<std::string_view,size_t> m;const auto& r=quantity_registry();m.reserve(r.size());for(size_t i=0;i<r.size();++i)m.emplace(r[i].id,i);return m;}();
    auto i=lookup.find(name);if(i==lookup.end())throw std::invalid_argument("unsupported dense quantity: "+std::string(name));return quantity_registry()[i->second];
}
double EvaluationSample::at(size_t index) const {return index<=QuantityCount?value[index]:index-QuantityCount<registered.size()?registered[index-QuantityCount]:std::numeric_limits<double>::quiet_NaN();}
void EvaluationSample::put(const QuantityDefinition& d,double v){
    size_t index=d.offset;if(index<=QuantityCount){value[index]=v;return;}
    size_t n=index-QuantityCount;if(registered.empty())registered.reserve(256);if(registered.size()<=n)registered.resize(n+1,std::numeric_limits<double>::quiet_NaN());registered[n]=v;
}
void EvaluationSample::put_values(const QuantityDefinition& d,const double* values,size_t count,bool with_magnitude){
    if(count>d.width)throw std::invalid_argument("quantity component");
    if(!count)return;
    const size_t end=d.offset+count;
    const bool magnitude=with_magnitude&&d.has_norm&&count==3;
    const size_t required=end+(magnitude?1:0);
    if(required>QuantityCount+1){if(registered.empty())registered.reserve(256);if(registered.size()<required-QuantityCount)registered.resize(required-QuantityCount,std::numeric_limits<double>::quiet_NaN());}
    for(size_t i=0;i<count;++i){size_t index=d.offset+i;if(index<=QuantityCount)value[index]=values[i];else registered[index-QuantityCount]=values[i];}
    if(magnitude)registered[end-QuantityCount]=std::hypot(at(d.offset),std::hypot(at(d.offset+1),at(d.offset+2)));
}
Data registry_data(){Data::Array rows;for(auto& d:quantity_registry()){
    std::string requires=d.mask&Constraint?"state2/13; Launcher/Tipoff, held/released phase":
        d.mask&Forces?"state6/13; phase diagnostics: air, mass, gravity, force and moment":
        d.mask&MassEngine?"time/side; Engine.at and MassModel; atmosphere for thrust":
        d.mask&Orientation?"state[6:13] or fixed rail attitude; NED frame rotation":
        d.mask&Atmospheric?"state[0:6]; atmosphere and wind; BODY rotation for body velocity/beta":
        d.mask&Coordinates?"state[0:6] or rail-to-CG; ECI/ECEF/NED, launch/branch origin":d.requires;
    rows.emplace_back(Data::Object{{"id",d.id},{"name",d.name},{"unit",d.unit},{"frame",d.frame},{"kind",d.kind},{"width",d.width},{"requires",requires},{"valid_phases",d.phases},{"undefined",d.undefined},{"extrema",d.width==1&&d.id!="engine_active"&&d.id!="pressure_active"},{"dense_extremum_implemented",d.width==1&&d.id!="engine_active"&&d.id!="pressure_active"},{"absolute",d.width==1},{"boundary","same-side state and phase model; point recorded, left/right limits"}});
    }return rows;}
namespace {
constexpr double nan=std::numeric_limits<double>::quiet_NaN();
EvaluationSample air_sample(const Kinematics& k,const AirData& a){EvaluationSample s;s.value[AirSpeed]=a.speed;s.value[MachNumber]=a.mach;s.value[DynamicPressure]=a.q;s.value[GroundSpeed]=norm(k.velocity_ned);s.value[ECISpeed]=norm(k.velocity_eci);s.value[Alpha]=a.alpha;s.value[Altitude]=k.llh[2];s.value[StaticPressure]=a.pressure;return s;}
bool better(double value,double time,const Extremum& best,bool maximum){if(!std::isfinite(value))return false;if(!best.valid)return true;return maximum?value>best.value||(value==best.value&&time<best.time):value<best.value||(value==best.value&&time<best.time);}
bool selected(const EvaluationPhase& p,const std::string& scope,double deployment,double payload_deployment){if(scope=="payload_soft")return std::isfinite(payload_deployment)&&(p.scope=="payload_soft"||p.scope=="payload_hard");if(scope=="ascent")return p.scope=="ascent";if(scope=="recovery")return p.scope=="soft";if(scope=="hard")return p.scope=="ascent"||p.scope=="hard"||p.scope=="launcher";if(scope=="soft")return std::isfinite(deployment)&&(p.scope=="soft"||p.scope=="ascent"||p.scope=="hard"||p.scope=="launcher");return p.scope==scope;}
double phase_end(const EvaluationPhase& p,const std::string& scope,double deployment,double payload_deployment){if(scope=="payload_soft"&&p.scope=="payload_hard")return std::min(p.segment->end_time,payload_deployment);return scope=="soft"&&p.scope!="soft"?std::min(p.segment->end_time,deployment):p.segment->end_time;}
State state_at(const Segment& s,const DensePiece& p,double t,int side){for(const auto& r:s.resets)if(t==r.time)return side<0?r.before:r.after;
    if(t==s.end_time)return s.end_state;auto y=p.at(t);return s.post?s.post(t,y):y;}
void coordinates(EvaluationSample& s,const Kinematics& k){s.put(POLARIS_QUANTITY("position_eci"),k.position_eci);s.put(POLARIS_QUANTITY("position_ecef"),k.position_ecef);s.put(POLARIS_QUANTITY("position_llh"),k.llh);s.put(POLARIS_QUANTITY("velocity_eci"),k.velocity_eci);s.put(POLARIS_QUANTITY("velocity_ecef"),k.velocity_ecef);s.put(POLARIS_QUANTITY("velocity_ned"),k.velocity_ned);}
void atmosphere_fields(EvaluationSample& s,const Kinematics& k,const Vec3& air,const std::array<double,4>& a){s.put(POLARIS_QUANTITY("temperature"),a[0]);s.put(POLARIS_QUANTITY("density"),a[2]);s.put(POLARIS_QUANTITY("sound_speed"),a[3]);s.put(POLARIS_QUANTITY("air_velocity_ned"),air);s.put(POLARIS_QUANTITY("wind_ned"),sub(k.velocity_ned,air));}
void mass_fields(EvaluationSample& s,const MassProperties& m,const EngineSample& e){
    s.put(POLARIS_QUANTITY("mass"),m.mass);s.put(POLARIS_QUANTITY("dry_mass"),m.dry_mass);s.put(POLARIS_QUANTITY("fuel_mass"),m.fuel);s.put(POLARIS_QUANTITY("oxidizer_mass"),m.oxidizer);s.put(POLARIS_QUANTITY("propellant_mass"),m.propellant);
    s.put(POLARIS_QUANTITY("cg_tail"),m.cg);s.put(POLARIS_QUANTITY("cg_body"),Vec3{0,0,m.cg});s.put(POLARIS_QUANTITY("propellant_cg_tail"),m.propellant_cg);s.put(POLARIS_QUANTITY("oxidizer_cg_tail"),m.oxidizer_cg);s.put(POLARIS_QUANTITY("inertia"),m.inertia);s.put(POLARIS_QUANTITY("inertia_rate"),m.inertia_rate);
    s.put(POLARIS_QUANTITY("fuel_flow"),e.fuel_rate);s.put(POLARIS_QUANTITY("oxidizer_flow"),e.oxidizer_rate);s.put(POLARIS_QUANTITY("propellant_flow"),e.total_rate());s.put(POLARIS_QUANTITY("engine_active"),double(e.active));s.put(POLARIS_QUANTITY("pressure_active"),double(e.pressure_active));
}
void force_fields(EvaluationSample& s,const Kinematics& k,const Vec3& acceleration,const Vec3& gravity){auto ned=[&](const Vec3& v){return mul(k.c_en,mul(k.c_ie,v));};
    s.put(POLARIS_QUANTITY("acceleration_eci"),acceleration);s.put(POLARIS_QUANTITY("acceleration_ned"),ned(acceleration));s.put(POLARIS_QUANTITY("specific_acceleration_eci"),sub(acceleration,gravity));s.put(POLARIS_QUANTITY("gravity_ned"),ned(gravity));}
EvaluationSample sensor_fields(const State13& y,const Kinematics& k,const AirData& air,const Vec3& acceleration,const Vec3& gravity,const Vec3& angular_acceleration){
    EvaluationSample s;s.value[StaticPressure]=air.pressure;s.put(POLARIS_QUANTITY("temperature"),air.temperature);
    s.put_components(POLARIS_QUANTITY("position_eci"),k.position_eci);s.put_components(POLARIS_QUANTITY("velocity_eci"),k.velocity_eci);s.put_components(POLARIS_QUANTITY("position_llh"),k.llh);
    s.put_components(POLARIS_QUANTITY("quaternion"),Quat{y[9],y[10],y[11],y[12]});s.put_components(POLARIS_QUANTITY("angular_velocity_body"),Vec3{y[6],y[7],y[8]});s.put_components(POLARIS_QUANTITY("angular_acceleration_body"),angular_acceleration);
    s.put_components(POLARIS_QUANTITY("acceleration_eci"),acceleration);s.put_components(POLARIS_QUANTITY("specific_acceleration_eci"),sub(acceleration,gravity));return s;
}
EvaluationSample flight_fields(const Flight& model,const State13& y,double t,int side,unsigned mask,const FlightDiagnostics* provided=nullptr){
    if(!provided&&!(mask&((1u<<Acceleration)|Coordinates|Atmospheric|Orientation|MassEngine|Forces|Constraint))){
        // Keep the summary hot path small; no mass/moment diagnostic or registry
        // projection is needed for the B1 air-only quantities.
        State6 a;std::copy_n(y.begin(),6,a.begin());auto k=kinematics(a,t);
        return air_sample(k,air_data(k,ned_to_body({y[9],y[10],y[11],y[12]}),model.wind,model.reference_altitude,model.height_datum,(mask&(1u<<Alpha))!=0));
    }
    if(mask&SensorMotion){const auto d=provided?*provided:model.diagnostics(y,t,side,false);return sensor_fields(y,d.kin,d.air,d.acceleration,d.gravity,d.angular_acceleration);}
    FlightDiagnostics d{};bool full=provided||(mask&((1u<<Acceleration)|Forces));
    if(provided)d=*provided;else if(full)d=model.diagnostics(y,t,side);
    else {State6 a;std::copy_n(y.begin(),6,a.begin());d.kin=kinematics(a,t);d.c_nb=ned_to_body({y[9],y[10],y[11],y[12]});
        if(mask&((1u<<AirSpeed)|(1u<<MachNumber)|(1u<<DynamicPressure)|(1u<<Alpha)|(1u<<StaticPressure)|Atmospheric|MassEngine))d.air=air_data(d.kin,d.c_nb,model.wind,model.reference_altitude,model.height_datum,(mask&((1u<<Alpha)|Atmospheric))!=0);}
    auto s=air_sample(d.kin,d.air);
    if(full)s.value[Acceleration]=norm(d.acceleration);
    if(mask&Coordinates)coordinates(s,d.kin);
    if(mask&Atmospheric){atmosphere_fields(s,d.kin,d.air.velocity_ned,{d.air.temperature,d.air.pressure,d.air.density,d.air.sound});s.put(POLARIS_QUANTITY("air_velocity_body"),d.air.velocity_body);s.put(POLARIS_QUANTITY("beta"),d.air.beta);if(d.air.speed>0)s.put(POLARIS_QUANTITY("alpha_total"),std::acos(std::clamp(d.air.velocity_body[2]/d.air.speed,-1.,1.)));}
    if(mask&Orientation){s.put(POLARIS_QUANTITY("quaternion"),Quat{y[9],y[10],y[11],y[12]});s.put(POLARIS_QUANTITY("angular_velocity_body"),Vec3{y[6],y[7],y[8]});s.put(POLARIS_QUANTITY("angular_velocity_ned"),full?d.omega_ned:sub(Vec3{y[6],y[7],y[8]},mul(d.c_nb,ned_rotation(d.kin.llh,d.kin.velocity_ned))));auto euler=body_to_euler(d.c_nb);if(euler[0]<0)euler[0]+=360;s.put(POLARIS_QUANTITY("attitude"),euler);
        if(model.gimbal){s.put(POLARIS_QUANTITY("tvc_x_angle"),model.gimbal->angle(0,t));s.put(POLARIS_QUANTITY("tvc_y_angle"),model.gimbal->angle(1,t));}
        for(const auto& set:model.fins){static const QuantityDefinition* fin[]={&definition("fin_1_angle"),&definition("fin_2_angle"),&definition("fin_3_angle"),&definition("fin_4_angle"),&definition("payload_fin_1_angle"),&definition("payload_fin_2_angle"),&definition("payload_fin_3_angle"),&definition("payload_fin_4_angle")};for(size_t i=0;i<std::min<size_t>(4,set->fins.size());++i)s.put(*fin[i+(set->payload?4:0)],set->angle(i,t));}}
    if(mask&MassEngine){if(!full){d.sample=model.mass->engine->at(t,side);d.mass=model.mass->from_sample(d.sample);}mass_fields(s,d.mass,d.sample);
        double thrust=model.mass->engine->effective_thrust(d.sample,d.air.pressure);s.put(POLARIS_QUANTITY("thrust"),thrust);s.put(POLARIS_QUANTITY("original_thrust"),d.sample.thrust);s.put(POLARIS_QUANTITY("isp"),specific_impulse(thrust,d.sample));}
    if(mask&Forces){force_fields(s,d.kin,d.acceleration,d.gravity);s.put(POLARIS_QUANTITY("acceleration_body"),mul(d.c_nb,mul(d.kin.c_en,mul(d.kin.c_ie,d.acceleration))));
        s.put(POLARIS_QUANTITY("specific_force_body"),mul(d.c_nb,mul(d.kin.c_en,mul(d.kin.c_ie,sub(d.acceleration,d.gravity)))));
        auto wind=mul(transpose(wind_to_body(d.air.alpha,d.air.beta)),d.aero);s.put(POLARIS_QUANTITY("force_body"),add(d.thrust,d.aero));s.put(POLARIS_QUANTITY("aero_body"),d.aero);s.put(POLARIS_QUANTITY("aero_wind"),wind);s.put(POLARIS_QUANTITY("aero_drag"),-wind[0]);
        s.put(POLARIS_QUANTITY("moment_aero"),d.aero_moment);s.put(POLARIS_QUANTITY("moment_aero_damping"),d.aero_damping);s.put(POLARIS_QUANTITY("moment_jet_damping"),d.jet_damping);s.put(POLARIS_QUANTITY("moment_total"),d.total_moment);
        s.put(POLARIS_QUANTITY("angular_acceleration_body"),d.angular_acceleration);s.put(POLARIS_QUANTITY("cp_tail"),d.cp);s.put(POLARIS_QUANTITY("fst"),stability_percent(d.mass,d.cp,model.length));s.put(POLARIS_QUANTITY("drag"),std::abs(d.aero[2]));s.put(POLARIS_QUANTITY("normal"),std::hypot(d.aero[0],d.aero[1]));}
    return s;
}
Extremum refine(const std::function<double(double,int)>& f,double a,double b,bool maximum,const SearchOptions& o,size_t& count){
    auto eval=[&](double t){if(++count>o.budget)throw NumericalError("continuous evaluation budget exceeded");return f(t,0);};
    Extremum best;auto consider=[&](double t,double v){if(better(v,t,best,maximum))best={true,v,t,0,0,{}};};
    constexpr double ratio=.6180339887498948482;double c=b-ratio*(b-a),d=a+ratio*(b-a),fc=eval(c),fd=eval(d);
    for(int i=0;i<100&&b-a>o.time_tolerance;++i){consider(c,fc);consider(d,fd);bool left=maximum?fc>=fd:fc<=fd;
        if(left){b=d;d=c;fd=fc;c=b-ratio*(b-a);fc=eval(c);}else{a=c;c=d;fc=fd;d=a+ratio*(b-a);fd=eval(d);}}
    if(b-a>o.time_tolerance)throw NumericalError("continuous extremum refinement did not converge");consider(c,fc);consider(d,fd);return best;
}
}
Evaluate evaluator(std::shared_ptr<Flight> model){return [model](double t,const State& state,int side,unsigned mask){return flight_fields(*model,fixed<13>(state),t,side,mask);};}
// Launcher reporting uses the constrained CG and angular acceleration.
Evaluate evaluator(std::shared_ptr<Tipoff> model){auto basic=evaluator(model->flight);return [model,basic](double t,const State& y,int side,unsigned mask){
    if(!(mask&(Constraint|Forces|(1u<<Acceleration))))return basic(t,y,side,mask);
    auto d=model->diagnostics(fixed<13>(y),t,side,!(mask&SensorMotion));d.base.acceleration=d.acceleration;d.base.angular_acceleration=d.angular_acceleration;auto s=flight_fields(*model->flight,fixed<13>(y),t,side,mask,&d.base);if(mask&SensorMotion)return s;
    s.put(POLARIS_QUANTITY("tail_position"),d.along-model->lower_lug);s.put(POLARIS_QUANTITY("tail_velocity"),d.along_velocity);s.put(POLARIS_QUANTITY("tail_acceleration"),d.along_acceleration);
    s.put(POLARIS_QUANTITY("constrained_acceleration_eci"),d.acceleration);s.put(POLARIS_QUANTITY("constraint_reaction_eci"),d.reaction);return s;};}
Evaluate evaluator(std::shared_ptr<Recovery> model){return [model](double t,const State& y,int side,unsigned mask){
    auto state=fixed<19>(y);State13 rigid;std::copy_n(y.begin(),13,rigid.begin());auto d=model->diagnostics(state,t,side,!(mask&SensorMotion));
    auto s=flight_fields(*model->body_model(t,side),rigid,t,side,mask,&d.body);if(mask&SensorMotion)return s;s.value[CanopyDrag]=norm(d.canopy_drag_eci);
    auto toBody=mul(d.body.c_nb,mul(d.body.kin.c_en,d.body.kin.c_ie));
    if(mask&Coordinates){s.put(POLARIS_QUANTITY("canopy_position_eci"),d.canopy.position_eci);s.put(POLARIS_QUANTITY("canopy_velocity_eci"),d.canopy.velocity_eci);s.put(POLARIS_QUANTITY("attachment_position_eci"),d.attachment_eci);s.put(POLARIS_QUANTITY("canopy_velocity_ned"),d.canopy.velocity_ned);s.put(POLARIS_QUANTITY("canopy_relative_body"),mul(toBody,sub(d.canopy.position_eci,d.body.kin.position_eci)));}
    if(mask&MassEngine){s.put(POLARIS_QUANTITY("cg_body"),d.cg_body);s.put(POLARIS_QUANTITY("inertia_products"),Vec3{d.inertia[1],d.inertia[2],d.inertia[5]});}
    if(mask&Atmospheric){s.put(POLARIS_QUANTITY("canopy_airspeed"),d.canopy_air.speed);s.put(POLARIS_QUANTITY("canopy_air_velocity_ned"),d.canopy_air.velocity_ned);}
    if(mask&Forces){s.put(POLARIS_QUANTITY("canopy_factor"),d.factor);s.put(POLARIS_QUANTITY("canopy_cds"),d.cds);s.put(POLARIS_QUANTITY("line_tension"),d.tension);s.put(POLARIS_QUANTITY("line_length"),d.line_length);s.put(POLARIS_QUANTITY("line_extension"),d.extension);
        auto lineBody=mul(toBody,d.line_force_eci);s.put(POLARIS_QUANTITY("force_body"),add(add(d.body.thrust,d.body.aero),lineBody));s.put(POLARIS_QUANTITY("line_force_body"),lineBody);s.put(POLARIS_QUANTITY("line_moment_body"),d.line_moment_body);s.put(POLARIS_QUANTITY("canopy_acceleration_eci"),d.canopy_acceleration);s.put(POLARIS_QUANTITY("line_extension_rate"),d.extension_rate);s.put(POLARIS_QUANTITY("line_elastic_energy"),.5*model->settings.stiffness*d.extension*d.extension);s.put(POLARIS_QUANTITY("line_dissipation"),(d.tension-model->settings.stiffness*d.extension)*d.extension_rate);
        auto delta=sub(d.canopy.position_eci,d.attachment_eci);if(d.line_length>1e-12){auto n=scale(delta,1/d.line_length);s.put(POLARIS_QUANTITY("line_inclination"),std::acos(std::clamp(-mul(d.body.kin.c_en,mul(d.body.kin.c_ie,n))[2],-1.,1.))*180/pi);s.put(POLARIS_QUANTITY("body_line_angle"),std::acos(std::clamp(mul(toBody,n)[2],-1.,1.))*180/pi);}}
    return s;};}
Evaluate evaluator(std::shared_ptr<RigidCanopy> model){return [model](double t,const State& y,int side,unsigned mask){
    auto state=fixed<13>(y);CanopyLoad p;auto d=model->diagnostics(state,t,side,!(mask&SensorMotion),&p);auto s=flight_fields(*model->body_model(t,side),state,t,side,mask,&d);if(mask&SensorMotion)return s;
    s.value[CanopyDrag]=norm(p.drag_ned);if(mask&Atmospheric)s.put(POLARIS_QUANTITY("canopy_airspeed"),norm(p.air));if(mask&Forces){s.put(POLARIS_QUANTITY("canopy_factor"),p.factor);s.put(POLARIS_QUANTITY("canopy_cds"),p.cds);s.put(POLARIS_QUANTITY("drag_ned"),p.drag_ned);}return s;};}
Extremum search_extremum(const std::function<double(double,int)>& function,double start,double end,bool maximum,const SearchOptions& options,size_t& count){
    if(!std::isfinite(start)||!std::isfinite(end)||end<start||options.subdivisions<2||options.time_tolerance<=0||options.max_scan_step<=0)throw std::invalid_argument("invalid extremum search interval/options");
    auto eval=[&](double t,int side){if(++count>options.budget)throw NumericalError("continuous evaluation budget exceeded");return function(t,side);};
    Extremum best;auto consider=[&](double t,int side,double v){if(better(v,t,best,maximum))best={true,v,t,0,side,{}};};
    if(start==end){consider(start,0,eval(start,0));return best;}
    // The same sampling density everywhere: `subdivisions` samples per max_scan_step (at least 2 per piece). A piece of the
    // full step keeps its 8 cells; the many short steps of a fine grid (launcher at the minimum time step)
    // are not each sampled 9 times. Every local bracket is still refined below.
    double cells=std::ceil(double(options.subdivisions)*(end-start)/options.max_scan_step);
    size_t n=std::max<size_t>(2,std::isfinite(cells)&&cells<double(options.budget)?size_t(cells):options.budget);
    if(n+1>options.budget-count)throw NumericalError("continuous search sampling budget exceeded");
    State time(n+1),value(n+1);for(size_t i=0;i<=n;++i){time[i]=i==n?end:start+(end-start)*double(i)/n;int side=i==0?1:i==n?-1:0;value[i]=eval(time[i],side);consider(time[i],side,value[i]);}
    // Every detected local bracket is refined. This is not a global unimodality assumption.
    for(size_t i=1;i<n;++i){double x=value[i-1],y=value[i],z=value[i+1];if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z))continue;
        bool bracket=maximum?(y>=x&&y>=z&&(y>x||y>z)):(y<=x&&y<=z&&(y<x||y<z));if(!bracket)continue;
        auto local=refine(function,time[i-1],time[i+1],maximum,options,count);if(local.valid)consider(local.time,0,local.value);
    }
    return best;
}
Extremum EvaluationContext::extremum(const std::string& scope,Quantity field,double start,double end,bool maximum,bool absolute,const SearchOptions& options) const {
    return extrema(scope,{field},start,end,maximum,absolute,options).front();
}
std::vector<Extremum> EvaluationContext::extrema(const std::string& scope,const std::vector<Quantity>& fields,double start,double end,bool maximum,bool absolute,const SearchOptions& options) const {
    std::vector<std::string> names;for(auto f:fields)names.push_back(quantity_registry()[size_t(f)].id);
    return registered_extrema(scope,names,start,end,maximum,absolute,options);
}
std::vector<Extremum> EvaluationContext::registered_extrema(const std::string& scope,const std::vector<std::string>& names,double start,double end,bool maximum,bool absolute,const SearchOptions& options) const {
    std::vector<size_t> fields;unsigned mask=0;for(const auto& name:names){auto& d=definition(name);
        if(d.width!=1||name=="engine_active"||name=="pressure_active")throw std::invalid_argument("extremum requires an eligible scalar/component/norm: "+name);
        fields.push_back(d.offset);mask|=d.mask;}
    if(std::isnan(start)||std::isnan(end)||end<start)throw std::invalid_argument("invalid continuous interval");
    // Output templates repeat the same searches (value and time of one extremum, several tables). A finished context
    // answers an identical query from the memo; the key covers everything the search depends on.
    std::string key=scope;for(const auto& name:names){key+='|';key+=name;}
    {char buffer[200];std::snprintf(buffer,sizeof(buffer),"|%a|%a|%d%d|%d|%a|%a|%zu|%a|%a|%zu",start,end,int(maximum),int(absolute),options.subdivisions,options.max_scan_step,options.time_tolerance,options.budget,deployment,payload_deployment,phases.size());key+=buffer;}
    // A query already running on another output task is waited for instead of being computed twice.
    std::promise<std::vector<Extremum>> promise;
    {std::unique_lock<std::mutex> lock(extrema_mutex);auto found=extrema_memo.find(key);
        if(found!=extrema_memo.end()){auto shared=found->second;lock.unlock();return shared.get();}
        extrema_memo.emplace(key,promise.get_future().share());}
    try{auto best=search_registered(scope,fields,mask,start,end,maximum,absolute,options);promise.set_value(best);return best;}
    catch(...){{std::lock_guard<std::mutex> lock(extrema_mutex);extrema_memo.erase(key);}promise.set_exception(std::current_exception());throw;}
}
std::vector<Extremum> EvaluationContext::search_registered(const std::string& scope,const std::vector<size_t>& fields,unsigned mask,double start,double end,bool maximum,bool absolute,const SearchOptions& options) const {
    std::vector<Extremum> best(fields.size());size_t count=0,actual=0;++queries;
    for(const auto& phase:phases){if(cancel&&cancel())throw Cancelled();if(!selected(phase,scope,deployment,payload_deployment))continue;auto& s=*phase.segment;double first=std::max(start,s.times.front()),last=std::min(end,phase_end(phase,scope,deployment,payload_deployment));if(last<first)continue;
        struct Join {double a,t,b;EvaluationSample va,vc,vb;bool have_a=false,have_c=false,have_b=false,valid=false;};
        std::vector<Join> joins(s.pieces.size());
        for(size_t i=1;i<s.pieces.size();++i){auto& l=s.pieces[i-1];auto& r=s.pieces[i];double t=r.start;
            if(!l.left_endpoint&&l.stop()==l.end&&l.end==t&&t>first&&t<last)joins[i]={std::max(first,t-(l.end-l.start)/options.subdivisions),t,std::min(last,t+(r.end-r.start)/options.subdivisions),{},{},{},false,false,false,true};}
        struct Cached {double t;int side;EvaluationSample sample;};std::vector<Cached> cache;cache.reserve(16);
        for(size_t piece_index=0;piece_index<s.pieces.size();++piece_index){const auto& piece=s.pieces[piece_index];double a=std::max(first,piece.start),b=std::min(last,piece.stop());if(b<a||a>s.end_time)continue;
            cache.clear();
            // A reference into the cache: each caller reads it before the next evaluation can grow the cache.
            auto row=[&](double t,int side)->const EvaluationSample& {if(cancel&&cancel())throw Cancelled();for(const auto& r:cache)if(r.t==t&&r.side==side){++cache_hits;return r.sample;}
                auto sample=phase.evaluate(t,state_at(s,piece,t,side),side,mask);project(sample,scope,t,mask);++interpolations;++actual;cache.push_back({t,side,std::move(sample)});return cache.back().sample;};
            for(size_t index=0;index<fields.size();++index){auto field=fields[index];auto f=[&](double t,int side){double v=row(t,side).at(field);return absolute?std::abs(v):v;};
                auto e=search_extremum(f,a,b,maximum,options,count);
                if(e.valid&&better(e.value,e.time,best[index],maximum)){e.phase=phase.name;e.phase_index=int(&phase-phases.data());e.altitude=row(e.time,e.side).value[Altitude];best[index]=e;}
            }
            // Preserve only the three probes per ordinary join, not entire phase caches.
            // A known physical boundary is never merged. At the join use the left
            // polynomial, as in B1; only its side label can be shared on a smooth join.
            for(const auto& r:cache){
                if(piece_index+1<joins.size()&&joins[piece_index+1].valid){auto& j=joins[piece_index+1];
                    if(r.t==j.a&&r.side==0){j.va=r.sample;j.have_a=true;}
                    if(r.t==j.t){j.vc=r.sample;j.have_c=true;}}
                if(joins[piece_index].valid&&r.t==joins[piece_index].b&&r.side==0){joins[piece_index].vb=r.sample;joins[piece_index].have_b=true;}
            }
        }
        // Ordinary accepted-step joins are continuous, unlike prescribed boundaries.
        // A maximum inside the last/first subcell can be missed by separate piece scans.
        for(size_t i=1;i<s.pieces.size();++i){const auto& left=s.pieces[i-1];const auto& right=s.pieces[i];double t=right.start;
            auto& join=joins[i];if(!join.valid)continue;double a=join.a,b=join.b;
            std::map<std::pair<double,int>,EvaluationSample> join_cache;
            if(join.have_a)join_cache.emplace(std::make_pair(a,0),join.va);
            if(join.have_c)join_cache.emplace(std::make_pair(t,0),join.vc);
            if(join.have_b)join_cache.emplace(std::make_pair(b,0),join.vb);
            auto at=[&](double time,int side)->const EvaluationSample& {if(cancel&&cancel())throw Cancelled();auto key=std::make_pair(time,side);auto found=join_cache.find(key);if(found!=join_cache.end()){++cache_hits;return found->second;}
                const auto& piece=time<=t?left:right;++interpolations;++actual;auto row=phase.evaluate(time,state_at(s,piece,time,side),side,mask);project(row,scope,time,mask);return join_cache.emplace(key,std::move(row)).first->second;};
            const auto& va=at(a,0);const auto& vc=at(t,0);const auto& vb=at(b,0);
            for(size_t j=0;j<fields.size();++j){auto field=fields[j];auto transform=[&](double v){return absolute?std::abs(v):v;};double x=transform(va.at(field)),y=transform(vc.at(field)),z=transform(vb.at(field));
                if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z))continue;
                bool bracket=maximum?(y>=x&&y>=z&&(y>x||y>z)):(y<=x&&y<=z&&(y<x||y<z));if(!bracket)continue;
                auto e=refine([&](double time,int side){return transform(at(time,side).at(field));},a,b,maximum,options,count);
                if(e.valid&&better(e.value,e.time,best[j],maximum)){e.phase=phase.name;e.phase_index=int(&phase-phases.data());e.altitude=at(e.time,0).value[Altitude];best[j]=e;}
            }
        }
    }
        // A terminal reset can have no following dense piece. Its after-state is
        // still a computed point and must participate in a closed-interval query.
        for(const auto& phase:phases){if(!selected(phase,scope,deployment,payload_deployment))continue;int id=int(&phase-phases.data());
            double first=std::max(start,phase.segment->times.front()),last=std::min(end,phase_end(phase,scope,deployment,payload_deployment));
            for(const auto& reset:phase.segment->resets){if(reset.time<first||reset.time>last)continue;
                for(int side:{-1,1}){if(++count>options.budget)throw NumericalError("continuous evaluation budget exceeded");
                    auto row=evaluate(scope,reset.time,side,mask,id);if(row.status==Failed)throw NumericalError(row.error);if(row.status!=Valid)continue;
                    for(size_t i=0;i<fields.size();++i){double v=row.sample.at(fields[i]);if(absolute)v=std::abs(v);
                        if(better(v,reset.time,best[i],maximum))best[i]={true,v,reset.time,row.sample.value[Altitude],side,phase.name,id};}
                }
            }
        }
    evaluations+=actual;return best;
}
EvaluationSample EvaluationContext::sample(const std::string& scope,double t,int side,unsigned mask) const {
    if(!std::isfinite(t))throw std::invalid_argument("non-finite dense query time");
    auto row=evaluate(scope,t,side,mask);
    if(row.status==Failed)throw NumericalError(row.error);
    return row.sample;
}
void EvaluationContext::project(EvaluationSample& sample,const std::string&,double t,unsigned mask) const {
        sample.put(POLARIS_QUANTITY("time"),t);
        if(std::isfinite(sample.at(POLARIS_QUANTITY("position_ecef").offset))){const auto& d=POLARIS_QUANTITY("position_ecef");Vec3 p={sample.at(d.offset),sample.at(d.offset+1),sample.at(d.offset+2)};
            // Every trajectory, vehicle or payload, measures downrange from the launch point.
            auto local=mul(origin.ned,sub(p,origin.ecef));sample.put(POLARIS_QUANTITY("position_ned"),local);
            sample.put(POLARIS_QUANTITY("downrange"),std::hypot(local[0],local[1]));
            if(mask&(HeightReferences|TerrainClearance)){
                const auto& llh=POLARIS_QUANTITY("position_llh");Vec3 point={sample.at(llh.offset),sample.at(llh.offset+1),sample.at(llh.offset+2)};
                if(mask&HeightReferences){sample.put(POLARIS_QUANTITY("altitude_msl"),orthometric_height(point,height_datum));sample.put(POLARIS_QUANTITY("height_above_launch"),point[2]-origin.llh[2]);}
                if((mask&TerrainClearance)&&ground_height){std::lock_guard<std::mutex> guard(height_mutex);sample.put(POLARIS_QUANTITY("height_agl"),point[2]-ground_height(point[0],point[1]));}
            }}
}
EvaluationRow EvaluationContext::evaluate(const std::string& scope,double t,int side,unsigned mask,int requested_phase) const {
    if(side<-1||side>1)throw std::invalid_argument("side must be -1, 0 or +1");
    static const std::vector<std::string> scopes={"ascent","hard","soft","recovery","launcher","payload_hard","payload_soft"};
    if(std::find(scopes.begin(),scopes.end(),scope)==scopes.end())throw std::invalid_argument("unknown evaluation scope: "+scope);
    if(cancel&&cancel())throw Cancelled();EvaluationRow out;if(!std::isfinite(t)){out.status=InvalidTime;return out;}
    // Point/right uses the following phase at a shared event; left uses the preceding one.
    const EvaluationPhase* chosen=nullptr;
    for(const auto& p:phases){if(requested_phase>=0&&int(&p-phases.data())!=requested_phase)continue;if(!selected(p,scope,deployment,payload_deployment)||t<p.segment->times.front()||t>phase_end(p,scope,deployment,payload_deployment))continue;
        if(!chosen||(side>=0?(p.segment->times.front()>chosen->segment->times.front()||
            (p.segment->times.front()==chosen->segment->times.front()&&scope=="soft"&&p.scope=="soft"&&chosen->scope!="soft")):
            (phase_end(p,scope,deployment,payload_deployment)<phase_end(*chosen,scope,deployment,payload_deployment)||
             (phase_end(p,scope,deployment,payload_deployment)==phase_end(*chosen,scope,deployment,payload_deployment)&&p.segment->times.front()<chosen->segment->times.front()))))chosen=&p;}
    if(!chosen)return out;
    auto& s=*chosen->segment;const DensePiece* chosen_piece=nullptr;
    auto it=std::upper_bound(s.pieces.begin(),s.pieces.end(),t,[](double time,const DensePiece& p){return time<p.start;});
    if(it!=s.pieces.begin()){--it;chosen_piece=&*it;if(side<0&&it!=s.pieces.begin()&&t==it->start){auto before=it-1;if(before->stop()==t)chosen_piece=&*before;}}
    if(!chosen_piece||t>std::min(chosen_piece->stop(),s.end_time))return out;
    out.phase=int(chosen-phases.data());
    try {++interpolations;out.state=state_at(s,*chosen_piece,t,side);
        if(mask){++evaluations;out.sample=chosen->evaluate(t,out.state,side,mask);}
        project(out.sample,scope,t,mask);
        out.status=Valid;
    }catch(const Cancelled&){throw;}catch(const std::exception& e){out.status=Failed;out.error=e.what();out.state.clear();out.sample=EvaluationSample{};}
    return out;
}
void EvaluationContext::evaluate_many(const std::string& scope,const State& times,int side,unsigned mask,const std::function<void(size_t,const EvaluationRow&)>& consume) const {
    evaluate(scope,nan,side,mask); // Validate even an empty request.
    // Sorting indices preserves caller order, supports unsorted times and shares repeated rows.
    bool sorted=true;double last=-std::numeric_limits<double>::infinity();
    for(double t:times){if(!std::isfinite(t)||t<last){sorted=false;break;}last=t;}
    std::vector<size_t> order;
    if(!sorted){order.resize(times.size());for(size_t i=0;i<order.size();++i)order[i]=i;
        std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b){return std::isfinite(times[a])?(!std::isfinite(times[b])||times[a]<times[b]):false;});}
    ++queries;bulk_rows+=times.size();EvaluationRow row;double previous=nan;
    for(size_t j=0;j<times.size();++j){size_t i=sorted?j:order[j];double t=times[i];if(std::isfinite(t)&&t==previous)++cache_hits;else {row=evaluate(scope,t,side,mask);previous=t;}consume(i,row);}
}
Data::Object EvaluationContext::statistics() const {size_t pieces=0,bytes=0;for(auto& p:phases){pieces+=p.segment->pieces.size();for(auto& d:p.segment->pieces){bytes+=sizeof(DensePiece)+(d.initial.capacity()+d.coefficients.capacity())*sizeof(double);}}return {{"diagnostic_evaluations",evaluations.load()},{"state_interpolations",interpolations.load()},{"bulk_rows",bulk_rows.load()},{"cache_hits",cache_hits.load()},{"queries",queries.load()},{"dense_piece_count",pieces},{"retained_dense_bytes_estimate",bytes},{"scan_subdivisions",8},{"scan_max_step_s",.01},{"search_time_tolerance_s",1e-9},{"certified_global_bound",false}};}
void continuous_summary(Core& core,bool detailed_diagnostics){if(!core.evaluation)return;auto start=std::chrono::steady_clock::now();
    auto extrema=core.evaluation->extrema("ascent",{AirSpeed,MachNumber,DynamicPressure},-std::numeric_limits<double>::infinity(),std::numeric_limits<double>::infinity(),true);size_t index=0;
    for(auto pair:{std::pair<Quantity,const char*>{AirSpeed,"max_velocity"},{MachNumber,"max_mach"},{DynamicPressure,"max_dynamic_pressure"}}){auto e=extrema[index++];
        std::string prefix=pair.second,key=prefix+(pair.first==AirSpeed?"_m_s":pair.first==DynamicPressure?"_pa":"");core.summary.erase(key);core.summary.erase(prefix+"_time_s");core.summary.erase(prefix+"_altitude_m");
        if(e.valid){core.summary[key]=e.value;core.summary[prefix+"_time_s"]=e.time;core.summary[prefix+"_altitude_m"]=e.altitude;}
    }
    if(core.summary.count("maximum_observed_altitude_m")){auto e=core.evaluation->extremum("ascent",Altitude,-std::numeric_limits<double>::infinity(),std::numeric_limits<double>::infinity(),true);if(e.valid)core.summary["maximum_observed_altitude_m"]=e.value;}
    if(detailed_diagnostics&&std::isfinite(core.deployment)){auto e=core.evaluation->extremum("recovery",CanopyDrag,-std::numeric_limits<double>::infinity(),std::numeric_limits<double>::infinity(),true);if(e.valid)core.diagnostics["recovery_load_proxy"]=Data::Object{{"max_drag_force_n",e.value},{"time_s",e.time},{"side",e.side},{"meaning","continuous quasi-steady drag; NOT suspension-line tension or opening shock"}};}
    auto stats=core.evaluation->statistics();stats["summary_wall_time_s"]=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();core.diagnostics["continuous_evaluation"]=std::move(stats);
}
}
