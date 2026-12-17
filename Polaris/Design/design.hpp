#pragma once
#include "GUI/state.hpp"
#include <functional>
namespace polaris::app {
Json parachute_design(const StateSchema&,const Json&);
Json barrowman_design(const StateSchema&,const Json&,
    const std::function<bool()>& cancelled={},const std::function<void(double)>& progress={});
Json barrowman_simulation_values(const Json& result,const Json& current_state);
Json barrowman_upper_fin_values(const Json& result,const Json& current);
Json barrowman_control_fin_values(const Json& result,const Json& current);
Json barrowman_payload_control_fin_values(const Json& result,const Json& current);
}
