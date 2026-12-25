#include "Simulation/request.hpp"
#include "Simulation/landing_area.hpp"
#include "Simulation/fin_sets.hpp"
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
bool motor_file(const std::filesystem::path& path){auto type=path.extension().u8string();std::transform(type.begin(),type.end(),type.begin(),[](unsigned char c){return char(std::tolower(c));});return type==".eng";}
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
std::string read_text(const std::filesystem::path& path,const std::function<bool()>& cancel){
    std::ifstream stream(path,std::ios::binary);if(!stream)throw std::runtime_error("Cannot open CSV: "+path.u8string());
    std::string input;std::array<char,65536> chunk;while(stream){if(cancel&&cancel())throw Cancelled();stream.read(chunk.data(),chunk.size());input.append(chunk.data(),size_t(stream.gcount()));}if(stream.bad())throw std::runtime_error("Cannot read CSV: "+path.u8string());if(input.compare(0,3,"\xef\xbb\xbf")==0)input.erase(0,3);return input;
}
Rows parse_csv(const std::filesystem::path& path,const std::function<bool()>& cancel){
    const auto input=read_text(path,cancel);Rows rows;std::vector<std::string> row;std::string cell;bool quoted=false,closed=false;
    auto finish=[&](){row.push_back(trim(cell));cell.clear();closed=false;};
    auto newline=[&](){finish();bool blank=true;for(const auto& s:row)if(!s.empty())blank=false;if(!blank)rows.push_back(row);row.clear();};
    for(size_t i=0;i<input.size();++i){if(i%65536==0&&cancel&&cancel())throw Cancelled();char c=input[i];
        if(quoted){if(c=='"'){if(i+1<input.size()&&input[i+1]=='"'){cell+='"';++i;}else{quoted=false;closed=true;}}else cell+=c;}
        else if(c=='"'){if(!cell.empty()||closed)throw std::invalid_argument("Invalid CSV quote");quoted=true;}
        else if(c==',')finish();else if(c=='\r'||c=='\n'){if(c=='\r'&&i+1<input.size()&&input[i+1]=='\n')++i;newline();}
        else {if(closed&&c!=' '&&c!='\t')throw std::invalid_argument("Text after CSV quote");cell+=c;}
    }
    if(quoted)throw std::invalid_argument("Unterminated CSV quote");if(!cell.empty()||!row.empty()||closed)newline();
    if(rows.size()<3)throw std::invalid_argument("CSV needs a header and at least two rows");
    // A value without a column: a decimal comma would otherwise be read as a whole number.
    for(const auto& values:rows)for(size_t i=rows[0].size();i<values.size();++i)if(!values[i].empty())throw std::invalid_argument("CSV row longer than its header");return rows;
}
// A RASP motor file (.eng): ';' starts a comment, then one line of name, diameter [mm], length [mm], delays, propellant [kg], total [kg] and
// maker, then rows of time [s] and thrust [N]. The ignition at (0, 0) is not written there. The rows are given as those of a thrust CSV.
struct Motor {double propellant=0;Rows rows;};
Motor parse_motor(const std::filesystem::path& path,const std::function<bool()>& cancel){
    std::istringstream lines(read_text(path,cancel));std::string line;Motor motor;
    while(std::getline(lines,line,'\n')){
        std::istringstream words(line.substr(0,line.find(';')));std::vector<std::string> row;for(std::string word;words>>word;)row.push_back(word);if(row.empty())continue;
        if(motor.rows.empty()){if(row.size()<7)throw std::invalid_argument("Invalid motor file");motor.propellant=parse(row[4]);if(!(motor.propellant>0))throw std::invalid_argument("Invalid motor file");motor.rows={{"time[s]","thrust[N]"}};continue;}
        if(row.size()>=7)throw std::invalid_argument("Several motors in the motor file");if(row.size()!=2)throw std::invalid_argument("Invalid motor file");
        if(motor.rows.size()==1&&parse(row[0])>0)motor.rows.push_back({"0","0"});motor.rows.push_back(std::move(row));
    }
    if(motor.rows.size()<3)throw std::invalid_argument("Invalid motor file");return motor;
}
std::shared_ptr<const Rows> csv(const std::filesystem::path& path,const std::function<bool()>& cancel){
    struct Entry{uintmax_t size;std::filesystem::file_time_type modified;std::shared_ptr<const Rows> rows;size_t bytes;};
    static std::timed_mutex mutex;static std::map<std::filesystem::path,Entry> cache;static size_t retained=0;
    std::unique_lock<std::timed_mutex> lock(mutex,std::defer_lock);while(!lock.try_lock_for(std::chrono::milliseconds(20)))if(cancel&&cancel())throw Cancelled();if(cancel&&cancel())throw Cancelled();
    if(std::error_code failure;!std::filesystem::is_regular_file(path,failure))throw std::runtime_error("Cannot open CSV: "+path.u8string());
    auto key=std::filesystem::weakly_canonical(path);auto size=std::filesystem::file_size(key);auto modified=std::filesystem::last_write_time(key);auto hit=cache.find(key);
    if(hit!=cache.end()&&hit->second.size==size&&hit->second.modified==modified)return hit->second.rows;
    if(hit!=cache.end()){retained-=hit->second.bytes;cache.erase(hit);}auto rows=std::make_shared<const Rows>(motor_file(key)?parse_motor(key,cancel).rows:parse_csv(key,cancel));
    if(size!=std::filesystem::file_size(key)||modified!=std::filesystem::last_write_time(key))throw std::runtime_error("Input CSV changed while reading: "+path.u8string());
    size_t bytes=sizeof(Rows)+rows->capacity()*sizeof(Rows::value_type);for(const auto& row:*rows){bytes+=row.capacity()*sizeof(std::string);for(const auto& cell:row)bytes+=cell.capacity();}
    constexpr size_t budget=32*1024*1024;if(bytes<=budget){while(!cache.empty()&&(retained+bytes>budget||cache.size()>=16)){retained-=cache.begin()->second.bytes;cache.erase(cache.begin());}cache.emplace(key,Entry{size,modified,rows,bytes});retained+=bytes;}return rows;
}
Json array(const State& x){return Json(x);}
State cumulative(const State& t,const State& y){State v(t.size(),0);for(size_t i=1;i<t.size();++i)v[i]=v[i-1]+(y[i-1]+y[i])*.5*(t[i]-t[i-1]);return v;}
Json engine(const Input& in){
    double f0=in.n("prop.fuel_mass_before_burn"),f1=in.n("prop.fuel_mass_after_burn"),o0=in.n("prop.oxidizer_mass_before_burn"),o1=in.n("prop.oxidizer_mass_after_burn");
    // Either component may be unused (a solid motor has no oxidizer), but not both.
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
Json wind_field(const Input& in,double declination){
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
// The air of the flight: the wind, and the temperature [K] and pressure [Pa] of the launch point.
Json wind(const Input& in,double declination){
    auto result=wind_field(in,declination);
    result["air"]={{"altitude",in.n("launch.altitude")},{"temperature",in.n("atmosphere.temperature")+273.15},{"pressure",in.n("atmosphere.pressure")*100}};
    return result;
}
Json mass(const Input& in,const Json& eng,double length){
    auto mode=in.text("engine.type");if(mode!="Liquid"&&mode!="Solid"&&mode!="Hybrid")throw std::invalid_argument("Invalid engine mass definition");
    const bool tank=mode=="Liquid";double dry=in.n("structure.dry_mass"),cg=in.position("structure.dry_cg",length);
    double outer=in.m("prop.fuel_outer_diameter"),inner=in.m("prop.fuel_inner_diameter"),fuel_length=in.m("prop.fuel_length");if(inner>outer)throw std::invalid_argument("Fuel inner diameter exceeds outer diameter");
    double d2=outer*outer+inner*inner;
    const double fuel_cg=in.position("prop.fuel_cg",length);
    return {{"engine",eng},{"dry_mass",dry},{"dry_cg",cg},{"dry_inertia",State{in.n("structure.inertia_pitch"),in.n("structure.inertia_yaw"),in.n("structure.inertia_roll")}},
        {"fuel_cg",fuel_cg},{"fuel_port",tank?in.position("prop.fuel_tank_port",length):fuel_cg},{"oxidizer_filled_cg",in.position("prop.oxidizer_cg_filled",length)},{"oxidizer_port",in.position("prop.oxidizer_tank_port",length)},
        {"fuel_roll_unit",d2/8},{"fuel_pitch_unit",d2/16+fuel_length*fuel_length/12},{"exit_diameter",in.m("engine.nozzle_exit_diameter")},
        {"includes_fuel",!tank},{"payload_mass",0.},{"payload_cg",cg}};
}
std::string altitude_mode(std::string mode){if(mode=="Timer")return "timer";if(mode=="Absolute Altitude"||mode=="Altitude")return "absolute_altitude";throw std::invalid_argument("Invalid altitude trigger mode");}
}
namespace {
Json table(const State& knots,const State& values){return {{"knots",knots},{"values",values}};}
// Lateral motion along X (yaw) and Y (pitch): what sets of two fins add to the mean slope and to its moment.
struct Directional {double slope=0,moment=0;};
Directional directional(const Json& body,int axis,double mach,bool payload_only=false){
    Directional r;if(auto sets=body.find("fin_asymmetry");sets!=body.end())for(const auto& q:*sets){if(payload_only&&!q.at("payload").get<bool>())continue;
        const double d=(axis?1:-1)*read_curve(q.at("cna")).at(mach)*std::cos(2*q.at("azimuth_rad").get<double>());r.slope+=d;r.moment+=d*q.at("cp").get<double>();}return r;
}
constexpr std::pair<const char*,int> damping_axes[]={{"cmq",1},{"cnr",0}};
// The payload as a part of the body it stands on. Slopes, moments and second moments are per dynamic pressure [m^2, m^3, m^4].
struct Carried {
    const Json& body;double mount,cg,area,length;Curve cna,cp;
    Carried(const Json& payload,double at):body(payload),mount(at),cg(at+payload.at("mass").at("dry_cg").get<double>()),area(payload.at("area")),length(payload.at("length")),cna(read_curve(payload.at("cna"))),cp(read_curve(payload.at("cp"))){}
    double slope(int axis,double m) const {return (cna.at(m)+directional(body,axis,m).slope)*area;}
    double moment(int axis,double m) const {const auto d=directional(body,axis,m);const double n=cna.at(m);return (n*(mount+cp.at(m))+d.slope*mount+d.moment)*area;}
    // The damping coefficients of the payload refer to its own CG.
    double second(const char* key,int axis,double m,double about) const {const double r=slope(axis,m),shift=cg-about;return -read_curve(body.at(key)).at(m)*area*length*length/2+2*shift*(moment(axis,m)-r*cg)+r*shift*shift;}
    double roll(double m) const {return read_curve(body.at("clp")).at(m)*area*length*length;}
};
}
void derive_first_stage(Json& model){
    if(!model.contains("stage"))return;
    const auto& stage=model.at("stage");const auto& payload=model.at("payload_flight");const auto& pm=payload.at("mass");auto& detached=model["detached_flight"];const auto& whole=model.at("flight");
    const double mount=stage.at("mount"),length=whole.at("length"),area=whole.at("area");
    const bool exposed=stage.at("exposed"),shaped=stage.at("shape_cna");
    // Mass: the dry payload is taken out of the dry whole vehicle. Each dry mass follows the propellant rule of its own engine.
    struct Body{double mass,cg;State inertia;};
    auto remove=[&](const Body& a,const Body& b){
        Body r;r.mass=a.mass-b.mass;if(!(r.mass>0))throw std::invalid_argument("#LOC_Input_StageMass");
        r.cg=(a.mass*a.cg-b.mass*b.cg)/r.mass;const double shift=b.mass*(b.cg-a.cg)*(b.cg-a.cg)+r.mass*(r.cg-a.cg)*(r.cg-a.cg);
        for(size_t i=0;i<3;++i){r.inertia.push_back(a.inertia[i]-b.inertia[i]-(i<2?shift:0));if(!(r.inertia[i]>0))throw std::invalid_argument("#LOC_Input_StageMass");}
        if(r.cg<0||r.cg>length)throw std::invalid_argument("#LOC_Input_StageMass");
        return r;
    };
    const Body total{stage.at("dry_mass"),stage.at("dry_cg"),stage.at("dry_inertia").get<State>()},left=remove(total,{pm.at("dry_mass"),mount+pm.at("dry_cg").get<double>(),pm.at("dry_inertia").get<State>()});
    auto store=[](Json& m,const Body& b){m["dry_mass"]=b.mass;m["dry_cg"]=b.cg;m["dry_inertia"]=b.inertia;};
    const auto initial=read_mass_model(pm)->at(-1.);
    for(const char* branch:{"launcher","flight"}){auto& m=model[branch]["mass"];store(m,left);m["payload_mass"]=initial.mass;m["payload_cg"]=mount+initial.cg;m["payload_inertia"]=initial.inertia;}
    store(detached["mass"],left);
    const auto& me=detached["mass"];
    if(!(left.mass-(me.at("includes_fuel").get<bool>()?me.at("engine").at("initial_fuel").get<double>():0)>0))throw std::invalid_argument("#LOC_Input_StageMass");
    // Aerodynamics: a payload that is the front of the vehicle leaves the outer shape, and the remaining front is a flat face. One inside changes nothing.
    std::optional<Carried> own;if(exposed)own.emplace(payload,mount);
    const Curve all_cd=read_curve(whole.at("cd")),all_cna=read_curve(whole.at("cna")),all_cp=read_curve(whole.at("cp"));
    std::set<double> knots;for(int i=0;i<=100;++i)knots.insert(i*.05);
    auto collect=[&](const Json& body,std::initializer_list<const char*> keys){for(const char* key:keys)if(const auto& q=body.at(key);q.is_object())for(const auto& x:q.at("knots"))knots.insert(x.get<double>());};
    bool tables=false;for(const char* key:{"clp","cmq","cnr"})tables|=whole.at(key).is_object()||(exposed&&payload.at(key).is_object());
    collect(whole,{"cd","cna","cp","clp","cmq","cnr"});if(exposed)collect(payload,{"cd","cna","cp","clp","cmq","cnr"});
    const State mach(knots.begin(),knots.end());
    // Its own fins, about its own CG.
    Json asymmetry=Json::array();if(whole.contains("fin_asymmetry"))for(auto q:whole.at("fin_asymmetry"))if(!q.at("payload").get<bool>()){q["arm"]=q.at("cp").get<double>()-left.cg;asymmetry.push_back(std::move(q));}
    if(exposed){
        const Curve own_cd=read_curve(payload.at("cd"));const double share=own->area/area,face=stage.at("face");State cd,cna,cp;std::optional<Curve> correction;if(stage.contains("cd_correction"))correction=read_curve(stage.at("cd_correction"));
        std::vector<FinAsymmetry> sets;for(const auto& q:asymmetry){const double twice=2*q.at("azimuth_rad").get<double>();sets.push_back({read_curve(q.at("cna")),q.at("cp"),0,std::cos(twice),std::sin(twice)});}
        for(double m:mach){
            const double w=all_cna.at(m),wp=all_cp.at(m),r=own->cna.at(m)*share;
            double n=w-r,d=all_cd.at(m)-(own_cd.at(m)*share-base_drag(m)*face)+front_drag(m)*face+(correction?correction->at(m):0);
            // A first stage without fins keeps no lift: a remainder within 1% of the whole is the rounding of the inputs. A shape has none.
            if(std::abs(n)<=(shaped?1e-9:.01)*w)n=0;
            if((!shaped&&(n<0||directional_cp(n,0,sets,m).least_cna<-.01*w))||d<0)throw std::invalid_argument("#LOC_Input_StageAero");
            cd.push_back(d);cna.push_back(n);cp.push_back(n!=0?(w*wp-r*(mount+own->cp.at(m)))/n:wp);
        }
        detached["cd"]=table(mach,cd);detached["cna"]=table(mach,cna);detached["cp"]=table(mach,cp);
    }
    // Damping: -C*S*L^2/2 is the second moment of the lift slope about the dry CG. It is moved to the dry CG of the whole vehicle, the removed part
    // is taken out, and the rest is moved to the dry CG of the first stage. Inputs without damping leave none.
    const double scale=area*length*length;auto store_curve=[&](const char* key,auto&& value){if(!tables){detached[key]=value(0.);return;}State v;for(double m:mach)v.push_back(value(m));detached[key]=table(mach,v);};
    for(const auto& [key,axis]:damping_axes){const Curve given=read_curve(whole.at(key));store_curve(key,[&,key=key,axis=axis](double m){
        const auto d=directional(whole,axis,m);const double n=all_cna.at(m),w=(n+d.slope)*area,moment=(n*all_cp.at(m)+d.moment)*area,r=own?own->slope(axis,m):0,removed=own?own->moment(axis,m):0;
        const double rest=-given.at(m)*scale/2-(own?own->second(key,axis,m,total.cg):0),moved=rest+2*(total.cg-left.cg)*(moment-removed-(w-r)*total.cg)+(w-r)*(total.cg-left.cg)*(total.cg-left.cg);
        return std::min(0.,-2*moved/scale);});}
    const Curve roll=read_curve(whole.at("clp"));store_curve("clp",[&](double m){return std::min(0.,roll.at(m)-(own?own->roll(m)/scale:0));});
    detached["fin_asymmetry"]=std::move(asymmetry);
    if(whole.contains("jet_relief"))detached["jet_relief"]=whole.at("jet_relief");
}
namespace {
State shape_knots(){State m;for(int i=0;i<=100;++i)m.push_back(i*.05);return m;}
// The parts of a body's lift as entered: its own nose and tail, and its fins.
struct Slopes {
    BodyShape shape;std::vector<SlopePart> parts;std::vector<FinSlope> fins;double length;// length: of the damping coefficients
    Slopes(BodyShape b,double reference):shape(std::move(b)),parts(body_slopes(shape)),length(reference){for(size_t i=0;i<shape.fins.size();++i)fins.push_back(fin_slope(shape,i));}
    static double factor(const FinSlope& f,int axis){return f.count==2&&axis>=0?1+(axis?1:-1)*std::cos(2*f.azimuth):1;}
    // Sum of slope*(position-about)^power; axis -1: mean over the directions.
    double sum(double m,int power,double about,int axis=-1) const {double r=0;auto add=[&](double n,double x){r+=n*std::pow(x-about,power);};for(const auto& p:parts)add(p.cna,p.cp);for(const auto& f:fins)add(f.cna(m)*factor(f,axis),f.cp());return r;}
    double roll(double m) const {double r=0;for(const auto& f:fins)r+=shape_roll_damping(shape,f,length)*f.cna(m)/f.cna(0);return r;}
};
// The coefficients of a flight that its shape gives. `carried`: the payload that stands on it, already resolved; `upper`: its shape when it is known too.
void shape_coefficients(Json& flight,const ShapeUse& use,const BodyShape& shape,double length,double cg,double exit_diameter,const Carried* carried,const BodyShape* upper,double face){
    const Slopes own(shape,length);const State mach=shape_knots();const double area=shape.area();State cd,cna,cp,clp,cmq,cnr,relief;
    std::optional<Curve> top;if(carried)top=read_curve(carried->body.at("cd"));
    for(double m:mach){
        double n=own.sum(m,0,0),moment=own.sum(m,1,0),roll=own.roll(m);if(carried){const double c=carried->cna.at(m)*carried->area/area;n+=c;moment+=c*(carried->mount+carried->cp.at(m));roll+=carried->roll(m)/(area*length*length);}
        if(n<-1e-9&&(use.cna||use.cp))throw std::invalid_argument(std::string(input_error_prefix)+"structure.tail_diameter");
        cna.push_back(n);cp.push_back(std::abs(n)>1e-9?moment/n:length/2);clp.push_back(std::min(0.,roll));
        for(const auto& [key,axis]:damping_axes)(axis?cmq:cnr).push_back(std::min(0.,-2*(own.sum(m,2,cg,axis)+(carried?carried->second(key,axis,m,cg)/area:0))/(length*length)));
        cd.push_back(carried&&!upper?shape_drag(shape,nullptr,m)-front_drag(m)*face+top->at(m)*carried->area/area-base_drag(m)*face:shape_drag(shape,upper,m));
        const double end=shape.end_diameter()/shape.diameter,exit=exit_diameter/shape.diameter;relief.push_back(nozzle_relief(end*end,exit*exit,m));
    }
    if(use.cna)flight["cna"]=table(mach,cna);if(use.cp)flight["cp"]=table(mach,cp);if(use.damping){flight["clp"]=table(mach,clp);flight["cmq"]=table(mach,cmq);flight["cnr"]=table(mach,cnr);}
    if(use.cd){flight["cd"]=table(mach,cd);if(exit_diameter>0)flight["jet_relief"]=table(mach,relief);}flight["shape"]=use.any();
}
// The fins of a body: the direction-dependent part of sets of two, and the sets that are control fins (their angles follow in set_control).
void fin_models(Json& flight,const Json& state,const BodyShape& shape,bool payload,double cg){
    flight["fin_asymmetry"]=Json::array();flight["control_fins"]=Json::array();const auto sets=fin_sets(state,payload);
    State mach;for(int i=0;i<=18;++i)mach.push_back(i*.05);// constant above
    for(size_t i=0;i<shape.fins.size();++i){const auto& fin_shape=shape.fins[i];const auto fin=fin_slope(shape,i);State set,one;for(double m:mach){set.push_back(fin.cna(m));one.push_back(set.back()*2/fin.count);}
        if(fin.count==2)flight["fin_asymmetry"].push_back({{"payload",payload},{"cna",table(mach,set)},{"cp",fin.cp()},{"arm",fin.cp()-cg},{"azimuth_rad",fin.azimuth}});
        const auto& entry=(*sets)[fin_shape.entry];if(!fin_value(entry,"control").get<bool>())continue;
        State azimuths;for(int k=0;k<fin.count;++k)azimuths.push_back(fin.azimuth+k*(2*pi/fin.count));
        flight["control_fins"].push_back({{"payload",payload},{"set",entry.at("id")},{"area",shape.area()},{"cna",table(mach,one)},{"cp",fin.cp()},{"radius",fin_cp_radius(fin.numbers)},{"azimuths_rad",azimuths}});}
}
void check_directions(const Json& flight,const std::string& prefix,bool file){
    std::vector<FinAsymmetry> sets;std::set<double> knots={0,shape_mach_limit};const Curve cna=read_curve(flight.at("cna"));knots.insert(cna.knots.begin(),cna.knots.end());
    for(const auto& q:flight.at("fin_asymmetry")){const double twice=2*q.at("azimuth_rad").get<double>();sets.push_back({read_curve(q.at("cna")),0,0,std::cos(twice),std::sin(twice)});}
    if(!sets.empty())for(double m:knots)if(directional_cp(cna.at(m),0,sets,m).least_cna<-1e-9*std::abs(cna.at(m)))throw std::invalid_argument(input_error_prefix+prefix+(file?"aero.cna_file":"aero.const_cna"));
}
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
const std::vector<ControlAngle>& control_angles(){static const std::vector<ControlAngle> angles={{"control.tvc_x","tvc_x_deg"},{"control.tvc_y","tvc_y_deg"},{"payload.control.tvc_x","payload_tvc_x_deg"},{"payload.control.tvc_y","payload_tvc_y_deg"}};return angles;}
bool payload_angle(const ControlAngle& angle){return std::string_view(angle.key).find("payload.")==0;}
bool control_angle_fitted(const ControlAngle& angle,const Json& state){
    // The payload gimbal turns the thrust of the payload engine.
    const bool payload=payload_angle(angle);return (!payload||(state.value("payload.enabled",false)&&state.value("payload.engine.enabled",false)))&&state.value(payload?"payload.control.tvc_enabled":"control.tvc_enabled",false);
}
bool control_angle_active(const ControlAngle& angle,const Json& state){
    return control_angle_fitted(angle,state)&&!sil_use(state).targets[(payload_angle(angle)?SilPayloadTvcX:SilTvcX)+(std::string_view(angle.key).back()-'x')];
}
const ControlAngle* control_angle(const std::string& key){for(const auto& angle:control_angles())if(key==angle.key)return &angle;return nullptr;}
std::vector<FinAngle> fin_angles(const Json& state){
    std::vector<FinAngle> result;
    for(bool payload:{false,true}){if(payload&&!state.value("payload.enabled",false))continue;const auto sets=fin_sets(state,payload);
        for(const auto& set:*sets){if(!fin_value(set,"control").get<bool>())continue;const auto id=set.at("id").get<std::string>();
            for(int i=1;i<=fin_count(set);++i){const auto n=std::to_string(i);result.push_back({payload,id,i,fin_key(payload,id,"angle_"+n),fin_key(payload,id,"angle_width"),std::string(payload?"payload_":"")+id+"_fin_"+n+"_deg"});}}}
    return result;
}
bool fin_angle_active(const FinAngle& fin,const Json& state){return !sil_use(state).drives(fin.payload,fin.set,fin.index);}
void set_control(const StateSchema& schema,const Json& state,const Json& samples,Json& model){
    Input in{schema,state,{},{}};auto value=[&](const char* sample,const char* key){auto found=samples.find(sample);return found==samples.end()?in.n(key):found->get<double>();};
    auto direction=[](double x,double y){x=std::tan(x*(pi/180));y=std::tan(y*(pi/180));double length=std::sqrt(1+x*x+y*y);return Vec3{x/length,y/length,1/length};};
    auto axis=direction(value("thrust_tilt_x_deg","engine.thrust_tilt_x"),value("thrust_tilt_y_deg","engine.thrust_tilt_y"));
    Vec3 point={value("thrust_offset_x_mm","engine.thrust_offset_x")*.001,value("thrust_offset_y_mm","engine.thrust_offset_y")*.001,0};
    std::map<std::pair<bool,std::string>,State> angles;for(const auto& fin:fin_angles(state)){auto found=samples.find(fin.sample);angles[{fin.payload,fin.set}].push_back(fin_angle_active(fin,state)&&found!=samples.end()?found->get<double>():setting_number(schema,state,fin.key));}
    for(const char* branch:{"flight","detached_flight","payload_flight"})if(auto flight=model.find(branch);flight!=model.end()&&flight->is_object()&&flight->contains("control_fins"))for(auto& set:flight->at("control_fins"))set["angles_deg"]=angles.at({set.at("payload").get<bool>(),set.at("set").get<std::string>()});
    // With TVC the line above is the one at zero gimbal angles. The angle entered for an axis or a fin that a SIL program moves is the one before its first command.
    auto gimbal=[&](bool payload){State result;for(const auto& angle:control_angles())if(payload_angle(angle)==payload)result.push_back(!control_angle_fitted(angle,state)?0.:control_angle_active(angle,state)?value(angle.sample,angle.key):in.n(angle.key));return result;};
    const bool tvc=state.value("control.tvc_enabled",false);
    for(const char* branch:{"flight","detached_flight"}){auto& flight=model[branch];flight["thrust_axis"]=State(axis.begin(),axis.end());flight["thrust_point"]=State(point.begin(),point.end());if(tvc)flight["gimbal"]={{"pivot",in.position("control.tvc_pivot",in.m("structure.length"))},{"axis",flight["thrust_axis"]},{"point",flight["thrust_point"]},{"angles_deg",gimbal(false)}};}
    if(auto payload=model.find("payload_flight");payload!=model.end()&&payload->is_object()&&payload->contains("gimbal"))(*payload)["gimbal"]["angles_deg"]=gimbal(true);
}
Json resolve_wind(const StateSchema& schema,const Json& state,double declination){auto active=effective_simulation_state(schema,state);return wind(Input{schema,active,std::filesystem::current_path()},declination);}
double motor_propellant(const std::filesystem::path& path){return parse_motor(path,{}).propellant;}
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
        // A solid motor has no oxidizer. A liquid fuel is in a tank like the oxidizer, the others are grains.
        const auto type=value(prefix+"engine.type");
        if(type=="Solid")for(const char* key:{"oxidizer_mass_before_burn","oxidizer_mass_after_burn","oxidizer_cg_filled","oxidizer_cg_filled_base","oxidizer_tank_port","oxidizer_tank_port_base"})reset(prefix+"prop."+key);
        if(type=="Liquid")for(const char* key:{"fuel_outer_diameter","fuel_inner_diameter","fuel_length"})reset(prefix+"prop."+key);
        else for(const char* key:{"fuel_tank_port","fuel_tank_port_base"})reset(prefix+"prop."+key);
    };
    propulsion("");
    if(!enabled("para.enabled"))resetPrefix("para.","para.enabled");
    else {
        auto modes=parachute_deployment_modes(result);
        if(modes.at("main")!="Timer")reset("para.first_timer_after_ignition");
        if(modes.at("main")=="SIL")reset("para.first_deployment_timing_offset");
        if(!enabled("para.second_enabled"))resetPrefix("para.second_","para.second_enabled");
        else if(modes.at("second")=="SIL"){reset("para.second_timer_after_first_deploy");reset("para.second_open_altitude");reset("para.second_deployment_timing_offset");}
        else if(value("para.second_mode")=="Timer")reset("para.second_open_altitude");
        else reset("para.second_timer_after_first_deploy");
    }
    auto gimbal=[&](const std::string& prefix,int first){
        if(!enabled(prefix+"tvc_enabled"))resetPrefix(prefix+"tvc_",prefix+"tvc_enabled");
        for(const char* axis:{"x","y"})if(!use.targets[first+(*axis-'x')])for(const char* servo:{"tvc_servo_neutral_","tvc_servo_ratio_"})reset(prefix+servo+axis);
        if(!use.targets[first]&&!use.targets[first+1])for(const char* key:{"tvc_max_angle","tvc_max_rate"})reset(prefix+key);
    };
    gimbal("control.",SilTvcX);
    // Fin sets: the servo of a set no program moves and the angles of a set that is no control fin are not used.
    auto control_fins=[&](bool payload){
        auto sets=*fin_sets(result,payload);const bool shape=shape_use(result,payload).any();bool changed=false;auto unused=[&](Json& set,const std::string& field){changed|=set.erase(field)>0;};
        for(auto& set:sets){const auto id=set.at("id").get<std::string>();const bool on=fin_value(set,"control").get<bool>();const int count=fin_count(set);bool driven=false;
            for(int i=1;i<=8;++i){const bool moved=on&&i<=count&&use.drives(payload,id,i);driven|=moved;if(!on||i>count)unused(set,"angle_"+std::to_string(i));}
            if(!driven)for(const char* key:{"servo_neutral","servo_ratio","max_angle","max_rate"})unused(set,key);if(!on)unused(set,"angle_width");
            unused(set,fin_value(set,"trailing_mode")=="angle"?"trailing":"trailing_angle");
            if(!shape&&!fin_used(set))for(const char* key:{"thickness","position","position_base","root","tip","trailing_mode","trailing","trailing_angle","span","azimuth"})unused(set,key);}
        if(changed)result[fin_list_key(payload)]=sets.dump();
    };
    auto aerodynamics=[&](const std::string& prefix){
        const auto shape=shape_use(result,!prefix.empty());if(!shape.any())for(const char* key:{"nose_shape","nose_length"})reset(prefix+"structure."+key);
        for(auto [kind,used]:{std::pair{std::string("cd"),shape.cd},{std::string("cna"),shape.cna},{std::string("cp"),shape.cp}})if(used){reset(prefix+"aero.const_"+kind);reset(prefix+"aero."+kind+"_file");}
        if(shape.cp)reset(prefix+"aero.const_cp_base");if(shape.damping)for(const char* key:{"clp","cmq","cnr"})reset(prefix+"aero."+key);
    };
    control_fins(false);aerodynamics("");
    if(!enabled("payload.enabled"))resetPrefix("payload.","payload.enabled");
    else {
        control_fins(true);aerodynamics("payload.");
        // The payload gimbal needs the payload engine.
        if(!enabled("payload.engine.enabled"))reset("payload.control.tvc_enabled");
        gimbal("payload.control.",SilPayloadTvcX);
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
            if(!enabled("payload.para.second_enabled"))resetPrefix("payload.para.second_","payload.para.second_enabled");
            else reset(value("payload.para.second_mode")=="Timer"?"payload.para.second_open_altitude":"payload.para.second_timer_after_first_deploy");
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
    landing_zones(state);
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
    const auto shape_use_whole=shape_use(merged,false),shape_use_payload=shape_use(merged,true);std::optional<BodyShape> payload_shape;std::optional<Carried> carried;double face=0;bool exposed=false;
    auto coefficients=[](Json& flight,const ShapeUse& shape,const Input& view,double body_length){// Those the shape does not give.
        for(auto [key,given]:{std::pair{"cd",shape.cd},{"cna",shape.cna},{"cp",shape.cp}})if(!given)flight[key]=coefficient(view,key,body_length);if(!shape.damping)for(const char* key:{"clp","cmq","cnr"})flight[key]=-view.n(std::string("aero.")+key);};
    if(payload)try{
        Json local=merged;
        for(auto it=merged.begin();it!=merged.end();++it)if(it.key().rfind("payload.",0)==0&&schema.has_field(it.key().substr(8)))local[it.key().substr(8)]=it.value();
        Input child{schema,local,in.base,cancel};double pl=child.m("structure.length"),pd=child.m("structure.diameter");positive(pl,"payload length");positive(pd,"payload diameter");
        Json pe;
        if(in.b("payload.engine.enabled")){
            if(child.m("prop.fuel_length")>pl||child.m("prop.fuel_outer_diameter")>pd||child.m("engine.nozzle_exit_diameter")>pd)throw std::invalid_argument("Payload propulsion geometry exceeds body dimensions");
            pe=engine(child);
        }
        else {pe=eng;for(const char* key:{"thrust","mass_flow_weight","fuel_rate","oxidizer_rate","cumulative_fuel","cumulative_oxidizer"})pe[key]=State{0,0};pe["times"]=State{0,1};for(const char* key:{"initial_fuel","final_fuel","initial_oxidizer","final_oxidizer","exit_area"})pe[key]=0.;pe["altitude_correction"]=false;pe["enabled"]=false;local["engine.type"]="Liquid";for(const char* key:{"prop.fuel_cg","prop.fuel_tank_port","prop.oxidizer_cg_filled","prop.oxidizer_tank_port"}){local[key]="0";local[std::string(key)+"_base"]="Tail";}for(const char* key:{"prop.fuel_outer_diameter","prop.fuel_inner_diameter","prop.fuel_length","engine.nozzle_exit_diameter"})local[key]="0";}
        auto cm=mass(child,pe,pl);double mount=payload_mount=in.position("payload.mount_position",length);
        // A payload that reaches the tip of the vehicle is its front; a shorter one is inside.
        if(mount+pl>length*1.001)throw std::invalid_argument("#LOC_Input_PayloadFront");exposed=mount+pl>=length*.99;
        if(!exposed&&pd>diameter)throw std::invalid_argument("#LOC_Input_PayloadInsideFairing");
        payload_shape=body_shape(schema,merged,true,pl,shape_use_payload.any());const double payload_cg=cm.at("dry_cg");
        component_flight={{"mass",cm},{"wind",w},{"area",pi*pd*pd/4},{"length",pl},{"reference_altitude",alt}};
        fin_models(component_flight,merged,*payload_shape,true,payload_cg);
        if(shape_use_payload.any())shape_coefficients(component_flight,shape_use_payload,*payload_shape,pl,payload_cg,child.m("engine.nozzle_exit_diameter"),nullptr,nullptr,0);
        coefficients(component_flight,shape_use_payload,child,pl);if(!shape_use_payload.cna)check_directions(component_flight,"payload.",in.text("payload.aero.cna_source")=="File");
        stage={{"dry_mass",m.at("dry_mass")},{"dry_cg",m.at("dry_cg")},{"dry_inertia",m.at("dry_inertia")},{"mount",mount},{"exposed",exposed},{"shape_cna",shape_use_whole.cna}};
        if(exposed){
            // The flat face the payload leaves, and the part of its base that stood on it.
            const double front=in.m("structure.nose_diameter");if(!(front>0)||front>diameter)throw std::invalid_argument(std::string(input_error_prefix)+"structure.nose_diameter");
            const double covered=std::min(front,payload_shape->end_diameter())/diameter;stage["face"]=face=covered*covered;
        }
        // The payload thrust axis and line take the same inputs as the vehicle, read through the payload view (zero while its engine is off).
        double payload_tilt_x=std::tan(child.n("engine.thrust_tilt_x")*(pi/180)),payload_tilt_y=std::tan(child.n("engine.thrust_tilt_y")*(pi/180)),payload_tilt=std::sqrt(1+payload_tilt_x*payload_tilt_x+payload_tilt_y*payload_tilt_y);
        component_flight["thrust_axis"]=State{payload_tilt_x/payload_tilt,payload_tilt_y/payload_tilt,1/payload_tilt};component_flight["thrust_point"]=State{child.n("engine.thrust_offset_x")*.001,child.n("engine.thrust_offset_y")*.001,0};
        // The payload gimbal turns that line about its pivot on the payload axis; set_control gives its angles.
        if(in.b("payload.engine.enabled")&&child.b("control.tvc_enabled"))component_flight["gimbal"]={{"pivot",child.position("control.tvc_pivot",pl)},{"axis",component_flight["thrust_axis"]},{"point",component_flight["thrust_point"]},{"angles_deg",State{0.,0.}}};
    }catch(const std::invalid_argument& error){
        // The payload is read through an unprefixed view (payload.X -> X); name the payload field the user edits in the message.
        std::string text=error.what();auto colon=text.rfind(": ");if(colon!=std::string::npos&&schema.has_field("payload."+text.substr(colon+2)))text.insert(colon+2,"payload.");throw std::invalid_argument(text);
    }
    Json f={{"mass",m},{"wind",w},{"area",pi*(diameter*diameter)/4},{"length",length},{"reference_altitude",alt}};
    const double dry_cg=m.at("dry_cg");const auto shape=body_shape(schema,merged,false,exposed?payload_mount:length,shape_use_whole.any());fin_models(f,merged,shape,false,dry_cg);if(exposed)carried.emplace(component_flight,payload_mount);
    // Until the separation the fins of a payload that is the front work on the whole vehicle; those of one inside meet no flow.
    auto whole_fins=[&](Json& flight){if(!exposed)return;const double share=carried->area/f.at("area").get<double>();
        for(auto set:component_flight.at("control_fins")){set["cp"]=payload_mount+set.at("cp").get<double>();flight["control_fins"].push_back(std::move(set));}
        for(auto set:component_flight.at("fin_asymmetry")){set["cp"]=payload_mount+set.at("cp").get<double>();set["arm"]=set.at("cp").get<double>()-dry_cg;for(auto& v:set["cna"]["values"])v=v.get<double>()*share;flight["fin_asymmetry"].push_back(std::move(set));}};
    if(shape_use_whole.any()){
        const bool both=exposed&&shape_use_whole.cd&&shape_use_payload.cd;shape_coefficients(f,shape_use_whole,shape,length,dry_cg,in.m("engine.nozzle_exit_diameter"),carried?&*carried:nullptr,both?&*payload_shape:nullptr,face);
        // Skin friction depends on the length of the whole: the first stage gets the drag of its own shape.
        if(both){State mach=shape_knots(),difference;const Curve whole=read_curve(f.at("cd")),top=read_curve(component_flight.at("cd"));for(double x:mach)difference.push_back(shape_drag(shape,nullptr,x)-(whole.at(x)-top.at(x)*carried->area/shape.area()+(base_drag(x)+front_drag(x))*face));stage["cd_correction"]=table(mach,difference);}
    }
    coefficients(f,shape_use_whole,in,length);
    auto df=f;df["mass"]=dm;whole_fins(f);if(!shape_use_whole.cna)check_directions(f,"",in.text("aero.cna_source")=="File");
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
    if(payload){
        result["payload_flight"]=component_flight;result["stage"]=stage;derive_first_stage(result);
        result["payload_ignition_delay_s"]=in.n("payload.ignition_delay");result["payload_separation_velocity_m_s"]=State{in.n("payload.separation_velocity_x"),in.n("payload.separation_velocity_y"),in.n("payload.separation_velocity_z")};
        result["payload_parachute_timing_offset_s"]=in.n("payload.para.deployment_timing_offset");
        auto& payload_solver=result["solver"];// after the last new key of result: adding one moves its members
        payload_solver["payload_parachute_enabled"]=in.b("payload.para.enabled");
        auto pm=in.text("payload.para.mode");
        payload_solver["payload_parachute_mode"]=deployment_modes.at("payload")=="SIL"?"sil":pm=="Apogee"?"apogee":pm=="Off"?"off":altitude_mode(pm);
        payload_solver["payload_parachute_cds_m2"]=in.n("payload.para.cds");payload_solver["payload_parachute_inflation_time_s"]=in.n("payload.para.inflation_time");
        payload_solver["payload_parachute_timer_after_separation_s"]=in.n("payload.para.timer_after_separation");
        payload_solver["payload_parachute_open_altitude_m"]=in.n("payload.para.open_altitude");
        payload_solver["payload_second_parachute_enabled"]=in.b("payload.para.enabled")&&in.b("payload.para.second_enabled");
        payload_solver["payload_second_parachute_mode"]=altitude_mode(in.text("payload.para.second_mode"));
        for(auto [name,key]:{std::pair{"cds_m2","cds"},{"timer_after_first_s","timer_after_first_deploy"},{"open_altitude_m","open_altitude"},{"inflation_time_s","inflation_time"},{"deployment_timing_offset_s","deployment_timing_offset"}})
            payload_solver[std::string("payload_second_parachute_")+name]=in.n(std::string("payload.para.second_")+key);
    }
    if(f.contains("jet_relief"))result["launcher"]["jet_relief"]=f.at("jet_relief");
    set_control(schema,merged,Json::object(),result);read_run_config(result,tiles);return result;
}
BodySummary body_summary(const StateSchema& schema,const Json& state,bool payload,bool shape){
    // Only what the mass and the aerodynamics of the body need; the other inputs keep their defaults.
    Json input=schema.defaults(local_datetime(),"");auto body=[](const std::string& key){for(const char* prefix:{"structure.","aero.","engine.","prop."})if(key.rfind(prefix,0)==0)return true;return false;};
    const bool stack=!payload&&state.at("payload.enabled")==true;
    for(auto it=state.begin();it!=state.end();++it){if(!schema.has_field(it.key()))continue;const bool part=it.key().rfind("payload.",0)==0;const auto key=part?it.key().substr(8):it.key();
        if(payload){if(part&&body(key))input[key]=it.value();}else if(body(key)||(part&&stack&&(key.rfind("control.",0)!=0&&key.rfind("para.",0)!=0)))input[it.key()]=it.value();}
    input["wind.enabled"]=false;input["para.enabled"]=false;input["sim.mode"]="Single";input["launch.magnetic_declination_mode"]="Off";input["terrain.model"]="Absolute 0 m";input["structure.tipoff_enabled"]=false;
    input["launch.rail_length"]=10;for(const char* lug:{"structure.upper_lug","structure.lower_lug"}){input[lug]=0;input[std::string(lug)+"_base"]=lug[10]=='u'?"Nose":"Tail";}
    // The CG at launch does not depend on the thrust curve. A body without a motor gets a negligible one.
    for(const std::string prefix:{"","payload."}){
        if(!prefix.empty()&&!stack)continue;input[prefix+"engine.thrust_source"]="Constant";input[prefix+"engine.const_thrust"]=1;input[prefix+"engine.burn_time"]=1;input[prefix+"engine.altitude_correction"]=false;
        const bool off=(payload||!prefix.empty())&&state.at("payload.engine.enabled")!=true;double used=0;if(!off)for(const char* kind:{"fuel","oxidizer"})if(kind[0]!='o'||input.at(prefix+"engine.type")!="Solid")used+=schema.numeric_value(prefix+"prop."+kind+"_mass_before_burn",input.at(prefix+"prop."+kind+"_mass_before_burn"))-schema.numeric_value(prefix+"prop."+kind+"_mass_after_burn",input.at(prefix+"prop."+kind+"_mass_after_burn"));
        if(prefix.empty()&&!(used>0)){for(auto it=schema.fields().begin();it!=schema.fields().end();++it)if(it.key().rfind("prop.",0)==0)input[it.key()]=it.value().at("default");input["engine.type"]="Liquid";input["prop.fuel_mass_before_burn"]=1e-9;}}
    if(payload)input["payload.enabled"]=false;
    if(shape)for(const std::string prefix:{"","payload."}){for(const char* key:{"cd","cna","cp","damping"})input[prefix+"aero."+key+"_source"]="Shape";for(const char* key:{"pitch","yaw","roll"})input[prefix+"structure.inertia_"+key]=prefix.empty()?1e5:1e-3;}
    const auto config=read_run_config(resolve_gui_state(schema,input,{{"format","polaris.environment/1"},{"height_datum",nullptr}}));const auto& flight=*config.flight;constexpr double mach=BodySummary::mach;
    BodySummary r;r.length=flight.length;r.cg=flight.mass->at(-1.).cg;r.cp=flight.reported_cp(mach);r.cd=flight.cd.at(mach);r.clp=-flight.clp.at(mach);r.cmq=-flight.cmq.at(mach);r.cnr=-flight.cnr.at(mach);
    const double cna=flight.cna.at(mach),moment=cna*flight.cp.at(mach);double dx=0,mx=0;for(const auto& set:flight.asymmetry){dx+=set.xx(mach);mx+=set.xx(mach)*set.cp;}
    for(int i:{0,1}){const double sign=i?-1:1;r.cna[i]=cna+sign*dx;r.cp_axis[i]=std::abs(r.cna[i])>1e-9?(moment+sign*mx)/r.cna[i]:r.cp;}
    return r;
}
}
