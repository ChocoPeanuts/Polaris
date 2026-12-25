#pragma once
#include "Output/io.hpp"
#include <array>
#include <map>
#include <memory>
#include <optional>
#include <set>
namespace polaris::app {
// SIL programs and their wiring (state fields sil.codes, sil.active, sil.boards, sil.sensors and sil.libraries).
// Events an output row can drive, then the surfaces it can move: the axes of the gimbals and any control fin. A fin is written
// "fin/<id of the set>/<number>" or "payload_fin/<id of the set>/<number>", so that it stays the same when the set is renamed.
enum SilTarget {SilMain,SilSecond,SilSeparation,SilIgnition,SilPayloadParachute,SilTvcX,SilTvcY,SilPayloadTvcX,SilPayloadTvcY,SilTargetCount,SilFin=SilTargetCount,SilEventCount=SilTvcX};
inline bool sil_surface(int target){return target>=SilEventCount;}// A servo that moves a control fin or the gimbal, not an event.
struct SilSurface {bool payload=false;std::string set;int index=0;};// set: empty for the gimbal; index: from 0
std::optional<SilSurface> sil_surface(const std::string& id);// null for events and unknown targets
std::string sil_fin_target(bool payload,const std::string& set,int number);
const std::vector<std::string>& sil_target_ids();// Without the fins.
int sil_target(const std::string& id);// SilFin for every fin, -1: unknown
bool sil_servo(const Json& output);// How an output row of a sketch is watched: servo angle or pin level.
std::shared_ptr<const Json> sil_codes(const Json& state);// Array of programs.
std::shared_ptr<const Json> sil_boards(const Json& state);
std::shared_ptr<const Json> sil_sensors(const Json& state);
// Libraries, the Arduino functions included: {id, name, files: [{name, text}]}. The state holds only those added or changed
// by the user, and {id, removed} for the removed ones of Polaris.
std::shared_ptr<const Json> sil_libraries(const Json& state);
const Json& sil_polaris_libraries();
Json sil_all_libraries(const Json& own);
Json sil_own_libraries(const Json& all);// What the state holds of them.
std::string sil_library_folder(const std::string& name);// Its folder in the build and in compiler messages.
// Libraries that cannot be used, by id: two of the same name, or two with the same header where the programs or other
// libraries include it or it carries the name of a library. value: that name; other: the other library.
struct SilConflict {std::string value,other;};
std::map<std::string,SilConflict> sil_library_conflicts(const Json& libraries,const Json& programs);
// Removes from saved SIL data what cannot be shown or run: a program, preset or library with missing or wrong parts, or a list that is none.
bool sil_drop_broken(Json& state);// Whether something was removed.
const Json* sil_find(const Json& items,const std::string& id);
std::vector<std::string> sil_active(const Json& state);// Ids of the enabled programs, in program order.
// Which events the enabled programs drive. `any` selects SIL for the calculation.
struct SilUse {bool any=false,targets[SilTargetCount]={};std::set<std::string> fins;bool drives(bool payload,const std::string& set,int number)const{return !fins.empty()&&fins.count(sil_fin_target(payload,set,number));}};
SilUse sil_use(const Json& state);
// Programs without their source text: enough for settings, reports and per-case state copies.
std::string sil_without_sources(const Json& state);
double sil_unit_scale(const std::string& unit);// SI units per unit.
bool sil_gives(const Json& sensor,const char* quantity);// The sensor has this output: "position" or "velocity" (GPS), "pressure", ...
const Json* sil_range(const Json& sensor,const std::string& quantity);// The measuring range ("accel" or "gyro") this output follows, or null.
bool sil_signal(const Json& part);// A flight or separation pin, not a sensor.
bool sil_card(const Json& part);// An SD card: like the pins, a part without a preset.
bool sil_oriented(const Json& part,const Json& sensors);// Measures acceleration or angular velocity.
// How a part is mounted: part["nose"] is its axis towards the nose, part["angle"] [deg] the direction of the axis `side`,
// from the body X axis clockwise as seen from behind. `axes`/`signs`: the side axis, the axis 90 deg after it and the nose axis.
struct SilNose {const char *id,*side;int axes[3];double signs[3];};
const std::vector<SilNose>& sil_noses();
const SilNose& sil_nose(const Json& part);
std::array<double,9> sil_mount(const Json& part);// Rows: the axes of the part in body axes.
// Pins a part occupies: {role, default bus role}. Empty for an unknown part.
struct SilPin {std::string role,label;};
std::vector<SilPin> sil_part_pins(const Json& part,const Json& sensors);
int sil_default_pin(const Json& board,const std::string& role,const std::set<int>& used={});// First pin outside `used` whose functions name this role, or -1.
bool sil_board_has(const Json& board,int pin);
// Entries that cannot run as they are: {code, name, key, list, index, value}. list is "parts", "outputs" or "".
Json sil_problems(const Json& state);
}
