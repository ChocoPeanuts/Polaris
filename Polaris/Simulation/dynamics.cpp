#include "physics.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace polaris {
namespace {
using namespace detail;
Vec3 first3(const State13& y,size_t i) {return {y[i],y[i+1],y[i+2]};}
State6 translation(const State13& y) {return {y[0],y[1],y[2],y[3],y[4],y[5]};}
Quat quaternion(const State13& y) {return {y[9],y[10],y[11],y[12]};}
// unit: normalize() of the state's quaternion, as the diagnostics computed it.
State13 rigid_derivative(const State13& y,const Quat& unit,const Vec3& a,const Vec3& angular,const Vec3& w) {
    auto q=unit_quaternion_rate(unit,w);
    return {y[3],y[4],y[5],a[0],a[1],a[2],angular[0],angular[1],angular[2],q[0],q[1],q[2],q[3]};
}
Vec3 ned_to_eci(const Vec3& value,const Kinematics& k) {
    return mul(transpose(k.c_ie),mul(transpose(k.c_en),value));
}
Vec3 divide(const Vec3& a,const Vec3& b) {return {a[0]/b[0],a[1]/b[1],a[2]/b[2]};}
double inflation(double t,double deploy,double duration) {
    if(!std::isfinite(deploy)||t<deploy) return 0;
    if(duration<=0) return 1;
    double u=std::clamp((t-deploy)/duration,0.,1.);
    return u*u*(3-2*u);
}

}
using namespace detail;
Vec3 angular_acceleration(const Vec3& omega,const Vec3& inertia,const Vec3& moment) {
    check(omega,"angular rate must be finite");check(moment,"moment must be finite");
    for(double i:inertia) positive(i,"principal inertia must be positive");
    Vec3 momentum={inertia[0]*omega[0],inertia[1]*omega[1],inertia[2]*omega[2]};
    return divide(sub(moment,cross(omega,momentum)),inertia);
}
Vec3 aero_damping(double q,double speed,double area,double length,double clp,double cmq,double cnr,const Vec3& omega) {
    check(omega,"aerodynamic angular rate must be finite");
    if(speed<=eps) return {};
    double common=q*area/(2*speed);
    return {common*cmq*length*length*omega[0],common*cnr*length*length*omega[1],common*clp*length*length*omega[2]};
}
Vec3 drag(double density,double cds,const Vec3& air) {
    double speed=norm(air);
    return speed<=eps||cds<=0?Vec3{}:scale(air,-.5*density*cds*speed);
}
Vec3 aerodynamic_force(double density,double area,double cd,double cna,const Vec3& air) {
    // A continuous body-axis extension of the existing small-angle model.
    // The axial Z component shares the launcher's signed-speed law; transverse components
    // use sin(total incidence), avoiding atan2 branches and an arbitrary azimuth.
    // This is not measured full-angle aerodynamic data.
    double speed=norm(air),factor=-.5*density*area;
    return {factor*cna*speed*air[0],factor*cna*speed*air[1],
            factor*cd*air[2]*std::abs(air[2])};
}
double SurfaceMotion::at(size_t surface,double time) const {
    const auto& list=commands.at(surface);auto next=std::upper_bound(list.begin(),list.end(),time,[](double t,const Command& c){return t<c.time;});
    if(next==list.begin())return start.at(surface);
    const auto& c=*(next-1);const double turn=c.target-c.angle,done=rate*(time-c.time);return done>=std::abs(turn)?c.target:c.angle+std::copysign(done,turn);
}
void SurfaceMotion::command(size_t surface,double time,double target) {
    auto& list=commands.at(surface);const double previous=list.empty()?start.at(surface):list.back().target;if(target==previous)return;
    list.push_back({time,at(surface,time),target});
}
double SurfaceMotion::next_change(double time) const {
    double result=std::numeric_limits<double>::infinity();const double after=time+1e-9;auto consider=[&](double t){if(t>after)result=std::min(result,t);};
    for(const auto& list:commands) {
        auto next=std::upper_bound(list.begin(),list.end(),after,[](double t,const Command& c){return t<c.time;});
        if(next!=list.begin()){const auto& c=*(next-1);consider(c.time+std::abs(c.target-c.angle)/rate);}
        if(next!=list.end())consider(next->time);
    }
    return result;
}
double ControlFins::angle(size_t index,double time) const {return motion&&motion->driven[index]?motion->at(index,time):std::atan2(fins[index].sine,fins[index].cosine);}
ControlFins::Fin ControlFins::fin(size_t index,double time) const {
    auto result=fins[index];if(motion&&motion->driven[index]){const double value=motion->at(index,time);result.sine=std::sin(value);result.cosine=std::cos(value);}return result;
}
ControlFins::Load ControlFins::load(double time,double density,double mach,const Vec3& air,const Vec3& omega,double cg) const {
    Load result{};const double factor=-.5*density*area*cna.at(mach);
    for(size_t i=0;i<fins.size();++i) {
        const auto fin=this->fin(i,time);if(fin.sine==0)continue;
        Vec3 arm={radius*fin.x,radius*fin.y,cp-cg},neutral={-fin.y,fin.x,0},normal={-fin.y*fin.cosine,fin.x*fin.cosine,-fin.sine};
        auto local=add(air,cross(omega,arm));
        auto force=scale(sub(scale(normal,dot(local,normal)),scale(neutral,dot(local,neutral))),factor*norm(local));
        result.force=add(result.force,force);result.moment=add(result.moment,cross(arm,force));
    }
    return result;
}
double ControlFins::axial(double time,double density,double mach,double speed,double forward) const {
    double squares=0;for(size_t i=0;i<fins.size();++i){const auto fin=this->fin(i,time);squares+=fin.sine*fin.sine;}
    return -.5*density*area*cna.at(mach)*squares*speed*forward;
}
double Gimbal::angle(size_t axis,double time) const {return motion&&motion->driven[axis]?motion->at(axis,time):angles[axis];}
ThrustLine Gimbal::line(double time) const {
    // The smallest rotation that takes the body axis to the gimbal direction.
    const double x=std::tan(angle(0,time)),y=std::tan(angle(1,time)),length=std::sqrt(1+x*x+y*y);
    const Vec3 target={x/length,y/length,1/length},turn={-target[1],target[0],0},center={0,0,pivot};
    auto rotate=[&](const Vec3& v){return add(add(scale(v,target[2]),cross(turn,v)),scale(turn,dot(turn,v)/(1+target[2])));};
    return {rotate(neutral.axis),add(center,rotate(sub(neutral.point,center)))};
}
PointKinematics moving_body_point(const Vec3& position,const Vec3& velocity,const Vec3& a,const Mat3& c,
                                  const Vec3& w,const Vec3& angular,const Vec3& r,const Vec3& rd,const Vec3& rdd) {
    check(position,"point position must be finite");check(velocity,"point velocity must be finite");
    check(a,"point acceleration must be finite");check(c,"rotation must be finite");
    check(w,"angular rate must be finite");check(angular,"angular acceleration must be finite");
    check(r,"body point must be finite");check(rd,"body point rate must be finite");check(rdd,"body point acceleration must be finite");
    auto relative_v=add(cross(w,r),rd);
    auto relative_a=add(add(cross(angular,r),cross(w,cross(w,r))),add(scale(cross(w,rd),2),rdd));
    return {add(position,mul(c,r)),add(velocity,mul(c,relative_v)),add(a,mul(c,relative_a))};
}
Flight::Flight(std::shared_ptr<MassModel> m,std::shared_ptr<Wind> w,Curve drag_curve,Curve normal_curve,Curve cp_curve,
               double a,double l,Curve roll,Curve pitch,Curve yaw,double reference,Vec3 axis)
    :mass(std::move(m)),wind(std::move(w)),cd(std::move(drag_curve)),cna(std::move(normal_curve)),cp(std::move(cp_curve)),
     clp(std::move(roll)),cmq(std::move(pitch)),cnr(std::move(yaw)),area(a),length(l),reference_altitude(reference),thrust_axis(axis) {}
DirectionalCp directional_cp(double cna,double cp,const std::vector<FinAsymmetry>& sets,double mach) {
    // Along the direction at angle p the slope is cna-k.e and its first moment cna*cp-m.e, e the unit vector at 2p.
    double k[2]{},m[2]{};for(const auto& set:sets){const double c=set.cna.at(mach);k[0]+=c*set.cosine;k[1]+=c*set.sine;m[0]+=c*set.cp*set.cosine;m[1]+=c*set.cp*set.sine;}
    const double strength=std::hypot(k[0],k[1]),least=cna-strength;if(!(least>1e-9*std::abs(cna)))return {least,cp};
    // The largest ratio x of the two: (M-xK)^2=|m-xk|^2.
    const double moment=cna*cp,a=(cna-strength)*(cna+strength),b=moment*cna-m[0]*k[0]-m[1]*k[1],c=(moment-std::hypot(m[0],m[1]))*(moment+std::hypot(m[0],m[1]));
    return {least,(b+std::sqrt(std::max(0.,b*b-a*c)))/a};
}
AirData air_data(const Kinematics& k,const Mat3& c,const std::shared_ptr<Wind>& wind,double reference,const std::shared_ptr<HeightDatum>& datum,bool angles) {
    auto heights=datum_heights(k.llh,datum);auto atm=wind->air.at(heights[0]);auto wind_value=wind->at(std::max(0.,heights[1]-reference));
    auto an=sub(k.velocity_ned,wind_value),ab=mul(c,an);
    double speed=norm(ab),alpha=0,beta=0,mach=0,q=0;
    if(speed>eps) {if(angles){alpha=std::atan2(ab[1],ab[2]);beta=std::atan2(ab[0],std::hypot(ab[2],ab[1]));}mach=speed/atm[3];q=.5*atm[2]*speed*speed;}
    return {wind_value,an,ab,speed,alpha,beta,atm[2],atm[3],mach,q,atm[1],atm[0]};
}
FlightDiagnostics Flight::diagnostics(const State13& y,double t,int side) const {return diagnostics(y,t,side,true);}
FlightDiagnostics Flight::diagnostics(const State13& y,double t,int side,bool angles) const {
    check(y,"flight must be a finite 13-vector");
    FlightDiagnostics d{};d.kin=kinematics(translation(y),t);d.attitude=normalize(quaternion(y));d.c_nb=unit_ned_to_body(d.attitude);
    auto omega=first3(y,6);
    d.omega_ned=sub(omega,mul(d.c_nb,ned_rotation(d.kin)));
    d.air=air_data(d.kin,d.c_nb,wind,reference_altitude,height_datum,angles);
    const auto& air_b=d.air.velocity_body;
    double speed=d.air.speed,mach=d.air.mach,q=d.air.q;
    d.sample=mass->engine->at(t,side);d.mass=mass->from_sample(d.sample);
    const auto line=thrust_line(t);
    d.thrust=scale(line.axis,mass->engine->effective_thrust(d.sample,d.air.pressure));
    double drag_coefficient=std::max(0.,cd.at(mach)-(mass->engine->burning(t,side)?jet_relief.at(mach):0.)),normal_coefficient=cna.at(mach);
    d.aero=aerodynamic_force(d.air.density,area,drag_coefficient,normal_coefficient,air_b);
    const auto body_aero=d.aero;Vec3 fin_moment{};
    for(const auto& set:fins) {auto load=set->load(t,d.air.density,mach,air_b,d.omega_ned,d.mass.cg);d.aero=add(d.aero,load.force);fin_moment=add(fin_moment,load.moment);}
    d.force_eci=ned_to_eci(mul(transpose(d.c_nb),add(d.thrust,d.aero)),d.kin);
    d.gravity=gravity(d.kin.position_eci);d.acceleration=add(d.gravity,scale(d.force_eci,1/d.mass.mass));
    const double mean_cp=cp.at(mach);double arm=mean_cp-d.mass.cg;
    d.aero_moment={-arm*body_aero[1],arm*body_aero[0],0};
    // The reported CP is the input one: the whole body with the control fins at zero deflection.
    if(!fins.empty())d.aero_moment=add(d.aero_moment,fin_moment);
    d.aero_damping=aero_damping(q,speed,area,length,clp.at(mach),cmq.at(mach),cnr.at(mach),d.omega_ned);
    // The direction-dependent part of sets of two fins: the force, its moment, and the damping that couples pitch and yaw.
    for(const auto& set:asymmetry) {
        const double factor=-.5*d.air.density*area*speed,xx=set.xx(mach),xy=set.xy(mach),coupling=factor*xy*set.arm*set.arm;
        const Vec3 force={factor*(xx*air_b[0]+xy*air_b[1]),factor*(xy*air_b[0]-xx*air_b[1]),0};const double lever=set.cp-d.mass.cg;
        d.aero=add(d.aero,force);d.aero_moment=add(d.aero_moment,Vec3{-lever*force[1],lever*force[0],0});
        d.aero_damping=add(d.aero_damping,Vec3{-coupling*d.omega_ned[1],-coupling*d.omega_ned[0],0});
    }
    d.cp=asymmetry.empty()?mean_cp:directional_cp(normal_coefficient,mean_cp,asymmetry,mach).cp;
    d.jet_damping=mass->jet_moment(omega,length,d.sample,d.mass);
    d.total_moment=add(add(d.aero_moment,d.aero_damping),d.jet_damping);
    if(line.axis[0]!=0||line.axis[1]!=0||line.point[0]!=0||line.point[1]!=0) {d.thrust_moment=cross(sub(line.point,Vec3{0,0,d.mass.cg}),d.thrust);d.total_moment=add(d.total_moment,d.thrust_moment);}
    d.angular_acceleration=angular_acceleration(omega,d.mass.inertia,d.total_moment);
    d.aero_power=dot(d.aero_damping,omega);d.jet_power=dot(d.jet_damping,omega);
    check(d.acceleration,"non-finite flight physics");check(d.angular_acceleration,"non-finite flight physics");
    return d;
}
State13 Flight::derivative(double t,const State13& y,int side) const {
    auto d=diagnostics(y,t,side,false);return rigid_derivative(y,d.attitude,d.acceleration,d.angular_acceleration,d.omega_ned);
}
Launcher::Launcher(std::shared_ptr<MassModel> m,std::shared_ptr<Wind> w,Vec3 o,Vec3 axis_value,double rail_value,
                   double upper,double lower,double a,Curve drag_curve,double reference)
    :mass(std::move(m)),wind(std::move(w)),origin(o),axis(axis_value),rail(rail_value),upper_lug(upper),
     lower_lug(lower),area(a),reference_altitude(reference),cd(std::move(drag_curve)) {
    site=SiteFrame(origin);axis_ecef=mul(site.ned_t,axis);
}
LauncherDiagnostics Launcher::diagnostics(const State2& y,double t,int side) const {return diagnostics(y,t,side,true);}
LauncherDiagnostics Launcher::diagnostics(const State2& y,double t,int side,bool position) const {
    check(y,"launcher must be finite");
    const auto& ce=site.ned;auto cie=eci_to_ecef(t);
    auto pe=add(site.ecef,mul(site.ned_t,scale(axis,y[0]-lower_lug)));/* the launch point is the lower lug at rest; y[0] is the tail travel */
    auto eng=mass->engine->at(t,side);auto props=mass->from_sample(eng);
    auto cg=mass->cg_kinematics(eng,props,t,side);
    auto pcge=add(pe,mul(site.ned_t,scale(axis,props.cg)));
    Vec3 llh{};if(position)llh=ecef_to_llh(pe);auto cg_llh=ecef_to_llh(pcge);
    auto heights=datum_heights(cg_llh,height_datum);
    auto air=sub(scale(axis,y[1]+cg[1]),wind->at(std::max(0.,heights[1]-reference_altitude)));
    double ar=dot(axis,air);auto atm=wind->air.at(heights[0]);
    double aero=-.5*atm[2]*std::max(0.,cd.at(norm(air)/atm[3])-(mass->engine->burning(t,side)?jet_relief.at(norm(air)/atm[3]):0.))*area*ar*std::abs(ar);
    for(const auto& set:fins)aero+=set->axial(t,atm[2],norm(air)/atm[3],norm(air),ar);
    double thrust=mass->engine->effective_thrust(eng,atm[1]);
    auto gn=mul(ce,mul(cie,gravity(mul(transpose(cie),pcge))));
    Vec3 rotation={0.,0.,earth_rotation};const auto& axis_e=axis_ecef;
    double frame_acceleration=dot(axis_e,cross(rotation,cross(rotation,pcge)));
    // Coriolis projection is zero for motion parallel to a fixed straight rail.
    double gravitational=props.mass*dot(axis,gn),net=thrust*(gimbal&&gimbal->motion?gimbal->line(t).axis[2]:thrust_axial)+aero+gravitational-props.mass*frame_acceleration;
    // Along-rail CG position = tail position + cg(t), with the existing closure.
    // Contact requires N = m*cg_ddot - net >= 0, not merely net <= 0.
    double free_acceleration=net/props.mass-cg[2];
    bool held=y[0]<=0&&y[1]<=0&&free_acceleration<=0;
    return {y[0],held?0:y[1],llh,air,ar,thrust,eng.thrust,aero,gravitational,net,
            held?0:free_acceleration,y[0]-lower_lug+std::min(upper_lug,lower_lug)-rail,free_acceleration,
            held?-props.mass*free_acceleration:0.,frame_acceleration,held};
}
State2 Launcher::derivative(double t,const State2& y,int side) const {
    auto d=diagnostics(y,t,side,false);return d.held?State2{}:State2{d.velocity,d.acceleration};
}
State2 Launcher::released_derivative(double t,const State2& y,int side) const {
    auto d=diagnostics(y,t,side,false);return {y[1],d.free_acceleration};
}
Parachute::Parachute(std::shared_ptr<Wind> w,double m,double a,double start,double duration,double a2,double start2,
                     double duration2,double reference,std::shared_ptr<MassModel> attached,std::shared_ptr<MassModel> detached,double separation_time)
    :wind(std::move(w)),attached_mass(std::move(attached)),detached_mass(std::move(detached)),
     mass(m),cds(a),deploy(start),inflation(duration),second_cds(a2),second_deploy(start2),
     second_inflation(duration2),reference_altitude(reference),separation(separation_time) {}
std::array<double,2> Parachute::coefficients(double t,int side) const {
    double factor=side<0&&t==deploy?0.:polaris::inflation(t,deploy,inflation);
    double second=side<0&&t==second_deploy?0.:polaris::inflation(t,second_deploy,second_inflation);
    return {factor,cds*factor+second_cds*second};
}
TranslationDiagnostics Parachute::diagnostics(const State6& y,double t,int side) const {
    TranslationDiagnostics d{};d.kin=kinematics(y,t);auto heights=datum_heights(d.kin.llh,height_datum);d.atmosphere=wind->air.at(heights[0]);
    d.air=sub(d.kin.velocity_ned,wind->at(std::max(0.,heights[1]-reference_altitude)));
    auto values=coefficients(t,side);d.factor=values[0];d.cds=values[1];
    d.drag_ned=drag(d.atmosphere[2],d.cds,d.air);d.drag_eci=ned_to_eci(d.drag_ned,d.kin);d.gravity=gravity(d.kin.position_eci);
    double m=mass;
    if(attached_mass) m=(detached_mass&&(t>separation||(t==separation&&side>=0))?detached_mass:attached_mass)->at(t).mass;
    positive(m,"parachute instantaneous mass must be positive");
    d.acceleration=add(d.gravity,scale(d.drag_eci,1/m));return d;
}
std::shared_ptr<Flight> Recovery::body_model(double t,int side) const {
    return (t>canopy_model->separation||(t==canopy_model->separation&&side>=0))?detached:attached;
}
namespace {
Vec3 inertia_solve(const Mat3& inertia,const Vec3& rhs){
    Mat3 l{};for(size_t i=0;i<3;++i)for(size_t j=0;j<=i;++j){double v=inertia[i*3+j];for(size_t k=0;k<j;++k)v-=l[i*3+k]*l[j*3+k];if(i==j){if(!std::isfinite(v)||v<=0)throw std::invalid_argument("#LOC_Recovery_Error_Inertia");l[i*3+j]=std::sqrt(v);}else l[i*3+j]=v/l[j*3+j];}
    Vec3 y{},x{};for(size_t i=0;i<3;++i){double v=rhs[i];for(size_t j=0;j<i;++j)v-=l[i*3+j]*y[j];y[i]=v/l[i*3+i];}for(int i=2;i>=0;--i){double v=y[size_t(i)];for(int j=i+1;j<3;++j)v-=l[size_t(j*3+i)]*x[size_t(j)];x[size_t(i)]=v/l[size_t(i*3+i)];}return x;
}
}
Vec3 tensor_angular_acceleration(const Vec3& omega,const Mat3& inertia,const Vec3& moment){check(omega,"Nonfinite recovery angular rate");check(inertia,"Nonfinite recovery inertia");check(moment,"Nonfinite recovery moment");return inertia_solve(inertia,sub(moment,cross(omega,mul(inertia,omega))));}
RecoveryMassProperties recovery_mass_properties(const Flight& model,const RecoverySettings& settings,double t,int side){
    auto sample=model.mass->engine->at(t,side);return recovery_mass_properties(model,settings,sample,model.mass->from_sample(sample),t,side);}
RecoveryMassProperties recovery_mass_properties(const Flight& model,const RecoverySettings& settings,const EngineSample& sample,const MassProperties& mass,double t,int side){
    RecoveryMassProperties result{};result.mass=mass;auto& p=result.mass;double total=p.mass,mc=settings.canopy_mass,mb=total-mc;positive(mb,"Recovery canopy mass must be below vehicle mass");auto original=model.mass->cg_kinematics(sample,mass,t,side);Vec3 cg={0,0,p.cg},rate={0,0,original[1]},acceleration={0,0,original[2]};auto delta=sub(cg,settings.attachment);double mr=-sample.total_rate();auto slopes=model.mass->engine->rate_derivatives(t,side);double ma=-slopes[0]-slopes[1],h=mc/mb,hr=-mc*mr/(mb*mb),ha=2*mc*mr*mr/(mb*mb*mb)-mc*ma/(mb*mb);
    result.cg=add(cg,scale(delta,h));result.cg_rate=add(scale(rate,1+h),scale(delta,hr));result.cg_acceleration=add(add(scale(acceleration,1+h),scale(rate,2*hr)),scale(delta,ha));
    double factor=mc*total/mb,r2=dot(delta,delta);for(size_t i=0;i<3;++i)for(size_t j=0;j<3;++j)result.inertia[i*3+j]=(i==j?p.inertia[i]:0)-factor*((i==j?r2:0)-delta[i]*delta[j]);inertia_solve(result.inertia,{});
    p.mass=mb;p.dry_mass-=mc;p.cg=result.cg[2];for(size_t i=0;i<3;++i)p.inertia[i]=result.inertia[i*3+i];return result;
}
State19 Recovery::initial(const State13& y,double t) const {
    State19 result{};std::copy(y.begin(),y.end(),result.begin());auto model=body_model(t);auto d=model->diagnostics(y,t);
    auto c=mul(mul(transpose(d.kin.c_ie),transpose(d.kin.c_en)),transpose(d.c_nb));
    auto arm=settings.attachment;arm[2]-=d.mass.cg;auto point=add(d.kin.position_eci,mul(c,arm));
    auto rates=model->mass->cg_kinematics(t);auto relative=add(cross(first3(y,6),arm),Vec3{0,0,-rates[1]});auto velocity=add(d.kin.velocity_eci,mul(c,relative));
    auto props=recovery_mass_properties(*model,settings,t);auto shift=sub(props.cg,Vec3{0,0,d.mass.cg});auto shift_rate=sub(props.cg_rate,Vec3{0,0,rates[1]});auto displacement=mul(c,shift),dv=mul(c,add(cross(first3(y,6),shift),shift_rate));for(size_t i=0;i<3;++i){result[i]+=displacement[i];result[3+i]+=dv[i];}
    // Keep all body-fixed points continuous while changing the tracked CG.
    // Start at line stretch. Extraction and the deployment impulse are outside this model.
    auto direction=norm(d.air.velocity_ned)>1e-8?scale(d.air.velocity_ned,-1/norm(d.air.velocity_ned)):Vec3{0,0,-1};
    auto offset=ned_to_eci(scale(direction,settings.line_length),d.kin);
    for(size_t i=0;i<3;++i){result[13+i]=point[i]+offset[i];result[16+i]=velocity[i];}return result;
}
RecoveryDiagnostics Recovery::diagnostics(const State19& y,double t,int side) const {return diagnostics(y,t,side,true);}
RecoveryDiagnostics Recovery::diagnostics(const State19& y,double t,int side,bool angles) const {
    State13 body;std::copy_n(y.begin(),13,body.begin());auto model=body_model(t,side);RecoveryDiagnostics r{};r.body=model->diagnostics(body,t,side,angles);
    auto& d=r.body;auto originalCG=Vec3{0,0,d.mass.cg};auto props=recovery_mass_properties(*model,settings,d.sample,d.mass,t,side);d.mass=props.mass;r.cg_body=props.cg;r.inertia=props.inertia;
    auto c=mul(mul(transpose(d.kin.c_ie),transpose(d.kin.c_en)),transpose(d.c_nb));auto arm=sub(settings.attachment,props.cg);
    auto relative=sub(cross(first3(body,6),arm),props.cg_rate);
    r.attachment_eci=add(d.kin.position_eci,mul(c,arm));r.attachment_velocity_eci=add(d.kin.velocity_eci,mul(c,relative));
    State6 canopy;std::copy_n(y.begin()+13,6,canopy.begin());r.canopy=kinematics(canopy,t);
    auto delta=sub(r.canopy.position_eci,r.attachment_eci);r.line_length=norm(delta);r.extension=std::max(0.,r.line_length-settings.line_length);
    if(r.line_length>1e-12){auto direction=scale(delta,1/r.line_length);r.extension_rate=dot(direction,sub(r.canopy.velocity_eci,r.attachment_velocity_eci));
        if(r.extension>0)r.tension=std::max(0.,settings.stiffness*r.extension+settings.damping*r.extension_rate);r.line_force_eci=scale(direction,r.tension);}
    auto a=air_data(r.canopy,Mat3{1,0,0,0,1,0,0,0,1},model->wind,model->reference_altitude,model->height_datum,angles);r.canopy_air=a;auto coefficients=canopy_model->coefficients(t,side);r.factor=coefficients[0];r.cds=coefficients[1];
    r.canopy_drag_eci=ned_to_eci(drag(a.density,r.cds,a.velocity_ned),r.canopy);
    r.canopy_acceleration=add(gravity(r.canopy.position_eci),scale(sub(r.canopy_drag_eci,r.line_force_eci),1/settings.canopy_mass));
    d.acceleration=add(d.gravity,scale(add(d.force_eci,r.line_force_eci),1/d.mass.mass));
    auto cg_shift=sub(originalCG,props.cg);d.aero_moment=add(d.aero_moment,cross(cg_shift,d.aero));r.line_moment_body=cross(arm,mul(transpose(c),r.line_force_eci));
    d.total_moment=add(add(add(d.aero_moment,d.aero_damping),d.jet_damping),add(cross(cg_shift,d.thrust),r.line_moment_body));
    d.total_moment=add(d.total_moment,d.thrust_moment);
    d.angular_acceleration=tensor_angular_acceleration(first3(body,6),r.inertia,d.total_moment);
    check(d.acceleration,"Nonfinite recovery acceleration");check(d.angular_acceleration,"Nonfinite recovery angular acceleration");check(r.canopy_acceleration,"Nonfinite canopy acceleration");return r;
}
State19 Recovery::derivative(double t,const State19& y,int side) const {
    auto d=diagnostics(y,t,side,false);State13 body;std::copy_n(y.begin(),13,body.begin());auto derivative=rigid_derivative(body,d.body.attitude,d.body.acceleration,d.body.angular_acceleration,d.body.omega_ned);State19 result{};std::copy(derivative.begin(),derivative.end(),result.begin());
    for(size_t i=0;i<3;++i){result[13+i]=y[16+i];result[16+i]=d.canopy_acceleration[i];}return result;
}
std::shared_ptr<Flight> RigidCanopy::body_model(double t,int side) const {
    return (t>canopy->separation||(t==canopy->separation&&side>=0))?detached:attached;
}
FlightDiagnostics RigidCanopy::diagnostics(const State13& y,double t,int side) const {return diagnostics(y,t,side,true);}
FlightDiagnostics RigidCanopy::diagnostics(const State13& y,double t,int side,bool angles,CanopyLoad* load) const {
    auto model=body_model(t,side);auto d=model->diagnostics(y,t,side,angles);CanopyLoad canopy_load;
    // The canopy shares the body's position, velocity, wind and height datum, so the body's kinematics and
    // air data equal what Parachute::diagnostics would recompute; reuse them (bitwise-identical drag).
    if(canopy->wind==model->wind&&canopy->height_datum==model->height_datum&&canopy->reference_altitude==model->reference_altitude)
        {auto values=canopy->coefficients(t,side);canopy_load={values[0],values[1],d.air.velocity_ned,drag(d.air.density,values[1],d.air.velocity_ned),{}};canopy_load.drag_eci=ned_to_eci(canopy_load.drag_ned,d.kin);}
    else{State6 translation;std::copy_n(y.begin(),6,translation.begin());auto p=canopy->diagnostics(translation,t,side);canopy_load={p.factor,p.cds,p.air,p.drag_ned,p.drag_eci};}
    d.acceleration=add(d.acceleration,scale(canopy_load.drag_eci,1/d.mass.mass));if(load)*load=canopy_load;return d;
}
State13 RigidCanopy::derivative(double t,const State13& y,int side) const {auto d=diagnostics(y,t,side,false);return rigid_derivative(y,d.attitude,d.acceleration,d.angular_acceleration,d.omega_ned);}
Tipoff::Tipoff(std::shared_ptr<Flight> f,Vec3 o,Vec3 a,double rail_value,double lower,double freq,double damping_value)
    :flight(std::move(f)),origin(o),axis(a),rail(rail_value),lower_lug(lower),frequency(freq),damping(damping_value) {
    site=SiteFrame(origin);axis_ecef=mul(site.ned_t,axis);
}
TipoffDiagnostics Tipoff::diagnostics(const State13& y,double t,int side) const {return diagnostics(y,t,side,true);}
TipoffDiagnostics Tipoff::diagnostics(const State13& y,double t,int side,bool angles) const {
    TipoffDiagnostics d{};d.base=flight->diagnostics(y,t,side,angles);auto& b=d.base;
    auto cg=flight->mass->cg_kinematics(b.sample,b.mass,t,side);d.cg_rate=cg[1];d.cg_acceleration=cg[2];
    auto c=mul(mul(transpose(b.kin.c_ie),transpose(b.kin.c_en)),transpose(b.c_nb));
    Vec3 r={0,0,lower_lug-cg[0]},rd={0,0,-cg[1]},rdd={0,0,-cg[2]};
    auto lug=moving_body_point(first3(y,0),first3(y,3),b.acceleration,c,first3(y,6),b.angular_acceleration,r,rd,rdd);
    auto origin_i=mul(transpose(b.kin.c_ie),site.ecef);
    auto ai=mul(transpose(b.kin.c_ie),axis_ecef);ai=scale(ai,1/norm(ai));
    auto rel=sub(lug.position,origin_i);d.along=dot(ai,rel);auto perr=sub(rel,scale(ai,d.along));
    d.error_ned=mul(b.kin.c_en,mul(b.kin.c_ie,perr));
    auto relative_velocity=mul(transpose(b.kin.c_ie),velocity_eci_to_ecef(lug.velocity,b.kin.c_ie,lug.position));
    auto velocity_error=sub(relative_velocity,scale(ai,dot(ai,relative_velocity)));
    d.velocity_error_ned=mul(b.kin.c_en,mul(b.kin.c_ie,velocity_error));
    Vec3 seed=std::abs(ai[2])<.9?Vec3{0,0,1}:Vec3{0,1,0};
    auto n1=sub(seed,scale(ai,dot(seed,ai)));n1=scale(n1,1/norm(n1));auto n2=cross(ai,n1);
    double a[2][2]{};
    Vec3 normals[2]={n1,n2};
    for(int j=0;j<2;++j) {
        auto fb=mul(transpose(c),normals[j]);auto angular=divide(cross(r,fb),b.mass.inertia);
        auto response=add(scale(normals[j],1/b.mass.mass),mul(c,cross(angular,r)));
        for(int i=0;i<2;++i) a[i][j]=dot(normals[i],response);
    }
    auto pei=ned_to_eci(d.error_ned,b.kin),vei=ned_to_eci(d.velocity_error_ned,b.kin);
    Vec3 rotation={0.,0.,earth_rotation};
    auto frame_acceleration=add(scale(cross(rotation,relative_velocity),2),cross(rotation,cross(rotation,lug.position)));
    Vec3 rhs3=add(sub(sub(scale(pei,-frequency*frequency),scale(vei,2*damping*frequency)),lug.acceleration),frame_acceleration);
    double rhs[2]={dot(n1,rhs3),dot(n2,rhs3)};
    double det=a[0][0]*a[1][1]-a[0][1]*a[1][0];
    double trace=a[0][0]+a[1][1],gap=std::hypot(a[0][0]-a[1][1],a[0][1]+a[1][0]);
    double largest=(trace+gap)/2,smallest=det/largest,lambda0=0,lambda1=0;
    if(smallest>2*machine_eps*largest) {
        lambda0=(a[1][1]*rhs[0]-a[0][1]*rhs[1])/det;
        lambda1=(-a[1][0]*rhs[0]+a[0][0]*rhs[1])/det;
    } else {
        double vx=a[0][1],vy=largest-a[0][0],length=std::hypot(vx,vy);
        if(length==0) {vx=a[0][0]>=a[1][1]?1:0;vy=1-vx;length=1;}
        vx/=length;vy/=length;double projection=(vx*rhs[0]+vy*rhs[1])/largest;
        lambda0=vx*projection;lambda1=vy*projection;
    }
    d.reaction=add(scale(n1,lambda0),scale(n2,lambda1));
    auto body_force=mul(transpose(c),d.reaction);
    d.acceleration=add(b.acceleration,scale(d.reaction,1/b.mass.mass));
    d.angular_acceleration=add(b.angular_acceleration,divide(cross(r,body_force),b.mass.inertia));
    // Rail-coordinate derivatives of the constrained lug, in the rotating ECEF
    // frame. These are diagnostic values; they do not modify the constraint RHS.
    auto constrained_acceleration=add(lug.acceleration,add(scale(d.reaction,1/b.mass.mass),
        mul(c,cross(sub(d.angular_acceleration,b.angular_acceleration),r))));
    d.along_velocity=dot(ai,relative_velocity);
    d.along_acceleration=dot(ai,sub(constrained_acceleration,frame_acceleration));
    d.position_error=norm(d.error_ned);d.velocity_error=norm(d.velocity_error_ned);
    check(d.acceleration,"non-finite tipoff physics");check(d.angular_acceleration,"non-finite tipoff physics");return d;
}
State13 Tipoff::derivative(double t,const State13& y,int side) const {
    auto d=diagnostics(y,t,side,false);return rigid_derivative(y,d.base.attitude,d.acceleration,d.angular_acceleration,d.base.omega_ned);
}
double Tipoff::clear(double t,const State13& y) const {
    auto p=flight->mass->at(t);auto k=kinematics(translation(y),t);
    auto c=mul(mul(transpose(k.c_ie),transpose(k.c_en)),transpose(ned_to_body(quaternion(y))));
    auto position=add(first3(y,0),mul(c,Vec3{0,0,lower_lug-p.cg}));
    auto oi=mul(transpose(k.c_ie),site.ecef);
    auto ai=mul(transpose(k.c_ie),axis_ecef);
    return dot(ai,sub(position,oi))-rail;
}
double Tipoff::lug_velocity(double t,const State13& y) const {
    auto cg=flight->mass->cg_kinematics(t);auto k=kinematics(translation(y),t);
    auto c=mul(mul(transpose(k.c_ie),transpose(k.c_en)),transpose(ned_to_body(quaternion(y))));
    Vec3 r={0,0,lower_lug-cg[0]};
    auto p=add(first3(y,0),mul(c,r));
    auto v=add(first3(y,3),mul(c,add(cross(first3(y,6),r),{0,0,-cg[1]})));
    return dot(axis,mul(site.ned,velocity_eci_to_ecef(v,k.c_ie,p)));
}
}
