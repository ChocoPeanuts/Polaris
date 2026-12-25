#include "Simulation/shape_aero.hpp"
#include <algorithm>
#include <cmath>
namespace polaris {
BodyGeometry body_geometry(const BodyShape& b,int count){return {b.length,b.diameter,std::max(b.nose_length,1e-9),b.tail_length,b.tail_diameter,double(count),double(b.nose_shape)};}
namespace {
constexpr double roughness=60e-6; // painted surface [m]
// Radius along the nose, u=0 at its rear end and 1 at the front end: the nose shape between the two diameters.
struct Nose {
    BodyGeometry scaled;double front,step,length;
    explicit Nose(const BodyShape& b):front(b.nose_diameter/2),step((b.diameter-b.nose_diameter)/2),length(b.nose_length){scaled=body_geometry(b);scaled[1]=std::max(2*step,1e-12);}
    double radius(double u) const {return front+step*nose_fraction(scaled,u);}
};
struct NoseIntegral {double volume,wetted;};
double nose_profile(const BodyShape& b,double u){return Nose(b).radius(u);}
NoseIntegral nose_integral(const BodyShape& b){
    if(b.nose_length<=0)return {0,0};
    static thread_local std::array<double,4> last{};static thread_local NoseIntegral r{0,0};const std::array<double,4> key={b.diameter,b.nose_diameter,b.nose_length,double(b.nose_shape)};if(key==last)return r;
    r={0,0};last=key;const Nose nose(b);
    // Finer toward the front end, where a blunt nose is steep.
    constexpr int bands=400;double u0=0,r0=nose.radius(0);
    for(int i=1;i<=bands;++i){const double s=1-double(i)/bands,u1=1-s*s,r1=nose.radius(u1),h=(u1-u0)*nose.length;r.volume+=pi*h*(r0*r0+r0*r1+r1*r1)/3;r.wetted+=pi*(r0+r1)*std::hypot(h,r1-r0);u0=u1;r0=r1;}
    return r;
}
double skin_friction(double mach,double length){
    const double reynolds=std::max(1e4,mach*340.3*length/1.4607e-5),smooth=1/std::pow(1.5*std::log(reynolds)-5.6,2),rough=.032*std::pow(roughness/length,.2),s=mach*mach;
    return mach<1?std::max(smooth,rough)*(1-.1*s):std::max(smooth*std::pow(1+.15*s,-.58),rough/(1+.18*s));
}
struct Drag {double wetted=0,fins=0,pressure=0;};// areas [m^2]: friction works on wetted and fins, pressure is already force over dynamic pressure
Drag drag_areas(const BodyShape& b,double mach){
    Drag r;const double tail=b.tail_length>0?b.tail_length:0,end=b.end_diameter();
    r.wetted=pi*b.diameter*(b.length-b.nose_length-tail)+nose_integral(b).wetted;
    // Only a cone meets the body at an angle.
    if(b.nose_shape==0&&b.nose_length>0){const double drop=(b.diameter-b.nose_diameter)/2;r.pressure+=.8*drop*drop/(drop*drop+b.nose_length*b.nose_length)*(b.area()-pi*b.nose_diameter*b.nose_diameter/4);}
    if(tail>0){const double fall=b.diameter-end;r.wetted+=pi*(b.diameter+end)/2*std::hypot(tail,fall/2);if(fall>0){const double g=tail/fall;r.pressure+=base_drag(mach)*(b.area()-pi*end*end/4)*(g<=1?1:g<3?(3-g)/2:0);}}
    for(size_t i=0;i<b.fins.size();++i){const auto& f=b.fins[i];const auto n=fin_slope(b,i).numbers.values;const double front=f.count*f.span*f.thickness,run=n[2];
        r.fins+=2*f.count*n[11]*(1+2*f.thickness/n[12]);
        r.pressure+=front*(front_drag(mach)*f.span*f.span/(f.span*f.span+run*run)+base_drag(mach));}
    return r;
}
}
double front_drag(double m){const double s=m*m;return .85*(m<=1?1+s/4+s*s/40:1.84-.76/s+.166/(s*s)+.035/(s*s*s));}
double base_drag(double m){return m<=1?.12+.13*m*m:.25/m;}
double nozzle_relief(double base,double exit_share,double mach){return base_drag(mach)*std::min(base,exit_share);}
double nose_radius(const BodyShape& b,double u){return nose_profile(b,u);}
void check_shape(const BodyShape& b){
    auto need=[](bool good,const char* field,int fin=-1){if(!good)throw ShapeError(field,fin);};
    need(b.length>0,"length");need(b.diameter>0,"diameter");
    need(b.nose_shape>=0&&b.nose_shape<=3,"nose_shape");need(b.nose_diameter>=0&&b.nose_diameter<=b.diameter,"nose_diameter");
    // A length of zero is a plain cylinder; an ogive is at least as long as its radius grows.
    need(b.nose_length>=0&&b.nose_length<=b.length&&(b.nose_length>0||b.nose_diameter==b.diameter)&&(b.nose_shape!=1||b.nose_length>=(b.diameter-b.nose_diameter)/2*(1-1e-12)),"nose_length");
    need(b.tail_length>=0&&b.tail_length+b.nose_length<=b.length,"tail_length");need(b.tail_length<=0||(b.tail_diameter>=0&&b.tail_diameter<=b.diameter),"tail_diameter");
    for(size_t i=0;i<b.fins.size();++i){const auto& f=b.fins[i];const int at=int(i);need(f.count>=2&&f.count<=8,"count",at);need(f.thickness>0,"thickness",at);need(f.root>0,"root",at);need(f.tip>=0,"tip",at);need(f.span>0,"span",at);need(f.offset>=0,"position",at);
        const auto g=body_geometry(b,f.count);const double front=root_attachment(g,f.root,f.offset)[0];need(front<=(b.length-b.nose_length)*(1+1e-9),"position",at);
        try{const auto n=fin_slope(b,i).numbers.values;need(std::isfinite(n[18])&&n[11]>0,"span",at);}catch(const BarrowmanError&){need(false,"trailing",at);}
        need(fin_slope(b,i).numbers.values[2]+f.tip>=0,"trailing",at);}
}
FinSlope fin_slope(const BodyShape& b,size_t index){return fin_slope(b,b.fins.at(index));}
FinSlope fin_slope(const BodyShape& b,const FinShape& f,double density){
    const auto g=body_geometry(b,f.count);const double projected=root_attachment(g,f.root,f.offset)[0]-f.offset;
    FinSlope r;r.numbers=calculate_fin(g,{f.root,f.tip,f.trailing-f.tip+projected,f.span,f.offset},f.thickness,density);r.azimuth=f.azimuth;r.count=f.count;
    const auto& n=r.numbers.values;r.aspect=2*std::hypot(n[10],n[2]+(f.tip-projected)/2)/(projected+f.tip);return r;
}
double FinSlope::cna(double mach) const {
    const double m=std::min(mach,shape_mach_limit);return numbers.values[18]*(1+std::hypot(1.,aspect))/(1+std::sqrt(1+(1-m*m)*aspect*aspect));
}
std::vector<SlopePart> body_slopes(const BodyShape& b){
    // Slender body: 2 dA / S, acting at the volume centre of the growing section. A flat face adds none.
    std::vector<SlopePart> r;const double area=b.area(),front=pi*b.nose_diameter*b.nose_diameter/4;
    if(b.nose_length>0&&front<area)r.push_back({2*(1-front/area),b.length-b.nose_length+(nose_integral(b).volume-front*b.nose_length)/(area-front)});
    if(b.tail_length>0&&b.tail_diameter<b.diameter){const double d=b.tail_diameter;r.push_back({2*(d*d/(b.diameter*b.diameter)-1),b.tail_length-b.tail_length/3*(1+d/(b.diameter+d))});}
    return r;
}
double shape_roll_damping(const BodyShape& b,const FinSlope& f,double length){
    const double tip=f.numbers.polygon[3][1]+f.numbers.values[4];return -2*f.count*std::pow(tip,4)/(pi*b.area()*length*length);
}
double shape_drag(const BodyShape& body,const BodyShape* upper,double mach){
    const double length=body.length+(upper?upper->length:0),friction=skin_friction(mach,length);auto own=drag_areas(body,mach);
    auto square=[](double d){return pi*d*d/4;};const double base=base_drag(mach),front=front_drag(mach);
    double wetted=own.wetted,fins=own.fins,pressure=own.pressure+base*square(body.end_diameter());
    if(upper){const auto top=drag_areas(*upper,mach);wetted+=top.wetted;fins+=top.fins;pressure+=top.pressure+front*square(upper->nose_diameter);
        // The step between the two bodies.
        const double step=square(body.nose_diameter)-square(upper->end_diameter());pressure+=step>0?front*step:-base*step;
    }else pressure+=front*square(body.nose_diameter);
    return (friction*((1+body.diameter/(2*length))*wetted+fins)+pressure)/body.area();
}
}
