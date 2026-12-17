#pragma once
#include "../Simulation/physics.hpp"
#include <stdexcept>
namespace polaris {
struct BarrowmanError:std::runtime_error {std::string code;Data::Array values;
    BarrowmanError(std::string c,std::string message,Data::Array v={}):std::runtime_error(message),code(c),values(v){} };
using BodyGeometry=std::array<double,7>; // L,D,nose,tail,tailD,N,shape(cone/ogive/parabolic/ellipse)
using FinParameters=std::array<double,5>;
struct FinNumbers {std::array<double,24> values{};std::vector<std::array<double,2>> polygon;};
void validate_geometry(const BodyGeometry&);
double fin_count_interference(double count);
double flutter_velocity(double root,double tip,double span,double thickness,double young_gpa,double poisson,double altitude);
FinNumbers calculate_fin(const BodyGeometry&,const FinParameters&,double,double);
Data::Object fin_data(const FinNumbers&);
double fin_cp_radius(const FinNumbers&); // area centroid distance from the body axis [m]
double nose_fraction(const BodyGeometry&,double);
double nose_volume(const BodyGeometry&);
std::array<double,6> root_attachment(const BodyGeometry&,double,double);
Data::Object fin_properties(const BodyGeometry&,const FinParameters&,double,double);
double fin_skin_friction(double,double);
Data::Object fin_drag(const BodyGeometry&,const Data::Object&,double,double,double,double);
std::array<double,11> fin_drag(const BodyGeometry&,const FinNumbers&,double,double,double,double);
Data::Array body_components(const BodyGeometry&);
struct Barrowman {
    BodyGeometry geometry;double mass,cg,thickness,density,young,poisson,altitude;bool included;
    double body_cna,body_moment,fixed_clp=0;Data::Array parts; // parts: every component except the designed fins
    Barrowman(BodyGeometry,double,double,double,double,double,double,double,bool);
    void add_fixed_fins(const FinNumbers&,double count); // a second fin set of fixed shape; its mass stays in the input mass
    Data::Object screen(const FinParameters&) const;
    FinNumbers screen_fast(const FinParameters&) const;
    Data::Object completion(const FinParameters&,double) const;
};
}
