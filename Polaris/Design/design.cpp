#include "Design/design.hpp"
#include "Simulation/fin_sets.hpp"
#include "Simulation/request.hpp"
#include "Design/barrowman.hpp"
#include <cmath>
#include <random>
#include <set>
#include <algorithm>
#include <thread>
namespace polaris::app {
namespace {
// Typical solid-textile canopies from Knacke, Parachute Recovery Systems Design Manual (NWC TP 6575, 1991), Table 5-1:
// CD0 range referenced to the nominal area S0 (total cloth area including the vent) and projected/nominal diameter Dp/D0.
// The design uses the CD0 midpoint; the range is reported.
struct CanopyType{const char* name;double cd_min,cd_max,projected_ratio;};
constexpr CanopyType canopy_types[]={{"Hemispherical",.62,.77,.66},{"Flat circular",.75,.80,.685},{"Cross",.60,.85,.69}};
}
Json parachute_design(const StateSchema& schema,const Json& state){
    auto n=[&](const char* key){return schema.numeric_value(key,state.at(key));};
    auto text=[&](const char* key){return state.at(key).get<std::string>();};
    const auto typeName=text("pd.canopy_type");const CanopyType* type=nullptr;for(const auto& candidate:canopy_types)if(typeName==candidate.name)type=&candidate;
    if(!type)throw std::invalid_argument("Unsupported canopy type");
    const bool cross=typeName=="Cross";
    const double mass=n("pd.suspended_mass"),speed=n("pd.target_descent_speed"),lineRatio=n("pd.line_length_ratio"),cd=(type->cd_min+type->cd_max)/2;
    if(!(mass>0)||!(speed>0)||!(lineRatio>0))throw std::invalid_argument("#LOC_ParachuteDesign_Error_PositiveInputs");
    // Like the Barrowman design, the parachute design is independent of the simulation inputs: standard atmosphere at its own operating altitude.
    constexpr double g0=9.80665;const double altitude=n("pd.operational_altitude");
    const double density=atmosphere(altitude)[2],weight=mass*g0;
    // Manufacturing increment of the cutting pattern: gore base and height (cross length L) are rounded up so the descent speed never
    // exceeds the target; gore top (cross arm width W) goes to the nearest increment. The canopy, area, CdS and descent speeds are
    // derived from the rounded pattern.
    const double step=n("pd.rounding")/1000;if(step<1e-6||step>.1)throw std::invalid_argument("#LOC_DesignError_RoundingRange");
    auto ticks=[&](double x){double q=x/step,nearest=std::round(q);return std::abs(q-nearest)<=1e-9?nearest:q;};
    auto up=[&](double x){return std::max(1.,std::ceil(ticks(x)))*step;};auto near=[&](double x){return std::round(ticks(x))*step;};
    const double required=2*weight/(density*speed*speed*cd);
    Json r={{"canopy_type",typeName},{"suspended_mass_kg",mass},{"target_descent_speed_m_s",speed},{"line_length_ratio",lineRatio},{"operational_altitude_m",altitude},{"rounding_mm",step*1000},
        {"air_density_kg_m3",density},{"suspended_weight_n",weight},{"drag_coefficient",cd},{"drag_coefficient_min",type->cd_min},{"drag_coefficient_max",type->cd_max}};
    double lines=8,ventArea=0,area;
    if(cross){
        // Cross of tip-to-tip length L and arm width W=a*L: S0=(2a-a^2)L^2. One line per arm-tip corner.
        const double target=n("pd.cross_width_ratio");if(target<.15||target>.5)throw std::invalid_argument("#LOC_ParachuteDesign_Error_CrossRatio");
        const double length=up(std::sqrt(required/(2*target-target*target)));double width=std::clamp(near(target*length),step,length/2);
        // Rounding W down can shrink S0 below the requirement; widen it by one increment at a time until the target speed holds.
        while(width<length/2&&(2*width*length-width*width)<required*(1-1e-12))width+=step;
        const double ratio=width/length;area=2*width*length-width*width;
        r.update({{"cross_width_ratio",ratio},{"constructed_diameter_m",length},{"cross_length_m",length},{"cross_width_m",width},{"cross_arm_length_m",(length-width)/2}});
    }else{
        const double count=n("pd.gore_count"),target=n("pd.vent_diameter_ratio");
        if(count<3||std::floor(count)!=count)throw std::invalid_argument("#LOC_ParachuteDesign_Error_GoreCount");if(target<0||target>.5)throw std::invalid_argument("#LOC_ParachuteDesign_Error_VentRatio");
        const bool flat=typeName=="Flat circular";const double half=pi/count;
        // Ideal gore for the required S0, then the rounded pattern (base, top, height).
        double base,top,height;
        if(flat){
            // Regular N-gon of circumradius R; each gore is the isosceles triangle truncated by the vent N-gon (vent circumradius = ratio*R).
            const double radius=std::sqrt(2*required/(count*std::sin(2*half)));base=2*radius*std::sin(half);top=target*base;height=(1-target)*radius*std::cos(half);
        }else{
            // Hemisphere of radius R: S0=2*pi*R^2; the vent edge lies at polar angle asin(ratio) from the apex.
            const double radius=std::sqrt(required/(2*pi));base=2*pi*radius/count;top=target*base;height=radius*(pi/2-std::asin(target));
        }
        base=up(base);height=up(height);top=std::min(near(top),base);
        // Canopy built from the rounded pattern: flat = trapezoid gores around the vent N-gon; hemisphere = gores of half width
        // (base/2)*sin(phi), phi rising linearly from asin(top/base) at the vent edge to 90 deg at the skirt over the gore height.
        auto pattern_area=[&](double h,double& vent){if(flat){vent=count*top*top/(4*std::tan(half));return count*(base+top)/2*h+vent;}
            const double edge=std::asin(top/base),meridian=h/(pi/2-edge);vent=2*pi*meridian*meridian*(1-std::cos(edge));return count*base*meridian*std::cos(edge)+vent;};
        area=pattern_area(height,ventArea);while(area<required*(1-1e-12)){height+=step;area=pattern_area(height,ventArea);}
        const double constructed=flat?base/std::sin(half):count*base/pi,vent=flat?top/std::sin(half):count*top/pi;
        lines=count;r.update({{"gore_count",int(count)},{"vent_diameter_ratio",vent/constructed},{"constructed_diameter_m",constructed},{"vent_diameter_m",vent},
            {"gore_base_width_m",base},{"gore_vent_width_m",top},{"gore_height_m",height}});
    }
    const double nominal=std::sqrt(4*area/pi);auto descent=[&](double c){return std::sqrt(2*weight/(density*c*area));};
    r.update({{"nominal_area_m2",area},{"nominal_diameter_m",nominal},{"projected_diameter_m",type->projected_ratio*nominal},{"simulator_cds_m2",cd*area},
        {"descent_speed_m_s",descent(cd)},{"descent_speed_max_m_s",descent(type->cd_min)},{"descent_speed_min_m_s",descent(type->cd_max)}});
    r.update({{"geometric_porosity",ventArea/area},{"fabric_area_m2",area-ventArea},{"line_count",int(lines)}});
    const double lineLength=lineRatio*nominal;r.update({{"line_length_m",lineLength},{"total_line_length_m",lineLength*lines}});
    for(auto it=r.begin();it!=r.end();++it)if(it.value().is_number()&&!std::isfinite(it.value().get<double>()))throw std::invalid_argument("#LOC_ParachuteDesign_Error_ResultRange");
    r["warnings"]=Json::array();
    if(speed<8||speed>10)r["warnings"].push_back("#LOC_ParachuteDesign_Warning_DescentSpeed");
    if(ventArea/area>.05)r["warnings"].push_back("#LOC_ParachuteDesign_Warning_Porosity");
    return r;
}
namespace {
using Bounds=std::array<std::pair<double,double>,5>;
using Ticks=std::array<int64_t,5>;
double floor_tick(double value,double step){double q=value/step,nearest=std::round(q);if(std::abs(q-nearest)<=1e-10)q=nearest;return std::floor(q);}
// FST target takes priority: candidates are ranked by the FST deviation beyond this band [percentage points]
// first, and only within the same deviation by the fin mass / drag balance.
constexpr double fst_tolerance=.1;
constexpr double design_mach=BodySummary::mach; // the stability margin is the one the structure page shows
struct Candidate{FinParameters raw{};Json residuals;FinSlope slope;bool evaluated=false;double fst=NAN;std::array<double,3> criteria{};double violation=INFINITY,gap=INFINITY,score=INFINITY;};

double square(double x){return x*x;}
// A part of a body: mass, CG from the tail and moments of inertia about its CG (pitch, yaw, roll).
struct Part {double mass=0,cg=0;std::array<double,3> inertia{};};
Part joined(const Part& a,const Part& b){
    if(!(b.mass>0))return a;Part r;r.mass=a.mass+b.mass;r.cg=(a.mass*a.cg+b.mass*b.cg)/r.mass;const double shift=a.mass*square(a.cg-r.cg)+b.mass*square(b.cg-r.cg);
    for(size_t i=0;i<3;++i)r.inertia[i]=a.inertia[i]+b.inertia[i]+(i<2?shift:0);return r;
}
Part without(const Part& a,const Part& b){
    if(!(b.mass>0))return a;Part r;r.mass=a.mass-b.mass;if(!(r.mass>0))throw std::invalid_argument("#LOC_DesignError_FinMass");
    r.cg=(a.mass*a.cg-b.mass*b.cg)/r.mass;const double shift=r.mass*square(r.cg-a.cg)+b.mass*square(b.cg-a.cg);
    // A moment that is not entered stays so.
    for(size_t i=0;i<3;++i)if(a.inertia[i]>0){r.inertia[i]=a.inertia[i]-b.inertia[i]-(i<2?shift:0);if(!(r.inertia[i]>0))throw std::invalid_argument("#LOC_DesignError_FinMass");}
    return r;
}
// The fins of one set as thin plates; the mass of a fin is already in the numbers.
Part fin_part(const FinSlope& fin){
    const auto& v=fin.numbers.values;const auto& q=fin.numbers.polygon;double area=0,xx=0,rr=0;
    for(size_t i=0;i<q.size();++i){const auto a=q[i],b=q[(i+1)%q.size()];const double c=a[0]*b[1]-b[0]*a[1];area+=c/2;xx+=(a[0]*a[0]+a[0]*b[0]+b[0]*b[0])*c/12;rr+=(a[1]*a[1]+a[1]*b[1]+b[1]*b[1])*c/12;}
    const double sheet=v[14]/v[11]*(area<0?-1:1),along=sheet*xx-v[14]*v[16]*v[16],across=sheet*rr;Part r;r.mass=v[13];r.cg=v[16];
    for(int i=0;i<fin.count;++i){const double angle=fin.azimuth+2*pi*i/fin.count;r.inertia[0]+=along+across*square(std::sin(angle));r.inertia[1]+=along+across*square(std::cos(angle));r.inertia[2]+=across;}
    return r;
}
double entered(const StateSchema& schema,const Json& state,const std::string& key,bool positive=false){
    double value=NAN;try{value=schema.numeric_value(key,state.at(key));}catch(const std::exception&){}
    if(!std::isfinite(value)||(positive&&!(value>0)))throw std::invalid_argument(input_error_prefix+key);return value;
}
double from_tail(const StateSchema& schema,const Json& state,const std::string& key,double length){const double value=entered(schema,state,key)*.001;return position_reference(state.at(key+"_base"),key)=="Nose"?length-value:value;}
std::string body_prefix(bool payload){return payload?"payload.":"";}
Part dry_part(const StateSchema& schema,const Json& state,bool payload,double length){
    const auto p=body_prefix(payload)+"structure.";Part r;r.mass=entered(schema,state,p+"dry_mass",true);r.cg=from_tail(schema,state,p+"dry_cg",length);
    size_t i=0;for(const char* axis:{"inertia_pitch","inertia_yaw","inertia_roll"})r.inertia[i++]=std::max(0.,entered(schema,state,p+axis));return r;
}
// What the body carries at launch beyond its dry mass.
void add_propellant(const StateSchema& schema,const Json& state,bool payload,double length,double mount,double& mass,double& moment){
    const auto p=body_prefix(payload);const auto type=state.at(p+"engine.type").get<std::string>();
    auto add=[&](const char* amount,const char* place){const double m=entered(schema,state,p+"prop."+amount);if(m>0){mass+=m;moment+=m*(mount+from_tail(schema,state,p+"prop."+place,length));}};
    if(type=="Liquid")add("fuel_mass_before_burn","fuel_cg");if(type!="Solid")add("oxidizer_mass_before_burn","oxidizer_cg_filled");
}
// The body without the set to design. Slopes refer to the cross-section of the body, positions to its tail.
struct Design {
    FinTarget target;BodyShape shape;double length=0,mount=0;bool stands=false;// stands: with a payload that is the front of the vehicle
    std::optional<FinShape> now;std::optional<BodyShape> payload;
    double cna=0,moment=0;std::vector<FinAsymmetry> asymmetry;Part dry;double added_mass=0,added_moment=0;
    double density=0,young=0,poisson=0,altitude=0,speed=0,mach=0,nu=0,q=0;
    void add(double slope,double cp){cna+=slope;moment+=slope*cp;}
    static FinAsymmetry uneven(const FinSlope& fin,double share,double offset){const double c=share*fin.cna(design_mach);return {Curve{{0,1},{c,c}},offset+fin.cp(),0,std::cos(2*fin.azimuth),std::sin(2*fin.azimuth)};}
    void add(const BodyShape& b,double share,double offset){
        for(const auto& part:body_slopes(b))add(share*part.cna,offset+part.cp);
        for(size_t i=0;i<b.fins.size();++i){const auto fin=fin_slope(b,i);add(share*fin.cna(design_mach),offset+fin.cp());if(fin.count==2)asymmetry.push_back(uneven(fin,share,offset));}
    }
    double cp(double total,double first,const FinSlope* fin) const {
        double value=first/total;if(asymmetry.empty()&&!(fin&&fin->count==2))return value;auto sets=asymmetry;if(fin&&fin->count==2)sets.push_back(uneven(*fin,1,0));return directional_cp(total,value,sets,design_mach).cp;
    }
    double launch_mass(const FinSlope* fin) const {return dry.mass+added_mass+(fin?fin->numbers.values[13]:0);}
    double launch_cg(const FinSlope* fin) const {const auto* v=fin?fin->numbers.values.data():nullptr;return (dry.mass*dry.cg+added_moment+(v?v[13]*v[16]:0))/launch_mass(fin);}
    double fst(const FinSlope& fin) const {const double c=fin.cna(design_mach),total=cna+c;return total>1e-10?100*(launch_cg(&fin)-cp(total,moment+c*fin.cp(),&fin))/length:NAN;}
    double flutter(const FinSlope& fin) const {const auto& v=fin.numbers.values;return flutter_velocity(v[8],v[1],v[10],v[15],young,poisson,altitude);}
    // Everything the comparison shows, for the body with the given set.
    Json describe(const FinSlope* fin) const {
        const auto total=fin?joined(dry,fin_part(*fin)):dry;const double c=fin?fin->cna(design_mach):0,slope=cna+c;const auto number=[](double x){return std::isfinite(x)?Json(x):Json();};
        const double cp_tail=slope>1e-10?cp(slope,moment+(fin?c*fin->cp():0),fin):NAN,cg=launch_cg(fin);
        Json r={{"configuration",{{"dry_mass_kg",total.mass},{"dry_cg_tail_m",total.cg},{"inertia_pitch_kg_m2",total.inertia[0]},{"inertia_yaw_kg_m2",total.inertia[1]},{"inertia_roll_kg_m2",total.inertia[2]},{"launch_mass_kg",launch_mass(fin)},{"launch_cg_tail_m",cg},{"stability_margin_percent",number(100*(cg-cp_tail)/length)}}},
            {"aerodynamics",{{"mach",design_mach},{"cna_total",slope},{"cp_tail_m",number(cp_tail)}}},{"fin",nullptr}};
        if(!fin)return r;r["fin"]=to_json(Data(fin_data(fin->numbers)));r["fin"]["count"]=fin->count;r["fin"]["azimuth_deg"]=fin->azimuth*180/pi;r["fin"]["cna_compressible"]=c;
        r["aerodynamics"]["flutter_velocity_m_s"]=number(flutter(*fin));try{r["fin_drag"]=to_json(Data(fin_drag(body_geometry(shape,fin->count),std::get<Data::Object>(Data(fin_data(fin->numbers)).value),speed,nu,q,mach)));}catch(const BarrowmanError&){}
        return r;
    }
};
// Without `strict` the material and the conditions may be missing: what needs them has no value then.
Design read_design(const StateSchema& schema,const Json& state,const FinTarget& target,bool strict=true){
    Design d;d.target=target;const auto p=body_prefix(target.payload);d.length=entered(schema,state,p+"structure.length",true)*.001;entered(schema,state,p+"structure.diameter",true);
    auto front=body_front(schema,state,target.payload);if(!front)throw std::invalid_argument(input_error_prefix+p+"structure.length");
    auto whole=body_shape(schema,state,target.payload,front->end,true);const auto sets=fin_sets(state,target.payload);d.shape=whole;d.shape.fins.clear();
    for(const auto& fin:whole.fins)if((*sets)[fin.entry].at("id")==target.id)d.now=fin;else d.shape.fins.push_back(fin);
    d.dry=dry_part(schema,state,target.payload,d.length);d.add(d.shape,1,0);
    if(target.payload){if(state.at("payload.engine.enabled")==true)add_propellant(schema,state,true,d.length,0,d.added_mass,d.added_moment);}
    else{
        add_propellant(schema,state,false,d.length,0,d.added_mass,d.added_moment);
        if(front->mount){d.mount=*front->mount;const double top=entered(schema,state,"payload.structure.length",true)*.001;if(state.at("payload.engine.enabled")==true)add_propellant(schema,state,true,top,d.mount,d.added_mass,d.added_moment);
            d.payload=body_shape(schema,state,true,top,true);d.stands=front->exposed;if(d.stands)d.add(*d.payload,d.payload->area()/d.shape.area(),d.mount);}
        else if(state.at("payload.enabled")==true)throw std::invalid_argument(std::string(input_error_prefix)+"payload.mount_position");
    }
    const std::string own=fin_design_prefix(target.payload);auto read=[&](const char* key,bool positive=false){try{return entered(schema,state,own+key,positive);}catch(const std::invalid_argument&){if(strict)throw;return double(NAN);}};
    d.density=read("material_density",true);d.young=read("young_modulus",true);d.poisson=read("poisson_ratio");d.altitude=read("operational_altitude");d.speed=read("evaluation_speed",true);if(!strict&&!std::isfinite(d.density))d.density=0;
    if(strict&&!(d.poisson>-1&&d.poisson<.5))throw std::invalid_argument(input_error_prefix+own+"poisson_ratio");
    if(std::isfinite(d.altitude)){const auto air=atmosphere(d.altitude);d.mach=d.speed/air[3];d.nu=1.458e-6*std::pow(air[0],1.5)/(air[0]+110.4)/air[2];d.q=.5*air[2]*d.speed*d.speed;}else d.speed=NAN;
    if(d.now)d.dry=without(d.dry,fin_part(fin_slope(d.shape,*d.now,d.density)));
    return d;
}
}
const char* fin_design_prefix(bool payload){return payload?"payload.bw.":"bw.";}
bool fin_design_input(const std::string& key,bool payload){
    auto starts=[&](const char* prefix){return key.rfind(prefix,0)==0;};if(starts(fin_design_prefix(payload)))return true;
    for(const char* prefix:{"payload.structure.","payload.prop.","payload.engine.type","payload.engine.enabled"})if(starts(prefix))return true;if(payload)return false;
    for(const char* prefix:{"structure.","prop.","engine.type","payload.enabled","payload.mount_position"})if(starts(prefix))return true;return false;
}
Json fin_design_now(const StateSchema& schema,const Json& state,const FinTarget& target){
    const auto d=read_design(schema,state,target,false);if(!d.now)return d.describe(nullptr);const auto fin=fin_slope(d.shape,*d.now,d.density);return d.describe(&fin);
}
Json fin_design(const StateSchema& schema,const Json& state,const FinTarget& target,const std::function<bool()>& cancelled,const std::function<void(double)>& progress){
    const auto model=read_design(schema,state,target);const std::string own=fin_design_prefix(target.payload);auto n=[&](const char* key){return entered(schema,state,own+key);};auto mm=[&](const char* key){return n(key)/1000;};
    const int count=int(n("fin_count"));if(count!=n("fin_count"))throw std::invalid_argument("#LOC_Input_Integer");const double thickness=entered(schema,state,own+"fin_thickness",true)/1000;const auto& body=model.shape;const auto g=body_geometry(body,count);
    double azimuth=model.now?model.now->azimuth:0;const double room=body.length-body.nose_length;
    if(!model.now){const auto on=fin_switch(state,target.payload,target.id,true);const auto sets=Json::parse(on.at(fin_list_key(target.payload)).get<std::string>());for(const auto& set:sets)if(set.at("id")==target.id)try{azimuth=fin_number(set,"azimuth")*pi/180;}catch(const std::exception&){}}
    double step=n("rounding")/1000;if(step<1e-6||step>.1)throw std::invalid_argument("#LOC_DesignError_RoundingRange");double fst_lo=n("fst_min"),fst_hi=n("fst_max"),target_fst=n("fst_target");if(fst_lo>fst_hi||target_fst<fst_lo||target_fst>fst_hi)throw std::invalid_argument("#LOC_DesignError_FSTTargetRange");
    const auto mode=state.at(own+"trailing_edge_mode").get<std::string>();bool angle=mode=="angle";if(!angle&&mode!="length")throw std::invalid_argument("Invalid edge mode");double angle_lo=n("trailing_edge_angle_min"),angle_hi=n("trailing_edge_angle_max");if(angle&&(angle_lo<0||angle_hi>180||angle_lo>angle_hi||(angle_lo==angle_hi&&(angle_lo==0||angle_lo==180))))throw std::invalid_argument("#LOC_DesignError_TrailingAngle");
    Bounds bounds={{{mm("root_chord_min"),mm("root_chord_max")},{mm("tip_chord_min"),mm("tip_chord_max")},{angle?-100.:mm("trailing_edge_length_min"),angle?100.:mm("trailing_edge_length_max")},{mm("span_min"),mm("span_max")},{mm("offset_min"),mm("offset_max")}}};
    for(size_t i:{0u,1u,3u,4u})bounds[i].first=std::max(bounds[i].first,i==0||i==3?step:0.);const double tail_surface=std::hypot(body.tail_length,(body.diameter-body.end_diameter())/2);
    bounds[0].second=std::min(bounds[0].second,room-body.tail_length+tail_surface);bounds[4].second=std::min(bounds[4].second,room);for(auto b:bounds)if(b.first>b.second)throw std::invalid_argument("#LOC_DesignError_Bounds");
    const double mass=model.launch_mass(nullptr),force_per_cd=model.q*body.area();if(model.mach>.8)throw std::invalid_argument("#LOC_DesignError_DragMach");
    // Flutter constraint: every accepted shape must have an estimated flutter speed of at least the evaluation airspeed (no extra factor).
    const double flutter_required=model.speed;
    auto shaped=[&](const FinParameters& p){FinShape f;f.count=count;f.thickness=thickness;f.root=p[0];f.tip=p[1];f.trailing=p[2];f.span=p[3];f.offset=p[4];f.azimuth=azimuth;return fin_slope(body,f,model.density);};
    auto evaluate=[&](FinParameters p){Candidate c;c.raw=p;try{c.slope=shaped(p);const auto& v=c.slope.numbers.values;const auto& polygon=c.slope.numbers.polygon;const double fst=c.fst=model.fst(c.slope);if(!std::isfinite(fst))return c;auto drag=fin_drag(g,c.slope.numbers,model.speed,model.nu,model.q,model.mach);c.evaluated=true;
        c.residuals=Json::object();double in_bounds=INFINITY;for(size_t i=0;i<5;++i)in_bounds=std::min(in_bounds,std::min(p[i]-bounds[i].first,bounds[i].second-p[i])/model.length);c.residuals["bounds"]=in_bounds;c.residuals["root_on_body"]=std::min(room-polygon[0][0],p[4])/model.length;double ahead=0;for(const auto& point:polygon)ahead=std::max(ahead,point[0]);c.residuals["fin_ahead_of_nose"]=(model.length-ahead)/model.length;c.residuals["leading_edge_sweep"]=(v[2]+p[1])/model.length;c.residuals["fst_min"]=(fst-fst_lo)/100;c.residuals["fst_max"]=(fst_hi-fst)/100;
        if(angle){double sweep=v[6];c.residuals["trailing_angle_min"]=(sweep-angle_lo)/180;c.residuals["trailing_angle_max"]=(angle_hi-sweep)/180;}else{c.residuals["trailing_length_min"]=(p[2]-bounds[2].first)/model.length;c.residuals["trailing_length_max"]=(bounds[2].second-p[2])/model.length;}
        c.residuals["flutter"]=model.flutter(c.slope)/flutter_required-1;c.violation=0;for(auto it=c.residuals.begin();it!=c.residuals.end();++it)c.violation+=std::max(0.,-it.value().get<double>());if(fst<fst_lo||fst>fst_hi)c.violation=std::max(c.violation,1e-12);
        c.criteria={100*v[13]/mass,std::abs(fst-target_fst),100*drag[2]*force_per_cd/(mass*9.80665)};c.gap=std::max(0.,c.criteria[1]-fst_tolerance);c.score=std::hypot(c.criteria[0],c.criteria[2]);}catch(const BarrowmanError&){c.violation=INFINITY;}return c;};
    // Optimize verified manufacturing ticks. No SciPy or continuous candidate is
    // accepted as a manufactured result without independent constraints.
    Ticks lo{},hi{};uint64_t grid_count=1;for(size_t i=0;i<5;++i){lo[i]=int64_t(std::ceil(bounds[i].first/step-1e-10));hi[i]=int64_t(std::floor(bounds[i].second/step+1e-10));if(angle&&angle_lo==90&&angle_hi==90&&i==2)lo[i]=hi[i]=0;if(lo[i]>hi[i])throw std::invalid_argument("#LOC_DesignError_NoManufacturing");uint64_t width=uint64_t(hi[i]-lo[i]+1);grid_count=grid_count>25000/width?25001:grid_count*width;}bool exhaustive=(!angle||(angle_lo==90&&angle_hi==90))&&grid_count<=25000;std::set<Ticks> visited;size_t accepted=0;Candidate best;Json attempts=Json::array();auto rank=[](const Candidate& a,const Candidate& b){if(a.violation!=b.violation)return a.violation<b.violation;if(a.gap!=b.gap)return a.gap<b.gap;if(a.score!=b.score)return a.score<b.score;if(a.criteria!=b.criteria)return a.criteria<b.criteria;return a.raw<b.raw;};size_t workers=std::max(1u,std::min(std::thread::hardware_concurrency(),8u));
    auto accept=[&](Candidate c){auto p=c.raw;bool valid=c.evaluated&&c.violation<=1e-12&&c.fst>=fst_lo&&c.fst<=fst_hi;if(valid){c.violation=0;++accepted;if(!best.evaluated||rank(c,best))best=std::move(c);}if(attempts.size()<512)attempts.push_back({{"manufactured_dimensions_mm",{p[0]*1000,p[1]*1000,p[2]*1000,p[3]*1000,p[4]*1000}},{"accepted",valid}});};
    auto fresh=[&](FinParameters& p){if(cancelled&&cancelled())throw Cancelled();Ticks ticks;for(size_t i=0;i<5;++i){ticks[i]=int64_t(floor_tick(p[i],step));p[i]=ticks[i]*step;}return visited.insert(ticks).second;};
    auto consider_many=[&](const std::vector<FinParameters>& inputs){std::vector<FinParameters> points;for(auto p:inputs)if(fresh(p))points.push_back(p);std::vector<Candidate> values(points.size());parallel_for(points.size(),points.size()>=128?workers:1,[&](size_t i){if(cancelled&&cancelled())throw Cancelled();values[i]=evaluate(points[i]);});for(auto& value:values)accept(std::move(value));};
    auto decode=[&](const FinParameters& unit){FinParameters p;for(size_t i=0;i<5;++i)p[i]=bounds[i].first+unit[i]*(bounds[i].second-bounds[i].first);if(angle){double a=angle_lo+unit[2]*(angle_hi-angle_lo);p[2]=a==90?0:-p[3]/std::tan(a*pi/180);}return p;};
    if(exhaustive){Ticks ticks=lo;std::vector<FinParameters> batch;for(uint64_t index=0;index<grid_count;++index){FinParameters p;for(size_t i=0;i<5;++i)p[i]=ticks[i]*step;batch.push_back(p);for(int i=4;i>=0;--i){if(++ticks[i]<=hi[i])break;ticks[i]=lo[i];}if(batch.size()==1024||index+1==grid_count){consider_many(batch);batch.clear();if(progress)progress(.85*double(index+1)/grid_count);}}}
    else {
        // Span projection: for a fixed planform the FST rises with span, so bisect the manufacturing span ticks for the smallest span
        // that reaches the target band (the lightest, lowest-drag span there). A fixed trailing-edge angle is kept by scaling the
        // trailing-edge offset with the span. Every projected shape is still checked by the full independent evaluation.
        auto project=[&](FinParameters p){
            auto with_span=[&](int64_t k){auto q=p;double s=k*step;if(angle&&p[3]>0)q[2]=step*floor_tick(p[2]*s/p[3],step);q[3]=s;return q;};
            auto fst_of=[&](const FinParameters& q)->double{try{const double value=model.fst(shaped(q));return std::isfinite(value)?value:-INFINITY;}catch(const BarrowmanError&){return -INFINITY;}};
            const double want=target_fst-fst_tolerance;int64_t a=lo[3],b=hi[3];if(fst_of(with_span(b))<want)return with_span(b);
            while(a<b){int64_t m=a+(b-a)/2;if(fst_of(with_span(m))>=want)b=m;else a=m+1;}return with_span(a);};
        auto floored=[&](FinParameters p){for(size_t i=0;i<5;++i)p[i]=floor_tick(p[i],step)*step;return p;};
        // Differential evolution over 0..1 coordinates whose fitness is the projected manufactured shape itself, so selection and
        // acceptance judge the same geometry. Each generation is built first, then its shapes are evaluated in parallel.
        std::mt19937_64 rng(0);auto random=[&](){return std::generate_canonical<double,53>(rng);};constexpr size_t members=80;
        auto manufactured=[&](const std::vector<FinParameters>& units){std::vector<Candidate> values(units.size());
            parallel_for(units.size(),units.size()>=32?workers:1,[&](size_t k){if(cancelled&&cancelled())throw Cancelled();values[k]=evaluate(project(floored(decode(units[k]))));});
            for(const auto& c:values){Ticks t;for(size_t i=0;i<5;++i)t[i]=int64_t(floor_tick(c.raw[i],step));if(visited.insert(t).second)accept(c);}return values;};
        std::vector<FinParameters> population(members);for(size_t i=0;i<members;++i){for(auto& x:population[i])x=random();if(i==0)population[i].fill(.5);}
        auto scores=manufactured(population);
        for(size_t generation=0;generation<96;++generation){if(cancelled&&cancelled())throw Cancelled();std::vector<FinParameters> trials(members);
            for(size_t i=0;i<members;++i){size_t a,b,c;do{a=rng()%members;}while(a==i);do{b=rng()%members;}while(b==i||b==a);do{c=rng()%members;}while(c==i||c==a||c==b);auto trial=population[i];size_t force=rng()%5;for(size_t j=0;j<5;++j)if(j==force||random()<.85)trial[j]=std::clamp(population[a][j]+.7*(population[b][j]-population[c][j]),0.,1.);trials[i]=trial;}
            auto results=manufactured(trials);
            // Accept equal fitness too, so members can drift across plateaus created by the manufacturing increment.
            for(size_t i=0;i<members;++i)if(!rank(scores[i],results[i])){population[i]=trials[i];scores[i]=std::move(results[i]);}
            if(progress)progress(.85*double(generation+1)/96);}
        if(best.evaluated)for(int64_t stride:{32,16,8,4,2,1})for(size_t iteration=0;iteration<32;++iteration){auto before=best.raw;std::vector<FinParameters> neighbors;for(size_t i=0;i<5;++i)for(int sign:{-1,1}){auto p=before;p[i]+=sign*stride*step;if(p[i]>=bounds[i].first&&p[i]<=bounds[i].second)neighbors.push_back(p);for(size_t j=i+1;j<5;++j)for(int sign2:{-1,1}){auto trial=p;trial[j]+=sign2*stride*step;neighbors.push_back(trial);}}
            // Also move along the target-FST band: re-project the span of every planform neighbor.
            size_t direct=neighbors.size();neighbors.resize(direct*2);parallel_for(direct,direct>=32?workers:1,[&](size_t k){neighbors[direct+k]=project(floored(neighbors[k]));});consider_many(neighbors);if(best.raw==before)break;}
    }
    Json result={{"schema","PolarisBarrowman/20"},{"position_reference","tail"},{"success",best.evaluated},{"operation","optimization"},{"body",target.payload?"payload":"vehicle"},{"fin_set",target.id},{"rounding_policy","floor"},{"rounding_mm",step*1000},{"rounding_attempts",attempts},{"optimizer",{{"method",exhaustive?"exhaustive_grid":"native_differential_evolution_manufacturing_refinement"},{"global_optimum_guaranteed",exhaustive},{"manufactured_shapes_evaluated",visited.size()},{"termination","independent_manufacturing_constraint_checks"}}},{"search_diagnostics",{{"manufacturing_search_exhaustive",exhaustive},{"manufactured_shapes_evaluated",visited.size()},{"accepted_manufactured_candidates",accepted},{"fst_target_percent",target_fst},{"fst_tolerance_percent",fst_tolerance},{"flutter_required_m_s",flutter_required}}},{"drag_conditions",{{"altitude_m",model.altitude},{"speed_m_s",model.speed},{"mach",model.mach},{"density_kg_m3",2*model.q/(model.speed*model.speed)},{"kinematic_viscosity_m2_s",model.nu},{"dynamic_pressure_pa",model.q},{"alpha_limit_deg",10},{"angle_averaging","uniform_symmetric_interval"}}},{"errors",Json::array()},{"warnings",{"Low-angle subsonic preliminary design; flight and flutter safety are not guaranteed.","Fin drag is friction plus induced drag, uniformly averaged over +/-10 degrees; whole-vehicle Cd is not calculated.","Large manufacturing spaces use a deterministic heuristic search; a global optimum is not guaranteed."}}};
    Json inputs=Json::object();for(auto it=schema.fields().begin();it!=schema.fields().end();++it)if(it.key().rfind(own,0)==0)inputs[it.key().substr(own.size())]=state.at(it.key());result["input"]=inputs;
    if(model.now){const auto fin=fin_slope(body,*model.now,model.density);result["before"]=model.describe(&fin);}else result["before"]=model.describe(nullptr);
    // The drawing: the half profile of every body [x from the tail, radius], and the fins that are not designed.
    Json profiles=Json::array(),others=Json::array();auto draw=[&](const BodyShape& b,double offset){
        Json line=Json::array({Json::array({offset,b.end_diameter()/2})});if(b.tail_length>0)line.push_back({offset+b.tail_length,b.diameter/2});
        if(b.nose_length>0)for(int i=0;i<=160;++i)line.push_back({offset+b.length-b.nose_length+b.nose_length*i/160.,nose_radius(b,i/160.)});else line.push_back({offset+b.length,b.diameter/2});profiles.push_back(std::move(line));
        for(size_t i=0;i<b.fins.size();++i){Json polygon=Json::array();for(auto q:fin_slope(b,i).numbers.polygon)polygon.push_back({offset+q[0],q[1]});others.push_back(std::move(polygon));}};
    draw(body,0);if(model.stands)draw(*model.payload,model.mount);result["profiles"]=profiles;result["other_fins"]=others;result["length_m"]=model.length;
    if(best.evaluated){Json chosen=model.describe(&best.slope);chosen["constraints"]=Json::object();for(auto it=best.residuals.begin();it!=best.residuals.end();++it)chosen["constraints"][it.key()]=it.value().get<double>()>=-1e-12;result["best"]=std::move(chosen);result["constraint_residuals"]=best.residuals;result["manufacturing"]={{"accepted",true},{"fst_deviation_percent",best.criteria[1]},{"objective_value",best.score},{"dimensions_mm",{best.raw[0]*1000,best.raw[1]*1000,best.raw[2]*1000,best.raw[3]*1000,best.raw[4]*1000}}};}
    else{result["best"]=Json::object();result["errors"].push_back("No verified manufacturing shape satisfies the specified constraints");}if(progress)progress(1);return result;
}
namespace {
// Values as they are entered: millimetres without the binary rounding of the conversion, the mass to a milligram, the moments of inertia to 1e-8 kg m^2, coefficients to 1e-6.
double digits(double value,double scale){return std::round(value*scale)/scale;}
double millimetres(double metres){return std::round(metres*1e9)/1e6;}
}
Json fin_design_values(const StateSchema& schema,const Json& result,const Json& state){
    if(!result.value("success",false))throw std::invalid_argument("#LOC_DesignError_ResultRequired");
    const FinTarget target{result.at("body")=="payload",result.at("fin_set").get<std::string>()};const auto model=read_design(schema,state,target);const auto& fin=result.at("best").at("fin");Json values;
    const double offset=fin.at("offset_tail_m");Json sets;
    {// The set keeps its angle, its reference of the position and its control inputs.
        values=fin_switch(state,target.payload,target.id,true);sets=Json::parse(values.at(fin_list_key(target.payload)).get<std::string>());auto mm=[&](const char* key){return millimetres(fin.at(key).get<double>());};
        for(auto& set:sets)if(set.at("id")==target.id)set.update({{"count",fin.at("count")},{"thickness",mm("thickness_m")},{"position",millimetres(fin_value(set,"position_base")=="Nose"?model.length-offset:offset)},{"root",mm("root_chord_m")},{"tip",mm("tip_chord_m")},{"trailing_mode","length"},{"trailing",mm("trailing_edge_axial_m")},{"span",mm("span_m")}});
        values[fin_list_key(target.payload)]=sets.dump();
    }
    auto position=[&](const std::string& key,double at,double length){values[key]=millimetres(state.at(key+"_base")=="Nose"?length-at:at);};
    auto body=[&](bool payload,const Part& part,double length){const auto p=body_prefix(payload)+"structure.";values[p+"dry_mass"]=digits(part.mass,1e6);position(p+"dry_cg",part.cg,length);size_t i=0;for(const char* axis:{"inertia_pitch","inertia_yaw","inertia_roll"}){if(entered(schema,state,p+axis)>0)values[p+axis]=digits(part.inertia[i],1e8);++i;}};
    FinShape designed;designed.count=fin.at("count");designed.thickness=fin.at("thickness_m");designed.root=fin.at("root_chord_m");designed.tip=fin.at("tip_chord_m");designed.trailing=fin.at("trailing_edge_axial_m");designed.span=fin.at("span_m");designed.offset=offset;designed.azimuth=model.now?model.now->azimuth:fin.at("azimuth_deg").get<double>()*pi/180;
    const auto added=fin_part(fin_slope(model.shape,designed,model.density));body(target.payload,joined(model.dry,added),model.length);
    // The vehicle inputs contain the payload.
    const bool stack=target.payload&&state.at("payload.enabled")==true;
    if(stack){const auto front=body_front(schema,state,false);if(!front||!front->mount)throw std::invalid_argument(std::string(input_error_prefix)+"payload.mount_position");
        auto moved=[&](Part part){part.cg+=*front->mount;return part;};auto whole=dry_part(schema,state,false,front->length);if(model.now)whole=without(whole,moved(fin_part(fin_slope(model.shape,*model.now,model.density))));body(false,joined(whole,moved(added)),front->length);}
    // Coefficients entered as constants described the body with its old fins; those of the shape and of files follow by themselves or stay.
    auto after=state;after.update(values);for(bool payload:{false,true}){
        if(payload!=target.payload&&!(stack&&!payload))continue;const auto p=body_prefix(payload)+"aero.";const bool cna=state.at(p+"cna_source")=="Constant",cp=state.at(p+"cp_source")=="Constant",damping=state.at(p+"damping_source")=="Constant";if(!cna&&!cp&&!damping)continue;
        const auto s=body_summary(schema,after,payload,true);const double slope=(s.cna[0]+s.cna[1])/2,first=(s.cna[0]*s.cp_axis[0]+s.cna[1]*s.cp_axis[1])/2;if(!(slope>0))throw std::invalid_argument("#LOC_DesignError_FinMass");
        if(cna)values[p+"const_cna"]=digits(slope,1e6);if(cp)position(p+"const_cp",first/slope,s.length);if(damping){values[p+"clp"]=digits(std::abs(s.clp),1e6);values[p+"cmq"]=digits(std::abs(s.cmq),1e6);values[p+"cnr"]=digits(std::abs(s.cnr),1e6);}}
    return values;
}
}
