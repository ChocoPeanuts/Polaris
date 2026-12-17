#pragma once
#include "integration.hpp"
#include "physics.hpp"
#include <atomic>
#include <future>
#include <limits>
#include <string_view>
#include <mutex>
#include <map>
#include <string>
namespace polaris {
enum Quantity {AirSpeed,MachNumber,DynamicPressure,GroundSpeed,Alpha,Acceleration,CanopyDrag,Altitude,StaticPressure,ECISpeed,QuantityCount};
struct EvaluationSample {
    // The registry time follows the ten primary scalars. Keep it inline so
    // air-only and state-only queries need no registered-vector allocation.
    std::array<double,QuantityCount+1> value;
    State registered;
    EvaluationSample(){value.fill(std::numeric_limits<double>::quiet_NaN());}
    double at(size_t index) const;
    // Stores by registry entry; call sites resolve a literal name once with POLARIS_QUANTITY.
    void put(const struct QuantityDefinition&,double);
    template<class T> void put(const struct QuantityDefinition& d,const T& values){put_values(d,values.data(),values.size());}
    void put_values(const struct QuantityDefinition&,const double*,size_t,bool magnitude=true);
    // Without the magnitude, for samples whose reader takes the components only.
    template<class T> void put_components(const struct QuantityDefinition& d,const T& values){put_values(d,values.data(),values.size(),false);}
};
enum EvaluationGroup : unsigned {Coordinates=1u<<10,Atmospheric=1u<<11,Orientation=1u<<12,MassEngine=1u<<13,Forces=1u<<14,Constraint=1u<<15,HeightReferences=1u<<16,TerrainClearance=1u<<17,
    SensorMotion=1u<<18}; // only the quantities a sensor of a flight program reads (sensor_fields), in place of the other groups
struct QuantityDefinition {
    std::string id,name,unit,frame,kind,requires,phases,undefined;
    size_t offset,width;unsigned mask;
    bool has_norm=false; // a 3-vector whose magnitude is stored right after its components
};
const std::vector<QuantityDefinition>& quantity_registry();
const QuantityDefinition& definition(std::string_view);
// The registry entry of a literal name, looked up once per call site (the registry never changes).
#define POLARIS_QUANTITY(name) ([]()->const ::polaris::QuantityDefinition&{static const ::polaris::QuantityDefinition& entry=::polaris::definition(name);return entry;}())
Data registry_data();
inline double specific_impulse(double thrust,const EngineSample& e){return e.total_rate()>1e-12?thrust/(e.total_rate()*9.80665):std::numeric_limits<double>::quiet_NaN();}
inline double stability_percent(const MassProperties& m,double cp,double length){return 100*(m.cg-cp)/length;}
enum EvaluationStatus : uint8_t {Valid=0,Undefined=1,OutOfRange=2,Failed=3,InvalidTime=4};
struct EvaluationRow {State state;EvaluationSample sample;int phase=-1;EvaluationStatus status=OutOfRange;std::string error;};
using Evaluate=std::function<EvaluationSample(double,const State&,int,unsigned)>;
struct EvaluationPhase {std::shared_ptr<Segment> segment;Evaluate evaluate;std::string scope,name;};
struct Extremum {bool valid=false;double value=0,time=0,altitude=0;int side=0;std::string phase;int phase_index=-1;};
struct SearchOptions {int subdivisions=8;double max_scan_step=.01,time_tolerance=1e-9;size_t budget=2000000;};
Extremum search_extremum(const std::function<double(double,int)>&,double,double,bool,const SearchOptions&,size_t&);
struct EvaluationContext {
    std::vector<EvaluationPhase> phases;
    SiteFrame origin; // launch point of position_ned, downrange and height_above_launch
    std::shared_ptr<HeightDatum> height_datum;
    std::function<double(double,double)> ground_height;
    mutable std::mutex height_mutex;
    std::function<bool()> cancel;
    double deployment=std::numeric_limits<double>::infinity();
    double payload_deployment=std::numeric_limits<double>::infinity();
    mutable std::atomic<size_t> evaluations{0},queries{0};
    mutable std::atomic<size_t> interpolations{0},bulk_rows{0},cache_hits{0};
    mutable std::mutex extrema_mutex;mutable std::map<std::string,std::shared_future<std::vector<Extremum>>> extrema_memo; // see registered_extrema
    std::vector<Extremum> extrema(const std::string&,const std::vector<Quantity>&,double,double,bool,bool=false,const SearchOptions& options=SearchOptions{}) const;
    Extremum extremum(const std::string&,Quantity,double,double,bool,bool=false,const SearchOptions& options=SearchOptions{}) const;
    std::vector<Extremum> registered_extrema(const std::string&,const std::vector<std::string>&,double,double,bool,bool=false,const SearchOptions& options=SearchOptions{}) const;
    std::vector<Extremum> search_registered(const std::string&,const std::vector<size_t>&,unsigned,double,double,bool,bool,const SearchOptions&) const;
    void project(EvaluationSample&,const std::string&,double,unsigned) const;
    EvaluationSample sample(const std::string&,double,int=0,unsigned=~0u) const;
    EvaluationRow evaluate(const std::string&,double,int,unsigned,int phase=-1) const;
    void evaluate_many(const std::string&,const State&,int,unsigned,const std::function<void(size_t,const EvaluationRow&)>&) const;
    Data::Object statistics() const;
};
Evaluate evaluator(std::shared_ptr<Flight>);
Evaluate evaluator(std::shared_ptr<Tipoff>);
Evaluate evaluator(std::shared_ptr<Recovery>);
Evaluate evaluator(std::shared_ptr<RigidCanopy>);
void continuous_summary(struct Core&,bool detailed_diagnostics=true);
}
