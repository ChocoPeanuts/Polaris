#pragma once
#include "GUI/state.hpp"
namespace polaris::app {
// An input the calculation finds in error is reported as this prefix and its field keys separated by commas; the GUI names the fields.
inline constexpr const char* input_error_prefix="#LOC_Input_Error_Fields:";
Json parachute_deployment_modes(const Json& state);
// A calculation-only copy. Editable/cache/export state keeps every original value.
Json effective_simulation_state(const StateSchema&,const Json& state);
// Environment is explicit: supplying null height_datum intentionally disables
// datum conversion for controlled tests. No network/cache fallback is used.
Json resolve_gui_state(const StateSchema&,const Json& state,const Json& environment,const std::filesystem::path& state_file={},const TileLoader& tiles={},const std::function<bool()>& cancel={});
// Gimbal angles: the fixed input and the name of its sampled value.
struct ControlAngle{const char *key,*sample;};
const std::vector<ControlAngle>& control_angles();
bool payload_angle(const ControlAngle&);
bool control_angle_fitted(const ControlAngle&,const Json& state);// The gimbal exists.
bool control_angle_active(const ControlAngle&,const Json& state);// It exists and keeps the angle of the settings: a SIL program does not move it.
const ControlAngle* control_angle(const std::string& key); // null for any other key
// The deflection of one fin of a control fin set: the keys of its angle and of the Monte Carlo width of its set (fin_sets.hpp), and the name of the sample.
struct FinAngle{bool payload;std::string set;int index;std::string key,width,sample;};
std::vector<FinAngle> fin_angles(const Json& state);
bool fin_angle_active(const FinAngle&,const Json& state);// No SIL program moves it.
// Sets the thrust axis, the thrust line and the fin angles of a resolved run; a sample replaces the value of the state.
void set_control(const StateSchema&,const Json& state,const Json& samples,Json& model);
// With a payload the vehicle inputs describe the whole vehicle (spec 1.345). Rebuilds the first stage of a resolved run from them: its
// mass, CG and inertia in every branch, and the aerodynamics of the detached flight. Reads model.stage, flight and payload_flight; does
// nothing without a payload.
void derive_first_stage(Json& model);
// Mass and aerodynamics of a body as entered, for the structure page: CG at launch, coefficients at Mach 0.3, positions from its tail [m].
// The vehicle is the whole vehicle. Throws while its inputs are not complete.
struct BodySummary{static constexpr double mach=.3;double length,cg,cp,cd,clp,cmq,cnr;std::array<double,2> cna,cp_axis;};// cp: of the less stable direction; the arrays: X and Y
// With `shape` every coefficient comes from the outer shape, whatever source is chosen; the moments of inertia are not needed then.
BodySummary body_summary(const StateSchema&,const Json& state,bool payload,bool shape=false);
Json resolve_wind(const StateSchema&,const Json& state,double declination);
// The thrust file is a RASP motor file (.eng), which also gives the mass of the propellant [kg].
bool motor_file(const std::filesystem::path&);
double motor_propellant(const std::filesystem::path&);
Json read_gui_state(const StateSchema&,const Json& input,const std::filesystem::path& source={});
std::string local_datetime();
std::string default_downloads_directory();
}
