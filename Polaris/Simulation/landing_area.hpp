#pragma once
#include "GUI/state.hpp"
#include <array>
#include <optional>
#include <string>
#include <vector>
namespace polaris::app {
// The zones in which a landing is allowed: the setting area.zones, a list of circles and polygons. A landing passes when any zone
// holds it; the boundary belongs to the zone. Heights play no part.
inline constexpr const char* landing_zones_key="area.zones";
const StateSchema& landing_zone_schema();// The fields of one zone: shape, latitude, longitude, radius.
struct LandingZone {
    std::string name;bool circle=true;
    double latitude=0,longitude=0,radius=0;// [deg], [m]: the circle
    std::vector<std::array<double,2>> points;// latitude, longitude [deg]: the corners of the polygon in order, not closed
};
Json landing_zone_list(const Json& state);// The stored list; throws when it is not one.
// The first problem of a stored zone as a dictionary key; empty: none.
std::string landing_zone_problem(const Json& zone);
std::vector<LandingZone> landing_zones(const Json& state);// Throws an input error when a zone has a problem.
std::array<double,2> landing_offset(double latitude,double longitude,double from_latitude,double from_longitude);// East, north [m].
struct LandingCheck {bool inside=false;double margin=0;std::string zone;};// margin [m]: to the boundary, positive inside. zone: the one that holds the point, else the nearest.
std::optional<LandingCheck> check_landing(const std::vector<LandingZone>&,double latitude,double longitude);// Empty without zones or a point.
std::vector<std::array<double,2>> landing_zone_outline(const LandingZone&);// Closed line: latitude, longitude [deg].
}
