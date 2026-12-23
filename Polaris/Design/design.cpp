#include "Design/design.hpp"
#include "Simulation/fin_sets.hpp"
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
double numeric(const StateSchema& schema,const Json& state,const std::string& key){return schema.numeric_value(key,state.at(key));}
FinParameters parameters(const BodyGeometry& g,const FinParameters& p){auto q=p;auto root=root_attachment(g,p[0],p[4]);double projected=root[0]-root[2];q[2]=p[2]-p[1]+projected;return q;}
double floor_tick(double value,double step){double q=value/step,nearest=std::round(q);if(std::abs(q-nearest)<=1e-10)q=nearest;return std::floor(q);}
// FST target takes priority: candidates are ranked by the FST deviation beyond this band [percentage points]
// first, and only within the same deviation by the fin mass / drag balance.
constexpr double fst_tolerance=.1;
struct Candidate{FinParameters raw{},shape{};Json result,residuals;FinNumbers numbers;bool evaluated=false;std::array<double,3> criteria{};double violation=INFINITY,gap=INFINITY,score=INFINITY;};
}
Json barrowman_design(const StateSchema& schema,const Json& state,const std::function<bool()>& cancelled,const std::function<void(double)>& progress){
    auto n=[&](const std::string& k){return numeric(schema,state,"bw."+k);};auto mm=[&](const std::string& k){return n(k)/1000;};auto nose=state.at("bw.nose_shape").get<std::string>();std::array<std::string,4> shapes={"cone","ogive","parabolic","ellipse"};auto found=std::find(shapes.begin(),shapes.end(),nose);if(found==shapes.end())throw std::invalid_argument("Unsupported nose shape");BodyGeometry g={mm("length"),mm("diameter"),mm("nose_length"),mm("tail_length"),mm("tail_diameter"),n("fin_count"),double(found-shapes.begin())};validate_geometry(g);double mass=n("dry_mass"),cg=mm("dry_cg");auto base=position_reference(state.at("bw.dry_cg_base"),"bw.dry_cg");if(base=="Nose")cg=g[0]-cg;else if(base!="Tail")throw std::invalid_argument("Invalid CG reference");bool included=state.at("bw.mass_includes_fins").get<bool>();Barrowman model(g,mass,cg,mm("fin_thickness"),n("material_density"),n("young_modulus"),n("poisson_ratio"),n("operational_altitude"),included);
    // Upper fins: a second set of fixed shape. Only the lower set is searched; the input mass and CG already contain the upper fins.
    Json upper;if(state.at("bw.upper_fins_enabled").get<bool>()){
        auto body=g;body[5]=n("upper_fin_count");if(std::floor(body[5])!=body[5])throw std::invalid_argument("#LOC_Input_Integer");double offset=mm("upper_fin_position");if(position_reference(state.at("bw.upper_fin_position_base"),"bw.upper_fin_position")=="Nose")offset=g[0]-offset;
        try{FinParameters p={mm("upper_root_chord"),mm("upper_tip_chord"),mm("upper_trailing_edge"),mm("upper_span"),offset};if(offset<0)throw std::invalid_argument("#LOC_DesignError_UpperFin");auto f=calculate_fin(body,parameters(body,p),model.thickness,0);
            double ahead=0;for(const auto& point:f.polygon)ahead=std::max(ahead,point[0]);if(f.polygon[0][0]>g[0]-g[2]+1e-9||ahead>g[0])throw std::invalid_argument("#LOC_DesignError_UpperFin");
            model.add_fixed_fins(f,body[5]);upper=to_json(Data(fin_data(f)));for(const char* key:{"mass_kg","mass_one_kg","thickness_m"})upper.erase(key);
            upper["fin_count"]=int(body[5]);upper["cna_one"]=2*f.values[18]/body[5];upper["cp_radius_m"]=fin_cp_radius(f);
        }catch(const BarrowmanError&){throw std::invalid_argument("#LOC_DesignError_UpperFin");}
    }
    double step=n("rounding")/1000;if(step<1e-6||step>.1)throw std::invalid_argument("#LOC_DesignError_RoundingRange");double fst_lo=n("fst_min"),fst_hi=n("fst_max"),target=n("fst_target");if(fst_lo>fst_hi||target<fst_lo||target>fst_hi)throw std::invalid_argument("#LOC_DesignError_FSTTargetRange");bool angle=state.at("bw.trailing_edge_mode")=="angle";if(!angle&&state.at("bw.trailing_edge_mode")!="length")throw std::invalid_argument("Invalid edge mode");double angle_lo=n("trailing_edge_angle_min"),angle_hi=n("trailing_edge_angle_max");if(angle&&(angle_lo<0||angle_hi>180||angle_lo>angle_hi||(angle_lo==angle_hi&&(angle_lo==0||angle_lo==180))))throw std::invalid_argument("#LOC_DesignError_TrailingAngle");Bounds bounds={{{mm("root_chord_min"),mm("root_chord_max")},{mm("tip_chord_min"),mm("tip_chord_max")},{angle?-100.:mm("trailing_edge_length_min"),angle?100.:mm("trailing_edge_length_max")},{mm("span_min"),mm("span_max")},{mm("offset_min"),mm("offset_max")}}};for(size_t i:{0u,1u,3u,4u})bounds[i].first=std::max(bounds[i].first,i==0||i==3?step:0.);double tail_surface=std::hypot(g[3],(g[1]-g[4])/2);bounds[0].second=std::min(bounds[0].second,g[0]-g[2]-g[3]+(g[3]?tail_surface:0));bounds[4].second=std::min(bounds[4].second,g[0]-g[2]);for(auto b:bounds)if(b.first>b.second)throw std::invalid_argument("#LOC_DesignError_Bounds");
    auto air=atmosphere(model.altitude);double speed=n("evaluation_speed"),mach=speed/air[3],viscosity=1.458e-6*std::pow(air[0],1.5)/(air[0]+110.4),nu=viscosity/air[2],q=.5*air[2]*speed*speed,force_per_cd=q*pi*g[1]*g[1]/4;if(speed<=0||mach>.8)throw std::invalid_argument("#LOC_DesignError_DragMach");
    // Flutter constraint: every accepted shape must have an estimated flutter speed of at least the evaluation airspeed (no extra factor).
    const double flutter_required=speed;
    auto evaluate=[&](FinParameters p){Candidate c;c.raw=p;try{c.shape=parameters(g,p);c.numbers=model.screen_fast(c.shape);c.evaluated=true;const auto& v=c.numbers.values;auto drag=fin_drag(g,c.numbers,speed,nu,q,mach);double fst=v[23];c.residuals=Json::object();double in_bounds=INFINITY;for(size_t i=0;i<5;++i)in_bounds=std::min(in_bounds,std::min(p[i]-bounds[i].first,bounds[i].second-p[i])/g[0]);c.residuals["bounds"]=in_bounds;c.residuals["root_on_body"]=std::min(g[0]-g[2]-c.numbers.polygon[0][0],p[4])/g[0];double ahead=0;for(const auto& point:c.numbers.polygon)ahead=std::max(ahead,point[0]);c.residuals["fin_ahead_of_nose"]=(g[0]-ahead)/g[0];c.residuals["fst_min"]=(fst-fst_lo)/100;c.residuals["fst_max"]=(fst_hi-fst)/100;if(angle){double sweep=v[6];c.residuals["trailing_angle_min"]=(sweep-angle_lo)/180;c.residuals["trailing_angle_max"]=(angle_hi-sweep)/180;}if(!angle){c.residuals["trailing_length_min"]=(p[2]-bounds[2].first)/g[0];c.residuals["trailing_length_max"]=(bounds[2].second-p[2])/g[0];}c.residuals["flutter"]=flutter_velocity(v[8],v[1],v[10],model.thickness,model.young,model.poisson,model.altitude)/flutter_required-1;c.violation=0;for(auto it=c.residuals.begin();it!=c.residuals.end();++it)c.violation+=std::max(0.,-it.value().get<double>());if(fst<fst_lo||fst>fst_hi)c.violation=std::max(c.violation,1e-12);c.criteria={100*v[13]/mass,std::abs(fst-target),100*drag[2]*force_per_cd/(mass*9.80665)};c.gap=std::max(0.,c.criteria[1]-fst_tolerance);c.score=std::hypot(c.criteria[0],c.criteria[2]);}catch(const BarrowmanError&){c.violation=INFINITY;}return c;};
    // Optimize verified manufacturing ticks. No SciPy or continuous candidate is
    // accepted as a manufactured result without independent constraints.
    Ticks lo{},hi{};uint64_t grid_count=1;for(size_t i=0;i<5;++i){lo[i]=int64_t(std::ceil(bounds[i].first/step-1e-10));hi[i]=int64_t(std::floor(bounds[i].second/step+1e-10));if(angle&&angle_lo==90&&angle_hi==90&&i==2)lo[i]=hi[i]=0;if(lo[i]>hi[i])throw std::invalid_argument("#LOC_DesignError_NoManufacturing");uint64_t width=uint64_t(hi[i]-lo[i]+1);grid_count=grid_count>25000/width?25001:grid_count*width;}bool exhaustive=(!angle||(angle_lo==90&&angle_hi==90))&&grid_count<=25000;std::set<Ticks> visited;size_t accepted=0;Candidate best;Json attempts=Json::array();auto rank=[](const Candidate& a,const Candidate& b){if(a.violation!=b.violation)return a.violation<b.violation;if(a.gap!=b.gap)return a.gap<b.gap;if(a.score!=b.score)return a.score<b.score;if(a.criteria!=b.criteria)return a.criteria<b.criteria;return a.raw<b.raw;};size_t workers=std::max(1u,std::min(std::thread::hardware_concurrency(),8u));
    auto accept=[&](Candidate c){auto p=c.raw;bool valid=c.evaluated&&c.violation<=1e-12&&c.numbers.values[23]>=fst_lo&&c.numbers.values[23]<=fst_hi;if(valid){c.violation=0;++accepted;if(!best.evaluated||rank(c,best))best=std::move(c);}if(attempts.size()<512)attempts.push_back({{"manufactured_dimensions_mm",{p[0]*1000,p[1]*1000,p[2]*1000,p[3]*1000,p[4]*1000}},{"accepted",valid}});};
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
            auto fst_of=[&](const FinParameters& q)->double{try{return model.screen_fast(parameters(g,q)).values[23];}catch(const BarrowmanError&){return -INFINITY;}};
            const double want=target-fst_tolerance;int64_t a=lo[3],b=hi[3];if(fst_of(with_span(b))<want)return with_span(b);
            while(a<b){int64_t m=a+(b-a)/2;if(fst_of(with_span(m))>=want)b=m;else a=m+1;}return with_span(a);};
        auto floored=[&](FinParameters p){for(size_t i=0;i<5;++i)p[i]=floor_tick(p[i],step)*step;return p;};
        // Differential evolution over 0..1 coordinates whose fitness is the projected manufactured shape itself, so selection and
        // acceptance judge the same geometry. Each generation is built first, then its shapes are evaluated in parallel.
        std::mt19937_64 rng(0);auto random=[&](){return std::generate_canonical<double,53>(rng);};constexpr size_t count=80;
        auto manufactured=[&](const std::vector<FinParameters>& units){std::vector<Candidate> values(units.size());
            parallel_for(units.size(),units.size()>=32?workers:1,[&](size_t k){if(cancelled&&cancelled())throw Cancelled();values[k]=evaluate(project(floored(decode(units[k]))));});
            for(const auto& c:values){Ticks t;for(size_t i=0;i<5;++i)t[i]=int64_t(floor_tick(c.raw[i],step));if(visited.insert(t).second)accept(c);}return values;};
        std::vector<FinParameters> population(count);for(size_t i=0;i<count;++i){for(auto& x:population[i])x=random();if(i==0)population[i].fill(.5);}
        auto scores=manufactured(population);
        for(size_t generation=0;generation<96;++generation){if(cancelled&&cancelled())throw Cancelled();std::vector<FinParameters> trials(count);
            for(size_t i=0;i<count;++i){size_t a,b,c;do{a=rng()%count;}while(a==i);do{b=rng()%count;}while(b==i||b==a);do{c=rng()%count;}while(c==i||c==a||c==b);auto trial=population[i];size_t force=rng()%5;for(size_t j=0;j<5;++j)if(j==force||random()<.85)trial[j]=std::clamp(population[a][j]+.7*(population[b][j]-population[c][j]),0.,1.);trials[i]=trial;}
            auto results=manufactured(trials);
            // Accept equal fitness too, so members can drift across plateaus created by the manufacturing increment.
            for(size_t i=0;i<count;++i)if(!rank(scores[i],results[i])){population[i]=trials[i];scores[i]=std::move(results[i]);}
            if(progress)progress(.85*double(generation+1)/96);}
        if(best.evaluated)for(int64_t stride:{32,16,8,4,2,1})for(size_t iteration=0;iteration<32;++iteration){auto before=best.raw;std::vector<FinParameters> neighbors;for(size_t i=0;i<5;++i)for(int sign:{-1,1}){auto p=before;p[i]+=sign*stride*step;if(p[i]>=bounds[i].first&&p[i]<=bounds[i].second)neighbors.push_back(p);for(size_t j=i+1;j<5;++j)for(int sign2:{-1,1}){auto trial=p;trial[j]+=sign2*stride*step;neighbors.push_back(trial);}}
            // Also move along the target-FST band: re-project the span of every planform neighbor.
            size_t direct=neighbors.size();neighbors.resize(direct*2);parallel_for(direct,direct>=32?workers:1,[&](size_t k){neighbors[direct+k]=project(floored(neighbors[k]));});consider_many(neighbors);if(best.raw==before)break;}
    }
    Json result={{"schema","PolarisBarrowman/19"},{"position_reference","tail"},{"success",best.evaluated},{"operation","optimization"},{"geometry",{{"length",g[0]},{"diameter",g[1]},{"nose_length",g[2]},{"nose_shape",nose},{"tail_length",g[3]},{"tail_diameter",g[4]},{"fin_count",int(g[5])}}},{"input_state",state},{"rounding_policy","floor"},{"rounding_mm",step*1000},{"rounding_attempts",attempts},{"optimizer",{{"method",exhaustive?"exhaustive_grid":"native_differential_evolution_manufacturing_refinement"},{"global_optimum_guaranteed",exhaustive},{"manufactured_shapes_evaluated",visited.size()},{"termination","independent_manufacturing_constraint_checks"}}},{"search_diagnostics",{{"manufacturing_search_exhaustive",exhaustive},{"manufactured_shapes_evaluated",visited.size()},{"accepted_manufactured_candidates",accepted},{"fst_target_percent",target},{"fst_tolerance_percent",fst_tolerance},{"flutter_required_m_s",flutter_required},{"mass_input_fins_included",included}}},{"drag_conditions",{{"altitude_m",model.altitude},{"speed_m_s",speed},{"mach",mach},{"density_kg_m3",air[2]},{"kinematic_viscosity_m2_s",nu},{"dynamic_pressure_pa",q},{"alpha_limit_deg",10},{"angle_averaging","uniform_symmetric_interval"}}},{"errors",Json::array()},{"warnings",{"Low-angle subsonic preliminary design; flight and flutter safety are not guaranteed.","Fin drag is friction plus induced drag, uniformly averaged over +/-10 degrees; whole-vehicle Cd is not calculated.","Large manufacturing spaces use a deterministic heuristic search; a global optimum is not guaranteed."}}};
    if(!upper.is_null())result["upper_fins"]=upper;
    if(best.evaluated){auto screened=model.screen(best.shape);best.result=to_json(Data(screened));best.result["fin_drag"]=to_json(Data(fin_drag(g,std::get<Data::Object>(screened.at("fin").value),speed,nu,q,mach)));auto extra=to_json(Data(model.completion(best.shape,best.result["configuration"]["cg_tail_m"])));best.result["aerodynamics"].update(extra["aerodynamics"]);best.result["components"]=extra["components"];best.result["constraints"]=Json::object();for(auto it=best.residuals.begin();it!=best.residuals.end();++it)best.result["constraints"][it.key()]=it.value().get<double>()>=-1e-12;best.result["constraints"]["fst_strict"]=true;result["best"]=best.result;result["constraint_residuals"]=best.residuals;result["manufacturing"]={{"accepted",true},{"fst_deviation_percent",best.criteria[1]},{"objective_value",best.score},{"dimensions_mm",{best.raw[0]*1000,best.raw[1]*1000,best.raw[2]*1000,best.raw[3]*1000,best.raw[4]*1000}}};}else{result["best"]=Json::object();result["errors"].push_back("No verified manufacturing shape satisfies the specified constraints");}if(progress)progress(1);return result;
}
namespace {
void require_current(const Json& result,const Json& current){if(!result.value("success",false)||result.at("schema")!="PolarisBarrowman/19"||result.at("rounding_policy")!="floor")throw std::invalid_argument("#LOC_DesignError_ResultRequired");for(auto it=result.at("input_state").begin();it!=result.at("input_state").end();++it)if(it.key().rfind("bw.",0)==0&&current.at(it.key())!=it.value())throw std::invalid_argument("#LOC_DesignError_Stale");}
// Millimetres without the binary rounding left by the metre conversion.
double millimetres(const Json& value){return std::round(value.get<double>()*1e9)/1e6;}
}
Json barrowman_upper_fin_values(const Json& result,const Json& current){
    // The designed fins become the fixed upper set. The position is measured from the nose, so adding a stage below does not move it.
    require_current(result,current);const auto& fin=result.at("best").at("fin");
    return {{"bw.upper_fins_enabled",true},{"bw.upper_fin_position",millimetres(result.at("geometry").at("length").get<double>()-fin.at("offset_tail_m").get<double>())},{"bw.upper_fin_position_base","Nose"},{"bw.upper_fin_count",result.at("geometry").at("fin_count")},
        {"bw.upper_root_chord",millimetres(fin.at("root_chord_m"))},{"bw.upper_tip_chord",millimetres(fin.at("tip_chord_m"))},{"bw.upper_trailing_edge",millimetres(fin.at("trailing_edge_axial_m"))},{"bw.upper_span",millimetres(fin.at("span_m"))}};
}
namespace {
// Dimensions of a designed set as a fin set of the structure page; the rest (name, angle, control inputs) stays with the set.
Json fin_dimensions(const Json& fin,const Json& count,double thickness,double position){
    return {{"count",count},{"thickness",millimetres(thickness)},{"position",millimetres(position)},{"position_base","Tail"},{"root",millimetres(fin.at("root_chord_m"))},{"tip",millimetres(fin.at("tip_chord_m"))},
        {"trailing_mode","length"},{"trailing",millimetres(fin.at("trailing_edge_axial_m"))},{"span",millimetres(fin.at("span_m"))}};
}
void place(Json& sets,const char* id,const std::string& name,const Json& dimensions){
    for(auto& set:sets)if(set.at("id")==id){set.update(dimensions);return;}Json set={{"id",id},{"name",name}};set.update(dimensions);sets.push_back(std::move(set));
}
}
Json barrowman_shape_values(const Json& result,const Json& current,bool payload,const std::string& name,const std::string& upper_name){
    require_current(result,current);const auto& g=result.at("geometry");const auto& fin=result.at("best").at("fin");const std::string prefix=payload?"payload.":"";Json values=Json::object();
    // The payload that is the front of the vehicle carries the nose and the fins there; the vehicle inputs describe the part below it.
    double mount=INFINITY,length=0;if(!payload&&current.at("payload.enabled").get<bool>())try{
        auto n=[&](const char* key){return settings_schema().numeric_value(key,current.at(key))*.001;};length=n("payload.structure.length");double at=n("payload.mount_position");
        if(position_reference(current.at("payload.mount_position_base"),"payload.mount_position")=="Nose")at=g.at("length").get<double>()-at;if(at+length>=g.at("length").get<double>()*.99)mount=at;}catch(const std::exception&){}
    if(!std::isfinite(mount)){values[prefix+"structure.nose_shape"]=g.at("nose_shape");values[prefix+"structure.nose_diameter"]=0;values[prefix+"structure.nose_length"]=millimetres(g.at("nose_length"));}
    values[prefix+"structure.tail_length"]=millimetres(g.at("tail_length"));values[prefix+"structure.tail_diameter"]=millimetres(g.at("tail_diameter"));
    // The design describes every fin of the body: other sets do not remain beside it. Sets it made before keep their name and control inputs.
    auto kept=[&](bool of_payload){Json sets=Json::array();const auto given=fin_sets(current,of_payload);for(const auto& set:*given)if(set.at("id")=="barrowman"||set.at("id")=="barrowman-upper")sets.push_back(set);return sets;};
    auto sets=kept(payload);const double thickness=fin.at("thickness_m");place(sets,"barrowman",name,fin_dimensions(fin,g.at("fin_count"),thickness,fin.at("offset_tail_m")));
    const bool upper=result.contains("upper_fins");const double at=upper?result.at("upper_fins").at("offset_tail_m").get<double>():0;const bool above=upper&&at>=mount-1e-9;
    if(!upper||above){Json rest=Json::array();for(const auto& set:sets)if(set.at("id")!="barrowman-upper")rest.push_back(set);sets=std::move(rest);}
    else place(sets,"barrowman-upper",upper_name,fin_dimensions(result.at("upper_fins"),result.at("upper_fins").at("fin_count"),thickness,at));
    values[prefix+"structure.fins"]=sets.dump();
    if(above){auto own=kept(true);place(own,"barrowman-upper",upper_name,fin_dimensions(result.at("upper_fins"),result.at("upper_fins").at("fin_count"),thickness,std::max(0.,at-mount)));values["payload.structure.fins"]=own.dump();}
    return values;
}
Json barrowman_fin_set_values(const Json& result,const Json& current,bool payload,const std::string& id){
    require_current(result,current);const auto& fin=result.at("best").at("fin");auto sets=*fin_sets(current,payload);
    place(sets,id.c_str(),{},fin_dimensions(fin,result.at("geometry").at("fin_count"),fin.at("thickness_m"),fin.at("offset_tail_m")));return {{fin_list_key(payload),sets.dump()}};
}
Json barrowman_simulation_values(const Json& result,const Json& current){require_current(result,current);auto g=result.at("geometry"),a=result.at("best").at("aerodynamics"),c=result.at("best").at("configuration");double length=g["length"],diameter=g["diameter"],cp=a["cp_tail_m"],cna=a["cna_total"];if(cna<=0||cp<0||cp>length)throw std::invalid_argument("#LOC_DesignError_Transfer");double clp=a["clp"].get<double>();return {{"structure.length",1000*length},{"structure.diameter",1000*diameter},{"structure.dry_mass",c["mass_kg"]},{"structure.dry_cg",1000*c["cg_tail_m"].get<double>()},{"structure.dry_cg_base","Tail"},{"aero.cna_source","Constant"},{"aero.const_cna",cna},{"aero.cp_source","Constant"},{"aero.const_cp",1000*cp},{"aero.const_cp_base","Tail"},{"aero.clp",std::abs(clp)},{"aero.cmq",std::abs(a["cmq"].get<double>())},{"aero.cnr",std::abs(a["cnr"].get<double>())}};}
}
