#include "Simulation/monte_carlo.hpp"
#include "Simulation/fin_sets.hpp"
#include "Simulation/request.hpp"
#include "Simulation/sil_codes.hpp"
#include "Output/io.hpp"
#include <random>
#include <cmath>
#include <algorithm>
#include <map>
#include <string_view>
namespace polaris::app {
namespace {
const std::vector<Parameter>& fixed_parameters(){static const std::vector<Parameter> p={
    {"uncertainty.dry_mass_width","structure.dry_mass","dry_mass_kg",true,NAN,"kg"},
    {"uncertainty.cd_width","","cd_percent_of_nominal",true,100,"-","cd_offset"},
    {"uncertainty.cna_width","","cna_percent_of_nominal",true,100,"1/rad","cna_offset"},
    {"uncertainty.thrust_width","","thrust_percent_of_nominal",true,100,"N","thrust_offset_n"},
    {"uncertainty.burn_time_width","","burn_time_percent_of_nominal",true,100,"s","burn_time_offset_s"},
    {"uncertainty.wind_speed_width","","wind_speed_percent_of_nominal",true,100,"m/s","wind_speed_offset_m_s"},
    {"uncertainty.first_parachute_cds_width","para.first_cds","first_parachute_cds_m2",true,NAN,"m^2"},
    {"uncertainty.dry_cg_width","structure.dry_cg","dry_cg_mm",false,NAN,"mm"},
    {"uncertainty.cp_width","","lcp_offset_mm",false,0,"mm","lcp_percent_of_nominal"},
    {"uncertainty.launch_azimuth_width","launch.azimuth","launch_azimuth_deg",false,NAN},
    {"uncertainty.launch_elevation_width","launch.elevation","launch_elevation_deg",false,NAN},
    {"uncertainty.wind_direction_width","","wind_direction_offset_deg",false,0},
    {"uncertainty.first_parachute_timing_width","para.first_deployment_timing_offset","first_parachute_timing_offset_s",false,NAN},
    {"uncertainty.second_parachute_cds_width","para.second_cds","second_parachute_cds_m2",true,NAN,"m^2"},
    {"uncertainty.second_parachute_timing_width","para.second_deployment_timing_offset","second_parachute_timing_offset_s",false,NAN},
    {"uncertainty.second_parachute_inflation_width","para.second_inflation_time","second_parachute_inflation_time_s",false,NAN,"s"},
    {"uncertainty.first_parachute_inflation_width","para.first_inflation_time","first_parachute_inflation_time_s",false,NAN,"s"},
    // Appended last: every parameter consumes one draw per case, so a fixed seed keeps the earlier inputs.
    {"uncertainty.thrust_tilt_x_width","engine.thrust_tilt_x","thrust_tilt_x_deg",false,NAN},
    {"uncertainty.thrust_tilt_y_width","engine.thrust_tilt_y","thrust_tilt_y_deg",false,NAN},
    {"uncertainty.thrust_offset_x_width","engine.thrust_offset_x","thrust_offset_x_mm",false,NAN,"mm"},
    {"uncertainty.thrust_offset_y_width","engine.thrust_offset_y","thrust_offset_y_mm",false,NAN,"mm"},
    // Payload (spec 1.313): the same inputs and rules as the vehicle, drawn independently of the vehicle's. Sample names start with
    // "payload_"; the rest of the name is the vehicle's, so the bounds are those of the vehicle rules applied to the payload.
    {"uncertainty.payload_dry_mass_width","payload.structure.dry_mass","payload_dry_mass_kg",true,NAN,"kg"},
    {"uncertainty.payload_dry_cg_width","payload.structure.dry_cg","payload_dry_cg_mm",false,NAN,"mm"},
    {"uncertainty.payload_cd_width","","payload_cd_percent_of_nominal",true,100,"-","payload_cd_offset"},
    {"uncertainty.payload_cna_width","","payload_cna_percent_of_nominal",true,100,"1/rad","payload_cna_offset"},
    {"uncertainty.payload_cp_width","","payload_lcp_offset_mm",false,0,"mm","payload_lcp_percent_of_nominal"},
    {"uncertainty.payload_thrust_width","","payload_thrust_percent_of_nominal",true,100,"N","payload_thrust_offset_n"},
    {"uncertainty.payload_burn_time_width","","payload_burn_time_percent_of_nominal",true,100,"s","payload_burn_time_offset_s"},
    {"uncertainty.payload_thrust_tilt_x_width","payload.engine.thrust_tilt_x","payload_thrust_tilt_x_deg",false,NAN},
    {"uncertainty.payload_thrust_tilt_y_width","payload.engine.thrust_tilt_y","payload_thrust_tilt_y_deg",false,NAN},
    {"uncertainty.payload_thrust_offset_x_width","payload.engine.thrust_offset_x","payload_thrust_offset_x_mm",false,NAN,"mm"},
    {"uncertainty.payload_thrust_offset_y_width","payload.engine.thrust_offset_y","payload_thrust_offset_y_mm",false,NAN,"mm"},
    {"uncertainty.payload_parachute_cds_width","payload.para.cds","payload_parachute_cds_m2",true,NAN,"m^2"},
    {"uncertainty.payload_parachute_timing_width","payload.para.deployment_timing_offset","payload_parachute_timing_offset_s",false,NAN},
    {"uncertainty.payload_parachute_inflation_width","payload.para.inflation_time","payload_parachute_inflation_time_s",false,NAN,"s"},
    // Gimbal angles, in the order of control_angles().
    {"uncertainty.tvc_x_width","control.tvc_x","tvc_x_deg",false,NAN},
    {"uncertainty.tvc_y_width","control.tvc_y","tvc_y_deg",false,NAN},
    {"uncertainty.payload_tvc_x_width","payload.control.tvc_x","payload_tvc_x_deg",false,NAN},
    {"uncertainty.payload_tvc_y_width","payload.control.tvc_y","payload_tvc_y_deg",false,NAN},
    // Second payload canopy: last, also after the fins (uncertainty_parameters).
    {"uncertainty.payload_second_parachute_cds_width","payload.para.second_cds","payload_second_parachute_cds_m2",true,NAN,"m^2"},
    {"uncertainty.payload_second_parachute_timing_width","payload.para.second_deployment_timing_offset","payload_second_parachute_timing_offset_s",false,NAN},
    {"uncertainty.payload_second_parachute_inflation_width","payload.para.second_inflation_time","payload_second_parachute_inflation_time_s",false,NAN,"s"}};return p;}
}
std::vector<Parameter> uncertainty_parameters(const Json& state){auto result=fixed_parameters();auto at=result.end()-3;for(const auto& fin:fin_angles(state))at=result.insert(at,{fin.width,fin.key,fin.sample,false,NAN})+1;return result;}
bool uncertainty_active(const Parameter& parameter,const Json& state){auto name=std::string_view(parameter.name);
    if(auto* angle=control_angle(parameter.target))return control_angle_active(*angle,state);
    if(auto fin=fin_key(parameter.target))return !sil_use(state).drives(fin->payload,fin->id,fin->field.back()-'0');
    // Payload inputs need the payload; propulsion inputs its engine, parachute inputs its parachute (the timing offset not under SIL).
    if(name.find("payload_")==0){if(!state.value("payload.enabled",false))return false;auto rest=name.substr(8);
        if((rest.find("thrust")==0||rest.find("burn_time")==0)&&!state.value("payload.engine.enabled",false))return false;
        if(rest.find("parachute")==0&&(!state.value("payload.para.enabled",false)||(rest.find("timing_offset")!=std::string_view::npos&&parachute_deployment_modes(state).at("payload")=="SIL")))return false;
        if(rest.find("second_parachute")==0&&!(state.value("payload.para.enabled",false)&&state.value("payload.para.second_enabled",false)))return false;
        return true;}if(name.find("wind_")==0&&!state.value("wind.enabled",false))return false;bool first=name.find("first_parachute")==0,second=name.find("second_parachute")==0;if(!first&&!second)return true;if(!state.value("para.enabled",false)||(second&&!state.value("para.second_enabled",false)))return false;return name.find("timing_offset")==std::string_view::npos||parachute_deployment_modes(state).at(second?"second":"main")!="SIL";}
std::string uncertainty_unit_key(const Parameter& p){return p.width+"_unit";}
bool uncertainty_relative(const Parameter& p,const Json& state){if(!p.absolute_unit)return p.relative;auto unit=state.value(uncertainty_unit_key(p),std::string(p.relative?"percent":"absolute"));if(unit!="percent"&&unit!="absolute")throw std::invalid_argument("#LOC_Uncertainty_Unit_Invalid");return unit=="percent";}
std::string uncertainty_sample_key(const Parameter& p,const Json& state){return p.alternate&&uncertainty_relative(p,state)!=p.relative?std::string(p.alternate):p.name;}
bool uncertainty_one_sided(const std::string& key){return key=="wind_speed_offset_m_s";}
std::string uncertainty_width_unit(const Parameter& p,const Json& state){return uncertainty_relative(p,state)?"%":p.absolute_unit?p.absolute_unit:std::string(p.name).find("timing")!=std::string::npos?"s":"deg";}
namespace {
std::pair<double,double> intersect(std::pair<double,double> p,double a,double b){p.first=std::max(p.first,a);p.second=std::min(p.second,b);if(p.second<p.first)throw std::invalid_argument("Uncertainty interval has no admissible input");return p;}
double inward(double a,double b){for(int i=0;i<16;++i)a=std::nextafter(a,b);return a;}
std::pair<double,double> linear(std::pair<double,double> p,double a,double b){if(b==0){if(a<0)throw std::invalid_argument("No compatible component geometry");return p;}double root=-a/b;return intersect(p,b>0?root:-INFINITY,b<0?root:INFINITY);}
std::pair<double,double> inertia(std::pair<double,double> p,double a,double b,double available,double included){auto f=[&](double q){return std::sqrt(std::max(0.,available/included-available*q))-(a+b*q);};double lo=p.first,hi=p.second,peak=b>=0?lo:std::min(hi,std::max(lo,1/included-available/(4*b*b)));if(f(peak)<0)throw std::invalid_argument("Measured inertia leaves no admissible input");
    if(f(lo)<0){double left=lo,right=peak;for(int i=0;i<80;++i){double mid=(left+right)/2;if(mid==left||mid==right)break;if(f(mid)<0)left=mid;else right=mid;}lo=inward(right,hi);}if(f(hi)<0){double left=peak,right=hi;for(int i=0;i<80;++i){double mid=(left+right)/2;if(mid==left||mid==right)break;if(f(mid)<0)right=mid;else left=mid;}hi=inward(left,lo);}return intersect(p,lo,hi);
}
uint64_t mix(uint64_t value){value+=0x9e3779b97f4a7c15ULL;value=(value^(value>>30))*0xbf58476d1ce4e5b9ULL;value=(value^(value>>27))*0x94d049bb133111ebULL;return value^(value>>31);}
}
double SamplingDomain::n(const std::string& key)const{return schema_.numeric_value(key,effective_.at(key));}
double SamplingDomain::tail(const std::string& key)const{double value=n(key);return position_reference(state_.value(key+"_base",Json("Tail")),key)=="Nose"?length_-value:value;}
double SamplingDomain::nominal(const Parameter& p)const{return std::isfinite(p.fixed)?p.fixed:setting_number(schema_,effective_,p.target);}
SamplingDomain::SamplingDomain(const StateSchema& schema,const Json& state,const Json& resolved):schema_(schema),state_(state),effective_(effective_simulation_state(schema,state)){
    length_=n("structure.length");auto mode=state_.at("engine.type").get<std::string>();fuel_=mode=="Liquid"?0:n("prop.fuel_mass_before_burn");oxidizer_=mode=="Solid"?n("prop.oxidizer_mass_before_burn"):0;included_=fuel_+oxidizer_;
    // The dry payload is part of the dry whole vehicle like the included propellant: what is left is the first-stage structure.
    auto& parts=parts_;if(resolved.contains("stage")){front_=resolved.at("stage").at("exposed").get<bool>();mount_=resolved.at("stage").at("mount").get<double>()*1000;const auto& stage=resolved.at("stage");const auto &p=resolved.at("payload_flight").at("mass"),&i=p.at("dry_inertia");
        parts.push_back({p.at("dry_mass"),(stage.at("mount").get<double>()+p.at("dry_cg").get<double>())*1000,std::max(i[0].get<double>(),i[1].get<double>()),i[2]});
    }
    for(const auto& part:parts)included_+=part.mass;
    double cg=n("structure.dry_cg"),width=n("uncertainty.dry_cg_width");for(const auto& p:fixed_parameters())if(p.name=="dry_cg_mm"&&uncertainty_relative(p,state_))width=std::abs(cg)*width/100;auto range=intersect({cg-width,cg+width},0,length_);if(position_reference(state_.value("structure.dry_cg_base",Json("Tail")),"structure.dry_cg")=="Nose")range={length_-range.second,length_-range.first};lower_={{range.first,0}};upper_={{range.second,0}};
    if(included_>0){double fuelcg=tail("prop.fuel_cg"),oxcg=tail("prop.oxidizer_cg_filled"),moment=fuel_*fuelcg+oxidizer_*oxcg;for(const auto& part:parts)moment+=part.mass*part.cg;center_=moment/included_;lower_.push_back({0,moment});upper_.push_back({length_,moment-included_*length_});
        double od=n("prop.fuel_outer_diameter")*.001,id=n("prop.fuel_inner_diameter")*.001,L=n("prop.fuel_length")*.001,roll=(od*od+id*id)/8,pitch=(od*od+id*id)/16+L*L/12,variance=(fuel_*(fuelcg-center_)*(fuelcg-center_)+oxidizer_*(oxcg-center_)*(oxcg-center_))*1e-6;
        double included_pitch=fuel_*pitch,included_roll=fuel_*roll;for(const auto& part:parts){variance+=part.mass*(part.cg-center_)*(part.cg-center_)*1e-6;included_pitch+=part.pitch;included_roll+=part.roll;}
        available_=std::min(n("structure.inertia_pitch"),n("structure.inertia_yaw"))-included_pitch-variance;if(available_<=0||n("structure.inertia_roll")<=included_roll)throw std::invalid_argument("Measured inertia incompatible with included propellant");
        if(!parts_.empty()){parts_.push_back({fuel_,fuelcg,pitch,roll});parts_.push_back({oxidizer_,oxcg,0,0});}}
    auto cp=resolved.at("flight").at("cp");if(cp.is_number())cp_.push_back(cp.get<double>()*1000);else for(const auto& value:cp.at("values"))cp_.push_back(value.get<double>()*1000);
    auto minimum=[](const Json& q){if(q.is_number())return q.get<double>();double low=INFINITY;for(const auto& x:q.at("values"))low=std::min(low,x.get<double>());return low;};cd_min_=minimum(resolved.at("flight").at("cd"));cna_min_=minimum(resolved.at("flight").at("cna"));
    // Largest share of the whole-vehicle coefficient that leaves with the payload: a sampled whole may not fall below it.
    if(front_)for(auto [key,share]:{std::pair{"cd",&cd_share_},std::pair{"cna",&cna_share_}}){if(resolved.at("stage").at("shape_cna").get<bool>()&&share==&cna_share_)continue;const Curve whole=read_curve(resolved.at("flight").at(key));const auto& rest=resolved.at("detached_flight").at(key);
        for(size_t i=0;i<rest.at("knots").size();++i)if(double w=whole.at(rest.at("knots")[i].get<double>());w>0)*share=std::max(*share,1-rest.at("values")[i].get<double>()/w);}
    const auto& engine=resolved.at("launcher").at("mass").at("engine");const auto& weights=engine.contains("mass_flow_weight")&&engine.value("mass_flow_source",std::string("thrust"))!="mdot"?engine.at("mass_flow_weight"):engine.at("thrust");double thrustPeak=-INFINITY,weightPeak=-INFINITY;for(const auto& f:engine.at("thrust"))thrustPeak=std::max(thrustPeak,f.get<double>());for(const auto& f:weights)weightPeak=std::max(weightPeak,f.get<double>());thrust_max_=std::min(thrustPeak,weightPeak);burn_time_=engine.at("times").back().get<double>();
    const auto& w=resolved.at("flight").at("wind");if(!w.is_null())for(size_t i=0;i<w.at("north").size();++i){double speed=std::hypot(w["north"][i].get<double>(),w["east"][i].get<double>());wind_min_=std::min(wind_min_,speed);wind_max_=std::max(wind_max_,speed);}if(!std::isfinite(wind_min_))wind_min_=0;
    // The payload is bounded by the vehicle rules applied to a payload view: payload.X read as X, its widths as the vehicle widths,
    // payload_flight as the flight. The view has no payload.
    bool payload_widths=false;for(const auto& p:uncertainty_parameters(state_))if(p.name.find("payload_")==0&&uncertainty_active(p,state_)&&setting_number(schema_,state_,p.width)>0)payload_widths=true;
    if(payload_widths&&resolved.contains("payload_flight")&&!resolved.at("payload_flight").is_null()){
        Json view=state_;
        for(auto it=state_.begin();it!=state_.end();++it){const auto& key=it.key();
            if(key.rfind("payload.",0)==0&&schema_.has_field(key.substr(8)))view[key.substr(8)]=it.value();
            if(key.rfind("uncertainty.payload_",0)==0&&schema_.has_field("uncertainty."+key.substr(20)))view["uncertainty."+key.substr(20)]=it.value();}
        view["payload.enabled"]=false;view["para.enabled"]=state_.value("payload.para.enabled",false);if(!state_.value("payload.engine.enabled",false))view["engine.type"]="Liquid";
        Json flight=resolved;flight["flight"]=resolved.at("payload_flight");flight["launcher"]["mass"]=resolved.at("payload_flight").at("mass");flight.erase("stage");
        payload_=std::make_shared<SamplingDomain>(schema_,view,flight);
    }
    // A domain owns an immutable state. Parse its settings once per batch,
    // retaining the parameter order and one random draw per parameter/case.
    for(const auto& p:uncertainty_parameters(state_)){
        bool active=uncertainty_active(p,state_),relative=active?uncertainty_relative(p,state_):p.relative;
        double original=nominal(p),value=p.alternate&&relative!=p.relative?(relative?100.:0.):original;
        double sample_width=active?setting_number(schema_,state_,p.width):0;
        parameters_.push_back({p,active,value,original,relative?std::abs(value)*sample_width/100:sample_width,sample_width,active?uncertainty_sample_key(p,state_):std::string(p.name),sample_width>0?uncertainty_width_unit(p,state_):std::string{}});
    }
}
bool SamplingDomain::stage_fits(double mass,double cg,double payload_mass,double payload_cg)const{
    double left=mass,moment=mass*cg,pitch=std::min(n("structure.inertia_pitch"),n("structure.inertia_yaw"));
    for(size_t i=0;i<parts_.size();++i){const double m=i?parts_[i].mass:payload_mass,x=i?parts_[i].cg:payload_cg;left-=m;moment-=m*x;pitch-=parts_[i].pitch+m*(x-cg)*(x-cg)*1e-6;}
    if(!(left>0))return false;
    const double x=moment/left;return x>=0&&x<=length_&&pitch-left*(x-cg)*(x-cg)*1e-6>0;
}
std::pair<double,double> SamplingDomain::bounds(const std::string& name,std::pair<double,double> p,const Json& sampled)const{
    if(name.rfind("payload_",0)==0){if(!payload_)return p;Json local=Json::object();for(auto it=sampled.begin();it!=sampled.end();++it)if(it.key().rfind("payload_",0)==0)local[it.key().substr(8)]=it.value();p=payload_->bounds(name.substr(8),p,local);
        if(parts_.empty())return p;
        // The payload leaves the whole vehicle drawn before it: the first stage must still be possible. The nominal payload is, so each end is moved toward it.
        auto shrink=[&](double nominal,auto&& fits){auto edge=[&](double end){if(fits(end))return end;double good=std::clamp(nominal,p.first,p.second),bad=end;for(int i=0;i<60;++i){const double mid=(good+bad)/2;(fits(mid)?good:bad)=mid;}return good;};p={edge(p.first),edge(p.second)};};
        double cg=sampled.value("dry_cg_mm",n("structure.dry_cg"));if(position_reference(state_.value("structure.dry_cg_base",Json("Tail")),"structure.dry_cg")=="Nose")cg=length_-cg;
        const double mass=sampled.value("dry_mass_kg",n("structure.dry_mass")),own=payload_->n("structure.dry_cg");const bool nose=position_reference(payload_->state_.value("structure.dry_cg_base",Json("Tail")),"structure.dry_cg")=="Nose";auto place=[&](double x){return mount_+(nose?payload_->length_-x:x);};
        if(name=="payload_dry_mass_kg")shrink(parts_[0].mass,[&](double m){return stage_fits(mass,cg,m,place(own));});
        if(name=="payload_dry_cg_mm")shrink(own,[&](double x){return stage_fits(mass,cg,sampled.value("payload_dry_mass_kg",parts_[0].mass),place(x));});
        if(name=="payload_cna_percent_of_nominal"&&front_&&cna_share_>0)p=intersect(p,0,std::max(p.first,sampled.value("cna_percent_of_nominal",100.)/cna_share_));
        return p;}
    if(name=="first_parachute_inflation_time_s")return intersect(p,0,schema_.field("para.first_inflation_time").at("max").get<double>());
    if(name=="second_parachute_cds_m2")return intersect(p,0,schema_.field("para.second_cds").at("max").get<double>());
    if(name=="second_parachute_inflation_time_s")return intersect(p,0,schema_.field("para.second_inflation_time").at("max").get<double>());
    if(name=="second_parachute_timing_offset_s")return intersect(p,schema_.field("para.second_deployment_timing_offset").at("min").get<double>(),schema_.field("para.second_deployment_timing_offset").at("max").get<double>());
    if(name=="cd_offset")return intersect(p,-cd_min_*(1-cd_share_),INFINITY);
    if(name=="cna_offset")return intersect(p,-cna_min_*(1-cna_share_),INFINITY);
    // The thrust offset is drawn on both sides; thrust below zero is applied as zero (apply_samples). Some thrust must remain.
    if(name=="thrust_offset_n")return intersect(p,std::nextafter(-thrust_max_,INFINITY),INFINITY);
    if(name=="burn_time_offset_s")return intersect(p,std::nextafter(-burn_time_,INFINITY),INFINITY);
    if(name=="wind_speed_offset_m_s")return intersect(p,0,150-wind_max_);
    if(name=="lcp_percent_of_nominal"){double maximum=*std::max_element(cp_.begin(),cp_.end());return intersect(p,0,maximum>0?100*length_/maximum:INFINITY);}
    if(name=="dry_mass_kg"){
        double minimum=included_;if(state_.value("para.enabled",false)&&state_.value("para.detailed_enabled",false))minimum+=n("para.canopy_mass");
        p=intersect(p,std::nextafter(minimum,INFINITY),INFINITY);std::pair<double,double> q={1/p.second,1/p.first},original=q;
        for(auto lower:lower_)for(auto upper:upper_)q=linear(q,upper.first-lower.first,upper.second-lower.second);
        if(available_>=0){for(auto [a,b]:lower_)q=inertia(q,(a-center_)*.001,b*.001,available_,included_);for(auto [a,b]:upper_)q=inertia(q,(center_-a)*.001,-b*.001,available_,included_);}
        return intersect(p,q.second==original.second?p.first:1/q.second,q.first==original.first?p.second:1/q.first);
    }
    if(name=="cd_percent_of_nominal")p=intersect(p,100*cd_share_,INFINITY);
    if(name=="cna_percent_of_nominal")p=intersect(p,100*cna_share_,INFINITY);
    if(name=="cd_percent_of_nominal"||name=="cna_percent_of_nominal"||name=="wind_speed_percent_of_nominal")p=intersect(p,0,INFINITY);
    if(name=="thrust_percent_of_nominal"||name=="burn_time_percent_of_nominal"||name=="first_parachute_cds_m2")p=intersect(p,std::nextafter(0.,INFINITY),INFINITY);
    if(name=="launch_elevation_deg")return intersect(p,0,90);
    // Thrust-axis inputs are absolute values sampled within the field's own limits.
    if(name.rfind("thrust_tilt_",0)==0||(name.rfind("thrust_offset_",0)==0&&name!="thrust_offset_n")||name.rfind("tvc_",0)==0)for(const auto& parameter:fixed_parameters())if(name==parameter.name){const auto& f=schema_.field(parameter.target);return intersect(p,f.at("min").get<double>(),f.at("max").get<double>());}
    if(name.rfind("fin_",0)==0){const auto& f=fin_schema().field("angle_1");return intersect(p,f.at("min").get<double>(),f.at("max").get<double>());}
    if(name=="lcp_offset_mm")return intersect(p,-*std::min_element(cp_.begin(),cp_.end()),length_-*std::max_element(cp_.begin(),cp_.end()));
    if(name=="dry_cg_mm"){
        double mass=sampled.value("dry_mass_kg",n("structure.dry_mass")),q=1/mass,lo=-INFINITY,hi=INFINITY;for(auto [a,b]:lower_)lo=std::max(lo,a+b*q);for(auto [a,b]:upper_)hi=std::min(hi,a+b*q);
        if(available_>=0){double radius=std::sqrt(std::max(0.,available_/included_-available_*q))*1000;lo=std::max(lo,inward(center_-radius,INFINITY));hi=std::min(hi,inward(center_+radius,-INFINITY));}if(position_reference(state_.value("structure.dry_cg_base",Json("Tail")),"structure.dry_cg")=="Nose"){double oldlo=lo;lo=length_-hi;hi=length_-oldlo;}return intersect(p,lo,hi);
    }
    if(name=="wind_speed_percent_of_nominal"&&wind_max_>0){double cap=100*150/wind_max_;if(p.first!=p.second)cap=inward(cap,-INFINITY);return intersect(p,0,cap);}
    return p;
}
bool normal_sampling(const Json& state){return state.value("uncertainty.distribution",std::string("Uniform"))=="Normal"&&state.value("comparison.mode",std::string("Nominal"))!="Input";}
namespace {
double normal_share(double x){return std::erfc(-x/std::sqrt(2.))/2;}
// The point of the normal distribution between two bounds (in sigma) below which the given share of its cases lies.
double normal_between(double low,double high,double share){
    const double from=normal_share(low),target=from+(normal_share(high)-from)*share;
    for(int i=0;i<60;++i){const double middle=(low+high)/2;(normal_share(middle)<target?low:high)=middle;}return (low+high)/2;
}
}
Draw SamplingDomain::draw(uint64_t seed,size_t index,bool include_state,const std::vector<double>* coordinates)const{size_t coordinate=0;std::mt19937_64 rng(mix(seed)^mix(index));Draw draw{include_state?state_:Json::object(),Json::object(),Json::object(),Json::object()};draw.samples.get_ref<Json::object_t&>().reserve(parameters_.size()*2);for(const auto& p:parameters_){
        const auto& parameter=p.parameter;const auto& key=p.key;double nominal=p.nominal,width=p.width,half=p.half,value=nominal;
        double uniform=std::generate_canonical<double,53>(rng);if(!p.active&&(control_angle(parameter.target)||fin_key(parameter.target)))continue;// no columns for surfaces that are not there
        if(width>0){auto requested=std::pair<double,double>{uncertainty_one_sided(key)?nominal:nominal-half,nominal+half};auto bounds=this->bounds(key,requested,draw.samples);if(coordinates)uniform=coordinates->at(coordinate);++coordinate;value=bounds.first+(bounds.second-bounds.first)*uniform;if(!coordinates&&half>0&&bounds.second>bounds.first&&normal_sampling(state_))value=std::clamp(nominal+half/3*normal_between((bounds.first-nominal)/half*3,(bounds.second-nominal)/half*3,uniform),bounds.first,bounds.second);draw.ranges[key]={{"requested_min",requested.first},{"requested_max",requested.second},{"effective_min",bounds.first},{"effective_max",bounds.second},{"bounded",bounds!=requested},{"input_width",width},{"input_width_unit",p.unit}};draw.deviations[key]=half?(value-nominal)/half:0;}
        if(parameter.name=="launch_azimuth_deg"){value=std::fmod(value,360.);if(value<0)value+=360.;}if(key!=parameter.name)draw.samples[parameter.name]=p.original;draw.samples[key]=value;if(include_state&&p.active&&!parameter.target.empty())set_setting(draw.state,parameter.target,value);
    }if(include_state){draw.state["sim.mode"]="Single";}return draw;}
size_t SamplingDomain::dimension()const{size_t count=0;for(const auto& p:parameters_)count+=p.width>0;return count;}
std::vector<double> SamplingDomain::coordinates(const Json& ranges,const Json& deviations)const{std::vector<double> result;for(const auto& p:parameters_){if(!(p.width>0))continue;auto range=ranges.find(p.key),deviation=deviations.find(p.key);if(range==ranges.end()||deviation==deviations.end())return {};
        // Recovered from the deviation, which keeps the azimuth unwrapped.
        double lo=range->at("effective_min"),hi=range->at("effective_max"),value=p.nominal+deviation->get<double>()*p.half;result.push_back(hi>lo?std::clamp((value-lo)/(hi-lo),0.,1.):.5);}return result;}
CmaSearch::CmaSearch(size_t dimension,uint64_t seed,std::vector<double> start):n_(dimension),rng_(mix(seed)^mix(0x434d412d4553ULL)){restart(std::move(start));}
double CmaSearch::uniform(){return std::generate_canonical<double,53>(rng_);}
// Box-Muller: the standard library's normal_distribution is not the same on every platform.
double CmaSearch::normal(){double u=1-uniform(),v=uniform();return std::sqrt(-2*std::log(u))*std::cos(2*pi*v);}
void CmaSearch::restart(Vector start){mean_=std::move(start);sigma_=.3;pc_.assign(n_,0.);ps_.assign(n_,0.);d_.assign(n_,1.);c_.assign(n_,Vector(n_,0.));for(size_t i=0;i<n_;++i)c_[i][i]=1;b_=c_;generation_=stagnation_=0;best_=INFINITY;}
// Cyclic Jacobi eigendecomposition C = B diag(D^2) B^T (n: some tens at most, every vehicle and payload input sampled).
void CmaSearch::decompose(){auto a=c_;b_.assign(n_,Vector(n_,0.));for(size_t i=0;i<n_;++i)b_[i][i]=1;
    for(int sweep=0;sweep<60;++sweep){double off=0,diagonal=0;for(size_t i=0;i<n_;++i){diagonal+=a[i][i]*a[i][i];for(size_t j=i+1;j<n_;++j)off+=a[i][j]*a[i][j];}if(off<=1e-28*diagonal)break;
        for(size_t p=0;p<n_;++p)for(size_t q=p+1;q<n_;++q){if(a[p][q]==0)continue;double theta=(a[q][q]-a[p][p])/(2*a[p][q]),t=(theta>=0?1.:-1.)/(std::abs(theta)+std::sqrt(theta*theta+1)),c=1/std::sqrt(t*t+1),s=t*c;
            for(size_t k=0;k<n_;++k){double x=a[k][p],y=a[k][q];a[k][p]=c*x-s*y;a[k][q]=s*x+c*y;}
            for(size_t k=0;k<n_;++k){double x=a[p][k],y=a[q][k];a[p][k]=c*x-s*y;a[q][k]=s*x+c*y;}
            for(size_t k=0;k<n_;++k){double x=b_[k][p],y=b_[k][q];b_[k][p]=c*x-s*y;b_[k][q]=s*x+c*y;}}}
    for(size_t i=0;i<n_;++i)d_[i]=std::sqrt(std::max(a[i][i],1e-20));}
std::vector<std::vector<double>> CmaSearch::ask(size_t count){batches_.push_back({run_,{}});auto& candidates=batches_.back().candidates;std::vector<Vector> result;for(size_t k=0;k<count;++k){Vector z(n_),x=mean_;for(auto& value:z)value=normal();for(size_t i=0;i<n_;++i)for(size_t j=0;j<n_;++j)x[i]+=sigma_*b_[i][j]*d_[j]*z[j];candidates.push_back(x);for(auto& value:x)value=std::clamp(value,0.,1.);result.push_back(std::move(x));}return result;}
void CmaSearch::tell(const std::vector<double>& scores){if(batches_.empty())return;
    // Generations drawn before a restart no longer describe the current distribution.
    auto batch=std::move(batches_.front());batches_.pop_front();const auto& candidates=batch.candidates;const size_t lambda=candidates.size();if(batch.run!=run_||lambda<population||scores.size()!=lambda)return;
    double low=INFINITY,high=-INFINITY;size_t finite=0;for(double s:scores)if(std::isfinite(s)){low=std::min(low,s);high=std::max(high,s);++finite;}
    auto random_start=[&]{Vector start(n_);for(auto& value:start)value=uniform();++run_;restart(std::move(start));};
    const size_t mu=lambda/2;if(finite<mu){random_start();return;}
    Vector value(lambda);std::vector<size_t> order(lambda);for(size_t k=0;k<lambda;++k){order[k]=k;double outside=0;for(double x:candidates[k]){double d=x-std::clamp(x,0.,1.);outside+=d*d;}value[k]=std::isfinite(scores[k])?scores[k]+(high-low)*10*outside:INFINITY;}
    std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b){return value[a]<value[b];});
    Vector w(mu);double total=0,squares=0;for(size_t k=0;k<mu;++k){w[k]=std::log(mu+.5)-std::log(k+1.);total+=w[k];}for(auto& x:w){x/=total;squares+=x*x;}
    const double n=double(n_),mueff=1/squares,cc=(4+mueff/n)/(n+4+2*mueff/n),cs=(mueff+2)/(n+mueff+5),c1=2/((n+1.3)*(n+1.3)+mueff),cmu=std::min(1-c1,2*(mueff-2+1/mueff)/((n+2)*(n+2)+mueff)),damping=1+2*std::max(0.,std::sqrt((mueff-1)/(n+1))-1)+cs,chi=std::sqrt(n)*(1-1/(4*n)+1/(21*n*n));
    auto old=mean_;std::fill(mean_.begin(),mean_.end(),0.);for(size_t k=0;k<mu;++k)for(size_t i=0;i<n_;++i)mean_[i]+=w[k]*candidates[order[k]][i];
    Vector y(n_),projected(n_,0.),white(n_,0.);for(size_t i=0;i<n_;++i)y[i]=(mean_[i]-old[i])/sigma_;
    for(size_t j=0;j<n_;++j){for(size_t i=0;i<n_;++i)projected[j]+=b_[i][j]*y[i];projected[j]/=d_[j];}for(size_t i=0;i<n_;++i)for(size_t j=0;j<n_;++j)white[i]+=b_[i][j]*projected[j];
    ++generation_;double length=0;for(size_t i=0;i<n_;++i){ps_[i]=(1-cs)*ps_[i]+std::sqrt(cs*(2-cs)*mueff)*white[i];length+=ps_[i]*ps_[i];}length=std::sqrt(length);
    bool moving=length/std::sqrt(1-std::pow(1-cs,2.*generation_))/chi<1.4+2/(n+1);for(size_t i=0;i<n_;++i)pc_[i]=(1-cc)*pc_[i]+(moving?std::sqrt(cc*(2-cc)*mueff)*y[i]:0.);
    for(size_t i=0;i<n_;++i)for(size_t j=0;j<=i;++j){double rank=0;for(size_t k=0;k<mu;++k)rank+=w[k]*(candidates[order[k]][i]-old[i])*(candidates[order[k]][j]-old[j])/(sigma_*sigma_);
        c_[i][j]=(1-c1-cmu+(moving?0.:c1*cc*(2-cc)))*c_[i][j]+c1*pc_[i]*pc_[j]+cmu*rank;c_[j][i]=c_[i][j];}
    sigma_*=std::exp(cs/damping*(length/chi-1));decompose();
    // A run ends when the search has shrunk to 0.1% of the ranges or its best score has not improved by 0.0001 for 16 generations (160 cases).
    if(low<best_-1e-4){best_=low;stagnation_=0;}else ++stagnation_;
    double widest=*std::max_element(d_.begin(),d_.end())*sigma_;if(!std::isfinite(widest)||widest<1e-3||stagnation_>=16)random_start();
}
Json apply_samples(const StateSchema& schema,const Json& state,const Json& source,const Json& sample){
    Json model=source;auto value=[&](const char* name,double fallback){return sample.value(name,fallback);};double mass=value("dry_mass_kg",schema.numeric_value("structure.dry_mass",state.at("structure.dry_mass"))),cg=value("dry_cg_mm",schema.numeric_value("structure.dry_cg",state.at("structure.dry_cg"))),length=schema.numeric_value("structure.length",state.at("structure.length"));if(position_reference(state.value("structure.dry_cg_base",Json("Tail")),"structure.dry_cg")=="Nose")cg=length-cg;cg*=.001;
    double thrust=value("thrust_percent_of_nominal",100)/100,burn=value("burn_time_percent_of_nominal",100)/100,thrustOffset=value("thrust_offset_n",0),timeOffset=value("burn_time_offset_s",0);if(timeOffset!=0)burn+=timeOffset/source.at("launcher").at("mass").at("engine").at("times").back().get<double>();if(thrust<=0||burn<=0)throw std::invalid_argument("Nonpositive engine factor");
    // Thrust factor/offset and burn-time factor applied to one engine table (vehicle and payload use the same rules).
    auto transform=[](Json& engine,double thrust,double burn,double thrustOffset){
        for(auto& t:engine["times"])t=t.get<double>()*burn;for(auto& t:engine["thrust"])t=t.get<double>()*thrust+thrustOffset;
        // A measured mdot column is a mass flow, not a thrust: thrust factors/offsets do not apply to it. The burn-time
        // factor stretches its time axis, so the rate is divided by the factor to keep the specified consumption.
        bool mdot=engine.value("mass_flow_source",std::string("thrust"))=="mdot";
        if(engine.contains("mass_flow_weight"))for(auto& w:engine["mass_flow_weight"])w=mdot?w.get<double>()/burn:w.get<double>()*thrust+thrustOffset;
        // A negative offset can take part of the history below zero: a knot is added where the thrust (or the mass-flow weight) crosses zero, the
        // other columns are interpolated linearly there, and the offset thrust and weight are applied as zero below it. The fuel and oxidizer
        // rates are then shared out over the clamped weights; a measured mdot keeps its rates, and its cumulative columns follow them by the trapezoid rule.
        const bool knotted=thrustOffset<0;if(knotted){
            const bool weighted=engine.contains("mass_flow_weight");std::vector<std::string> columns{"thrust","fuel_rate","oxidizer_rate"};if(weighted)columns.push_back("mass_flow_weight");
            auto signal=[&](const char* key,size_t i){return engine.at(key)[i].get<double>();};Json times=Json::array();std::map<std::string,Json> out;for(const auto& c:columns)out[c]=Json::array();
            auto push=[&](size_t i,double f){double t0=engine.at("times")[i].get<double>();times.push_back(f==0?t0:t0+f*(engine.at("times")[i+1].get<double>()-t0));for(const auto& c:columns){double y0=signal(c.c_str(),i);out[c].push_back(f==0?y0:y0+f*(signal(c.c_str(),i+1)-y0));}};
            const size_t count=engine.at("times").size();for(size_t i=0;i<count;++i){push(i,0);if(i+1==count)continue;std::vector<double> crossings;for(const char* key:{"thrust","mass_flow_weight"}){if(!engine.contains(key)||(mdot&&std::string(key)=="mass_flow_weight"))continue;double y0=signal(key,i),y1=signal(key,i+1);if((y0<0&&y1>0)||(y0>0&&y1<0))crossings.push_back(y0/(y0-y1));}std::sort(crossings.begin(),crossings.end());double t0=engine.at("times")[i].get<double>(),t1=engine.at("times")[i+1].get<double>(),last=t0;for(double f:crossings){double at=t0+f*(t1-t0);if(at>last&&at<t1){push(i,f);last=at;}}}
            engine["times"]=std::move(times);for(auto& [c,v]:out){if(c=="thrust"||(c=="mass_flow_weight"&&!mdot))for(auto& y:v)y=std::max(0.,y.get<double>());engine[c]=std::move(v);}
        }
        if(thrustOffset==0||mdot){for(const char* key:{"fuel_rate","oxidizer_rate"})for(auto& rate:engine[key])rate=rate.get<double>()/burn;}
        else{
            const auto& weights=engine.contains("mass_flow_weight")?engine.at("mass_flow_weight"):engine.at("thrust");const auto& times=engine.at("times");double impulse=0;for(size_t i=0;i<weights.size();++i){if(i)impulse+=(times[i].get<double>()-times[i-1].get<double>())*(weights[i].get<double>()+weights[i-1].get<double>())*.5;}if(!(impulse>0))throw std::invalid_argument("Nonpositive offset thrust impulse");
            for(const char* kind:{"fuel","oxidizer"}){double consumed=engine.at(std::string("initial_")+kind).get<double>()-engine.at(std::string("final_")+kind).get<double>();Json rates=Json::array(),cumulative=Json::array();double total=0;for(size_t i=0;i<weights.size();++i){rates.push_back(weights[i].get<double>()/impulse*consumed);if(i)total+=(times[i].get<double>()-times[i-1].get<double>())*(rates[i].get<double>()+rates[i-1].get<double>())*.5;cumulative.push_back(total);}engine[std::string(kind)+"_rate"]=std::move(rates);engine[std::string("cumulative_")+kind]=std::move(cumulative);}
        }
        if(knotted&&mdot){
            for(const char* kind:{"fuel","oxidizer"}){const auto& rates=engine.at(std::string(kind)+"_rate");const auto& ts=engine.at("times");Json cumulative=Json::array();double total=engine.at(std::string("cumulative_")+kind)[0].get<double>();for(size_t i=0;i<rates.size();++i){if(i)total+=(ts[i].get<double>()-ts[i-1].get<double>())*(rates[i].get<double>()+rates[i-1].get<double>())*.5;cumulative.push_back(total);}engine[std::string("cumulative_")+kind]=std::move(cumulative);}
        }
    };
    for(const char* branch:{"launcher","flight","detached_flight"}){
        auto& m=model[branch]["mass"];m["dry_mass"]=mass;m["dry_cg"]=cg;m["payload_cg"]=cg;
        transform(m["engine"],thrust,burn,thrustOffset);
    }
    if(model.contains("stage")){model["stage"]["dry_mass"]=mass;model["stage"]["dry_cg"]=cg;}
    // The thrust axis, the thrust line and the fin angles are rebuilt from the sampled inputs; the launcher takes its axial share from the flight axis.
    set_control(schema,state,sample,model);
    auto curve=[](Json& q,double factor,double offset){if(q.is_number())q=q.get<double>()*factor+offset;else for(auto& v:q["values"])v=v.get<double>()*factor+offset;};
    // What belongs to these coefficients follows them: the base drag the nozzle relieves, and the sets of two fins.
    auto related=[&](Json& flight,const std::string& prefix){
        const double drag=value((prefix+"cd_percent_of_nominal").c_str(),100)/100,given=read_curve(flight.at("cna")).at(0),lift=value((prefix+"cna_percent_of_nominal").c_str(),100)/100+(given>0?value((prefix+"cna_offset").c_str(),0)/given:0);
        if(flight.contains("jet_relief"))curve(flight["jet_relief"],drag,0);
        if(flight.contains("fin_asymmetry"))for(auto& set:flight["fin_asymmetry"]){curve(set["cna"],lift,0);set["cp"]=set["cp"].get<double>()*value((prefix+"lcp_percent_of_nominal").c_str(),100)/100+value((prefix+"lcp_offset_mm").c_str(),0)*.001;}};
    for(const char* branch:{"flight","detached_flight"}){if(model.contains("stage")&&branch!=std::string("flight"))continue;related(model[branch],"");curve(model[branch]["cd"],value("cd_percent_of_nominal",100)/100,value("cd_offset",0));curve(model[branch]["cna"],value("cna_percent_of_nominal",100)/100,value("cna_offset",0));curve(model[branch]["cp"],value("lcp_percent_of_nominal",100)/100,value("lcp_offset_mm",0)*.001);}model["launcher"]["cd"]=model["flight"]["cd"];if(model["flight"].contains("jet_relief"))model["launcher"]["jet_relief"]=model["flight"]["jet_relief"];
    double wind=value("wind_speed_percent_of_nominal",100)/100,windOffset=value("wind_speed_offset_m_s",0),angle=value("wind_direction_offset_deg",0)*(pi/180),co=std::cos(angle),si=std::sin(angle);
    for(const char* branch:{"launcher","flight","detached_flight","payload","payload_flight"})if(model.contains(branch)&&!model[branch].is_null()){auto& field=model[branch]["wind"];if(field.is_null())continue;auto& north=field["north"];auto& east=field["east"];for(size_t i=0;i<north.size();++i){double n=north[i],e=east[i];if(windOffset==0){north[i]=(n*co-e*si)*wind;east[i]=(n*si+e*co)*wind;}else{double speed=std::hypot(n,e),target=speed*wind+windOffset;if(target<0||target>150)throw std::invalid_argument("Offset wind speed outside 0..150 m/s");if(speed>0){n/=speed;e/=speed;}else{double direction=(field.contains("calm_direction_deg")&&field.at("calm_direction_deg")[i].is_number()?field.at("calm_direction_deg")[i].get<double>():schema.numeric_value("wind.single_direction",state.at("wind.single_direction"))+source.at("solver").at("azimuth_deg").get<double>()-schema.numeric_value("launch.azimuth",state.at("launch.azimuth")))*(pi/180);n=-std::cos(direction);e=-std::sin(direction);}north[i]=(n*co-e*si)*target;east[i]=(n*si+e*co)*target;}}}
    auto& solver=model["solver"];double az=value("launch_azimuth_deg",schema.numeric_value("launch.azimuth",state.at("launch.azimuth")))+solver["azimuth_deg"].get<double>()-schema.numeric_value("launch.azimuth",state.at("launch.azimuth"));az=std::fmod(az,360.);if(az<0)az+=360;double elevation=value("launch_elevation_deg",solver["elevation_deg"]);solver["azimuth_deg"]=az;solver["elevation_deg"]=elevation;
    double a=az*(pi/180),e=elevation*(pi/180);model["launcher"]["axis"]=State{std::cos(a)*std::cos(e),std::sin(a)*std::cos(e),-std::sin(e)};solver["parachute_cds_m2"]=value("first_parachute_cds_m2",solver["parachute_cds_m2"]);solver["parachute_deployment_timing_offset_s"]=value("first_parachute_timing_offset_s",solver["parachute_deployment_timing_offset_s"]);solver["second_parachute_cds_m2"]=value("second_parachute_cds_m2",solver["second_parachute_cds_m2"]);solver["second_parachute_deployment_timing_offset_s"]=value("second_parachute_timing_offset_s",solver.value("second_parachute_deployment_timing_offset_s",0.));solver["second_parachute_inflation_time_s"]=value("second_parachute_inflation_time_s",solver["second_parachute_inflation_time_s"]);solver["parachute_inflation_time_s"]=value("first_parachute_inflation_time_s",solver["parachute_inflation_time_s"]);
    // Payload: its own samples on payload_flight. The first stage is then derived from the sampled whole vehicle and the sampled payload.
    if(model.contains("payload_flight")&&!model["payload_flight"].is_null()){
        auto& pf=model["payload_flight"];auto& pm=pf["mass"];auto num=[&](const char* key){return schema.numeric_value(key,state.at(key));};
        double nominalMass=num("payload.structure.dry_mass"),nominalCg=num("payload.structure.dry_cg"),pmass=value("payload_dry_mass_kg",nominalMass),pcg=value("payload_dry_cg_mm",nominalCg);
        double pthrust=value("payload_thrust_percent_of_nominal",100)/100,pburn=value("payload_burn_time_percent_of_nominal",100)/100,pthrustOffset=value("payload_thrust_offset_n",0),ptimeOffset=value("payload_burn_time_offset_s",0);
        if(pthrust!=1||pburn!=1||pthrustOffset!=0||ptimeOffset!=0){if(ptimeOffset!=0)pburn+=ptimeOffset/pm.at("engine").at("times").back().get<double>();if(pthrust<=0||pburn<=0)throw std::invalid_argument("Nonpositive payload engine factor");transform(pm["engine"],pthrust,pburn,pthrustOffset);}
        if(pmass!=nominalMass||pcg!=nominalCg){
            double plength=num("payload.structure.length");
            if(position_reference(state.value("payload.structure.dry_cg_base",Json("Tail")),"payload.structure.dry_cg")=="Nose")pcg=plength-pcg;
            pm["dry_mass"]=pmass;pm["dry_cg"]=pcg*.001;pm["payload_cg"]=pcg*.001;}
        auto pinput=[&](const char* name,const char* key){return value(name,num(key));};
        double ptx=std::tan(pinput("payload_thrust_tilt_x_deg","payload.engine.thrust_tilt_x")*(pi/180)),pty=std::tan(pinput("payload_thrust_tilt_y_deg","payload.engine.thrust_tilt_y")*(pi/180)),ptilt=std::sqrt(1+ptx*ptx+pty*pty);
        if(state.value("payload.engine.enabled",false)){pf["thrust_axis"]=State{ptx/ptilt,pty/ptilt,1/ptilt};pf["thrust_point"]=State{pinput("payload_thrust_offset_x_mm","payload.engine.thrust_offset_x")*.001,pinput("payload_thrust_offset_y_mm","payload.engine.thrust_offset_y")*.001,0};if(pf.contains("gimbal")){pf["gimbal"]["axis"]=pf["thrust_axis"];pf["gimbal"]["point"]=pf["thrust_point"];}}
        related(pf,"payload_");curve(pf["cd"],value("payload_cd_percent_of_nominal",100)/100,value("payload_cd_offset",0));curve(pf["cna"],value("payload_cna_percent_of_nominal",100)/100,value("payload_cna_offset",0));curve(pf["cp"],value("payload_lcp_percent_of_nominal",100)/100,value("payload_lcp_offset_mm",0)*.001);
        solver["payload_parachute_cds_m2"]=value("payload_parachute_cds_m2",solver["payload_parachute_cds_m2"]);solver["payload_parachute_inflation_time_s"]=value("payload_parachute_inflation_time_s",solver["payload_parachute_inflation_time_s"]);
        model["payload_parachute_timing_offset_s"]=value("payload_parachute_timing_offset_s",model.value("payload_parachute_timing_offset_s",0.));
        solver["payload_second_parachute_cds_m2"]=value("payload_second_parachute_cds_m2",solver["payload_second_parachute_cds_m2"]);solver["payload_second_parachute_inflation_time_s"]=value("payload_second_parachute_inflation_time_s",solver["payload_second_parachute_inflation_time_s"]);
        solver["payload_second_parachute_deployment_timing_offset_s"]=value("payload_second_parachute_timing_offset_s",solver["payload_second_parachute_deployment_timing_offset_s"]);
        derive_first_stage(model);
    }
    return model;
}
}
