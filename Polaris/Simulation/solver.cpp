#include "solver.hpp"
#include <chrono>
#include <algorithm>
#include <cstdio>

namespace polaris {
namespace {
using Clock=std::chrono::steady_clock;
constexpr double infinity=std::numeric_limits<double>::infinity();
constexpr double simultaneous_time_s=1e-8,ground_value_tolerance_m=1e-6;
// Event-time policy. Scheduled actions keep their exact times: due()/ahead() allow rounding slack only.
// simultaneous_time_s is the wider window for a continuous root or a command racing a guard, and
// sil_time_s is the control-tick comparison slack of the SIL programs.
constexpr double exact_time_s=1e-12,sil_time_s=1e-10;
bool due(double scheduled,double now){return scheduled<=now+exact_time_s;}
bool ahead(double scheduled,double now){return std::isfinite(scheduled)&&scheduled>now+exact_time_s;}
Vec3 vector(const State& y,size_t i=0) {return {y[i],y[i+1],y[i+2]};}
Kinematics kin(const State& y,double t) {return kinematics(y,t);}
struct PhaseRhs {Rhs point;LimitRhs limit;Evaluate evaluate;};
template<class Model,size_t N> PhaseRhs rhs(std::shared_ptr<Model> model) {
    return {[model](double t,const State& y,State& out){auto v=model->derivative(t,fixed<N>(y));out.assign(v.begin(),v.end());},
        [model](double t,const State& y,int side,State& out){auto v=model->derivative(t,fixed<N>(y),side);out.assign(v.begin(),v.end());},evaluator(model)};
}
bool has(const Segment& s,const std::string& name) {return std::any_of(s.events.begin(),s.events.end(),[&](const Trigger& e){return e.code==name;});}
void append(Core& c,const std::string& code,double time,std::string source="solver",Data::Object details={}) {
    // Deployment at the ballistic apex must not produce a second copy of that
    // same physical peak merely because its initial vertical speed rounds up.
    if(code=="SOFT_APOGEE")for(const auto& e:c.events)if(e.code=="APOGEE"&&std::abs(e.time-time)<=simultaneous_time_s)return;
    for(auto& e:c.events)if(e.code==code&&e.time==time) {for(auto& v:details)e.details[v.first]=v.second;return;}
    // Every record names its body and branch, so a reader need not infer them from the code or the source text.
    auto begins=[&](const char* prefix){return code.rfind(prefix,0)==0;};
    std::string body="vehicle",branch="ascent";
    if(begins("SIMULATION_")){body="run";branch.clear();}
    else if(code=="PAYLOAD_SEPARATION"){
        // The transition of both bodies is recorded on the vehicle branch where it happened.
        bool descending=std::any_of(c.events.begin(),c.events.end(),[&](const FlightEvent& e){return e.code=="APOGEE"&&e.time<=time;});
        branch=source=="solver_soft_descent"?"soft":descending?"hard":"ascent";}
    else if(begins("PAYLOAD_")){body="payload";branch=begins("PAYLOAD_PARACHUTE_")||begins("PAYLOAD_SOFT_")||begins("PAYLOAD_CANOPY_")?"payload_soft":"payload_hard";}
    else if(code=="IGNITION"||code=="THRUST_START"||code=="LIFTOFF"||code=="UPPER_LUG_CLEAR"||code=="LAUNCH_CLEAR")branch="launcher";
    else if(begins("PARACHUTE_")||begins("SOFT_")||code=="CANOPY_GROUND_CONTACT"||(code=="HARD_LANDING"&&source=="parachute"))branch="soft";
    else if((code=="HARD_LANDING"&&source!="ascent_ground_guard")||(code=="BURNOUT"&&source=="hard_descent"))branch="hard";
    c.events.push_back({code,time,std::move(source),std::move(details),std::move(body),std::move(branch)});
}
void record(Core& c,const Segment& s,const std::string& source) {
    for(auto& e:s.events)if(e.code.rfind("_INTERNAL_",0)!=0)append(c,e.code,e.time,source,e.details);
}
constexpr double dense_rate[7]={0,2,1,.193,.137,.054,.034};
// Bound on |d v_down/dt| during one DOP853 step (apogee events on the event grid). The dense velocity polynomial has
// the exact start derivative (F0+F1)/h = k0 and |b_j'(x)-b_j'(0)| <= dense_rate[j] (see ground_speed_bound), which bounds the ECI
// acceleration; the Earth-fixed NED velocity adds the Coriolis and centripetal terms and the turning of the local vertical with
// the travel over ground. 10 % margin.
double vertical_rate_bound(const DensePiece& p){
    const size_t n=p.initial.size();if(n<6||p.coefficients.size()!=7*n||!(p.end>p.start))return 0;
    const double h=p.end-p.start;double change=0,travel=0;
    const double* c0=p.coefficients.data();const double* c1=c0+n;
    for(size_t j=0;j<7;++j){const double* c=c0+j*n;double size=norm(Vec3{c[3],c[4],c[5]});change+=dense_rate[j]*size;travel+=size;}
    double acceleration=norm(Vec3{c0[3]+c1[3],c0[4]+c1[4],c0[5]+c1[5]})/h+change/h;
    double radius=norm(Vec3{p.initial[0],p.initial[1],p.initial[2]}),relative=norm(Vec3{p.initial[3],p.initial[4],p.initial[5]})+travel+earth_rotation*radius;
    return 1.1*(acceleration+2*earth_rotation*relative+earth_rotation*earth_rotation*radius+relative*relative/6.3e6);
}
Event event(std::string code,std::function<double(double,const State&)> f,int direction=0) {
    Event e;e.code=std::move(code);e.priority=event_priority(e.code);e.value=std::move(f);e.direction=direction;
    e.value_tolerance=e.code=="APOGEE"||e.code=="_INTERNAL_LAUNCHER_STOP"?1e-8:e.code=="_INTERNAL_LAUNCHER_RELEASE"?1e-7:1e-9;
    if(e.code.find("APOGEE")!=std::string::npos)e.rate_bound=[](const DensePiece& p){return vertical_rate_bound(p);};
    return e;
}
// Bound on the speed over ground during one DOP853 step, for the translation state stored at `offset`. The scan
// evaluates the dense position polynomial r(x)=r0+sum F_j b_j(x), x=(t-start)/h, with the basis x, x(1-x),
// x^2(1-x), x^2(1-x)^2, x^3(1-x)^2, x^3(1-x)^3, x^4(1-x)^3 (DensePiece::at), so its own derivative is bounded,
// not the separately interpolated velocity: r'(0) is the start velocity exactly (F0+F1=h*k0), and
// |b_j'(x)-b_j'(0)| <= dense_rate[j] on [0,1]. |b_j(x)| <= 1 bounds the travel for the Earth-rotation term.
double ground_speed_bound(const DensePiece& p,size_t offset=0){
    const size_t n=p.initial.size();if(n<offset+6||p.coefficients.size()!=7*n||!(p.end>p.start))return 0;
    double travel=0,change=0;for(size_t j=0;j<7;++j){const double* c=p.coefficients.data()+j*n;double size=norm(Vec3{c[offset],c[offset+1],c[offset+2]});travel+=size;change+=dense_rate[j]*size;}
    Vec3 r={p.initial[offset],p.initial[offset+1],p.initial[offset+2]},v={p.initial[offset+3],p.initial[offset+4],p.initial[offset+5]};
    return norm(sub(v,cross(Vec3{0.,0.,earth_rotation},r)))+change/(p.end-p.start)+earth_rotation*travel;
}
// Height above a surface changes no faster than the speed over ground times (1 + surface slope). A flat surface
// has only the slope of the height datum (margin 0.05). On terrain tiles the slope is bounded from the grid nodes
// around the step; where that is not possible (mixed sources, holes) a slope of 10 (84 deg) is assumed.
constexpr double flat_rate_factor=1.05,terrain_rate_factor=11;
double surface_rate_bound(Surface& surface,const DensePiece& p,size_t offset=0){
    double speed=ground_speed_bound(p,offset);if(!surface.gsi||!(speed>0))return speed*flat_rate_factor;
    State point(p.initial.begin()+std::ptrdiff_t(offset),p.initial.begin()+std::ptrdiff_t(offset)+6);auto k=kinematics(point,p.start);double step=p.end-p.start;
    // Well above the ground every scan cell is certified even with the assumed limit: the nodes need not be read.
    if(k.llh[2]-surface.resolved_height(k.llh[0],k.llh[1])>terrain_rate_factor*speed*step)return speed*terrain_rate_factor;
    double slope=surface.slope_bound(k.llh[0],k.llh[1],speed*step);
    return speed*(slope<0?terrain_rate_factor:flat_rate_factor+slope);
}
Event timer(std::string code,double when) {auto e=event(std::move(code),{},1);e.kind=EventKind::ScheduledTime;e.scheduled_time=when;return e;}
Event ground(const RunConfig& cfg,std::string name) {auto surface=cfg.surface;
    auto e=event(std::move(name),[surface](double t,const State& y){auto k=kin(y,t);return k.llh[2]-surface->height(k.llh[0],k.llh[1]);},-1);e.value_tolerance=1e-6;
    e.coincidence_group="ground_guard";e.coincidence_tolerance=simultaneous_time_s;e.priority=0;
    e.rate_bound=[surface](const DensePiece& p){return surface_rate_bound(*surface,p);};return e;}
Event altitude(std::string code,double value,std::shared_ptr<HeightDatum> datum) {auto e=event(std::move(code),[value,datum](double t,const State& y){return orthometric_height(kin(y,t).llh,datum)-value;},-1);e.value_tolerance=1e-6;
    e.coincidence_group="ground_guard";e.coincidence_tolerance=simultaneous_time_s;
    e.rate_bound=[](const DensePiece& p){return ground_speed_bound(p)*flat_rate_factor;};return e;}
Data::Object angular_data(const State& y,double t) {
    auto k=kin(y,t);Quat q={y[9],y[10],y[11],y[12]};auto relative=sub(vector(y,6),mul(ned_to_body(q),ned_rotation(k.llh,k.velocity_ned)));
    return {{"launch_clear_angular_velocity_body_wrt_eci_rad_s",numbers(vector(y,6))},
            {"launch_clear_angular_velocity_body_wrt_ned_rad_s",numbers(relative)}};
}
State separate(const State& y,double t,const RunConfig& cfg,Core& out,State& payload,bool soft) {
    auto a=cfg.flight->mass->at(t),b=cfg.detached_flight->mass->at(t);Data::Object details;
    if(y.size()<13)throw NumericalError("Payload separation requires parent orientation");
    State body=y;
    {
        auto rigid=normalized_state(t,State(y.begin(),y.begin()+13));std::copy(rigid.begin(),rigid.end(),body.begin());auto k=kin(y,t);Quat q={body[9],body[10],body[11],body[12]};
        payload=rigid;
        auto c=mul(mul(transpose(k.c_ie),transpose(k.c_en)),transpose(ned_to_body(q)));auto omega=mul(c,vector(body,6));
        // Both state sizes keep the same body-fixed points continuous, including the moving-CG rate
        // (left limit before, right limit after), as launcher handoff and sensor points already do.
        Vec3 acg={0,0,a.cg},bcg={0,0,b.cg},arate={0,0,cfg.flight->mass->cg_kinematics(t,-1)[1]},brate={0,0,cfg.detached_flight->mass->cg_kinematics(t,1)[1]};
        if(y.size()==19&&cfg.recovery.enabled){auto ap=recovery_mass_properties(*cfg.flight,cfg.recovery,t,-1),bp=recovery_mass_properties(*cfg.detached_flight,cfg.recovery,t,1);acg=ap.cg;bcg=bp.cg;arate=ap.cg_rate;brate=bp.cg_rate;}
        auto rb=mul(c,sub(bcg,acg)),rp=mul(c,sub(Vec3{0,0,cfg.flight->mass->payload_cg},acg));auto vb=add(cross(omega,rb),mul(c,sub(brate,arate))),vp=sub(cross(omega,rp),mul(c,arate));
        for(size_t i=0;i<3;++i) {body[i]+=rb[i];body[i+3]+=vb[i];payload[i]=y[i]+rp[i];payload[i+3]=y[i+3]+vp[i];}
        // Equal and opposite impulses through the two CGs: neither body gains rotation.
        const double separation_speed=norm(cfg.payload_separation_velocity_m_s);
        if(cfg.payload_flight&&separation_speed>0){
            auto relative=mul(c,cfg.payload_separation_velocity_m_s);
            double mp=cfg.payload_flight->mass->at(-1.).mass,total=b.mass+mp;
            for(size_t i=0;i<3;++i){body[i+3]-=mp/total*relative[i];payload[i+3]+=b.mass/total*relative[i];}
        }
        details={{"separation_impulse_m_s",0.},{"attached_cg_tail_m",a.cg},{"detached_body_cg_tail_m",b.cg},
            {"payload_component_cg_tail_m",cfg.flight->mass->payload_cg},{"body_position_shift_m",norm(rb)},
            {"payload_position_shift_m",norm(rp)},{"body_velocity_shift_m_s",norm(vb)},{"payload_velocity_shift_m_s",norm(vp)},
            {"attitude_continuous",true},{"angular_velocity_continuous",true}};
        if(cfg.payload_flight){
            for(State* state:{&body,&payload}){
                auto local=kin(*state,t);auto rotation=mul(mul(transpose(c),transpose(local.c_ie)),transpose(local.c_en));auto qlocal=body_to_quaternion(rotation);
                std::copy(qlocal.begin(),qlocal.end(),state->begin()+9);
            }
            double mp=cfg.payload_flight->mass->at(-1.).mass;details.erase("separation_impulse_m_s");
            details["relative_separation_speed_m_s"]=separation_speed;details["state_dimension"]=13;
            details["separation_impulse_n_s"]=b.mass*mp/(b.mass+mp)*separation_speed;
            details["body_velocity_shift_m_s"]=norm(sub(vector(body,3),vector(y,3)));details["payload_velocity_shift_m_s"]=norm(sub(vector(payload,3),vector(y,3)));
        }
    }
    out.separation=t;out.diagnostics["payload_separation_summary"]=details;append(out,"PAYLOAD_SEPARATION",t,soft?"solver_soft_descent":"solver",details);return body;
}
State hard_at(double t,const Core& out) {
    for(auto group:{&out.hard,&out.flight})for(auto i=group->rbegin();i!=group->rend();++i)
        if(t>=(*i)->times.front()-1e-12&&t<=(*i)->end_time+1e-12)return (*i)->at(t);
    throw NumericalError("deployment time is outside the Hard trajectory");
}
void sort_events(Core& c) {
    std::sort(c.events.begin(),c.events.end(),[](const FlightEvent& a,const FlightEvent& b) {
        if(a.time!=b.time)return a.time<b.time;
        int pa=event_priority(a.code),pb=event_priority(b.code);return pa!=pb?pa<pb:a.code<b.code;});
}
// GSI elevation tiles, finest first, and the pixel coordinates of a point in the world grid of a zoom level.
using TileSource=std::pair<const char*,int>;
constexpr TileSource tile_sources[]={{"dem5a",15},{"dem5b",15},{"dem",14},{"demgm",8}};
struct TilePosition {int world;double lat,x,y;};
TilePosition tile_position(int zoom,double latitude,double longitude){
    const int world=(1<<zoom)*256;const double lat=std::clamp(latitude,-85.0511287798066,85.0511287798066)*pi/180;
    return {world,lat,(longitude+180)/360*world-.5,(1-std::asinh(std::tan(lat))/pi)*.5*world-.5};
}
std::string tile_key(const TileSource& source,int x,int y){return std::string(source.first)+"/"+std::to_string(source.second)+"/"+std::to_string(x)+"/"+std::to_string(y);}
}

double Surface::height(double latitude,double longitude) {
    if(!gsi)return altitude+(height_datum?height_datum->offset(latitude,longitude):0.);
    for(auto& source:tile_sources) {
        auto [world,lat,x,y]=tile_position(source.second,latitude,longitude);
        int x0=int(std::floor(x)),y0=int(std::floor(y));double tx=x-x0,ty=y-y0;double v[4];bool complete=true;
        for(int i=0;i<4;++i) {
            int px=((x0+i%2)%world+world)%world,py=std::clamp(y0+i/2,0,world-1),tilex=px/256,tiley=py/256;
            auto key=tile_key(source,tilex,tiley);
            auto found=tiles.find(key);
            if(found==tiles.end()) {
                if(!load_tile)throw NumericalError("terrain tile service is unavailable");
                std::string name=source.first;int zoom=source.second;
                // Suspend numerical evaluation. The event supervisor fills the immutable tile and retries.
                throw InputNeeded([this,key,name,zoom,tilex,tiley]{tiles.emplace(key,load_tile(name,zoom,tilex,tiley));});
            }
            if(found->second.empty()) {complete=false;break;}
            if(found->second.size()!=65536)throw NumericalError("invalid terrain tile dimensions");
            v[i]=found->second[size_t(py%256)*256+px%256];
            if(!std::isfinite(v[i])) {if(std::string(source.first)=="demgm")v[i]=0;else {complete=false;break;}}
        }
        if(complete) {sources_used.insert(source.first);return (1-ty)*((1-tx)*v[0]+tx*v[1])+ty*((1-tx)*v[2]+tx*v[3])+(height_datum?height_datum->offset(latitude,longitude):0.);}
    }
    throw NumericalError("No valid GSI terrain data was available");
}
double Surface::slope_bound(double latitude,double longitude,double radius_m) {
    if(!gsi)return 0;
    for(auto& source:tile_sources) {
        const bool filled=std::string(source.first)=="demgm";auto [world,lat,x,y]=tile_position(source.second,latitude,longitude);const double pixel=40075016.686*std::cos(lat)/world;
        if(!(pixel>0)||!std::isfinite(radius_m)||radius_m<0)break;
        double reach=std::ceil(radius_m/pixel)+1;if(reach>8)break;
        int margin=int(reach),x0=int(std::floor(x))-margin,y0=int(std::floor(y))-margin,count=2*margin+2;
        std::vector<double> nodes(size_t(count)*count);size_t present=0;
        for(int j=0;j<count;++j)for(int i=0;i<count;++i){
            int px=((x0+i)%world+world)%world,py=std::clamp(y0+j,0,world-1),tilex=px/256,tiley=py/256;
            auto key=tile_key(source,tilex,tiley);
            auto found=tiles.find(key);
            if(found==tiles.end()){if(!load_tile)throw NumericalError("terrain tile service is unavailable");found=tiles.emplace(key,load_tile(source.first,source.second,tilex,tiley)).first;}
            double value=std::numeric_limits<double>::quiet_NaN();
            if(!found->second.empty()){if(found->second.size()!=65536)throw NumericalError("invalid terrain tile dimensions");value=found->second[size_t(py%256)*256+px%256];if(!std::isfinite(value)&&filled)value=0;}
            nodes[size_t(j)*count+i]=value;present+=std::isfinite(value);}
        if(!present)continue; // this source has nothing here: the next one serves the whole neighbourhood
        if(present!=nodes.size())break; // partly covered: heights of two sources can meet with a step
        double dx=0,dy=0;
        for(int j=0;j<count;++j)for(int i=0;i<count;++i){double v=nodes[size_t(j)*count+i];
            if(i+1<count)dx=std::max(dx,std::abs(nodes[size_t(j)*count+i+1]-v));if(j+1<count)dy=std::max(dy,std::abs(nodes[size_t(j+1)*count+i]-v));}
        double slope=std::hypot(dx,dy)/pixel;++slope_measured;slope_largest=std::max(slope_largest,slope);return slope;
    }
    ++slope_assumed;return -1;
}
double Surface::resolved_height(double lat,double lon) {
    for(;;)try{return height(lat,lon);}catch(const InputNeeded& request){request.provide();}
}

State rail_to_flight(double t,const State& rail,const RunConfig& c,int side) {
    auto r=fixed<2>(rail);const auto& origin=c.launcher->site.ecef;const auto& ce=c.launcher->site.ned;auto cie=eci_to_ecef(t);
    auto cg=c.flight->mass->cg_kinematics(t,side);auto pe=add(origin,mul(transpose(ce),scale(c.launcher->axis,r[0]-c.launcher->lower_lug+cg[0])));
    auto position=mul(transpose(cie),pe),ve=mul(transpose(ce),scale(c.launcher->axis,r[1]+cg[1]));auto vi=velocity_ecef_to_eci(ve,cie,position);
    auto llh=ecef_to_llh(pe);auto ce_current=ecef_to_ned(llh);
    auto body_at_origin=euler_to_body(c.azimuth_deg*pi/180,c.elevation_deg*pi/180,c.roll_deg*pi/180);
    auto body_at_current=mul(mul(body_at_origin,ce),transpose(ce_current));
    auto q=body_to_quaternion(body_at_current);
    auto omega=mul(mul(body_at_origin,ce),Vec3{0.,0.,earth_rotation});
    State y={position[0],position[1],position[2],vi[0],vi[1],vi[2],omega[0],omega[1],omega[2],q[0],q[1],q[2],q[3]};return normalized_state(t,y);
}
std::shared_ptr<Parachute> body_parachute(const RunConfig& c,double deploy,double second,double sep) {
        auto model=deploy>=sep?c.detached_flight:c.flight;
    auto canopy=std::make_shared<Parachute>(c.flight->wind,model->mass->at(deploy).mass,c.parachute_cds_m2,deploy,c.parachute_inflation_time_s,
        c.second_parachute_enabled?c.second_parachute_cds_m2:0,second,c.second_parachute_inflation_time_s,c.flight->reference_altitude,
        c.flight->mass,c.detached_flight->mass,sep);
    canopy->height_datum=c.flight->height_datum;return canopy;
}
std::shared_ptr<Recovery> body_recovery(const RunConfig& c,double deploy,double second,double sep){
    auto r=std::make_shared<Recovery>();r->attached=c.flight;r->detached=c.detached_flight;r->canopy_model=body_parachute(c,deploy,second,sep);r->settings=c.recovery;return r;
}

std::shared_ptr<RigidCanopy> body_rigid_canopy(const RunConfig& c,double deploy,double second,double sep){
    auto m=std::make_shared<RigidCanopy>();m->attached=c.flight;m->detached=c.detached_flight;m->canopy=body_parachute(c,deploy,second,sep);return m;
}
namespace {
struct SeparationCommand {double time,clear;};
// Discover the first causal separation command without advancing the program
// past it. Rebuild the physical branches at that instant, retaining the live
// controller and all samples already consumed before separation.
class SeparationWatch final:public RunConfig::Controller {
    std::shared_ptr<RunConfig::Controller> inner_;
    bool started_=false;double clear_=0;
public:
    bool armed=true;
    explicit SeparationWatch(std::shared_ptr<RunConfig::Controller> inner):inner_(std::move(inner)){}
    // The program itself, for the event loop that schedules its separation command without a restart.
    RunConfig::Controller& program(){return *inner_;}
    void start(const RunConfig::SensorQuery& q,double lift,double clear)override{clear_=clear;if(!started_){inner_->start(q,lift,clear);started_=true;}}
    double advance(const RunConfig::SensorQuery& q,double until,int output)override{
        if(!armed)return inner_->advance(q,until,output);
        unsigned mask=4u|(output?1u<<(output-1):0u);
        double t=inner_->advance(q,until,-int(mask)),sep=inner_->pending(3);
        if(std::isfinite(sep)&&sep<=t+simultaneous_time_s&&sep<until-simultaneous_time_s){
            if(sep<clear_-simultaneous_time_s)throw NumericalError("#LOC_SIL_Error_PayloadSeparationBeforeClear");
            throw SeparationCommand{sep,clear_};
        }
        return output?t:infinity;
    }
    double pending(int output)const override{return inner_->pending(output);}
    void separation_expected(double time)override{inner_->separation_expected(time);}
    void applied(int output,double t)override{inner_->applied(output,t);}
    void finish()override{inner_->finish();}
    bool moves_surfaces()const override{return inner_->moves_surfaces();}
    double follow(const RunConfig::SensorQuery& q,double until,unsigned mask)override{return inner_->follow(q,until,mask);}
    Data::Object result()const override{return inner_->result();}
};
// Steps already integrated before a SIL separation command restarts the flight (or re-plans a step). The new
// request repeats the same integrations up to the command, so a step with the same model, start state, window and
// step boundaries is not integrated again: with the same events it is taken as it is, with other events (the newly
// scheduled separation) its stored steps are replayed through the event search, which gives the segment a fresh
// integration would return (see replay()).
struct PhaseMemo {
    struct Entry {std::string model;double start,end;State y,breaks;bool fixed,tipoff;std::vector<Event> events;std::shared_ptr<Segment> segment;};
    std::vector<Entry> entries;
    static bool same(const Event& a,const Event& b){return a.code==b.code&&a.kind==b.kind&&a.terminal==b.terminal&&(a.kind!=EventKind::ScheduledTime||a.scheduled_time==b.scheduled_time);}
    std::shared_ptr<Segment> find(const std::string& model,double start,double end,const State& y,bool fixed,bool tipoff,const IntegrationOptions& o) const {
        for(const auto& entry:entries){
            if(entry.model!=model||entry.start!=start||entry.end!=end||entry.fixed!=fixed||entry.tipoff!=tipoff||entry.y!=y||entry.breaks!=o.breakpoints)continue;
            if(entry.events.size()==o.events.size()&&std::equal(entry.events.begin(),entry.events.end(),o.events.begin(),same))return entry.segment;
            if(fixed)continue;
            if(auto segment=replay(*entry.segment,y,start,end,o))return segment;
        }
        return nullptr;
    }
};
std::shared_ptr<Core> run_flight_once(const RunConfig& c,PhaseMemo* memo=nullptr) {
    if(!c.launcher||!c.flight||!c.detached_flight||!c.surface)throw std::invalid_argument("native flight configuration is incomplete");
    const bool main_sil=c.parachute_deployment_mode=="sil",second_sil=c.second_parachute_mode=="sil";
    if(((main_sil||c.payload_separation_mode=="sil"||(second_sil&&c.second_parachute_enabled&&c.parachute_deployment_mode!="off"))&&!c.controller)||((c.payload_ignition_sil||c.payload_parachute_mode=="sil")&&!c.payload_controller))throw std::invalid_argument("SIL program is missing");
    if(c.tipoff_enabled&&!c.tipoff_launcher)throw std::invalid_argument("Tipoff is enabled but the launcher model is missing");
    auto out=std::make_shared<Core>();auto& r=*out;Data::Object performance;r.evaluation->origin=c.launcher->site;r.evaluation->cancel=c.cancel;r.evaluation->height_datum=c.flight->height_datum;r.evaluation->ground_height=[surface=c.surface](double lat,double lon){return surface->resolved_height(lat,lon);};
    if(c.payload_flight){r.diagnostics["payload_separation_trigger"]=c.payload_separation_mode=="sil"?"sil_command":c.payload_separation_mode;r.diagnostics["payload_ignition_trigger"]=c.payload_ignition_sil?"sil_command":"delay_after_separation";if(c.payload_parachute_enabled)r.diagnostics["payload_parachute_trigger"]=c.payload_parachute_mode=="sil"?"sil_command":c.payload_parachute_mode;}
    append(r,"SIMULATION_START",0);append(r,"IGNITION",0);
    // Scheduled times (burnout, timers, deployments, SIL commands, full-open times) are raised to the next point of the event grid
    // (spec 1.312): an event never takes effect before its time has passed. The event grid is the minimum
    // time step.
    const double event_grid=c.min_time_step_s;
    auto snap=[event_grid](double t){return grid_ceil(t,event_grid);};
    // A program that moves the control fins runs along with the integration, from the rail until the main parachute deploys (the
    // Hard trajectory is the real one until then). Later commands to the fins are not followed: they finish their last motion.
    // A program of the payload that moves its fins runs along with the flight of the payload in the same way.
    struct Following {RunConfig::Controller* program=nullptr;std::vector<std::shared_ptr<SurfaceMotion>> motions;double until=-infinity;unsigned mask=0;bool started=false;
        std::function<bool(double)> command; // takes the commands of a tick; true: the model changes, the step is planned again
        RunConfig::SensorQuery before;};     // the motion before the step being integrated
    auto moving=[](const Flight& model){std::vector<std::shared_ptr<SurfaceMotion>> result;for(const auto& set:model.fins)if(set->motion)result.push_back(set->motion);if(model.gimbal&&model.gimbal->motion)result.push_back(model.gimbal->motion);return result;};
    Following along,payload_along;along.motions=moving(*c.flight);if(c.payload_flight)payload_along.motions=moving(*c.payload_flight);
    const bool motion=c.controller&&c.controller->moves_surfaces()&&!along.motions.empty(),payload_motion=c.payload_controller&&c.payload_controller->moves_surfaces()&&!payload_along.motions.empty();
    if(motion)along.program=c.controller.get();if(payload_motion)payload_along.program=c.payload_controller.get();
    if(!along.motions.empty())memo=nullptr;
    constexpr unsigned sensor_mask=SensorMotion|Forces;
    auto hard_query=[&](double t){return r.evaluation->evaluate("hard",t,0,sensor_mask);};
    if(motion)along.until=infinity;along.before=hard_query;
    // The motion at the CG of the attached payload, from the motion of the vehicle that carries it.
    auto sample_vector=[](const EvaluationSample& sample,const char* id){auto i=definition(id).offset;return Vec3{sample.at(i),sample.at(i+1),sample.at(i+2)};};
    auto payload_view=[&](EvaluationRow row,double t){
        auto llh=sample_vector(row.sample,"position_llh"),position=sample_vector(row.sample,"position_eci"),velocity=sample_vector(row.sample,"velocity_eci");auto qi=POLARIS_QUANTITY("quaternion").offset;
        Quat q={row.sample.at(qi),row.sample.at(qi+1),row.sample.at(qi+2),row.sample.at(qi+3)};auto body=ned_to_body(q),to_eci=mul(mul(transpose(eci_to_ecef(t)),transpose(ecef_to_ned(llh))),transpose(body));
        auto cg=c.flight->mass->cg_kinematics(t);Vec3 center={0,0,cg[0]},rate={0,0,cg[1]},accel={0,0,cg[2]};
        if(row.state.size()==19&&c.recovery.enabled){auto props=recovery_mass_properties(*c.flight,c.recovery,t);center=props.cg;rate=props.cg_rate;accel=props.cg_acceleration;}
        auto arm=sub(Vec3{0,0,c.flight->mass->payload_cg},center),omega=sample_vector(row.sample,"angular_velocity_body"),alpha=sample_vector(row.sample,"angular_acceleration_body");
        auto arm_rate=scale(rate,-1.),arm_accel=scale(accel,-1.);auto point=add(position,mul(to_eci,arm)),point_velocity=add(velocity,mul(to_eci,add(cross(omega,arm),arm_rate)));
        auto correction=add(add(cross(alpha,arm),cross(omega,cross(omega,arm))),add(scale(cross(omega,arm_rate),2),arm_accel));
        auto acceleration=add(sample_vector(row.sample,"acceleration_eci"),mul(to_eci,correction));
        State point_state(13);for(size_t i=0;i<3;++i){point_state[i]=point[i];point_state[i+3]=point_velocity[i];}auto point_kin=kin(point_state,t);
        auto local=body_to_quaternion(mul(mul(transpose(to_eci),transpose(point_kin.c_ie)),transpose(point_kin.c_en)));
        row.sample.put_components(POLARIS_QUANTITY("position_llh"),point_kin.llh);row.sample.put_components(POLARIS_QUANTITY("position_eci"),point);row.sample.put_components(POLARIS_QUANTITY("velocity_eci"),point_velocity);row.sample.put_components(POLARIS_QUANTITY("quaternion"),local);row.sample.put_components(POLARIS_QUANTITY("specific_acceleration_eci"),sub(acceleration,gravity(point)));row.sample.value[StaticPressure]=c.flight->wind->air.at(atmosphere_height(point_kin.llh,c.flight->height_datum))[1];return row;
    };
    if(c.controller&&c.payload_flight){auto watch=std::dynamic_pointer_cast<SeparationWatch>(c.controller);(watch?watch->program():*c.controller).payload_view=payload_view;}
    auto& follow_until=along.until;auto& follow_mask=along.mask;auto& follow_command=along.command;double lift_time=0;
    double burn=snap(c.flight->mass->engine->burn_end),launcher_end=std::min(c.end_time_s,std::max(120.,burn+60));
    State translation_atol={c.position_absolute_tolerance_m,c.position_absolute_tolerance_m,c.position_absolute_tolerance_m,
        c.velocity_absolute_tolerance_m_s,c.velocity_absolute_tolerance_m_s,c.velocity_absolute_tolerance_m_s};
    State flight_atol=translation_atol;flight_atol.insert(flight_atol.end(),3,c.angular_rate_absolute_tolerance_rad_s);flight_atol.insert(flight_atol.end(),4,c.quaternion_absolute_tolerance);
    State tipoff_atol=flight_atol;for(size_t i=0;i<3;++i){tipoff_atol[i]=c.tipoff_position_absolute_tolerance_m;tipoff_atol[i+3]=c.tipoff_velocity_absolute_tolerance_m_s;}
    r.diagnostics["numerical_tolerances"]=Data::Object{{"relative_tolerance",c.relative_tolerance},{"translation_atol",numbers(translation_atol)},
        {"flight_atol",numbers(flight_atol)},{"tipoff_atol",numbers(tipoff_atol)},{"max_step_s",c.time_step_s},{"event_grid_s",event_grid},{"output_step_s",c.output_step_s},{"relative_scale_origin","launch site, Earth-fixed (ECI position and velocity)"},
        {"error_groups",Data::Array{Data("position [m]"),Data("velocity [m/s]"),Data("angular rate [rad/s]"),Data("quaternion [-] (rotation angle error = 2x)"),Data("canopy position [m]"),Data("canopy velocity [m/s]")}}};
    auto phase=[&](PhaseRhs f,State y,double start,double end,std::vector<Event> events,std::string name,std::string status,double base,double span,bool fixed=false,bool tipoff=false,State breaks={},Core* phase_target=nullptr,const std::string& model={}) {
        auto& phase_result=phase_target?*phase_target:r;
        const auto& recovery=name.rfind("payload_parachute",0)==0?c.payload_recovery:c.recovery;
        auto started=Clock::now();IntegrationOptions o;o.output_step=fixed?0:c.output_step_s;o.rtol=c.relative_tolerance;
        // Time grid (spec 1.312). The launcher (RK4) and tip-off are solved at the minimum time step throughout (cells of the
        // maximum step hold the fine steps). Flight steps end on multiples of the maximum step and their events are resolved on the
        // event grid. Engine knots, like every known boundary, are raised to the event grid: they end a step at most one minimum
        // time step after the knot (no boundary of their own when both steps are equal). The thrust table is evaluated as it is.
        o.grid=c.time_step_s;o.fine=event_grid;o.max_step=fixed||tipoff?event_grid:c.time_step_s;
        o.limit_rhs=f.limit;
        if(fixed||y.size()>=13)breaks.insert(breaks.end(),c.flight->mass->engine->boundaries.begin(),c.flight->mass->engine->boundaries.end());
        o.atol=y.size()==6?translation_atol:tipoff?tipoff_atol:flight_atol;if(y.size()==13)o.post=normalized_state;
        // The relative error scale of ECI position and velocity is measured from the launch site (a point fixed
        // to the rotating Earth), not from the centre of the Earth: the tolerance then follows the flight
        // distance and the speed over ground instead of the Earth radius and the rotation speed.
        if(!fixed&&y.size()>=6){auto site=llh_to_ecef(c.launcher->origin);size_t n=y.size();
            o.scale_origin=[site,n](double t){State s(n,0.);auto p=mul(transpose(eci_to_ecef(t)),site);auto v=cross(Vec3{0,0,earth_rotation},p);
                for(size_t i=0;i<3;++i){s[i]=p[i];s[i+3]=v[i];if(n==19){s[13+i]=p[i];s[16+i]=v[i];}}return s;};}
        // The step error is the largest of the group errors: position, velocity, angular rate, attitude
        // (and the canopy position and velocity of the 19-state recovery), not one RMS over all components.
        if(!fixed&&(y.size()==13||y.size()==19)){o.error_groups={0,0,0,1,1,1,2,2,2,3,3,3,3};if(y.size()==19)o.error_groups.insert(o.error_groups.end(),{4,4,4,5,5,5});o.group_control=c.group_error_control;}
        if(y.size()==19){o.relative_scale_limit.assign(19,std::numeric_limits<double>::infinity());double line=recovery.line_length;for(size_t i=0;i<3;++i)o.relative_scale_limit[i]=o.relative_scale_limit[13+i]=line;o.atol.insert(o.atol.end(),translation_atol.begin(),translation_atol.end());o.post=[](double t,const State& y){auto result=y;auto rigid=normalized_state(t,State(y.begin(),y.begin()+13));std::copy(rigid.begin(),rigid.end(),result.begin());return result;};}
        if(name.rfind("soft_",0)==0){
            auto apex=event("APOGEE",[](double t,const State& s){return kin(s,t).velocity_ned[2];},1);
            apex.code="SOFT_APOGEE";apex.priority=event_priority("APOGEE");apex.terminal=false;events.push_back(std::move(apex));
        }
        if(name.rfind("payload_parachute",0)==0){auto apex=event("PAYLOAD_SOFT_APOGEE",[](double t,const State& s){return kin(s,t).velocity_ned[2];},1);apex.terminal=false;events.push_back(apex);}
        o.events=std::move(events);o.breakpoints=std::move(breaks);o.cancel=c.cancel;
        if(y.size()==19){auto canopy_ground=ground(c,"_INTERNAL_CANOPY_GROUND");canopy_ground.value=[surface=c.surface](double t,const State& y){State point(y.begin()+13,y.begin()+19);auto k=kin(point,t);return k.llh[2]-surface->height(k.llh[0],k.llh[1]);};
            canopy_ground.rate_bound=[surface=c.surface](const DensePiece& p){return surface_rate_bound(*surface,p,13);};o.events.push_back(std::move(canopy_ground));}
        if(!phase_target&&c.status)c.status(status,start);
        if(!phase_target&&(c.status||c.progress)){auto last=Clock::now();o.progress=[&,last,base,span,start,end,status](double value) mutable {
            auto now=Clock::now();if(now-last<std::chrono::milliseconds(50)&&value<1)return;last=now;
            if(c.status)c.status(status,start+value*(end-start));if(c.progress)c.progress(std::min(1.,base+span*value));};}
        // The evaluation budget grows with the grid cells of the request, so a fine step alone does not exhaust it. A detailed-
        // recovery descent that exhausts it while the error control splits the cells (more than 4 steps per cell so far) follows
        // the line period: say so. Otherwise the general budget message stands (values: budget, steps, cells).
        const bool line_state=y.size()==19&&recovery.enabled&&recovery.canopy_mass>0;
        auto fail=[&](const NumericalError& e){
            std::string key=e.key,what=name+": "+e.what();State values=e.values;
            if(line_state&&key=="#LOC_Error_SimulationBudget"&&values.size()>=3&&values[1]>4*std::max(1.,values[2])){double frequency=std::round(10*std::sqrt(recovery.stiffness/recovery.canopy_mass)/(2*pi))/10;
                key="#LOC_Recovery_Error_LineBudget";values.resize(1);values.push_back(frequency);what+=" (recovery line natural frequency about "+std::to_string(frequency)+" Hz; the step size follows the line stiffness)";}
            else if(key=="#LOC_Error_SimulationBudget")values.resize(std::min<size_t>(values.size(),1));
            NumericalError error(what,key,values);error.diagnostics=e.diagnostics;error.diagnostics["phase"]=name;throw error;};
        // The evaluation of this phase's states, for the logs, the summary and a program that runs along.
        const std::string scope=name.rfind("launcher",0)==0?"launcher":name.rfind("payload_parachute",0)==0?"payload_soft":
            (name.rfind("payload_ballistic",0)==0||name.rfind("payload_flight",0)==0)?"payload_hard":name.rfind("soft_",0)==0?"soft":name.rfind("hard_",0)==0?"hard":"ascent";
        Evaluate evaluate=f.evaluate;const bool on_rail=y.size()==2;
        if(on_rail) {
                RunConfig rail_config;rail_config.launcher=c.launcher;rail_config.flight=c.flight;
                rail_config.azimuth_deg=c.azimuth_deg;rail_config.elevation_deg=c.elevation_deg;rail_config.roll_deg=c.roll_deg;
                auto body=evaluator(c.flight);
                bool held=name.rfind("launcher_hold",0)==0;
                evaluate=[rail_config,body,held](double t,const State& state,int side,unsigned mask){auto y=rail_to_flight(t,state,rail_config,side);bool acceleration=mask&(Constraint|Forces|(1u<<Acceleration));auto sample=body(t,y,side,acceleration?mask|Forces|MassEngine:mask);
                    if(acceleration){auto d=rail_config.launcher->diagnostics(State2{state[0],state[1]},t,side);auto cg=rail_config.flight->mass->cg_kinematics(t,side);auto k=kin(y,t);auto axis=mul(transpose(ecef_to_ned(rail_config.launcher->origin)),rail_config.launcher->axis);Vec3 rotation={0,0,earth_rotation};
                        auto ae=add(scale(axis,(held?0.:d.free_acceleration)+cg[2]),add(scale(cross(rotation,scale(axis,state[1]+cg[1])),2),cross(rotation,cross(rotation,k.position_ecef))));auto a=mul(transpose(k.c_ie),ae);const auto& free=POLARIS_QUANTITY("acceleration_eci");Vec3 afree={sample.at(free.offset),sample.at(free.offset+1),sample.at(free.offset+2)};
                        sample.put(POLARIS_QUANTITY("constraint_reaction_eci"),scale(sub(a,afree),sample.at(POLARIS_QUANTITY("mass").offset)));sample.put(POLARIS_QUANTITY("constrained_acceleration_eci"),a);sample.value[Acceleration]=norm(a);sample.put(POLARIS_QUANTITY("acceleration_eci"),a);auto ned=mul(k.c_en,ae);sample.put(POLARIS_QUANTITY("acceleration_ned"),ned);sample.put(POLARIS_QUANTITY("acceleration_body"),mul(ned_to_body(Quat{y[9],y[10],y[11],y[12]}),ned));sample.put(POLARIS_QUANTITY("specific_acceleration_eci"),sub(a,gravity(k.position_eci)));sample.put(POLARIS_QUANTITY("specific_force_body"),mul(ned_to_body(Quat{y[9],y[10],y[11],y[12]}),sub(ned,mul(k.c_en,mul(k.c_ie,gravity(k.position_eci))))));sample.put(POLARIS_QUANTITY("angular_acceleration_body"),Vec3{0,0,0});}
                    if(mask&Constraint){auto d=rail_config.launcher->diagnostics(State2{state[0],state[1]},t,side);sample.put(POLARIS_QUANTITY("tail_position"),state[0]-rail_config.launcher->lower_lug);sample.put(POLARIS_QUANTITY("tail_velocity"),state[1]);sample.put(POLARIS_QUANTITY("tail_acceleration"),held?0.:d.free_acceleration);sample.put(POLARIS_QUANTITY("contact_reaction"),held?d.contact_reaction:0.);}
                    if(mask&Constraint){sample.put(POLARIS_QUANTITY("upper_lug_position"),state[0]-rail_config.launcher->lower_lug+rail_config.launcher->upper_lug);sample.put(POLARIS_QUANTITY("lower_lug_position"),state[0]);}
                    return sample;};
        }
        Following* following=motion&&(name.rfind("launcher_",0)==0||name=="powered_flight"||name=="coast_to_apogee"||name.rfind("hard_",0)==0)&&!(on_rail&&name.rfind("launcher_hold",0)==0)?&along:
            payload_motion&&name=="payload_flight_rigid"?&payload_along:nullptr;
        if(following)
            o.follow=[&,evaluate,start,following](double from,double until,const std::function<State(double)>& state){
                IntegrationOptions::Cut cut;auto query=[&](double t){if(t<start)return following->before(t);EvaluationRow row;row.state=state(t);row.sample=evaluate(t,row.state,0,sensor_mask);row.status=Valid;return row;};
                if(!following->started&&following->until>from){following->started=true;following->program->start(query,lift_time,infinity);}
                for(;;){
                    const double limit=std::min(until,following->until-2*sil_time_s);if(!(limit>=from))return cut;
                    const double tick=following->program->follow(query,limit,following->mask);if(!std::isfinite(tick))return cut;
                    bool stop=following->command&&following->command(tick);if(!stop&&tick<=from+1e-9)continue;
                    // The other programs act at the same instant too: the next step must start from all of their commands.
                    cut.time=std::max(from,tick);
                    for(;;){const double last=std::min(cut.time,following->until-2*sil_time_s);if(!(last>=from)||!std::isfinite(following->program->follow(query,last,following->mask)))break;if(following->command&&following->command(cut.time))stop=true;}
                    cut.stop=stop;return cut;}};
        if(const auto& motions=scope.rfind("payload_",0)==0?payload_along.motions:along.motions;!motions.empty()&&!fixed&&y.size()>=13)
            o.next_change=[motions](double t){double next=infinity;for(const auto& set:motions)next=std::min(next,set->next_change(t));return next;};
        std::shared_ptr<Segment> segment;bool reused=false;
        auto run=[&]{try {segment=integrate(std::move(f.point),std::move(y),start,end,fixed,o);}catch(const Cancelled&) {throw;}catch(const NumericalError& e) {fail(e);}};
        if(memo&&!model.empty()){
            segment=memo->find(model,start,end,y,fixed,tipoff,o);reused=bool(segment);
            if(!reused){
                PhaseMemo::Entry entry{model,start,end,y,o.breakpoints,fixed,tipoff,o.events,nullptr};
                run();
                entry.segment=segment;memo->entries.push_back(std::move(entry));
            }
            y.clear();
        }else run();
        require_progress(*segment,start);
        if(name.find("probe")==std::string::npos) {
            if(evaluate)phase_result.evaluation->phases.push_back({segment,evaluate,scope,name});
            if(scope=="soft")for(const auto& trigger:segment->events)if(trigger.code=="SOFT_APOGEE")append(phase_result,trigger.code,trigger.time,"parachute");
            if(scope=="payload_soft")for(const auto& trigger:segment->events)if(trigger.code=="PAYLOAD_SOFT_APOGEE")append(phase_result,trigger.code,trigger.time,"payload_soft");
        }
        if(segment->termination=="end"&&!c.forced_end_enabled&&segment->end_time>=c.end_time_s-1e-9&&name.rfind("launcher",0)!=0)
            throw NumericalError("safety time limit reached in "+name,"#LOC_Error_SimulationSafetyLimit",{c.end_time_s});
        if(!phase_target)performance[name]=Data::Object{{"integrator",fixed?"RK4":"DOP853"},{"wall_time_s",std::chrono::duration<double>(Clock::now()-started).count()},
            {"simulated_duration_s",segment->end_time-start},{"start_time_s",start},{"end_time_s",segment->end_time},
            {"output_sample_count",segment->times.size()},{"state_dimension",segment->end_state.size()},{"nfev",segment->nfev},
            {"configured_max_step_s",o.max_step},{"known_boundary_count",o.breakpoints.size()},{"configured_output_step_s",fixed?Data():Data(c.output_step_s)},{"termination",segment->termination},{"reused_after_restart",reused},{"event_search",segment->event_statistics}};
        return segment;
    };
    auto stop=[&](bool tip=false) {auto e=event("_INTERNAL_LAUNCHER_STOP",[&,tip](double t,const State& y) {
        return t<burn?1:tip?c.tipoff_launcher->lug_velocity(t,fixed<13>(y)):y[1];},-1);
        e.details["guard"]="enabled from burnout (raised to the time grid)";return e;};
    auto clear_check=[&](const Segment& s,std::string code) {
        if(has(s,code))return;
        if(has(s,"_INTERNAL_LAUNCHER_STOP"))throw NumericalError("rocket stopped or reversed on the launcher after burnout","#LOC_Error_LauncherStalled",{s.end_time,c.launcher->rail});
        throw NumericalError("launch clear was not reached","#LOC_Error_LauncherNotClear",{s.end_time,c.launcher->rail});};
    State payload_initial,separated_body;double timer_sep=infinity;
    // A second canopy set to an altitude opens with the first one when that altitude was passed on the way down before.
    auto below_altitude=[&](const State& y,double t,double altitude){const auto k=kin(y,t);return k.velocity_ned[2]>=0&&orthometric_height(k.llh,c.flight->height_datum)<=altitude;};
    auto separate_payload=[&](State y,double t,bool soft=false) {
        if(std::isfinite(r.separation)||t>=c.end_time_s-simultaneous_time_s)return y;auto body=separate(y,t,c,r,payload_initial,soft);
        if(!soft){separated_body=body;r.hard_separation=t;}return body;};
    auto not_released=[&](std::string reason,double end) {
        if(c.payload_flight&&!std::isfinite(r.separation)&&c.payload_separation_mode=="timer")r.diagnostics["payload_separation_status"]=Data::Object{
            {"status","not_reached_before_body_trajectory_end"},{"reason",reason},{"scheduled_time_s",timer_sep},{"body_trajectory_end_time_s",end}};};
    auto finish_sil=[&]{if(c.controller){c.controller->finish();r.diagnostics["sil"]=c.controller->result();}if(c.payload_controller){c.payload_controller->finish();r.diagnostics["sil_payload"]=c.payload_controller->result();}};
    auto finish=[&]() {
        if(c.payload_flight&&c.payload_separation_mode=="sil"&&!std::isfinite(r.separation))r.diagnostics["payload_separation_status"]=Data::Object{{"status","not_separated"},{"reason","sil_no_command_before_parent_trajectory_end"}};
        for(const auto& e:r.events)if(e.code=="PAYLOAD_PARACHUTE_DEPLOY")r.evaluation->payload_deployment=e.time;
        // How the ground scan near the terrain was certified: slope read from the tile nodes, or the assumed limit.
        if(c.surface->gsi&&c.min_time_step_s<c.time_step_s)r.diagnostics["terrain_slope_bound"]=Data::Object{{"steps_with_measured_slope",c.surface->slope_measured},{"steps_with_assumed_slope",c.surface->slope_assumed},
            {"largest_measured_slope",c.surface->slope_largest},{"assumed_slope",terrain_rate_factor-1}};
        if(c.payload_flight&&!r.payload_hard.empty()){
            double actual_end=r.payload_soft.empty()?r.payload_hard.back()->end_time:r.payload_soft.back()->end_time;
            r.events.erase(std::remove_if(r.events.begin(),r.events.end(),[actual_end](const FlightEvent& e){return (e.code=="PAYLOAD_IGNITION"||e.code=="PAYLOAD_BURNOUT")&&e.time>actual_end+simultaneous_time_s;}),r.events.end());
        }
        finish_sil();r.evaluation->deployment=r.deployment;r.diagnostics["integration_performance"]=performance;sort_events(r);return out;
    };
    try {
        State rail={0,0};auto initial=c.launcher->diagnostics(fixed<2>(rail),0);
        if(initial.clear>=0||(c.tipoff_enabled&&c.launcher->upper_lug-c.launcher->lower_lug>=c.launcher->rail))throw NumericalError("initial lug position is at or beyond the rail end","#LOC_Error_LauncherGeometry");
        if(initial.thrust>0)append(r,"THRUST_START",0);
        double start=0;bool released=initial.free_acceleration>0,first_release=true;
        Data::Array contacts;
        r.diagnostics["liftoff_detection"]=Data::Object{{"initial_net_force_n",initial.net},{"initial_free_tail_acceleration_m_s2",initial.free_acceleration},
            {"initial_contact_reaction_n",initial.contact_reaction},{"criterion","unilateral_tail_contact"},{"initial_condition_triggered",released}};
        auto contact_rail=[&](const std::string& code,double lug,const std::string& name) {
            for(size_t cycle=0;cycle<1000;++cycle) {
                std::string suffix=cycle?"_contact_"+std::to_string(cycle):"";
                if(!released) {
                    double end=std::min(c.end_time_s,burn);
                    if(start>=end)throw NumericalError("rocket remains in contact with its support","#LOC_Error_LauncherStalled",{start,c.launcher->rail});
                    auto lift_event=event("_INTERNAL_LAUNCHER_RELEASE",[&](double t,const State&) {return c.launcher->diagnostics(State2{},t,0,false).free_acceleration;},1);
                    lift_event.include_initial_zero=true;
                    auto lift=phase(PhaseRhs{[](double,const State&,State& out){out.assign(2,0.);},{}},rail,start,end,{lift_event},
                        "launcher_hold_to_liftoff"+suffix,"liftoff",0,.05,true,false,{},nullptr,"hold");
                    r.launcher.push_back(lift);
                    if(!has(*lift,"_INTERNAL_LAUNCHER_RELEASE"))throw NumericalError("The vehicle did not lift off before burnout",
                        first_release?"#LOC_Error_NoLiftoff":"#LOC_Error_LauncherStalled",first_release?State{lift->end_time}:State{lift->end_time,c.launcher->rail});
                    rail=lift->end_state;start=lift->end_time;released=true;
                }
                if(first_release) {auto d=c.launcher->diagnostics(fixed<2>(rail),start);
                    lift_time=start;append(r,"LIFTOFF",start,"launcher",{{"initial_condition_triggered",start==0},{"net_force_n",d.net},{"free_tail_acceleration_m_s2",d.free_acceleration}});first_release=false;}
                contacts.emplace_back(Data::Object{{"type","release"},{"time_s",start},{"tail_state",numbers(rail)}});
                auto contact=event("_INTERNAL_LAUNCHER_BASE_CONTACT",[](double,const State& y){return y[0];},-1);contact.include_initial_zero=true;
                PhaseRhs free_rhs{[model=c.launcher](double t,const State& y,State& out){auto v=model->released_derivative(t,fixed<2>(y));out.assign(v.begin(),v.end());},
                    [model=c.launcher](double t,const State& y,int side,State& out){auto v=model->released_derivative(t,fixed<2>(y),side);out.assign(v.begin(),v.end());}};
                auto segment=phase(free_rhs,rail,start,launcher_end,
                    {event(code,[&,lug](double,const State& y){return y[0]-c.launcher->lower_lug+lug-c.launcher->rail;},1),contact,stop()},
                    name+suffix,"rail",.05,.10,true,false,{},nullptr,"rail");
                r.launcher.push_back(segment);record(r,*segment,"launcher_fixed");
                if(!has(*segment,"_INTERNAL_LAUNCHER_BASE_CONTACT")) {clear_check(*segment,code);return segment;}
                start=segment->end_time;double v=segment->end_state[1],m=c.launcher->mass->at(start).mass;
                contacts.emplace_back(Data::Object{{"type","support_impact"},{"time_s",start},{"incoming_tail_velocity_m_s",v},
                    {"impulse_n_s",-m*v},{"restitution",0.}});
                // Exact constraint reset at the detected impact: rigid, perfectly inelastic support.
                // This is not a position nudge or a clamp of free-flight acceleration.
                rail={0.,0.};released=false;
            }
            throw NumericalError("launcher contact event budget exceeded","#LOC_Error_SimulationBudget",{1000.});
        };
        std::shared_ptr<Segment> clear;State y;Data::Object tip;
        if(!c.tipoff_enabled) {
            clear=contact_rail("LAUNCH_CLEAR",std::min(c.launcher->upper_lug,c.launcher->lower_lug),"launcher_fixed_to_launch_clear");
            y=rail_to_flight(clear->end_time,clear->end_state,c);
            tip={{"enabled",false},{"launcher_attitude_locked",true}};
        } else {
            auto upper=contact_rail("UPPER_LUG_CLEAR",c.launcher->upper_lug,"launcher_fixed_to_upper_lug_clear");
            auto z=rail_to_flight(upper->end_time,upper->end_state,c);
            clear=phase(rhs<Tipoff,13>(c.tipoff_launcher),z,upper->end_time,launcher_end,
                {event("LAUNCH_CLEAR",[&](double t,const State& y){return c.tipoff_launcher->clear(t,fixed<13>(y));},1),stop(true)},
                "launcher_tipoff_single_lower_lug","tipoff",.1,.05,false,true,{},nullptr,"tipoff");
            r.launcher.push_back(clear);record(r,*clear,"launcher_tipoff");clear_check(*clear,"LAUNCH_CLEAR");y=clear->end_state;
            double pe=0,ve=0,reaction=0;TipoffDiagnostics last;
            for(size_t i=0;i<clear->times.size();++i) {last=c.tipoff_launcher->diagnostics(fixed<13>(clear->states[i]),clear->times[i]);pe=std::max(pe,last.position_error);ve=std::max(ve,last.velocity_error);reaction=std::max(reaction,norm(last.reaction));}
            tip={{"enabled",true},{"launcher_attitude_locked",false},{"upper_lug_clear_time_s",upper->end_time},{"tipoff_duration_s",clear->end_time-upper->end_time},
                {"maximum_lug_constraint_position_error_m",pe},{"maximum_lug_constraint_velocity_error_m_s",ve},{"maximum_lug_reaction_force_n",reaction},
                {"launch_clear_cg_tail_rate_m_s",last.cg_rate},{"launch_clear_cg_tail_acceleration_m_s2",last.cg_acceleration},{"nfev",clear->nfev}};
        }
        r.diagnostics["launcher_contact_history"]=std::move(contacts);
        for(auto& v:angular_data(y,clear->end_time))tip[v.first]=v.second;r.diagnostics["tipoff_summary"]=tip;
        auto k=kin(y,clear->end_time);auto d=c.flight->diagnostics(fixed<13>(y),clear->end_time);Quat quat={y[9],y[10],y[11],y[12]};
        double qnorm=0;for(double q:quat)qnorm+=q*q;
        r.diagnostics["launch_clear_transition"]=Data::Object{{"time_s",clear->end_time},{"cg_position_eci_m",numbers(vector(y))},{"cg_velocity_eci_m_s",numbers(vector(y,3))},
            {"velocity_ned_m_s",numbers(k.velocity_ned)},{"velocity_m_s",norm(k.velocity_ned)},{"velocity_ecef_norm_m_s",norm(k.velocity_ecef)},
            {"rail_velocity_m_s",dot(k.velocity_ned,c.launcher->axis)},{"cg_acceleration_eci_m_s2",numbers(d.acceleration)},
            {"cg_acceleration_m_s2",norm(d.acceleration)},{"cg_acceleration_g",norm(d.acceleration)/9.80665},{"quaternion_norm",std::sqrt(qnorm)}};
        start=clear->end_time;auto active=c.flight;
        // Timers count from ignition (t=0). A time before launch clear is applied at launch clear.
        if(c.payload_flight&&c.payload_separation_mode=="timer")timer_sep=snap(c.payload_separation_timer_after_ignition_s);
        const double clear_time=start;
        // Event processing unit. A leg advances one body along one branch. Each step integrates to the first
        // terminal trigger; every trigger the integrator reported at that time forms one Instant, and settle()
        // applies all of its state transitions in a fixed order (ground, apogee, separation, burnout) before
        // the model and the events of the next step are rebuilt. No time is added to pass a boundary: a
        // transition that is due where a leg starts or restarts is applied there.
        struct Instant{std::shared_ptr<Segment> segment;double time;bool is(const char* code)const{return has(*segment,code);}};
        // until: end of the integration window (the configured end unless set); book: record of a trial trajectory.
        struct Step{PhaseRhs rhs;std::vector<Event> events;std::string name,status;double base=0,span=0;State breaks;double until=infinity;Core* book=nullptr;std::string model;};
        struct Leg{State y;double t=0;std::function<bool(Step&)> plan;std::function<bool(const Instant&)> inspect,settle;};
        auto fly=[&](Leg& leg){
            std::shared_ptr<Segment> last;
            for(;;){Step step;if(!leg.plan(step))break;
                auto& book=step.book?*step.book:r;size_t registered=book.evaluation->phases.size();auto previous=performance.find(step.name);bool had=previous!=performance.end();Data kept=had?previous->second:Data();
                last=phase(std::move(step.rhs),leg.y,leg.t,std::isfinite(step.until)?step.until:c.end_time_s,std::move(step.events),step.name,step.status,step.base,step.span,false,false,std::move(step.breaks),step.book,step.model);
                if(leg.inspect&&leg.inspect(Instant{last,last->end_time})){
                    // A command inside this step re-plans it. The discarded integration leaves no record.
                    book.evaluation->phases.erase(book.evaluation->phases.begin()+std::ptrdiff_t(registered),book.evaluation->phases.end());
                    if(!step.book){if(had)performance[step.name]=kept;else performance.erase(step.name);}last.reset();continue;}
                leg.y=last->end_state;leg.t=last->end_time;
                if(!leg.settle(Instant{last,leg.t}))break;}
            return last;};
        // A branch that needs one step only (the payload legs: their events are non-terminal inside the step).
        auto single=[&](Step step,State state,double from){
            Leg leg;leg.y=std::move(state);leg.t=from;bool planned=false;
            leg.plan=[&](Step& s){if(planned)return false;s=std::move(step);planned=true;return true;};
            leg.settle=[](const Instant&){return false;};return fly(leg);};
        const char* const separation_timer="_INTERNAL_PAYLOAD_TIMER_SEPARATION";
        auto separation_pending=[&](double from){return !std::isfinite(r.separation)&&ahead(timer_sep,from);};
        auto detach=[&](State state,double t,bool soft=false){active=c.detached_flight;return separate_payload(std::move(state),t,soft);};
        // SIL separation is an event source of the Hard leg while that leg is the vehicle's real trajectory
        // (until the main parachute deploys). The program advances step by step behind the integration; a
        // command inside the step just integrated re-plans that step with the separation scheduled, so
        // nothing before it is computed twice. Commands found later on the recovery branch restart the flight.
        auto watch=std::dynamic_pointer_cast<SeparationWatch>(c.controller);
        bool follow=!motion&&watch&&watch->armed&&c.payload_flight,watch_separation=follow,follow_to_deployment=false;double follow_limit=infinity;
        if(follow&&!main_sil&&c.parachute_cds_m2>0&&c.parachute_deployment_mode!="off"){
            if(c.parachute_deployment_mode=="timer")follow_limit=std::max(clear_time,snap(c.parachute_timer_after_ignition_s+c.parachute_deployment_timing_offset_s));
            else follow_to_deployment=true;}
        // An apogee deployment advanced by a negative offset is not known while the vehicle still ascends, but it
        // cannot come earlier than the time reached plus that offset: the program stays that far behind.
        bool apex_known=false;const double early=follow_to_deployment?std::min(0.,c.parachute_deployment_timing_offset_s):0.;
        if(follow){double lift=0;for(const auto& e:r.events)if(e.code=="LIFTOFF")lift=e.time;watch->start(hard_query,lift,clear_time);}
        // True when the step ending at `end` must be planned again with the separation now scheduled.
        auto scan=[&](double begin,double end){
            if(!follow)return false;auto& program=watch->program();unsigned mask=(watch_separation?4u:0u)|(main_sil?1u:0u);
            double limit=early<0&&!apex_known?std::max(clear_time,end+early):follow_limit;
            // Samples taken exactly on a step boundary or at deployment belong to the following phase: stay short of both.
            double t=program.advance(hard_query,std::min(end,limit)-2*sil_time_s,-int(mask));
            if(!std::isfinite(t)&&watch_separation){double waiting=program.pending(3);if(waiting<=std::min(end,limit))t=program.advance(hard_query,waiting,-int(mask));}
            if(!std::isfinite(t))return false;
            double command=program.pending(3);
            // The main parachute command came first: from there the program follows the recovery branch.
            if(!(watch_separation&&std::isfinite(command)&&command<=t+simultaneous_time_s)){follow=false;return false;}
            if(command<clear_time-simultaneous_time_s)throw NumericalError("#LOC_SIL_Error_PayloadSeparationBeforeClear");
            // A command behind the step being integrated cannot be applied by re-planning this step: restart.
            if(std::max(command,clear_time)<begin-exact_time_s)throw SeparationCommand{command,clear_time};
            timer_sep=snap(std::max(command,clear_time));watch->armed=false;watch_separation=false;follow=main_sil;program.separation_expected(timer_sep);
            return timer_sep<=end;};
        // While the program still follows the Hard leg, a separation on it is real: raise separation_pin_out there.
        auto pin_out=[&]{if((follow||r.separation<follow_until)&&std::isfinite(r.separation))(watch?watch->program():*c.controller).applied(3,r.separation);};
        if(motion){
            // The commands the program gives as it runs along: the separation is scheduled and the step planned again, the main
            // parachute ends the run along the Hard trajectory.
            const bool release=watch&&watch->armed&&c.payload_flight;if(std::isfinite(timer_sep))c.controller->separation_expected(timer_sep);
            if(c.parachute_cds_m2>0&&c.parachute_deployment_mode=="timer")follow_until=std::max(clear_time,snap(c.parachute_timer_after_ignition_s+c.parachute_deployment_timing_offset_s));
            follow_command=[&,release](double){
                const double deploy=main_sil?c.controller->pending(1):infinity;if(main_sil&&std::isfinite(deploy)){follow_until=std::min(follow_until,std::max(clear_time,snap(deploy)));follow_mask&=~1u;}
                const double command=release&&(follow_mask&4u)?c.controller->pending(3):infinity;if(!std::isfinite(command)||command>=follow_until)return false;
                if(command<clear_time-simultaneous_time_s)throw NumericalError("#LOC_SIL_Error_PayloadSeparationBeforeClear");
                timer_sep=snap(std::max(command,clear_time));follow_mask&=~4u;watch->armed=false;c.controller->separation_expected(timer_sep);return true;};
            follow_mask=(release?4u:0u)|(main_sil?1u:0u);follow_command(clear_time); // commands of the launcher phase
        }
        if(!std::isfinite(r.separation)&&due(timer_sep,start)){y=detach(y,start);}
        auto apex_event=event("APOGEE",[](double t,const State& s){return kin(s,t).velocity_ned[2];},1);
        std::shared_ptr<Segment> apex;
        auto ascent_guard=[&](const Segment& s) {if(!has(s,"_INTERNAL_ASCENT_GROUND"))return false;
            append(r,"HARD_LANDING",s.end_time,"ascent_ground_guard");append(r,"SIMULATION_END",s.end_time);r.status="FAILED";r.termination="ground_contact_before_apogee";
            r.diagnostics["error"]="Ground contact occurred before the expected apogee boundary";return true;};
        // Hard leg: powered ascent, coast and the ballistic descent of the vehicle are one sequence of steps.
        // Reaching the configured end before the counterfactual apex must not discard timer recovery or an
        // already separated payload in that interval.
        enum class Stage{Powered,Coast,Descent,Ended};Stage stage=Stage::Powered;
        double apogee=infinity;State apogee_state;bool ascent_failed=false;
        auto leave_powered=[&](double now){if(now>=burn-exact_time_s)append(r,"BURNOUT",burn,"engine_profile");stage=Stage::Coast;};
        Leg body;body.y=y;body.t=start;
        body.plan=[&](Step& s){
            if(stage==Stage::Powered&&!(body.t<std::min(burn,c.end_time_s)-exact_time_s))leave_powered(body.t);
            if((stage==Stage::Coast&&!(body.t<c.end_time_s-exact_time_s))||(stage==Stage::Descent&&!(body.t<c.end_time_s)))stage=Stage::Ended;
            if(stage==Stage::Ended)return false;
            bool pending=separation_pending(body.t);
            if(stage==Stage::Descent){
                s.events={ground(c,"BODY_BALLISTIC_GROUND_INTERNAL")};if(body.t<burn-exact_time_s)s.events.push_back(timer("BURNOUT",burn));
                s.name=pending?"hard_ballistic_descent_before_payload_separation":"hard_ballistic_descent";s.status="hard_descent";s.base=.6;s.span=.2;
            }else{
                bool powered=stage==Stage::Powered;if(powered)s.events.push_back(timer("BURNOUT",burn));
                s.events.push_back(apex_event);s.events.push_back(ground(c,"_INTERNAL_ASCENT_GROUND"));
                s.name=powered?"powered_flight":"coast_to_apogee";s.status=powered?"powered":"coast";s.base=powered?.15:.35;s.span=powered?.2:.25;}
            if(pending)s.events.push_back(timer(separation_timer,timer_sep));
            s.rhs=rhs<Flight,13>(active);s.model=active==c.flight?"attached":"detached";return true;};
        body.inspect=[&](const Instant& now){
            if(!scan(body.t,now.time))return false;
            if(!std::isfinite(r.separation)&&due(timer_sep,body.t)){body.y=detach(body.y,body.t);pin_out();}
            return true;};
        body.settle=[&](const Instant& now){
            bool separation=!std::isfinite(r.separation)&&(now.is(separation_timer)||due(timer_sep,now.time));
            const bool command=now.is("_INTERNAL_PROGRAM_COMMAND");
            if(stage==Stage::Descent){
                r.hard.push_back(now.segment);bool burnout=now.is("BURNOUT");if(burnout)append(r,"BURNOUT",now.time,"hard_descent");
                if(now.is("BODY_BALLISTIC_GROUND_INTERNAL"))return false;
                if(separation){body.y=detach(body.y,now.time);pin_out();}
                return separation||burnout||command;}
            r.flight.push_back(now.segment);record(r,*now.segment,"flight");
            if(ascent_guard(*now.segment)){ascent_failed=true;return false;}
            bool top=now.is("APOGEE");
            if(top){apex=now.segment;apogee=now.time;apex_known=true;auto apex_k=kin(body.y,apogee);r.diagnostics["apogee_altitude_m"]=apex_k.llh[2];r.diagnostics["apogee_position_llh_deg_m"]=numbers(apex_k.llh);
                if(motion&&c.parachute_cds_m2>0&&c.parachute_deployment_mode=="apogee")follow_until=std::max(clear_time,snap(apogee+c.parachute_deployment_timing_offset_s));
                if(follow_to_deployment)follow_limit=std::max(clear_time,snap(apogee+c.parachute_deployment_timing_offset_s));}
            if(separation||(top&&c.payload_flight&&!std::isfinite(r.separation)&&c.payload_separation_mode=="apogee")){body.y=detach(body.y,now.time);pin_out();}
            if(top){if(stage==Stage::Powered)leave_powered(now.time);apogee_state=body.y;stage=Stage::Descent;return true;}
            if(stage==Stage::Coast&&!separation&&!command){stage=Stage::Ended;return false;}
            return true;};
        std::shared_ptr<Segment> hard=fly(body);if(ascent_failed)return finish();
        if(!hard)hard=clear;
        if(!apex)append(r,"SIMULATION_END_TIME_REACHED",body.t);
        start=body.t;
        r.hard_separation=r.separation;
        r.diagnostics["payload_parent_trajectory"]="hard";
        double hard_end=hard->end_time,body_end=hard_end,payload_end=0,max_q_error=0;
        for(auto& s:r.hard)for(auto& state:s->states) {double norm2=0;for(size_t i=9;i<13;++i)norm2+=state[i]*state[i];max_q_error=std::max(max_q_error,std::abs(std::sqrt(norm2)-1));}
        r.diagnostics["hard_model"]="13_state_6dof_to_ground";r.diagnostics["hard_state_dimension"]=13;if(apex)r.diagnostics["hard_apogee_state_dimension"]=13;r.diagnostics["hard_quaternion_norm_max_error"]=max_q_error;
        bool hard_ground=has(*hard,"BODY_BALLISTIC_GROUND_INTERNAL");
        if(hard_ground) {double v=std::abs(kin(hard->end_state,hard_end).velocity_ned[2]);
            append(r,"HARD_LANDING",hard_end,"ballistic",{{"vertical_speed_m_s",v},{"threshold_m_s",c.hard_landing_speed_m_s},{"trajectory","ballistic"}});r.diagnostics["hard_landing_vertical_speed_m_s"]=v;}
        else r.diagnostics["ballistic_termination"]=hard->termination;
        r.termination=hard_ground?"ground_contact":c.forced_end_enabled?(apex?"forced_end":"forced_end_before_apogee"):"safety_limit";
        double commanded=infinity;
        if(c.controller){if(c.payload_flight){double expected=std::isfinite(r.separation)?r.separation:timer_sep;if(std::isfinite(expected))c.controller->separation_expected(expected);}double lift=0;for(const auto& e:r.events)if(e.code=="LIFTOFF")lift=e.time;c.controller->start(hard_query,lift,clear->end_time);}
        if(main_sil){
            // The program sees separation_pin_out from the instant the vehicle really separated: a separation on
            // the Hard leg is real as long as the main parachute has not been commanded before it.
            if(r.separation<hard_end){commanded=c.controller->advance(hard_query,r.separation-2*sil_time_s,1);if(!std::isfinite(commanded))c.controller->applied(3,r.separation);}
            if(!std::isfinite(commanded))commanded=c.controller->advance(hard_query,hard_end,1);
            if(std::isfinite(commanded)&&commanded<clear->end_time-simultaneous_time_s)throw NumericalError("SIL commanded parachute deployment before launch clear; launcher deployment is unsupported");
            if(std::isfinite(commanded)&&c.parachute_cds_m2<=0)throw NumericalError("SIL commanded deployment but the main parachute CdS is zero");
            r.diagnostics["parachute_deployment_reason"]=std::isfinite(commanded)?"sil_command":"sil_no_command";}
        if(c.parachute_cds_m2>0&&(main_sil?std::isfinite(commanded):c.parachute_deployment_mode!="off")) {
            double nominal=main_sil?commanded:c.parachute_deployment_mode=="apogee"?apogee:c.parachute_timer_after_ignition_s;
            double offset=main_sil?0:c.parachute_deployment_timing_offset_s;
            double deploy=snap(main_sil?commanded:std::max(clear->end_time,nominal+offset));std::string reason=main_sil?"sil_command":c.parachute_deployment_mode=="apogee"?"apogee":"timer_after_ignition";
            if(!main_sil&&offset!=0)reason+="_timing_offset";
            if((has(*hard,"BODY_BALLISTIC_GROUND_INTERNAL")&&deploy>=hard_end-simultaneous_time_s)||deploy>=c.end_time_s-simultaneous_time_s)
                r.diagnostics["parachute_deployment_reason"]=deploy>=c.end_time_s-simultaneous_time_s?"trigger_at_or_after_end":"ground_at_or_before_trigger";
            else {
                State initial_soft=std::abs(deploy-apogee)<=1e-12?apogee_state:
                    (!separated_body.empty()&&std::abs(deploy-r.separation)<=1e-12)?separated_body:hard_at(deploy,r);
                // A separation after the recovery branch belongs to that
                // branch, not to the counterfactual Hard descent computed first.
                // Preserve Hard's transition for its logs, but rebuild the
                // public payload from the actual Soft state at the same trigger.
                r.diagnostics["payload_parent_trajectory"]="soft";
                if(c.payload_flight&&std::isfinite(r.separation)&&r.separation>deploy+1e-12) {
                    auto summary=r.diagnostics.find("payload_separation_summary");
                    if(summary!=r.diagnostics.end())r.diagnostics["hard_payload_separation_summary"]=summary->second;
                    double hard_sep=r.separation;
                    r.events.erase(std::remove_if(r.events.begin(),r.events.end(),[hard_sep](const FlightEvent& e){
                        return e.code=="PAYLOAD_SEPARATION"&&e.time==hard_sep;}),r.events.end());
                    r.diagnostics.erase("payload_separation_summary");
                    r.separation=infinity;payload_initial.clear();separated_body.clear();
                }
                r.deployment=deploy;r.deployment_state=initial_soft;r.diagnostics["soft_trajectory_available"]=true;
                r.diagnostics["parachute_deployment_reason"]=reason;r.diagnostics["parachute_deployment_state_dimension"]=13;
                r.diagnostics["parachute_deployment_interpolation_gap_s"]=0.;r.diagnostics["parachute_deployment_position_gap_m"]=0.;r.diagnostics["parachute_deployment_velocity_gap_m_s"]=0.;
                double qn=0;for(size_t i=9;i<13;++i)qn+=initial_soft[i]*initial_soft[i];r.diagnostics["parachute_deployment_quaternion_norm"]=std::sqrt(qn);
                r.diagnostics["parachute_nominal_deployment_time_s"]=nominal;r.diagnostics["parachute_deployment_timing_offset_s"]=offset;
                r.diagnostics["parachute_deployment_timing_clamped_at_launch_clear"]=nominal+offset<clear->end_time;
                append(r,"PARACHUTE_1_DEPLOY",deploy,"hard_branch",{{"mode",reason}});
                if(main_sil)c.controller->applied(1,deploy);
                double second=infinity;
                // Normal recovery is always the 13-state rigid body with canopy drag at the CG, so adding a
                // payload no longer changes the vehicle's equations of motion (residual thrust, aero, rotation).
                auto recovery_rhs=[&](double second,double sep){return c.recovery.enabled?rhs<Recovery,19>(body_recovery(c,deploy,second,sep)):rhs<RigidCanopy,13>(body_rigid_canopy(c,deploy,second,sep));};
                State recovery_initial=initial_soft;if(c.recovery.enabled){auto deployed_state=body_recovery(c,deploy,infinity,r.separation)->initial(fixed<13>(initial_soft),deploy);recovery_initial.assign(deployed_state.begin(),deployed_state.end());}
                double position_gap=norm(sub(vector(recovery_initial),vector(initial_soft))),velocity_gap=norm(sub(vector(recovery_initial,3),vector(initial_soft,3)));
                if(c.recovery.enabled){
                    auto model=body_recovery(c,deploy,infinity,r.separation);auto flight=model->body_model(deploy);auto before=flight->diagnostics(fixed<13>(initial_soft),deploy);
                    auto c_bi=mul(mul(transpose(before.kin.c_ie),transpose(before.kin.c_en)),transpose(before.c_nb));auto arm=sub(c.recovery.attachment,Vec3{0,0,before.mass.cg});
                    auto point=add(before.kin.position_eci,mul(c_bi,arm));auto point_velocity=add(before.kin.velocity_eci,mul(c_bi,sub(cross(vector(initial_soft,6),arm),Vec3{0,0,flight->mass->cg_kinematics(deploy)[1]})));
                    auto after=model->diagnostics(fixed<19>(recovery_initial),deploy);position_gap=norm(sub(after.attachment_eci,point));velocity_gap=norm(sub(after.attachment_velocity_eci,point_velocity));
                }
                r.diagnostics["parachute_deployment_position_gap_m"]=position_gap;r.diagnostics["parachute_deployment_velocity_gap_m_s"]=velocity_gap;
                if(c.recovery.enabled){State point(recovery_initial.begin()+13,recovery_initial.end());auto canopy=kin(point,deploy);if(canopy.llh[2]<=c.surface->resolved_height(canopy.llh[0],canopy.llh[1]))throw NumericalError("#LOC_Recovery_Error_InitialGround");}
                auto breaks=[&](double sep,double second) {State b={deploy,deploy+c.parachute_inflation_time_s};if(std::isfinite(second)){b.push_back(second);b.push_back(second+c.second_parachute_inflation_time_s);}if(std::isfinite(sep))b.push_back(sep);return b;};
                // Canopy leg: one descent under the canopy from deployment. A separation scheduled inside it splits
                // the leg at that instant unless a guard in `stops` fired with it (the ground wins). The real
                // Soft leg records the transition; the probes that only search the second-canopy trigger apply
                // the same transition to a scratch record.
                struct Canopy{std::vector<Event> guards;std::vector<std::string> stops;std::string name,before,after,status="second_parachute";double base=.8,span=.03;
                    std::function<double(bool)> model_separation;bool before_end=false,real=false;std::vector<EvaluationPhase>* probes=nullptr;};
                auto descend=[&](const Canopy& spec,State state,double second_time){
                    Leg leg;leg.y=std::move(state);leg.t=deploy;bool split=false,waited=false;Core scratch;Evaluate evaluate;
                    leg.plan=[&](Step& s){
                        double sep=spec.model_separation(split);auto f=recovery_rhs(second_time,sep);evaluate=f.evaluate;
                        waited=!split&&separation_pending(leg.t)&&(!spec.before_end||timer_sep<c.end_time_s);
                        {char key[160];std::snprintf(key,sizeof key,"canopy|%a|%a|%a",deploy,second_time,sep);s.model=key;}
                        s.rhs=std::move(f);s.events=spec.guards;if(waited)s.events.push_back(timer(separation_timer,timer_sep));
                        s.name=waited&&!spec.before.empty()?spec.before:split?spec.after:spec.name;s.status=spec.status;s.base=spec.base;s.span=spec.span;s.breaks=breaks(sep,second_time);return true;};
                    leg.settle=[&](const Instant& now){
                        if(spec.real)r.soft.push_back(now.segment);if(spec.probes)spec.probes->push_back({now.segment,evaluate,"soft","sil_probe"});
                        bool stopped=false;for(const auto& code:spec.stops)stopped=stopped||now.is(code.c_str());
                        if(waited&&now.is(separation_timer)&&!stopped){split=true;
                            if(!spec.real){State payload;leg.y=separate(leg.y,now.time,c,scratch,payload,true);return true;}
                            leg.y=detach(leg.y,now.time,true);if(!std::isfinite(r.separation))return false;
                            auto a=c.flight->mass->at(r.separation),b=c.detached_flight->mass->at(r.separation);
                            r.diagnostics["payload_soft_descent_mass_transition"]=Data::Object{{"time_s",r.separation},{"attached_mass_kg",a.mass},{"detached_body_mass_kg",b.mass},
                                {"attached_cg_tail_m",a.cg},{"detached_body_cg_tail_m",b.cg},{"attached_inertia_kg_m2",numbers(a.inertia)},{"detached_inertia_kg_m2",numbers(b.inertia)}};
                            return true;}
                        if(waited&&spec.real)r.diagnostics["payload_separation_reason"]="timer_after_soft_landing_or_end_time";
                        return false;};
                    return fly(leg);};
                // Separation at the apogee with the main canopy already open (a timer or a SIL command before the apogee): it belongs to the
                // apogee of this descent, not to that of the ballistic trajectory. Find it first, then schedule it like a timed separation.
                if(c.payload_flight&&c.payload_separation_mode=="apogee"&&!std::isfinite(r.separation)){
                    auto top=event("_INTERNAL_PAYLOAD_SEPARATION_APOGEE",[](double t,const State& s){return kin(s,t).velocity_ned[2];},1);
                    Canopy spec;spec.guards={ground(c,"_INTERNAL_SECOND_CANOPY_GROUND"),std::move(top)};spec.name=spec.after="payload_separation_apogee_probe";spec.model_separation=[](bool){return infinity;};
                    const double timed=c.second_parachute_enabled&&c.second_parachute_mode=="timer"?snap(std::max(deploy,deploy+c.second_parachute_timer_after_first_s+c.second_parachute_deployment_timing_offset_s)):infinity;
                    auto p=descend(spec,recovery_initial,timed);if(has(*p,"_INTERNAL_PAYLOAD_SEPARATION_APOGEE")){timer_sep=snap(p->end_time);if(c.controller)c.controller->separation_expected(timer_sep);}
                }
                if(c.second_parachute_enabled) {
                    if(second_sil){
                        std::vector<EvaluationPhase> probes;
                        Canopy spec;spec.guards={ground(c,"_INTERNAL_SECOND_CANOPY_GROUND")};spec.stops={"_INTERNAL_SECOND_CANOPY_GROUND"};spec.name=spec.after="second_parachute_sil_probe";
                        spec.model_separation=[&](bool split){return split?timer_sep:r.separation;};spec.before_end=true;spec.probes=&probes;
                        auto p=descend(spec,recovery_initial,infinity);
                        auto query=[&](double t){if(t<deploy)return hard_query(t);for(auto i=probes.rbegin();i!=probes.rend();++i)if(t>=i->segment->times.front()-1e-10&&t<=i->segment->end_time+1e-10){EvaluationRow row;row.state=i->segment->at(t);row.sample=i->evaluate(t,row.state,0,sensor_mask);row.status=Valid;return row;}return EvaluationRow{};};
                        // Until the second canopy is commanded the probe is the real descent, including its separation.
                        double pin=std::isfinite(r.separation)?r.separation:probes.size()>1?timer_sep:infinity;
                        if(pin<p->end_time){second=c.controller->advance(query,pin-2*sil_time_s,2);if(!std::isfinite(second))c.controller->applied(3,pin);}
                        if(!std::isfinite(second))second=c.controller->advance(query,p->end_time,2);
                        if(second<deploy-simultaneous_time_s)throw NumericalError("SIL commanded the second canopy before the main canopy; this sequence is unsupported");
                        if(second>=p->end_time-simultaneous_time_s)second=infinity;
                    }
                    else if(c.second_parachute_mode=="timer")second=deploy+c.second_parachute_timer_after_first_s;
                    else if(below_altitude(initial_soft,deploy,c.second_parachute_open_altitude_m))second=deploy;
                    else {double known=std::isfinite(r.separation)?r.separation:timer_sep;
                        Canopy spec;spec.guards={altitude("PARACHUTE_2_ALTITUDE_INTERNAL",c.second_parachute_open_altitude_m,c.flight->height_datum),ground(c,"_INTERNAL_SECOND_CANOPY_GROUND")};
                        spec.stops={"_INTERNAL_SECOND_CANOPY_GROUND","_INTERNAL_CANOPY_GROUND"};spec.name="second_parachute_altitude_probe";spec.after="second_parachute_altitude_probe_after_separation";
                        spec.model_separation=[&](bool split){return split?timer_sep:known;};
                        auto s=descend(spec,recovery_initial,infinity);
                        if(has(*s,"PARACHUTE_2_ALTITUDE_INTERNAL")&&!has(*s,"_INTERNAL_SECOND_CANOPY_GROUND")) {
                            auto probe_kinematics=kin(s->end_state,s->end_time);
                            if(probe_kinematics.llh[2]-c.surface->resolved_height(probe_kinematics.llh[0],probe_kinematics.llh[1])>ground_value_tolerance_m)second=s->end_time;
                        }}
                }
                if(c.second_parachute_enabled&&!second_sil&&std::isfinite(second)&&c.second_parachute_deployment_timing_offset_s!=0){
                    double nominal_second=second;second=std::max(deploy,nominal_second+c.second_parachute_deployment_timing_offset_s);
                    r.diagnostics["second_parachute_nominal_deployment_time_s"]=nominal_second;
                    r.diagnostics["second_parachute_deployment_timing_offset_s"]=c.second_parachute_deployment_timing_offset_s;
                    r.diagnostics["second_parachute_deployment_timing_clamped_at_first"]=nominal_second+c.second_parachute_deployment_timing_offset_s<deploy;
                }
                if(std::isfinite(second))second=snap(second);
                r.second_deployment=second;
                Canopy descent;descent.guards={ground(c,"BODY_PARACHUTE_GROUND_INTERNAL")};descent.stops={"BODY_PARACHUTE_GROUND_INTERNAL","_INTERNAL_CANOPY_GROUND"};
                descent.name="soft_parachute_descent";descent.before="soft_parachute_descent_before_payload_separation";descent.after="soft_parachute_descent_after_payload_separation";
                descent.status="soft_descent";descent.base=.83;descent.span=.04;descent.model_separation=[&](bool){return r.separation;};descent.real=true;
                std::shared_ptr<Segment> soft=descend(descent,recovery_initial,second);
                body_end=soft->end_time;auto props=(deploy>=r.separation?c.detached_flight:c.flight)->mass->at(deploy);
                r.diagnostics["recovery_handoff"]=Data::Object{{"time_s",deploy},{"position_gap_m",position_gap},{"velocity_gap_m_s",velocity_gap},
                    {"continuity_reference",c.recovery.enabled?"same body-fixed line attachment point":"tracked CG"},
                    {"position_eci_m",numbers(vector(initial_soft))},{"velocity_eci_m_s",numbers(vector(initial_soft,3))},
                    {"quaternion_xyzw",numbers(State(initial_soft.begin()+9,initial_soft.end()))},{"angular_velocity_body_rad_s",numbers(vector(initial_soft,6))},
                    {"mass_kg",props.mass},{"cg_tail_m",props.cg},{"inertia_body_kg_m2",numbers(props.inertia)},
                    {"state_source","DOP853 event/dense solution"},{"rotation_after_deployment",c.recovery.enabled?"integrated rigid body + canopy point mass + tension-only elastic line":"integrated rigid body; canopy drag applied at CG"},
                    {"canopy_policy","additive CdS, smoothstep inflation"},{"line_shock_model","not modeled"},{"canopy_cp_model","not modeled"}};
                if(c.recovery.enabled){auto& h=std::get<Data::Object>(r.diagnostics["recovery_handoff"].value);h["line_shock_model"]="elastic-line response after prescribed line stretch; extraction impulse not modeled";h["canopy_mass_kg"]=c.recovery.canopy_mass;h["line_natural_length_m"]=c.recovery.line_length;auto corrected=recovery_mass_properties(*(deploy>=r.separation?c.detached_flight:c.flight),c.recovery,deploy);h["body_cg_tail_body_m"]=numbers(corrected.cg);h["body_inertia_tensor_kg_m2"]=numbers(corrected.inertia);h["body_mass_kg"]=corrected.mass.mass;h["tracked_cg_position_shift_m"]=norm(sub(vector(recovery_initial),vector(initial_soft)));h["tracked_cg_velocity_shift_m_s"]=norm(sub(vector(recovery_initial,3),vector(initial_soft,3)));h["relative_position_error_scale_m"]=c.recovery.line_length;h["body_cg_inertia_policy"]="stowed canopy point mass at attachment removed; body CG and full inertia tensor reconstructed";}
                if(std::isfinite(second)) {bool reached=second<body_end-simultaneous_time_s;r.diagnostics["second_parachute_triggered"]=reached;
                    if(reached){append(r,"PARACHUTE_2_DEPLOY",second,"parachute",{{"mode",second_sil?"sil_command":c.second_parachute_mode},{"cds_m2",c.second_parachute_cds_m2}});if(second_sil)c.controller->applied(2,second);
                        if(double open=snap(second+c.second_parachute_inflation_time_s);open<=body_end+1e-12)append(r,"PARACHUTE_2_FULL_OPEN",open,"parachute");r.diagnostics["second_parachute_deploy_time_s"]=second;}
                    else r.diagnostics["second_parachute_reason"]="trigger_after_soft_landing";}
                if(double open=snap(deploy+c.parachute_inflation_time_s);open<=body_end+1e-12)append(r,"PARACHUTE_1_FULL_OPEN",open);
                if(has(*soft,"_INTERNAL_CANOPY_GROUND")&&!has(*soft,"BODY_PARACHUTE_GROUND_INTERNAL"))append(r,"CANOPY_GROUND_CONTACT",body_end,"parachute",{{"reason","canopy point reached ground; contact dynamics not modeled"}});
                else if(soft->termination=="event"){double vs=std::abs(kin(soft->end_state,body_end).velocity_ned[2]);append(r,vs<=c.hard_landing_speed_m_s?"SOFT_LANDING":"HARD_LANDING",body_end,"parachute",{{"vertical_speed_m_s",vs},{"trajectory","parachute"}});r.diagnostics["soft_landing_vertical_speed_m_s"]=vs;}
            }
        } else {r.diagnostics["soft_trajectory_available"]=false;r.diagnostics["parachute_deployment_reason"]=main_sil?"sil_no_command":"off";}
        if(!std::isfinite(r.deployment))r.diagnostics["soft_trajectory_available"]=false;
        if(!std::isfinite(r.separation)&&timer_sep>=body_end-1e-12)not_released("timer_at_or_after_body_trajectory_end",body_end);
        // The flight program observes the parent vehicle. Complete its actual
        // recovery trajectory before querying the independently flying engine.
        if(c.controller&&std::isfinite(r.separation))c.controller->applied(3,r.separation);
        // Finish the vehicle program on its own trajectory first. A separation command found only here restarts
        // the flight, and the payload program must not have run past that separation on the discarded branch.
        if(c.controller){r.evaluation->deployment=r.deployment;auto query=[&](double t){return r.evaluation->evaluate(std::isfinite(r.deployment)?"soft":"hard",t,0,sensor_mask);};c.controller->advance(query,body_end,0);}
        auto parent_query=[&](double t){return r.evaluation->evaluate(std::isfinite(r.deployment)?"soft":"hard",t,0,sensor_mask);};
        auto attached_payload_query=[&](double t){auto row=parent_query(t);return row.status==Valid?payload_view(std::move(row),t):row;};
        auto build_payload=[&](Core& dst,double ignition,bool probing,double forced_deploy=infinity){
            double payload_end=0;
            // The payload legs run through the same loop as the vehicle; a trial trajectory records into dst.
            auto payload_phase=[&](PhaseRhs f,State y,double from,double until,std::vector<Event> guards,std::string name,std::string status,double base,double span,bool,bool,State breaks){
                Step step;step.rhs=std::move(f);step.events=std::move(guards);step.name=std::move(name);step.status=std::move(status);step.base=base;step.span=span;step.breaks=std::move(breaks);
                step.until=until;step.book=probing?&dst:nullptr;return single(std::move(step),std::move(y),from);};
        if(!payload_initial.empty()&&c.payload_flight){
            // The payload with its engine lit at `lit` (never: the finite engine knots stay, behind the end of the calculation).
            std::shared_ptr<Flight> pf;std::shared_ptr<Engine> engine;bool powered=false;
            auto build=[&](double lit){
                pf=std::make_shared<Flight>(*c.payload_flight);pf->mass=std::make_shared<MassModel>(*pf->mass);pf->mass->engine=engine=std::make_shared<Engine>(*pf->mass->engine);
                const bool commanded=std::isfinite(lit);if(!commanded)lit=c.end_time_s+1;
                for(auto& t:engine->times)t+=lit;for(auto& t:engine->boundaries)t+=lit;engine->burn_start+=lit;engine->burn_end+=lit;
                powered=commanded&&engine->enabled&&std::any_of(engine->thrust.begin(),engine->thrust.end(),[](double v){return v!=0;});};
            if(ignition<dst.separation-simultaneous_time_s)ignition=infinity;
            auto payload_apex=event("PAYLOAD_APOGEE",[](double t,const State& s){return kin(s,t).velocity_ned[2];},1);payload_apex.terminal=false;
            const bool parachute=c.payload_parachute_enabled&&c.payload_parachute_cds_m2>0&&c.payload_parachute_mode!="off";
            std::vector<std::shared_ptr<Segment>> flown;double followed_deploy=infinity; // the deployment trigger found while a program runs along
            auto flown_at=[&](double t){for(size_t i=0;i+1<flown.size();++i)if(t<flown[i]->end_time)return flown[i]->at(t);return flown.back()->at(t);};
            if(!payload_motion){
                build(ignition);std::vector<Event> guards={ground(c,"PAYLOAD_HARD_GROUND_INTERNAL"),payload_apex};
                if(powered&&ignition<c.end_time_s){if(ignition==dst.separation)append(dst,"PAYLOAD_IGNITION",ignition,"payload_flight");else{auto ignition_event=timer("PAYLOAD_IGNITION",ignition);ignition_event.terminal=false;guards.push_back(ignition_event);}auto end=timer("PAYLOAD_BURNOUT",engine->burn_end);end.terminal=false;guards.push_back(end);}
                flown.push_back(payload_phase(rhs<Flight,13>(pf),payload_initial,dst.separation,c.end_time_s,guards,"payload_flight_rigid","payload_hard",.87,.04,false,false,engine->boundaries));
            }else{
                // The program moves the fins along the Hard trajectory until the parachute deploys. An ignition command ends the
                // step, and the next one has the engine lit; later ones (under the parachute) are not followed.
                const bool ignition_sil=c.payload_ignition_sil,chute_sil=parachute&&c.payload_parachute_mode=="sil",on_apogee=parachute&&c.payload_parachute_mode=="apogee",on_altitude=parachute&&!chute_sil&&!on_apogee&&c.payload_parachute_mode!="timer";
                auto deployed=[&](double trigger,double offset){followed_deploy=trigger;payload_along.until=std::min(payload_along.until,std::max(dst.separation,snap(trigger+offset)));};
                payload_along.until=infinity;payload_along.started=true;payload_along.before=[&](double t){return t<dst.separation?attached_payload_query(t):r.evaluation->evaluate("payload_hard",t,0,sensor_mask);};
                payload_along.mask=(ignition_sil?8u:0u)|(chute_sil?1u:0u);
                payload_along.command=[&](double){auto& program=*c.payload_controller;
                    if((payload_along.mask&1u)&&std::isfinite(program.pending(1))){payload_along.mask&=~1u;deployed(program.pending(1),0);}
                    if(!(payload_along.mask&8u)||!std::isfinite(program.pending(4))||program.pending(4)>=payload_along.until)return false;
                    payload_along.mask&=~8u;ignition=snap(std::max(dst.separation,program.pending(4)));return true;};
                if(parachute&&c.payload_parachute_mode=="timer")deployed(dst.separation+c.payload_parachute_timer_after_separation_s,c.payload_parachute_timing_offset_s);
                State y=payload_initial;double t=dst.separation;
                {   // What the program does at the instant of the separation.
                    build(infinity);auto evaluate=rhs<Flight,13>(pf).evaluate;
                    auto query=[&](double time){if(time<t)return payload_along.before(time);EvaluationRow row;row.state=y;row.sample=evaluate(t,y,0,sensor_mask);row.status=Valid;return row;};
                    while(std::isfinite(c.payload_controller->follow(query,t,payload_along.mask)))payload_along.command(t);
                    payload_along.command(t);build(ignition);
                }
                if(on_altitude&&orthometric_height(kin(y,t).llh,pf->height_datum)<=c.payload_parachute_open_altitude_m)deployed(t,c.payload_parachute_timing_offset_s);
                for(;;){
                    const bool seek=(on_apogee||on_altitude)&&!std::isfinite(followed_deploy);const double eligible=snap(powered?std::max(dst.separation,engine->burn_end):dst.separation);
                    std::vector<Event> guards={ground(c,"PAYLOAD_HARD_GROUND_INTERNAL")};auto apex=payload_apex;
                    if(seek&&on_apogee){
                        if(t>=eligible-simultaneous_time_s&&kin(y,t).velocity_ned[2]>=0){deployed(t,c.payload_parachute_timing_offset_s);continue;}
                        if(t>=eligible-simultaneous_time_s)apex.terminal=true;else guards.push_back(timer("_INTERNAL_PAYLOAD_ELIGIBLE",eligible));}
                    if(seek&&on_altitude)guards.push_back(altitude("PAYLOAD_PARACHUTE_ALTITUDE_INTERNAL",c.payload_parachute_open_altitude_m,pf->height_datum));
                    guards.push_back(std::move(apex));
                    if(powered&&ignition<c.end_time_s){
                        if(std::abs(ignition-t)<=simultaneous_time_s)append(dst,"PAYLOAD_IGNITION",t,"payload_flight");else if(ignition>t){auto lit=timer("PAYLOAD_IGNITION",ignition);lit.terminal=false;guards.push_back(lit);}
                        if(engine->burn_end>t+simultaneous_time_s){auto end=timer("PAYLOAD_BURNOUT",engine->burn_end);end.terminal=false;guards.push_back(end);}}
                    auto part=payload_phase(rhs<Flight,13>(pf),y,t,c.end_time_s,guards,"payload_flight_rigid","payload_hard",.87,.04,false,false,engine->boundaries);
                    flown.push_back(part);y=part->end_state;t=part->end_time;
                    if(seek&&(has(*part,"PAYLOAD_PARACHUTE_ALTITUDE_INTERNAL")||(on_apogee&&has(*part,"PAYLOAD_APOGEE")&&part->termination=="event"&&!has(*part,"_INTERNAL_PAYLOAD_ELIGIBLE")&&!has(*part,"_INTERNAL_PROGRAM_COMMAND"))))deployed(t,c.payload_parachute_timing_offset_s);
                    if(has(*part,"PAYLOAD_HARD_GROUND_INTERNAL")||part->termination!="event"||t>=c.end_time_s-simultaneous_time_s)break;
                    if(has(*part,"_INTERNAL_PROGRAM_COMMAND"))build(ignition);
                }
                payload_along.command=nullptr;payload_along.until=-infinity;
            }
            auto p=flown.back();
            for(const auto& part:flown){dst.payload_hard.push_back(part);for(const auto& e:part->events)if(e.code=="PAYLOAD_APOGEE"||e.code=="PAYLOAD_IGNITION"||e.code=="PAYLOAD_BURNOUT")append(dst,e.code,e.time,"payload_flight");}
            payload_end=std::max(payload_end,p->end_time);
            if(p->termination=="event"){double vs=std::abs(kin(p->end_state,p->end_time).velocity_ned[2]);append(dst,"PAYLOAD_HARD_LANDING",p->end_time,"payload_hard",{{"vertical_speed_m_s",vs}});dst.diagnostics["payload_hard_landing_vertical_speed_m_s"]=vs;}
            if(parachute){
                double deploy=infinity;
                if(payload_motion){if(c.payload_parachute_mode=="sil")forced_deploy=std::isfinite(followed_deploy)?snap(std::max(dst.separation,followed_deploy)):infinity;else deploy=followed_deploy;}
                else if(c.payload_parachute_mode=="sil"){} // Commanded by the payload program (forced_deploy).
                else if(c.payload_parachute_mode=="timer")deploy=dst.separation+c.payload_parachute_timer_after_separation_s;
                else if(c.payload_parachute_mode=="apogee"){
                    double eligible=snap(powered?std::max(dst.separation,engine->burn_end):dst.separation);
                    if(eligible<p->end_time-simultaneous_time_s){
                        if(kin(p->at(eligible),eligible).velocity_ned[2]>=0)deploy=eligible;
                        else for(const auto& e:p->events)if(e.code=="PAYLOAD_APOGEE"&&e.time>=eligible){deploy=e.time;break;}
                    }
                }else{
                    if(orthometric_height(kin(payload_initial,dst.separation).llh,pf->height_datum)<=c.payload_parachute_open_altitude_m)deploy=dst.separation;
                    else {auto probe=payload_phase(rhs<Flight,13>(pf),payload_initial,dst.separation,p->end_time,{ground(c,"_INTERNAL_PAYLOAD_ALTITUDE_GROUND"),altitude("PAYLOAD_PARACHUTE_ALTITUDE_INTERNAL",c.payload_parachute_open_altitude_m,pf->height_datum)},"payload_altitude_probe","payload_parachute",.91,.02,false,false,engine->boundaries);
                        if(has(*probe,"PAYLOAD_PARACHUTE_ALTITUDE_INTERNAL")&&!has(*probe,"_INTERNAL_PAYLOAD_ALTITUDE_GROUND"))deploy=probe->end_time;}
                }
                double nominal=std::isfinite(deploy)?deploy:forced_deploy;if(std::isfinite(forced_deploy))deploy=std::max(dst.separation,forced_deploy);else if(std::isfinite(deploy))deploy=std::max(dst.separation,deploy+c.payload_parachute_timing_offset_s);
                deploy=snap(deploy);
                bool triggered=std::isfinite(deploy)&&deploy<c.end_time_s-simultaneous_time_s&&(deploy<p->end_time-simultaneous_time_s||!has(*p,"PAYLOAD_HARD_GROUND_INTERNAL"));
                dst.diagnostics["payload_parachute_summary"]=Data::Object{{"mode",c.payload_parachute_mode},{"triggered",triggered},{"reason",triggered?"trigger_reached":"ground_or_end_before_trigger"}};
                if(triggered){
                    auto z=flown_at(deploy);RunConfig child=c;child.flight=child.detached_flight=pf;child.recovery=c.payload_recovery;
                    child.parachute_cds_m2=c.payload_parachute_cds_m2;child.parachute_inflation_time_s=c.payload_parachute_inflation_time_s;
                    child.second_parachute_enabled=c.payload_second_parachute_enabled;child.second_parachute_cds_m2=c.payload_second_parachute_cds_m2;child.second_parachute_inflation_time_s=c.payload_second_parachute_inflation_time_s;
                    if(child.recovery.enabled){
                        const auto start=body_recovery(child,deploy,infinity,infinity)->initial(fixed<13>(z),deploy);z.assign(start.begin(),start.end());
                        const auto point=kin(State(z.begin()+13,z.end()),deploy);if(point.llh[2]<=c.surface->resolved_height(point.llh[0],point.llh[1]))throw NumericalError("#LOC_Recovery_Error_InitialGround");}
                    auto descend=[&](double second,std::vector<Event> guards,const char* name,double base,double span){
                        State boundaries=engine->boundaries;for(double b:{deploy,deploy+c.payload_parachute_inflation_time_s,second,second+c.payload_second_parachute_inflation_time_s})if(std::isfinite(b))boundaries.push_back(b);
                        return payload_phase(child.recovery.enabled?rhs<Recovery,19>(body_recovery(child,deploy,second,infinity)):rhs<RigidCanopy,13>(body_rigid_canopy(child,deploy,second,infinity)),
                            z,deploy,c.end_time_s,std::move(guards),name,"payload_soft",base,span,false,false,std::move(boundaries));};
                    double second=infinity;
                    if(child.second_parachute_enabled){
                        if(c.payload_second_parachute_mode=="timer")second=deploy+c.payload_second_parachute_timer_after_first_s;
                        else if(below_altitude(z,deploy,c.payload_second_parachute_open_altitude_m))second=deploy;
                        else{auto probe=descend(infinity,{altitude("PAYLOAD_PARACHUTE_2_ALTITUDE_INTERNAL",c.payload_second_parachute_open_altitude_m,pf->height_datum),ground(c,"PAYLOAD_SOFT_GROUND_INTERNAL")},"payload_parachute_second_probe",.93,.01);
                            if(has(*probe,"PAYLOAD_PARACHUTE_2_ALTITUDE_INTERNAL")&&!has(*probe,"PAYLOAD_SOFT_GROUND_INTERNAL")){const auto k=kin(probe->end_state,probe->end_time);if(k.llh[2]-c.surface->resolved_height(k.llh[0],k.llh[1])>ground_value_tolerance_m)second=probe->end_time;}}
                        if(std::isfinite(second))second=snap(std::max(deploy,second+c.payload_second_parachute_deployment_timing_offset_s));
                    }
                    auto soft=descend(second,{ground(c,"PAYLOAD_SOFT_GROUND_INTERNAL")},"payload_parachute_rigid",.94,.04);
                    dst.evaluation->payload_deployment=deploy;dst.payload_soft.push_back(soft);payload_end=std::max(payload_end,soft->end_time);append(dst,"PAYLOAD_PARACHUTE_DEPLOY",deploy,"payload_hard",{{"nominal_time_s",nominal},{"timing_offset_s",c.payload_parachute_timing_offset_s}});
                    if(double open=snap(deploy+c.payload_parachute_inflation_time_s);open<=soft->end_time+1e-12)append(dst,"PAYLOAD_PARACHUTE_FULL_OPEN",open,"payload_soft");
                    if(second<soft->end_time-simultaneous_time_s){append(dst,"PAYLOAD_PARACHUTE_2_DEPLOY",second,"payload_soft",{{"mode",c.payload_second_parachute_mode},{"cds_m2",c.payload_second_parachute_cds_m2}});
                        if(double open=snap(second+c.payload_second_parachute_inflation_time_s);open<=soft->end_time+1e-12)append(dst,"PAYLOAD_PARACHUTE_2_FULL_OPEN",open,"payload_soft");}
                    if(has(*soft,"PAYLOAD_SOFT_GROUND_INTERNAL")){double vs=std::abs(kin(soft->end_state,soft->end_time).velocity_ned[2]);append(dst,"PAYLOAD_SOFT_LANDING",soft->end_time,"payload_soft",{{"vertical_speed_m_s",vs}});dst.diagnostics["payload_soft_landing_vertical_speed_m_s"]=vs;}
                    if(has(*soft,"_INTERNAL_CANOPY_GROUND")&&!has(*soft,"PAYLOAD_SOFT_GROUND_INTERNAL"))append(dst,"PAYLOAD_CANOPY_GROUND_CONTACT",soft->end_time,"payload_soft");
                }
            }
        }
            return payload_end;
        };
        r.evaluation->deployment=r.deployment;
        double ignition=snap(r.separation+c.payload_ignition_delay_s);
        double forced_payload_deploy=infinity;
        double lift=0;for(const auto& e:r.events)if(e.code=="LIFTOFF")lift=e.time;
        if(c.payload_controller){
            if(std::isfinite(r.separation))c.payload_controller->applied(3,r.separation);
            c.payload_controller->start(attached_payload_query,lift,clear->end_time);
            const bool ignition_sil=c.payload_ignition_sil,chute_sil=c.payload_parachute_enabled&&c.payload_parachute_mode=="sil";
            if(payload_motion){if(ignition_sil)ignition=infinity;}
            else if((ignition_sil||chute_sil)&&std::isfinite(r.separation)){
                // The payload program observes the payload trajectory as it would fly without its pending commands. Each command
                // (ignition, parachute) re-plans the trajectory from that instant; the program then continues on the new one.
                if(ignition_sil)ignition=infinity;double chute=infinity,uncommanded_deploy=infinity;
                for(int pass=0;pass<2;++pass){
                    unsigned mask=(ignition_sil&&!std::isfinite(ignition)?8u:0u)|(chute_sil&&!std::isfinite(chute)?1u:0u);if(!mask)break;
                    Core probe;probe.separation=r.separation;probe.evaluation->origin=r.evaluation->origin;probe.evaluation->height_datum=r.evaluation->height_datum;probe.evaluation->ground_height=r.evaluation->ground_height;probe.evaluation->cancel=c.cancel;
                    build_payload(probe,ignition,true,chute);if(pass==0)uncommanded_deploy=probe.evaluation->payload_deployment;
                    double until=probe.payload_soft.empty()?probe.payload_hard.back()->end_time:probe.payload_soft.back()->end_time;
                    auto query=[&](double t){return t<r.separation?attached_payload_query(t):probe.evaluation->evaluate(std::isfinite(probe.evaluation->payload_deployment)?"payload_soft":"payload_hard",t,0,sensor_mask);};
                    double command=c.payload_controller->advance(query,until,-int(mask));
                    bool ground=probe.payload_soft.empty()?has(*probe.payload_hard.back(),"PAYLOAD_HARD_GROUND_INTERNAL"):probe.payload_soft.back()->termination=="event";
                    if(!std::isfinite(command)||(ground&&command>=until-simultaneous_time_s)||command>=c.end_time_s-simultaneous_time_s)break;
                    if((mask&8u)&&c.payload_controller->pending(4)<=command+1e-10)ignition=snap(c.payload_controller->pending(4));
                    if((mask&1u)&&c.payload_controller->pending(1)<=command+1e-10)chute=snap(std::max(r.separation,c.payload_controller->pending(1)));
                }
                if(chute_sil)forced_payload_deploy=chute;
                else if(uncommanded_deploy<ignition-simultaneous_time_s)forced_payload_deploy=uncommanded_deploy;
            }
        }
        payload_end=build_payload(r,ignition,false,forced_payload_deploy);
        if(c.payload_controller){
            for(const auto& e:r.events){if(e.code=="PAYLOAD_IGNITION")c.payload_controller->applied(4,e.time);if(e.code=="PAYLOAD_PARACHUTE_DEPLOY")c.payload_controller->applied(1,e.time);}
            bool separated=!r.payload_hard.empty();double until=separated?(r.payload_soft.empty()?r.payload_hard.back()->end_time:r.payload_soft.back()->end_time):body_end;
            auto query=[&](double t){return !separated||t<r.separation?attached_payload_query(t):r.evaluation->evaluate(std::isfinite(r.evaluation->payload_deployment)?"payload_soft":"payload_hard",t,0,sensor_mask);};
            c.payload_controller->advance(query,until,0);
        }
        append(r,"SIMULATION_END",std::max({body_end,hard_end,payload_end}));r.status="SUCCESS";if(c.progress)c.progress(1.);return finish();
    } catch(const SeparationCommand&) {throw;
    } catch(const Cancelled&) {
        double end=!r.hard.empty()?r.hard.back()->end_time:!r.flight.empty()?r.flight.back()->end_time:0.;append(r,"SIMULATION_ABORTED",end);append(r,"SIMULATION_END",end);r.status="ABORTED";r.termination="cancelled";return finish();
    } catch(...){finish_sil();throw;}
}
}
std::shared_ptr<Core> run_flight(const RunConfig& c){
    if(!c.payload_flight||c.payload_separation_mode!="sil")return run_flight_once(c);
    if(!c.controller)throw std::invalid_argument("SIL program is missing");
    RunConfig resolved=c;auto watch=std::make_shared<SeparationWatch>(c.controller);resolved.controller=watch;PhaseMemo memo;
    try{return run_flight_once(resolved,&memo);}catch(const SeparationCommand& command){
        // The command was found where the Hard leg could not take it in stride (after deployment, or behind the
        // step being integrated). Schedule it and run again; every step before it comes from the memo.
        watch->armed=false;resolved.payload_separation_mode="timer";resolved.payload_separation_timer_after_ignition_s=std::max(command.time,command.clear);
        auto result=run_flight_once(resolved,&memo);result->diagnostics["payload_separation_trigger"]="sil_command";return result;
    }
}
}

