#pragma once
// The virtual board the libraries of Polaris are built on. Pin numbers of -1 stand for the default pins of the bus.
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
namespace polaris_board {
// Program time [us] passes only through advance(); the program waits there until the simulation reaches its clock.
uint64_t program_time();
void advance(uint64_t microseconds);

void pin_mode(int pin,int mode);
int pin_read(int pin);
void pin_write(int pin,bool high);
void pin_interrupt(int pin,void(*handler)(),int edge);// A null handler ends it.
// The servo library sends a pulse every 20 ms from attach on; a surface follows the pulses, not the calls of write().
void servo_attach(int pin,double degrees,double pulse_us);
void servo_detach(int pin);
void servo_angle(int pin,double degrees,double pulse_us);

void serial_open(int port,unsigned long baud,int tx,int rx);
void serial_close(int port);
void serial_capacity(int port,size_t size);
size_t serial_available(int port);
int serial_read(int port,bool keep);
size_t serial_write(int port,const uint8_t* data,size_t size);

struct I2cBus {int bus,sda,scl;bool started;};
int i2c_part(const I2cBus& bus,int address);// The part answering at the address, or -1.
int i2c_part(const I2cBus& bus,int address,int reg,int value);// The same, if this register holds the value.
void i2c_write(int part,const uint8_t* data,size_t size);// Register number, then its data.
uint8_t i2c_read(int part);
struct SpiBus {int bus,miso,mosi,sck;};
uint8_t spi_transfer(const SpiBus& bus,uint8_t value);

// The memory card starts empty in every flight.
bool card_begin(const SpiBus& bus,int cs);
bool card_answers();
const std::string* card_file(const std::string& name);
void card_write(const std::string& name,std::string_view text,bool append=false);
bool card_remove(const std::string& name);

// Measured values of one part in this tick: motion at the part's delay in the axes of the part, plus its noise. SI units,
// angular velocity [rad/s].
struct Sample {double acceleration[3]={},angular_velocity[3]={},pressure_pa=0,temperature_c=0,llh[3]={},velocity_ned[3]={};};
const Sample* measured(int part);// Null for no part (-1) and for a part that has stopped answering.
template<class Wire>int identified(const Wire& wire,int address,int reg,int value){return i2c_part({wire.bus(),wire.sda(),wire.scl(),wire.started()},address,reg,value);}
extern void (*tick_sensors)();// Sensors that collect samples by themselves (FIFO).
}
