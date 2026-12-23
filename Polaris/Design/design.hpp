#pragma once
#include "GUI/state.hpp"
#include <functional>
namespace polaris::app {
Json parachute_design(const StateSchema&,const Json&);
Json barrowman_design(const StateSchema&,const Json&,
    const std::function<bool()>& cancelled={},const std::function<void(double)>& progress={});
Json barrowman_simulation_values(const Json& result,const Json& current_state);
Json barrowman_upper_fin_values(const Json& result,const Json& current);
// The nose, the tail and the fin sets of the structure page for the whole design, named `name` and `upper_name`.
Json barrowman_shape_values(const Json& result,const Json& current,bool payload,const std::string& name,const std::string& upper_name);
// The designed fins written over the dimensions of one fin set.
Json barrowman_fin_set_values(const Json& result,const Json& current,bool payload,const std::string& id);
}
