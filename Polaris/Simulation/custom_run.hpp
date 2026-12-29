#pragma once
#include "Simulation/run_simulation.hpp"
namespace polaris::desktop {
const Json& custom_input_groups();
const Json& custom_input_fields();// The inputs a custom condition can change, in the order of the pages.
QString custom_input_caption(const std::string& key);// The name of an input in the outputs.
const Json& custom_text_inputs();// What a custom TXT can read of the inputs of one flight: such rows with identifier (input.<key>, "/" as ".") and kind.
std::string custom_reference_key(const std::string& key);
Json normalize_custom_job(const StateSchema&,Json job);
QStringList selected_single_comparisons(const Json& state,const Json& metadata);
bool custom_override_allowed(const StateSchema&,const std::string&);
bool custom_override_applicable(const std::string& key,const std::string& mode);
bool custom_override_set_only(const std::string&);
bool custom_output_setting_allowed(const StateSchema&,const std::string&);
Json custom_output_settings(const StateSchema&,const Json&);
Json custom_effective_state(const StateSchema&,const Json& baseline,const Json& job);
Json custom_jobs(const Json& state);
// The order and the groups of the runs: {"job":id}, or {"id","name","enabled","jobs":[id,...]}. A run that is listed nowhere follows at the end.
Json custom_outline(const Json& state);
Json custom_runs(const Json& state);// The runs in that order; a run of a switched-off group is off.
void validate_custom_jobs(const StateSchema&,const Json& baseline,const Json& jobs,bool require_enabled=true);
Json run_custom(const StateSchema&,Json,const Json&,const QString&,std::shared_ptr<std::atomic<bool>>,const std::function<void(const Progress&)>&);
}
