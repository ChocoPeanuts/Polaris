#pragma once
#include "physics.hpp"
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <map>
#include <stdexcept>
#include <limits>
#include <cmath>

namespace polaris {
// A right-hand side writes the derivative into its last argument (resized by the callee), so the integrator reuses
// its buffers instead of allocating a vector per evaluation.
using Rhs=std::function<void(double,const State&,State&)>;
using LimitRhs=std::function<void(double,const State&,int,State&)>;
using Post=std::function<State(double,const State&)>;
// Events on a time grid (spec 1.312). A sign-change event is found from the signs of its value at the ends of grid cells, never
// by solving for the root: its time is the end of the cell in which the sign changed, and its state the state there. A scheduled
// time is raised to the next point of the event grid. With an event grid finer than the step grid (dynamic time step), a cell in
// which an event may have occurred is resolved on the finer grid from the step's dense output.
enum class EventKind {SignChange,ScheduledTime};
struct DensePiece;
struct Event {
    std::string code;
    std::function<double(double,const State&)> value;
    int direction=0,priority=999;
    bool terminal=true;
    bool include_initial_zero=false;
    EventKind kind=EventKind::SignChange;
    double scheduled_time=0,value_tolerance=-1;
    std::string coincidence_group;
    double coincidence_tolerance=0;
    // Optional bound on |d value/dt| over one DOP853 step, used with a finer event grid only. Two samples of one sign then
    // certify the interval between them free of crossings when |v0|+|v1| > bound*(t1-t0); an interval this does not clear is
    // split at event-grid points until it is cleared, shows a sign change, or holds no event-grid point inside.
    std::function<double(const DensePiece&)> rate_bound;
    Data::Object details;
};
struct Trigger {
    std::string code;
    double time=0;
    State state;
    double value=0;
    int priority=999;
    Data::Object details;
    size_t event_index=0;
};
struct DensePiece {
    double start=0,end=0;
    bool left_endpoint=false;
    State initial;
    State coefficients; // 7 rows of the state size, row-major (DOP853 dense output; a merged RK4 cell uses rows 0-2)
    Rhs rk4;
    double valid_end=std::numeric_limits<double>::quiet_NaN();
    // What replay() needs to stand in for the computation of this step: the accepted end state, the step size as
    // taken, and the segment's derivative evaluations and rejected steps up to and including this step.
    State final;double step=0;size_t evaluations=0,rejected=0;
    // With error groups: the group that set the step error, then per group the error ratio and the local error
    // estimate in state units (2 values per group).
    size_t limiting=0;State group_errors;
    bool error_limited=false; // the error control, not the maximum step or a boundary, set this step size
    State at(double) const;
    double stop() const {return std::isfinite(valid_end)?valid_end:end;}
};
struct Segment {
    std::vector<double> times;
    std::vector<State> states;
    std::vector<Trigger> events;
    std::vector<DensePiece> pieces;
    double end_time=0;
    State end_state;
    std::string termination="end";
    size_t nfev=0;
    Data::Object event_statistics;
    struct Reset {double time;State before,after;};
    std::vector<Reset> resets;
    std::vector<double> boundaries; // the step boundaries of the request (breakpoints, declared jumps, end)
    Post post;
    State at(double,int side=0) const;
};
struct IntegrationOptions {
    double max_step=.01,output_step=0,rtol=1e-8,value_tolerance=1e-9;
    // Step grid and event grid (spec 1.312). Every step that ends a cell ends on a multiple of `grid` (default max_step); an
    // integration may take shorter steps inside a cell when the error control asks for them. Event and scheduled times are
    // points of `fine` (default grid), the minimum time step of the solver.
    double grid=0,fine=0;
    State atol;
    State relative_scale_limit; // Optional component caps for relative-error scaling.
    // Optional reference state at time t. The relative term of the error scale then uses |y_i - origin_i(t)|
    // instead of |y_i|, so the tolerance does not depend on where the coordinate origin is (an ECI position
    // carries the Earth radius; its relative tolerance would otherwise be metres wide). Components that are
    // absolute by nature (rates, quaternion) carry a zero origin.
    std::function<State(double)> scale_origin;
    // Optional group index per state component (0..G-1). The step error is then the largest group error instead
    // of one RMS over all components, so a group with few or well-resolved components cannot dilute another.
    std::vector<size_t> error_groups;
    // false: the groups are reported only (ratio and local error per group) and the step error stays the single
    // RMS over all components.
    bool group_control=true;
    std::vector<double> breakpoints;
    std::vector<Event> events;
    Post post;
    LimitRhs limit_rhs;
    std::function<bool()> cancel;
    std::function<void(double)> progress;
    // A flight program that moves surfaces runs along with the integration (spec 1.339). Once a cell is integrated, `follow`
    // runs the program over the motion just calculated, up to `until`, and returns the time from which its commands change the
    // motion: the cell is cut there and goes on with the new command. stop: the segment ends there (a command that changes the
    // model). `next_change` names the next time after t at which a surface starts or stops turning; a step ends there.
    struct Cut {double time=std::numeric_limits<double>::infinity();bool stop=false;};
    std::function<Cut(double from,double until,const std::function<State(double)>& state)> follow;
    std::function<double(double)> next_change;
    // Lower limits: the derivative and sample budgets grow with the number of grid cells of the request (64 evaluations and
    // 2 samples per cell), so a fine step over a long descent is not cut short by a fixed count.
    size_t max_evaluations=1000000,max_samples=1000000,max_event_evaluations=2000000,max_events=100000;
};
// t raised to the next multiple of grid (a time within rounding of a grid point is that point), as k*grid.
double grid_ceil(double t,double grid);
struct EventStatistics {
    size_t evaluations=0,scheduled=0,accepted_steps=0,rejected_steps=0,error_limited_steps=0;
    size_t refined_cells=0,refinement_evaluations=0;
    double min_step=std::numeric_limits<double>::infinity(),max_step=0,grid=0,fine=0;
    // Per error group: accepted steps in which its error ratio was the largest (all steps, and only the steps
    // whose size the error control set), largest error ratio, largest local error estimate.
    std::vector<size_t> group_largest,group_limiting;State group_ratio,group_local;
    Data::Array groups;
    Data::Object data() const;
};
struct NumericalError:std::runtime_error {
    std::string key;
    State values;
    Data::Object diagnostics;
    explicit NumericalError(std::string message,std::string ui="#LOC_Error_SimulationIntegration",State args={})
        :std::runtime_error(message),key(std::move(ui)),values(std::move(args)) {}
};
struct Cancelled:NumericalError {Cancelled():NumericalError("integration cancelled") {}};
struct InputNeeded:std::exception {
    std::function<void()> provide;
    explicit InputNeeded(std::function<void()> fn):provide(std::move(fn)) {}
};
void require_progress(const Segment&,double);
std::shared_ptr<Segment> integrate(Rhs,State,double,double,bool,const IntegrationOptions&);
// The same request with other events, answered from a DOP853 segment integrated earlier for the same start state,
// window and step boundaries. The stored steps replace the computation; the event search, selection, statistics
// and output sampling run as in integrate(), so states, samples, triggers, nfev and event statistics are those of
// a fresh integration (an event never changes the steps before it). Returns nullptr when the stored steps do not
// cover the request: other boundaries, RK4 steps, a reset, or no terminal event before the stored steps end.
std::shared_ptr<Segment> replay(const Segment& source,State y,double start,double end,const IntegrationOptions&);
State normalized_state(double,const State&);
int event_priority(const std::string&);
const std::map<std::string,int>& event_priorities();
}
