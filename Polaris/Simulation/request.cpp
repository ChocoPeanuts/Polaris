#include "Simulation/request.hpp"
#include "Simulation/sil_codes.hpp"
#include "Simulation/geomagnetic.hpp"
#include <fstream>
#include <sstream>
#include <locale>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <mutex>
#include <set>
#include <chrono>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
namespace polaris::app {
namespace {
std::string trim(std::string s){auto first=s.find_first_not_of(" \t\r\n"),last=s.find_last_not_of(" \t\r\n");return first==std::string::npos?std::string{}:s.substr(first,last-first+1);}
double parse(const std::string& value){double n;std::istringstream s(trim(value));s.imbue(std::locale::classic());s>>n;if(!s||!(s>>std::ws).eof()||!std::isfinite(n))throw std::invalid_argument("Invalid finite CSV number: "+value);return n;}
void positive(double n,const char* name,bool zero=false){if(!std::isfinite(n)||(zero?n<0:n<=0))throw std::invalid_argument(std::string("Invalid range: ")+name);}
double wrap(double value){double r=std::fmod(value,360.);return r<0?r+360:r;}
struct Input {
    const StateSchema& schema;const Json& state;std::filesystem::path base;std::function<bool()> cancel;
    double n(const std::string& key) const{return schema.numeric_value(key,state.at(key));}
    double m(const std::string& key) const{return schema.length_metres(key,state.at(key));}
    std::string text(const std::string& key) const{if(!state.at(key).is_string())throw std::invalid_argument("Expected text: "+key);return trim(state.at(key).get<std::string>());}
    bool b(const std::string& key) const{return state.at(key).get<bool>();}
    double position(const std::string& key,double length) const{
        // Preserve the public conversion order: subtract in GUI millimetres,
        // then multiply by 1e-3 once, as in the current input contract.
        // Subtracting two SI values changes a few ULPs and
        // can change adaptive step/event-search histories.
        auto v=n(key);auto ref=position_reference(state.at(key+"_base"),key);if(ref=="Nose")v=n("structure.length")-v;v=1.0e-3*v;
        if(v<0||v>length)throw std::invalid_argument("Position outside body: "+key);return v;
    }
    std::filesystem::path file(const std::string& key) const{auto p=input_path(text(key),base);if(p.empty())throw std::invalid_argument("File is required: "+key);return p;}
};
using Rows=std::vector<std::vector<std::string>>;
Rows parse_csv(const std::filesystem::path& path,const std::function<bool()>& cancel){
    std::ifstream stream(path,std::ios::binary);if(!stream)throw std::runtime_error("Cannot open CSV: "+path.u8string());
    std::string input;std::array<char,65536> chunk;while(stream){if(cancel&&cancel())throw Cancelled();stream.read(chunk.data(),chunk.size());input.append(chunk.data(),size_t(stream.gcount()));}if(stream.bad())throw std::runtime_error("Cannot read CSV: "+path.u8string());if(input.compare(0,3,"\xef\xbb\xbf")==0)input.erase(0,3);
    Rows rows;std::vector<std::string> row;std::string cell;bool quoted=false,closed=false;
    auto finish=[&](){row.push_back(trim(cell));cell.clear();closed=false;};
    auto newline=[&](){finish();bool blank=true;for(const auto& s:row)if(!s.empty())blank=false;if(!blank)rows.push_back(row);row.clear();};
    for(size_t i=0;i<input.size();++i){if(i%65536==0&&cancel&&cancel())throw Cancelled();char c=input[i];
        if(quoted){if(c=='"'){if(i+1<input.size()&&input[i+1]=='"'){cell+='"';++i;}else{quoted=false;closed=true;}}else cell+=c;}
        else if(c=='"'){if(!cell.empty()||closed)throw std::invalid_argument("Invalid CSV quote");quoted=true;}
        else if(c==',')finish();else if(c=='\r'||c=='\n'){if(c=='\r'&&i+1<input.size()&&input[i+1]=='\n')++i;newline();}
        else {if(closed&&c!=' '&&c!='\t')throw std::invalid_argument("Text after CSV quote");cell+=c;}
    }
    if(quoted)throw std::invalid_argument("Unterminated CSV quote");if(!cell.empty()||!row.empty()||closed)newline();
    if(rows.size()<3)throw std::invalid_argument("CSV needs a header and at least two rows");return rows;
}
std::shared_ptr<const Rows> csv(const std::filesystem::path& path,const std::function<bool()>& cancel){
    struct Entry{uintmax_t size;std::filesystem::file_time_type modified;std::shared_ptr<const Rows> rows;size_t bytes;};
    static std::timed_mutex mutex;static std::map<std::filesystem::path,Entry> cache;static size_t retained=0;
    std::unique_lock<std::timed_mutex> lock(mutex,std::defer_lock);while(!lock.try_lock_for(std::chrono::milliseconds(20)))if(cancel&&cancel())throw Cancelled();if(cancel&&cancel())throw Cancelled();
    auto key=std::filesystem::weakly_canonical(path);auto size=std::filesystem::file_size(key);auto modified=std::filesystem::last_write_time(key);auto hit=cache.find(key);
    if(hit!=cache.end()&&hit->second.size==size&&hit->second.modified==modified)return hit->second.rows;
    if(hit!=cache.end()){retained-=hit->second.bytes;cache.erase(hit);}auto rows=std::make_shared<const Rows>(parse_csv(key,cancel));
    if(size!=std::filesystem::file_size(key)||modified!=std::filesystem::last_write_time(key))throw std::runtime_error("Input CSV changed while reading: "+path.u8string());
    size_t bytes=sizeof(Rows)+rows->capacity()*sizeof(Rows::value_type);for(const auto& row:*rows){bytes+=row.capacity()*sizeof(std::string);for(const auto& cell:row)bytes+=cell.capacity();}
    constexpr size_t budget=32*1024*1024;if(bytes<=budget){while(!cache.empty()&&(retained+bytes>budget||cache.size()>=16)){retained-=cache.begin()->second.bytes;cache.erase(cache.begin());}cache.emplace(key,Entry{size,modified,rows,bytes});retained+=bytes;}return rows;
}
Json array(const State& x){return Json(x);}
State cumulative(const State& t,const State& y){State v(t.size(),0);for(size_t i=1;i<t.size();++i)v[i]=v[i-1]+(y[i-1]+y[i])*.5*(t[i]-t[i-1]);return v;}
Json engine(const Input& in){
    double f0=in.n("prop.fuel_mass_before_burn"),f1=in.n("prop.fuel_mass_after_burn"),o0=in.n("prop.oxidizer_mass_before_burn"),o1=in.n("prop.oxidizer_mass_after_burn");
    // Either component may be unused (e.g. a commercial solid motor given as one propellant mass), but not both.
    positive(f0-f1,"fuel consumption",true);positive(o0-o1,"oxidizer consumption",true);positive((f0-f1)+(o0-o1),"propellant consumption");
    State t,thrust,weight;bool correction=false,mdot=false;
    auto source=in.text("engine.thrust_source");
    if(source=="Constant"){
        double burn=in.n("engine.burn_time"),force=in.n("engine.const_thrust");positive(burn,"burn time");positive(force,"thrust");t={0,burn};thrust={force,force};weight=thrust;
    }else if(source=="File"){
        correction=in.b("engine.altitude_correction");auto source_rows=csv(in.file("engine.thrust_file"),in.cancel);const auto& rows=*source_rows;
        if(rows[0].size()<2||rows[0][0]!="time[s]"||rows[0][1]!="thrust[N]")throw std::invalid_argument("Invalid thrust CSV header");
        // Third column: Polaris' own reproduction format (original thrust) or a measured propellant mass flow.
        bool applied=rows[0].size()>=3&&rows[0][2]=="original thrust[N]";mdot=rows[0].size()>=3&&rows[0][2]=="mdot[kg/s]";
        for(size_t i=1;i<rows.size();++i){if(rows[i].size()<(applied||mdot?3u:2u))throw std::invalid_argument("Incomplete thrust row");
            double time=parse(rows[i][0]),force=parse(rows[i][1]),third=applied||mdot?parse(rows[i][2]):force;
            if((!applied&&force<0)||(applied&&third<0))throw std::invalid_argument("Negative measured thrust");
            if(mdot&&third<0)throw std::invalid_argument("Negative propellant mass flow");
            if(!t.empty()&&time<=t.back())throw std::invalid_argument("Unordered thrust times");t.push_back(time);thrust.push_back(applied&&correction?third:force);weight.push_back(third);
        }
        if(std::abs(t.front())>1e-12)throw std::invalid_argument("Thrust time must start at zero");t.front()=0;
        if(*std::max_element(thrust.begin(),thrust.end())<=0)throw std::invalid_argument("No positive thrust");
    }else throw std::invalid_argument("Unsupported engine source");
    double impulse=cumulative(t,weight).back();positive(impulse,mdot?"propellant mass flow":"weighting impulse");
    if(mdot){
        // The mdot column gives the consumption rate itself. Its integral must agree with the specified
        // fuel + oxidizer consumption within 1 %; the remaining difference is normalised away below.
        double specified=(f0-f1)+(o0-o1);
        if(std::abs(impulse-specified)>.01*specified){std::ostringstream message;message.imbue(std::locale::classic());message<<std::setprecision(6)<<"Thrust CSV mdot integral "<<impulse<<" kg differs from the specified propellant consumption "<<specified<<" kg by more than 1%";throw std::invalid_argument(message.str());}
    }
    State fr,orr;for(double w:weight){fr.push_back((w/impulse)*(f0-f1));orr.push_back((w/impulse)*(o0-o1));}
    double diameter=in.m("engine.nozzle_exit_diameter"),pressure=in.n("engine.reference_pressure");if(correction)positive(diameter,"nozzle diameter");positive(pressure,"reference pressure");
    return {{"times",array(t)},{"thrust",array(thrust)},{"mass_flow_weight",array(weight)},{"mass_flow_source",mdot?"mdot":"thrust"},{"fuel_rate",array(fr)},{"oxidizer_rate",array(orr)},
        {"cumulative_fuel",array(cumulative(t,fr))},{"cumulative_oxidizer",array(cumulative(t,orr))},
        {"initial_fuel",f0},{"final_fuel",f1},{"initial_oxidizer",o0},{"final_oxidizer",o1},
        {"altitude_correction",correction},{"exit_area",pi*(diameter*diameter)/4},{"reference_pressure",pressure}};
}
Json coefficient(const Input& in,const std::string& kind,double length,const std::string& prefix="aero."){
    auto source=in.text(prefix+kind+"_source");
    if(source=="Constant")return kind=="cp"?in.position("aero.const_cp",length):in.n(prefix+"const_"+kind);
    if(source!="File")throw std::invalid_argument("Unsupported aerodynamic source");auto source_rows=csv(in.file(prefix+kind+"_file"),in.cancel);const auto& rows=*source_rows;
    if(rows[0].size()!=2||rows[0][0]!="Mach[-]")throw std::invalid_argument("Invalid Mach CSV header");auto header=rows[0][1];
    if((kind=="cd"&&header!="Cd[-]")||(kind=="cna"&&header!="CNa[1/rad]")||(kind=="cp"&&header!="CP_tail[m]"&&header!="CP_nose[m]"&&header!="CP_tail[mm]"&&header!="CP_nose[mm]"))throw std::invalid_argument("Invalid coefficient CSV header");
    State knots,v;for(size_t i=1;i<rows.size();++i){if(rows[i].size()!=2)throw std::invalid_argument("Mach row needs two columns");double x=parse(rows[i][0]),y=parse(rows[i][1]);
        if(kind=="cp"&&(header=="CP_tail[mm]"||header=="CP_nose[mm]"))y*=.001;if(header=="CP_nose[m]"||header=="CP_nose[mm]")y=length-y;if(x<0||(!knots.empty()&&x<=knots.back())||y<0||(kind=="cp"&&y>length))throw std::invalid_argument("Invalid Mach coefficient range");knots.push_back(x);v.push_back(y);}
    return {{"knots",array(knots)},{"values",array(v)}};
}
Json wind(const Input& in,double declination){
    State height,north,east;Json directions=Json::array();double maximum=in.n("wind.max_altitude");
    if(!in.b("wind.enabled"))return {{"heights",State{0,maximum>0?maximum:1000}},{"north",State{0,0}},{"east",State{0,0}}};
    auto source=in.text("wind.model");
    auto append=[&](double h,double speed,double direction){positive(speed,"wind speed",true);if(speed>150&&speed-150>16*(std::nextafter(150.,INFINITY)-150.))throw std::invalid_argument("Wind speed exceeds 150 m/s");double a=wrap(direction)*(pi/180);height.push_back(h);north.push_back(-speed*std::cos(a));east.push_back(-speed*std::sin(a));directions.push_back(wrap(direction));};
    if(source=="Power Law"){
        double ref=in.n("wind.reference_height"),velocity=in.n("wind.single_speed"),exponent=in.n("wind.exponent"),direction=in.n("wind.single_direction");
        positive(ref,"wind reference height");positive(maximum,"wind altitude max");if(exponent<1||maximum<ref)throw std::invalid_argument("Invalid power-law wind domain");
        // The profile peaks at the maximum altitude; a peak above the 150 m/s model limit is an input error of the wind speed.
        if(double peak=velocity*std::pow(maximum/ref,1/exponent);peak>150&&peak-150>16*(std::nextafter(150.,INFINITY)-150.))throw std::invalid_argument(std::string(input_error_prefix)+"wind.single_speed");
        for(size_t i=0;double(i)*.005<pi*.5;++i){double h=maximum*(1-std::cos(double(i)*.005));append(h,velocity*std::pow(h/ref,1/exponent),direction+declination);}
        append(maximum,velocity*std::pow(maximum/ref,1/exponent),direction+declination);
    }else if(source=="File"){
        auto source_rows=csv(in.file("wind.file"),in.cancel);const auto& rows=*source_rows;bool uv=rows[0].size()>=3&&rows[0][0]=="alt[m]"&&rows[0][1]=="u[m/s]"&&rows[0][2]=="v[m/s]";
        bool polar=rows[0].size()>=3&&rows[0][0]=="alt[m]"&&rows[0][1]=="vel[m/s]"&&rows[0][2]=="dir[deg]";if(!uv&&!polar)throw std::invalid_argument("Invalid wind CSV header");
        for(size_t i=1;i<rows.size();++i){if(rows[i].size()<3)throw std::invalid_argument("Incomplete wind row");double h=parse(rows[i][0]),a=parse(rows[i][1]),b=parse(rows[i][2]);if(h<0||(!height.empty()&&h<=height.back()))throw std::invalid_argument("Unordered wind height");
            if(uv){double speed=std::hypot(a,b);if(speed>150&&speed-150>16*(std::nextafter(150.,INFINITY)-150.))throw std::invalid_argument("Wind speed exceeds 150 m/s");height.push_back(h);east.push_back(a);north.push_back(b);directions.push_back(speed>0?Json(wrap(std::atan2(-a,-b)*180/pi)):Json(nullptr));}
            else append(h,a,b+declination);
        }
    }else throw std::invalid_argument("Unsupported wind source");
    return {{"heights",array(height)},{"north",array(north)},{"east",array(east)},{"calm_direction_deg",directions}};
}
Json mass(const Input& in,const Json& eng,double length){
    auto mode=in.text("engine.type");if(mode!="Liquid"&&mode!="Solid"&&mode!="Hybrid")throw std::invalid_argument("Invalid engine mass definition");
    bool fi=mode!="Liquid",oi=mode=="Solid";double dry=in.n("structure.dry_mass"),cg=in.position("structure.dry_cg",length);
    double outer=in.m("prop.fuel_outer_diameter"),inner=in.m("prop.fuel_inner_diameter"),fuel_length=in.m("prop.fuel_length");if(inner>outer)throw std::invalid_argument("Fuel inner diameter exceeds outer diameter");
    double d2=outer*outer+inner*inner;
    return {{"engine",eng},{"dry_mass",dry},{"dry_cg",cg},{"dry_inertia",State{in.n("structure.inertia_pitch"),in.n("structure.inertia_yaw"),in.n("structure.inertia_roll")}},
        {"fuel_cg",in.position("prop.fuel_cg",length)},{"oxidizer_filled_cg",in.position("prop.oxidizer_cg_filled",length)},{"oxidizer_port",in.position("prop.oxidizer_tank_port",length)},
        {"fuel_roll_unit",d2/8},{"fuel_pitch_unit",d2/16+fuel_length*fuel_length/12},{"exit_diameter",in.m("engine.nozzle_exit_diameter")},
        {"includes_fuel",fi},{"includes_oxidizer",oi},{"payload_mass",0.},{"payload_cg",cg}};
}
std::string altitude_mode(std::string mode){if(mode=="Timer")return "timer";if(mode=="Absolute Altitude"||mode=="Altitude")return "absolute_altitude";throw std::invalid_argument("Invalid altitude trigger mode");}
}
namespace {
// A uniform thin shell: an ogive nose (an ellipsoid when blunter than a hemisphere) and a cylinder behind it.
struct Shell{double wetted,cg,pitch,roll;};// CG from the tip [m], inertia about the CG per unit mass
Shell fairing_shell(double length,double nose,double radius){
    const double rho=(radius*radius+nose*nose)/(2*radius);auto profile=[&](double x){return nose>=radius?std::sqrt(std::max(0.,rho*rho-(nose-x)*(nose-x)))+radius-rho:radius*std::sqrt(std::max(0.,1-(1-x/nose)*(1-x/nose)));};
    double area=0,first=0,second=0,roll=0;auto band=[&](double x0,double x1,double r0,double r1){
        const double r=(r0+r1)/2,x=(x0+x1)/2,a=2*pi*r*std::hypot(x1-x0,r1-r0);area+=a;first+=a*x;second+=a*(x*x+(x1-x0)*(x1-x0)/12);roll+=a*r*r;};
    constexpr int bands=400;for(int i=0;i<bands;++i){double x0=nose*i/bands,x1=nose*(i+1)/bands;band(x0,x1,profile(x0),profile(x1));}
    if(length>nose)band(nose,length,radius,radius);
    const double cg=first/area;return {area,cg,second/area-cg*cg+roll/area/2,roll/area};
}
// Pressure drag coefficients of a flat front face and of a flat base, each on its own area (Niskanen, OpenRocket technical documentation).
double front_drag(double m){const double s=m*m;return .85*(m<=1?1+s/4+s*s/40:1.84-.76/s+.166/(s*s)+.035/(s*s*s));}
double base_drag(double m){return m<=1?.12+.13*m*m:.25/m;}
// Turbulent skin friction on the wetted area at sea level, with the compressibility and slenderness corrections of the same source.
double friction_drag(double m,double length,double diameter){
    const double reynolds=m*340.29*length/1.4607e-5,incompressible=reynolds<1e4?.0148:1/std::pow(1.5*std::log(reynolds)-5.6,2);
    return incompressible*(m<=1?1-.1*m*m:1/std::pow(1+.15*m*m,.58))*(1+diameter/(2*length));
}
}
void derive_first_stage(Json& model){
    if(!model.contains("stage"))return;
    const auto& stage=model.at("stage");const auto& payload=model.at("payload_flight");const auto& pm=payload.at("mass");auto& detached=model["detached_flight"];const auto& whole=model.at("flight");
    const double mount=stage.at("mount"),length=whole.at("length"),area=whole.at("area"),diameter=stage.at("diameter");
    const bool fairing=!stage.at("fairing").is_null();const double tip=length,fairing_length=fairing?stage.at("fairing").at("length").get<double>():0,nose=fairing?stage.at("fairing").at("nose").get<double>():0;
    // Mass: the dry payload, then the fairing, are taken out of the dry whole vehicle. Each dry mass follows the propellant rule of its own engine.
    struct Body{double mass,cg;State inertia;};
    auto remove=[&](Body a,const Body& b){
        if(b.mass<=0)return a;Body r;r.mass=a.mass-b.mass;if(!(r.mass>0))throw std::invalid_argument("#LOC_Input_StageMass");
        r.cg=(a.mass*a.cg-b.mass*b.cg)/r.mass;const double shift=b.mass*(b.cg-a.cg)*(b.cg-a.cg)+r.mass*(r.cg-a.cg)*(r.cg-a.cg);
        for(size_t i=0;i<3;++i){r.inertia.push_back(a.inertia[i]-b.inertia[i]-(i<2?shift:0));if(!(r.inertia[i]>0))throw std::invalid_argument("#LOC_Input_StageMass");}
        if(r.cg<0||r.cg>length)throw std::invalid_argument("#LOC_Input_StageMass");
        return r;
    };
    const Body total{stage.at("dry_mass"),stage.at("dry_cg"),stage.at("dry_inertia").get<State>()},carried{pm.at("dry_mass"),mount+pm.at("dry_cg").get<double>(),pm.at("dry_inertia").get<State>()};
    const Body attached=remove(total,carried);Body left=attached;Shell shell{};
    if(fairing){const double m=stage.at("fairing").at("mass");shell=fairing_shell(fairing_length,nose,diameter/2);left=remove(attached,{m,tip-shell.cg,{m*shell.pitch,m*shell.pitch,m*shell.roll}});}
    auto store=[](Json& m,const Body& b){m["dry_mass"]=b.mass;m["dry_cg"]=b.cg;m["dry_inertia"]=b.inertia;};
    const auto initial=read_mass_model(pm)->at(-1.);
    for(const char* branch:{"launcher","flight"}){auto& m=model[branch]["mass"];store(m,attached);m["payload_mass"]=initial.mass;m["payload_cg"]=mount+initial.cg;m["payload_inertia"]=initial.inertia;}
    store(detached["mass"],left);
    const auto& me=detached["mass"];
    if(!(left.mass-(me.at("includes_fuel").get<bool>()?me.at("engine").at("initial_fuel").get<double>():0)-(me.at("includes_oxidizer").get<bool>()?me.at("engine").at("initial_oxidizer").get<double>():0)>0))throw std::invalid_argument("#LOC_Input_StageMass");
    // Aerodynamics: what leaves the outer shape is taken out of the whole vehicle: the payload itself, or the fairing that covered it.
    // The remaining front is a flat face. A cylinder has no lift, so only the nose of a fairing is taken out of CNa and CP.
    const double payload_area=payload.at("area"),payload_length=payload.at("length"),share=fairing?1:payload_area/area,face=fairing?1:std::min(1.,share);
    std::set<double> knots;for(int i=0;i<=100;++i)knots.insert(i*.05);
    for(const Json* body:{&whole,fairing?nullptr:&payload})if(body)for(const char* key:{"cd","cna","cp"})if(const auto& q=body->at(key);q.is_object())for(const auto& x:q.at("knots"))knots.insert(x.get<double>());
    struct Coefficients{Curve cd,cna,cp;};auto read=[](const Json& body){return Coefficients{read_curve(body.at("cd")),read_curve(body.at("cna")),read_curve(body.at("cp"))};};
    const Coefficients all=read(whole),own=read(payload);State mach,cd,cna,cp;
    for(double m:knots){
        const double removed_cna=fairing?2:own.cna.at(m)*share,removed_cp=fairing?tip-.466*nose:mount+own.cp.at(m);
        const double removed_cd=fairing?friction_drag(m,length,diameter)*shell.wetted/area:(own.cd.at(m)-base_drag(m))*share;
        const double w=all.cna.at(m),wp=all.cp.at(m);double n=w-removed_cna,d=all.cd.at(m)-removed_cd+front_drag(m)*face;
        // A first stage without fins keeps no lift: a remainder within 1% of the whole is the rounding of the inputs.
        if(std::abs(n)<=.01*w)n=0;
        if(n<0||d<0)throw std::invalid_argument("#LOC_Input_StageAero");
        mach.push_back(m);cd.push_back(d);cna.push_back(n);cp.push_back(n>0?(w*wp-removed_cna*removed_cp)/n:wp);
    }
    auto table=[&](const State& values){return Json{{"knots",mach},{"values",values}};};
    detached["cd"]=table(cd);detached["cna"]=table(cna);detached["cp"]=table(cp);
    // Damping: -C*S*L^2/2 is the second moment of the lift slope about the dry CG. It is moved to the dry CG of the whole vehicle, the removed part
    // is taken out, and the rest is moved to the dry CG of the first stage. Inputs without damping leave none.
    const double w=all.cna.at(0)*area,wp=all.cp.at(0),r=(fairing?2:own.cna.at(0)*share)*area,rp=fairing?tip-.466*nose:mount+own.cp.at(0),scale=area*length*length;
    for(const char* key:{"cmq","cnr"}){
        const double part=fairing?r*(rp-total.cg)*(rp-total.cg):-payload.at(key).get<double>()*payload_area*payload_length*payload_length/2+2*(carried.cg-total.cg)*r*(rp-carried.cg)+r*(carried.cg-total.cg)*(carried.cg-total.cg);
        const double rest=-whole.at(key).get<double>()*scale/2-part,moved=rest+2*(total.cg-left.cg)*(w*wp-r*rp-(w-r)*total.cg)+(w-r)*(total.cg-left.cg)*(total.cg-left.cg);
        detached[key]=std::min(0.,-2*moved/scale);
    }
    detached["clp"]=std::min(0.,whole.at("clp").get<double>()-(fairing?0:payload.at("clp").get<double>()*payload_area*payload_length*payload_length/scale));
}
std::string local_datetime(){auto now=std::time(nullptr);std::tm local{};
#ifdef _WIN32
    localtime_s(&local,&now);
#else
    localtime_r(&now,&local);
#endif
    std::ostringstream out;out<<std::put_time(&local,"%Y/%m/%d %H:%M");return out.str();
}
std::string default_downloads_directory(){
#ifdef _WIN32
    wchar_t path[32768];auto count=GetEnvironmentVariableW(L"USERPROFILE",path,32768);if(count>0&&count<32768)return (std::filesystem::path(path)/"Downloads").u8string();
#else
    if(const char* path=std::getenv("HOME"))return (std::filesystem::u8path(path)/"Downloads").u8string();
#endif
    throw std::runtime_error("User home directory is unavailable");
}
const std::vector<ControlAngle>& control_angles(){static const std::vector<ControlAngle> angles={{"control.tvc_x","tvc_x_deg"},{"control.tvc_y","tvc_y_deg"},{"control.fin_1","fin_1_deg"},{"control.fin_2","fin_2_deg"},{"control.fin_3","fin_3_deg"},{"control.fin_4","fin_4_deg"},
    {"payload.control.fin_1","payload_fin_1_deg"},{"payload.control.fin_2","payload_fin_2_deg"},{"payload.control.fin_3","payload_fin_3_deg"},{"payload.control.fin_4","payload_fin_4_deg"},
    {"payload.control.tvc_x","payload_tvc_x_deg"},{"payload.control.tvc_y","payload_tvc_y_deg"}};return angles;}
bool payload_angle(const ControlAngle& angle){return std::string_view(angle.key).find("payload.")==0;}
bool gimbal_angle(const ControlAngle& angle){return std::string_view(angle.key).find("control.tvc_")!=std::string_view::npos;}
bool control_angle_fitted(const ControlAngle& angle,const Json& state){
    const std::string key=angle.key;const bool payload=payload_angle(angle);const std::string prefix=payload?"payload.control.":"control.";
    // The payload gimbal turns the thrust of the payload engine.
    if(gimbal_angle(angle))return (!payload||(state.value("payload.enabled",false)&&state.value("payload.engine.enabled",false)))&&state.value(prefix+"tvc_enabled",false);
    return (!payload||state.value("payload.enabled",false))&&state.value(prefix+"fins_enabled",false)&&key.back()<=state.value(prefix+"fin_count",std::string("4")).at(0);
}
bool control_angle_active(const ControlAngle& angle,const Json& state){
    if(!control_angle_fitted(angle,state))return false;
    const std::string key=angle.key;const bool payload=payload_angle(angle);return !sil_use(state).targets[gimbal_angle(angle)?(payload?SilPayloadTvcX:SilTvcX)+(key.back()-'x'):(payload?SilPayloadFin1:SilFin1)+(key.back()-'1')];
}
const ControlAngle* control_angle(const std::string& key){for(const auto& angle:control_angles())if(key==angle.key)return &angle;return nullptr;}
void set_control(const StateSchema& schema,const Json& state,const Json& samples,Json& model){
    Input in{schema,state,{},{}};auto value=[&](const char* sample,const char* key){auto found=samples.find(sample);return found==samples.end()?in.n(key):found->get<double>();};
    auto direction=[](double x,double y){x=std::tan(x*(pi/180));y=std::tan(y*(pi/180));double length=std::sqrt(1+x*x+y*y);return Vec3{x/length,y/length,1/length};};
    auto axis=direction(value("thrust_tilt_x_deg","engine.thrust_tilt_x"),value("thrust_tilt_y_deg","engine.thrust_tilt_y"));
    Vec3 point={value("thrust_offset_x_mm","engine.thrust_offset_x")*.001,value("thrust_offset_y_mm","engine.thrust_offset_y")*.001,0};
    State angles[2];for(const auto& angle:control_angles())if(std::string(angle.key).find("control.fin_")!=std::string::npos&&control_angle_fitted(angle,state))angles[payload_angle(angle)].push_back(control_angle_active(angle,state)?value(angle.sample,angle.key):0.);
    for(const char* branch:{"flight","detached_flight","payload_flight"})if(auto flight=model.find(branch);flight!=model.end()&&flight->is_object()&&flight->contains("control_fins"))for(auto& set:flight->at("control_fins"))set["angles_deg"]=angles[set.at("payload").get<bool>()];
    // With TVC the line above is the one at zero gimbal angles; an axis that a SIL program moves starts there.
    const bool tvc=state.value("control.tvc_enabled",false);State gimbal;if(tvc)for(const auto& angle:control_angles())if(std::string(angle.key).rfind("control.tvc_",0)==0)gimbal.push_back(control_angle_active(angle,state)?value(angle.sample,angle.key):0.);
    for(const char* branch:{"flight","detached_flight"}){auto& flight=model[branch];flight["thrust_axis"]=State(axis.begin(),axis.end());flight["thrust_point"]=State(point.begin(),point.end());if(tvc)flight["gimbal"]={{"pivot",in.position("control.tvc_pivot",in.m("structure.length"))},{"axis",flight["thrust_axis"]},{"point",flight["thrust_point"]},{"angles_deg",gimbal}};}
    if(auto payload=model.find("payload_flight");payload!=model.end()&&payload->is_object()&&payload->contains("gimbal")){State payload_gimbal;for(const auto& angle:control_angles())if(payload_angle(angle)&&gimbal_angle(angle))payload_gimbal.push_back(control_angle_active(angle,state)?value(angle.sample,angle.key):0.);(*payload)["gimbal"]["angles_deg"]=payload_gimbal;}
}
Json resolve_wind(const StateSchema& schema,const Json& state,double declination){auto active=effective_simulation_state(schema,state);return wind(Input{schema,active,std::filesystem::current_path()},declination);}
Json read_gui_state(const StateSchema& schema,const Json& input,const std::filesystem::path& source){
    if(input.contains("polaris_gui"))return schema.extract(input,source,StateImportScope::SimulationCase);
    if(input.is_object()&&input.contains("state")&&input.at("state").is_object())return input.at("state");
    throw std::invalid_argument("Expected Polaris state export with a state object");
}
Json parachute_deployment_modes(const Json& state){
    auto selected=[&](const char* key){const auto& spec=resource_json("settings_schema.json").at("fields").at(key);auto value=state.value(key,spec.at("default").get<std::string>());if(std::find(spec.at("choices").begin(),spec.at("choices").end(),value)==spec.at("choices").end())throw std::invalid_argument(std::string("Invalid deployment mode: ")+key);return value;};
    bool main=state.value("para.enabled",false),second=main&&state.value("para.second_enabled",false),payload=state.value("payload.enabled",false)&&state.value("payload.para.enabled",false);
    Json modes={{"main",main?selected("para.mode"):"Disabled"},{"second",second?selected("para.second_mode"):"Disabled"},{"payload",payload?selected("payload.para.mode"):"Disabled"}};
    if(state.value("sim.mode",std::string("Single"))=="Custom")return modes;
    auto use=sil_use(state);if(main&&use.targets[SilMain])modes["main"]="SIL";if(second&&use.targets[SilSecond])modes["second"]="SIL";if(payload&&use.targets[SilPayloadParachute])modes["payload"]="SIL";
    return modes;
}
Json effective_simulation_state(const StateSchema& schema,const Json& state){
    Json result=state;
    auto value=[&](const std::string& key)->Json{return result.contains(key)?result.at(key):schema.field(key).at("default");};
    auto enabled=[&](const std::string& key){return value(key).get<bool>();};
    auto reset=[&](const std::string& key){result[key]=schema.field(key).at("default");};
    auto resetPrefix=[&](const std::string& prefix,const std::string& keep){for(auto it=schema.fields().begin();it!=schema.fields().end();++it)if(it.key().rfind(prefix,0)==0&&it.key()!=keep)reset(it.key());};
    // Grid always calculates wind over its speed/direction grid with the power law: the wind switch and the wind model
    // apply to Single and Monte Carlo only.
    if(value("sim.mode")=="Grid"){result["wind.enabled"]=true;result["wind.model"]="Power Law";}
    if(!enabled("wind.enabled"))resetPrefix("wind.","wind.enabled");
    else if(value("wind.model")=="File")for(const char* k:{"wind.reference_height","wind.exponent","wind.max_altitude","wind.single_direction","wind.single_speed"})reset(k);
    if(!enabled("sim.forced_end_enabled"))reset("sim.end_time");
    if(!enabled("uncertainty.fixed_seed_enabled"))reset("uncertainty.seed");
    const auto use=sil_use(result);if(!use.any)resetPrefix("sil.","");
    auto propulsion=[&](const std::string& prefix){
        if(value(prefix+"engine.thrust_source")=="File"){reset(prefix+"engine.const_thrust");reset(prefix+"engine.burn_time");}
        else {reset(prefix+"engine.thrust_file");result[prefix+"engine.altitude_correction"]=false;}
        if(!enabled(prefix+"engine.altitude_correction"))reset(prefix+"engine.reference_pressure");
    };
    propulsion("");
    if(!enabled("para.enabled"))resetPrefix("para.","para.enabled");
    else {
        auto modes=parachute_deployment_modes(result);
        if(modes.at("main")!="Timer")reset("para.first_timer_after_ignition");
        if(modes.at("main")=="SIL")reset("para.first_deployment_timing_offset");
        if(!enabled("para.detailed_enabled"))for(const char* k:{"canopy_mass","canopy_diameter","line_length","line_stiffness","line_damping","attachment_x","attachment_y","attachment_z"})reset(std::string("para.")+k);
        if(!enabled("para.second_enabled"))resetPrefix("para.second_","para.second_enabled");
        else if(modes.at("second")=="SIL"){reset("para.second_timer_after_first_deploy");reset("para.second_open_altitude");reset("para.second_deployment_timing_offset");}
        else if(value("para.second_mode")=="Timer")reset("para.second_open_altitude");
        else reset("para.second_timer_after_first_deploy");
    }
    auto gimbal=[&](const std::string& prefix,int first){
        if(!enabled(prefix+"tvc_enabled"))resetPrefix(prefix+"tvc_",prefix+"tvc_enabled");
        for(const char* axis:{"x","y"})if(const std::string key=prefix+"tvc_"+axis;use.targets[first+(*axis-'x')])reset(key);else for(const char* servo:{"tvc_servo_neutral_","tvc_servo_ratio_"})reset(prefix+servo+axis);
        if(!use.targets[first]&&!use.targets[first+1])for(const char* key:{"tvc_max_angle","tvc_max_rate"})reset(prefix+key);
    };
    gimbal("control.",SilTvcX);
    auto control_fins=[&](const std::string& prefix,int first){
        if(!enabled(prefix+"fins_enabled"))resetPrefix(prefix+"fin_","");
        else {
            reset(prefix+(value(prefix+"fin_cna_source")=="File"?"fin_const_cna":"fin_cna_file"));
            for(const auto& angle:control_angles())if(std::string(angle.key).rfind(prefix+"fin_",0)==0&&!control_angle_active(angle,result))reset(angle.key);
        }
        if(std::none_of(use.targets+first,use.targets+first+4,[](bool on){return on;}))for(const char* key:{"fin_servo_neutral","fin_servo_ratio","fin_max_angle","fin_max_rate"})reset(prefix+key);
    };
    control_fins("control.",SilFin1);
    if(!enabled("payload.enabled"))resetPrefix("payload.","payload.enabled");
    else {
        control_fins("payload.control.",SilPayloadFin1);
        // The payload gimbal needs the payload engine.
        if(!enabled("payload.engine.enabled"))reset("payload.control.tvc_enabled");
        gimbal("payload.control.",SilPayloadTvcX);
        if(!enabled("payload.fairing_enabled"))resetPrefix("payload.fairing_","payload.fairing_enabled");
        if(value("payload.separation_mode")!="Timer"||use.targets[SilSeparation])reset("payload.separation_timer_after_ignition");
        if(use.targets[SilIgnition])reset("payload.ignition_delay");
        if(!enabled("payload.engine.enabled")){resetPrefix("payload.engine.","payload.engine.enabled");resetPrefix("payload.prop.","");reset("payload.ignition_delay");}
        else propulsion("payload.");
        if(!enabled("payload.para.enabled"))resetPrefix("payload.para.","payload.para.enabled");
        else {
            bool payload_sil=parachute_deployment_modes(result).at("payload")=="SIL";
            if(payload_sil||value("payload.para.mode")!="Timer")reset("payload.para.timer_after_separation");
            if(payload_sil||(value("payload.para.mode")!="Altitude"&&value("payload.para.mode")!="Absolute Altitude"))reset("payload.para.open_altitude");
            if(payload_sil)reset("payload.para.deployment_timing_offset");
        }
    }
    return result;
}
Json resolve_gui_state(const StateSchema& schema,const Json& state,const Json& environment,const std::filesystem::path& state_file,const TileLoader& tiles,const std::function<bool()>& cancel){
    if(!state.is_object())throw std::invalid_argument("GUI state must be an object");
    if(environment.at("format")!="polaris.environment/1"||!environment.contains("height_datum"))throw std::invalid_argument("Explicit height datum environment is required");
    Json merged=schema.defaults(local_datetime(),default_downloads_directory());for(auto it=state.begin();it!=state.end();++it)if(schema.has_field(it.key()))merged[it.key()]=it.value();merged=effective_simulation_state(schema,merged);auto deployment_modes=parachute_deployment_modes(merged);
    Input in{schema,merged,state_file.empty()?std::filesystem::current_path():std::filesystem::absolute(state_file).parent_path(),cancel};
    if(in.text("sim.mode")!="Single")throw std::invalid_argument("Native state runner accepts one Single case; collection orchestration must create explicit cases");
    double length=in.m("structure.length"),diameter=in.m("structure.diameter");positive(length,"body length");positive(diameter,"body diameter");
    if(in.m("prop.fuel_length")>length)throw std::invalid_argument("Fuel length exceeds vehicle length");
    if(in.m("prop.fuel_outer_diameter")>diameter)throw std::invalid_argument("Fuel diameter exceeds vehicle diameter");
    if(in.m("engine.nozzle_exit_diameter")>diameter)throw std::invalid_argument("Nozzle diameter exceeds vehicle diameter");
    double lat=in.n("launch.latitude"),lon=in.n("launch.longitude"),alt=in.n("launch.altitude"),az=in.n("launch.azimuth"),elevation=in.n("launch.elevation");
    auto magnetic=in.text("launch.magnetic_declination_mode");double declination=0;
    if(magnetic=="Manual")declination=in.n("launch.magnetic_declination");else if(magnetic!="Auto"&&magnetic!="Off")throw std::invalid_argument("Invalid declination mode");
    auto terrain=in.text("terrain.model");double ground=0;if(terrain=="Launch-site AGL")ground=alt;else if(terrain=="GSI DEM"){if(!tiles)throw std::invalid_argument("GSI terrain requires a native provider");}else if(terrain!="Absolute 0 m")throw std::invalid_argument("Invalid terrain model");
    Json datum=environment.at("height_datum");double offset=0;if(!datum.is_null()){
        auto eval=[&](const Json& g){GeoidGrid grid(g.at("north"),g.at("west"),g.at("latitude_step"),g.at("longitude_step"),g.at("rows"),g.at("columns"),g.at("values").get<State>());return grid.at(lat,lon);};offset=eval(datum.at("geoid"))+eval(datum.at("correction"));
    }
    else if(environment.contains("height_offset_m")){offset=environment.at("height_offset_m").get<double>();if(!std::isfinite(offset))throw std::invalid_argument("Invalid supplied datum offset");}
    if(magnetic=="Auto"){
        auto cof=std::filesystem::u8path(environment.value("wmm_cof",(resource_directory()/"WMM.COF").u8string()));
        if(cof.is_relative())cof=in.base/cof;declination=magnetic_field(cof,lat,lon,alt+offset,in.text("launch.datetime")).at("declination_deg");
    }
    az=wrap(az+declination);
    auto eng=engine(in),w=wind(in,declination);bool payload=in.b("payload.enabled"),tipoff=in.b("structure.tipoff_enabled");
    auto m=mass(in,eng,length),dm=m;
    Json component_flight,stage;double payload_mount=0;
    // One set of control fins, read through the view of the body that carries it. The fin CP is given within the fin, from the
    // root trailing end: X outward from the body surface, Y toward the nose.
    auto fin_set=[](const Input& view,double body_length,double body_diameter,bool of_payload){
        const int count=std::stoi(view.text("control.fin_count"));State azimuths;for(int i=0;i<count;++i)azimuths.push_back(view.n("control.fin_azimuth")*(pi/180)+i*(2*pi/count));
        return Json{{"payload",of_payload},{"area",pi*(body_diameter*body_diameter)/4},{"cna",coefficient(view,"cna",body_length,"control.fin_")},{"cp",view.position("control.fin_position",body_length)+view.m("control.fin_cp_y")},{"radius",body_diameter/2+view.m("control.fin_cp_x")},{"azimuths_rad",azimuths}};
    };
    if(payload)try{
        Json local=merged;
        for(auto it=merged.begin();it!=merged.end();++it)if(it.key().rfind("payload.",0)==0&&schema.has_field(it.key().substr(8)))local[it.key().substr(8)]=it.value();
        Input child{schema,local,in.base,cancel};double pl=child.m("structure.length"),pd=child.m("structure.diameter");positive(pl,"payload length");positive(pd,"payload diameter");
        Json pe;
        if(in.b("payload.engine.enabled")){
            if(child.m("prop.fuel_length")>pl||child.m("prop.fuel_outer_diameter")>pd||child.m("engine.nozzle_exit_diameter")>pd)throw std::invalid_argument("Payload propulsion geometry exceeds body dimensions");
            pe=engine(child);
        }
        else {pe=eng;for(const char* key:{"thrust","mass_flow_weight","fuel_rate","oxidizer_rate","cumulative_fuel","cumulative_oxidizer"})pe[key]=State{0,0};pe["times"]=State{0,1};for(const char* key:{"initial_fuel","final_fuel","initial_oxidizer","final_oxidizer","exit_area"})pe[key]=0.;pe["altitude_correction"]=false;pe["enabled"]=false;local["engine.type"]="Liquid";for(const char* key:{"prop.fuel_cg","prop.oxidizer_cg_filled","prop.oxidizer_tank_port"}){local[key]="0";local[std::string(key)+"_base"]="Tail";}for(const char* key:{"prop.fuel_outer_diameter","prop.fuel_inner_diameter","prop.fuel_length","engine.nozzle_exit_diameter"})local[key]="0";}
        auto cm=mass(child,pe,pl);double mount=payload_mount=in.position("payload.mount_position",length);const bool covered=in.b("payload.fairing_enabled");
        // Without a fairing the payload is the front of the vehicle; under one it stays inside.
        if(mount+pl>length*1.001||(!covered&&mount+pl<length*.99))throw std::invalid_argument("#LOC_Input_PayloadFront");
        if(covered&&pd>diameter)throw std::invalid_argument("#LOC_Input_PayloadInsideFairing");
        stage={{"dry_mass",m.at("dry_mass")},{"dry_cg",m.at("dry_cg")},{"dry_inertia",m.at("dry_inertia")},{"mount",mount},{"diameter",diameter},{"fairing",nullptr}};
        if(covered){double cover=in.m("payload.fairing_length"),nose=in.m("payload.fairing_nose_length");positive(cover,"fairing length");positive(nose,"fairing nose length");if(nose>cover||cover>=length)throw std::invalid_argument(std::string(input_error_prefix)+"payload.fairing_length,payload.fairing_nose_length");
            stage["fairing"]={{"mass",in.n("payload.fairing_mass")},{"length",cover},{"nose",nose}};}
        component_flight={{"mass",cm},{"wind",w},{"cd",coefficient(child,"cd",pl)},{"cna",coefficient(child,"cna",pl)},{"cp",coefficient(child,"cp",pl)},
            {"area",pi*pd*pd/4},{"length",pl},{"clp",-child.n("aero.clp")},{"cmq",-child.n("aero.cmq")},{"cnr",-child.n("aero.cnr")},{"reference_altitude",alt}};
        if(child.b("control.fins_enabled"))component_flight["control_fins"]=Json::array({fin_set(child,pl,pd,true)});
        // The payload thrust axis and line take the same inputs as the vehicle, read through the payload view (zero while its engine is off).
        double payload_tilt_x=std::tan(child.n("engine.thrust_tilt_x")*(pi/180)),payload_tilt_y=std::tan(child.n("engine.thrust_tilt_y")*(pi/180)),payload_tilt=std::sqrt(1+payload_tilt_x*payload_tilt_x+payload_tilt_y*payload_tilt_y);
        component_flight["thrust_axis"]=State{payload_tilt_x/payload_tilt,payload_tilt_y/payload_tilt,1/payload_tilt};component_flight["thrust_point"]=State{child.n("engine.thrust_offset_x")*.001,child.n("engine.thrust_offset_y")*.001,0};
        // The payload gimbal turns that line about its pivot on the payload axis; set_control gives its angles.
        if(in.b("payload.engine.enabled")&&child.b("control.tvc_enabled"))component_flight["gimbal"]={{"pivot",child.position("control.tvc_pivot",pl)},{"axis",component_flight["thrust_axis"]},{"point",component_flight["thrust_point"]},{"angles_deg",State{0.,0.}}};
    }catch(const std::invalid_argument& error){
        // The payload is read through an unprefixed view (payload.X -> X); name the payload field the user edits in the message.
        std::string text=error.what();auto colon=text.rfind(": ");if(colon!=std::string::npos&&schema.has_field("payload."+text.substr(colon+2)))text.insert(colon+2,"payload.");throw std::invalid_argument(text);
    }
    Json f={{"mass",m},{"wind",w},{"cd",coefficient(in,"cd",length)},{"cna",coefficient(in,"cna",length)},{"cp",coefficient(in,"cp",length)},
        {"area",pi*(diameter*diameter)/4},{"length",length},{"clp",-in.n("aero.clp")},{"cmq",-in.n("aero.cmq")},{"cnr",-in.n("aero.cnr")},{"reference_altitude",alt}};
    f["control_fins"]=Json::array();if(in.b("control.fins_enabled"))f["control_fins"].push_back(fin_set(in,length,diameter,false));
    auto df=f;df["mass"]=dm;
    // Until the separation the fins of the payload work on the whole vehicle; inside a fairing they meet no flow.
    if(component_flight.contains("control_fins")&&stage.at("fairing").is_null())for(auto set:component_flight.at("control_fins")){set["cp"]=payload_mount+set.at("cp").get<double>();f["control_fins"].push_back(std::move(set));}
    double a=az*(pi/180),e=elevation*(pi/180);auto mode=deployment_modes.at("main").get<std::string>();std::string first="off";if(in.b("para.enabled")){if(mode=="Apogee")first="apogee";else if(mode=="Timer")first="timer";else if(mode=="SIL")first="sil";else if(mode!="Off")throw std::invalid_argument("Invalid parachute mode");}
    bool second_enabled=in.b("para.enabled")&&in.b("para.second_enabled");auto second_selected=in.text("para.second_mode");auto second_mode=deployment_modes.at("second")=="SIL"?std::string("sil"):altitude_mode(second_selected);
    if(in.n("sim.min_time_step")>in.n("sim.max_time_step"))throw std::invalid_argument(std::string(input_error_prefix)+"sim.min_time_step");
    bool forced=in.b("sim.forced_end_enabled");double end=forced?in.n("sim.end_time"):3600.;positive(end,"end time");
    Json solver={{"azimuth_deg",az},{"elevation_deg",elevation},{"roll_deg",in.n("launch.roll")},{"tipoff_enabled",tipoff},{"forced_end_enabled",forced},
        {"time_step_s",in.n("sim.max_time_step")},{"min_time_step_s",in.n("sim.min_time_step")},{"output_step_s",in.n("out.time_step")},{"end_time_s",forced?end:std::max(3600.,end)},
        {"parachute_deployment_mode",first},{"parachute_cds_m2",in.n("para.first_cds")},{"parachute_inflation_time_s",in.n("para.first_inflation_time")},
        {"parachute_timer_after_ignition_s",in.n("para.first_timer_after_ignition")},{"parachute_deployment_timing_offset_s",in.n("para.first_deployment_timing_offset")},
        {"second_parachute_enabled",second_enabled},{"second_parachute_mode",second_mode},
        {"second_parachute_cds_m2",in.n("para.second_cds")},{"second_parachute_timer_after_first_s",in.n("para.second_timer_after_first_deploy")},
        {"second_parachute_open_altitude_m",in.n("para.second_open_altitude")},{"second_parachute_inflation_time_s",in.n("para.second_inflation_time")},{"second_parachute_deployment_timing_offset_s",in.n("para.second_deployment_timing_offset")},
        {"payload_separation_mode",payload?(in.text("payload.separation_mode")=="Apogee"?"apogee":in.text("payload.separation_mode")=="Timer"?"timer":"invalid"):"apogee"},
        {"payload_separation_timer_after_ignition_s",in.n("payload.separation_timer_after_ignition")},
        {"payload_parachute_enabled",false},{"payload_parachute_mode","off"},
        {"payload_parachute_cds_m2",0.},{"payload_parachute_inflation_time_s",0.},
        {"payload_parachute_timer_after_separation_s",0.},{"payload_parachute_open_altitude_m",0.}};
    Json result={{"format","polaris.resolved-run/3"},{"body_axes",body_axes_id},{"solver",solver},{"height_datum",datum},{"flight",f},{"detached_flight",df},
        {"launcher",{{"mass",m},{"wind",w},{"origin",State{lat,lon,alt+offset}},{"axis",State{std::cos(a)*std::cos(e),std::sin(a)*std::cos(e),-std::sin(e)}},
            {"rail",in.n("launch.rail_length")},{"upper_lug",in.position("structure.upper_lug",length)},{"lower_lug",in.position("structure.lower_lug",length)},{"area",f["area"]},{"cd",f["cd"]},{"reference_altitude",alt}}},
        {"surface",{{"mode",terrain=="GSI DEM"?"gsi":"flat"},{"altitude",ground}}},{"tipoff",tipoff?Json{{"frequency",40.},{"damping",1.}}:Json(nullptr)}};
    if(in.b("para.enabled")&&in.b("para.detailed_enabled"))result["recovery"]={{"enabled",true},{"canopy_mass",in.n("para.canopy_mass")},{"canopy_diameter",in.n("para.canopy_diameter")*.001},{"line_length",in.n("para.line_length")*.001},{"stiffness",in.n("para.line_stiffness")},{"damping",in.n("para.line_damping")},{"attachment",State{in.n("para.attachment_x")*.001,in.n("para.attachment_y")*.001,in.n("para.attachment_z")*.001}}};
    if(payload){
        result["payload_flight"]=component_flight;result["stage"]=stage;derive_first_stage(result);
        result["payload_ignition_delay_s"]=in.n("payload.ignition_delay");result["payload_separation_speed_m_s"]=in.n("payload.separation_speed");
        result["payload_parachute_timing_offset_s"]=in.n("payload.para.deployment_timing_offset");
        auto& payload_solver=result["solver"];// after the last new key of result: adding one moves its members
        payload_solver["payload_parachute_enabled"]=in.b("payload.para.enabled");
        auto pm=in.text("payload.para.mode");
        payload_solver["payload_parachute_mode"]=deployment_modes.at("payload")=="SIL"?"sil":pm=="Apogee"?"apogee":pm=="Off"?"off":altitude_mode(pm);
        payload_solver["payload_parachute_cds_m2"]=in.n("payload.para.cds");payload_solver["payload_parachute_inflation_time_s"]=in.n("payload.para.inflation_time");
        payload_solver["payload_parachute_timer_after_separation_s"]=in.n("payload.para.timer_after_separation");
        payload_solver["payload_parachute_open_altitude_m"]=in.n("payload.para.open_altitude");
    }
    set_control(schema,merged,Json::object(),result);read_run_config(result,tiles);return result;
}
}
