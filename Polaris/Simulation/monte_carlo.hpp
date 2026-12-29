#pragma once
#include "GUI/state.hpp"
#include <deque>
#include <limits>
#include <random>
namespace polaris::app {
struct Parameter{std::string width,target,name;bool relative;double fixed;const char* absolute_unit=nullptr;const char* alternate=nullptr;};
std::vector<Parameter> uncertainty_parameters(const Json& state);// With one entry per fin of the control fin sets; keys as in fin_sets.hpp.
bool uncertainty_active(const Parameter&,const Json& state);
std::string uncertainty_unit_key(const Parameter&);
bool uncertainty_relative(const Parameter&,const Json& state);
std::string uncertainty_sample_key(const Parameter&,const Json& state);
std::string uncertainty_width_unit(const Parameter&,const Json& state);
// A sample drawn on the positive side only (0 .. +width): the wind-speed offset in m/s. The wind direction has its own width.
bool uncertainty_one_sided(const std::string& sample_key);
// The standard deviation of the drawn values, in widths.
double uncertainty_deviation(bool one_sided);
// The cases are flown to match given results: a search from uniform draws.
bool target_mode(const Json& state);
struct Draw{Json state,samples,deviations,ranges;};
class SamplingDomain {
public:
    SamplingDomain(const StateSchema&,const Json& state,const Json& resolved);
    std::pair<double,double> bounds(const std::string&,std::pair<double,double>,const Json& sampled)const;
    double nominal(const Parameter&)const;
    // coordinates: one value in 0..1 per sampled input, in parameter order, mapped onto its effective interval instead of a random draw.
    Draw draw(uint64_t seed,size_t index,bool include_state=true,const std::vector<double>* coordinates=nullptr)const;
    size_t dimension()const;
    // The case's inputs as coordinates (0.5 for a collapsed interval); empty when the draw has no ranges.
    std::vector<double> coordinates(const Json& ranges,const Json& deviations)const;
private:
    struct SamplingParameter {Parameter parameter;bool active;double nominal,original,half,width;std::string key,unit;};
    std::vector<SamplingParameter> parameters_;
    const StateSchema& schema_;Json state_,effective_;double length_,fuel_,included_,center_=0,available_=-1,wind_min_=std::numeric_limits<double>::infinity(),wind_max_=0,cd_min_=0,cna_min_=0,cd_share_=0,cna_share_=0,thrust_max_=0,burn_time_=0;std::vector<std::pair<double,double>> lower_,upper_;State cp_;std::shared_ptr<const SamplingDomain> payload_;
    // Parts that are not first-stage structure [kg, mm from the tail, kg m2]: the dry payload (first when there is one), the included propellant.
    struct Part{double mass,cg,pitch,roll;};std::vector<Part> parts_;double mount_=0;bool front_=false;// front_: the payload is the front of the vehicle
    bool stage_fits(double mass,double cg,double payload_mass,double payload_cg)const;
    double n(const std::string&)const;double tail(const std::string&)const;
};
// CMA-ES (Hansen, 2016 tutorial, arXiv:1604.00772) with restarts on the unit box. Candidates are ranked by score; those outside the box are evaluated at the nearest point of the box and penalized by
// the squared distance in proportion to the score spread. All random numbers come from one seeded generator.
class CmaSearch {
public:
    // Two generations are in flight, so the search keeps 20 flights available to the workers: the next generation is drawn when the one
    // before the latest has been told. The order of ask and tell does not depend on the worker count.
    static constexpr size_t population=10,lead=2;
    CmaSearch(size_t dimension,uint64_t seed,std::vector<double> start);
    std::vector<std::vector<double>> ask(size_t count);
    void tell(const std::vector<double>& scores);// oldest untold generation; NaN (failed or incomplete case) ranks last
    size_t run()const{return run_;}
private:
    using Vector=std::vector<double>;
    size_t n_,run_=1,generation_=0,stagnation_=0;std::mt19937_64 rng_;Vector mean_,pc_,ps_,d_;std::vector<Vector> c_,b_;struct Batch{size_t run;std::vector<Vector> candidates;};std::deque<Batch> batches_;double sigma_=0,best_=0;
    double uniform();double normal();void restart(Vector);void decompose();
};
Json apply_samples(const StateSchema&,const Json& state,const Json& resolved,const Json& samples);
}
