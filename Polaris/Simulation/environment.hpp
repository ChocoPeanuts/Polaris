#pragma once
#include "Simulation/request.hpp"
#include <QString>
namespace polaris::desktop {
using namespace polaris::app;
struct Environment {
    std::shared_ptr<HeightDatum> datum;
    QString terrain_cache;
    TileLoader tiles;
    std::function<bool()> cancel;
    Json metadata=Json::object();
    RunConfig config(const StateSchema&,const Json& state,const std::filesystem::path& source={}) const;
    Json resolve(const StateSchema&,const Json& state,const std::filesystem::path& source={}) const;
    RunConfig config(const Json& resolved) const;
};
Environment load_environment(const QString& cache,std::function<bool()> cancel={});
double coordinate_altitude(const QString& cache,double latitude,double longitude,std::function<bool()> cancel={});
double egm96_height(double latitude,double longitude,double ellipsoid,const QString& resource);
// %LOCALAPPDATA%/Polaris/shared: downloaded terrain, compiled SIL programs and the user data.
QString shared_directory();
QString path_string(const std::filesystem::path&);
std::filesystem::path file_path(const QString&);
}
