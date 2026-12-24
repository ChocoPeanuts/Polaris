#include "Output/writer.hpp"
#include "Simulation/fin_sets.hpp"
#include "Simulation/monte_carlo.hpp"
#include <algorithm>
#include <locale>
#include <sstream>
#include <QPainter>
#include <QRegularExpression>
#include <QXmlStreamWriter>
#include <numeric>
#include <cmath>
#include <set>
#include <random>
#include <functional>
namespace polaris::desktop {
namespace {
constexpr double earth=6371008.8,pi=3.14159265358979323846;
const std::array<std::string,4> branches={"hard","soft","payload_hard","payload_soft"};
QString str(const std::string& s){return QString::fromStdString(s);}
QString number(double x){return number_text(x,17);}
bool finite(const Json& v){return v.is_number()&&std::isfinite(v.get<double>());}
QString cell(const Json& v){if(v.is_null()||v=="")return "N/A";return csv_field(v.is_string()?str(v.get<std::string>()):str(v.dump()));}
// Launch latitude/longitude as a number (spec 1.311). The state holds a JSON number or a numeric string; cell() is the CSV form
// ("N/A" for an empty value, quoted text), so it is not parsed. An absent value is 0, as before.
double launch_coordinate(const Json& state,const char* key){
    auto found=state.find(key);if(found==state.end()||found->is_null())return 0;if(found->is_number())return found->get<double>();
    if(found->is_string()){const auto& text=found->get_ref<const std::string&>();std::istringstream in(text);in.imbue(std::locale::classic());double x;in>>std::ws>>x;if(!in.fail()&&(in>>std::ws).eof()&&std::isfinite(x))return x;}
    throw std::invalid_argument(std::string("Invalid launch coordinate: ")+key);
}
void save(const QString& path,const QString& text){save_output_bytes(path,text.toUtf8());}
// The keys of the calculation in a table: hard and soft are the ballistic and the parachute descent.
std::string output_name(std::string name){
    for(auto [from,to]:std::initializer_list<std::pair<std::string,const char*>>{{"hard","ballistic"},{"soft","parachute"}})for(size_t at=0;(at=name.find(from,at))!=std::string::npos;){
        auto bound=[&](size_t i){return i>=name.size()||name[i]=='_'||name[i]=='.';};if((at==0||bound(at-1))&&bound(at+from.size()))name.replace(at,from.size(),to);++at;}
    return name;
}
void table(const QString& path,const Json& rows,const std::vector<std::string>& headers){QStringList line;for(const auto& h:headers)line<<str(output_name(h));QString text=line.join(',')+'\n';for(const auto& row:rows){line.clear();for(const auto& h:headers){const bool key=h=="summary_key"||h=="variable_id"||h=="branch";const auto value=row.value(h,Json(nullptr));line<<cell(key&&value.is_string()?Json(output_name(value.get<std::string>())):value);}text+=line.join(',')+'\n';}save(path,text);}
QString report_number(const Json& value){return finite(value)?QString::number(value.get<double>(),'f',3):QString("N/A");}
QString report_label(const std::string& key){QString result=str(key);result.replace('_',' ');result.replace('.',' ');if(!result.isEmpty())result[0]=result[0].toUpper();return result;}
QString summary_plot_label(const Json& metadata,const std::string& key){
    static const std::map<std::string,QString> labels={
        {"launch_clear_time_s","Launcher clear time"},{"launch_clear_velocity_m_s","Launcher clear velocity"},{"launch_clear_acceleration_m_s2","Launcher clear acceleration"},
        {"apogee_time_s","Apogee time"},{"apogee_altitude_m","Apogee altitude"},{"apogee_downrange_m","Apogee downrange"},{"apogee_air_velocity_m_s","Apogee airspeed"},
        {"max_velocity_m_s","Max airspeed"},{"max_mach","Max Mach"},{"max_dynamic_pressure_pa","Max dynamic pressure"},
        {"hard_landing_time_s","Ballistic landing time"},{"hard_landing_downrange_m","Ballistic landing downrange"},
        {"soft_landing_time_s","Parachute landing time"},{"soft_landing_downrange_m","Parachute landing downrange"},
        {"payload_hard_landing_time_s","Payload ballistic landing time"},{"payload_hard_landing_downrange_m","Payload ballistic landing downrange"},
        {"payload_soft_landing_time_s","Payload parachute landing time"},{"payload_soft_landing_downrange_m","Payload parachute landing downrange"}};
    auto found=labels.find(key);return found==labels.end()?report_label(metadata.at("summary_variables").at(key).at("variable_id")):found->second;
}
QString summary_plot_axis(const Json& metadata,const std::string& key){auto unit=str(metadata.at("summary_variables").at(key).at("unit"));if(unit=="1")unit="-";unit.replace("^2","²");return summary_plot_label(metadata,key)+" ["+unit+"]";}
// text: also the status of every quantile interval bound.
std::vector<std::string> statistics_columns(bool text=true){
    std::vector<std::string> columns={"variable_id","summary_key","unit","count","missing_count","mean","mean_ci95_low","mean_ci95_high","std_sample","min","p05","p05_ci95_low","p05_ci95_high","p50","p50_ci95_low","p50_ci95_high","p95","p95_ci95_low","p95_ci95_high","max"};
    if(!text)return columns;
    for(const char* q:{"p05","p50","p95"})for(const char* side:{"low","high"}){auto key=std::string(q)+"_ci95_"+side;columns.push_back(key+"_status");columns.push_back(key+"_rank");}return columns;
}
void image(const QString& path,const QImage& img){save_output_image(path,img);}
bool simulation_succeeded(const Json& record){return record.value("simulation_success",record.value("success",false));}
State values(const Json& records,const std::string& key){State result;for(const auto& r:records)if(simulation_succeeded(r)){auto s=r.find("summary");if(s!=r.end()){auto v=s->find(key);if(v!=s->end()&&finite(*v))result.push_back(v->get<double>());}}return result;}
double quantile(const State& sorted,double p){double i=std::clamp(p,0.,1.)*(sorted.size()-1);size_t a=size_t(i),b=size_t(std::ceil(i));return sorted[a]+(sorted[b]-sorted[a])*(i-a);}
// Regularized incomplete beta, DLMF 8.17: symmetry + modified Lentz fraction.
double beta_fraction(double a,double b,double x){constexpr double tiny=1e-300;double c=1,d=1-(a+b)*x/(a+1);if(std::abs(d)<tiny)d=tiny;d=1/d;double h=d;for(int m=1;m<=10000;++m){double k=m,aa=k*(b-k)*x/((a+2*k-1)*(a+2*k));d=1+aa*d;if(std::abs(d)<tiny)d=tiny;c=1+aa/c;if(std::abs(c)<tiny)c=tiny;d=1/d;h*=d*c;aa=-(a+k)*(a+b+k)*x/((a+2*k)*(a+2*k+1));d=1+aa*d;if(std::abs(d)<tiny)d=tiny;c=1+aa/c;if(std::abs(c)<tiny)c=tiny;d=1/d;double delta=d*c;h*=delta;if(std::abs(delta-1)<2e-14)return h;}throw NumericalError("Incomplete beta did not converge");}
double beta(double a,double b,double x){if(x<=0)return 0;if(x>=1)return 1;double prefactor=std::exp(std::lgamma(a+b)-std::lgamma(a)-std::lgamma(b)+a*std::log(x)+b*std::log1p(-x));return x<(a+1)/(a+b+2)?prefactor*beta_fraction(a,b,x)/a:1-prefactor*beta_fraction(b,a,1-x)/b;}
// Equal-tailed distribution-free intervals: P(Bin(n,p)<lower)<=.025 and
// P(Bin(n,p)>=upper)<=.025. Ranks 0 and n+1 denote unbounded endpoints.
std::pair<size_t,size_t> quantile_ranks(size_t n,double p){
    size_t low=0,high=n+1;
    while(high-low>1){size_t mid=low+(high-low)/2;double tail=beta(double(n-mid+1),double(mid),1-p);if(tail<=.025)low=mid;else high=mid;}
    size_t lower=low;low=0;high=n+1;
    while(high-low>1){size_t mid=low+(high-low)/2;double tail=beta(double(mid),double(n-mid+1),p);if(tail<=.025)high=mid;else low=mid;}
    return {lower,high};
}
std::pair<Json,Json> wilson(size_t passing,size_t total){if(!total)return {nullptr,nullptr};double p=double(passing)/total,z=1.959963984540054,z2=z*z,center=(p+z2/(2*total))/(1+z2/total),radius=z*std::sqrt(p*(1-p)/total+z2/(4.*total*total))/(1+z2/total);return {100*std::max(0.,center-radius),100*std::min(1.,center+radius)};}

Json landing_point(const Json& record,const std::string& branch){if(!record.value("simulation_success",record.value("success",false)))return nullptr;auto found=record.find("summary");if(found==record.end())return nullptr;const auto& s=*found;auto lat=s.value(branch+"_landing_latitude_deg",Json(nullptr)),lon=s.value(branch+"_landing_longitude_deg",Json(nullptr)),alt=s.value(branch+"_landing_altitude_m",Json(nullptr));if(!finite(lat)||!finite(lon))return nullptr;return {{"case_id",record.at("case_id")},{"latitude",lat},{"longitude",lon},{"altitude",finite(alt)?alt:Json(0.)}};}
std::optional<LandingCheck> landing_check(const std::vector<LandingZone>& zones,const Json& record,const std::string& branch){const auto point=landing_point(record,branch);return point.is_null()?std::nullopt:check_landing(zones,point.at("latitude"),point.at("longitude"));}
Json points(const Json& records,const std::string& branch){Json rows=Json::array();for(const auto& record:records){auto point=landing_point(record,branch);if(!point.is_null())rows.push_back(std::move(point));}return rows;}
std::vector<std::string> summary_keys(const Json& metadata){std::vector<std::string> result;for(auto it=metadata.at("summary_variables").begin();it!=metadata.at("summary_variables").end();++it)result.push_back(it.key());return result;}
QColor color(size_t i){static const char* palette[]={"#d62728","#1f77b4","#ff7f0e","#2ca02c","#9467bd","#8c564b","#e377c2","#7f7f7f","#bcbd22","#17becf","#aec7e8","#ffbb78","#98df8a"};return QColor(palette[i%13]);}

// Axis labels of sampled inputs (cases.csv sample keys); the launch azimuth is shown as an offset from the nominal azimuth.
const std::map<std::string,QString>& sampled_input_axes(){
    static const std::map<std::string,QString> labels={
        {"cd_offset","Cd offset [-]"},{"cna_offset","CNa offset [1/rad]"},{"thrust_offset_n","Thrust offset [N]"},{"burn_time_offset_s","Burn duration offset [s]"},{"wind_speed_offset_m_s","Wind speed offset [m/s]"},{"lcp_percent_of_nominal","CP scale [% of nominal]"},{"dry_mass_kg","Dry mass [kg]"},{"cd_percent_of_nominal","Cd scale [% of nominal]"},{"cna_percent_of_nominal","CNa scale [% of nominal]"},
        {"thrust_percent_of_nominal","Thrust scale [% of nominal]"},{"burn_time_percent_of_nominal","Burn time scale [% of nominal]"},
        {"wind_speed_percent_of_nominal","Wind speed scale [% of nominal]"},{"first_parachute_cds_m2","First parachute CdS [m²]"},
        {"lcp_offset_mm","CP offset [mm]"},{"launch_azimuth_deg","Launch azimuth offset [deg]"},{"launch_elevation_deg","Launch elevation [deg]"},
        {"wind_direction_offset_deg","Wind direction offset [deg]"},{"first_parachute_timing_offset_s","First parachute timing offset [s]"},
        {"second_parachute_cds_m2","Second parachute CdS [m²]"},{"second_parachute_timing_offset_s","Second parachute timing offset [s]"},
        {"second_parachute_inflation_time_s","Second parachute inflation time [s]"},{"first_parachute_inflation_time_s","First parachute inflation time [s]"},
        {"thrust_tilt_x_deg","Thrust tilt X [deg]"},{"thrust_tilt_y_deg","Thrust tilt Y [deg]"},{"thrust_offset_x_mm","Thrust offset X [mm]"},{"thrust_offset_y_mm","Thrust offset Y [mm]"},
        {"payload_dry_mass_kg","Payload dry mass [kg]"},{"payload_dry_cg_mm","Payload dry CG [mm]"},{"payload_cd_percent_of_nominal","Payload Cd scale [% of nominal]"},{"payload_cd_offset","Payload Cd offset [-]"},
        {"payload_cna_percent_of_nominal","Payload CNa scale [% of nominal]"},{"payload_cna_offset","Payload CNa offset [1/rad]"},{"payload_lcp_offset_mm","Payload CP offset [mm]"},{"payload_lcp_percent_of_nominal","Payload CP scale [% of nominal]"},
        {"payload_thrust_percent_of_nominal","Payload thrust scale [% of nominal]"},{"payload_thrust_offset_n","Payload thrust offset [N]"},{"payload_burn_time_percent_of_nominal","Payload burn time scale [% of nominal]"},{"payload_burn_time_offset_s","Payload burn duration offset [s]"},
        {"payload_thrust_tilt_x_deg","Payload thrust tilt X [deg]"},{"payload_thrust_tilt_y_deg","Payload thrust tilt Y [deg]"},{"payload_thrust_offset_x_mm","Payload thrust offset X [mm]"},{"payload_thrust_offset_y_mm","Payload thrust offset Y [mm]"},
        {"payload_parachute_cds_m2","Payload parachute CdS [m²]"},{"payload_parachute_timing_offset_s","Payload parachute timing offset [s]"},{"payload_parachute_inflation_time_s","Payload parachute inflation time [s]"},
        {"payload_second_parachute_cds_m2","Payload second parachute CdS [m²]"},{"payload_second_parachute_timing_offset_s","Payload second parachute timing offset [s]"},{"payload_second_parachute_inflation_time_s","Payload second parachute inflation time [s]"},
        {"tvc_x_deg","TVC X [deg]"},{"tvc_y_deg","TVC Y [deg]"},
        {"payload_tvc_x_deg","Payload TVC X [deg]"},{"payload_tvc_y_deg","Payload TVC Y [deg]"}};
    return labels;
}
// Label of a sampled value as recorded in cases.csv (the azimuth is the absolute sampled azimuth there).
QString sample_axis_label(const std::string& key){if(key=="launch_azimuth_deg")return "Launch azimuth [deg]";if(key=="dry_cg_mm")return "Dry CG [mm]";const bool payload=key.rfind("payload_",0)==0;
    static const QRegularExpression fin("^(?:payload_)?fin_(\\d+)_(\\d+)_deg");if(const auto match=fin.match(QString::fromStdString(key));match.hasMatch())return QString(payload?"Payload fin set %1, fin %2 [deg]":"Fin set %1, fin %2 [deg]").arg(match.captured(1),match.captured(2));
    auto found=sampled_input_axes().find(key);return found==sampled_input_axes().end()?report_label(key):found->second;}
QString sensitivity_short_label(const std::string& key){auto label=sample_axis_label(key);int unit=label.lastIndexOf(" [");return unit>0?label.left(unit):label;}
// Comparison mode (comparison.mode): Off writes the dispersion outputs; Nominal and Input write the same comparison outputs, comparing every
// case with the nominal flight or with the input values. There are no tolerances: cases are ranked by a score (see compare_cases) and the
// closest 5% of scored cases (at least 10) form the closest set.
// branch: landing branch of a point item; time: an event time, from ignition (X+) or from each case's liftoff.
// weight: share of the item in the fit term (see compare_cases).
struct ComparisonItem {std::string id,summary_key,branch;QString label,unit;double value=0,latitude=0,longitude=0,spread=std::numeric_limits<double>::quiet_NaN(),weight=std::numeric_limits<double>::quiet_NaN();bool point=false,time=false;};
// nominal_share: requested nominal-term share (comparison.nominal_weight); nominal_weight: share applied (0 when no input is sampled).
struct ComparisonSettings {std::string mode="Nominal";bool liftoff=false;double nominal_weight=0,nominal_share=.2;size_t scored=0,closest=0;std::vector<ComparisonItem> items;
    bool nominal()const{return mode=="Nominal";}bool input()const{return mode=="Input";}bool enabled()const{return mode!="Off";}bool comparing()const{return enabled()&&!items.empty();}QString reference()const{return nominal()?"Nominal":"Input";}
    const ComparisonItem* point_for(const std::string& branch)const{if(!input())return nullptr;for(const auto& item:items)if(item.point&&item.branch==branch)return &item;return nullptr;}
};
// fit: weighted mean of the item terms; nominal: percentile rank of the sampled-input deviation from nominal (both 0..1).
// uniform: drawn uniformly (not proposed by the search); these cases define the score scale and the dispersion statistics.
struct CaseComparison {bool closest=false,uniform=true;size_t rank=0;double score=std::numeric_limits<double>::quiet_NaN(),fit=std::numeric_limits<double>::quiet_NaN(),nominal=std::numeric_limits<double>::quiet_NaN();State error,east,north;};
const QColor input_ink("#7b1fa2");// distinct from the branch colours (red, blue, orange, green)
double liftoff_time(const Json& record){auto events=record.find("events");auto lift=events!=record.end()?events->value("liftoff_time_s",Json(nullptr)):Json(nullptr);return finite(lift)?lift.get<double>():std::numeric_limits<double>::quiet_NaN();}
// Nominal mode: the enabled items (all items when none is enabled) take their values from the nominal flight; items it does not reach are dropped.
ComparisonSettings comparison_settings(const StateSchema& schema,const Json& state,const Json& nominal=Json::object()){
    ComparisonSettings c;auto text=[&](const std::string& key,const std::string& fallback){auto it=state.find(key);return it!=state.end()&&it->is_string()?it->get<std::string>():fallback;};
    c.mode=text("comparison.mode","Nominal");if(!c.enabled())return c;c.liftoff=text("comparison.time_reference","Ignition")=="Liftoff";
    auto flag=[&](const std::string& key){auto it=state.find(key);return it!=state.end()&&it->is_boolean()&&it->get<bool>();};
    auto value=[&](const std::string& key){auto it=state.find(key);return schema.numeric_value(key,it!=state.end()?*it:schema.field(key).at("default"));};
    const auto summary=nominal.value("summary",Json::object());const double zero=c.nominal()&&c.liftoff?liftoff_time(nominal):0.;
    bool any=false;for(auto it=state.begin();it!=state.end();++it)if(it.key().rfind("comparison.",0)==0&&it.key().size()>8&&it.key().compare(it.key().size()-8,8,"_enabled")==0)any|=flag(it.key());
    auto enabled=[&](const std::string& base){return flag(base+"_enabled")||(c.nominal()&&!any);};
    for(const std::string branch:{"hard","soft"}){auto base="comparison."+branch+"_landing";if(!enabled(base))continue;ComparisonItem item{branch+"_landing_point","",branch,branch=="soft"?"Parachute landing point":"Ballistic landing point","m"};item.point=true;if(c.nominal()){auto lat=summary.value(branch+"_landing_latitude_deg",Json(nullptr)),lon=summary.value(branch+"_landing_longitude_deg",Json(nullptr));if(!finite(lat)||!finite(lon))continue;item.latitude=lat;item.longitude=lon;}else{item.latitude=value(base+"_latitude");item.longitude=value(base+"_longitude");}c.items.push_back(item);}
    struct Definition {const char* id;const char* key;const char* label;const char* unit;bool time;};
    static const std::vector<Definition> definitions={{"apogee_altitude","apogee_altitude_m","Apogee altitude","m",false},{"apogee_downrange","apogee_downrange_m","Apogee downrange","m",false},
        {"launch_clear_velocity","launch_clear_velocity_m_s","Launcher clear velocity","m/s",false},{"max_velocity","max_velocity_m_s","Max airspeed","m/s",false},
        {"launch_clear_time","launch_clear_time_s","Launcher clear time","s",true},{"apogee_time","apogee_time_s","Apogee time","s",true},{"parachute_time","parachute_deploy_time_s","First parachute deployment time","s",true},
        {"hard_landing_time","hard_landing_time_s","Ballistic landing time","s",true},{"soft_landing_time","soft_landing_time_s","Parachute landing time","s",true}};
    for(const auto& d:definitions){auto base=std::string("comparison.")+d.id;if(!enabled(base))continue;ComparisonItem item{d.id,d.key,"",d.label,d.unit};item.time=d.time;if(c.nominal()){auto v=summary.value(d.key,Json(nullptr));if(!finite(v))continue;item.value=v.get<double>()-(d.time?zero:0.);if(!std::isfinite(item.value))continue;}else item.value=value(base);c.items.push_back(item);}
    c.nominal_share=std::clamp(value("comparison.nominal_weight")/100,0.,1.);
    return c;
}
// East/North offset [m] of (lat,lon) from (lat0,lon0) on the local tangent plane, as used by the landing plots.
QPointF local_offset(double lat,double lon,double lat0,double lon0){return QPointF(std::remainder(lon-lon0,360.)*pi/180*earth*std::cos(lat0*pi/180),(lat-lat0)*pi/180*earth);}
// Fills the item spreads (sample SD; landing points: RMS distance of the landing points from their mean) and the case scores and ranks.
// sampled: sample keys of the active inputs; their normalized deviations from nominal penalize the score.
std::vector<CaseComparison> compare_cases(ComparisonSettings& c,const std::vector<const Json*>& records,const std::vector<std::string>& sampled){
    std::vector<CaseComparison> result(records.size());if(!c.comparing())return result;
    for(size_t r=0;r<records.size();++r){auto& row=result[r];const auto& record=*records[r];row.uniform=record.value("search_run",size_t(0))==0;bool ok=simulation_succeeded(record)&&record.contains("summary");const Json empty=Json::object();const auto& s=ok?record.at("summary"):empty;double zero=c.liftoff?liftoff_time(record):0.;
        for(const auto& item:c.items){double error=NAN,east=NAN,north=NAN;
            if(item.point){auto lat=s.value(item.branch+"_landing_latitude_deg",Json(nullptr)),lon=s.value(item.branch+"_landing_longitude_deg",Json(nullptr));if(finite(lat)&&finite(lon)){auto q=local_offset(lat,lon,item.latitude,item.longitude);east=q.x();north=q.y();error=std::hypot(east,north);}}
            else{auto v=s.value(item.summary_key,Json(nullptr));if(finite(v))error=v.get<double>()-(item.time?zero:0.)-item.value;}
            row.error.push_back(error);row.east.push_back(east);row.north.push_back(north);}}
    auto variance=[](const State& v){if(v.size()<2)return std::numeric_limits<double>::quiet_NaN();double mean=std::accumulate(v.begin(),v.end(),0.)/v.size(),sum=0;for(double x:v)sum+=(x-mean)*(x-mean);return sum/(v.size()-1);};
    for(size_t i=0;i<c.items.size();++i){State a,b;for(const auto& row:result)if(row.uniform&&std::isfinite(row.error[i])){if(c.items[i].point){a.push_back(row.east[i]);b.push_back(row.north[i]);}else a.push_back(row.error[i]);}c.items[i].spread=std::sqrt(c.items[i].point?variance(a)+variance(b):variance(a));}
    // Score (lower is closer). Each item term is the percentile rank of |error| (landing points: distance) among the scored cases, so
    // every item is on the same 0..1 scale whatever its unit, spread or offset. Item weights are 1 / sum_j r_ij^2 (r: correlation of the
    // item terms), so items that carry the same information (e.g. apogee altitude and apogee time) share one weight. The nominal term is
    // the percentile rank of the RMS normalized deviation of the sampled inputs from nominal; its share is comparison.nominal_weight.
    std::vector<size_t> scored;for(size_t r=0;r<result.size();++r){bool complete=true;for(double e:result[r].error)complete=complete&&std::isfinite(e);if(complete)scored.push_back(r);}
    // Searched samples: the scale is fixed by the uniformly drawn cases (empirical distribution of the magnitude, interpolated linearly from
    // 0 and continued linearly beyond the largest), so a case's score does not change while the search adds cases, and smaller magnitudes
    // than any uniform case still score lower.
    bool searched=false;std::vector<size_t> base;for(const auto& row:result)searched|=!row.uniform;for(size_t k=0;k<scored.size();++k)if(result[scored[k]].uniform)base.push_back(k);if(searched&&base.empty())return result;
    auto percentile=[&](const State& values){
        if(searched){State known;for(size_t k:base)known.push_back(values[k]);std::sort(known.begin(),known.end());State ranks;const double total=double(known.size());
            for(double x:values){size_t above=size_t(std::upper_bound(known.begin(),known.end(),x)-known.begin());double lowX=above?known[above-1]:0.,low=above/total;ranks.push_back(above==known.size()?(lowX>0?x/lowX:1.+x):low+(known[above]>lowX?(x-lowX)/(known[above]-lowX):0.)/total);}return ranks;}
        std::vector<size_t> index(values.size());std::iota(index.begin(),index.end(),size_t(0));std::sort(index.begin(),index.end(),[&](size_t a,size_t b){return values[a]<values[b];});State ranks(values.size());
        for(size_t k=0;k<index.size();){size_t end=k;while(end+1<index.size()&&values[index[end+1]]==values[index[k]])++end;double average=(k+end)/2.+1;for(size_t m=k;m<=end;++m)ranks[index[m]]=average/values.size();k=end+1;}return ranks;};
    const size_t n=scored.size(),items=c.items.size();std::vector<State> terms(items);
    for(size_t i=0;i<items;++i){State magnitude;for(size_t r:scored)magnitude.push_back(std::abs(result[r].error[i]));terms[i]=percentile(magnitude);}
    for(auto& item:c.items)item.weight=std::numeric_limits<double>::quiet_NaN();
    if(n){std::vector<double> weight(items,1.);
        // Correlations over the uniformly drawn cases (all scored cases without a search).
        const size_t based=base.size();
        if(based>2)for(size_t i=0;i<items;++i){double sum=0;for(size_t j=0;j<items;++j){double mi=0,mj=0,sij=0,sii=0,sjj=0;for(size_t k:base){mi+=terms[i][k];mj+=terms[j][k];}mi/=based;mj/=based;for(size_t k:base){sij+=(terms[i][k]-mi)*(terms[j][k]-mj);sii+=(terms[i][k]-mi)*(terms[i][k]-mi);sjj+=(terms[j][k]-mj)*(terms[j][k]-mj);}double r=i==j?1.:sii>0&&sjj>0?sij/std::sqrt(sii*sjj):0.;sum+=r*r;}weight[i]=1/sum;}
        double total=std::accumulate(weight.begin(),weight.end(),0.);for(size_t i=0;i<items;++i)c.items[i].weight=weight[i]/total;
        State deviation(n,0.);bool any=false;for(size_t k=0;k<n;++k){auto deviations=records[scored[k]]->find("deviations");double squares=0;size_t count=0;if(deviations!=records[scored[k]]->end())for(const auto& key:sampled){auto d=deviations->find(key);if(d!=deviations->end()&&finite(*d)){squares+=d->get<double>()*d->get<double>();++count;}}if(count){deviation[k]=std::sqrt(squares/count);any=true;}}
        c.nominal_weight=any?c.nominal_share:0.;auto nominalTerm=any?percentile(deviation):State(n,0.);
        for(size_t k=0;k<n;++k){auto& row=result[scored[k]];double fit=0;for(size_t i=0;i<items;++i)fit+=c.items[i].weight*terms[i][k];row.fit=fit;if(any)row.nominal=nominalTerm[k];row.score=(1-c.nominal_weight)*fit+c.nominal_weight*(any?nominalTerm[k]:0.);}}
    std::vector<size_t> order=scored;
    std::sort(order.begin(),order.end(),[&](size_t a,size_t b){return result[a].score<result[b].score||(result[a].score==result[b].score&&a<b);});
    c.scored=order.size();c.closest=std::min(order.size(),std::max<size_t>(10,size_t(std::ceil(.05*order.size()))));
    for(size_t k=0;k<order.size();++k){result[order[k]].rank=k+1;result[order[k]].closest=k<c.closest;}
    return result;
}
std::vector<CaseComparison> compare_cases(ComparisonSettings& c,const Json& records,const std::vector<std::string>& sampled){std::vector<const Json*> rows;rows.reserve(records.size());for(const auto& r:records)rows.push_back(&r);return compare_cases(c,rows,sampled);}
std::vector<std::string> sampled_keys(const StateSchema& schema,const Json& state){std::vector<std::string> keys;for(const auto& parameter:uncertainty_parameters(state))if(uncertainty_active(parameter,state)&&setting_number(schema,state,parameter.width)>0)keys.push_back(uncertainty_sample_key(parameter,state));return keys;}
// ---- result.txt (collection) -------------------------------------------------------------------------------------------
// Plain-text table: two spaces between columns, numeric columns right-aligned, a dashed rule under the header.
QString text_table(const QStringList& headers,const std::vector<QStringList>& rows){
    std::vector<int> width(headers.size());std::vector<bool> numeric(headers.size(),true);for(int c=0;c<headers.size();++c)width[c]=headers[c].size();
    for(const auto& row:rows)for(int c=0;c<row.size()&&c<headers.size();++c){width[c]=std::max(width[c],int(row[c].size()));QString value=row[c];value.remove('%');value.remove('*');value.remove('+');bool ok=value.isEmpty()||value=="N/A"||value=="-";if(!ok)value.toDouble(&ok);numeric[c]=numeric[c]&&ok;}
    auto line=[&](const QStringList& cells){QString text="  ";for(int c=0;c<headers.size();++c){QString value=c<cells.size()?cells[c]:QString{};text+=numeric[c]&&c>0?value.rightJustified(width[c]):value.leftJustified(width[c]);if(c+1<headers.size())text+="  ";}while(text.endsWith(' '))text.chop(1);return text+'\n';};
    QString text=line(headers);QStringList rule;for(int w:width)rule<<QString(w,'-');text+=line(rule);for(const auto& row:rows)text+=line(row);return text;
}
QString heading(const QString& title){return '\n'+title+'\n'+QString(title.size(),'-')+'\n';}
QString fixed(double value,int decimals=3){return std::isfinite(value)?QString::number(value,'f',decimals):QString("N/A");}
QString fixed(const Json& value,int decimals=3){return finite(value)?fixed(value.get<double>(),decimals):QString("N/A");}
// Differences carry an explicit sign (+ for positive values).
QString signed_fixed(double value,int decimals=3){auto text=fixed(value,decimals);return std::isfinite(value)&&value>0?"+"+text:text;}
QString unit_text(const Json& unit){auto text=unit.is_string()?str(unit.get<std::string>()):QString{};return text.isEmpty()||text=="1"?QString("-"):text;}
QString branch_label(const std::string& branch){static const std::map<std::string,QString> labels={{"hard","Body ballistic"},{"soft","Body parachute"},{"payload_hard","Payload ballistic"},{"payload_soft","Payload parachute"}};auto found=labels.find(branch);return found==labels.end()?str(branch):found->second;}
QString report_outcomes(const Json& stats,const Json& metadata){
    const QStringList headers={"Quantity","Unit","Valid","Median","P05","P95","Mean","SD"};
    std::vector<QStringList> rows;
    for(const auto& row:stats){auto key=row.at("summary_key").get<std::string>();QStringList cells={summary_plot_label(metadata,key),unit_text(row.at("unit")),cell(row.at("count")),fixed(row.at("p50")),fixed(row.at("p05")),fixed(row.at("p95")),fixed(row.at("mean")),finite(row.value("std_sample",Json(nullptr)))?QString::number(row.at("std_sample").get<double>(),'g',4):QString("N/A")};
        rows.push_back(cells);}
    return text_table(headers,rows);
}
// Smallest and largest value of every quantity with the wind that gives it.
QString report_grid_outcomes(const Json& records,const Json& metadata){
    std::vector<QStringList> rows;
    for(const auto& key:summary_keys(metadata)){size_t count=0;double low=INFINITY,high=-INFINITY;const Json* lowCase=nullptr;const Json* highCase=nullptr;
        for(const auto& r:records){if(!simulation_succeeded(r)||!r.contains("summary"))continue;auto v=r.at("summary").value(key,Json(nullptr));if(!finite(v))continue;++count;double x=v.get<double>();if(x<low){low=x;lowCase=&r;}if(x>high){high=x;highCase=&r;}}
        if(!count)continue;auto wind=[](const Json* r,const char* name){auto v=r->at("samples").value(name,Json(nullptr));return finite(v)?QString::number(v.get<double>(),'g',6):QString("N/A");};
        rows.push_back({summary_plot_label(metadata,key),unit_text(metadata.at("summary_variables").at(key).at("unit")),QString::number(count),fixed(low),wind(lowCase,"wind_speed_m_s"),wind(lowCase,"wind_direction_deg"),fixed(high),wind(highCase,"wind_speed_m_s"),wind(highCase,"wind_direction_deg")});}
    return rows.empty()?QString("  None.\n"):text_table({"Quantity","Unit","Valid","Min","at [m/s]","from [deg]","Max","at [m/s]","from [deg]"},rows);
}
QString report_landing(const Json& regions){
    if(regions.empty())return "  None.\n";
    std::vector<QStringList> rows;
    for(const auto& r:regions)rows.push_back({branch_label(r.at("branch")),QString::number(r.at("case_count").get<size_t>()),QString::number(r.at("inside_cases").get<size_t>()),fixed(r.at("empirical_coverage_percent"),1),number_text(r.at("center_latitude_deg").get<double>(),9),number_text(r.at("center_longitude_deg").get<double>(),10),fixed(r.at("semi_major_m"),1),fixed(r.at("semi_minor_m"),1),fixed(r.value("major_axis_bearing_deg",Json(nullptr)),1),str(r.at("geometry")),str(r.at("status"))});
    return text_table({"Branch","Valid","Inside","Inside [%]","Center lat [deg]","Center lon [deg]","Semi-major [m]","Semi-minor [m]","Bearing [deg]","Shape","Status"},rows);
}
// Best case of every search run (run 0: the uniformly drawn cases); records.size() when the run has no scored case.
struct RunBest {size_t run=0,cases=0,best=0;};
std::vector<RunBest> run_bests(const Json& records,const std::vector<CaseComparison>& rows){
    std::map<size_t,RunBest> runs;for(size_t r=0;r<records.size();++r){size_t run=records[r].value("search_run",size_t(0));auto [it,added]=runs.try_emplace(run,RunBest{run,0,records.size()});auto& b=it->second;++b.cases;if(rows[r].rank&&(b.best==records.size()||rows[r].rank<rows[b.best].rank))b.best=r;}
    std::vector<RunBest> result;for(const auto& [run,b]:runs)result.push_back(b);return result;
}
// Sampled input of a case relative to its range: value/nominal without azimuth wrapping, limits of the admissible interval.
struct SampledInput {double nominal=0,value=0,low=0,high=0,half=0;bool valid=false;QString limit()const{const double margin=1e-3*(high-low);return !(high>low)?QString("-"):value-low<=margin?QString("lower"):high-value<=margin?QString("upper"):QString("-");}};
SampledInput sampled_input(const Json& record,const std::string& key){
    SampledInput s;auto ranges=record.find("sampling_ranges"),deviations=record.find("deviations");if(ranges==record.end()||deviations==record.end()||!ranges->contains(key)||!deviations->contains(key))return s;
    const auto& q=ranges->at(key);double a=q.at("requested_min"),b=q.at("requested_max");s.nominal=(a+b)/2;s.half=(b-a)/2;s.value=s.nominal+deviations->at(key).get<double>()*s.half;s.low=q.at("effective_min");s.high=q.at("effective_max");s.valid=true;return s;
}
QStringList case_cells(const ComparisonSettings& c,const Json& record,const CaseComparison& row,const std::vector<std::string>& keys){
    QStringList cells={fixed(row.score,4),fixed(row.fit,4),fixed(row.nominal,4)};for(size_t i=0;i<c.items.size();++i)cells<<(c.items[i].point?fixed(row.error[i]):signed_fixed(row.error[i]));
    for(const auto& key:keys)cells<<fixed(record.at("samples").value(key,Json(nullptr)));return cells;
}
QStringList case_headers(const ComparisonSettings& c,const std::vector<std::string>& keys){
    QStringList headers={"Score","Fit","Nominal"};for(const auto& item:c.items)headers<<str(output_name(item.id))+(item.point?" distance [":" sim. - "+c.reference().toLower()+" [")+item.unit+"]";for(const auto& key:keys)headers<<str(key);return headers;
}
size_t best_case(const std::vector<CaseComparison>& rows){for(size_t r=0;r<rows.size();++r)if(rows[r].rank==1)return r;return rows.size();}
QString report_best(const StateSchema& schema,const Json& state,const Json& records,const std::vector<CaseComparison>& rows){
    size_t b=best_case(rows);if(b==rows.size())return "  None.\n";const auto& record=records[b];size_t run=record.value("search_run",size_t(0));
    QString text=text_table({"Case","Run","Score","Fit","Nominal"},{{str(record.at("case_id")),run?QString::number(run):QString("uniform"),fixed(rows[b].score,4),fixed(rows[b].fit,4),fixed(rows[b].nominal,4)}})+'\n';
    std::vector<QStringList> inputs;for(const auto& key:sampled_keys(schema,state)){auto s=sampled_input(record,key);if(!s.valid)continue;inputs.push_back({sample_axis_label(key),fixed(s.nominal),fixed(record.at("samples").value(key,Json(nullptr))),signed_fixed(s.value-s.nominal),fixed(s.low),fixed(s.high),s.limit()});}
    return text+(inputs.empty()?QString("  None.\n"):text_table({"Input","Nominal","Best","Best - nominal","Range min","Range max","At limit"},inputs));
}
// Sim. min / max and the nearest distance cover every scored or unscored valid case, so the last column tells whether the value was reached.
QString report_items(const ComparisonSettings& c,const Json& records,const std::vector<CaseComparison>& rows){
    if(c.items.empty())return "  None.\n";
    QString text;std::vector<QStringList> scalar,points;size_t b=best_case(rows);bool found=b<rows.size();
    for(size_t i=0;i<c.items.size();++i){const auto& item=c.items[i];State errors;for(const auto& row:rows)if(std::isfinite(row.error[i]))errors.push_back(row.error[i]);std::sort(errors.begin(),errors.end());QString none="N/A";
        if(item.point){Json p=found?landing_point(records[b],item.branch):Json(nullptr);points.push_back({item.label,number_text(item.latitude,9),number_text(item.longitude,10),p.is_null()?none:number_text(p.at("latitude").get<double>(),9),p.is_null()?none:number_text(p.at("longitude").get<double>(),10),found?fixed(rows[b].error[i],2):none,found?signed_fixed(rows[b].east[i],2):none,found?signed_fixed(rows[b].north[i],2):none,fixed(100*item.weight,1),errors.empty()?none:fixed(errors.front(),2)});}
        else{double low=errors.empty()?NAN:item.value+errors.front(),high=errors.empty()?NAN:item.value+errors.back();scalar.push_back({item.label,item.unit,fixed(item.value),found?fixed(item.value+rows[b].error[i]):none,found?signed_fixed(rows[b].error[i]):none,fixed(100*item.weight,1),fixed(low),fixed(high),errors.empty()?none:low<=item.value&&item.value<=high?QString("yes"):QString("no")});}}
    if(!points.empty())text+=text_table({"Item",c.reference()+" lat [deg]",c.reference()+" lon [deg]","Best lat [deg]","Best lon [deg]","Distance [m]","East [m]","North [m]","Weight [%]","Nearest [m]"},points);
    if(!scalar.empty())text+=(text.isEmpty()?"":"\n")+text_table({"Item","Unit",c.reference(),"Best","Best - "+c.reference().toLower(),"Weight [%]","Sim. min","Sim. max",c.reference()+" in range"},scalar);
    return text;
}
// Best case of each run; different runs can end at different inputs.
QString report_runs(const StateSchema& schema,const Json& state,const ComparisonSettings& c,const Json& records,const std::vector<CaseComparison>& rows){
    if(!c.scored)return "  None.\n";auto keys=sampled_keys(schema,state);std::vector<QStringList> table;
    for(const auto& b:run_bests(records,rows)){QStringList cells={b.run?QString::number(b.run):QString("uniform"),QString::number(b.cases)};if(b.best==records.size())cells<<"N/A";else cells<<str(records[b.best].at("case_id"))<<QString::number(rows[b.best].rank)<<case_cells(c,records[b.best],rows[b.best],keys);table.push_back(cells);}
    return text_table(QStringList{"Run","Cases","Best case","Rank"}+case_headers(c,keys),table);
}
QString report_closest(const StateSchema& schema,const Json& state,const ComparisonSettings& c,const Json& records,const std::vector<CaseComparison>& rows){
    auto keys=sampled_keys(schema,state);std::vector<size_t> order;for(size_t r=0;r<rows.size();++r)if(rows[r].rank&&rows[r].rank<=10)order.push_back(r);if(order.empty())return "  None.\n";
    std::sort(order.begin(),order.end(),[&](size_t a,size_t b){return rows[a].rank<rows[b].rank;});std::vector<QStringList> table;
    for(size_t r:order){size_t run=records[r].value("search_run",size_t(0));table.push_back(QStringList{QString::number(rows[r].rank),str(records[r].at("case_id")),run?QString::number(run):QString("uniform")}+case_cells(c,records[r],rows[r],keys));}
    return text_table(QStringList{"Rank","Case","Run"}+case_headers(c,keys),table);
}
QString report_sampling(const StateSchema& schema,const Json& state,const Json& records){
    std::vector<QStringList> rows;
    for(const auto& parameter:uncertainty_parameters(state)){
        if(!uncertainty_active(parameter,state))continue;double width=setting_number(schema,state,parameter.width);if(width<=0)continue;auto key=uncertainty_sample_key(parameter,state);
        double requestedLow=INFINITY,requestedHigh=-INFINITY,usedLow=INFINITY,usedHigh=-INFINITY,observedLow=INFINITY,observedHigh=-INFINITY;size_t bounded=0,count=0;
        for(const auto& row:records){const auto ranges=row.find("sampling_ranges");if(ranges!=row.end()&&ranges->contains(key)){const auto& r=ranges->at(key);requestedLow=std::min(requestedLow,r.at("requested_min").get<double>());requestedHigh=std::max(requestedHigh,r.at("requested_max").get<double>());usedLow=std::min(usedLow,r.at("effective_min").get<double>());usedHigh=std::max(usedHigh,r.at("effective_max").get<double>());bounded+=r.value("bounded",false);++count;}if(row.contains("samples")&&row.at("samples").contains(key)){double x=row.at("samples").at(key);observedLow=std::min(observedLow,x);observedHigh=std::max(observedHigh,x);}}
        auto range=[](double a,double b){return std::isfinite(a)?fixed(a)+" .. "+fixed(b):QString("N/A");};
        rows.push_back({sample_axis_label(key),QString(uncertainty_one_sided(key)?"+ ":"+/- ")+fixed(width)+" "+str(uncertainty_width_unit(parameter,state)),range(requestedLow,requestedHigh),range(usedLow,usedHigh),std::isfinite(usedLow)?fixed((usedLow+usedHigh)/2):QString("N/A"),range(observedLow,observedHigh),QString("%1 / %2").arg(bounded).arg(count)});}
    if(rows.empty())return "  None.\n";
    return text_table({"Input","Width","Requested","Used","Used midpoint","Observed","Limited cases"},rows);
}
QString report_convergence(const Json& records,const Json& metadata){
    auto series=collection_convergence(records,metadata);std::map<std::string,std::vector<Json>> grouped;for(const auto& row:series)if(row.contains("summary_key"))grouped[row.at("summary_key").get<std::string>()].push_back(row);
    std::vector<QStringList> rows;size_t previousN=0;
    for(const auto& key:summary_keys(metadata)){auto found=grouped.find(key);if(found==grouped.end())continue;const auto& last=found->second.back();if(!last.contains("p95"))continue;QString change="N/A";
        if(found->second.size()>1){const auto& previous=found->second[found->second.size()-2];previousN=previous.at("checkpoint_cases").get<size_t>();if(finite(previous.value("p95",Json(nullptr)))&&finite(last.at("p95")))change=signed_fixed(last.at("p95").get<double>()-previous.at("p95").get<double>());}
        rows.push_back({summary_plot_label(metadata,key),unit_text(last.at("unit")),fixed(last.at("p95")),fixed(last.value("p95_ci95_low",Json(nullptr))),fixed(last.value("p95_ci95_high",Json(nullptr))),change});}
    if(rows.empty())return "  None.\n";
    return text_table({"Quantity","Unit","P95","P95 95% low","P95 95% high",previousN?QString("Change since n=%1").arg(previousN):QString("Change")},rows);
}
struct SensitivityRow;
QString report_sensitivity(const std::vector<SensitivityRow>&);
std::vector<double> sweep_directions(const Json& records);
// How many landings the allowed zones hold; for a wind grid also which speeds and directions.
QString report_landing_area(const Json& state,const Json& records,const std::vector<LandingZone>& zones,bool monte){
    std::vector<QStringList> rows;QString grids;
    for(const auto& branch:branches){if(!landing_branch_enabled(state,branch))continue;size_t valid=0,inside=0;double least=INFINITY;std::map<std::pair<double,double>,QString> marks;std::set<double> speeds;
        for(const auto& r:records){const auto check=landing_check(zones,r,branch);if(check){++valid;inside+=check->inside;least=std::min(least,check->margin);}
            if(!monte){const double speed=r.at("samples").at("wind_speed_m_s"),direction=r.at("samples").at("wind_direction_deg");speeds.insert(speed);marks[{speed,direction}]=check?check->inside?"o":"x":"-";}}
        const auto [low,high]=wilson(inside,valid);QStringList row={branch_label(branch),QString::number(valid),QString::number(inside),valid?fixed(100.*inside/valid,1):QString("N/A")};if(monte)row<<fixed(low,1)<<fixed(high,1);row<<(valid?fixed(least,1):QString("N/A"));rows.push_back(row);
        if(!monte&&valid){const auto directions=sweep_directions(records);QStringList header={"Wind [m/s]"};for(double d:directions)header<<QString::number(d,'g',6);std::vector<QStringList> lines;for(double speed:speeds){QStringList line={QString::number(speed,'g',6)};for(double d:directions){auto found=marks.find({speed,d});line<<(found==marks.end()?QString("-"):found->second);}lines.push_back(line);}
            grids+="\n  "+branch_label(branch)+" by wind speed and direction [deg] (o: inside, x: outside, -: no landing)\n"+text_table(header,lines);}}
    QStringList header={"Branch","Valid","Inside","Inside [%]"};if(monte)header<<"95% low"<<"95% high";header<<"Least margin [m]";return text_table(header,rows)+grids;
}
QString collection_report(const StateSchema& schema,const Json& state,const Json& records,const Json& metadata,uint64_t seed,const Json& stats,const Json& regions,const ComparisonSettings& c,const std::vector<CaseComparison>& rows,bool monte,const std::vector<SensitivityRow>* sensitivity=nullptr){
    size_t successful=0,outputFailed=0;for(const auto& r:records){successful+=simulation_succeeded(r);outputFailed+=simulation_succeeded(r)&&!r.value("success",false);}auto [low,high]=wilson(successful,records.size());
    QString title="Polaris "+QString(monte?"Monte Carlo":"Grid")+" Result",text=title+'\n'+QString(title.size(),'=')+'\n';int section=0;auto next=[&](const QString& name){return heading(QString("%1. %2").arg(++section).arg(name));};
    // Summary lines share one label width.
    auto field=[](const QString& label,const QString& value){return "  "+label.leftJustified(12)+": "+value+'\n';};
    text+=heading("Summary");
    text+=field("Version",QString::fromStdString(version_label()));
    text+=field("Cases",QString("%1 requested | %2 valid | %3 failed | %4 output-only failed").arg(records.size()).arg(successful).arg(records.size()-successful).arg(outputFailed));
    if(monte){text+=field("Completion",(records.empty()?QString("N/A"):fixed(100.*successful/records.size(),1)+" %")+" (Wilson 95%: "+fixed(low,1)+" .. "+fixed(high,1)+" %)")+field("Seed",QString::number(seed));
        QStringList widths;for(const auto& parameter:uncertainty_parameters(state))if(uncertainty_active(parameter,state)){double width=setting_number(schema,state,parameter.width);if(width>0){auto key=uncertainty_sample_key(parameter,state);widths<<sensitivity_short_label(key)+(uncertainty_one_sided(key)?" + ":" +/- ")+QString::number(width,'g',6)+" "+str(uncertainty_width_unit(parameter,state));}}
        text+=field("Distribution",normal_sampling(state)?QString("normal (3 sigma = width, cut at the width)"):QString("uniform"));
        text+=field("Sampled",widths.isEmpty()?QString("none"):widths.join(", "));
        text+=field("Comparison",c.enabled()?QString("%6 | %1 item%2 | times from %3 | score weights fit %4 % / nominal %5 %").arg(c.items.size()).arg(c.items.size()==1?"":"s").arg(c.liftoff?"liftoff":"ignition").arg(fixed(100*(1-c.nominal_weight),0),fixed(100*c.nominal_weight,0),c.nominal()?"nominal result":"input values"):QString("off"));
        size_t uniform=0,runs=0;for(const auto& r:records){size_t run=r.value("search_run",size_t(0));uniform+=run==0;runs=std::max(runs,run);}
        if(runs)text+=field("Search",QString("%1 uniform cases | %2 CMA-ES cases in %3 run%4").arg(uniform).arg(records.size()-uniform).arg(runs).arg(runs==1?"":"s"));if(c.enabled())text+=field("Scored",QString("%1 of %2 cases").arg(c.scored).arg(records.size()));}
    if(!monte){std::set<double> speeds,directions;for(const auto& r:records){auto samples=r.find("samples");if(samples==r.end())continue;if(finite(samples->value("wind_speed_m_s",Json(nullptr))))speeds.insert(samples->at("wind_speed_m_s").get<double>());if(finite(samples->value("wind_direction_deg",Json(nullptr))))directions.insert(samples->at("wind_direction_deg").get<double>());}
        if(!speeds.empty()&&!directions.empty())text+=field("Wind grid",QString("%1 speeds (%2 .. %3 m/s) x %4 directions (%5 .. %6 deg)").arg(speeds.size()).arg(QString::number(*speeds.begin(),'g',6),QString::number(*speeds.rbegin(),'g',6)).arg(directions.size()).arg(QString::number(*directions.begin(),'g',6),QString::number(*directions.rbegin(),'g',6)));}
    const bool search=monte&&c.enabled();
    if(search){text+=next("Best case")+report_best(schema,state,records,rows);text+=next("Comparison items")+report_items(c,records,rows);text+=next("Search runs")+report_runs(schema,state,c,records,rows);text+=next("Closest cases")+report_closest(schema,state,c,records,rows);text+=next("Sampled inputs")+report_sampling(schema,state,records);}
    else text+=next("Outcomes")+(monte?report_outcomes(stats,metadata):report_grid_outcomes(records,metadata));
    if(const auto zones=landing_zones(state);!search&&!zones.empty())text+=next("Landing area")+report_landing_area(state,records,zones,monte);
    if(monte&&!search){text+=next("Landing regions (sample 95%)")+report_landing(regions);
        text+=next("Sampled inputs")+report_sampling(schema,state,records);
        text+=next("Sampling stability")+report_convergence(records,metadata);
        if(sensitivity)text+=next("Sensitivity (first-order index, bootstrap 95%)")+report_sensitivity(*sensitivity);}
    text+=next("Failures");std::vector<QStringList> failures;for(const auto& r:records)if(!simulation_succeeded(r))failures.push_back({str(r["case_id"]),"simulation",str(r.value("error",std::string("failed")))});for(const auto& r:records)if(simulation_succeeded(r)&&!r.value("success",false))failures.push_back({str(r["case_id"]),"output only",str(r.value("error",r.value("sil_output_error",std::string("output failed"))))});
    text+=failures.empty()?QString("  None.\n"):text_table({"Case","Kind","Error"},failures);
    return text;
}
void fit_scatter_trend(MonteCarloScatterPanel& panel){
    if(panel.x.size()<2)return;auto limits=std::minmax_element(panel.x.begin(),panel.x.end());double lo=*limits.first,hi=*limits.second;if(!(hi>lo))return;
    double center=lo*.5+hi*.5,scale=(hi-lo)*.5,mean=std::accumulate(panel.y.begin(),panel.y.end(),0.)/panel.y.size();
    if(!std::isfinite(scale)||scale<=0||!std::isfinite(mean))return;
    State normalized;normalized.reserve(panel.x.size());double total=0;for(size_t i=0;i<panel.x.size();++i){normalized.push_back((panel.x[i]-center)/scale);double delta=panel.y[i]-mean;total+=delta*delta;}
    std::set<double> distinct(panel.x.begin(),panel.x.end());int degree=panel.x.size()>=6&&distinct.size()>=3&&total>0?2:1;
    for(;degree>=1;--degree){std::array<State,3> q;std::array<std::array<double,3>,3> r{};std::array<double,3> coefficients{},rhs{};bool rank=true;
        for(int column=0;column<=degree;++column){auto& v=q[column];v.resize(panel.x.size());for(size_t i=0;i<v.size();++i)v[i]=column==0?1.:column==1?normalized[i]:normalized[i]*normalized[i];
            // Center/scale x and use reorthogonalized QR rather than normal equations.
            for(int pass=0;pass<2;++pass)for(int previous=0;previous<column;++previous){double projection=std::inner_product(q[previous].begin(),q[previous].end(),v.begin(),0.);r[previous][column]+=projection;for(size_t i=0;i<v.size();++i)v[i]-=projection*q[previous][i];}
            double length=std::sqrt(std::inner_product(v.begin(),v.end(),v.begin(),0.));if(length<=64*std::numeric_limits<double>::epsilon()*std::sqrt(double(v.size()))){rank=false;break;}r[column][column]=length;
            for(size_t i=0;i<v.size();++i){v[i]/=length;rhs[column]+=v[i]*(panel.y[i]-mean);}
        }if(!rank)continue;
        for(int column=degree;column>=0;--column){double value=rhs[column];for(int next=column+1;next<=degree;++next)value-=r[column][next]*coefficients[next];coefficients[column]=value/r[column][column];}
        auto value=[&](double x){double t=(x-center)/scale;return mean+coefficients[0]+t*(coefficients[1]+t*coefficients[2]);};
        double residual=0;for(size_t i=0;i<panel.x.size();++i){double delta=panel.y[i]-value(panel.x[i]);residual+=delta*delta;}
        State x,y;for(int i=0;i<=64;++i){double at=i==64?hi:lo+(hi-lo)*i/64,fit=value(at);if(!std::isfinite(fit)){rank=false;break;}x.push_back(at);y.push_back(fit);}if(!rank)continue;
        panel.trend_x=std::move(x);panel.trend_y=std::move(y);panel.trend_degree=degree;if(total>0)panel.r_squared=std::clamp(1-residual/total,0.,1.);return;
    }
}
QImage canvas(int width,int height){QImage img(width,height,QImage::Format_ARGB32_Premultiplied);img.fill(Qt::white);return img;}
void centered(QPainter& p,const QRectF& rect,const QString& text){p.setPen(Qt::black);p.drawText(rect,Qt::AlignCenter|Qt::TextWordWrap,text);}
void plot_title(QPainter& p,int width,const QString& title){p.setRenderHint(QPainter::Antialiasing);p.setFont(plot_font(26,QFont::DemiBold));centered(p,{20,10,double(width-40),40},title);}
// Sample-based sensitivity (comparison Off). Uses the uniformly drawn, successfully simulated cases only, so the
// indices refer to the sampling widths actually requested; no extra flight is computed.
// Input coordinate: the normalised deviation recorded at the draw (monotone in the drawn value and free of the
// 0/360 deg wrap). First-order index: given-data estimate from equal-count bins of the input (correlation ratio,
// bias-adjusted for the number of bins, negative estimates reported as 0). Interval: bootstrap percentiles from the seed, shifted by the bootstrap bias.
// Rank regression: standardised rank regression coefficients of all inputs together and its R^2; inputs sampled over
// a half turn or more of a direction are left out of the regression (a periodic effect has no monotone sign).
struct SensitivityRow {std::string response,input;QString response_label,unit;size_t cases=0,bins=0,rank=0;double index=std::numeric_limits<double>::quiet_NaN(),low=std::numeric_limits<double>::quiet_NaN(),high=std::numeric_limits<double>::quiet_NaN(),srrc=std::numeric_limits<double>::quiet_NaN(),r2=std::numeric_limits<double>::quiet_NaN();};
constexpr size_t sensitivity_bootstrap=200;
State average_ranks(const State& v){std::vector<size_t> order(v.size());std::iota(order.begin(),order.end(),size_t(0));std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b){return v[a]<v[b];});State r(v.size());
    for(size_t i=0;i<order.size();){size_t j=i;while(j+1<order.size()&&v[order[j+1]]==v[order[i]])++j;double rank=(i+j)/2.+1;for(size_t k=i;k<=j;++k)r[order[k]]=rank;i=j+1;}return r;}
double first_order_index(const State& y,const std::vector<size_t>& bin,size_t bins,const std::vector<size_t>& pick){
    std::vector<double> sum(bins,0.);std::vector<size_t> count(bins,0);double total=0;for(size_t i:pick){sum[bin[i]]+=y[i];++count[bin[i]];total+=y[i];}const double n=double(pick.size()),mean=total/n;
    double sst=0;for(size_t i:pick)sst+=(y[i]-mean)*(y[i]-mean);if(!(sst>0))return std::numeric_limits<double>::quiet_NaN();
    double ssb=0;size_t used=0;for(size_t b=0;b<bins;++b)if(count[b]){double m=sum[b]/count[b];ssb+=count[b]*(m-mean)*(m-mean);++used;}if(n<=used)return std::numeric_limits<double>::quiet_NaN();
    return std::clamp(1-(1-ssb/sst)*(n-1)/(n-used),0.,1.);}
// Solves the normal equations of standardised ranks; false when they are singular.
bool rank_regression(const std::vector<State>& x,const State& y,State& coefficient,double& r2){
    const size_t k=x.size(),n=y.size();coefficient.assign(k,std::numeric_limits<double>::quiet_NaN());r2=std::numeric_limits<double>::quiet_NaN();if(!k||n<=k+1)return false;
    auto standard=[&](const State& v){State r=average_ranks(v);double m=std::accumulate(r.begin(),r.end(),0.)/n,s=0;for(double& e:r){e-=m;s+=e*e;}s=std::sqrt(s);if(s>0)for(double& e:r)e/=s;return r;};
    std::vector<State> z;for(const auto& v:x)z.push_back(standard(v));State w=standard(y);std::vector<State> a(k,State(k+1,0.));
    for(size_t i=0;i<k;++i){for(size_t j=0;j<k;++j)for(size_t c=0;c<n;++c)a[i][j]+=z[i][c]*z[j][c];for(size_t c=0;c<n;++c)a[i][k]+=z[i][c]*w[c];}const State xy=[&]{State r(k);for(size_t i=0;i<k;++i)r[i]=a[i][k];return r;}();
    for(size_t col=0;col<k;++col){size_t pivot=col;for(size_t r=col+1;r<k;++r)if(std::abs(a[r][col])>std::abs(a[pivot][col]))pivot=r;if(!(std::abs(a[pivot][col])>1e-10))return false;std::swap(a[col],a[pivot]);for(size_t r=0;r<k;++r)if(r!=col){double f=a[r][col]/a[col][col];for(size_t c=col;c<=k;++c)a[r][c]-=f*a[col][c];}}
    double explained=0;for(size_t i=0;i<k;++i){coefficient[i]=a[i][k]/a[i][i];explained+=coefficient[i]*xy[i];}r2=explained;return true;}
std::vector<SensitivityRow> collection_sensitivity(const StateSchema& schema,const Json& state,const Json& records,const Json& metadata,uint64_t seed){
    std::vector<SensitivityRow> result;const auto inputs=sampled_keys(schema,state);if(inputs.empty())return result;
    // Periodic inputs sampled over at least a half turn.
    std::vector<char> periodic(inputs.size(),0);for(size_t j=0;j<inputs.size();++j)if(inputs[j]=="launch_azimuth_deg"||inputs[j]=="wind_direction_offset_deg")for(const auto& r:records){auto ranges=r.find("sampling_ranges");if(ranges!=r.end()&&ranges->contains(inputs[j])){const auto& range=ranges->at(inputs[j]);periodic[j]=range.at("effective_max").get<double>()-range.at("effective_min").get<double>()>=180-1e-9;break;}}
    struct Response {std::string key;QString label,unit;std::function<double(const Json&)> value;};std::vector<Response> responses;
    for(const auto& key:summary_keys(metadata))responses.push_back({key,summary_plot_label(metadata,key),unit_text(metadata.at("summary_variables").at(key).at("unit")),[key](const Json& r){auto s=r.find("summary");if(s==r.end())return std::numeric_limits<double>::quiet_NaN();auto v=s->find(key);return v!=s->end()&&finite(*v)?v->get<double>():std::numeric_limits<double>::quiet_NaN();}});
    // Landing points split along and across the mean landing direction of the cases (from the launch point; across: positive to the right).
    const double lat0=state.contains("launch.latitude")?schema.numeric_value("launch.latitude",state.at("launch.latitude")):0,lon0=state.contains("launch.longitude")?schema.numeric_value("launch.longitude",state.at("launch.longitude")):0;
    for(const auto& branch:branches){double east=0,north=0;size_t count=0;for(const auto& r:records){if(r.value("search_run",size_t(0)))continue;auto point=landing_point(r,branch);if(point.is_null())continue;auto d=local_offset(point.at("latitude"),point.at("longitude"),lat0,lon0);east+=d.x();north+=d.y();++count;}
        double length=std::hypot(east,north);if(!count||!(length>1e-6))continue;const double ue=east/length,un=north/length;auto name=branch_label(branch);
        for(int across=0;across<2;++across)responses.push_back({branch+(across?"_landing_across_m":"_landing_along_m"),name+(across?" landing across mean direction":" landing along mean direction"),"m",[=](const Json& r){auto point=landing_point(r,branch);if(point.is_null())return std::numeric_limits<double>::quiet_NaN();auto d=local_offset(point.at("latitude"),point.at("longitude"),lat0,lon0);return across?d.x()*un-d.y()*ue:d.x()*ue+d.y()*un;}});}
    for(size_t q=0;q<responses.size();++q){const auto& response=responses[q];State y;std::vector<State> x(inputs.size());
        for(const auto& r:records){if(r.value("search_run",size_t(0))||!simulation_succeeded(r))continue;double value=response.value(r);if(!std::isfinite(value))continue;auto deviations=r.find("deviations");if(deviations==r.end())continue;State row;for(const auto& key:inputs){auto d=deviations->find(key);if(d==deviations->end()||!finite(*d))break;row.push_back(d->get<double>());}if(row.size()!=inputs.size())continue;y.push_back(value);for(size_t j=0;j<inputs.size();++j)x[j].push_back(row[j]);}
        if(y.empty())continue;// branch not computed (disabled or no successful case)
        const size_t n=y.size();const size_t bins=std::clamp<size_t>(size_t(std::lround(std::sqrt(double(n)))),2,50);
        std::vector<SensitivityRow> rows(inputs.size());for(size_t j=0;j<inputs.size();++j){auto& row=rows[j];row.response=response.key;row.input=inputs[j];row.response_label=response.label;row.unit=response.unit;row.cases=n;row.bins=n>=2*bins?bins:0;}
        double ymin=n?*std::min_element(y.begin(),y.end()):0,ymax=n?*std::max_element(y.begin(),y.end()):0;
        if(n>=8&&ymax>ymin){std::vector<size_t> all(n);std::iota(all.begin(),all.end(),size_t(0));
            // Bootstrap draws are shared by every input of one response and derived from the run seed only.
            std::mt19937_64 random(seed^(0x9e3779b97f4a7c15ULL*(q+1)));std::vector<std::vector<size_t>> draws(sensitivity_bootstrap,std::vector<size_t>(n));for(auto& draw:draws)for(auto& i:draw)i=size_t(random()%n);
            for(size_t j=0;j<inputs.size();++j){auto ranks=average_ranks(x[j]);std::vector<size_t> bin(n);for(size_t i=0;i<n;++i)bin[i]=std::min(bins-1,size_t((ranks[i]-1)*bins/n));
                rows[j].index=first_order_index(y,bin,bins,all);State boot;boot.reserve(draws.size());for(const auto& draw:draws){double s=first_order_index(y,bin,bins,draw);if(std::isfinite(s))boot.push_back(s);}
                if(boot.size()>=draws.size()/2&&std::isfinite(rows[j].index)){std::sort(boot.begin(),boot.end());
                    // Resampling with repeats inflates the binned estimate; the percentile interval is shifted by the bootstrap bias.
                    double bias=std::accumulate(boot.begin(),boot.end(),0.)/boot.size()-rows[j].index;rows[j].low=std::clamp(quantile(boot,.025)-bias,0.,1.);rows[j].high=std::clamp(quantile(boot,.975)-bias,0.,1.);}}
            std::vector<State> regression;std::vector<size_t> columns;for(size_t j=0;j<inputs.size();++j){bool constant=*std::min_element(x[j].begin(),x[j].end())==*std::max_element(x[j].begin(),x[j].end());if(!periodic[j]&&!constant){regression.push_back(x[j]);columns.push_back(j);}}
            State coefficient;double r2;if(rank_regression(regression,y,coefficient,r2))for(size_t c=0;c<columns.size();++c){rows[columns[c]].srrc=coefficient[c];}for(auto& row:rows)row.r2=r2;}
        std::vector<size_t> order(rows.size());std::iota(order.begin(),order.end(),size_t(0));std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b){double sa=std::isfinite(rows[a].index)?rows[a].index:-1,sb=std::isfinite(rows[b].index)?rows[b].index:-1;return sa>sb;});
        for(size_t r=0;r<order.size();++r)if(std::isfinite(rows[order[r]].index))rows[order[r]].rank=r+1;
        result.insert(result.end(),rows.begin(),rows.end());}
    return result;
}
Json sensitivity_table(const StateSchema& schema,const Json& state,const std::vector<SensitivityRow>& rows){
    std::map<std::string,std::pair<double,std::string>> widths;for(const auto& parameter:uncertainty_parameters(state))if(uncertainty_active(parameter,state))widths[uncertainty_sample_key(parameter,state)]={setting_number(schema,state,parameter.width),uncertainty_width_unit(parameter,state)};
    auto num=[](double v){return std::isfinite(v)?Json(v):Json(nullptr);};Json out=Json::array();
    for(const auto& row:rows){auto w=widths.find(row.input);out.push_back({{"summary_key",row.response},{"quantity",row.response_label.toStdString()},{"unit",row.unit.toStdString()},{"input",row.input},{"input_label",sample_axis_label(row.input).toStdString()},{"input_width",w==widths.end()?Json(nullptr):Json(w->second.first)},{"input_width_unit",w==widths.end()?Json(nullptr):Json(w->second.second)},{"cases",row.cases},{"bins",row.bins?Json(row.bins):Json(nullptr)},{"first_order_index",num(row.index)},{"first_order_ci95_low",num(row.low)},{"first_order_ci95_high",num(row.high)},{"first_order_rank",row.rank?Json(row.rank):Json(nullptr)},{"srrc",num(row.srrc)},{"rank_regression_r2",num(row.r2)}});}
    return out;
}
const std::vector<std::string> sensitivity_columns={"summary_key","quantity","unit","input","input_label","input_width","input_width_unit","cases","bins","first_order_index","first_order_ci95_low","first_order_ci95_high","first_order_rank","srrc","rank_regression_r2"};
QString report_sensitivity(const std::vector<SensitivityRow>& rows){
    std::vector<QStringList> table;std::vector<std::string> order;std::map<std::string,std::vector<const SensitivityRow*>> grouped;for(const auto& row:rows){if(!grouped.count(row.response))order.push_back(row.response);grouped[row.response].push_back(&row);}
    for(const auto& key:order){auto group=grouped[key];std::stable_sort(group.begin(),group.end(),[](const auto* a,const auto* b){return (a->rank?a->rank:SIZE_MAX)<(b->rank?b->rank:SIZE_MAX);});
        QStringList cells={group.front()->response_label,group.front()->unit,QString::number(group.front()->cases),fixed(group.front()->r2,2)};
        for(size_t i=0;i<3;++i){if(i<group.size()&&group[i]->rank){const auto& r=*group[i];cells<<sensitivity_short_label(r.input)+" "+fixed(r.index,2)+" ("+fixed(r.low,2)+" .. "+fixed(r.high,2)+")"+(std::isfinite(r.srrc)?(r.srrc>=0?" +":" -"):QString{});}else cells<<"-";}
        table.push_back(cells);}
    if(table.empty())return "  None.\n";
    return text_table({"Quantity","Unit","Cases","Rank R2","1st","2nd","3rd"},table);
}
QImage sensitivity_image(const std::vector<SensitivityRow>& rows){
    static const std::vector<std::string> shown={"launch_clear_velocity_m_s","apogee_altitude_m","max_dynamic_pressure_pa","hard_landing_along_m","hard_landing_across_m","soft_landing_along_m","soft_landing_across_m"};
    std::vector<std::vector<const SensitivityRow*>> panels;for(const auto& key:shown){std::vector<const SensitivityRow*> group;for(const auto& row:rows)if(row.response==key)group.push_back(&row);if(!group.empty())panels.push_back(group);}
    const size_t inputs=panels.empty()?1:panels.front().size();const int columns=2,width=1700,panelHeight=130+int(inputs)*40,header=70;const int panelRows=std::max(1,int((panels.size()+1)/2));
    auto img=canvas(width,header+panelRows*panelHeight+20);QPainter p(&img);plot_title(p,width,"First-order sensitivity indices of the sampled inputs");
    if(panels.empty()){p.setFont(plot_font(22));centered(p,{40,double(header+20),double(width-80),60},"No active input has a nonzero sampling width, or no case succeeded.");return img;}
    for(size_t k=0;k<panels.size();++k){const auto& group=panels[k];double left=(k%columns)*(width/columns),top=header+(k/columns)*panelHeight;QRectF area(left+290,top+70,width/columns-380,double(group.size())*40);
        p.setPen(Qt::black);p.setFont(plot_font(19,QFont::DemiBold));centered(p,{left+20,top+4,double(width/columns-40),60},group.front()->response_label+QString("\n%1 cases, rank regression R2 %2").arg(group.front()->cases).arg(fixed(group.front()->r2,2)));
        p.setFont(plot_font(14));for(int t=0;t<=4;++t){double x=area.left()+area.width()*t/4.;p.setPen(QPen(QColor("#dddddd"),1));p.drawLine(QPointF(x,area.top()),QPointF(x,area.bottom()));p.setPen(Qt::black);centered(p,{x-30,area.bottom()+2,60,22},QString::number(t/4.,'f',2));}
        for(size_t j=0;j<group.size();++j){const auto& r=*group[j];double y=area.top()+j*40+20;p.setPen(Qt::black);p.setFont(plot_font(16));p.drawText(QRectF(left+10,y-15,270,30),Qt::AlignRight|Qt::AlignVCenter,sensitivity_short_label(r.input)+(std::isfinite(r.srrc)?(r.srrc>=0?" (+)":" (-)"):QString{}));
            if(!std::isfinite(r.index)){p.drawText(QRectF(area.left()+6,y-15,200,30),Qt::AlignLeft|Qt::AlignVCenter,"N/A");continue;}
            p.fillRect(QRectF(area.left(),y-11,area.width()*r.index,22),QColor("#1f77b4"));
            if(std::isfinite(r.low)){p.setPen(QPen(Qt::black,1.6));double a=area.left()+area.width()*r.low,b=area.left()+area.width()*r.high;p.drawLine(QPointF(a,y),QPointF(b,y));p.drawLine(QPointF(a,y-7),QPointF(a,y+7));p.drawLine(QPointF(b,y-7),QPointF(b,y+7));}
            p.setPen(Qt::black);p.drawText(QRectF(area.right()+8,y-15,80,30),Qt::AlignLeft|Qt::AlignVCenter,fixed(r.index,2));}
        p.setPen(QPen(Qt::black,1.2));p.setBrush(Qt::NoBrush);p.drawRect(area);}
    return img;
}
QImage distributions(const Json& records,const Json& metadata){
    std::vector<std::string> keys;for(const auto& k:summary_keys(metadata))if(!values(records,k).empty())keys.push_back(k);constexpr int columns=3,cellWidth=580,cellHeight=355;auto img=canvas(columns*cellWidth,std::max(450,int((keys.size()+columns-1)/columns)*cellHeight+110));QPainter p(&img);p.setRenderHint(QPainter::Antialiasing);p.setFont(plot_font(26,QFont::DemiBold));centered(p,{0,10,double(img.width()),38},"Monte Carlo outcome distributions");if(keys.empty())centered(p,{0,70,double(img.width()),260},"No valid simulation results");
    for(size_t i=0;i<keys.size();++i){auto v=values(records,keys[i]);std::sort(v.begin(),v.end());double lo=v.front(),hi=v.back(),p05=quantile(v,.05),median=quantile(v,.5),p95=quantile(v,.95);if(lo==hi){lo-=.5;hi+=.5;}size_t bins=std::max<size_t>(1,std::min<size_t>(50,size_t(std::ceil(std::sqrt(v.size())))));std::vector<size_t> counts(bins);for(double value:v)++counts[std::min(bins-1,size_t((value-lo)/(hi-lo)*bins))];double maximum=100.*(*std::max_element(counts.begin(),counts.end()))/v.size();auto x=plot_axis(lo,hi,false,4),y=plot_axis(0,maximum,true,4);double left=(i%columns)*cellWidth,top=60+(i/columns)*cellHeight;QRectF r(left+75,top+38,460,205);auto px=[&](double value){return r.left()+(value-x.lower)/(x.upper-x.lower)*r.width();};auto py=[&](double value){return r.bottom()-(value-y.lower)/(y.upper-y.lower)*r.height();};p.setFont(plot_font(17));centered(p,{left+30,top,520,30},summary_plot_axis(metadata,keys[i]));p.fillRect(QRectF(px(p05),r.top(),px(p95)-px(p05),r.height()),QColor("#e7f1fa"));
        for(double tick:x.ticks){double pos=px(tick);p.setPen(QColor("#dddddd"));p.drawLine(QPointF(pos,r.top()),QPointF(pos,r.bottom()));p.setPen(Qt::black);centered(p,{pos-46,r.bottom()+4,92,23},x.label(tick));}for(double tick:y.ticks){double pos=py(tick);p.setPen(QColor("#dddddd"));p.drawLine(QPointF(r.left(),pos),QPointF(r.right(),pos));p.setPen(Qt::black);p.drawText(QRectF(left+7,pos-11,60,22),Qt::AlignRight|Qt::AlignVCenter,y.label(tick)+"%");}
        for(size_t j=0;j<bins;++j){double a=px(lo+(hi-lo)*j/bins),b=px(lo+(hi-lo)*(j+1)/bins),value=100.*counts[j]/v.size();p.fillRect(QRectF(a,py(value),std::max(1.,b-a-1),r.bottom()-py(value)),QColor(31,119,180,170));}p.setBrush(Qt::NoBrush);p.setPen(Qt::black);p.drawRect(r);auto line=[&](double value,QColor color,Qt::PenStyle style){if(value<x.lower||value>x.upper)return;p.setPen(QPen(color,2.3,style));p.drawLine(QPointF(px(value),r.top()),QPointF(px(value),r.bottom()));};line(median,QColor("#df7b19"),Qt::SolidLine);
        p.setFont(plot_font(16));centered(p,{left+35,r.bottom()+38,510,53},QString("n=%1 | missing=%2 | median %3\nP05 %4 .. P95 %5").arg(v.size()).arg(records.size()-v.size()).arg(report_number(median),report_number(p05),report_number(p95)));
    }return img;
}

QString kml_document(const QString& name,const std::vector<std::pair<QString,std::vector<std::array<double,2>>>>& outlines,bool ellipse,const std::vector<LandingZone>& zones){QString text;QXmlStreamWriter x(&text);start_kml(x,name);for(const auto& [title,coords]:outlines){x.writeStartElement("Placemark");x.writeTextElement("name",title);x.writeStartElement("Style");x.writeStartElement("LineStyle");x.writeTextElement("color",ellipse?title.startsWith("1")?"ff00aa00":title.startsWith("2")?"ff00ffff":"ff0000ff":"ff00a5ff");x.writeTextElement("width","3");x.writeEndElement();x.writeEndElement();x.writeStartElement(coords.size()>1?"LineString":"Point");x.writeTextElement("altitudeMode","clampToGround");QString coordinate_text;for(auto c:coords)coordinate_text+=number(c[1])+","+number(c[0])+",0 ";x.writeTextElement("coordinates",coordinate_text.trimmed());x.writeEndElement();x.writeEndElement();}kml_landing_zones(x,zones);x.writeEndElement();x.writeEndElement();x.writeEndDocument();return text;}
QString landing_regions_kml(const std::string& branch,const Json& regions,const std::vector<LandingZone>& zones){
    QString text;QXmlStreamWriter x(&text);start_kml(x,"Monte Carlo "+branch_caption(branch)+" sample 95% landing region");
    for(const auto& r:regions)if(r.at("branch")==branch){
        x.writeStartElement("Placemark");x.writeTextElement("name",QString("Sample 95% %1: %2% observed").arg(str(r.at("geometry"))).arg(r.at("empirical_coverage_percent").get<double>(),0,'f',2));
        x.writeStartElement("ExtendedData");for(const char* key:{"empirical_coverage_percent","inside_cases","case_count","semi_major_m","semi_minor_m","status"}){x.writeStartElement("Data");x.writeAttribute("name",key);x.writeTextElement("value",str(r.at(key).is_string()?r.at(key).get<std::string>():r.at(key).dump()));x.writeEndElement();}x.writeEndElement();
        x.writeStartElement("Style");x.writeStartElement("LineStyle");x.writeTextElement("color",branch.find("soft")!=std::string::npos?"ffb4771f":"ff2827d6");x.writeTextElement("width","3");x.writeEndElement();x.writeStartElement("PolyStyle");x.writeTextElement("color",branch.find("soft")!=std::string::npos?"33b4771f":"332827d6");x.writeEndElement();x.writeEndElement();
        auto geometry=r.at("geometry").get<std::string>();x.writeStartElement(geometry=="ellipse"?"Polygon":geometry=="line"?"LineString":"Point");x.writeTextElement("altitudeMode","clampToGround");if(geometry=="ellipse"){x.writeStartElement("outerBoundaryIs");x.writeStartElement("LinearRing");}QString coords;for(const auto& p:r.at("outline"))coords+=number(p[1])+","+number(p[0])+",0 ";x.writeTextElement("coordinates",coords.trimmed());if(geometry=="ellipse"){x.writeEndElement();x.writeEndElement();}x.writeEndElement();x.writeEndElement();
    }kml_landing_zones(x,zones);x.writeEndElement();x.writeEndElement();x.writeEndDocument();return text;
}

// Equal scales east and north: the points with a margin, on whole tick steps.
struct SquareMap {
    QRectF area;decltype(plot_axis(0,1,false,6)) axis;double x,y,extent;int divisions;
    SquareMap(double xmin,double xmax,double ymin,double ymax,const QRectF& rect):area(rect){
        extent=std::max({xmax-xmin,ymax-ymin,1.})*1.12;const double cx=(xmin+xmax)/2,cy=(ymin+ymax)/2;axis=plot_axis(-extent/2,extent/2,false,6);const double step=axis.step;
        x=std::floor((cx-extent/2)/step)*step;y=std::floor((cy-extent/2)/step)*step;divisions=std::max(1,int(std::ceil(std::max(cx+extent/2-x,cy+extent/2-y)/step)));extent=divisions*step;
    }
    QPointF at(QPointF q)const{return {area.left()+(q.x()-x)/extent*area.width(),area.bottom()-(q.y()-y)/extent*area.height()};}
};
void draw_zones(QPainter& p,const std::vector<LandingZone>& zones,const std::function<QPointF(double,double)>& at){for(const auto& zone:zones){QPolygonF line;for(const auto& q:landing_zone_outline(zone))line<<at(q[0],q[1]);p.setPen(QPen(zone_ink,2,Qt::DashLine));p.setBrush(Qt::NoBrush);p.drawPolyline(line);}}
QImage monte_carlo_landing_plot(const Json& records,const Json& nominal,const Json& regions,const Json& state,const ComparisonSettings& comparison,const std::vector<size_t>& bests){
    // bests: best case of each search run, the best of all last. The comparison version draws no sample region.
    const bool search=comparison.enabled();
    const auto zones=landing_zones(state);const std::array<QString,4> names={"Body: ballistic landing","Body: parachute landing","Payload: ballistic landing","Payload: parachute landing"};std::vector<size_t> shown;std::array<Json,4> sets;
    for(size_t i=0;i<4;++i){sets[i]=points(records,branches[i]);if(!sets[i].empty()||landing_branch_enabled(state,branches[i]))shown.push_back(i);}
    // Legend shared by all panels; point and region colours follow each panel's branch.
    std::vector<PlotLegendEntry> legend={{"Valid landing points (panel colour)",QColor("#7f7f7f"),Qt::SolidLine,LegendSymbol::Dot}};if(!search){legend.push_back({"Sample 95% region (outline)",QColor("#7f7f7f"),Qt::SolidLine,LegendSymbol::Line});legend.push_back({"Sample center",QColor("#7f7f7f"),Qt::SolidLine,LegendSymbol::Cross});}
    if(comparison.nominal())legend.push_back({"Nominal landing point",Qt::black,Qt::SolidLine,LegendSymbol::Diamond});
    if(comparison.input()&&(comparison.point_for("hard")||comparison.point_for("soft")))legend.push_back({"Input landing point",Qt::black,Qt::SolidLine,LegendSymbol::Diamond});
    if(!bests.empty()){if(bests.size()>1)legend.push_back({"Best case of a run",input_ink,Qt::SolidLine,LegendSymbol::Dot});legend.push_back({"Best case",input_ink,Qt::SolidLine,LegendSymbol::XMark});}
    if(!zones.empty())legend.push_back({"Landing area",zone_ink,Qt::DashLine,LegendSymbol::Line});
    legend.push_back({"Launch point",Qt::black,Qt::SolidLine,LegendSymbol::Triangle});
    const double legendWidth=440;auto legendSize=plot_legend_size(plot_font(17),legend,legendWidth);
    int cols=std::min(2,int(shown.size())),rows=(int(shown.size())+cols-1)/cols,width=cols*900,height=rows*870+125+int(std::ceil(legendSize.height()))+80;auto img=canvas(width,height);QPainter p(&img);p.setRenderHint(QPainter::Antialiasing);
    double lat0=launch_coordinate(state,"launch.latitude"),lon0=launch_coordinate(state,"launch.longitude");
    auto xy=[&](double lat,double lon){return local_offset(lat,lon,lat0,lon0);};
    p.setFont(plot_font(27,QFont::DemiBold));centered(p,{0,12,double(width),44},search?"Monte Carlo comparison landing points":"Monte Carlo landing regions");p.setFont(plot_font(17));
    for(size_t index=0;index<shown.size();++index){size_t branch=shown[index];double left=(index%cols)*900,top=125+(index/cols)*870;QRectF area(left+115,top+65,640,640);const Json* region=nullptr;for(const auto& r:regions)if(r.at("branch")==branches[branch]){region=&r;break;}
        double xmin=0,xmax=0,ymin=0,ymax=0;auto bound=[&](QPointF q){xmin=std::min(xmin,q.x());xmax=std::max(xmax,q.x());ymin=std::min(ymin,q.y());ymax=std::max(ymax,q.y());};for(const auto& v:sets[branch])bound(xy(v.at("latitude"),v.at("longitude")));if(region)for(const auto& q:region->at("outline"))bound(xy(q[0],q[1]));
        for(const auto& zone:zones)for(const auto& q:landing_zone_outline(zone))bound(xy(q[0],q[1]));
        auto summary=comparison.nominal()?nominal.value("summary",Json::object()):Json::object();auto nlat=summary.value(branches[branch]+"_landing_latitude_deg",Json(nullptr)),nlon=summary.value(branches[branch]+"_landing_longitude_deg",Json(nullptr));if(finite(nlat)&&finite(nlon))bound(xy(nlat,nlon));
        const ComparisonItem* input=comparison.point_for(branches[branch]);if(input)bound(xy(input->latitude,input->longitude));
        const SquareMap map(xmin,xmax,ymin,ymax,area);auto point=[&](QPointF q){return map.at(q);};p.setFont(plot_font(22,QFont::DemiBold));centered(p,{left+40,top,820,32},names[branch]);p.setFont(plot_font(17));
        for(int i=0;i<=map.divisions;++i){const QPointF tick(map.x+i*map.axis.step,map.y+i*map.axis.step);auto q=point(tick);p.setPen(QColor("#e0e0e0"));p.drawLine(QPointF(q.x(),area.top()),QPointF(q.x(),area.bottom()));p.drawLine(QPointF(area.left(),q.y()),QPointF(area.right(),q.y()));p.setPen(Qt::black);p.drawText(QRectF(q.x()-55,area.bottom()+5,110,25),Qt::AlignHCenter,map.axis.label(tick.x()));p.drawText(QRectF(left+10,q.y()-12,95,24),Qt::AlignRight|Qt::AlignVCenter,map.axis.label(tick.y()));}
        p.setPen(Qt::black);p.setBrush(Qt::NoBrush);p.drawRect(area);centered(p,{area.left(),area.bottom()+31,area.width(),27},"East from launch [m]");p.save();p.translate(left+28,area.center().y());p.rotate(-90);p.drawText(QRectF(-220,-14,440,28),Qt::AlignCenter,"North from launch [m]");p.restore();
        QPolygonF outline;if(region)for(const auto& q:region->at("outline"))outline<<point(xy(q[0],q[1]));QColor ink=color(branch);p.save();p.setClipRect(area.adjusted(1,1,-1,-1));draw_zones(p,zones,[&](double lat,double lon){return point(xy(lat,lon));});if(region&&region->at("geometry")=="ellipse"){auto tint=ink;tint.setAlpha(18);p.setPen(Qt::NoPen);p.setBrush(tint);p.drawPolygon(outline);}
        auto dots=ink;dots.setAlpha(sets[branch].size()>1000?50:120);p.setBrush(dots);p.setPen(Qt::NoPen);double radius=sets[branch].size()>1000?1.8:2.8;for(const auto& v:sets[branch])p.drawEllipse(point(xy(v.at("latitude"),v.at("longitude"))),radius,radius);
        for(size_t k=0;k<bests.size();++k){auto at=landing_point(records[bests[k]],branches[branch]);if(at.is_null())continue;auto q=point(xy(at.at("latitude"),at.at("longitude")));if(k+1<bests.size()){p.setBrush(input_ink);p.setPen(QPen(Qt::white,1));p.drawEllipse(q,5,5);}else{p.setPen(QPen(input_ink,2.8));p.drawLine(q-QPointF(7,7),q+QPointF(7,7));p.drawLine(q+QPointF(-7,7),q+QPointF(7,-7));}}
        p.setBrush(Qt::NoBrush);p.setPen(QPen(ink,3.2));if(outline.size()>1)p.drawPolyline(outline);else if(!outline.empty())p.drawEllipse(outline.front(),5,5);
        if(input||(finite(nlat)&&finite(nlon))){auto q=input?point(xy(input->latitude,input->longitude)):point(xy(nlat,nlon));p.setPen(QPen(Qt::black,2.2));p.setBrush(Qt::NoBrush);p.drawPolygon(QPolygonF{q+QPointF(0,-8),q+QPointF(8,0),q+QPointF(0,8),q+QPointF(-8,0)});}// outline only, so the best cases stay visible
        if(region){auto q=point(xy(region->at("center_latitude_deg"),region->at("center_longitude_deg")));p.setPen(QPen(ink,2));p.drawLine(q-QPointF(6,0),q+QPointF(6,0));p.drawLine(q-QPointF(0,6),q+QPointF(0,6));}
        p.setPen(QPen(Qt::black,2.5));auto launch=point({0,0});p.drawPolygon(QPolygonF{launch+QPointF(0,-7),launch+QPointF(-6,5),launch+QPointF(6,5)});p.restore();
        QString caption=QString("Valid landings: %1 / %2").arg(sets[branch].size()).arg(records.size());if(region)caption+=QString("  |  Inside: %1 (%2%)\n95% %3: semi-axes %4 / %5 m").arg(region->at("inside_cases").get<size_t>()).arg(region->at("empirical_coverage_percent").get<double>(),0,'f',2).arg(str(region->at("geometry"))).arg(region->at("semi_major_m").get<double>(),0,'f',2).arg(region->at("semi_minor_m").get<double>(),0,'f',2);else if(!search)caption+="\nNo landing region available";centered(p,{left+30,top+780,840,65},caption);
    }
    p.setFont(plot_font(17));const double legendTop=125+rows*870;draw_plot_legend(p,{(width-legendSize.width())/2,legendTop},legend,legendWidth);
    return img;
}

// Inputs of the best cases inside their ranges: one track per sampled input (-100 % .. +100 % of the width; light: admissible part).
QImage search_inputs_image(const StateSchema& schema,const Json& state,const Json& records,const std::vector<CaseComparison>& rows){
    auto keys=sampled_keys(schema,state);auto runs=run_bests(records,rows);runs.erase(std::remove_if(runs.begin(),runs.end(),[&](const auto& b){return b.best==records.size();}),runs.end());
    std::sort(runs.begin(),runs.end(),[&](const auto& a,const auto& b){return rows[a.best].rank<rows[b.best].rank;});const size_t total=runs.size();if(runs.size()>8)runs.resize(8);
    const int rowHeight=92,header=235,width=1500;auto img=canvas(width,header+std::max<int>(1,int(keys.size()))*rowHeight+110);QPainter p(&img);p.setRenderHint(QPainter::Antialiasing);
    p.setFont(plot_font(26,QFont::DemiBold));centered(p,{20,10,double(width-40),40},"Inputs of the best case of each run");
    if(keys.empty()||runs.empty()){p.setFont(plot_font(22));centered(p,{40,double(header),double(width-80),60},keys.empty()?"No active input has a nonzero sampling width.":"No case could be scored.");return img;}
    auto ink=[&](size_t k){return k==0?input_ink:runs[k].run==0?QColor("#7f7f7f"):color(k);};
    std::vector<PlotLegendEntry> legend;for(size_t k=0;k<runs.size();++k)legend.push_back({QString("%1: %2, rank %3, score %4").arg(runs[k].run?QString("Run %1").arg(runs[k].run):QString("Uniform"),str(records[runs[k].best].at("case_id"))).arg(rows[runs[k].best].rank).arg(fixed(rows[runs[k].best].score,4)),ink(k),Qt::SolidLine,LegendSymbol::Dot});
    p.setFont(plot_font(17));draw_plot_legend(p,{60,58},legend,width-120);
    const double left=400,right=width-190;auto px=[&](double u){return left+(u+1)/2*(right-left);};
    for(size_t j=0;j<keys.size();++j){double y=header+j*rowHeight+30;auto first=sampled_input(records[runs[0].best],keys[j]);if(!first.valid||!(first.half>0))continue;
        auto unit=[&](double v){return std::clamp((v-first.nominal)/first.half,-1.,1.);};
        p.setPen(Qt::black);p.setFont(plot_font(17));p.drawText(QRectF(20,y-16,left-140,32),Qt::AlignRight|Qt::AlignVCenter,sample_axis_label(keys[j]));
        p.fillRect(QRectF(px(-1),y-5,px(1)-px(-1),10),QColor("#ececec"));p.fillRect(QRectF(px(unit(first.low)),y-5,px(unit(first.high))-px(unit(first.low)),10),QColor("#bcd3e6"));
        p.setPen(QPen(Qt::black,1.5,Qt::DashLine));p.drawLine(QPointF(px(0),y-20),QPointF(px(0),y+20));p.setPen(Qt::black);p.setFont(plot_font(15));
        p.drawText(QRectF(left-110,y-14,100,28),Qt::AlignRight|Qt::AlignVCenter,fixed(first.nominal-first.half,2));p.drawText(QRectF(right+10,y-14,110,28),Qt::AlignLeft|Qt::AlignVCenter,fixed(first.nominal+first.half,2));centered(p,{px(0)-80,y+22,160,24},fixed(first.nominal,2));
        for(size_t k=runs.size();k-->0;){auto s=sampled_input(records[runs[k].best],keys[j]);if(!s.valid)continue;QPointF at(px(unit(s.value)),y);p.setBrush(ink(k));p.setPen(QPen(Qt::white,1.5));double size=k?7:10;p.drawEllipse(at,size,size);if(!k){p.setPen(input_ink);p.setFont(plot_font(15,QFont::DemiBold));centered(p,{at.x()-80,y-40,160,24},fixed(s.value,2));}}}
    if(total>runs.size()){p.setPen(Qt::black);p.setFont(plot_font(16));centered(p,{20,double(img.height()-60),double(width-40),40},QString("Best %1 of %2 runs shown.").arg(runs.size()).arg(total));}return img;
}
// Best score so far against the number of cases (logarithmic score axis), with every scored case as a dot.
QImage search_history_image(const Json& records,const std::vector<CaseComparison>& rows){
    const int width=1300,height=760;auto img=canvas(width,height);QPainter p(&img);plot_title(p,width,"Search history");
    double low=INFINITY,high=-INFINITY;for(const auto& row:rows)if(std::isfinite(row.score)&&row.score>0){low=std::min(low,row.score);high=std::max(high,row.score);}
    if(!std::isfinite(low)){p.setFont(plot_font(22));centered(p,{40,200,double(width-80),60},"No case could be scored.");return img;}
    int bottom=int(std::floor(std::log10(low))),top=int(std::ceil(std::log10(high)));if(top<=bottom)top=bottom+1;QRectF area(130,190,width-190,height-300);auto xAxis=plot_axis(0,double(rows.size()),true,8,0);
    auto point=[&](double x,double score){double v=std::log10(std::max(score,std::pow(10.,bottom)));return QPointF(area.left()+(x-xAxis.lower)/(xAxis.upper-xAxis.lower)*area.width(),area.bottom()-(v-bottom)/(top-bottom)*area.height());};
    p.setFont(plot_font(17));for(double tick:xAxis.ticks){double x=point(tick,1).x();p.setPen(QColor("#dedede"));p.drawLine(QPointF(x,area.top()),QPointF(x,area.bottom()));p.setPen(Qt::black);centered(p,{x-60,area.bottom()+6,120,26},xAxis.label(tick));}
    for(int e=bottom;e<=top;++e){double y=point(0,std::pow(10.,e)).y();p.setPen(QColor("#dedede"));p.drawLine(QPointF(area.left(),y),QPointF(area.right(),y));p.setPen(Qt::black);p.drawText(QRectF(20,y-14,100,28),Qt::AlignRight|Qt::AlignVCenter,QString::number(std::pow(10.,e),'g',3));}
    p.drawRect(area);centered(p,{area.left(),area.bottom()+38,area.width(),28},"Cases");p.save();p.translate(26,area.center().y());p.rotate(-90);p.drawText(QRectF(-200,-14,400,28),Qt::AlignCenter,"Score (lower is closer)");p.restore();
    bool restarts=false,uniform=false,searched=false;for(size_t r=0;r<rows.size();++r){size_t run=records[r].value("search_run",size_t(0));searched|=run>0;uniform|=run==0;if(r&&run!=records[r-1].value("search_run",size_t(0))){restarts|=run>1;double x=point(double(r)+.5,1).x();p.setPen(QPen(QColor("#555555"),1.2,Qt::DashLine));p.drawLine(QPointF(x,area.top()),QPointF(x,area.bottom()));}}
    p.setPen(Qt::NoPen);for(size_t r=0;r<rows.size();++r)if(std::isfinite(rows[r].score)){auto c=rows[r].uniform?QColor(127,127,127,130):QColor(31,119,180,110);p.setBrush(c);p.drawEllipse(point(double(r+1),rows[r].score),2.4,2.4);}
    QPolygonF line;double best=INFINITY;for(size_t r=0;r<rows.size();++r){double s=rows[r].score;if(std::isfinite(s)&&s<best){if(std::isfinite(best))line<<point(double(r+1),best);best=s;line<<point(double(r+1),best);}}if(std::isfinite(best))line<<point(double(rows.size()),best);
    p.setBrush(Qt::NoBrush);p.setPen(QPen(input_ink,2.6));p.drawPolyline(line);p.setFont(plot_font(17));std::vector<PlotLegendEntry> legend;if(uniform)legend.push_back({"Uniform case",QColor("#7f7f7f"),Qt::SolidLine,LegendSymbol::Dot});if(searched)legend.push_back({"Search case",QColor("#1f77b4"),Qt::SolidLine,LegendSymbol::Dot});legend.push_back({"Best so far",input_ink,Qt::SolidLine,LegendSymbol::Line});if(searched)legend.push_back({restarts?"Start of a run":"Start of the search",QColor("#555555"),Qt::DashLine,LegendSymbol::Line});draw_plot_legend(p,{130,62},legend,width-190);return img;
}
QImage landing_plot(const Json& records,const Json& state){
    double lat0=launch_coordinate(state,"launch.latitude"),lon0=launch_coordinate(state,"launch.longitude");
    auto xy=[&](double lat,double lon){return local_offset(lat,lon,lat0,lon0);};
    std::array<Json,4> sets;size_t count=0;double xmin=0,xmax=0,ymin=0,ymax=0;for(size_t i=0;i<4;++i){sets[i]=points(records,branches[i]);count+=sets[i].size();for(const auto& v:sets[i]){auto q=xy(v.at("latitude"),v.at("longitude"));xmin=std::min(xmin,q.x());xmax=std::max(xmax,q.x());ymin=std::min(ymin,q.y());ymax=std::max(ymax,q.y());}}
    const auto zones=landing_zones(state);for(const auto& zone:zones)for(const auto& v:landing_zone_outline(zone)){auto q=xy(v[0],v[1]);xmin=std::min(xmin,q.x());xmax=std::max(xmax,q.x());ymin=std::min(ymin,q.y());ymax=std::max(ymax,q.y());}
    auto img=canvas(1260,900);QPainter p(&img);p.setRenderHint(QPainter::Antialiasing);QRectF area(150,70,720,720);const SquareMap map(xmin,xmax,ymin,ymax,area);auto point=[&](QPointF q){return map.at(q);};
    p.setFont(plot_font(26,QFont::DemiBold));centered(p,{0,12,1260,44},"Wind grid landing points");p.setFont(plot_font(18));
    for(int i=0;i<=map.divisions;++i){const QPointF tick(map.x+i*map.axis.step,map.y+i*map.axis.step);auto q=point(tick);p.setPen(QColor("#dddddd"));p.drawLine(QPointF(q.x(),area.top()),QPointF(q.x(),area.bottom()));p.drawLine(QPointF(area.left(),q.y()),QPointF(area.right(),q.y()));centered(p,{q.x()-60,area.bottom()+6,120,26},map.axis.label(tick.x()));p.drawText(QRectF(40,q.y()-13,100,26),Qt::AlignRight|Qt::AlignVCenter,map.axis.label(tick.y()));}
    p.setPen(Qt::black);p.setBrush(Qt::NoBrush);p.drawRect(area);p.setFont(plot_font(22,QFont::DemiBold));centered(p,{area.left(),area.bottom()+40,area.width(),34},"East from launch [m]");p.save();p.translate(24,area.center().y());p.rotate(-90);p.drawText(QRectF(-300,-18,600,36),Qt::AlignCenter,"North from launch [m]");p.restore();
    draw_zones(p,zones,[&](double lat,double lon){return point(xy(lat,lon));});
    std::vector<PlotLegendEntry> legend;p.setFont(plot_font(18));if(!zones.empty())legend.push_back({"Landing area",zone_ink,Qt::DashLine,LegendSymbol::Line});
    for(size_t b=0;b<4;++b){if(sets[b].empty())continue;p.setPen(QPen(color(b),2));p.setBrush(Qt::NoBrush);for(const auto& v:sets[b])p.drawEllipse(point(xy(v.at("latitude"),v.at("longitude"))),3.5,3.5);legend.push_back({branch_caption(branches[b])+" ("+QString::number(sets[b].size())+")",color(b),Qt::SolidLine,LegendSymbol::Point});}
    auto launch=point({0,0});p.setPen(QPen(Qt::black,2.5));p.drawPolygon(QPolygonF{launch+QPointF(0,-8),launch+QPointF(-7,6),launch+QPointF(7,6)});legend.push_back({"Launch point",Qt::black,Qt::SolidLine,LegendSymbol::Triangle});
    draw_plot_legend(p,{890,80},legend,350);if(!count)centered(p,area,"No landing results");return img;
}
// Grid wind directions in sweep order (spec 1.310): clockwise from Start, the direction of the first case (case_0001), so a sweep
// that crosses north (330, 340, 350, 0, 10) keeps its order in the overview columns and the landing-range lines.
std::vector<double> sweep_directions(const Json& records){
    std::vector<double> order;std::string first;double start=0;
    for(const auto& r:records){double d=r.at("samples").at("wind_direction_deg");if(std::find(order.begin(),order.end(),d)==order.end())order.push_back(d);auto id=r.value("case_id",std::string{});if(first.empty()||(!id.empty()&&id<first)){first=id;start=d;}}
    auto key=[start](double d){double x=std::fmod(d-start,360.);return x<0?x+360:x;};
    std::stable_sort(order.begin(),order.end(),[&](double a,double b){return key(a)<key(b);});return order;
}
QImage grid_overview(const Json& records,const Json& metadata){
    std::map<std::pair<double,double>,const Json*> indexed;std::set<double> speed_set;
    for(const auto& r:records){double speed=r.at("samples").at("wind_speed_m_s"),direction=r.at("samples").at("wind_direction_deg");speed_set.insert(speed);if(simulation_succeeded(r))indexed[{speed,direction}]=&r;}
    State speeds(speed_set.begin(),speed_set.end()),directions=sweep_directions(records);
    std::vector<std::string> keys={"apogee_altitude_m","max_dynamic_pressure_pa"};for(const char* key:{"hard_landing_downrange_m","soft_landing_downrange_m","payload_hard_landing_downrange_m","payload_soft_landing_downrange_m"})if(!values(records,key).empty())keys.push_back(key);
    const int rows=int(keys.size()+1)/2;auto img=canvas(1600,80+rows*500);QPainter p(&img);p.setFont(plot_font(26,QFont::DemiBold));centered(p,{0,10,1600,44},"Wind grid");
    auto every=[](size_t count,size_t most){return std::max<size_t>(1,(count+most-1)/most);};const size_t columnStep=every(directions.size(),12),rowStep=every(speeds.size(),10);
    for(size_t k=0;k<keys.size();++k){QRectF area(120+(k%2)*790,120+double(k/2)*500,610,310);auto v=values(records,keys[k]);double low=INFINITY,high=-INFINITY;for(double value:v){low=std::min(low,value);high=std::max(high,value);}
        p.setFont(plot_font(18));double w=area.width()/directions.size(),h=area.height()/speeds.size();
        for(size_t i=0;i<speeds.size();++i)for(size_t j=0;j<directions.size();++j){Json value=nullptr;auto found=indexed.find({speeds[i],directions[j]});if(found!=indexed.end()&&found->second->contains("summary"))value=found->second->at("summary").value(keys[k],Json(nullptr));
            QRectF box(area.left()+j*w,area.bottom()-(i+1)*h,w,h);p.fillRect(box,finite(value)?QColor::fromHsvF(.68-.5*(high>low?(value.get<double>()-low)/(high-low):.5),.7f,.9f):QColor("#d0d0d0"));if(speeds.size()*directions.size()<=40&&w>=62)centered(p,box,finite(value)?QString::number(value.get<double>(),'g',5):"N/A");}
        p.setPen(Qt::black);p.setBrush(Qt::NoBrush);p.drawRect(area);
        for(size_t j=0;j<directions.size();j+=columnStep)centered(p,{area.left()+(j+.5)*w-40,area.bottom()+4,80,24},QString::number(directions[j],'g',6));
        for(size_t i=0;i<speeds.size();i+=rowStep)p.drawText(QRectF(area.left()-86,area.bottom()-(i+.5)*h-12,80,24),Qt::AlignRight|Qt::AlignVCenter,QString::number(speeds[i],'g',6));
        centered(p,{area.left(),area.bottom()+30,area.width(),26},"Wind direction [deg]");p.save();p.translate(area.left()-100,area.center().y());p.rotate(-90);p.drawText(QRectF(-160,-14,320,28),Qt::AlignCenter,"Wind speed [m/s]");p.restore();
        for(int i=0;i<100;++i)p.fillRect(QRectF(area.left()+i*area.width()/100,area.bottom()+66,area.width()/100+1,14),QColor::fromHsvF(.68-.5*i/99.,.7f,.9f));
        if(!v.empty()){p.drawText(QRectF(area.left(),area.bottom()+82,200,26),Qt::AlignLeft|Qt::AlignVCenter,QString::number(low,'g',6));p.drawText(QRectF(area.right()-200,area.bottom()+82,200,26),Qt::AlignRight|Qt::AlignVCenter,QString::number(high,'g',6));}
        p.setFont(plot_font(20,QFont::DemiBold));centered(p,{area.left(),area.top()-40,area.width(),34},summary_plot_axis(metadata,keys[k]));}
    return img;
}
}
QStringList collection_files(const Json& state,const QStringList& selected){
    static const QStringList dispersion={"sensitivity.csv","montecarlo_first_order_indices.png","statistics.csv","convergence.csv","landing_ellipses.csv","montecarlo_distributions.png","montecarlo_launch_clear_scatter.png","montecarlo_apogee_scatter.png","montecarlo_ballistic_downrange_scatter.png","montecarlo_parachute_downrange_scatter.png"},search={"montecarlo_score_scatter.png","montecarlo_search_inputs.png","montecarlo_search_history.png"};
    if(state.value("sim.mode",std::string{})!="Monte Carlo")return selected;const bool comparing=state.value("comparison.mode",std::string("Nominal"))!="Off";
    QStringList result;for(const auto& file:selected)if(comparing?!dispersion.contains(file)&&!(file.startsWith("montecarlo_landing_")&&file.endsWith(".kml")):!search.contains(file))result<<file;return result;
}
// The search runs in Input mode only: the nominal result is reached exactly by the nominal inputs.
bool comparison_search(const StateSchema& schema,const Json& state){return state.value("comparison.mode",std::string("Nominal"))=="Input"&&comparison_settings(schema,state).comparing()&&!sampled_keys(schema,state).empty();}
State comparison_scores(const StateSchema& schema,const Json& state,const std::vector<const Json*>& records){auto c=comparison_settings(schema,state);auto rows=compare_cases(c,records,sampled_keys(schema,state));State scores;scores.reserve(rows.size());for(const auto& row:rows)scores.push_back(row.score);return scores;}
namespace {
MonteCarloScatter scatter_data(const StateSchema& schema,const Json& state,const Json& records,const std::string& key,const std::vector<CaseComparison>* scores,const std::vector<size_t>& bests){
    MonteCarloScatter result;result.cases=records.size();result.search=scores!=nullptr;std::vector<char> best(records.size());for(size_t r:bests)best[r]=1;
    if(scores){result.title="Score vs sampled inputs";result.y_label="Score (lower is closer)";}
    else if(key=="launch_clear_velocity_m_s"){result.title="Launcher-clear velocity vs sampled inputs";result.y_label="Launcher-clear velocity [m/s]";}
    else if(key=="apogee_altitude_m"){result.title="Apogee altitude (0 m reference) vs sampled inputs";result.y_label="Altitude [m]";}
    else if(key=="hard_landing_downrange_m"){result.title="Ballistic landing downrange vs sampled inputs";result.y_label="Downrange [m]";}
    else if(key=="soft_landing_downrange_m"){result.title="Parachute landing downrange vs sampled inputs";result.y_label="Downrange [m]";}
    else throw std::invalid_argument("Unsupported Monte Carlo scatter response: "+key);
    struct Row{const Json* samples;double y;bool highlighted;};std::vector<Row> rows;rows.reserve(records.size());
    for(const auto& record:records){double y=NAN;bool hit=best[rows.size()];
        if(scores)y=(*scores)[rows.size()].score;
        else if(record.value("simulation_success",record.value("success",false))){auto summary=record.find("summary");
            if(summary!=record.end()){auto value=summary->find(key);if(value!=summary->end()&&finite(*value))y=value->get<double>();}
        }
        if(std::isfinite(y))++result.valid;auto samples=record.find("samples");rows.push_back({samples!=record.end()?&*samples:nullptr,y,hit});
    }
    // The fitted trend describes the sampled association; it is drawn only without a comparison.
    const bool trend=state.value("comparison.mode",std::string("Nominal"))=="Off";const auto& labels=sampled_input_axes();
    for(const auto& parameter:uncertainty_parameters(state)){
        if(!uncertainty_active(parameter,state)||setting_number(schema,state,parameter.width)<=0)continue;
        MonteCarloScatterPanel panel;panel.parameter=uncertainty_sample_key(parameter,state);
        panel.x_label=panel.parameter=="dry_cg_mm"?QString("Dry CG from ")+(position_reference(state.at("structure.dry_cg_base"),"structure.dry_cg")=="Nose"?"nose":"tail")+" [mm]":labels.count(panel.parameter)?labels.at(panel.parameter):sample_axis_label(panel.parameter);
        double azimuth=panel.parameter=="launch_azimuth_deg"?schema.numeric_value("launch.azimuth",state.at("launch.azimuth")):0;
        for(const auto& row:rows){auto sample=row.samples?row.samples->find(panel.parameter):Json::const_iterator{};
            if(!row.samples||sample==row.samples->end()||!finite(*sample)){++panel.missing_inputs;continue;}
            double x=sample->get<double>();if(panel.parameter=="launch_azimuth_deg")x=std::remainder(x-azimuth,360.);
            if(std::isfinite(row.y)){panel.x.push_back(x);panel.y.push_back(row.y);if(scores)panel.highlighted.push_back(row.highlighted);}else panel.missing_x.push_back(x);
        }if(trend)fit_scatter_trend(panel);result.panels.push_back(std::move(panel));
    }return result;
}
}
MonteCarloScatter monte_carlo_scatter_data(const StateSchema& schema,const Json& state,const Json& records,const std::string& key){return scatter_data(schema,state,records,key,nullptr,{});}
QImage monte_carlo_scatter_image(const MonteCarloScatter& data){
    const int columns=std::max(1,std::min(3,int(data.panels.size()))),rows=std::max(1,int((data.panels.size()+columns-1)/columns));
    const int width=std::max(900,columns*650+40),header=170,rowHeight=370,height=header+rows*rowHeight+15;
    auto img=canvas(width,height);QPainter p(&img);plot_title(p,width,data.title);
    p.setFont(plot_font(18));centered(p,{25,58,double(width-510),66},QString("Cases: %1  |  Valid results: %2  |  Missing: %3").arg(data.cases).arg(data.valid).arg(data.cases-data.valid));
    std::vector<PlotLegendEntry> legend={{"Simulation result",QColor("#1f77b4"),Qt::SolidLine,LegendSymbol::Point},{"Missing result (below axis)",QColor("#c44e52"),Qt::SolidLine,LegendSymbol::Cross}};
    if(std::any_of(data.panels.begin(),data.panels.end(),[](const auto& panel){return panel.trend_degree>0;}))legend.push_back({"Fitted trend",QColor("#df7b19"),Qt::SolidLine,LegendSymbol::Line});
    if(data.search)legend.push_back({"Best case of a run",input_ink,Qt::SolidLine,LegendSymbol::Point});draw_plot_legend(p,{double(width-450),58},legend,420);
    double low=INFINITY,high=-INFINITY;for(const auto& panel:data.panels)for(const auto* values:{&panel.y,&panel.trend_y})for(double y:*values){low=std::min(low,y);high=std::max(high,y);}auto yAxis=plot_axis(low,high,false,5,.07);
    const double cellWidth=double(width-40)/columns;
    for(size_t index=0;index<data.panels.size();++index){const auto& panel=data.panels[index];double left=20+(index%columns)*cellWidth,top=header+(index/columns)*rowHeight;QRectF area(left+90,top+25,cellWidth-110,240);
        double minimum=INFINITY,maximum=-INFINITY;for(const auto* values:{&panel.x,&panel.missing_x})for(double x:*values){minimum=std::min(minimum,x);maximum=std::max(maximum,x);}auto xAxis=plot_axis(minimum,maximum,false,5,.07);
        auto point=[&](double x,double y){return QPointF(area.left()+(x-xAxis.lower)/(xAxis.upper-xAxis.lower)*area.width(),area.bottom()-(y-yAxis.lower)/(yAxis.upper-yAxis.lower)*area.height());};
        p.setFont(plot_font(16));
        for(double tick:xAxis.ticks){auto at=point(tick,yAxis.lower);p.setPen(QColor("#dedede"));p.drawLine(QPointF(at.x(),area.top()),QPointF(at.x(),area.bottom()));p.setPen(Qt::black);p.drawText(QRectF(at.x()-55,area.bottom()+17,110,25),Qt::AlignHCenter|Qt::AlignTop,xAxis.label(tick));}
        for(double tick:yAxis.ticks){auto at=point(xAxis.lower,tick);p.setPen(QColor("#dedede"));p.drawLine(QPointF(area.left(),at.y()),QPointF(area.right(),at.y()));p.setPen(Qt::black);p.drawText(QRectF(left+25,at.y()-13,56,26),Qt::AlignRight|Qt::AlignVCenter,yAxis.label(tick));}
        p.setPen(QPen(Qt::black,1));p.setBrush(Qt::NoBrush);p.drawRect(area);p.setFont(plot_font(18));centered(p,{area.left()-10,area.bottom()+46,area.width()+20,38},panel.x_label);
        p.save();p.translate(left+13,area.center().y());p.rotate(-90);p.drawText(QRectF(-area.height()/2,-12,area.height(),24),Qt::AlignCenter,data.y_label);p.restore();
        auto caption=QString("n = %1  |  missing = %2").arg(panel.x.size()).arg(panel.missing_x.size());if(panel.missing_inputs)caption+="  |  no input = "+QString::number(panel.missing_inputs);
        if(panel.trend_degree)caption+=QString("  |  %1, R² = %2").arg(panel.trend_degree==2?"quadratic":"linear",std::isfinite(panel.r_squared)?QString::number(panel.r_squared,'f',3):QString("N/A"));
        p.setFont(plot_font(16));p.drawText(QRectF(area.left(),top,area.width(),22),Qt::AlignRight|Qt::AlignVCenter,caption);
        p.save();p.setClipRect(area.adjusted(1,1,-1,-1));
        p.setPen(Qt::NoPen);p.setBrush(QColor(31,119,180,panel.x.size()>1000?50:105));double radius=panel.x.size()>1000?1.8:3.;for(size_t i=0;i<panel.x.size();++i)p.drawEllipse(point(panel.x[i],panel.y[i]),radius,radius);
        if(panel.trend_degree){QPolygonF curve;for(size_t i=0;i<panel.trend_x.size();++i)curve<<point(panel.trend_x[i],panel.trend_y[i]);p.setPen(QPen(QColor("#df7b19"),2.2));p.setBrush(Qt::NoBrush);p.drawPolyline(curve);}
        p.setPen(Qt::NoPen);p.setBrush(input_ink);for(size_t i=0;i<panel.highlighted.size()&&i<panel.x.size();++i)if(panel.highlighted[i])p.drawEllipse(point(panel.x[i],panel.y[i]),radius+2,radius+2);p.restore();
        p.setPen(QPen(QColor("#c44e52"),1.4));for(double x:panel.missing_x){auto at=point(x,yAxis.lower)+QPointF(0,8);p.drawLine(at-QPointF(3,3),at+QPointF(3,3));p.drawLine(at+QPointF(-3,3),at+QPointF(3,-3));}
        if(panel.y.empty())centered(p,area,panel.missing_x.empty()?"No sampled input values":"No valid response values");
    }
    if(data.panels.empty()){p.setFont(plot_font(22));centered(p,{40,double(header),double(width-80),double(rowHeight)},"No active input has a nonzero sampling width.");}
    return img;
}

double student_t_975(size_t df){if(!df)throw std::invalid_argument("Student t requires positive degrees of freedom");double low=0,high=64;auto tail=[&](double t){return .5*beta(double(df)/2,.5,double(df)/(df+t*t));};while(tail(high)>.025)high*=2;for(int i=0;i<90;++i){double middle=(low+high)/2;if(tail(middle)>.025)low=middle;else high=middle;}return (low+high)/2;}
Json collection_statistics(const Json& records,const Json& metadata){
    Json rows=Json::array();std::map<size_t,double> margins;std::map<std::pair<size_t,double>,std::pair<size_t,size_t>> ranks;
    for(const auto& key:summary_keys(metadata)){
        auto v=values(records,key);if(v.empty())continue;std::sort(v.begin(),v.end());
        double mean=std::accumulate(v.begin(),v.end(),0.)/v.size(),variance=0;for(double x:v)variance+=(x-mean)*(x-mean);
        double sd=v.size()>1?std::sqrt(variance/(v.size()-1)):0,margin=v.size()>1?(margins.count(v.size())?margins.at(v.size()):(margins[v.size()]=student_t_975(v.size()-1)))*sd/std::sqrt(double(v.size())):0;
        const auto m=metadata["summary_variables"][key];
        Json r={{"variable_id",m["variable_id"]},{"summary_key",key},{"unit",m["unit"]},{"count",v.size()},{"missing_count",records.size()-v.size()},{"mean",mean},{"std_sample",v.size()>1?Json(sd):Json(nullptr)},{"mean_ci95_low",v.size()>1?Json(mean-margin):Json(nullptr)},{"mean_ci95_high",v.size()>1?Json(mean+margin):Json(nullptr)},{"min",v.front()},{"max",v.back()},{"quantile_ci95_method","binomial_order_statistics_equal_tailed_v1"}};
        for(auto [name,q]:std::array<std::pair<const char*,double>,3>{{{"p05",.05},{"p50",.5},{"p95",.95}}}){
            auto cacheKey=std::make_pair(v.size(),q);auto found=ranks.find(cacheKey);if(found==ranks.end())found=ranks.emplace(cacheKey,quantile_ranks(v.size(),q)).first;auto [lower,upper]=found->second;auto prefix=std::string(name);
            r[prefix]=quantile(v,q);r[prefix+"_ci95_low"]=lower?Json(v[lower-1]):Json(nullptr);r[prefix+"_ci95_high"]=upper<=v.size()?Json(v[upper-1]):Json(nullptr);
            r[prefix+"_ci95_low_status"]=lower?"finite":"unbounded";r[prefix+"_ci95_high_status"]=upper<=v.size()?"finite":"unbounded";
            r[prefix+"_ci95_low_rank"]=lower;r[prefix+"_ci95_high_rank"]=upper;
        }
        rows.push_back(std::move(r));
    }
    return rows;
}
Json collection_convergence(const Json& records,const Json& metadata){
    Json result=Json::array(),prefix=Json::array();std::set<size_t> checkpoints{records.size()};for(size_t scale=1;scale<=records.size();scale*=10){for(size_t multiple:{size_t(1),size_t(2),size_t(5)})if(multiple<=records.size()/scale)checkpoints.insert(scale*multiple);if(scale>records.size()/10)break;}
    size_t completed=0,simulated=0,outputFailed=0;
    for(size_t count:checkpoints){if(!count)continue;while(completed<count){const auto& r=records.at(completed++);bool ok=simulation_succeeded(r);simulated+=ok;outputFailed+=ok&&!r.value("success",false);prefix.push_back({{"simulation_success",ok},{"success",r.value("success",false)},{"summary",r.value("summary",Json::object())}});}
        auto stats=collection_statistics(prefix,metadata);if(stats.empty())stats.push_back({{"count",0},{"missing_count",count}});auto [low,high]=wilson(simulated,count);
        for(auto row:stats){row["checkpoint_cases"]=count;row["simulation_successful_cases"]=simulated;row["simulation_failed_cases"]=count-simulated;row["output_failed_cases"]=outputFailed;row["simulation_success_percent"]=100.*simulated/count;row["simulation_wilson95_low_percent"]=low;row["simulation_wilson95_high_percent"]=high;row["interval_scope"]="fixed_n_pointwise; descriptive checkpoints; no automatic stopping";result.push_back(std::move(row));}
    }
    return result;
}
Json landing_ellipses(const Json& records){
    Json rows=Json::array();
    for(const auto& branch:branches){
        auto ps=points(records,branch);if(ps.empty())continue;const size_t n=ps.size();
        double lat=0,lon=0,anchor=ps.front().at("longitude");
        for(const auto& p:ps){lat+=p.at("latitude").get<double>();lon+=anchor+std::remainder(p.at("longitude").get<double>()-anchor,360.);}lat/=n;lon/=n;
        const double cosine=std::max(1e-12,std::abs(std::cos(lat*pi/180)));State east,north;double xx=0,yy=0,xy=0;
        for(const auto& p:ps){double x=std::remainder(p.at("longitude").get<double>()-lon,360.)*pi/180*earth*cosine,y=(p.at("latitude").get<double>()-lat)*pi/180*earth;east.push_back(x);north.push_back(y);xx+=x*x;yy+=y*y;xy+=x*y;}
        if(n>1){xx/=n-1;yy/=n-1;xy/=n-1;}
        const double d=std::hypot(xx-yy,2*xy),major=std::max(0.,(xx+yy+d)/2),minor=std::max(0.,(xx+yy-d)/2),angle=.5*std::atan2(2*xy,xx-yy),c=std::cos(angle),s=std::sin(angle);
        const double tolerance=std::max(1e-12,major*64*std::numeric_limits<double>::epsilon());int rank=(major>tolerance)+(minor>tolerance);State distances;distances.reserve(n);
        for(size_t i=0;i<n;++i){double a=c*east[i]+s*north[i],b=-s*east[i]+c*north[i];distances.push_back((major>tolerance?a*a/major:0)+(minor>tolerance?b*b/minor:0));}
        auto sorted=distances;std::sort(sorted.begin(),sorted.end());const size_t order=n-n/20;const double cutoff=sorted[order-1],factor=std::sqrt(cutoff),epsilon=64*std::numeric_limits<double>::epsilon()*std::max(1.,cutoff);size_t inside=0;for(double value:distances)inside+=value<=cutoff+epsilon;
        double a=rank?factor*std::sqrt(major):0,b=rank==2?factor*std::sqrt(minor):0;Json outline=Json::array();
        auto llh=[&](double u,double v){double x=c*u-s*v,y=s*u+c*v;return Json::array({lat+y/earth*180/pi,std::remainder(lon+x/(earth*cosine)*180/pi,360.)});};
        if(rank==0)outline.push_back(llh(0,0));else if(rank==1){outline.push_back(llh(-a,0));outline.push_back(llh(a,0));}
        else{constexpr int segments=360;const double expansion=1/std::cos(pi/segments);for(int i=0;i<=segments;++i){double t=2*pi*(i%segments)/segments+pi/segments;outline.push_back(llh(a*expansion*std::cos(t),b*expansion*std::sin(t)));}}
        rows.push_back({{"branch",branch},{"case_count",n},{"total_cases",records.size()},{"excluded_cases",records.size()-n},{"region_type","empirical_95"},{"target_coverage_percent",95.},{"empirical_coverage_percent",100.*inside/n},{"inside_cases",inside},{"outside_cases",n-inside},{"geometry",rank==2?"ellipse":rank==1?"line":"point"},{"covariance_rank",rank},{"status",n<20?"limited_sample":"available"},{"method","sample_covariance_mahalanobis_nearest_rank_v1"},{"distance_order_rank",order},{"distance_squared_cutoff",cutoff},{"scale_factor",factor},{"center_latitude_deg",lat},{"center_longitude_deg",std::remainder(lon,360.)},{"semi_major_m",a},{"semi_minor_m",b},{"major_axis_bearing_deg",rank?Json(std::fmod(std::atan2(c,s)*180/pi+180,180)):Json(nullptr)},{"outline",std::move(outline)}});
    }return rows;
}

QImage monte_carlo_comparison_image(const std::vector<MonteCarloComparisonGroup>& groups){
    struct Layer{QString label;QColor color;size_t branch;std::vector<QPointF> points;const Json* ellipses;};std::vector<Layer> layers;std::vector<bool> present(groups.size(),false);double lat0=0,lon0=0;size_t count=0;
    const QStringList names={"Ballistic","Parachute","Payload ballistic","Payload parachute"};
    for(size_t g=0;g<groups.size();++g)for(size_t b=0;b<branches.size();++b){Layer layer{groups[g].name+" / "+names[int(b)],QColor::fromHsvF(float(std::fmod(g*.61803398875+.58,1.)),.72f,.8f),b,{},groups[g].ellipses};
        for(const auto& row:*groups[g].cases){if(!simulation_succeeded(row)||!row.contains("summary"))continue;const auto& s=row.at("summary");auto lat=s.value(branches[b]+"_landing_latitude_deg",Json(nullptr)),lon=s.value(branches[b]+"_landing_longitude_deg",Json(nullptr));if(!finite(lat)||!finite(lon))continue;layer.points.emplace_back(lon.get<double>(),lat.get<double>());lat0+=lat.get<double>();lon0+=lon.get<double>();++count;}
        if(!layer.points.empty()){present[g]=true;layer.label+=" ("+QString::number(layer.points.size())+")";layers.push_back(std::move(layer));}}
    if(count){lat0/=count;lon0/=count;}auto xy=[&](double lat,double lon){return local_offset(lat,lon,lat0,lon0);};
    double extent=1;for(auto& layer:layers){for(auto& p:layer.points){p=xy(p.y(),p.x());extent=std::max({extent,std::abs(p.x()),std::abs(p.y())});}if(layer.ellipses)for(const auto& e:*layer.ellipses)if(e.at("branch")==branches[layer.branch])for(const auto& q:e.at("outline")){auto p=xy(q[0],q[1]);extent=std::max({extent,std::abs(p.x()),std::abs(p.y())});}}
    auto axis=plot_axis(-extent,extent,false,7,.08);std::vector<PlotLegendEntry> legend;const Qt::PenStyle styles[]={Qt::SolidLine,Qt::DashLine,Qt::DotLine,Qt::DashDotLine};for(const auto& layer:layers)legend.push_back({layer.label,layer.color,styles[layer.branch],LegendSymbol::Point});
    for(size_t g=0;g<groups.size();++g)if(!present[g])legend.push_back({groups[g].name+" (no landing points)",QColor("#777777"),Qt::SolidLine,LegendSymbol::Point});
    auto font=plot_font(20);auto legendSize=plot_legend_size(font,legend,370);auto img=canvas(1500,std::max(900,int(std::ceil(legendSize.height()))+220));QPainter p(&img);p.setRenderHint(QPainter::Antialiasing);p.setFont(font);QRectF area(105,85,700,700);auto point=[&](QPointF v){return QPointF(area.left()+(v.x()-axis.lower)/(axis.upper-axis.lower)*area.width(),area.bottom()-(v.y()-axis.lower)/(axis.upper-axis.lower)*area.height());};
    for(double tick:axis.ticks){auto at=point({tick,tick});p.setPen(QColor("#dddddd"));p.drawLine(QPointF(at.x(),area.top()),QPointF(at.x(),area.bottom()));p.drawLine(QPointF(area.left(),at.y()),QPointF(area.right(),at.y()));centered(p,{at.x()-50,area.bottom()+8,100,28},axis.label(tick));p.drawText(QRectF(5,at.y()-14,88,28),Qt::AlignRight|Qt::AlignVCenter,axis.label(tick));}
    p.setPen(Qt::black);p.drawRect(area);p.setFont(plot_font(24,QFont::DemiBold));centered(p,{area.left(),825,area.width(),35},"East [m]");p.save();p.translate(25,area.center().y());p.rotate(-90);p.drawText(QRectF(-250,-17,500,34),Qt::AlignCenter,"North [m]");p.restore();p.setFont(font);
    p.save();p.setClipRect(area);
    for(const auto& layer:layers){auto ink=layer.color;ink.setAlpha(layer.points.size()>1000?65:180);p.setPen(QPen(ink,1.3));p.setBrush(Qt::NoBrush);for(const auto& v:layer.points){auto q=point(v);double r=layer.points.size()>1000?1.8:3.;if(layer.branch==0)p.drawEllipse(q,r,r);else if(layer.branch==1)p.drawRect(QRectF(q-QPointF(r,r),QSizeF(2*r,2*r)));else if(layer.branch==2)p.drawPolygon(QPolygonF{q+QPointF(0,-r),q+QPointF(-r,r),q+QPointF(r,r)});else{p.drawLine(q-QPointF(r,r),q+QPointF(r,r));p.drawLine(q+QPointF(-r,r),q+QPointF(r,-r));}}}
    for(const auto& layer:layers)if(layer.ellipses)for(const auto& e:*layer.ellipses)if(e.at("branch")==branches[layer.branch]){QPolygonF outline;for(const auto& q:e.at("outline"))outline<<point(xy(q[0],q[1]));p.setPen(QPen(layer.color,2.8,styles[layer.branch]));if(outline.size()>1)p.drawPolyline(outline);else if(!outline.empty())p.drawEllipse(outline.front(),4,4);}
    p.restore();draw_plot_legend(p,{920,85},legend,370);if(!count)centered(p,area,"No landing results");return img;
}
void write_collection_outputs(const StateSchema& schema,const Json& state,const Json& records,const Json& nominal,const Json& metadata,uint64_t seed,const QString& directory,const QStringList& selected,const std::function<void(const QString&)>& status,const Json* statistics,const Json* cachedEllipses){bool monte=state.at("sim.mode")=="Monte Carlo";
    const bool search=monte&&state.value("comparison.mode",std::string("Nominal"))!="Off";Json computedStats=Json::array();bool needsStats=!search&&(selected.contains("statistics.csv")||selected.contains("result.txt"));if(needsStats&&!statistics)computedStats=collection_statistics(records,metadata);const auto& stats=needsStats&&statistics?*statistics:computedStats;bool needsEllipses=selected.contains("landing_ellipses.csv")||selected.contains("montecarlo_landing_points.png")||(monte&&selected.contains("result.txt"));for(const auto& file:selected)needsEllipses|=file.startsWith("montecarlo_landing_");needsEllipses&=!search;Json computedEllipses;if(needsEllipses&&!cachedEllipses)computedEllipses=landing_ellipses(records);const auto& ellipses=needsEllipses&&cachedEllipses?*cachedEllipses:computedEllipses;auto keys=summary_keys(metadata);size_t successful=0;for(const auto& r:records)successful+=simulation_succeeded(r);
    // The comparison mode applies to Monte Carlo only.
    auto comparison=monte?comparison_settings(schema,state,nominal):ComparisonSettings{};
    const auto compared=compare_cases(comparison,records,monte?sampled_keys(schema,state):std::vector<std::string>{});const bool comparing=comparison.comparing();bool searched=false;for(const auto& r:records)searched|=r.value("search_run",size_t(0))>0;
    // Best case of each search run, the best case of all last.
    std::vector<size_t> bests;if(search&&comparison.scored){size_t first=best_case(compared);for(const auto& b:run_bests(records,compared))if(b.run&&b.best<records.size()&&b.best!=first)bests.push_back(b.best);bests.push_back(first);}
    std::set<double> gridSpeeds;std::vector<double> gridDirections;std::map<std::pair<double,double>,const Json*> gridRows;
    if(!monte){for(const auto& row:records){double speed=row.at("samples").at("wind_speed_m_s"),direction=row.at("samples").at("wind_direction_deg");gridSpeeds.insert(speed);auto key=std::make_pair(speed,direction);gridRows.emplace(key,&row);}gridDirections=sweep_directions(records);}
    // A full circle: equal clockwise steps in sweep order, and the last direction one step short of the first.
    auto full_direction_sweep=[&](){
        if(gridDirections.size()<3)return false;
        auto gap=[](double from,double to){double x=std::fmod(to-from,360.);return x<0?x+360:x;};
        double step=gap(gridDirections[0],gridDirections[1]);
        for(size_t i=1;i<gridDirections.size();++i)if(std::abs(gap(gridDirections[i-1],gridDirections[i])-step)>1e-7)return false;
        return std::abs(gap(gridDirections.back(),gridDirections.front())-step)<=1e-7;
    };
    const auto zones=landing_zones(state);
    const bool closeGridSweep=!monte&&full_direction_sweep();
    auto branch_enabled=[&](const std::string& branch){return landing_branch_enabled(state,branch);};
    // Sensitivity: dispersion (Off) only; computed once for the CSV, the figure and result.txt.
    std::vector<SensitivityRow> sensitivity;const bool sensitive=monte&&!search&&(selected.contains("sensitivity.csv")||selected.contains("montecarlo_first_order_indices.png")||selected.contains("result.txt"));if(sensitive)sensitivity=collection_sensitivity(schema,state,records,metadata,seed);
    static const std::map<QString,std::string> scatterMetrics={{"montecarlo_launch_clear_scatter.png","launch_clear_velocity_m_s"},{"montecarlo_apogee_scatter.png","apogee_altitude_m"},{"montecarlo_ballistic_downrange_scatter.png","hard_landing_downrange_m"},{"montecarlo_parachute_downrange_scatter.png","soft_landing_downrange_m"}};
    for(const auto& filename:selected){if(status)status(filename);QString path=directory+"/"+filename;
        if(filename=="input"||filename=="case_result.txt"||filename=="state.json"||filename=="landing_point.csv"||filename=="thrust.csv"||filename=="wind.csv"||filename=="cd.csv"||filename=="cna.csv"||filename=="cp.csv")continue;
        if(filename=="statistics.csv")table(path,stats,statistics_columns());
        else if(filename=="convergence.csv"){auto rows=collection_convergence(records,metadata);auto columns=statistics_columns(false);columns.insert(columns.begin(),{"checkpoint_cases","simulation_successful_cases","simulation_failed_cases","output_failed_cases","simulation_success_percent","simulation_wilson95_low_percent","simulation_wilson95_high_percent"});table(path,rows,columns);}

        else if(filename=="landing_ellipses.csv")table(path,ellipses,{"branch","region_type","target_coverage_percent","empirical_coverage_percent","inside_cases","outside_cases","case_count","total_cases","excluded_cases","geometry","covariance_rank","status","method","distance_order_rank","distance_squared_cutoff","scale_factor","center_latitude_deg","center_longitude_deg","semi_major_m","semi_minor_m","major_axis_bearing_deg"});
        else if(filename=="cases.csv"||filename=="multi_summary.csv"){Json rows=Json::array();std::vector<std::string> headers=monte?std::vector<std::string>{"case_id","case_index","success","failure_category"}:std::vector<std::string>{"case_id","wind_speed[m/s]","wind_direction[deg]","success","error"};std::set<std::string> sample_names;for(const auto& r:records)if(auto found=r.find("deviations");found!=r.end())for(auto it=found->begin();it!=found->end();++it)if(!it.value().is_null())sample_names.insert(it.key());if(monte){for(const auto& k:sample_names)headers.push_back("deviation__"+k);headers.insert(headers.end(),sample_names.begin(),sample_names.end());}// Grid columns carry their unit: name[unit] and the summary key of the value.
            std::vector<std::pair<std::string,std::string>> grid_columns;if(!monte){
                auto renamed=[](std::string name){for(auto [from,to]:std::initializer_list<std::pair<const char*,const char*>>{{"landing_velocity","landing_ground_speed"},{"air_velocity","airspeed"},{"max_velocity","max_airspeed"}})if(auto at=name.find(from);at!=std::string::npos)name.replace(at,std::string(from).size(),to);return name;};
                auto column=[&](const std::string& key){auto [name,unit]=summary_key_unit(key);grid_columns.push_back({renamed(name)+"["+unit+"]",key});};
                for(const char* key:{"launch_clear_time_s","launch_clear_velocity_m_s","launch_clear_acceleration_m_s2","max_dynamic_pressure_time_s","max_dynamic_pressure_pa","max_velocity_time_s","max_velocity_m_s","max_mach","apogee_time_s","apogee_altitude_m","apogee_latitude_deg","apogee_longitude_deg","apogee_downrange_m","apogee_air_velocity_m_s"})column(key);
                if(branch_enabled("soft")){column("parachute_deploy_time_s");if(state.value("para.second_enabled",false))column("second_parachute_deploy_time_s");}
                for(const auto& b:branches)if(branch_enabled(b))for(const char* suffix:{"time_s","latitude_deg","longitude_deg","altitude_m","downrange_m","velocity_m_s"})column(b+"_landing_"+suffix);
                for(const auto& [name,key]:grid_columns)headers.push_back(name);}
            const std::array<std::string,2> area_columns=monte?std::array<std::string,2>{"_landing_inside_area","_landing_area_margin_m"}:std::array<std::string,2>{"_landing_inside_area[-]","_landing_area_margin[m]"};
            auto summary=monte?keys:std::vector<std::string>{};if(monte)summary.erase(std::remove_if(summary.begin(),summary.end(),[&](const std::string& key){return metadata.at("summary_variables").at(key).at("branch").get<std::string>().rfind("payload",0)==0;}),summary.end());headers.insert(headers.end(),summary.begin(),summary.end());if(monte){headers.push_back("errors");headers.push_back("simulation_success");}if(monte)for(const auto& branch:branches)for(const char* axis:{"latitude_deg","longitude_deg"})headers.push_back(branch+"_landing_"+axis);if(monte)for(const auto& key:keys)if(metadata.at("summary_variables").at(key).at("branch").get<std::string>().rfind("payload",0)==0)headers.push_back(key);
            if(!zones.empty())for(const auto& b:branches)if(branch_enabled(b))for(const auto& suffix:area_columns)headers.push_back(b+suffix);
            if(comparing){for(const auto& item:comparison.items){headers.push_back("comparison__"+item.id+"_error");if(item.point){headers.push_back("comparison__"+item.id+"_east_m");headers.push_back("comparison__"+item.id+"_north_m");}}if(comparison.liftoff)headers.push_back("comparison_liftoff_time_s");if(searched){headers.push_back("comparison_search_run");headers.push_back("comparison_search_generation");}for(const char* name:{"comparison_score","comparison_fit_term","comparison_nominal_term","comparison_rank","comparison_closest"})headers.push_back(name);}
            size_t i=0;for(const auto& r:records){Json row={{"case_id",r["case_id"]},{"case_index",++i},{"success",r.value("success",false)},{"simulation_success",simulation_succeeded(r)},{"failure_category",r.value("failure_category",std::string{})},{"errors",r.value("error",std::string{})}};row.update(r["samples"]);row.update(r.value("summary",Json::object()));if(!monte){row["error"]=r.value("error",std::string{});row["wind_speed[m/s]"]=r["samples"].value("wind_speed_m_s",Json(nullptr));row["wind_direction[deg]"]=r["samples"].value("wind_direction_deg",Json(nullptr));row["second_parachute_deploy_time_s"]=r.value("events",Json::object()).value("second_parachute_deploy_time_s",Json(nullptr));for(const auto& [name,key]:grid_columns){auto value=row.value(key,Json(nullptr));row[name]=finite(value)&&std::abs(value.get<double>())<1e-7?Json(0.):value;}}static const Json emptyDeviations=Json::object();const auto& deviations=r.contains("deviations")?r.at("deviations"):emptyDeviations;for(const auto& k:sample_names)row["deviation__"+k]=deviations.value(k,Json(nullptr));
                if(comparing){const auto& cmp=compared[i-1];auto num=[](double v){return std::isfinite(v)?Json(v):Json(nullptr);};for(size_t k=0;k<comparison.items.size();++k){const auto& id=comparison.items[k].id;row["comparison__"+id+"_error"]=num(cmp.error[k]);if(comparison.items[k].point){row["comparison__"+id+"_east_m"]=num(cmp.east[k]);row["comparison__"+id+"_north_m"]=num(cmp.north[k]);}}if(comparison.liftoff){auto events=r.find("events");row["comparison_liftoff_time_s"]=events!=r.end()?events->value("liftoff_time_s",Json(nullptr)):Json(nullptr);}if(searched){row["comparison_search_run"]=r.value("search_run",size_t(0));row["comparison_search_generation"]=r.value("search_generation",size_t(0));}row["comparison_score"]=num(cmp.score);row["comparison_fit_term"]=num(cmp.fit);row["comparison_nominal_term"]=num(cmp.nominal);row["comparison_rank"]=cmp.rank?Json(cmp.rank):Json(nullptr);row["comparison_closest"]=cmp.closest;}
                if(!zones.empty())for(const auto& b:branches)if(const auto check=landing_check(zones,r,b)){row[b+area_columns[0]]=int(check->inside);row[b+area_columns[1]]=check->margin;}
                rows.push_back(row);}table(path,rows,headers);}
        else if(filename=="montecarlo_distributions.png")image(path,distributions(records,metadata));
        else if(filename=="sensitivity.csv"){if(sensitive)table(path,sensitivity_table(schema,state,sensitivity),sensitivity_columns);}
        else if(filename=="montecarlo_first_order_indices.png"){if(sensitive)image(path,sensitivity_image(sensitivity));}
        else if(filename=="montecarlo_score_scatter.png")image(path,monte_carlo_scatter_image(scatter_data(schema,state,records,{},&compared,bests)));
        else if(filename=="montecarlo_search_inputs.png")image(path,search_inputs_image(schema,state,records,compared));
        else if(filename=="montecarlo_search_history.png")image(path,search_history_image(records,compared));
        else if(monte&&scatterMetrics.count(filename)){const auto& key=scatterMetrics.at(filename);if(key=="soft_landing_downrange_m"&&!state.value("para.enabled",false))continue;image(path,monte_carlo_scatter_image(monte_carlo_scatter_data(schema,state,records,key)));}
        else if(filename=="montecarlo_landing_points.png"||filename=="grid_landing_points.png")image(path,monte?monte_carlo_landing_plot(records,nominal,search?Json::array():ellipses,state,comparison,bests):landing_plot(records,state));
        else if(filename=="grid_overview.png")image(path,grid_overview(records,metadata));
        else if(filename.startsWith("montecarlo_landing_")&&filename.endsWith(".kml")){auto branch=file_branch(filename.mid(19,filename.size()-23));if(!points(records,branch).empty())save(path,landing_regions_kml(branch,ellipses,zones));}
        else if(filename.startsWith("landing_range_")&&filename.endsWith(".kml")){auto b=file_branch(filename.mid(14,filename.size()-18));if(points(records,b).empty())continue;const auto& speeds=gridSpeeds;const auto& dirs=gridDirections;std::vector<std::pair<QString,std::vector<std::array<double,2>>>> outlines;for(double speed:speeds){std::vector<std::array<double,2>> line;size_t valid=0;auto flush=[&](){if(!line.empty()){outlines.push_back({number(speed)+" m/s",line});line.clear();}};for(double direction:dirs){Json point=nullptr;auto found=gridRows.find({speed,direction});if(found!=gridRows.end()){point=landing_point(*found->second,b);}if(point.is_null())flush();else{line.push_back({point["latitude"],point["longitude"]});++valid;}}if(closeGridSweep&&valid==dirs.size()&&line.size()>2)line.push_back(line.front());flush();}save(path,kml_document(branch_caption(b)+" wind range",outlines,false,zones));}
        else if(filename=="result.txt")save(path,collection_report(schema,state,records,metadata,seed,stats,ellipses,comparison,compared,monte,sensitive?&sensitivity:nullptr));

        else throw std::invalid_argument("Unknown collection output: "+filename.toStdString());
    }
}
}
