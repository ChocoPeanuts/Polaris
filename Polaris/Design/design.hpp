#pragma once
#include "GUI/state.hpp"
#include <functional>
namespace polaris::app {
Json parachute_design(const StateSchema&,const Json&);
// The optimisation of one fin set. The body, its mass and the other sets are the inputs of the structure page; a set that is switched on is
// part of the entered mass, one that is switched off is not. The fins there now count as the same material as the designed ones.
struct FinTarget {bool payload=false;std::string id="lower";};
const char* fin_design_prefix(bool payload);                      // of its own settings
bool fin_design_input(const std::string& key,bool payload);       // whether a setting changes the design
Json fin_design(const StateSchema&,const Json& state,const FinTarget&,
    const std::function<bool()>& cancelled={},const std::function<void(double)>& progress={});
// The body as entered, with the same keys as "best" of a result; "fin" is null while the set is off.
Json fin_design_now(const StateSchema&,const Json& state,const FinTarget&);
// The settings that take over a result: the fin set, the mass, the CG and the moments of inertia, and the coefficients entered as constants.
Json fin_design_values(const StateSchema&,const Json& result,const Json& state);
}
