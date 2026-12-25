#pragma once
#include "../Simulation/physics.hpp"
#include <stdexcept>
namespace polaris {
struct BarrowmanError:std::runtime_error {std::string code;Data::Array values;
    BarrowmanError(std::string c,std::string message,Data::Array v={}):std::runtime_error(message),code(c),values(v){} };
using BodyGeometry=std::array<double,7>; // L,D,nose,tail,tailD,N,shape(cone/ogive/parabolic/ellipse)
using FinParameters=std::array<double,5>;
struct FinNumbers {std::array<double,24> values{};std::vector<std::array<double,2>> polygon;};
double fin_count_interference(double count);
double flutter_velocity(double root,double tip,double span,double thickness,double young_gpa,double poisson,double altitude);
FinNumbers calculate_fin(const BodyGeometry&,const FinParameters&,double,double);
Data::Object fin_data(const FinNumbers&);
double nose_fraction(const BodyGeometry&,double);
std::array<double,6> root_attachment(const BodyGeometry&,double,double);
double fin_skin_friction(double,double);
Data::Object fin_drag(const BodyGeometry&,const Data::Object&,double,double,double,double);
std::array<double,11> fin_drag(const BodyGeometry&,const FinNumbers&,double,double,double,double);
double fin_cp_radius(const FinNumbers&); // area centroid distance from the body axis [m]
}
