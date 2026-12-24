#pragma once
#include "physics.hpp"
#include "integration.hpp"
#include "evaluation.hpp"
#include <set>
#include <limits>

namespace polaris {
struct Surface {
    std::shared_ptr<HeightDatum> height_datum;
    double altitude=0;
    bool gsi=false;
    std::function<State(const std::string&,int,int,int)> load_tile;
    std::map<std::string,State> tiles;
    std::set<std::string> sources_used;
    double height(double,double);
    double resolved_height(double,double);
    // Largest slope of the tile surface within radius_m of a point, from the grid nodes its bilinear patches use.
    // Negative when no bound can be given: the neighbourhood mixes data sources or has holes (a step in height
    // is possible there), or it is too wide to read.
    double slope_bound(double latitude,double longitude,double radius_m);
    size_t slope_measured=0,slope_assumed=0;double slope_largest=0;
};
struct RunConfig {
    using SensorQuery=std::function<EvaluationRow(double)>;
    struct Controller {
        virtual ~Controller()=default;
        // Motion of the vehicle -> motion at the CG of the payload it carries, for the programs on the payload.
        std::function<EvaluationRow(EvaluationRow,double)> payload_view;
        virtual void start(const SensorQuery&,double liftoff,double launch_clear)=0;
        virtual double advance(const SensorQuery&,double until,int output)=0;
        // Negative output selects a bit mask of logical outputs; positive selects one.
        virtual double pending(int)const {return std::numeric_limits<double>::infinity();}
        // Eligibility only; a counterfactual branch must not report an applied separation.
        virtual void separation_expected(double){}
        // The program moves surfaces of the body: it has to run along with the integration.
        virtual bool moves_surfaces()const {return false;}
        // Runs to `until` and records the surface commands, stopping after the first tick that moves a surface or gives a command
        // of `mask` (bits as in advance). Returns the time of that tick, or infinity.
        virtual double follow(const SensorQuery&,double,unsigned){return std::numeric_limits<double>::infinity();}
        virtual void finish()=0;
        virtual void applied(int output,double time)=0;
        virtual Data::Object result()const=0;
    };
    std::shared_ptr<Controller> controller,payload_controller;
    std::shared_ptr<Launcher> launcher;
    std::shared_ptr<Flight> flight,detached_flight;
    std::shared_ptr<Tipoff> tipoff_launcher;
    std::shared_ptr<Flight> payload_flight;
    bool payload_ignition_sil=false;
    double payload_ignition_delay_s=0;
    Vec3 payload_separation_velocity_m_s{}; // of the payload relative to the first stage, BODY axes
    double payload_parachute_timing_offset_s=0;
    std::shared_ptr<Surface> surface;
    double azimuth_deg=0,elevation_deg=90,roll_deg=0;
    bool tipoff_enabled=false,forced_end_enabled=true;
    // true: a DOP853 step is accepted on the largest state-group error; false: on one RMS over all components
    // (the groups are still reported in the step diagnostics).
    bool group_error_control=false;
    // Time grid (specs 1.312, 1.333). Flight steps end on multiples of time_step_s (the maximum step). Scheduled times (timers,
    // burnout, commands) are raised to multiples of min_time_step_s, a step in which an event may have occurred is resolved on that
    // finer grid, and the launcher is solved at it. With both steps equal, an event is the end of the step in which its sign changed.
    double time_step_s=.01,min_time_step_s=1e-5,output_step_s=.01,relative_tolerance=1e-8,
           position_absolute_tolerance_m=1e-4,velocity_absolute_tolerance_m_s=1e-6,
           angular_rate_absolute_tolerance_rad_s=1e-9,quaternion_absolute_tolerance=1e-11,
           tipoff_position_absolute_tolerance_m=1e-5,tipoff_velocity_absolute_tolerance_m_s=1e-7,
           end_time_s=300,hard_landing_speed_m_s=15;
    // *_timer_after_ignition_s count from ignition (t=0); earlier than launch clear applies at launch clear.
    double parachute_cds_m2=0,parachute_inflation_time_s=0,parachute_timer_after_ignition_s=0,
           parachute_deployment_timing_offset_s=0;
    std::string parachute_deployment_mode="off";
    RecoverySettings recovery;
    bool second_parachute_enabled=false;
    double second_parachute_cds_m2=0,second_parachute_timer_after_first_s=0,second_parachute_inflation_time_s=0,
           second_parachute_open_altitude_m=0,second_parachute_deployment_timing_offset_s=0;
    std::string second_parachute_mode="timer";
    std::string payload_separation_mode="apogee",payload_parachute_mode="off";
    bool payload_parachute_enabled=false;
    double payload_separation_timer_after_ignition_s=0,payload_parachute_cds_m2=0,
           payload_parachute_inflation_time_s=0,payload_parachute_timer_after_separation_s=0,
           payload_parachute_open_altitude_m=0;
    // The payload parachute takes the same model and second canopy as the vehicle.
    RecoverySettings payload_recovery;
    bool payload_second_parachute_enabled=false;
    double payload_second_parachute_cds_m2=0,payload_second_parachute_timer_after_first_s=0,payload_second_parachute_inflation_time_s=0,
           payload_second_parachute_open_altitude_m=0,payload_second_parachute_deployment_timing_offset_s=0;
    std::string payload_second_parachute_mode="timer";
    std::function<bool()> cancel;
    std::function<void(double)> progress;
    std::function<void(const std::string&,double)> status;
};
// body: "vehicle", "payload" or "run"; branch: the trajectory the event belongs to
// ("launcher", "ascent", "hard", "soft", "payload_hard", "payload_soft"; empty for run-level events).
struct FlightEvent {std::string code;double time;std::string source;Data::Object details;std::string body,branch;};
struct Core {
    std::shared_ptr<EvaluationContext> evaluation=std::make_shared<EvaluationContext>();
    std::string status="RUNNING",termination;
    std::vector<FlightEvent> events;
    std::vector<std::shared_ptr<Segment>> launcher,flight,hard,soft,payload_hard,payload_soft;
    Data::Object diagnostics;
    Data::Object summary;
    std::shared_ptr<struct Logs> logs;
    double separation=std::numeric_limits<double>::infinity(),deployment=std::numeric_limits<double>::infinity(),second_deployment=std::numeric_limits<double>::infinity();
    // Hard is a counterfactual no-canopy branch. Its mass transition must not
    // overwrite the parent state of the public payload from the Soft branch.
    double hard_separation=std::numeric_limits<double>::infinity();
    State deployment_state;
};
State rail_to_flight(double,const State&,const RunConfig&,int side=0);
std::shared_ptr<Parachute> body_parachute(const RunConfig&,double,double,double);
std::shared_ptr<Recovery> body_recovery(const RunConfig&,double,double,double);
std::shared_ptr<RigidCanopy> body_rigid_canopy(const RunConfig&,double,double,double);
std::shared_ptr<Core> run_flight(const RunConfig&);
struct Column {State values;size_t width=1;bool matrix=false;};
struct Logs {std::map<std::string,Column> columns;Data::Object metadata;};
Logs build_logs(Core&,const RunConfig&);
Data::Object summarize(Core&,const RunConfig&);
}
