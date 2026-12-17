// Runs one Arduino program against the wiring sent by Polaris: board clock, pins, buses, sensors and files.
#include "protocol.hpp"
#include "polaris_sil.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>
#include <fcntl.h>
#include <io.h>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef INPUT

// The program. Sketches without a second core leave setup1 and loop1 out.
void setup();
void loop();
void setup1();
void loop1();
void polaris_no_setup1(){}
void polaris_no_loop1(){}

namespace polaris_board {
const Sample& sample(int part);
namespace {
constexpr uint64_t tick_us=1000;
constexpr int OUTPUT=1,INPUT_PULLUP=2,FALLING=2,RISING=3,CHANGE=4;// As in Arduino.h.
constexpr double pi=3.14159265358979323846;
enum class Kind {I2c,Spi,Uart,Sd,Flight,Separation};
struct Value {int quantity,reg,bytes;bool is_signed,big;double scale;};
struct Range {int quantity,reg,bit,bits;std::map<int,double> steps;};// The measuring range chosen in some bits of a register gives the value of one count.
struct Part {
    Kind kind=Kind::I2c;int bus=0,pins[4]={-1,-1,-1,-1},address=0,group=0;double rate=0;bool bme=false,contact=false;
    std::vector<Value> values;std::map<int,int> identity,memory;bool given[8]={};double noise[8]={},position_noise=0,velocity_noise=0;
    std::mt19937_64 random;uint64_t sampled=~0ull;Sample sample;std::vector<Range> ranges;
    double mount[9]={1,0,0,0,1,0,0,0,1};// Rows: the axes of the part in body axes.
    uint64_t failure=~0ull;bool frozen=false,stuck=false;// From `failure` on the part gives no answer, or (frozen) always its last value.
    // UART receiver: queued NMEA bytes, next epoch and the bytes of a configuration message being received.
    std::deque<char> queue;double budget=0;uint64_t epoch=0;std::vector<uint8_t> command;
    bool position=false,speed=false;int every[6]={1,1,1,1,1,1};uint64_t sentences=0;
    // SPI transfer in progress.
    int reg=-1;bool reading=false;
};
struct Pin {int mode=0,level=0;bool written=false;void(*handler)()=nullptr;int edge=0;bool servo=false,started=false;double angle=0,rest_angle=0;
    // Pulses: wanted (last write), loaded (the pulse being sent) and signal (the last complete pulse) as servo angles.
    bool pulsing=false;double wanted=0,width=1500,loaded=0,signal=NAN;uint64_t next_pulse=0,pulse_end=~0ull;};
constexpr uint64_t servo_period_us=20000;
struct Output {bool servo,surface;int pin;double target;};// target: the angle to reach, or the level.
struct Port {std::deque<uint8_t> received;size_t capacity=32;bool open=false,used=false;int tx=-1,rx=-1;unsigned long baud=0;};
struct Core {void* fiber=nullptr;uint64_t clock=0;bool idle=false;};

std::vector<Part> parts;std::vector<Output> outputs;std::map<int,Pin> pins;std::map<int,Port> ports;std::map<std::string,std::vector<int>> defaults;
std::set<std::string> attempts;std::vector<polaris_sil::Motion> motions;
bool pulse_at_end=false;// The servo library of the board reads the angle at the start of a period and sends the pulse at its end.
uint64_t seed=0,now=0,end=tick_us,epoch=0;double geoid=0;bool lifted=false,separated=false;
Core cores[2];Core* active=nullptr;void* host=nullptr;std::exception_ptr failure;
std::string log_bytes;size_t log_entry=0;int log_port=-1;

bool silent(const Part& p){return now>=p.failure&&!p.frozen;}
void log_text(int port,const uint8_t* data,size_t size){
    if(!size)return;if(log_bytes.size()+size>8*1024*1024)throw std::runtime_error("SIL serial output is too large");
    if(log_port==port){polaris_sil::LogEntry entry;std::memcpy(&entry,log_bytes.data()+log_entry,sizeof(entry));entry.size+=uint32_t(size);std::memcpy(log_bytes.data()+log_entry,&entry,sizeof(entry));log_bytes.append(reinterpret_cast<const char*>(data),size);return;}
    polaris_sil::LogEntry entry;entry.port=uint8_t(port);entry.size=uint32_t(size);log_port=port;log_entry=log_bytes.size();
    log_bytes.append(reinterpret_cast<const char*>(&entry),sizeof(entry));log_bytes.append(reinterpret_cast<const char*>(data),size);
}
int wired(int pin,int index,const char* bus){if(pin>=0)return pin;auto found=defaults.find(bus);return found==defaults.end()||size_t(index)>=found->second.size()?-1:found->second[size_t(index)];}
void attempt(const std::string& text){if(attempts.size()<256)attempts.insert(text);}
int input_level(int pin,const Pin& state){
    for(auto& p:parts)if((p.kind==Kind::Flight||p.kind==Kind::Separation)&&p.pins[0]==pin){bool on=p.kind==Kind::Flight?lifted:separated;return on?p.address:!p.address;}
    return state.mode==OUTPUT?state.level:state.mode==INPUT_PULLUP?1:0;
}
double quantity(const Sample& s,int id){return id<3?s.acceleration[id]:id<6?s.angular_velocity[id-3]:id==6?s.pressure_pa:s.temperature_c;}
bool defined(const Part& p,int reg){
    if(p.identity.count(reg)||p.memory.count(reg))return true;if(p.bme&&((reg>=0x88&&reg<=0xA1)||(reg>=0xE1&&reg<=0xE7)||(reg>=0xF7&&reg<=0xFE)))return true;
    for(const auto& v:p.values)if(reg>=v.reg&&reg<v.reg+v.bytes)return true;return false;
}
// BME280 raw data for calibration constants that make the data sheet formulas linear: T2 and P1 only.
int bme_register(int part,int reg){
    constexpr int t1=27504,t2=26435,p1=36477;
    switch(reg){case 0x88:return t1&255;case 0x89:return t1>>8;case 0x8A:return t2&255;case 0x8B:return t2>>8;case 0x8E:return p1&255;case 0x8F:return p1>>8;default:break;}
    if(reg<0xF7)return 0;const auto& s=sample(part);
    auto raw=[](double v){return int(std::lround(std::clamp(v,0.,1048575.)));};
    const auto& given=parts[size_t(part)].given;constexpr int skipped=0x80000;// The chip gives this for a value that is not measured.
    int pressure=!given[6]?skipped:raw(1048576-s.pressure_pa*p1/6250),temperature=!given[7]?skipped:raw((s.temperature_c*5120/t2+t1/1024.)*16384);
    switch(reg){case 0xF7:return pressure>>12;case 0xF8:return pressure>>4&255;case 0xF9:return (pressure&15)<<4;case 0xFA:return temperature>>12;case 0xFB:return temperature>>4&255;case 0xFC:return (temperature&15)<<4;case 0xFD:return 0x80;default:return 0;}
}
double range(const Part& p,int id){// A setting that is not listed counts as the next lower one.
    for(const auto& r:p.ranges)if(id>=r.quantity&&id<r.quantity+3){
        auto fixed=p.identity.find(r.reg),written=p.memory.find(r.reg);const int setting=(fixed!=p.identity.end()?fixed->second:written!=p.memory.end()?written->second:0)>>r.bit&((1<<r.bits)-1);
        auto step=r.steps.upper_bound(setting);if(step!=r.steps.begin())--step;return step->second;}
    return 1;
}
int read_register(int index,int reg){
    auto& p=parts[size_t(index)];if(!defined(p,reg)&&defined(p,reg^0x80))reg^=0x80;
    if(auto found=p.identity.find(reg);found!=p.identity.end())return found->second;
    if(p.bme&&reg>=0x88&&!p.memory.count(reg))return bme_register(index,reg);
    for(const auto& v:p.values)if(reg>=v.reg&&reg<v.reg+v.bytes){
        double limit=std::ldexp(1.,v.bytes*8-(v.is_signed?1:0)),number=std::round(quantity(sample(index),v.quantity)/(v.scale*range(p,v.quantity)));
        auto raw=uint64_t(int64_t(std::clamp(number,v.is_signed?-limit:0.,limit-1)));int byte=reg-v.reg;if(v.big)byte=v.bytes-1-byte;return int(raw>>(8*byte)&255);}
    auto found=p.memory.find(reg);return found==p.memory.end()?0:found->second;
}
void write_register(Part& p,int reg,int value){if(!p.identity.count(reg))p.memory[reg]=value;}
std::string sentence(const std::string& body){unsigned sum=0;for(unsigned char c:body)sum^=c;char tail[8];std::snprintf(tail,sizeof(tail),"*%02X\r\n",sum);return "$"+body+tail;}
// The sentences of one epoch, in the order of the receiver: GGA, GLL, GSA, GSV, RMC, VTG.
void receiver_epoch(int index){
    auto& p=parts[size_t(index)];if(!p.position&&!p.speed)return;const auto& s=sample(index);double speed=std::hypot(s.velocity_ned[0],s.velocity_ned[1]);
    // Typical receiver export limits (COCOM): no solution above either bound.
    const bool fix=std::hypot(speed,s.velocity_ned[2])<515&&s.llh[2]<18000;
    uint64_t milliseconds=epoch*1000+now/1000;time_t seconds=time_t(milliseconds/1000);tm utc{};gmtime_s(&utc,&seconds);
    char time[16],date[16];std::snprintf(time,sizeof(time),"%02d%02d%02d.%03d",utc.tm_hour,utc.tm_min,utc.tm_sec,int(milliseconds%1000));std::snprintf(date,sizeof(date),"%02d%02d%02d",utc.tm_mday,utc.tm_mon+1,utc.tm_year%100);
    auto angle=[](double value,int digits){char text[24];double x=std::abs(value);int whole=int(x);double minutes=(x-whole)*60;if(minutes>=59.999995){minutes=0;++whole;}std::snprintf(text,sizeof(text),"%0*d%08.5f",digits,whole,minutes);return std::string(text);};
    const std::string clock=time,place=fix&&p.position?angle(s.llh[0],2)+(s.llh[0]<0?",S,":",N,")+angle(s.llh[1],3)+(s.llh[1]<0?",W":",E"):",,,";double course=std::atan2(s.velocity_ned[1],s.velocity_ned[0])*180/pi;if(course<0)course+=360;
    char height[48]=",M,,M",motion[32]=",",track[64]=",T,,M,,N,,K";if(fix&&p.position)std::snprintf(height,sizeof(height),"%.1f,M,%.1f,M",s.llh[2]-geoid,geoid);
    if(fix&&p.speed){std::snprintf(motion,sizeof(motion),"%.2f,%.2f",speed/.514444444444,course);std::snprintf(track,sizeof(track),"%.2f,T,,M,%.2f,N,%.2f,K",course,speed/.514444444444,speed*3.6);}
    const std::string mode=fix?"A":"N";std::string text;auto due=[&](int kind){return p.every[kind]&&p.sentences%uint64_t(p.every[kind])==0;};
    if(due(0))text+=sentence("GNGGA,"+clock+","+place+(fix?",1,12,0.80,":",0,00,99.99,")+height+",,");
    if(due(1))text+=sentence("GNGLL,"+place+","+clock+(fix?",A,":",V,")+mode);
    if(due(2))text+=sentence(fix?"GNGSA,A,3,01,03,06,09,11,14,17,19,22,24,28,30,1.30,0.80,1.02":"GNGSA,A,1,,,,,,,,,,,,,99.99,99.99,99.99");
    if(due(3)){if(fix)for(const char* row:{"GPGSV,3,1,12,01,65,045,42,03,52,120,41,06,48,210,41,09,40,300,40","GPGSV,3,2,12,11,36,015,40,14,33,075,39,17,30,150,38,19,27,195,38","GPGSV,3,3,12,22,24,240,37,24,21,285,36,28,18,330,35,30,15,100,34"})text+=sentence(row);else text+=sentence("GPGSV,1,1,00");}
    if(due(4))text+=sentence("GNRMC,"+clock+(fix?",A,":",V,")+place+","+motion+","+date+",,,"+mode);
    if(due(5))text+=sentence("GNVTG,"+std::string(track)+","+mode);
    ++p.sentences;if(p.queue.size()<4096)p.queue.insert(p.queue.end(),text.begin(),text.end());
}
// MediaTek messages: 220 interval, 251 baud, 314 sentences. Each gets the answer 001, which 251 has no time for.
void receiver_message(Part& p,const std::string& text){
    const auto star=text.rfind('*');if(star==std::string::npos||text.compare(0,4,"PMTK")!=0)return;const auto body=text.substr(0,star);if(sentence(body)!="$"+text+"\r\n")return;
    std::vector<int> values;std::istringstream in(body.substr(4));for(std::string item;std::getline(in,item,',');)values.push_back(std::atoi(item.c_str()));if(values.empty())return;const int command=values[0],value=values.size()>1?values[1]:-1;int result=3;
    if(command==220){if(value>=100&&value<=10000)p.rate=1000./value;else result=2;}
    else if(command==251){for(int baud:{4800,9600,14400,19200,38400,57600,115200})if(value==baud)p.address=value;if(value==0)p.address=9600;return;}
    else if(command==314){constexpr int kinds[]={1,4,5,0,2,3};// GLL, RMC, VTG, GGA, GSA, GSV.
        if(value<0)std::fill_n(p.every,6,1);else for(size_t i=0;i<6;++i)p.every[kinds[i]]=i+1<values.size()?std::clamp(values[i+1],0,5):0;}
    else result=1;
    auto answer=sentence("PMTK001,"+std::to_string(command)+","+std::to_string(result));p.queue.insert(p.queue.end(),answer.begin(),answer.end());
}
// The receiver takes PMTK text lines and u-blox messages: CFG-PRT (baud) and CFG-RATE (interval).
void receiver_command(Part& p,const uint8_t* data,size_t size){
    for(size_t i=0;i<size;++i){auto& c=p.command;const auto byte=data[i];
        if(c.empty()||c[0]=='$'){// Between messages, or in a text line.
            if(byte=='$'||(c.empty()&&byte==0xB5))c.assign(1,byte);else if(c.empty())continue;else if(byte=='\n'||byte=='\r'||c.size()>256){receiver_message(p,std::string(c.begin()+1,c.end()));c.clear();}else c.push_back(byte);
            continue;}
        c.push_back(byte);if((c.size()==2&&c[1]!=0x62)||c.size()>256){c.clear();continue;}
        if(c.size()<6)continue;size_t length=size_t(c[4]|c[5]<<8);if(c.size()<length+8)continue;
        if(c[2]==6&&c[3]==0&&length>=12)p.address=int(uint32_t(c[14])|uint32_t(c[15])<<8|uint32_t(c[16])<<16|uint32_t(c[17])<<24);
        else if(c[2]==6&&c[3]==8&&length>=2){int interval=c[6]|c[7]<<8;if(interval)p.rate=1000./interval;}
        c.clear();}
}
bool connected(const Port& port,int id,const Part& p){return port.open&&p.kind==Kind::Uart&&port.rx==p.pins[1]&&(id==p.bus||id>=10);}
void receivers(){
    for(size_t i=0;i<parts.size();++i){auto& p=parts[i];if(p.kind!=Kind::Uart||silent(p))continue;
        if(now>=p.epoch){receiver_epoch(int(i));p.epoch=now+uint64_t(1e6/p.rate);}
        p.budget=std::min(p.budget+p.address/10./1000.,4096.);
        while(p.budget>=1&&!p.queue.empty()){p.budget-=1;uint8_t c=uint8_t(p.queue.front());p.queue.pop_front();
            for(auto& [id,port]:ports)if(connected(port,id,p)){p.contact=true;if(port.received.size()<port.capacity)port.received.push_back(port.baud==unsigned(p.address)?c:uint8_t(c*37|0x80));}}
        if(p.queue.empty())p.budget=std::min(p.budget,1.);}
}
// A servo row acts when the angle reaches the entered one, coming from the angle the servo has after setup() (or its first
// angle, when it is attached later); a digital row acts at the entered level. Tests of the output in setup() do not count.
int starting=2;// Cores still in setup().
uint32_t output_levels(){
    uint32_t bits=0;if(starting&&!lifted)return bits;
    for(size_t i=0;i<outputs.size();++i){
        const auto& o=outputs[i];if(o.surface)continue;auto found=pins.find(o.pin);if(found==pins.end())continue;const auto& p=found->second;
        if(o.servo?p.started&&(std::abs(p.angle-o.target)<.75||(p.rest_angle<o.target?p.angle>=o.target:p.angle<=o.target)):!p.servo&&(p.written||p.mode==OUTPUT)&&p.level==int(o.target))bits|=1u<<i;
    }return bits;
}
void servo_pulses(){
    for(auto& [pin,p]:pins){if(now>=p.pulse_end){p.signal=p.loaded;p.pulse_end=~0ull;}
        if(p.pulsing&&now>=p.next_pulse){p.loaded=p.wanted;p.pulse_end=p.next_pulse+(pulse_at_end?servo_period_us:uint64_t(p.width));p.next_pulse+=servo_period_us;}}
}
// Writes the angle of each surface; true: one has changed.
bool surface_angles(double* angles){
    bool changed=false;int at=0;for(const auto& o:outputs)if(o.surface&&at<polaris_sil::surface_count){auto found=pins.find(o.pin);const double value=found==pins.end()?NAN:found->second.signal;if(!std::isnan(value)&&!(angles[at]==value)){angles[at]=value;changed=true;}++at;}return changed;
}
std::string acting;// Rows that already act when setup() ends, for the wiring check.
void setup_done(){
    if(--starting)return;for(auto& [pin,state]:pins)state.rest_angle=state.angle;
    const auto bits=output_levels();for(size_t i=0;i<outputs.size();++i)if(bits>>i&1)acting+="acting "+std::to_string(i)+"\n";
}
void CALLBACK run_first(void*){try{setup();setup_done();for(;;){loop();active->clock=std::max(active->clock,end);advance(0);}}catch(...){failure=std::current_exception();}for(;;)SwitchToFiber(host);}
void CALLBACK run_second(void*){try{setup1();setup_done();active->idle=loop1==polaris_no_loop1;for(;;){loop1();active->clock=std::max(active->clock,end);advance(0);}}catch(...){failure=std::current_exception();}for(;;)SwitchToFiber(host);}
void tick(const polaris_sil::BoardFrame& frame){
    now=frame.time_us;end=now+tick_us;bool changed=lifted!=bool(frame.lifted)||separated!=bool(frame.separated);std::map<int,int> before;
    if(changed)for(auto& [pin,state]:pins)if(state.handler)before[pin]=input_level(pin,state);lifted=frame.lifted;separated=frame.separated;
    for(auto& [pin,level]:before){auto& state=pins[pin];int after=input_level(pin,state);if(after!=level&&(state.edge==CHANGE||state.edge==(after?RISING:FALLING)))state.handler();}
    for(size_t i=0;i<parts.size();++i)if(auto& p=parts[i];p.frozen&&now>=p.failure&&!p.stuck){if(p.kind!=Kind::Sd)sample(int(i));p.stuck=true;}
    for(size_t i=0;i<parts.size();++i)if(parts[i].rate>0&&parts[i].kind!=Kind::Uart)sample(int(i));
    servo_pulses();receivers();if(tick_sensors)tick_sensors();
    for(auto& core:cores)if(!core.idle){core.clock=std::max(core.clock,now);if(core.clock>=end)continue;active=&core;SwitchToFiber(core.fiber);active=nullptr;if(failure)std::rethrow_exception(failure);}
}
void configure(const std::string& text){
    std::istringstream lines(text);std::string line;
    while(std::getline(lines,line)){std::istringstream in(line);in.imbue(std::locale::classic());std::string word;in>>word;
        if(word=="seed")in>>seed;else if(word=="epoch")in>>epoch;else if(word=="geoid")in>>geoid;
        else if(word=="default"){std::string bus;in>>bus;int pin;while(in>>pin)defaults[bus].push_back(pin);}
        else if(word=="part"){Part p;std::string kind;in>>kind>>p.bus;for(int& pin:p.pins)in>>pin;in>>p.address>>p.group>>p.rate>>p.position_noise>>p.velocity_noise;
            p.kind=kind=="i2c"?Kind::I2c:kind=="spi"?Kind::Spi:kind=="uart"?Kind::Uart:kind=="sd"?Kind::Sd:kind=="flight"?Kind::Flight:Kind::Separation;p.random.seed(seed+(parts.size()+1)*0x9e3779b97f4a7c15ULL);parts.push_back(std::move(p));}
        else if(word=="value"){Value v{};int is_signed=0,big=0;double noise=0;in>>v.quantity>>v.reg>>v.bytes>>is_signed>>big>>v.scale>>noise;v.is_signed=is_signed!=0;v.big=big!=0;auto& p=parts.at(parts.size()-1);p.given[v.quantity]=true;p.noise[v.quantity]=noise;if(v.reg>=0)p.values.push_back(v);}
        else if(word=="identity"){int reg=0,value=0;in>>reg>>value;parts.at(parts.size()-1).identity[reg]=value;}
        else if(word=="mount"){for(double& v:parts.at(parts.size()-1).mount)in>>v;}
        else if(word=="failure"){auto& p=parts.at(parts.size()-1);std::string kind;in>>p.failure>>kind;p.frozen=kind=="frozen";}
        else if(word=="range"){Range r{};size_t count=0;in>>r.quantity>>r.reg>>r.bit>>r.bits>>count;for(int code=0;count--&&in>>code;)in>>r.steps[code];parts.at(parts.size()-1).ranges.push_back(r);}
        else if(word=="receiver"){auto& p=parts.at(parts.size()-1);in>>p.position>>p.speed;}
        else if(word=="bme280")parts.at(parts.size()-1).bme=true;
        else if(word=="pulse_at_end")pulse_at_end=true;
        else if(word=="output"){std::string kind;Output o{};in>>kind>>o.pin>>o.target;o.surface=kind=="surface";o.servo=o.surface||kind=="servo";outputs.push_back(o);}
        if(in.fail()&&word!="default")throw std::runtime_error("Invalid SIL wiring: "+line);}
}
std::string connections(){
    std::ostringstream out;for(size_t i=0;i<parts.size();++i)if(parts[i].contact)out<<"contact "<<i<<"\n";for(const auto& text:attempts)out<<text<<"\n";
    for(const auto& [id,port]:ports)if(id&&port.used)out<<"uart "<<id<<" "<<port.tx<<" "<<port.rx<<"\n";
    for(const auto& [pin,state]:pins){if(state.servo)out<<"servo "<<pin<<"\n";else if(state.written||state.mode==OUTPUT)out<<"write "<<pin<<" "<<state.written<<"\n";}out<<acting;return out.str();
}
}
void (*tick_sensors)()=nullptr;
const Sample* measured(int part){return part<0||silent(parts[size_t(part)])?nullptr:&sample(part);}
const Sample& sample(int index){
    // With an update rate the value stays until the next update. The rate of a receiver is that of its sentences.
    auto& p=parts[size_t(index)];const auto update=p.rate>0&&p.kind!=Kind::Uart?uint64_t(double(now)*p.rate/1e6+1e-9):now;if(p.sampled==update||p.stuck)return p.sample;p.sampled=update;auto& s=p.sample;const auto& m=motions.at(size_t(p.group));std::normal_distribution<double> unit(0,1);
    auto noise=[&](int id){return p.noise[id]?unit(p.random)*p.noise[id]:0.;};auto turned=[&](const double* v,int i){return p.mount[3*i]*v[0]+p.mount[3*i+1]*v[1]+p.mount[3*i+2]*v[2];};
    for(int i=0;i<3;++i){s.acceleration[i]=turned(m.acceleration,i)+noise(i);s.angular_velocity[i]=turned(m.angular_velocity,i)+noise(3+i);}
    s.pressure_pa=std::max(1.,m.pressure_pa+noise(6));s.temperature_c=m.temperature_c+noise(7);for(int i=0;i<3;++i){if(!p.given[i])s.acceleration[i]=0;if(!p.given[3+i])s.angular_velocity[i]=0;}if(!p.given[6])s.pressure_pa=NAN;if(!p.given[7])s.temperature_c=NAN;std::copy_n(m.llh,3,s.llh);std::copy_n(m.velocity_ned,3,s.velocity_ned);
    if(p.position_noise){double latitude=s.llh[0]*pi/180;s.llh[0]+=unit(p.random)*p.position_noise/6371000*180/pi;s.llh[1]+=unit(p.random)*p.position_noise/(6371000*std::max(.01,std::cos(latitude)))*180/pi;s.llh[2]+=unit(p.random)*p.position_noise;}
    if(p.velocity_noise)for(auto& v:s.velocity_ned)v+=unit(p.random)*p.velocity_noise;return s;
}
uint64_t program_time(){return active?active->clock:now;}
void advance(uint64_t microseconds){if(!active)return;active->clock+=microseconds;while(active->clock>=end)SwitchToFiber(host);}

static bool signal_pin(int pin){bool found=false;for(auto& p:parts)if((p.kind==Kind::Flight||p.kind==Kind::Separation)&&p.pins[0]==pin)p.contact=found=true;return found;}
void pin_mode(int pin,int mode){pins[pin].mode=mode;}
int pin_read(int pin){auto& state=pins[pin];if(!signal_pin(pin)&&state.mode!=OUTPUT)attempt("read "+std::to_string(pin));return input_level(pin,state);}
void pin_write(int pin,bool high){auto& state=pins[pin];state.level=high?1:0;state.written=true;for(auto& p:parts)if(p.kind==Kind::Spi&&p.pins[0]==pin)p.reg=-1;}
void pin_interrupt(int pin,void(*handler)(),int edge){auto& state=pins[pin];state.handler=handler;state.edge=edge;if(handler&&!signal_pin(pin))attempt("read "+std::to_string(pin));}
void servo_attach(int pin,double angle,double pulse){auto& state=pins[pin];state.servo=true;state.wanted=angle;state.width=pulse;if(!state.pulsing){state.pulsing=true;state.next_pulse=program_time();}}
void servo_detach(int pin){pins[pin].pulsing=false;}
void servo_angle(int pin,double angle,double pulse){auto& state=pins[pin];state.angle=state.wanted=angle;state.width=pulse;if(!state.started){state.started=true;state.rest_angle=angle;}}

void serial_open(int id,unsigned long baud,int tx,int rx){auto& port=ports[id];std::string bus="uart"+std::to_string(id);port.open=port.used=true;port.baud=baud;port.tx=wired(tx,0,bus.c_str());port.rx=wired(rx,1,bus.c_str());port.received.clear();}
void serial_close(int id){auto& port=ports[id];port.open=false;port.received.clear();}
void serial_capacity(int id,size_t size){ports[id].capacity=std::max<size_t>(size,1);}
size_t serial_available(int id){return ports[id].received.size();}
int serial_read(int id,bool keep){auto& q=ports[id].received;if(q.empty())return -1;int c=q.front();if(!keep)q.pop_front();return c;}
size_t serial_write(int id,const uint8_t* data,size_t size){auto& port=ports[id];if(id&&!port.open)return 0;log_text(id,data,size);if(id)for(auto& p:parts)if(connected(port,id,p)&&port.tx==p.pins[0]&&port.baud==unsigned(p.address))receiver_command(p,data,size);return size;}

int i2c_part(const I2cBus& wire,int address){
    std::string bus="i2c"+std::to_string(wire.bus);int sda=wired(wire.sda,0,bus.c_str()),scl=wired(wire.scl,1,bus.c_str());
    if(wire.started)for(size_t i=0;i<parts.size();++i){auto& p=parts[i];if(p.kind==Kind::I2c&&p.bus==wire.bus&&p.pins[0]==sda&&p.pins[1]==scl&&p.address==address){if(silent(p))return -1;p.contact=true;return int(i);}}
    attempt("i2c "+std::to_string(wire.bus)+" "+std::to_string(sda)+" "+std::to_string(scl)+" "+std::to_string(address)+(wire.started?" 1":" 0"));return -1;
}
int i2c_part(const I2cBus& wire,int address,int reg,int value){int part=i2c_part(wire,address);return part>=0&&read_register(part,reg)==value?part:-1;}
void i2c_write(int part,const uint8_t* data,size_t size){auto& p=parts[size_t(part)];if(!size)return;p.reg=data[0];for(size_t i=1;i<size;++i)write_register(p,p.reg++,data[i]);}
uint8_t i2c_read(int part){auto& p=parts[size_t(part)];if(p.reg<0)p.reg=0;return uint8_t(read_register(part,p.reg++));}

static int spi_pin(const SpiBus& spi,int pin,int index){return wired(pin,index,("spi"+std::to_string(spi.bus)).c_str());}
uint8_t spi_transfer(const SpiBus& spi,uint8_t value){
    const int miso=spi_pin(spi,spi.miso,0),mosi=spi_pin(spi,spi.mosi,1),sck=spi_pin(spi,spi.sck,2);
    for(size_t i=0;i<parts.size();++i){auto& p=parts[i];if(p.kind!=Kind::Spi||p.bus!=spi.bus)continue;auto found=pins.find(p.pins[0]);if(found==pins.end()||!found->second.written||found->second.level)continue;
        if(p.pins[2]!=miso||p.pins[3]!=mosi||p.pins[1]!=sck)continue;
        if(silent(p))return 0xff;p.contact=true;if(p.reg<0){p.reading=value&0x80;p.reg=value&0x7f;return 0;}if(p.reading)return uint8_t(read_register(int(i),p.reg++));write_register(p,p.reg++,value);return 0;}
    attempt("spi "+std::to_string(spi.bus)+" "+std::to_string(miso)+" "+std::to_string(mosi)+" "+std::to_string(sck));return 0xff;
}

// The files of the card: written next to the SIL results after the flight.
static std::map<std::string,std::string> files;static size_t file_bytes=0;
bool card_answers(){bool any=false;for(const auto& p:parts)if(p.kind==Kind::Sd&&p.contact){any=true;if(!silent(p))return true;}return !any;}
bool card_begin(const SpiBus& spi,int cs){
    if(!card_answers())return false;int wanted[4]={cs<0?spi_pin(spi,-1,3):cs,spi_pin(spi,spi.sck,2),spi_pin(spi,spi.miso,0),spi_pin(spi,spi.mosi,1)};
    for(auto& p:parts)if(p.kind==Kind::Sd&&p.bus==spi.bus&&std::equal(wanted,wanted+4,p.pins)){p.contact=true;return true;}
    attempt("sd "+std::to_string(spi.bus)+" "+std::to_string(wanted[0])+" "+std::to_string(wanted[1])+" "+std::to_string(wanted[2])+" "+std::to_string(wanted[3]));return false;
}
const std::string* card_file(const std::string& name){auto found=files.find(name);return found==files.end()?nullptr:&found->second;}
void card_write(const std::string& name,std::string_view text,bool append){
    auto found=files.find(name);size_t old=found==files.end()?0:found->second.size(),size=(append?old:0)+text.size();
    if(name.empty()||name.size()>1024||size>16*1024*1024||file_bytes-old+size>64*1024*1024||(found==files.end()&&files.size()>=512))throw std::runtime_error("SIL file limit exceeded");
    auto& data=files[name];if(!append)data.clear();data.append(text);file_bytes=file_bytes-old+size;
}
bool card_remove(const std::string& name){auto found=files.find(name);if(found==files.end())return false;file_bytes-=found->second.size();files.erase(found);return true;}
}
using namespace polaris_board;

#pragma comment(linker,"/alternatename:?setup1@@YAXXZ=?polaris_no_setup1@@YAXXZ")
#pragma comment(linker,"/alternatename:?loop1@@YAXXZ=?polaris_no_loop1@@YAXXZ")

int main(int count,char** arguments){
    _setmode(_fileno(stdin),_O_BINARY);_setmode(_fileno(stdout),_O_BINARY);
    try{
        host=ConvertThreadToFiber(nullptr);cores[0].fiber=CreateFiber(1<<20,run_first,nullptr);cores[1].fiber=CreateFiber(1<<20,run_second,nullptr);if(!host||!cores[0].fiber||!cores[1].fiber)throw std::runtime_error("SIL program could not start");
        const std::string name=count>2?arguments[1]:"";HANDLE memory=OpenFileMappingA(FILE_MAP_READ|FILE_MAP_WRITE,FALSE,name.c_str()),asked=OpenEventA(SYNCHRONIZE,FALSE,(name+"-request").c_str()),answered=OpenEventA(EVENT_MODIFY_STATE,FALSE,(name+"-response").c_str()),parent=OpenProcess(SYNCHRONIZE,FALSE,count>2?DWORD(std::strtoul(arguments[2],nullptr,10)):0);
        auto* link=memory?static_cast<polaris_sil::Link*>(MapViewOfFile(memory,FILE_MAP_READ|FILE_MAP_WRITE,0,0,0)):nullptr;if(!link||!asked||!answered||!parent)throw std::runtime_error("SIL program could not start");const char* packet=reinterpret_cast<const char*>(link)+polaris_sil::frames_offset;
        polaris_sil::BoardInput input;uint32_t levels=0;double servo[polaris_sil::surface_count];std::fill_n(servo,polaris_sil::surface_count,NAN);
        // The wiring comes first. The program ends with Polaris.
        const HANDLE waits[]={asked,parent};uint32_t seen=0;bool configured=false;
        auto next_request=[&]{if(!configured)return configured=bool(std::cin.read(reinterpret_cast<char*>(&input),sizeof(input)));if(!polaris_sil::receive(link->request,seen,polaris_sil::looking_turns(input.count),[]{YieldProcessor();},[&]{return WaitForMultipleObjects(2,waits,FALSE,INFINITE)==WAIT_OBJECT_0;}))return false;input=link->input;return true;};
        while(next_request()&&input.operation!=4){
            if(input.marker!=polaris_sil::board_magic)throw std::runtime_error("Invalid SIL input packet");
            if(input.operation==1){
                polaris_sil::Archive archive;archive.count=uint32_t(files.size());std::cout.write(reinterpret_cast<const char*>(&archive),sizeof(archive));
                for(const auto& [name,data]:files){polaris_sil::FileEntry entry;entry.name_size=uint32_t(name.size());entry.size=data.size();std::cout.write(reinterpret_cast<const char*>(&entry),sizeof(entry));std::cout.write(name.data(),entry.name_size);std::cout.write(data.data(),std::streamsize(entry.size));}
                std::cout.flush();break;}
            polaris_sil::BoardOutput output;
            if(input.operation==2){std::string text(input.size,'\0');std::cin.read(text.data(),std::streamsize(text.size()));configure(text);}
            else if(input.operation==3)log_bytes=connections();
            else{
                const size_t stride=sizeof(polaris_sil::BoardFrame)+input.groups*sizeof(polaris_sil::Motion);motions.resize(input.groups);
                for(uint32_t i=0;i<input.count;++i){polaris_sil::BoardFrame frame;const char* at=packet+(input.first+i)*stride;std::memcpy(&frame,at,sizeof(frame));if(input.groups)std::memcpy(motions.data(),at+sizeof(frame),input.groups*sizeof(polaris_sil::Motion));
                    tick(frame);++output.consumed;auto next=output_levels();bool raised=(next&~levels)!=0;levels=next;if(surface_angles(servo)||raised)break;}
            }
            output.channels=levels;std::copy_n(servo,polaris_sil::surface_count,output.servo);output.log_size=uint32_t(log_bytes.size());link->output=output;const bool fits=log_bytes.size()<=sizeof(link->log);if(fits)std::memcpy(link->log,log_bytes.data(),log_bytes.size());
            polaris_sil::publish(link->response,[&]{SetEvent(answered);});if(!fits){std::cout.write(log_bytes.data(),std::streamsize(log_bytes.size()));std::cout.flush();}log_bytes.clear();log_port=-1;
        }
    }catch(const std::exception& error){std::cerr<<error.what()<<std::endl;std::cout.flush();_exit(2);}
    std::cout.flush();_exit(0);
}
