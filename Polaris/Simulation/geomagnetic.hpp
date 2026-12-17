#pragma once
#include "Output/io.hpp"
namespace polaris::app {
Json magnetic_field(const std::filesystem::path& coefficients,double latitude,double longitude,double ellipsoid_height,const std::string& datetime);
}
