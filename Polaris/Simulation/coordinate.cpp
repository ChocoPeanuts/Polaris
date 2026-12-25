#include "physics.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>

namespace polaris {
using namespace detail;
Quat normalize(const Quat& q) {
    check(q,"Quaternion must be a finite 4-vector");
    double n=std::hypot(std::hypot(q[0],q[1]),std::hypot(q[2],q[3]));
    if(!std::isfinite(n)||n<=machine_eps) throw std::invalid_argument("Quaternion norm must be finite and greater than zero");
    return {q[0]/n,q[1]/n,q[2]/n,q[3]/n};
}
Mat3 ned_to_body(const Quat& value) {return unit_ned_to_body(normalize(value));}
Mat3 unit_ned_to_body(const Quat& q) {
    double x=q[0],y=q[1],z=q[2],w=q[3];
    return {x*x-y*y-z*z+w*w,2*(x*y+z*w),2*(x*z-y*w),
            2*(x*y-z*w),y*y-x*x-z*z+w*w,2*(y*z+x*w),
            2*(x*z+y*w),2*(y*z-x*w),z*z-x*x-y*y+w*w};
}
Quat unit_quaternion_rate(const Quat& q,const Vec3& w) {
    check(w,"angular rate must be finite");
    return {.5*(w[2]*q[1]-w[1]*q[2]+w[0]*q[3]),
            .5*(-w[2]*q[0]+w[0]*q[2]+w[1]*q[3]),
            .5*(w[1]*q[0]-w[0]*q[1]+w[2]*q[3]),
            .5*(-w[0]*q[0]-w[1]*q[1]-w[2]*q[2])};
}
Mat3 wind_to_body(double alpha,double beta) {
    if(!std::isfinite(alpha)||!std::isfinite(beta)) throw std::invalid_argument("air angles must be finite");
    double sa=std::sin(alpha),ca=std::cos(alpha),sb=std::sin(beta),cb=std::cos(beta);
    // WIND retains its along-flow X axis; BODY has longitudinal +Z.
    return {-sb,cb,0,sa*cb,sa*sb,ca,ca*cb,ca*sb,-sa};
}
Mat3 euler_to_body(double azimuth,double elevation,double roll) {
    check(Vec3{azimuth,elevation,roll},"Euler angles must be finite");
    double sa=std::sin(azimuth),ca=std::cos(azimuth),se=std::sin(elevation),ce=std::cos(elevation),
           sr=std::sin(roll),cr=std::cos(roll);
    // BODY: X right, Y reference-down, Z nose. Roll is about +Z.
    return {-sa*cr+ca*se*sr,ca*cr+sa*se*sr,ce*sr,
            sa*sr+ca*se*cr,-ca*sr+sa*se*cr,ce*cr,ca*ce,sa*ce,-se};
}
Quat body_to_quaternion(const Mat3& c) {
    check(c,"rotation must be finite");
    Quat candidates={1+c[0]-c[4]-c[8],1-c[0]+c[4]-c[8],1-c[0]-c[4]+c[8],1+c[0]+c[4]+c[8]};
    size_t i=static_cast<size_t>(std::max_element(candidates.begin(),candidates.end())-candidates.begin());
    Quat q{};q[i]=.5*std::sqrt(std::max(0.,candidates[i]));double denominator=4*q[i];
    if(i==0) {q[1]=(c[1]+c[3])/denominator;q[2]=(c[6]+c[2])/denominator;q[3]=(c[5]-c[7])/denominator;}
    else if(i==1) {q[0]=(c[1]+c[3])/denominator;q[2]=(c[5]+c[7])/denominator;q[3]=(c[6]-c[2])/denominator;}
    else if(i==2) {q[0]=(c[6]+c[2])/denominator;q[1]=(c[5]+c[7])/denominator;q[3]=(c[1]-c[3])/denominator;}
    else {q[0]=(c[5]-c[7])/denominator;q[1]=(c[6]-c[2])/denominator;q[2]=(c[1]-c[3])/denominator;}
    return normalize(q);
}
Vec3 body_to_euler(const Mat3& c) {
    check(c,"rotation must be finite");
    if(std::abs(c[8])>1+1e-12) throw std::invalid_argument("rotation entry is outside the unit interval");
    return {std::atan2(c[7],c[6])*(180/pi),-std::asin(std::clamp(c[8],-1.,1.))*(180/pi),
            std::atan2(c[2],c[5])*(180/pi)};
}
Mat3 eci_to_ecef(double t) {
    if(!std::isfinite(t)) throw std::invalid_argument("time must be finite");
    // One derivative evaluation asks for the same time several times (vehicle and canopy, RK4 midpoint stages).
    // The last result is kept per thread and reused only for the bitwise same time, so values are unchanged.
    thread_local std::uint64_t last_bits=~std::uint64_t(0);thread_local Mat3 last{};
    std::uint64_t bits;std::memcpy(&bits,&t,sizeof bits);if(bits==last_bits)return last;
    double c=std::cos(earth_rotation*t),s=std::sin(earth_rotation*t);
    last={c,s,0,-s,c,0,0,0,1};last_bits=bits;return last;
}
namespace {
Mat3 ecef_to_ned(double sl,double cl,double so,double co) {return {-sl*co,-sl*so,cl,-so,co,0,-cl*co,-cl*so,-sl};}
Vec3 ned_rotation(const Vec3& llh,const Vec3& velocity,double sl,double cl) {
    check(llh,"position_llh_deg_m must be finite");check(velocity,"velocity_ned_m_s must be finite");
    double latitude=llh[0]*(pi/180);
    double denominator=1-earth_e2*sl*sl;
    double prime=earth_a/std::sqrt(denominator)+llh[2];
    double meridian=earth_a*(1-earth_e2)/std::pow(denominator,1.5)+llh[2];
    positive(prime,"local curvature radius must be positive");positive(meridian,"local curvature radius must be positive");
    double down=0;
    if(std::abs(cl)<=1e-12) {
        if(std::abs(velocity[1])>1e-9) throw std::invalid_argument("NED transport rate is undefined for eastward motion at a pole");
    } else down=-velocity[1]*std::tan(latitude)/prime;
    return {earth_rotation*cl+velocity[1]/prime,-velocity[0]/meridian,-earth_rotation*sl+down};
}
}
Mat3 ecef_to_ned(const Vec3& llh) {
    double lat=llh[0]*(pi/180),lon=llh[1]*(pi/180);
    return ecef_to_ned(std::sin(lat),std::cos(lat),std::sin(lon),std::cos(lon));
}
namespace {
bool same_bits(double a,double b){return std::memcmp(&a,&b,sizeof a)==0;}
// latitude: the geodetic latitude in radians with its sine and cosine, for kinematics().
Vec3 llh_from_ecef(const Vec3& p,double& latitude,double& sl,double& cl) {
    check(p,"ECEF position must be a finite 3-vector");
    double x=p[0],y=p[1],z=p[2],horizontal=std::hypot(x,y);
    if(horizontal==0&&z==0) throw std::invalid_argument("LLH is undefined at the Earth centre");
    constexpr double b=earth_a*(1-earth_f),ep2=(earth_a*earth_a-b*b)/(b*b);
    // Sine and cosine of the angle atan2(z*a, horizontal*b), from which the iteration starts.
    const double u=z*earth_a,v=horizontal*b,length=std::sqrt(u*u+v*v),st=u/length,ct=v/length;
    latitude=std::atan2(z+ep2*b*st*st*st,horizontal-earth_e2*earth_a*ct*ct*ct);
    double longitude=std::atan2(y,x);
    double sine_of=std::numeric_limits<double>::quiet_NaN(),sine=0,root=0;
    for(int i=0;i<5;++i) {
        sine_of=latitude;sine=std::sin(latitude);root=std::sqrt(1-earth_e2*sine*sine);double n=earth_a/root;
        double next=std::atan2(z+earth_e2*n*sine,horizontal);
        double difference=std::abs(next-latitude);latitude=next;
        if(difference<=1e-14) break;
    }
    // A converged iteration usually ends on the latitude whose sine it has just taken.
    const bool known=same_bits(latitude,sine_of);sl=known?sine:std::sin(latitude);cl=std::cos(latitude);
    return {latitude*(180/pi),longitude*(180/pi),
            horizontal*cl+z*sl-earth_a*(known?root:std::sqrt(1-earth_e2*sl*sl))};
}
}
Vec3 ecef_to_llh(const Vec3& p) {double latitude,sl,cl;return llh_from_ecef(p,latitude,sl,cl);}
Vec3 llh_to_ecef(const Vec3& p) {
    check(p,"LLH position must be finite");
    double lat=p[0]*(pi/180),lon=p[1]*(pi/180),sl=std::sin(lat),cl=std::cos(lat);
    double n=earth_a/std::sqrt(1-earth_e2*sl*sl);
    return {(n+p[2])*cl*std::cos(lon),(n+p[2])*cl*std::sin(lon),(n*(1-earth_e2)+p[2])*sl};
}
Vec3 velocity_eci_to_ecef(const Vec3& velocity,const Mat3& c,const Vec3& position) {
    return mul(c,sub(velocity,{-earth_rotation*position[1],earth_rotation*position[0],0}));
}
Vec3 velocity_ecef_to_eci(const Vec3& velocity,const Mat3& c,const Vec3& position) {
    return add(mul(transpose(c),velocity),{-earth_rotation*position[1],earth_rotation*position[0],0});
}
Vec3 ned_rotation(const Vec3& llh,const Vec3& velocity) {
    check(llh,"position_llh_deg_m must be finite");double latitude=llh[0]*(pi/180);
    return ned_rotation(llh,velocity,std::sin(latitude),std::cos(latitude));
}
Vec3 ned_rotation(const Kinematics& k) {return ned_rotation(k.llh,k.velocity_ned,k.sin_latitude,k.cos_latitude);}
Kinematics kinematics(const State6& y,double t) {
    check(y,"translation must be finite");if(!std::isfinite(t)) throw std::invalid_argument("time must be finite");
    Kinematics k{};k.time=t;k.position_eci={y[0],y[1],y[2]};k.velocity_eci={y[3],y[4],y[5]};
    k.c_ie=eci_to_ecef(t);k.position_ecef=mul(k.c_ie,k.position_eci);double radians,sl,cl;k.llh=llh_from_ecef(k.position_ecef,radians,sl,cl);
    double lat=k.llh[0]*(pi/180),lon=k.llh[1]*(pi/180);
    // The sine and cosine of the latitude as converted back from degrees; when that is the same number, they are known.
    if(same_bits(lat,radians)){k.sin_latitude=sl;k.cos_latitude=cl;}else{k.sin_latitude=std::sin(lat);k.cos_latitude=std::cos(lat);}
    k.c_en=ecef_to_ned(k.sin_latitude,k.cos_latitude,std::sin(lon),std::cos(lon));k.velocity_ecef=velocity_eci_to_ecef(k.velocity_eci,k.c_ie,k.position_eci);
    k.velocity_ned=mul(k.c_en,k.velocity_ecef);check(k.velocity_ned,"non-finite kinematics");
    return k;
}
Kinematics kinematics(const State& y,double t){
    if(y.size()<6)throw std::invalid_argument("translation needs six state components");
    return kinematics(State6{y[0],y[1],y[2],y[3],y[4],y[5]},t);
}
}
