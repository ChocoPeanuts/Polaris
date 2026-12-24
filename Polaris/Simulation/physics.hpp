#pragma once
#include <algorithm>
#include <stdexcept>
#include <cmath>
#include <limits>
#include <array>
#include <memory>
#include <vector>
#include <map>
#include <variant>
#include <string>
#include <cstdint>
#include <cstring>

namespace polaris {
using State=std::vector<double>;
struct Data {
    using Array=std::vector<Data>;
    using Object=std::map<std::string,Data>;
    std::variant<std::monostate,double,int64_t,bool,std::string,Array,Object> value;
    Data()=default;
    Data(double v):value(v) {} Data(int v):value(int64_t(v)) {} Data(size_t v):value(int64_t(v)) {}
    Data(bool v):value(v) {} Data(const char* v):value(std::string(v)) {} Data(std::string v):value(std::move(v)) {}
    Data(Array v):value(std::move(v)) {} Data(Object v):value(std::move(v)) {}
};
template<class T> Data numbers(const T& v) {Data::Array a;for(double x:v)a.emplace_back(x);return a;}

using Vec3=std::array<double,3>;
using Mat3=std::array<double,9>;
using Quat=std::array<double,4>;
using State13=std::array<double,13>;
using State19=std::array<double,19>;
using State6=std::array<double,6>;
using State2=std::array<double,2>;
// Dynamic integrator state to a model's fixed-size state; the size is part of the phase contract.
template<size_t N> std::array<double,N> fixed(const State& y){if(y.size()!=N)throw std::invalid_argument("native state dimension mismatch");std::array<double,N> out;std::copy(y.begin(),y.end(),out.begin());return out;}
// BODY is right-handed: X reference-right, Y reference-down, Z toward the nose.
inline constexpr char body_axes_id[]="Z-forward";
constexpr double pi=3.141592653589793238462643383279502884;
constexpr double earth_rotation=7.2921151e-5;
constexpr double earth_a=6378137.0;
constexpr double earth_f=1.0/298.257223563;
constexpr double earth_e2=2*earth_f-earth_f*earth_f;
constexpr double earth_mu=3.986004418e14;
constexpr double earth_j2=1.08262668e-3;

// Small vector helpers are inline: they run in every right-hand-side evaluation.
inline Vec3 add(const Vec3& a,const Vec3& b) {return {a[0]+b[0],a[1]+b[1],a[2]+b[2]};}
inline Vec3 sub(const Vec3& a,const Vec3& b) {return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
inline Vec3 scale(const Vec3& a,double b) {return {a[0]*b,a[1]*b,a[2]*b};}
inline double dot(const Vec3& a,const Vec3& b) {return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
inline double norm(const Vec3& a) {return std::sqrt(dot(a,a));}
inline Vec3 cross(const Vec3& a,const Vec3& b) {return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
inline Vec3 mul(const Mat3& a,const Vec3& b) {
    return {a[0]*b[0]+a[1]*b[1]+a[2]*b[2],a[3]*b[0]+a[4]*b[1]+a[5]*b[2],a[6]*b[0]+a[7]*b[1]+a[8]*b[2]};
}
inline Mat3 mul(const Mat3& a,const Mat3& b) {
    Mat3 c{};
    for(size_t i=0;i<3;++i) for(size_t j=0;j<3;++j) for(size_t k=0;k<3;++k) c[3*i+j]+=a[3*i+k]*b[3*k+j];
    return c;
}
inline Mat3 transpose(const Mat3& a) {return {a[0],a[3],a[6],a[1],a[4],a[7],a[2],a[5],a[8]};}
Quat normalize(const Quat&);
Mat3 ned_to_body(const Quat&);
// For a quaternion already passed through normalize() (the RHS normalizes the state's once).
Quat unit_quaternion_rate(const Quat&,const Vec3&);
Mat3 unit_ned_to_body(const Quat&);
Mat3 wind_to_body(double,double);
Mat3 euler_to_body(double,double,double);
Quat body_to_quaternion(const Mat3&);
Vec3 body_to_euler(const Mat3&);
Mat3 eci_to_ecef(double);
Mat3 ecef_to_ned(const Vec3&);
Vec3 ecef_to_llh(const Vec3&);
Vec3 llh_to_ecef(const Vec3&);
// A launch site: its LLH with the ECEF position and the ECEF-to-NED rotation (and its transpose) derived from it once.
struct SiteFrame {
    Vec3 llh{},ecef{};Mat3 ned{},ned_t{};
    SiteFrame()=default;
    explicit SiteFrame(const Vec3& value):llh(value),ecef(llh_to_ecef(value)),ned(ecef_to_ned(value)),ned_t(transpose(ned)){}
};
Vec3 velocity_eci_to_ecef(const Vec3&,const Mat3&,const Vec3&);
Vec3 velocity_ecef_to_eci(const Vec3&,const Mat3&,const Vec3&);
Vec3 ned_rotation(const Vec3&,const Vec3&);
Vec3 angular_acceleration(const Vec3&,const Vec3&,const Vec3&);
Vec3 aero_damping(double,double,double,double,double,double,double,const Vec3&);
Vec3 drag(double,double,const Vec3&);
struct PointKinematics {Vec3 position,velocity,acceleration;};
PointKinematics moving_body_point(const Vec3&,const Vec3&,const Vec3&,const Mat3&,
                                 const Vec3&,const Vec3&,const Vec3&,const Vec3&,const Vec3&);
Vec3 gravity(const Vec3&,bool j2=true);
std::array<double,4> atmosphere(double);
// The standard atmosphere shifted to the temperature and the pressure of a point: the lapse rates stay, the pressure is
// hydrostatic. Without a point it is the standard atmosphere.
class Atmosphere {
public:
    Atmosphere();
    Atmosphere(double altitude,double temperature,double pressure);
    std::array<double,4> at(double altitude) const;// temperature, pressure, density, speed of sound
private:
    double offset_=0;std::array<double,8> pressures_;
};

struct Curve {
    std::vector<double> knots,values;
    explicit Curve(double value=0);
    Curve(std::vector<double>,std::vector<double>);
    double at(double) const;
};
// The air the vehicle flies in.
struct Wind {
    std::vector<double> heights,north,east;
    Atmosphere air;
    Wind(std::vector<double>,std::vector<double>,std::vector<double>);
    Vec3 at(double) const;
};
struct EngineSample {
    double time,thrust,fuel_rate,oxidizer_rate,fuel_consumed,oxidizer_consumed,fuel,oxidizer;
    bool active,pressure_active;
    double total_rate() const {return fuel_rate+oxidizer_rate;}
};
struct Engine {
    std::vector<double> times,thrust,fuel_rate,oxidizer_rate,cumulative_fuel,cumulative_oxidizer;
    std::vector<double> thrust_slopes,fuel_slopes,oxidizer_slopes;
    std::vector<double> boundaries;
    double burn_start=0,burn_end=0;
    double initial_fuel,final_fuel,initial_oxidizer,final_oxidizer,exit_area,reference_pressure;
    bool altitude_correction,enabled=true;
    Engine(std::vector<double>,std::vector<double>,std::vector<double>,std::vector<double>,
           std::vector<double>,std::vector<double>,double,double,double,double,bool,double,double);
    // side: -1 left limit, +1 right limit, 0 recorded point value.
    EngineSample at(double,int side=0) const;
    std::array<double,2> rate_derivatives(double,int side=0) const;
    double effective_thrust(const EngineSample&,double) const;
    bool burning(double t,int side=0) const {return enabled&&(t>burn_start||(t==burn_start&&side>=0))&&(t<burn_end||(t==burn_end&&side<=0));}
};
struct GeoidGrid {
    double north,west,latitude_step,longitude_step;
    size_t rows,columns;
    std::vector<double> values;
    GeoidGrid(double,double,double,double,size_t,size_t,std::vector<double>);
    double at(double,double) const;
};
struct HeightDatum {
    std::shared_ptr<GeoidGrid> geoid,correction;
    HeightDatum(std::shared_ptr<GeoidGrid> g,std::shared_ptr<GeoidGrid> c):geoid(std::move(g)),correction(std::move(c)) {if(!geoid||!correction)throw std::invalid_argument("both geoid and datum correction grids are required");}
    double offset(double lat,double lon) const {return geoid->at(lat,lon)+correction->at(lat,lon);}
    double orthometric(const Vec3& llh) const {return llh[2]-offset(llh[0],llh[1]);}
    double atmosphere_height(const Vec3& llh) const {return llh[2]-geoid->at(llh[0],llh[1]);}
    std::array<double,2> heights(const Vec3& llh) const {double n=geoid->at(llh[0],llh[1]);return {llh[2]-n,llh[2]-(n+correction->at(llh[0],llh[1]))};}
};
inline std::array<double,2> datum_heights(const Vec3& llh,const std::shared_ptr<HeightDatum>& datum){return datum?datum->heights(llh):std::array<double,2>{llh[2],llh[2]};}
inline double orthometric_height(const Vec3& llh,const std::shared_ptr<HeightDatum>& datum){return datum?datum->orthometric(llh):llh[2];}
inline double atmosphere_height(const Vec3& llh,const std::shared_ptr<HeightDatum>& datum){return datum?datum->atmosphere_height(llh):llh[2];}
struct MassProperties {
    double mass,dry_mass,fuel,oxidizer,propellant,cg,propellant_cg,oxidizer_cg;
    Vec3 inertia,inertia_rate;
};
struct MassModel {
    std::shared_ptr<Engine> engine;
    double dry_mass,dry_cg,fuel_cg,oxidizer_filled_cg,oxidizer_port;
    Vec3 dry_inertia;
    double fuel_roll_unit,fuel_pitch_unit,exit_diameter,payload_mass,payload_cg;
    Vec3 payload_inertia{};
    bool includes_fuel,includes_oxidizer;
    MassModel(std::shared_ptr<Engine>,double,double,Vec3,double,double,double,double,double,
              double,bool,bool,double,double);
    double oxidizer_position(double) const;
    MassProperties at(double) const;
    MassProperties from_sample(const EngineSample&) const;
    Vec3 cg_kinematics(double,int side=0) const;
    // The same from the engine sample at (t, side) and its mass properties, when the caller already has them.
    Vec3 cg_kinematics(const EngineSample&,const MassProperties&,double,int side=0) const;
    Vec3 inertia_derivative(double,int side=0) const;
    Vec3 inertia_derivative(const EngineSample&,const MassProperties&) const;
    Vec3 jet_moment(const Vec3&,double,const EngineSample&,const MassProperties&) const;
};
struct Kinematics {
    double time;
    Vec3 position_eci,velocity_eci,position_ecef,velocity_ecef,llh,velocity_ned;
    Mat3 c_ie,c_en;
    double sin_latitude=0,cos_latitude=0; // of llh[0]*(pi/180), as ecef_to_ned and ned_rotation compute them
};
Vec3 ned_rotation(const Kinematics&); // ned_rotation(llh, velocity_ned) with the stored latitude sine and cosine
Kinematics kinematics(const State6&,double);
// Read the translational prefix of a rigid/recovery state without a heap copy.
Kinematics kinematics(const State&,double);
struct AirData {
    Vec3 wind,velocity_ned,velocity_body;
    double speed,alpha,beta,density,sound,mach,q,pressure,temperature;
};
Vec3 aerodynamic_force(double density,double area,double cd,double cna,const Vec3& air_body);
// angles=false leaves alpha/beta at 0: the forces and moments never use them, only reports do.
AirData air_data(const Kinematics&,const Mat3&,const std::shared_ptr<Wind>&,double,const std::shared_ptr<HeightDatum>& datum=nullptr,bool angles=true);
// Control fins added to the body (spec 1.332). Every fin is a flat surface at one point: a normal force proportional to the sine of its
// local incidence, which covers body incidence, body rotation (damping) and deflection with one law.
// The body coefficients already contain these fins at zero deflection; only the change caused by the deflection is added.
// Angles of surfaces a flight program moves. A command takes effect at its time: from there the surface turns to its target at
// `rate`, then stays. Before the first command it has its angle of `start`.
struct SurfaceMotion {
    struct Command {double time,angle,target;}; // angle: where the surface is at `time` [rad]
    double rate=0; // [rad/s]
    std::vector<bool> driven; // per surface; the others keep their fixed angle
    std::vector<double> start; // the entered angles [rad]
    std::vector<std::vector<Command>> commands;
    double at(size_t surface,double time) const;
    void command(size_t surface,double time,double target);
    double next_change(double time) const; // the next time after `time` at which a surface starts or stops turning
};
struct ControlFins {
    Curve cna;                 // one fin [1/rad], body cross-section reference
    double cp,radius;          // CP from the tail and from the body axis [m]
    struct Fin {double x,y,sine,cosine;}; // outward unit vector (BODY), deflection; positive moves the leading edge toward increasing azimuth
    std::vector<Fin> fins;
    double area=0;             // reference cross-section of the body that carries them [m^2]
    bool payload=false;        // carried by the payload: part of the stack until the separation, then of the payload
    std::string set;           // the fin set, for the SIL programs that move it
    std::shared_ptr<SurfaceMotion> motion; // null: every fin keeps its angle
    Fin fin(size_t index,double time) const;
    double angle(size_t index,double time) const; // [rad]
    struct Load {Vec3 force,moment;}; // moment about the CG
    Load load(double time,double density,double mach,const Vec3& air,const Vec3& omega,double cg) const;
    double axial(double time,double density,double mach,double speed,double forward) const; // force along the body axis on the rail
};
// The lift of a set of two fins depends on the direction of the motion (spec 1.357). The body coefficients hold the mean over the
// directions and the damping of each axis; this adds the difference from the mean. Sets of three or more fins have none.
struct FinAsymmetry {
    Curve cna;                 // slope of the set, mean over the directions, on the reference area of the body
    double cp,arm;             // CP from the tail and from the CG the damping coefficients refer to [m]
    double cosine,sine;        // of twice the azimuth of its first fin
    double xx(double mach) const {return -cna.at(mach)*cosine;} // yy is its negative
    double xy(double mach) const {return -cna.at(mach)*sine;}
};
struct DirectionalCp {double least_cna,cp;}; // over every direction of the lateral motion; cp: the foremost one
DirectionalCp directional_cp(double cna,double cp,const std::vector<FinAsymmetry>&,double mach);
// The line the thrust acts along: unit direction and its point on the tail plane (or any point of the line), BODY, tail origin.
struct ThrustLine {Vec3 axis,point;};
// The gimbal of the engine: turns the thrust line, misalignment included, about the pivot on the body axis.
struct Gimbal {
    double pivot;              // from the tail [m]
    ThrustLine neutral;        // the line at zero gimbal angles
    std::array<double,2> angles{}; // toward +X and +Y [rad], for the axes no program moves
    std::shared_ptr<SurfaceMotion> motion; // null: both axes keep their angle
    double angle(size_t axis,double time) const;
    ThrustLine line(double time) const;
};
struct FlightDiagnostics {
    Kinematics kin;
    AirData air;
    MassProperties mass;
    EngineSample sample;
    Mat3 c_nb;
    Quat attitude; // normalize() of the state's quaternion
    Vec3 omega_ned,gravity,thrust,aero,force_eci,acceleration,aero_moment,aero_damping,
         jet_damping,thrust_moment,total_moment,angular_acceleration;
    double aero_power,jet_power,cp;
};
struct Flight {
    std::shared_ptr<HeightDatum> height_datum;
    std::shared_ptr<MassModel> mass;
    std::shared_ptr<Wind> wind;
    Curve cd,cna,cp;
    Curve clp,cmq,cnr;         // roll; pitch, from motion along Y; yaw, from motion along X
    double area,length,reference_altitude;
    bool shaped=false;        // coefficients come from the outer shape
    Curve jet_relief{0};       // base drag the jet takes off while the engine burns
    std::vector<FinAsymmetry> asymmetry;
    // CP of the least stable direction from the tail: the input one unless the body has a set of two fins.
    double reported_cp(double mach) const {const double value=cp.at(mach);return asymmetry.empty()?value:directional_cp(cna.at(mach),value,asymmetry,mach).cp;}
    Vec3 thrust_axis;
    // Where the thrust line crosses the tail plane (BODY, tail origin). With the aligned default the thrust has no
    // moment about the CG and the moment is not evaluated.
    Vec3 thrust_point{};
    std::vector<std::shared_ptr<const ControlFins>> fins; // the sets of control fins this body carries
    std::shared_ptr<const Gimbal> gimbal; // null without TVC; thrust_axis and thrust_point hold its fixed angles
    ThrustLine thrust_line(double time) const {return gimbal&&gimbal->motion?gimbal->line(time):ThrustLine{thrust_axis,thrust_point};}
    Flight(std::shared_ptr<MassModel>,std::shared_ptr<Wind>,Curve,Curve,Curve,double,double,
           Curve,Curve,Curve,double,Vec3);
    FlightDiagnostics diagnostics(const State13&,double,int side=0) const;
    // The RHS path (angles=false) skips the report-only incidence angles; every other field is identical.
    FlightDiagnostics diagnostics(const State13&,double,int side,bool angles) const;
    State13 derivative(double,const State13&,int side=0) const;
};
struct LauncherDiagnostics {
    double position,velocity;
    Vec3 llh,air;
    double air_rail,thrust,original_thrust,aero,gravity,net,acceleration,clear,free_acceleration,contact_reaction,inertial_axis_acceleration;
    bool held;
};
struct Launcher {
    std::shared_ptr<HeightDatum> height_datum;
    std::shared_ptr<MassModel> mass;
    std::shared_ptr<Wind> wind;
    Vec3 origin,axis;
    double rail,upper_lug,lower_lug,area,reference_altitude;double thrust_axial=1; /* thrust fraction along the rail */std::vector<std::shared_ptr<const ControlFins>> fins;std::shared_ptr<const Gimbal> gimbal;
    Curve cd,jet_relief{0};
    SiteFrame site;Vec3 axis_ecef{}; // frame of origin and the rail axis in ECEF, set at construction (origin and axis stay fixed)
    Launcher(std::shared_ptr<MassModel>,std::shared_ptr<Wind>,Vec3,Vec3,double,double,double,
             double,Curve,double);
    LauncherDiagnostics diagnostics(const State2&,double,int side=0) const;
    // position=false (RHS path) leaves llh at zero: only reports use it.
    LauncherDiagnostics diagnostics(const State2&,double,int side,bool position) const;
    State2 derivative(double,const State2&,int side=0) const;
    State2 released_derivative(double,const State2&,int side=0) const;
};
struct TranslationDiagnostics {
    Kinematics kin;
    Vec3 air,drag_ned,drag_eci,gravity,acceleration;
    double factor,cds;
    std::array<double,4> atmosphere;
};
struct Parachute {
    std::shared_ptr<HeightDatum> height_datum;
    std::shared_ptr<Wind> wind;
    std::shared_ptr<MassModel> attached_mass,detached_mass;
    double mass,cds,deploy,inflation,second_cds,second_deploy,second_inflation,
           reference_altitude,separation;
    Parachute(std::shared_ptr<Wind>,double,double,double,double,double,double,double,double,
              std::shared_ptr<MassModel>,std::shared_ptr<MassModel>,double);
    TranslationDiagnostics diagnostics(const State6&,double,int side=0) const;
    std::array<double,2> coefficients(double,int side=0) const;
};
struct CanopyLoad {double factor=0,cds=0;Vec3 air{},drag_ned{},drag_eci{};}; // air: velocity relative to the air, NED
struct RigidCanopy {
    std::shared_ptr<Flight> attached,detached;
    std::shared_ptr<Parachute> canopy;
    std::shared_ptr<Flight> body_model(double t,int side=0) const;
    FlightDiagnostics diagnostics(const State13&,double,int side=0) const;
    FlightDiagnostics diagnostics(const State13&,double,int side,bool angles,CanopyLoad* load=nullptr) const;
    State13 derivative(double,const State13&,int side=0) const;
};
struct RecoverySettings {
    bool enabled=false;
    double canopy_mass=.1,line_length=3.,stiffness=1000.,damping=20.,canopy_diameter=1.;
    Vec3 attachment={0,0,0}; // Tail reference, BODY axes; +Z points to the nose.
};
struct RecoveryMassProperties {
    MassProperties mass;
    Vec3 cg,cg_rate,cg_acceleration; // Tail/BODY reference, including lateral offset.
    Mat3 inertia;
};
RecoveryMassProperties recovery_mass_properties(const Flight&,const RecoverySettings&,double,int side=0);
// The same from the engine sample at (t, side) and its mass properties, when the caller already has them.
RecoveryMassProperties recovery_mass_properties(const Flight&,const RecoverySettings&,const EngineSample&,const MassProperties&,double,int side=0);
Vec3 tensor_angular_acceleration(const Vec3& omega,const Mat3& inertia,const Vec3& moment);
struct RecoveryDiagnostics {
    FlightDiagnostics body;
    Kinematics canopy;
    Vec3 attachment_eci,attachment_velocity_eci,canopy_drag_eci,line_force_eci,canopy_acceleration,cg_body,line_moment_body;
    Mat3 inertia;
    AirData canopy_air;
    double tension=0,line_length=0,extension=0,extension_rate=0,cds=0,factor=0;
};
struct Recovery {
    std::shared_ptr<Flight> attached,detached;
    std::shared_ptr<Parachute> canopy_model;
    RecoverySettings settings;
    std::shared_ptr<Flight> body_model(double,int side=0) const;
    State19 initial(const State13&,double) const;
    RecoveryDiagnostics diagnostics(const State19&,double,int side=0) const;
    // angles=false (RHS path) skips the report-only incidence angles of the body and canopy air data.
    RecoveryDiagnostics diagnostics(const State19&,double,int side,bool angles) const;
    State19 derivative(double,const State19&,int side=0) const;
};
struct TipoffDiagnostics {
    FlightDiagnostics base;
    double cg_rate,cg_acceleration,along,along_velocity,along_acceleration,position_error,velocity_error;
    Vec3 error_ned,velocity_error_ned,reaction,acceleration,angular_acceleration;
};
struct Tipoff {
    std::shared_ptr<Flight> flight;
    Vec3 origin,axis;
    double rail,lower_lug,frequency,damping;
    SiteFrame site;Vec3 axis_ecef{}; // frame of origin and the rail axis in ECEF, set at construction (origin and axis stay fixed)
    Tipoff(std::shared_ptr<Flight>,Vec3,Vec3,double,double,double,double);
    TipoffDiagnostics diagnostics(const State13&,double,int side=0) const;
    // angles=false (RHS path) skips the report-only incidence angles of the base flight diagnostics.
    TipoffDiagnostics diagnostics(const State13&,double,int side,bool angles) const;
    State13 derivative(double,const State13&,int side=0) const;
    double clear(double,const State13&) const;
    double lug_velocity(double,const State13&) const;
};
}

namespace polaris::detail {
constexpr double eps=1e-9;
constexpr double machine_eps=std::numeric_limits<double>::epsilon();

// std::isfinite from the exponent bits (the CRT call is a measurable share of each evaluation); same result.
inline bool finite(double x) {std::uint64_t bits;std::memcpy(&bits,&x,sizeof bits);return (bits&0x7ff0000000000000ull)!=0x7ff0000000000000ull;}
template<size_t N> void check(const std::array<double,N>& value,const char* label) {
    for(double x:value) if(!finite(x)) throw std::invalid_argument(label);
}
inline void positive(double x,const char* label) {
    if(!finite(x)||x<=0) throw std::invalid_argument(label);
}
}
