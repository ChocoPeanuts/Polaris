#include "Simulation/landing_area.hpp"
#include "Simulation/request.hpp"
#include <algorithm>
#include <cmath>
namespace polaris::app {
namespace {
constexpr double degree=3.14159265358979323846/180,semi_major=6378137.,flattening=1/298.257223563;
// Metres of a degree of latitude and of longitude on the WGS84 ellipsoid.
std::array<double,2> degree_lengths(double latitude){
    const double e2=flattening*(2-flattening),s=std::sin(latitude*degree),w=1-e2*s*s,prime=semi_major/std::sqrt(w);
    return {prime*(1-e2)/w*degree,prime*std::cos(latitude*degree)*degree};
}
// East and north [m] of a point from another, with the lengths at the latitude between them.
std::array<double,2> offset(double latitude,double longitude,const std::array<double,2>& from){
    const auto length=degree_lengths((latitude+from[0])/2);return {std::remainder(longitude-from[1],360.)*length[1],(latitude-from[0])*length[0]};
}
double cross(const std::array<double,2>& a,const std::array<double,2>& b,const std::array<double,2>& c){return (b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]);}
// Two edges share a point.
bool meet(const std::array<double,2>& a,const std::array<double,2>& b,const std::array<double,2>& c,const std::array<double,2>& d){
    auto side=[](double v){return v>0?1:v<0?-1:0;};
    auto within=[](const auto& p,const auto& q,const auto& r){return std::min(p[0],q[0])<=r[0]&&r[0]<=std::max(p[0],q[0])&&std::min(p[1],q[1])<=r[1]&&r[1]<=std::max(p[1],q[1]);};
    const int s1=side(cross(a,b,c)),s2=side(cross(a,b,d)),s3=side(cross(c,d,a)),s4=side(cross(c,d,b));if(s1*s2<0&&s3*s4<0)return true;
    return (s1==0&&within(a,b,c))||(s2==0&&within(a,b,d))||(s3==0&&within(c,d,a))||(s4==0&&within(c,d,b));
}
LandingZone read_zone(const Json& zone){
    const auto& schema=landing_zone_schema();auto number=[&](const char* field){return schema.numeric_value(field,zone.value(field,schema.field(field).at("default")));};
    LandingZone r;r.enabled=landing_zone_enabled(zone);r.name=zone.value("name",std::string{});const auto shape=zone.value("shape",std::string("Circle"));if(shape!="Circle"&&shape!="Polygon")throw std::invalid_argument("Invalid landing zone");
    r.circle=shape=="Circle";if(r.circle){r.latitude=number("latitude");r.longitude=number("longitude");r.radius=number("radius");return r;}
    for(const auto& point:zone.value("points",Json::array()))r.points.push_back({schema.numeric_value("latitude",point.at(0)),schema.numeric_value("longitude",point.at(1))});return r;
}
std::string zone_problem(const LandingZone& zone){
    if(zone.circle)return zone.radius>0?"":"#LOC_Area_Error_Radius";
    const size_t n=zone.points.size();if(n<3)return "#LOC_Area_Error_Points";
    std::vector<std::array<double,2>> p;for(const auto& point:zone.points)p.push_back({std::remainder(point[1]-zone.points[0][1],360.),point[0]});
    double area=0;for(size_t i=0;i<n;++i){const auto& a=p[i];const auto& b=p[(i+1)%n];if(a==b)return "#LOC_Area_Error_Crossing";area+=a[0]*b[1]-b[0]*a[1];}
    // Neighbouring edges share one corner: they cross when they fold back.
    for(size_t i=0;i<n;++i)for(size_t j=i+1;j<n;++j){const bool next=j==i+1,last=i==0&&j==n-1;
        if(next||last){const auto &corner=p[next?j:0],&before=p[next?i:n-1],&after=p[next?(j+1)%n:1];
            if(cross(before,corner,after)==0&&(before[0]-corner[0])*(after[0]-corner[0])+(before[1]-corner[1])*(after[1]-corner[1])>0)return "#LOC_Area_Error_Crossing";}
        else if(meet(p[i],p[i+1],p[j],p[(j+1)%n]))return "#LOC_Area_Error_Crossing";}
    return area==0?"#LOC_Area_Error_Crossing":"";
}
}
const StateSchema& landing_zone_schema(){static const StateSchema schema(resource_json("settings_schema.json").at("landing_zone"));return schema;}
Json landing_zone_list(const Json& state){
    auto found=state.find(landing_zones_key);if(found==state.end()||!found->is_string()||found->get_ref<const std::string&>().empty())return Json::array();
    auto zones=Json::parse(found->get_ref<const std::string&>());if(!zones.is_array())throw std::invalid_argument("Invalid landing zones");
    for(const auto& zone:zones)if(!zone.is_object()||!zone.contains("id")||!zone.at("id").is_string())throw std::invalid_argument("Invalid landing zones");return zones;
}
bool landing_zone_enabled(const Json& zone){return zone.value("enabled",landing_zone_schema().field("enabled").at("default").get<bool>());}
std::string landing_zone_problem(const Json& zone){try{return zone_problem(read_zone(zone));}catch(const std::exception&){return "#LOC_Input_InvalidNumber";}}
std::vector<LandingZone> landing_zones(const Json& state){
    std::vector<LandingZone> zones;const auto list=landing_zone_list(state);
    for(const auto& zone:list)if(landing_zone_enabled(zone)){if(!landing_zone_problem(zone).empty())throw std::invalid_argument(std::string(input_error_prefix)+landing_zones_key);zones.push_back(read_zone(zone));}return zones;
}
std::array<double,2> landing_offset(double latitude,double longitude,double from_latitude,double from_longitude){return offset(latitude,longitude,{from_latitude,from_longitude});}
std::optional<LandingCheck> check_landing(const std::vector<LandingZone>& zones,double latitude,double longitude){
    if(zones.empty()||!std::isfinite(latitude)||!std::isfinite(longitude))return {};std::optional<LandingCheck> best;
    for(const auto& zone:zones){
        double margin;if(zone.circle){const auto d=offset(latitude,longitude,{zone.latitude,zone.longitude});margin=zone.radius-std::hypot(d[0],d[1]);}
        else{// Seen from the landing point: the nearest edge, and how often the outline passes to the east.
            std::vector<std::array<double,2>> p;for(const auto& point:zone.points)p.push_back(offset(point[0],point[1],{latitude,longitude}));double nearest=INFINITY;bool inside=false;
            for(size_t i=0;i<p.size();++i){const auto &a=p[i],&b=p[(i+1)%p.size()];const double x=b[0]-a[0],y=b[1]-a[1],t=std::clamp(-(a[0]*x+a[1]*y)/(x*x+y*y),0.,1.);nearest=std::min(nearest,std::hypot(a[0]+t*x,a[1]+t*y));
                if((a[1]>0)!=(b[1]>0)&&a[0]-a[1]*x/y>0)inside=!inside;}
            margin=inside?nearest:nearest>0?-nearest:0;}
        if(!best||margin>best->margin)best=LandingCheck{margin>=0,margin,zone.name};}
    return best;
}
std::vector<std::array<double,2>> landing_zone_outline(const LandingZone& zone){
    std::vector<std::array<double,2>> line;if(zone.circle){const auto length=degree_lengths(zone.latitude);for(int i=0;i<=72;++i){const double a=i*5*degree;line.push_back({zone.latitude+zone.radius*std::cos(a)/length[0],zone.longitude+zone.radius*std::sin(a)/length[1]});}return line;}
    line=zone.points;if(!line.empty())line.push_back(line.front());return line;
}
}
