#pragma once
#include "Simulation/solver.hpp"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <string_view>
namespace polaris::app {
using Json=nlohmann::ordered_json;
// "v<a>.<b>.<c>".
extern const char* const application_version;
// The folder of this program (polaris.dll in a version, the program of a build).
const std::filesystem::path& module_directory();
// dev\ of the version. Its presence makes a version a development version; a build that is not packaged always is one.
std::filesystem::path developer_directory();
bool developer_version();
std::string version_label();
// Build-tree paths, empty in a package.
extern const char* const development_resources;
extern const char* const development_cmake;
const std::filesystem::path& resource_directory();
Json read_json(const std::filesystem::path&);
// The GUI and calculation accept the same quoted/home-relative input paths.
std::filesystem::path input_path(std::string,const std::filesystem::path& base={});
const Json& resource_json(const std::string& filename);
// Indexed lookup for immutable shared resources; ordinary JSON falls back to find().
const Json* resource_member(const Json&,const std::string& key);
void write_json(const std::filesystem::path&,const Json&);
enum class FileMode {Create,Replace};
// Serialize into memory first, then write the destination directly. No sidecar.
void write_bytes(const std::filesystem::path&,std::string_view,FileMode mode=FileMode::Create);
Json to_json(const Data&);
// Independent work only. Results are reduced by callers in input order.
void parallel_for(size_t count,size_t workers,const std::function<void(size_t)>&);using TileLoader=std::function<State(const std::string&,int,int,int)>;
RunConfig read_run_config(const Json&,const TileLoader& tiles={});
std::shared_ptr<MassModel> read_mass_model(const Json&);
Curve read_curve(const Json&);
Json run_result(const RunConfig&,bool full_logs=true);
std::shared_ptr<Core> run_complete(const RunConfig&,bool full_logs=true,bool detailed_diagnostics=true);
Json serialize_result(const Core&);
// Deterministic replay comparison: timing/profiling fields are omitted from
// the result contract, not removed by the comparator.
void compare_results(const Json&,const Json&,const std::string& path="",double relative=1e-11,double absolute=1e-9);
}
