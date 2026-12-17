#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
namespace polaris_sil {
constexpr uint32_t board_magic=0x53494c37;
constexpr uint32_t archive_magic=0x53444131;
#pragma pack(push,1)
// The program starts with the name of a shared memory and reads the wiring from its input. Every later request and response is
// in the link at the start of that memory; texts longer than the link holds and the files go through its output.
// operation: 0=run `count` ticks from the tick `first` of the shared memory, 1=files, 2=wiring text of `size` bytes, 3=connections the program used, 4=end.
// A run stops after the tick that changes an output, so the caller never sends the program past its own command.
struct BoardInput {uint32_t marker=board_magic;uint8_t operation=0;uint16_t groups=0;uint32_t count=0,first=0,size=0;};
struct BoardFrame {uint64_t time_us=0;uint8_t lifted=0,separated=0;};
// After the link, per tick: one BoardFrame, then one Motion per sensor delay: motion at (tick - delay). SI units; angular velocity [rad/s], temperature [deg C], velocity NED.
struct Motion {double acceleration[3]={},angular_velocity[3]={},pressure_pa=0,temperature_c=0,llh[3]={},velocity_ned[3]={};};
// servo: for each output row that moves a surface, in order, the angle [deg] its servo has been told to take (NaN before the first pulse).
constexpr int surface_count=10;
struct BoardOutput {uint32_t marker=board_magic,consumed=0,channels=0,log_size=0;double servo[surface_count]={};};
// Serial text of one port in one tick, followed by `size` bytes.
struct LogEntry {uint8_t port=0;uint32_t size=0;};
struct Archive {uint32_t marker=archive_magic,count=0;};
struct FileEntry {uint32_t name_size=0;uint64_t size=0;};
#pragma pack(pop)
// Both sides count up one number per message. The reader looks for the next number for a moment, then sleeps on its event.
struct Signal {std::atomic<uint32_t> number{0},sleeping{0};};
struct Link {Signal request;char apart[120];Signal response;char apart_too[120];BoardInput input;BoardOutput output;char log[16384];};// Each number has a cache line of its own.
// A short run answers before a sleeping reader would wake; behind a long one looking only takes time from the other flights.
inline int looking_turns(uint32_t ticks){return ticks<=32?2000:50;}
constexpr uint32_t frames_offset=(sizeof(Link)+63)/64*64;
// `wake`: sets the event of the reader. `sleep`: waits for it, false to give up. `pause`: one turn of looking.
template<class Wake>void publish(Signal& signal,Wake wake){signal.number.fetch_add(1);if(signal.sleeping.load())wake();}
template<class Pause,class Sleep>bool receive(Signal& signal,uint32_t& seen,int turns,Pause pause,Sleep sleep){
    for(int i=0;i<turns;++i){if(signal.number.load(std::memory_order_acquire)!=seen){++seen;return true;}pause();}
    signal.sleeping.store(1);bool more=true;while(signal.number.load()==seen&&(more=sleep())){}signal.sleeping.store(0);
    if(signal.number.load()==seen)return false;++seen;return true;
}
}
