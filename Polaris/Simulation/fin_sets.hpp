#pragma once
#include "GUI/state.hpp"
#include "Simulation/shape_aero.hpp"
#include <optional>
namespace polaris::app {
// The fin sets of a body (state fields structure.fins and payload.structure.fins): JSON text, a list of {id, and the fields of fin_schema()}.
// A body has up to two sets, "lower" and "upper"; a set that is switched off waits in structure.fins_off with its inputs.
// A field that is missing has its default; unfinished input is kept as text.
const StateSchema& fin_schema();
// Keep the pointer in a variable while reading: another call may replace the list held inside.
std::shared_ptr<const Json> fin_sets(const Json& state,bool payload);
const char* fin_list_key(bool payload);
const char* fin_off_key(bool payload);
const std::vector<std::string>& fin_set_ids();                    // lower, upper
const char* fin_set_title(const std::string& id);                 // dictionary key of its name
bool fin_sets_unread(const Json& state,bool payload);             // The list holds sets of another kind.
Json fin_changes(const Json& state,bool payload,const Json& sets);// The settings for these sets; a set that is left out is switched off.
Json fin_switch(const Json& state,bool payload,const std::string& id,bool on);
Json fin_value(const Json& set,const std::string& field);          // or the default
double fin_number(const Json& set,const std::string& field);
int fin_count(const Json& set);                                   // 0 while the entry is unfinished
// One field of a set is addressed as "structure.fins/<id>/<field>": custom conditions, Monte Carlo and messages use such a key like a field key.
struct FinKey {bool payload=false;std::string id,field;};
std::optional<FinKey> fin_key(const std::string& key);
std::string fin_key(bool payload,const std::string& id,const std::string& field);
bool has_setting(const Json& state,const std::string& key);
bool setting_defined(const StateSchema&,const std::string& key);  // whether or not the set is on
const Json& setting_field(const StateSchema&,const std::string& key);
Json setting_value(const Json& state,const std::string& key);          // of a set that is off, too
std::string setting_store(const Json& state,const std::string& key);  // the state field that holds it
double setting_number(const StateSchema&,const Json& state,const std::string& key);
void set_setting(Json& state,const std::string& key,const Json& value);
bool fin_used(const Json& set);// Also without the coefficients of the shape: a control fin set, or one of two fins, whose lift depends on the direction.
// The outer shape of a body as entered. `front`: where the body ends (the payload that stands on it begins there). With `shape` false only
// what the fins need is read. An error names the fields as input_error_prefix does.
BodyShape body_shape(const StateSchema&,const Json& state,bool payload,double front,bool shape);
// What the outer shape of a body gives; the rest comes from the constants and files.
struct ShapeUse {bool cd=false,cna=false,cp=false,damping=false;bool any() const {return cd||cna||cp||damping;}};
ShapeUse shape_use(const Json& state,bool payload);
// Where the body itself ends [m from its tail]: at the payload that stands on it, otherwise at its tip. Empty while the lengths are not complete.
struct BodyFront {double end,length;std::optional<double> mount;bool exposed=false;};
std::optional<BodyFront> body_front(const StateSchema&,const Json& state,bool payload);
}
