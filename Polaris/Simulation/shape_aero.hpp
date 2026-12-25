#pragma once
#include "Design/barrowman.hpp"
namespace polaris {
// Aerodynamic coefficients of an outer shape: Barrowman slopes with a subsonic compressibility factor on the fins, and a drag
// build-up of skin friction, pressure and base drag (Niskanen, OpenRocket technical documentation). Reference: body cross-section.
struct FinShape {int count=4;double thickness=0,root=0,tip=0,trailing=0,span=0,offset=0,azimuth=0;size_t entry=0;};// offset: root trailing end from the tail; trailing: tip trailing end behind the root one; entry: its place in the list of fin sets
struct BodyShape {
    double length=0,diameter=0;              // length: from the tail to the front end of this body
    int nose_shape=1;double nose_diameter=0,nose_length=0; // as BodyGeometry; the front end is a flat face of nose_diameter
    double tail_diameter=0,tail_length=0;
    std::vector<FinShape> fins;
    double area() const {return pi*diameter*diameter/4;}
    double end_diameter() const {return tail_length>0?tail_diameter:diameter;}
};
constexpr double shape_mach_limit=.9; // the fin factor keeps its value above it, and wave drag is not modelled
struct FinSlope {
    FinNumbers numbers;double azimuth=0,aspect=0;int count=0;
    double cna(double mach) const;           // of the set, mean over the directions
    double cp() const {return numbers.values[17];}
};
// The dimensions are checked; an error names the field (length, diameter, nose_length, nose_diameter, tail_length, tail_diameter, or a fin field).
struct ShapeError:std::invalid_argument {std::string field;int fin;ShapeError(std::string f,int i=-1):std::invalid_argument("Invalid shape: "+f),field(std::move(f)),fin(i){}};
void check_shape(const BodyShape&);
double nose_radius(const BodyShape&,double u); // u: 0 at the rear end of the nose, 1 at the front end
FinSlope fin_slope(const BodyShape&,size_t index);
FinSlope fin_slope(const BodyShape&,const FinShape&,double density=0); // a set the body need not have; the density [kg/m^3] gives its mass
BodyGeometry body_geometry(const BodyShape&,int fin_count=4);
struct SlopePart {double cna,cp;};           // CP from the tail
std::vector<SlopePart> body_slopes(const BodyShape&); // nose and tail section
double shape_roll_damping(const BodyShape&,const FinSlope&,double length); // at rest; grows with the slope of the fins
double front_drag(double mach);              // of a flat front face, on its own area
double base_drag(double mach);               // of a flat base, on its own area
// Drag coefficient on the cross-section of `body`; `upper` stands on its front end. Zero incidence, power off.
double shape_drag(const BodyShape& body,const BodyShape* upper,double mach);
// What the jet takes off the base drag while the engine burns: `base` is the share of the reference area the tail end has.
double nozzle_relief(double base,double exit_share,double mach);
}
