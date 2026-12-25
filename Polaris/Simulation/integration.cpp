#include "integration.hpp"
// DOP853 coefficients from SciPy 1.13.1 (BSD-3-Clause); see NOTICE.md.
namespace polaris::dop853 {
constexpr double C[16]={0,0.05260015195876773,0.078900227938151601,0.1183503419072274,0.28164965809277259,0.33333333333333331,0.25,0.30769230769230771,0.6512820512820513,0.59999999999999998,0.8571428571428571,1,1,0.10000000000000001,0.20000000000000001,0.77777777777777779};
constexpr double A[16][16]={{0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},{0.05260015195876773,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0},{0.0197250569845379,0.059175170953613701,0,0,0,0,0,0,0,0,0,0,0,0,0,0},{0.029587585476806851,0,0.088762756430420545,0,0,0,0,0,0,0,0,0,0,0,0,0},{0.24136513415926669,0,-0.88454947932828609,0.92483400326179199,0,0,0,0,0,0,0,0,0,0,0,0},{0.037037037037037035,0,0,0.17082860872947386,0.12546768756682242,0,0,0,0,0,0,0,0,0,0,0},{0.037109375,0,0,0.17025221101954405,0.060216538980455959,-0.017578125,0,0,0,0,0,0,0,0,0,0},{0.037092000118504789,0,0,0.17038392571223998,0.10726203044637328,-0.015319437748624402,0.0082737891638140233,0,0,0,0,0,0,0,0,0},{0.62411095871607569,0,0,-3.3608926294469414,-0.86821934684172597,27.59209969944671,20.154067550477894,-43.489884181069961,0,0,0,0,0,0,0,0},{0.47766253643826434,0,0,-2.4881146199716677,-0.59029082683684297,21.230051448181193,15.279233632882423,-33.288210968984863,-0.020331201708508627,0,0,0,0,0,0,0},{-0.9371424300859873,0,0,5.1863724288440638,1.0914373489967295,-8.1497870107469268,-18.520065659996959,22.739487099350505,2.4936055526796523,-3.0467644718982196,0,0,0,0,0,0},{2.273310147516538,0,0,-10.534495466737249,-2.0008720582248625,-17.958931863118799,27.94888452941996,-2.8589982771350235,-8.8728569335306293,12.360567175794303,0.64339274601576357,0,0,0,0,0},{0.054293734116568765,0,0,0,0,4.4503128927524092,1.8915178993145003,-5.8012039600105849,0.3111643669578199,-0.15216094966251609,0.20136540080403034,0.044710615727772587,0,0,0,0},{0.056167502283047954,0,0,0,0,0,0.25350021021662483,-0.2462390374708025,-0.12419142326381637,0.15329179827876568,0.0082010522956346907,0.0075678976605456994,-0.0082979999999999998,0,0,0},{0.031834648163502142,0,0,0,0,0.028300909672366776,0.053541988307438566,-0.054923748571390991,0,0,-0.00010834732869724932,0.00038257109083565839,-0.00034046500868740456,0.1413124436746325,0,0},{-0.42889630158379194,0,0,0,0,-4.697621415361164,7.6834211960625991,4.0689898183971103,0.35672718745528109,0,0,0,-0.0013990241651590145,2.9475147891527724,-9.1509584721798696,0}};
constexpr double B[12]={0.054293734116568765,0,0,0,0,4.4503128927524092,1.8915178993145003,-5.8012039600105849,0.3111643669578199,-0.15216094966251609,0.20136540080403034,0.044710615727772587};
constexpr double E3[13]={-0.18980075407240762,0,0,0,0,4.4503128927524092,1.8915178993145003,-5.8012039600105849,-0.42268232132379191,-0.15216094966251609,0.20136540080403034,0.022651792198360821,0};
constexpr double E5[13]={0.01312004499419488,0,0,0,0,-1.2251564463762044,-0.4957589496572502,1.6643771824549864,-0.35032884874997366,0.33417911871301748,0.08192320648511571,-0.022355307863886294,0};
constexpr double D[4][16]={{-8.4289382761090135,0,0,0,0,0.56671495351937773,-3.0689499459498917,2.3846676565120699,2.1170345824450281,-0.87139158377797299,2.2404374302607883,0.63157877876946877,-0.088990336451333307,18.148505520854727,-9.194632392478356,-4.4360363875948936},{10.427508642579134,0,0,0,0,242.28349177525817,165.20045171727028,-374.5467547226902,-22.113666853125306,7.7334326684722638,-30.674084731089398,-9.3321305264302286,15.697238121770845,-31.139403219565178,-9.3529243588444793,35.816841486394082},{19.985053242002433,0,0,0,0,-387.03730874935178,-189.17813819516758,527.80815920542364,-11.573902539959629,6.8812326946963003,-1.0006050966910838,0.77771377980534429,-2.7782057523535082,-60.196695231264123,84.320405506677162,11.992291136182789},{-25.69393346270375,0,0,0,0,-154.18974869023643,-231.5293791760455,357.63911791061412,93.405324183624316,-37.458323136451632,104.0996495089623,29.840293426660502,-43.533456590011141,96.324553959188279,-39.177261675615441,-149.72683625798564}};
}

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <chrono>

namespace polaris {
namespace {
void finite(const State& y) {
    for(double v:y)if(!detail::finite(v))throw NumericalError("non-finite integration state");
}
State post(double t,State y,const Post& fn) {
    size_t n=y.size();if(fn)y=fn(t,y);
    if(y.size()!=n)throw NumericalError("invalid accepted state shape");finite(y);return y;
}
// Classical RK4 step from y into out (out must not be y); w holds the four stage derivatives and the stage state.
template<class F> void rk4(const F& f,double t,const State& y,double h,std::array<State,5>& w,State& out) {
    auto& k1=w[0];auto& k2=w[1];auto& k3=w[2];auto& k4=w[3];auto& z=w[4];
    f(t,y,k1);z=y;
    for(size_t i=0;i<y.size();++i)z[i]=y[i]+h*k1[i]/2;
    f(t+h/2,z,k2);for(size_t i=0;i<y.size();++i)z[i]=y[i]+h*k2[i]/2;
    f(t+h/2,z,k3);for(size_t i=0;i<y.size();++i)z[i]=y[i]+h*k3[i];
    f(t+h,z,k4);out.resize(y.size());for(size_t i=0;i<y.size();++i)out[i]=y[i]+h*(k1[i]+2*k2[i]+2*k3[i]+k4[i])/6;
    finite(out);
}
bool crossed(double a,double b,int d,bool fixed,double tolerance) {
    if(fixed&&std::abs(a)<=tolerance)return false;
    bool up=a<=0&&b>=0,down=a>=0&&b<=0;
    return d>0?up:d<0?down:up||down;
}
bool earlier(const Trigger& a,const Trigger& b) {
    if(a.time!=b.time)return a.time<b.time;
    if(a.priority!=b.priority)return a.priority<b.priority;return a.code<b.code;
}
struct EventEvaluationError:NumericalError{
    bool nonfinite;
    EventEvaluationError(const Event& e,double t,const std::string& message,bool invalid=false)
        :NumericalError("event "+e.code+" at t="+std::to_string(t)+": "+message),nonfinite(invalid){
        diagnostics={{"event",e.code},{"time_s",t},{"reason",invalid?"nonfinite_event_value":"event_evaluation_failed"},{"error",message}};
    }
};
double event_value(const Event& event,double t,const State& state) {
    if(event.kind==EventKind::ScheduledTime)return t-event.scheduled_time;
    double value;
    for(;;) {
        try {value=event.value(t,state);break;}
        catch(const InputNeeded& request) {request.provide();}
        catch(const Cancelled&){throw;}
        catch(const std::exception& error){throw EventEvaluationError(event,t,error.what());}
    }
    if(!std::isfinite(value))throw EventEvaluationError(event,t,"returned a non-finite value",true);return value;
}
double rms(const State& v) {double sum=0;for(double x:v)sum+=x*x;return std::sqrt(sum/v.size());}
double error_scale(const IntegrationOptions& o,size_t i,double value){return o.atol[i]+value*o.rtol;}
template<class F> double initial_step(const F& rhs,double t,const State& y,const State& f,const IntegrationOptions& o,double interval) {
    State a(y.size()),b(y.size()),scale(y.size()),origin;
    if(o.scale_origin){origin=o.scale_origin(t);if(origin.size()!=y.size())throw std::invalid_argument("invalid error scale origin shape");}
    // The state norm d0 is measured from the same origin as the scale; the derivative norm d1 is not shifted.
    for(size_t i=0;i<y.size();++i) {double offset=origin.empty()?y[i]:y[i]-origin[i];scale[i]=error_scale(o,i,std::abs(offset));a[i]=offset/scale[i];b[i]=f[i]/scale[i];}
    double d0=rms(a),d1=rms(b),h0=d0<1e-5||d1<1e-5?1e-6:.01*d0/d1;
    h0=std::min({h0,o.max_step,interval});
    for(size_t i=0;i<y.size();++i)a[i]=y[i]+h0*f[i];State f1;rhs(t+h0,a,f1);
    for(size_t i=0;i<y.size();++i)b[i]=(f1[i]-f[i])/scale[i];double d2=rms(b)/h0;
    double h1=d1<=1e-15&&d2<=1e-15?std::max(1e-6,h0*1e-3):std::pow(.01/std::max(d1,d2),1./8);
    return std::min(100*h0,h1);
}
}
namespace {
double grid_slack(double x){return 1e-9+1e-12*std::abs(x);}
}
double grid_ceil(double t,double grid){if(!std::isfinite(t)||!(grid>0))return t;double x=t/grid;return std::ceil(x-grid_slack(x))*grid;}
Data::Object EventStatistics::data() const {Data::Object out={{"evaluations",evaluations},{"scheduled_events",scheduled},{"event_groups",groups},
    {"accepted_steps",accepted_steps},{"rejected_steps",rejected_steps},{"min_step_s",accepted_steps?Data(min_step):Data()},{"max_step_s",accepted_steps?Data(max_step):Data()},
    {"error_limited_steps",error_limited_steps},{"grid_s",grid},{"event_grid_s",fine},{"refined_cells",refined_cells},{"refinement_evaluations",refinement_evaluations}};
    if(!group_limiting.empty()){Data::Array rows;for(size_t g=0;g<group_limiting.size();++g)rows.emplace_back(Data::Object{{"largest_ratio_steps",group_largest[g]},{"largest_ratio_error_limited_steps",group_limiting[g]},{"max_error_ratio",group_ratio[g]},{"max_local_error",group_local[g]}});
        out["error_groups"]=std::move(rows);}
    return out;}

State normalized_state(double,const State& state) {
    if(state.size()!=13)throw std::invalid_argument("quaternion state must have 13 elements");
    State y=state;double n=0;for(size_t i=9;i<13;++i)n+=y[i]*y[i];n=std::sqrt(n);
    if(!std::isfinite(n)||n<=std::numeric_limits<double>::epsilon())throw NumericalError("invalid quaternion norm");
    for(size_t i=9;i<13;++i)y[i]/=n;return y;
}
State DensePiece::at(double t) const {
    if(rk4){std::array<State,5> work;State y;polaris::rk4(rk4,start,initial,t-start,work,y);return y;}
    double x=(t-start)/(end-start);const size_t n=initial.size(),rows=n?coefficients.size()/n:0;State y(n,0);
    for(size_t j=0;j<rows;++j) {
        const double* f=coefficients.data()+(rows-1-j)*n;
        for(size_t i=0;i<n;++i)y[i]=(y[i]+f[i])*(j%2==0?x:1-x);
    }
    for(size_t i=0;i<y.size();++i)y[i]+=initial[i];return y;
}
State Segment::at(double t,int side) const {
    if(times.empty()||!std::isfinite(t)||t<times.front()-1e-12||t>end_time+1e-12)throw std::invalid_argument("state query outside integration segment");
    t=std::clamp(t,times.front(),end_time);
    for(const auto& reset:resets)if(t==reset.time)return side<0?reset.before:reset.after;
    if(std::abs(t-end_time)<=1e-15)return end_state;
    // Same piece as a backward scan from the end (the latest piece containing t), found by binary search: pieces are
    // chronological, so later pieces start after t and earlier ones stop no later than the first one rejected here.
    auto candidate=std::upper_bound(pieces.begin(),pieces.end(),t,[](double time,const DensePiece& piece){return time<piece.start-1e-12;});
    for(auto i=std::make_reverse_iterator(candidate);i!=pieces.rend();++i){if(t<=i->stop()+1e-12)return polaris::post(t,i->at(t),post);if(i+1==pieces.rend()||(i+1)->stop()<=i->stop())break;}
    return states.front();
}
const std::map<std::string,int>& event_priorities() {
    static const std::map<std::string,int> p={{"SIMULATION_START",0},{"IGNITION",10},{"THRUST_START",20},{"LIFTOFF",30},
        {"UPPER_LUG_CLEAR",35},{"LAUNCH_CLEAR",40},{"BURNOUT",50},{"PROPELLANT_DEPLETION",55},{"APOGEE",60},
        {"PAYLOAD_SEPARATION",70},{"PAYLOAD_IGNITION",75},{"PAYLOAD_BURNOUT",51},{"PAYLOAD_APOGEE",61},{"PAYLOAD_SOFT_APOGEE",62},{"PARACHUTE_1_DEPLOY",80},{"PARACHUTE_2_DEPLOY",90},{"PAYLOAD_PARACHUTE_DEPLOY",100},{"PAYLOAD_PARACHUTE_2_DEPLOY",105},
        {"PARACHUTE_1_FULL_OPEN",110},{"PARACHUTE_2_FULL_OPEN",120},{"PAYLOAD_PARACHUTE_FULL_OPEN",130},{"PAYLOAD_PARACHUTE_2_FULL_OPEN",135},{"HARD_LANDING",200},
        {"PAYLOAD_HARD_LANDING",210},{"SOFT_LANDING",220},{"PAYLOAD_SOFT_LANDING",230},{"SIMULATION_END_TIME_REACHED",900},
        {"SIMULATION_END",910},{"SIMULATION_ABORTED",920}};
    return p;
}
int event_priority(const std::string& code) {const auto& p=event_priorities();auto i=p.find(code);return i==p.end()?999:i->second;}
void require_progress(const Segment& segment,double start) {
    if(segment.end_time>start)return;
    for(auto& e:segment.events)if(e.code=="BURNOUT"||e.code=="_INTERNAL_PAYLOAD_TIMER_SEPARATION")
        throw NumericalError("event repeated without advancing time");
}
namespace {
// One loop serves both entry points. With `source` the steps are not computed: each one is taken, in order, from a
// segment integrated earlier for the same start state, window and boundaries, and everything else (event detection,
// selection, statistics, output sampling) runs exactly as in a fresh integration. An event never changes the steps
// before it, so the result is the one a fresh integration with these events returns. nullptr when the stored steps do
// not cover the request (different boundaries, or the flight continues past them).
//
// Time grid (spec 1.312). The window is divided into cells at the multiples of the step grid; known boundaries
// (breakpoints, scheduled times) are raised to the event grid and also end cells. A cell may hold several steps when the
// error control shortens them, but events are only looked at where a cell ends: a sign-change event fires at the end of
// the cell in which its sign changed (with that end state), a scheduled time at its own cell end. With an event grid
// finer than the step grid, the cell is resolved on the event grid from the dense output: the first event-grid point
// after the sign change is the event, and a cell without a sign change is cleared by the event's rate bound or split
// at event-grid points until it is.
std::shared_ptr<Segment> advance(Rhs rhs,State y,double start,double end,bool fixed,const IntegrationOptions& request,const Segment* source) {
    if(y.empty()||!std::isfinite(start)||!std::isfinite(end)||end<=start||std::isnan(request.max_step)||request.max_step<=0)
        throw std::invalid_argument("invalid integration request");
    finite(y);IntegrationOptions o=request;
    if(!fixed) {
        if(o.atol.empty())o.atol.assign(y.size(),1e-10);
        if(o.atol.size()==1)o.atol.assign(y.size(),o.atol.front());
        if(o.atol.size()!=y.size()||!std::isfinite(o.rtol)||o.rtol<=0)throw std::invalid_argument("invalid integration tolerances");
        for(double a:o.atol)if(!std::isfinite(a)||a<=0)throw std::invalid_argument("invalid absolute tolerance");
    }
    if(o.output_step<0||!std::isfinite(o.output_step))throw std::invalid_argument("invalid output step");
    if(!std::isfinite(o.value_tolerance)||o.value_tolerance<=0)throw std::invalid_argument("invalid event tolerance");
    if(std::isnan(o.grid)||o.grid<0||std::isnan(o.fine)||o.fine<0)throw std::invalid_argument("invalid time grid");
    const double grid=o.grid>0?o.grid:o.max_step,fine=std::min(grid,o.fine>0?o.fine:grid);const bool refine=fine<grid*(1-1e-9);
    EventStatistics stats;stats.grid=grid;stats.fine=fine;
    // Budgets scale with the window: 64 evaluations per cell, and for fixed steps shorter than the cell (launcher at the minimum
    // time step) 8 per fine step (4 per RK4 step, the rest for the cell ends and the known boundaries). Every event is evaluated
    // at least once per cell or fine step.
    {double cells=std::ceil((end-start)/grid),evaluations=64*cells;if(fixed&&o.max_step<grid)evaluations=std::max(evaluations,8*std::ceil((end-start)/o.max_step));
     if(std::isfinite(cells)){o.max_evaluations=std::max(o.max_evaluations,size_t(std::min(evaluations,1e12)));o.max_samples=std::max(o.max_samples,size_t(std::min(2*cells+16,1e12)));
        o.max_event_evaluations=std::max(o.max_event_evaluations,size_t(std::min(evaluations*double(o.events.size()),1e12)));}}
    for(const auto& e:o.events){
        if(!std::isfinite(e.coincidence_tolerance)||e.coincidence_tolerance<0)throw std::invalid_argument("invalid coincidence tolerance");
        if(e.direction<-1||e.direction>1||!std::isfinite(e.value_tolerance)||(e.value_tolerance!=-1&&e.value_tolerance<=0))throw std::invalid_argument("invalid event contract: "+e.code);
        if(e.kind==EventKind::ScheduledTime){if(!std::isfinite(e.scheduled_time))throw std::invalid_argument("non-finite scheduled time");}
        else if(!e.value)throw std::invalid_argument("missing event function");
    }
    auto value=[&](const Event& e,double t,const State& y){if(++stats.evaluations>o.max_event_evaluations)throw NumericalError("calculation limit reached; check the time steps, inertia, thrust, aerodynamic coefficients and descent inputs");return event_value(e,t,y);};
    auto tolerance=[&](const Event& e){return e.value_tolerance<0?o.value_tolerance:e.value_tolerance;};
    auto out=std::make_shared<Segment>();out->post=o.post;y=post(start,y,o.post);out->times={start};out->states={y};
    // One shared copy of the right-hand sides: the per-step closure then fits std::function's inline storage.
    using Functions=std::pair<Rhs,LimitRhs>;
    auto functions=std::make_shared<const Functions>(rhs,o.limit_rhs);
    auto piece_function=[functions](double begin,double stop)->Rhs {
        double evaluated_end=begin+(stop-begin);
        return [functions,begin,stop,evaluated_end](double time,const State& state,State& derivative) {
            int side=time==evaluated_end?-1:time==begin?1:0;
            double exact_time=side<0?stop:time;
            if(functions->second&&side)functions->second(exact_time,state,side,derivative);else functions->first(exact_time,state,derivative);
        };
    };
    Rhs active_rhs=rhs;
    size_t count=0;auto f=[&](double t,const State& s,State& v) {
        if(++count>o.max_evaluations)throw NumericalError("calculation limit reached; check the time steps, inertia, thrust, aerodynamic coefficients and descent inputs","#LOC_Error_SimulationBudget",{double(o.max_evaluations),double(stats.accepted_steps),std::ceil((t-start)/grid)});
        if(o.cancel&&o.cancel())throw Cancelled();active_rhs(t,s,v);
        if(v.size()!=y.size())throw NumericalError("derivative returned an invalid shape");finite(v);
    };
    // Event-grid points are k*fine; a step-grid point is the first event-grid point at or after it.
    auto canonical=[&](double t){return grid_ceil(t,fine);};
    auto cell_after=[&](double t){double m=std::ceil(t/grid),s=canonical(m*grid);while(!(s>t)){m+=1;s=canonical(m*grid);}return s;};
    auto on_cell=[&](double b){double x=b/grid,m=std::round(x);return std::abs(x-m)<=grid_slack(x)&&canonical(m*grid)==b;};
    std::vector<double> boundaries;
    auto add_boundary=[&](double t){if(!std::isfinite(t))throw std::invalid_argument("non-finite breakpoint");t=canonical(t);if(t>start&&t<end&&!on_cell(t))boundaries.push_back(t);};
    for(double t:o.breakpoints)add_boundary(t);
    for(const auto& e:o.events)if(e.kind==EventKind::ScheduledTime)add_boundary(e.scheduled_time);
    boundaries.push_back(end);std::sort(boundaries.begin(),boundaries.end());boundaries.erase(std::unique(boundaries.begin(),boundaries.end()),boundaries.end());
    if(source&&boundaries!=source->boundaries)return nullptr;
    out->boundaries=boundaries;size_t replayed=0;
    auto next_stop=[&](double t){double s=std::min(end,cell_after(t));auto b=std::upper_bound(boundaries.begin(),boundaries.end(),t);if(b!=boundaries.end()&&*b<s)s=*b;return s;};
    auto known_boundary=[&](double t){return t<end&&std::binary_search(boundaries.begin(),boundaries.end(),t);};
    double t=start,h=fixed?o.max_step:0;State current_f;
    active_rhs=piece_function(t,next_stop(t));
    if(!fixed&&!source) {f(t,y,current_f);h=initial_step(f,t,y,current_f,o,next_stop(t)-t);}
    // Event values at the last cell end (the check point), from which the next cell is judged.
    std::vector<double> values;for(auto& e:o.events)values.push_back(value(e,t,y));
    double check_time=t;State check_state=y;size_t cell_begin=0;
    State last_event(o.events.size(),-std::numeric_limits<double>::infinity());
    std::vector<bool> latched(o.events.size(),false);
    auto emit=[&](Trigger event){
        auto index=event.event_index;if(event.time==last_event[index])return;
        if(out->events.size()>=o.max_events)throw NumericalError("calculation limit reached; check the time steps, inertia, thrust, aerodynamic coefficients and descent inputs");
        last_event[index]=event.time;latched[index]=true;out->events.push_back(std::move(event));
    };
    std::vector<size_t> event_order(o.events.size());for(size_t i=0;i<event_order.size();++i)event_order[i]=i;
    std::stable_sort(event_order.begin(),event_order.end(),[&](size_t a,size_t b){
        bool aa=o.events[a].terminal,bb=o.events[b].terminal;
        return aa!=bb?aa>bb:o.events[a].priority<o.events[b].priority;});
    std::vector<State> k;if(!fixed)k.assign(16,State(y.size()));
    // sum[i] = coefficient[0]*k[0][i] + coefficient[1]*k[1][i] + ... added in this order for every i, as a per-component
    // loop over the stages would; running over i inside lets the additions of different components proceed together.
    State sum(y.size()),sum3(y.size());
    auto combine_into=[&](State& out,const double* coefficient,size_t count){std::fill(out.begin(),out.end(),0.);const size_t n=out.size();double* s=out.data();
        for(size_t j=0;j<count;++j){const double a=coefficient[j];const double* kj=k[j].data();for(size_t i=0;i<n;++i)s[i]+=a*kj[i];}};
    auto combine=[&](const double* coefficient,size_t count){combine_into(sum,coefficient,count);};
    // Error groups: one group of all components unless the caller assigns them.
    std::vector<size_t> group_sizes(1,y.size());
    if(!o.error_groups.empty()){
        if(o.error_groups.size()!=y.size())throw std::invalid_argument("invalid error group shape");
        group_sizes.assign(*std::max_element(o.error_groups.begin(),o.error_groups.end())+1,0);for(size_t g:o.error_groups)++group_sizes[g];
        for(size_t n:group_sizes)if(!n)throw std::invalid_argument("empty error group");}
    State e5(group_sizes.size()),e3(group_sizes.size()),raw5(group_sizes.size()),raw3(group_sizes.size()),ratio(group_sizes.size());size_t limiting=0;
    // Step buffers reused across steps; spare holds merged-away fixed pieces whose state buffers new pieces take over.
    State stage_state,next,accepted;std::array<State,5> rk4_work;std::vector<DensePiece> spare;
    if(o.follow)o.follow(t,t,[&](double){return y;}); // what the program did before this segment
    while(t<end-1e-15) {
        if(o.cancel&&o.cancel())throw Cancelled();
        double stop=next_stop(t),target=stop;
        // Fixed (RK4) steps shorter than the cell end on event-grid points, so each fine step ends where events are judged.
        if(fixed&&o.max_step<grid*(1-1e-9)){double point=canonical(t+o.max_step*(1-1e-7));if(point<target)target=point;}
        if(o.next_change)target=std::min(target,o.next_change(t));
        // A step that would fall short of its target by rounding only (max_step == grid, h close to the remainder) ends on it.
        double room=std::min(target,end)-t,dt=source?0.:std::min(h,o.max_step);if(!source&&dt>=room*(1-1e-7))dt=room;
        if(!source&&(dt<=0||t+dt<=t))throw NumericalError("integration time cannot advance");
        Rhs piece_rhs=piece_function(t,stop);
        active_rhs=piece_rhs;
        DensePiece piece;
        if(!spare.empty()){piece.initial=std::move(spare.back().initial);piece.final=std::move(spare.back().final);spare.pop_back();}
        piece.start=t;piece.initial=y;piece.end=t+dt;
        if(source) {
            if(replayed==source->pieces.size())return nullptr;
            piece=source->pieces[replayed++];
            if(piece.start!=t||piece.initial!=y||piece.rk4||piece.final.empty()||piece.end>stop||std::isfinite(piece.valid_end))return nullptr;
            next=piece.final;dt=piece.step;count=piece.evaluations;stats.rejected_steps=piece.rejected;
        }
        else if(fixed) {rk4(f,t,y,dt,rk4_work,next);piece.rk4=piece_rhs;}
        else {
            // The error control sets this step only when its proposal is shorter than every other limit, or after a rejection.
            k[0]=current_f;bool rejected=false,proposed=h<std::min({o.max_step,stop-t,end-t});double error=0;
            State origin,origin_next;
            if(o.scale_origin){origin=o.scale_origin(t);if(origin.size()!=y.size())throw std::invalid_argument("invalid error scale origin shape");}
            for(;;) {
                double minstep=10*std::abs(std::nextafter(t,std::numeric_limits<double>::infinity())-t);
                // A representable remainder to a prescribed boundary is still integrated,
                // even when shorter than the adaptive 10-ULP heuristic. Never skip it.
                if(dt<minstep&&dt!=stop-t)throw NumericalError("required step is below floating-point spacing at "+std::to_string(t)+" toward "+std::to_string(stop),
                    "#LOC_Error_SimulationIntegration",{t,stop,dt,minstep,double(count)});
                for(size_t stage=1;stage<12;++stage) {
                    stage_state=y;combine(dop853::A[stage],stage);for(size_t i=0;i<y.size();++i)stage_state[i]+=dt*sum[i];
                    f(t+dop853::C[stage]*dt,stage_state,k[stage]);
                }
                next=y;combine(dop853::B,12);for(size_t i=0;i<y.size();++i)next[i]+=dt*sum[i];
                f(t+dt,next,k[12]);
                if(o.scale_origin)origin_next=o.scale_origin(t+dt);
                // e5/e3: scaled estimates per group; raw5/raw3: the same sums in state units (diagnostics).
                std::fill(e5.begin(),e5.end(),0.);std::fill(e3.begin(),e3.end(),0.);std::fill(raw5.begin(),raw5.end(),0.);std::fill(raw3.begin(),raw3.end(),0.);
                combine_into(sum,dop853::E5,13);combine_into(sum3,dop853::E3,13);
                for(size_t i=0;i<y.size();++i) {double a=sum[i],b3=sum3[i];
                    size_t g=o.error_groups.empty()?0:o.error_groups[i];raw5[g]+=a*a;raw3[g]+=b3*b3;
                    double scale=error_scale(o,i,origin.empty()?std::max(std::abs(y[i]),std::abs(next[i])):std::max(std::abs(y[i]-origin[i]),std::abs(next[i]-origin_next[i])));a/=scale;b3/=scale;e5[g]+=a*a;e3[g]+=b3*b3;}
                error=0;limiting=0;double all5=0,all3=0;
                for(size_t g=0;g<group_sizes.size();++g){all5+=e5[g];all3+=e3[g];ratio[g]=e5[g]==0&&e3[g]==0?0:std::abs(dt)*e5[g]/std::sqrt((e5[g]+.01*e3[g])*group_sizes[g]);if(ratio[g]>error){error=ratio[g];limiting=g;}}
                if(!o.group_control&&group_sizes.size()>1)error=all5==0&&all3==0?0:std::abs(dt)*all5/std::sqrt((all5+.01*all3)*y.size());
                if(error<1)break;dt*=std::max(.2,.9*std::pow(error,-1./8));rejected=true;++stats.rejected_steps;
            }
            piece.error_limited=proposed||rejected;
            if(!o.error_groups.empty()){piece.limiting=limiting;piece.group_errors.resize(2*group_sizes.size());
                for(size_t g=0;g<group_sizes.size();++g){piece.group_errors[2*g]=ratio[g];piece.group_errors[2*g+1]=raw5[g]==0&&raw3[g]==0?0:std::abs(dt)*raw5[g]/std::sqrt(raw5[g]+.01*raw3[g]);}}
            double factor=error==0?10:std::min(10.,.9*std::pow(error,-1./8));if(rejected)factor=std::min(1.,factor);h=dt*factor;
            piece.end=t+dt;
            for(size_t stage=13;stage<16;++stage) {stage_state=y;combine(dop853::A[stage],stage);for(size_t i=0;i<y.size();++i)stage_state[i]+=dt*sum[i];
                f(t+dop853::C[stage]*dt,stage_state,k[stage]);}
            const size_t n=y.size();piece.coefficients.assign(7*n,0.);double* c=piece.coefficients.data();
            for(size_t i=0;i<n;++i) {double delta=next[i]-y[i];c[i]=delta;c[n+i]=dt*k[0][i]-delta;c[2*n+i]=2*delta-dt*(k[12][i]+k[0][i]);}
            for(size_t row=0;row<4;++row) {combine(dop853::D[row],16);for(size_t i=0;i<n;++i)c[(row+3)*n+i]=dt*sum[i];}
            current_f=k[12];
        }
        ++stats.accepted_steps;stats.min_step=std::min(stats.min_step,dt);stats.max_step=std::max(stats.max_step,dt);
        if(piece.error_limited)++stats.error_limited_steps;
        if(!piece.group_errors.empty()){size_t count_groups=piece.group_errors.size()/2;
            if(stats.group_limiting.size()<count_groups){stats.group_limiting.resize(count_groups,0);stats.group_largest.resize(count_groups,0);stats.group_ratio.resize(count_groups,0.);stats.group_local.resize(count_groups,0.);}
            ++stats.group_largest[piece.limiting];if(piece.error_limited)++stats.group_limiting[piece.limiting];
            for(size_t g=0;g<count_groups;++g){stats.group_ratio[g]=std::max(stats.group_ratio[g],piece.group_errors[2*g]);stats.group_local[g]=std::max(stats.group_local[g],piece.group_errors[2*g+1]);}}
        if(piece.end==t+(target-t))piece.end=target;
        piece.left_endpoint=piece.end==stop;
        finite(next);if(!fixed||!o.post)accepted=next;else accepted=post(piece.end,next,o.post);
        double accepted_end=piece.end;const bool cell_end=piece.left_endpoint;bool truncated=false;IntegrationOptions::Cut cut;
        piece.evaluations=count;piece.rejected=stats.rejected_steps;piece.step=dt;piece.final=next;out->pieces.push_back(std::move(piece));
        if(cell_end){
            // Judge the events of the cell [check_time, accepted_end].
            double cell_stop=accepted_end;State end_state=post(cell_stop,accepted,o.post);
            std::map<double,State> state_cache;
            // The cell's pieces are contiguous and in time order: the first one ending at or after `at` holds it. Without a
            // post-step map a piece end is its stored (already checked) state and needs no copy.
            auto cell_state=[&](double at)->const State&{
                if(at==cell_stop)return end_state;if(at==check_time)return check_state;
                auto piece=std::lower_bound(out->pieces.begin()+std::ptrdiff_t(cell_begin),out->pieces.end(),at,[](const DensePiece& p,double value){return p.stop()<value;});
                if(piece==out->pieces.end()||!(at>=piece->start))throw NumericalError("event state outside the cell");
                const auto& p=*piece;if(!o.post&&(at==p.start||at==p.stop()))return at==p.start?p.initial:p.final;
                auto it=state_cache.find(at);if(it!=state_cache.end())return it->second;
                return state_cache.emplace(at,post(at,at==p.start?p.initial:at==p.stop()?p.final:p.at(at),o.post)).first->second;};
            std::vector<Trigger> candidates;std::vector<Trigger>::iterator action;
            auto judge=[&]{
            candidates.clear();const size_t refined_before=stats.refinement_evaluations;
            for(size_t i:event_order) {auto& e=o.events[i];
                double window=cell_stop;
                for(const auto& candidate:candidates){const auto& other=o.events[candidate.event_index];
                    if(!other.terminal)continue;
                    double guard=!e.coincidence_group.empty()&&e.coincidence_group==other.coincidence_group?
                        std::min(e.coincidence_tolerance,other.coincidence_tolerance):0.;
                    window=std::min(window,candidate.time+guard);}
                if(e.kind==EventKind::ScheduledTime){
                    double when=canonical(e.scheduled_time);
                    if(when>=check_time&&when<=window&&when!=last_event[i]){
                        candidates.push_back(Trigger{e.code,when,cell_state(when),0.,e.priority,e.details,i});++stats.scheduled;}
                    values[i]=cell_stop-e.scheduled_time;continue;
                }
                double v=value(e,window,cell_state(window)),limit=tolerance(e);
                if(window==check_time){
                    if(v==0&&!latched[i]&&window!=last_event[i])candidates.push_back(Trigger{e.code,window,check_state,v,e.priority,e.details,i});
                    values[i]=v;continue;
                }
                bool staying=latched[i]&&std::abs(values[i])<=limit;
                if(std::abs(values[i])>limit)latched[i]=false;
                const bool guard=fixed&&!e.include_initial_zero;
                double hit=std::numeric_limits<double>::quiet_NaN();
                if(!staying&&!refine){if(crossed(values[i],v,e.direction,guard,limit))hit=window;}
                else if(!staying){
                    // First event-grid point after the earliest sign change in (check_time, window], from the dense output.
                    auto first_point=[&](double t0,double v0,double t1){
                        double x0=t0/fine,x1=t1/fine,lo=std::floor(x0+grid_slack(x0))+1,hi=std::max(lo,std::ceil(x1-grid_slack(x1)));
                        while(lo<hi){double mid=std::floor((lo+hi)/2),tm=mid*fine;++stats.refinement_evaluations;
                            if(crossed(v0,value(e,tm,cell_state(tm)),e.direction,false,limit))hi=mid;else lo=mid+1;}
                        return std::min(hi*fine,window);};
                    std::function<double(const DensePiece&,double,double,double,double)> examine=[&](const DensePiece& p,double t0,double v0,double t1,double v1)->double{
                        if(crossed(v0,v1,e.direction,guard&&t0==check_time,limit))return first_point(t0,v0,t1);
                        double rate=e.rate_bound?e.rate_bound(p):0.;
                        if(!(rate>0)||std::abs(v0)+std::abs(v1)>rate*(t1-t0))return std::numeric_limits<double>::quiet_NaN();
                        double x0=t0/fine,x1=t1/fine,lo=std::floor(x0+grid_slack(x0))+1,hi=std::ceil(x1-grid_slack(x1))-1;
                        if(lo>hi)return std::numeric_limits<double>::quiet_NaN(); // no event-grid point inside: below the event grid
                        double tm=std::floor((lo+hi)/2)*fine;++stats.refinement_evaluations;double vm=value(e,tm,cell_state(tm));
                        double left=examine(p,t0,v0,tm,vm);return std::isfinite(left)?left:examine(p,tm,vm,t1,v1);};
                    double t0=check_time,v0=values[i];
                    for(size_t j=cell_begin;j<out->pieces.size()&&!std::isfinite(hit)&&t0<window;++j){const auto& p=out->pieces[j];
                        double t1=std::min(p.stop(),window);if(!(t1>t0))continue;double v1=t1==window?v:value(e,t1,cell_state(t1));
                        hit=examine(p,t0,v0,t1,v1);t0=t1;v0=v1;}
                }
                if(std::isfinite(hit)&&hit!=last_event[i]){const auto& at=cell_state(hit);candidates.push_back(Trigger{e.code,hit,at,hit==window?v:value(e,hit,at),e.priority,e.details,i});}
                values[i]=v;}
            if(stats.refinement_evaluations>refined_before)++stats.refined_cells;
            action=candidates.end();
            if(!candidates.empty()) {
                std::sort(candidates.begin(),candidates.end(),earlier);
                action=std::find_if(candidates.begin(),candidates.end(),[&](const Trigger& c){return o.events[c.event_index].terminal;});
                if(action!=candidates.end()){
                    auto first=action;auto& contract=o.events[first->event_index];Data::Array members;
                    for(auto it=candidates.begin();it!=candidates.end();++it){auto& e=o.events[it->event_index];
                        bool exact=it->time==first->time;
                        bool guard=!contract.coincidence_group.empty()&&e.coincidence_group==contract.coincidence_group&&
                            std::abs(it->time-first->time)<=std::min(e.coincidence_tolerance,contract.coincidence_tolerance);
                        if(exact||guard){members.emplace_back(Data::Object{{"code",it->code},{"time_s",it->time},{"state",numbers(it->state)},{"value",it->value},{"priority",it->priority}});
                            if(e.terminal&&(!o.events[action->event_index].terminal||it->priority<action->priority))action=it;}}
                    if(members.size()>1)stats.groups.emplace_back(Data::Object{{"policy",contract.coincidence_group.empty()?"exact_time":"explicit_guard"},
                        {"contract",contract.coincidence_group},{"selected",action->code},{"selected_time_s",action->time},{"members",std::move(members)}});
                }else{
                    for(size_t a=0;a<candidates.size();){size_t group_end=a+1;while(group_end<candidates.size()&&candidates[group_end].time==candidates[a].time)++group_end;
                        if(group_end-a>1){Data::Array members;for(size_t j=a;j<group_end;++j){const auto& e=candidates[j];
                            members.emplace_back(Data::Object{{"code",e.code},{"time_s",e.time},{"state",numbers(e.state)},{"value",e.value},{"priority",e.priority}});}
                            stats.groups.emplace_back(Data::Object{{"policy","exact_time"},{"selected","observation_only"},{"members",std::move(members)}});}
                        a=group_end;}
                }
            }};
            if(!o.follow)judge();
            else{
                // The program sees the motion up to the first event that ends the segment, or the whole cell. Its command cuts the
                // cell; the events are then those up to the cut.
                const auto kept_values=values;const auto kept_latched=latched;const auto kept_stats=stats;judge();
                const double horizon=action==candidates.end()?cell_stop:action->time;
                cut=o.follow(check_time,horizon,[&](double at){return cell_state(std::clamp(at,check_time,cell_stop));});
                if(cut.time<horizon-1e-9&&cut.time>check_time){
                    values=kept_values;latched=kept_latched;stats=kept_stats;State state=cell_state(cut.time);
                    while(out->pieces.back().start>=cut.time)out->pieces.pop_back();
                    auto& last=out->pieces.back();if(cut.time<last.stop()){last.valid_end=cut.time;last.final=last.at(cut.time);}
                    accepted=last.final;accepted_end=cell_stop=cut.time;end_state=std::move(state);state_cache.clear();truncated=true;judge();
                }
            }
            if(!candidates.empty()) {
                double stop_time=action==candidates.end()?accepted_end:action->time;
                for(auto& event:candidates)if(event.time<=stop_time)emit(event);
                if(action!=candidates.end()){out->end_time=action->time;out->end_state=action->state;out->termination="event";break;}
            }
            if(cut.stop){out->events.push_back(Trigger{"_INTERNAL_PROGRAM_COMMAND",cell_stop,end_state,0.,999,{},o.events.size()});out->end_time=cell_stop;out->end_state=end_state;out->termination="event";break;}
            for(size_t i=0;i<o.events.size();++i)if(std::abs(values[i])>tolerance(o.events[i]))latched[i]=false;
            // A cell of several fixed steps (launcher at the minimum time step) is kept as one cubic Hermite piece through the
            // fine states at its ends: the fine steps decided the events above, and the output does not walk every fine step.
            if(fixed&&out->pieces.size()-cell_begin>1){
                DensePiece merged;merged.start=check_time;merged.end=cell_stop;merged.left_endpoint=true;merged.initial=out->pieces[cell_begin].initial;merged.final=out->pieces.back().final;
                active_rhs=piece_function(check_time,cell_stop);State f0,f1;f(check_time,merged.initial,f0);f(cell_stop,merged.final,f1);double span=cell_stop-check_time;
                const size_t n=y.size();merged.coefficients.assign(7*n,0.);double* c=merged.coefficients.data();
                for(size_t i=0;i<n;++i){double delta=merged.final[i]-merged.initial[i];c[i]=delta;c[n+i]=span*f0[i]-delta;c[2*n+i]=2*delta-span*(f0[i]+f1[i]);}
                merged.step=span;merged.evaluations=count;merged.rejected=stats.rejected_steps;
                for(auto it=out->pieces.begin()+std::ptrdiff_t(cell_begin);it!=out->pieces.end();++it)spare.push_back(std::move(*it));
                out->pieces.erase(out->pieces.begin()+std::ptrdiff_t(cell_begin),out->pieces.end());out->pieces.push_back(std::move(merged));}
            check_time=cell_stop;check_state=end_state;cell_begin=out->pieces.size();
        }
        t=accepted_end;y.swap(accepted);
        if(!fixed||cell_end){out->times.push_back(t);out->states.push_back(post(t,y,o.post));}
        if(out->times.size()>o.max_samples)throw NumericalError("Output sampling exceeds the sample budget","#LOC_Error_SimulationSamples",{double(o.max_samples)});
        if(o.progress)o.progress(std::clamp((t-start)/(end-start),0.,1.));
        // A known boundary (a breakpoint or scheduled time) may change the right-hand side: restart the step there.
        if(truncated&&!fixed){active_rhs=piece_function(t,next_stop(t));f(t,y,current_f);}
        if(!fixed&&t==stop&&known_boundary(t)) {y=post(t,y,o.post);
            double following=next_stop(t);
            active_rhs=piece_function(t,following);if(!source){f(t,y,current_f);h=initial_step(f,t,y,current_f,o,following-t);}}
    }
    if(out->termination!="event") {out->end_time=t;out->end_state=post(t,y,o.post);}
    if(!fixed&&o.output_step>0) {
        double raw=std::floor((out->end_time-start)/o.output_step)+1;
        if(raw+2>o.max_samples)throw NumericalError("Output sampling exceeds the sample budget","#LOC_Error_SimulationSamples",{double(o.max_samples)});
        out->times.clear();out->states.clear();for(size_t i=0;i<size_t(raw);++i)out->times.push_back(start+i*o.output_step);
    } else while(!out->times.empty()&&out->times.back()>out->end_time+1e-12)out->times.pop_back();
    if(out->times.empty()||out->times.back()<out->end_time-1e-12)out->times.push_back(out->end_time);else out->times.back()=out->end_time;
    out->states.clear();for(double sample:out->times)out->states.push_back(out->at(sample));
    out->nfev=count;out->event_statistics=stats.data();if(o.progress)o.progress(std::clamp((out->end_time-start)/(end-start),0.,1.));return out;
}
}
std::shared_ptr<Segment> integrate(Rhs rhs,State y,double start,double end,bool fixed,const IntegrationOptions& o) {
    return advance(std::move(rhs),std::move(y),start,end,fixed,o,nullptr);
}
std::shared_ptr<Segment> replay(const Segment& source,State y,double start,double end,const IntegrationOptions& o) {
    if(source.pieces.empty())return nullptr;
    return advance(Rhs{},std::move(y),start,end,false,o,&source);
}
}
