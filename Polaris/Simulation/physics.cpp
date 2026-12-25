#include "physics.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace polaris {
namespace {
using namespace detail;
size_t segment(const std::vector<double>& x,double value,int side=0) {
    auto i=(side<0?std::lower_bound(x.begin(),x.end(),value):std::upper_bound(x.begin(),x.end(),value))-x.begin();
    return std::min(x.size()-2,static_cast<size_t>(std::max<std::ptrdiff_t>(0,i-1)));
}

}
using namespace detail;
Vec3 gravity(const Vec3& p,bool j2) {
    check(p,"position_eci_m must be a finite 3-vector");
    double r2=dot(p,p);positive(r2,"position_eci_m radius must be positive");
    double r=std::sqrt(r2),xy=1,z=1;
    if(j2) {
        double z2=p[2]*p[2]/r2,correction=1.5*earth_j2*(earth_a/r)*(earth_a/r);
        xy+=correction*(1-5*z2);z+=correction*(3-5*z2);
    }
    double denominator=r*r*r;
    return {-earth_mu*p[0]*xy/denominator,-earth_mu*p[1]*xy/denominator,-earth_mu*p[2]*z/denominator};
}
namespace {
constexpr std::array<double,8> layer_heights={0,11000,20000,32000,47000,51000,71000,84852};
constexpr std::array<double,8> layer_lapse={-.0065,0,.001,.0028,0,-.0028,-.002,0};
constexpr std::array<double,8> layer_temperatures={288.15,216.65,216.65,228.65,270.65,270.65,214.65,186.946};
constexpr std::array<double,8> layer_pressures={101325,22632.06397,5474.888670,868.0186848,110.9063056,66.93887312,3.956420428,.3733835900};
constexpr double air_gas=8314.32/28.9644,standard_gravity=9.80665;
double geopotential(double altitude){constexpr double radius=6356766.;return altitude*radius/(radius+altitude);}
size_t layer(double h){auto it=std::upper_bound(layer_heights.begin(),layer_heights.end(),h);return static_cast<size_t>(std::max<std::ptrdiff_t>(0,it-layer_heights.begin()-1));}
// The pressure at h over the pressure at the bottom of its layer i.
double layer_ratio(size_t i,double bottom,double temperature,double h){
    return layer_lapse[i]==0?std::exp(standard_gravity/air_gas*(layer_heights[i]-h)/bottom):std::pow(bottom/temperature,standard_gravity/air_gas/layer_lapse[i]);}
}
Atmosphere::Atmosphere():pressures_(layer_pressures){}
Atmosphere::Atmosphere(double altitude,double temperature,double pressure) {
    const double h=geopotential(altitude);const size_t from=layer(h);
    auto standard=[&](size_t i,double height){return layer_temperatures[i]+layer_lapse[i]*(height-layer_heights[i]);};
    offset_=temperature-standard(from,h);
    // The top of layer i over its bottom.
    auto step=[&](size_t i){return layer_ratio(i,layer_temperatures[i]+offset_,standard(i,layer_heights[i+1])+offset_,layer_heights[i+1]);};
    pressures_[from]=pressure/layer_ratio(from,layer_temperatures[from]+offset_,temperature,h);
    for(size_t i=from;i+1<pressures_.size();++i)pressures_[i+1]=pressures_[i]*step(i);
    for(size_t i=from;i>0;--i)pressures_[i-1]=pressures_[i]/step(i-1);
    check(pressures_,"the atmosphere of the ground values is not finite");
}
std::array<double,4> Atmosphere::at(double altitude) const {
    const double h=geopotential(altitude);const size_t i=layer(h);
    const double bottom=layer_temperatures[i]+offset_,temperature=bottom+layer_lapse[i]*(h-layer_heights[i]);
    const double pressure=pressures_[i]*layer_ratio(i,bottom,temperature,h);
    std::array<double,4> result={temperature,pressure,pressure/(air_gas*temperature),std::sqrt(1.4*air_gas*temperature)};
    check(result,"atmosphere produced non-finite values");return result;
}
std::array<double,4> atmosphere(double altitude) {static const Atmosphere standard;return standard.at(altitude);}
Curve::Curve(double value):values{value} {if(!std::isfinite(value)) throw std::invalid_argument("coefficient must be finite");}
Curve::Curve(std::vector<double> x,std::vector<double> y):knots(std::move(x)),values(std::move(y)) {
    if(knots.size()<2||knots.size()!=values.size()) throw std::invalid_argument("coefficient table shape");
    for(size_t i=0;i<knots.size();++i)
        if(!std::isfinite(knots[i])||!std::isfinite(values[i])||(i&&knots[i]<=knots[i-1]))
            throw std::invalid_argument("coefficient table must be finite and ordered");
}
double Curve::at(double x) const {
    if(!std::isfinite(x)||x<0) throw std::invalid_argument("Mach must be finite and nonnegative");
    if(knots.empty()||x<=knots.front()) return values.front();
    if(x>=knots.back()) return values.back();
    size_t i=segment(knots,x);
    return values[i]+(values[i+1]-values[i])/(knots[i+1]-knots[i])*(x-knots[i]);
}
Wind::Wind(std::vector<double> h,std::vector<double> n,std::vector<double> e)
    :heights(std::move(h)),north(std::move(n)),east(std::move(e)) {
    if(heights.empty()||heights.size()!=north.size()||heights.size()!=east.size()) throw std::invalid_argument("wind table shape");
    for(size_t i=0;i<heights.size();++i)
        if(!std::isfinite(heights[i])||!std::isfinite(north[i])||!std::isfinite(east[i])||(i&&heights[i]<=heights[i-1]))
            throw std::invalid_argument("wind table must be finite and ordered");
}
Vec3 Wind::at(double h) const {
    if(!std::isfinite(h)) throw std::invalid_argument("wind height must be finite");
    h=std::max(0.,h);
    if(h<=heights.front()) return {north.front(),east.front(),0};
    if(h>=heights.back()) return {north.back(),east.back(),0};
    size_t i=segment(heights,h);double f=(h-heights[i])/(heights[i+1]-heights[i]);
    return {north[i]+f*(north[i+1]-north[i]),east[i]+f*(east[i+1]-east[i]),0};
}
Engine::Engine(std::vector<double> t,std::vector<double> thrust_values,std::vector<double> fuel_rates,
               std::vector<double> oxidizer_rates,std::vector<double> cumulative_f,std::vector<double> cumulative_o,
               double mf0,double mf1,double mo0,double mo1,bool correction,double area,double pressure)
    :times(std::move(t)),thrust(std::move(thrust_values)),fuel_rate(std::move(fuel_rates)),
     oxidizer_rate(std::move(oxidizer_rates)),cumulative_fuel(std::move(cumulative_f)),cumulative_oxidizer(std::move(cumulative_o)),
     initial_fuel(mf0),final_fuel(mf1),initial_oxidizer(mo0),final_oxidizer(mo1),exit_area(area),reference_pressure(pressure),altitude_correction(correction) {
    size_t n=times.size();
    if(n<2||thrust.size()!=n||fuel_rate.size()!=n||oxidizer_rate.size()!=n||cumulative_fuel.size()!=n||cumulative_oxidizer.size()!=n)
        throw std::invalid_argument("engine table shape");
    for(size_t i=0;i<n;++i) {
        if(!std::isfinite(times[i])||!std::isfinite(thrust[i])||!std::isfinite(fuel_rate[i])||!std::isfinite(oxidizer_rate[i])
           ||!std::isfinite(cumulative_fuel[i])||!std::isfinite(cumulative_oxidizer[i])||(i&&times[i]<=times[i-1]))
            throw std::invalid_argument("engine table must be finite and ordered");
        if(i) {
            double dt=times[i]-times[i-1];
            thrust_slopes.push_back((thrust[i]-thrust[i-1])/dt);
            fuel_slopes.push_back((fuel_rate[i]-fuel_rate[i-1])/dt);
            oxidizer_slopes.push_back((oxidizer_rate[i]-oxidizer_rate[i-1])/dt);
        }
    }
    boundaries.push_back(times.front());
    for(size_t i=1;i+1<n;++i)
        if(thrust_slopes[i]!=thrust_slopes[i-1]||fuel_slopes[i]!=fuel_slopes[i-1]||oxidizer_slopes[i]!=oxidizer_slopes[i-1])
            boundaries.push_back(times[i]);
    boundaries.push_back(times.back());
    bool found=false;
    for(size_t i=0;i+1<n;++i)
        if(thrust[i]!=0||thrust[i+1]!=0||fuel_rate[i]!=0||fuel_rate[i+1]!=0||oxidizer_rate[i]!=0||oxidizer_rate[i+1]!=0) {
            if(!found)burn_start=times[i];found=true;burn_end=times[i+1];
        }
}
EngineSample Engine::at(double t,int side) const {
    EngineSample s{t,0,0,0,0,0,initial_fuel,initial_oxidizer,false,false};
    if(!enabled)return s;
    if(std::isnan(t)) s.thrust=s.fuel_rate=s.oxidizer_rate=s.fuel_consumed=s.oxidizer_consumed=std::numeric_limits<double>::quiet_NaN();
    else if(t>times.back()||(side>0&&t==times.back())) {s.fuel_consumed=cumulative_fuel.back();s.oxidizer_consumed=cumulative_oxidizer.back();}
    else if(t>=times.front()&&!(side<0&&t==times.front())) {
        s.active=true;
        if(t==times.back()) {
            s.thrust=thrust.back();s.fuel_rate=fuel_rate.back();s.oxidizer_rate=oxidizer_rate.back();
            s.fuel_consumed=cumulative_fuel.back();s.oxidizer_consumed=cumulative_oxidizer.back();
        } else {
            size_t i=segment(times,t,side);double elapsed=t-times[i];
            s.thrust=thrust[i]+thrust_slopes[i]*elapsed;
            s.fuel_rate=fuel_rate[i]+fuel_slopes[i]*elapsed;s.oxidizer_rate=oxidizer_rate[i]+oxidizer_slopes[i]*elapsed;
            s.fuel_consumed=cumulative_fuel[i]+fuel_rate[i]*elapsed+.5*fuel_slopes[i]*elapsed*elapsed;
            s.oxidizer_consumed=cumulative_oxidizer[i]+oxidizer_rate[i]*elapsed+.5*oxidizer_slopes[i]*elapsed*elapsed;
        }
    }
    s.fuel=initial_fuel-s.fuel_consumed;s.oxidizer=initial_oxidizer-s.oxidizer_consumed;
    if(std::abs(s.fuel-final_fuel)<=1e-12) s.fuel=final_fuel;
    if(std::abs(s.oxidizer-final_oxidizer)<=1e-12) s.oxidizer=final_oxidizer;
    s.pressure_active=s.active&&(s.thrust!=0||s.total_rate()!=0);
    if(s.active&&side!=0) {
        size_t i=segment(times,t,side);
        s.pressure_active=thrust[i]!=0||thrust[i+1]!=0||fuel_rate[i]!=0||fuel_rate[i+1]!=0||oxidizer_rate[i]!=0||oxidizer_rate[i+1]!=0;
    }
    return s;
}
std::array<double,2> Engine::rate_derivatives(double t,int side) const {
    if(!enabled)return {0,0};
    if(!std::isfinite(t)) throw std::invalid_argument("time must be finite");
    if(t<times.front()||t>times.back()||(side<0&&t==times.front())||(side>0&&t==times.back())) return {0,0};
    size_t i=segment(times,t,side);return {fuel_slopes[i],oxidizer_slopes[i]};
}
double Engine::effective_thrust(const EngineSample& s,double pressure) const {
    if(!std::isfinite(pressure)) throw std::invalid_argument("ambient pressure must be finite");
    return !altitude_correction||!s.pressure_active?s.thrust:s.thrust+(reference_pressure-pressure)*exit_area;
}
GeoidGrid::GeoidGrid(double n,double w,double dy,double dx,size_t nr,size_t nc,std::vector<double> v)
    :north(n),west(w),latitude_step(dy),longitude_step(dx),rows(nr),columns(nc),values(std::move(v)) {
    positive(dy,"geoid latitude step must be positive");positive(dx,"geoid longitude step must be positive");
    if(!std::isfinite(n)||!std::isfinite(w)||nr<2||nc<2||nr>values.max_size()/nc||values.size()!=nr*nc)
        throw std::invalid_argument("invalid geoid grid dimensions");
    if(n>90||n-dy*(nr-1)<-90||w< -180||w+dx*(nc-1)>180)
        throw std::invalid_argument("geoid grid outside latitude/longitude domain");
}
double GeoidGrid::at(double latitude,double longitude) const {
    if(!std::isfinite(latitude)||!std::isfinite(longitude))throw std::invalid_argument("geoid coordinate must be finite");
    double y=(north-latitude)/latitude_step,x=(longitude-west)/longitude_step;
    auto snapped=[](double a,double error){double nearest=std::round(a);return std::abs(a-nearest)<=error?nearest:a;};
    y=snapped(y,8*std::numeric_limits<double>::epsilon()*std::max(std::abs(north),std::abs(latitude))/latitude_step);
    x=snapped(x,8*std::numeric_limits<double>::epsilon()*std::max(std::abs(west),std::abs(longitude))/longitude_step);
    if(y<0||x<0||y>rows-1||x>columns-1)throw std::out_of_range("geoid coordinate outside grid; extrapolation is forbidden");
    size_t r=std::min(rows-2,size_t(std::floor(y))),c=std::min(columns-2,size_t(std::floor(x)));
    double fy=y-r,fx=x-c,result=0;
    double weights[4]={(1-fy)*(1-fx),(1-fy)*fx,fy*(1-fx),fy*fx};
    for(size_t k=0;k<4;++k){if(weights[k]==0)continue;double v=values[(r+k/2)*columns+c+k%2];
        if(!std::isfinite(v))throw std::domain_error("geoid correction is undefined at this coordinate");result+=weights[k]*v;}
    return result;
}
MassModel::MassModel(std::shared_ptr<Engine> e,double md,double x,Vec3 inertia,double xf,double fuel_tank_port,double xo,double port,
                     double roll_unit,double pitch_unit,double exit,bool fuel,double payload,double xp)
    :engine(std::move(e)),dry_mass(md),dry_cg(x),fuel_filled_cg(xf),fuel_port(fuel_tank_port),oxidizer_filled_cg(xo),oxidizer_port(port),
     dry_inertia(inertia),fuel_roll_unit(roll_unit),fuel_pitch_unit(pitch_unit),exit_diameter(exit),
     payload_mass(payload),payload_cg(xp),includes_fuel(fuel) {}
double MassModel::fuel_position(double m) const {
    if(engine->initial_fuel<=0) return fuel_port;
    return fuel_port+std::clamp(m/engine->initial_fuel,0.,1.)*(fuel_filled_cg-fuel_port);
}
double MassModel::oxidizer_position(double m) const {
    if(engine->initial_oxidizer<=0) return oxidizer_port;
    return oxidizer_port+std::clamp(m/engine->initial_oxidizer,0.,1.)*(oxidizer_filled_cg-oxidizer_port);
}
MassProperties MassModel::from_sample(const EngineSample& s) const {
    double mf=s.fuel,mo=s.oxidizer,mf0=engine->initial_fuel,mo0=engine->initial_oxidizer;
    if(!std::isfinite(mf)||!std::isfinite(mo)||mf<0||mo<0||mf>mf0||mo>mo0)
        throw std::invalid_argument("Remaining propellant must be within initial mass");
    double xf=fuel_position(mf),xo=oxidizer_position(mo);
    double included=includes_fuel?mf0:0;
    double mass=dry_mass+mf-included+mo;
    positive(mass,"mass must be finite and positive");
    double moment=dry_mass*dry_cg+(mf-included)*xf;
    moment+=mo*xo;
    double cg=moment/mass,mp=mf+mo;
    double xp=mp>std::max(1e-12,(mf0+mo0)*1e-12)?(mf*xf+mo*xo)/mp:cg;
    double roll=dry_inertia[2]+mf*fuel_roll_unit;
    double pitch=dry_inertia[0]+dry_mass*(dry_cg-cg)*(dry_cg-cg)+mf*fuel_pitch_unit
                 +mf*(xf-cg)*(xf-cg)+mo*(xo-cg)*(xo-cg);
    if(includes_fuel) {roll-=mf0*fuel_roll_unit;pitch-=mf0*fuel_pitch_unit+mf0*(xf-cg)*(xf-cg);}
    Vec3 inertia={pitch,pitch+(dry_inertia[1]-dry_inertia[0]),roll};
    if(payload_mass>0) {
        double total=mass+payload_mass,attached=(mass*cg+payload_mass*payload_cg)/total;
        double transverse=mass*(cg-attached)*(cg-attached)+payload_mass*(payload_cg-attached)*(payload_cg-attached);
        mass=total;cg=attached;inertia[0]+=transverse;inertia[1]+=transverse;
        inertia=add(inertia,payload_inertia);
    }
    for(double i:inertia) positive(i,"measured dry inertias are inconsistent with engine mode and propellant geometry");
    Vec3 rate={s.fuel_rate*fuel_pitch_unit,s.fuel_rate*fuel_pitch_unit,s.fuel_rate*fuel_roll_unit};
    return {mass,dry_mass,mf,mo,mp,cg,xp,xf,xo,inertia,rate};
}
MassProperties MassModel::at(double t) const {return from_sample(engine->at(t));}
Vec3 MassModel::cg_kinematics(double t,int side) const {auto s=engine->at(t,side);return cg_kinematics(s,from_sample(s),t,side);}
Vec3 MassModel::cg_kinematics(const EngineSample& s,const MassProperties& p,double t,int side) const {
    auto slopes=engine->rate_derivatives(t,side);
    double fr=-s.fuel_rate,orr=-s.oxidizer_rate,fa=-slopes[0],oa=-slopes[1];
    double xr=0,xa=0,fuel_xr=0,fuel_xa=0;
    if(s.active&&engine->initial_oxidizer>0) {
        double per_mass=(oxidizer_filled_cg-oxidizer_port)/engine->initial_oxidizer;
        xr=orr*per_mass;xa=oa*per_mass;
    }
    if(s.active&&engine->initial_fuel>0) {
        double per_mass=(fuel_filled_cg-fuel_port)/engine->initial_fuel;
        fuel_xr=fr*per_mass;fuel_xa=fa*per_mass;
    }
    double mr=fr+orr,ma=fa+oa;
    double moment_r=fr*p.fuel_cg+orr*p.oxidizer_cg+s.oxidizer*xr+s.fuel*fuel_xr;
    double moment_a=fa*p.fuel_cg+oa*p.oxidizer_cg+2*orr*xr+s.oxidizer*xa+2*fr*fuel_xr+s.fuel*fuel_xa;
    double rate=(moment_r-p.cg*mr)/p.mass;
    return {p.cg,rate,(moment_a-p.cg*ma-2*rate*mr)/p.mass};
}
Vec3 MassModel::inertia_derivative(double t,int side) const {
    auto s=engine->at(t,side);return inertia_derivative(s,from_sample(s));
}
Vec3 MassModel::inertia_derivative(const EngineSample& s,const MassProperties& p) const {
    double fr=-s.fuel_rate,orr=-s.oxidizer_rate;
    double xr=s.active&&engine->initial_oxidizer>0?
        orr*(oxidizer_filled_cg-oxidizer_port)/engine->initial_oxidizer:0.;
    double fuel_xr=s.active&&engine->initial_fuel>0?
        fr*(fuel_filled_cg-fuel_port)/engine->initial_fuel:0.;
    // Differentiate the SAME diagonal inertia model about its instantaneous CG.
    // The common CG-rate term cancels because sum(m_i*(x_i-CG))=0,
    // including the signed initial components and attached payload.
    double rf=p.fuel_cg-p.cg,ro=p.oxidizer_cg-p.cg;
    double transverse=fr*(fuel_pitch_unit+rf*rf)+orr*ro*ro+2*s.oxidizer*ro*xr+2*s.fuel*rf*fuel_xr;
    return {transverse,transverse,fr*fuel_roll_unit};
}
Vec3 MassModel::jet_moment(const Vec3& omega,double,const EngineSample& s,const MassProperties& p) const {
    // Open-system angular momentum about the instantaneous CG with exhaust co-rotating at the nozzle exit:
    // I*w_dot = M - I_dot*w - mdot_out*(r_e x (w x r_e)) - mdot_out*(R_e^2/2)*w_roll.
    // I_dot is the signed derivative of the whole diagonal inertia about the moving CG; the exit lies on the
    // axis at the tail origin (x=0), so |r_e| = cg_tail. A point propellant at x_p reduces this to the classic
    // jet damping -mdot_out*((cg-0)^2-(cg-x_p)^2)*w. Positions are tail-referenced; the body length is unused.
    double mdot=s.total_rate(),arm=p.cg,radius=exit_diameter/2;auto rate=inertia_derivative(s,p);
    return {(-rate[0]-mdot*arm*arm)*omega[0],(-rate[1]-mdot*arm*arm)*omega[1],(-rate[2]-mdot*radius*radius/2)*omega[2]};
}
}
