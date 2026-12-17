#pragma once
#include <cstdint>
namespace polaris_sil {
constexpr uint32_t board_magic=0x53494c36;
constexpr uint32_t archive_magic=0x53444131;
#pragma pack(push,1)
// operation: 0=run `count` ticks of the shared memory named by the argument, 1=files, 2=wiring text of `size` bytes, 3=connections the program used.
// A run stops after the tick that changes an output, so the caller never sends the program past its own command.
struct BoardInput {uint32_t marker=board_magic;uint8_t operation=0;uint16_t groups=0;uint32_t count=0,size=0;};
struct BoardFrame {uint64_t time_us=0;uint8_t lifted=0,separated=0;};
// In the shared memory, per tick: one BoardFrame, then one Motion per sensor delay: motion at (tick - delay). SI units; angular velocity [rad/s], temperature [deg C], velocity NED.
struct Motion {double acceleration[3]={},angular_velocity[3]={},pressure_pa=0,temperature_c=0,llh[3]={},velocity_ned[3]={};};
// servo: for each output row that moves a surface, in order, the angle [deg] its servo has been told to take (NaN before the first pulse).
constexpr int surface_count=10;
struct BoardOutput {uint32_t marker=board_magic,consumed=0,channels=0,log_size=0;double servo[surface_count]={};};
// Serial text of one port in one tick, followed by `size` bytes.
struct LogEntry {uint8_t port=0;uint32_t size=0;};
struct Archive {uint32_t marker=archive_magic,count=0;};
struct FileEntry {uint32_t name_size=0;uint64_t size=0;};
#pragma pack(pop)
}
