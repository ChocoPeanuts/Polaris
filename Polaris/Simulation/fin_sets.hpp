#pragma once
#include "GUI/state.hpp"
#include "Simulation/shape_aero.hpp"
#include <optional>
namespace polaris::app {
// The fin sets of a body (state fields structure.fins and payload.structure.fins): JSON text, a list of {id, name, and the fields of fin_schema()}.
// A field that is missing has its default; unfinished input is kept as text.
const StateSchema& fin_schema();
// Keep the pointer in a variable while reading: another call may replace the list held inside.
std::shared_ptr<const Json> fin_sets(const Json& state,bool payload);
const char* fin_list_key(bool payload);
Json fin_value(const Json& set,const std::string& field);          // or the default
double fin_number(const Json& set,const std::string& field);
int fin_count(const Json& set);                                   // 0 while the entry is unfinished
// One field of a set is addressed as "structure.fins/<id>/<field>": custom conditions, Monte Carlo and messages use such a key like a field key.
struct FinKey {bool payload=false;std::string id,field;};
std::optional<FinKey> fin_key(const std::string& key);
std::string fin_key(bool payload,const std::string& id,const std::string& field);
bool has_setting(const Json& state,const std::string& key);
bool setting_defined(const StateSchema&,const std::string& key);  // whether or not the set exists
std::string fin_set_name(const Json& sets,const Json& set);// The name of a set for a column; a number tells sets of the same name apart.
std::string setting_name(const Json& state,const std::string& key);// with the name of the set in place of its id
const Json& setting_field(const StateSchema&,const std::string& key);
Json setting_value(const Json& state,const std::string& key);
double setting_number(const StateSchema&,const Json& state,const std::string& key);
void set_setting(Json& state,const std::string& key,const Json& value);
bool fin_used(const Json& set);// Also without the coefficients of the shape: a control fin set, or one of two fins, whose lift depends on the direction.
// The outer shape of a body as entered. `front`: where the body ends (the payload that stands on it begins there). With `shape` false only
// what the fins need is read. An error names the fields as input_error_prefix does.
BodyShape body_shape(const StateSchema&,const Json& state,bool payload,double front,bool shape);
// Where the body itself ends [m from its tail]: at the payload that stands on it, otherwise at its tip. Empty while the lengths are not complete.
struct BodyFront {double end,length;std::optional<double> mount;bool exposed=false;};
std::optional<BodyFront> body_front(const StateSchema&,const Json& state,bool payload);
}
