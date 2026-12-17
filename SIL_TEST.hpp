#pragma once
#include "polaris_sil.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <sstream>
#include <stdexcept>

// This adapter belongs to B1RocketProgram, not to Polaris's flight engine.
extern const uint8_t PIN_FLIGHT, PIN_SD_SWB, PIN_SERVO;
extern const int SERVO_OPEN_DEG;
void setup();
void loop();

namespace b1rocket_sil {
struct Sample {uint8_t tag=0;std::array<int32_t,3> axes{};std::array<float,4> quaternion{0,0,0,1};};
inline const polaris::sil::Sensors* source=nullptr;
inline std::deque<Sample> fifo;
inline bool acceleration=false,angular_velocity=false,orientation=false;
inline double acceleration_fs_g=16,angular_fs_deg_s=2000;
inline std::array<int,64> servo=[](){std::array<int,64> values;values.fill(-1);return values;}();
inline uint64_t gpio=0;
inline const polaris::sil::Sensors& sensors(){if(!source)throw std::runtime_error("Flight sensor source is not bound");return *source;}
inline void pin(int value){if(value<0||value>=64)throw std::runtime_error("Pin is outside this program adapter's range");}
inline void enqueue(){
    const auto& s=sensors();
    if(acceleration&&s.acceleration_enabled&&s.acceleration_updated){Sample sample;sample.tag=2;for(size_t i=0;i<3;++i)sample.axes[i]=int32_t(std::llround(std::clamp(s.acceleration_m_s2[i],-acceleration_fs_g*9.80665,acceleration_fs_g*9.80665)/.00980665));fifo.push_back(sample);}
    if(angular_velocity&&s.angular_velocity_enabled&&s.angular_velocity_updated){Sample sample;sample.tag=1;for(size_t i=0;i<3;++i)sample.axes[i]=int32_t(std::llround(std::clamp(s.angular_velocity_rad_s[i]*180/3.141592653589793,-angular_fs_deg_s,angular_fs_deg_s)*1000));fifo.push_back(sample);}
    if(orientation&&s.orientation_updated){Sample sample;sample.tag=0x13;for(size_t i=0;i<4;++i)sample.quaternion[i]=float(s.orientation_xyzw[i]);fifo.push_back(sample);}
    if(fifo.size()>8192)throw std::runtime_error("Flight program is not consuming sensor samples");
}
}

constexpr int HIGH=1,LOW=0,INPUT_PULLUP=2,OUTPUT=1,HEX=16,FILE_WRITE=1;
inline uint32_t micros(){return uint32_t(std::llround(b1rocket_sil::sensors().time_s*1e6));}
inline uint32_t millis(){return uint32_t(uint64_t(std::llround(b1rocket_sil::sensors().time_s*1e6))/1000);}
inline void delay(unsigned long){throw std::runtime_error("Blocking delays require a scheduled program adapter");}
inline void delayMicroseconds(unsigned int){throw std::runtime_error("Blocking delays require a scheduled program adapter");}
inline void pinMode(int pin,int){b1rocket_sil::pin(pin);}
inline int digitalRead(int pin){b1rocket_sil::pin(pin);if(pin==PIN_FLIGHT)return b1rocket_sil::sensors().flight_pin_out?HIGH:LOW;if(pin==PIN_SD_SWB)return LOW;return int((b1rocket_sil::gpio>>pin)&1);}
inline void digitalWrite(int pin,int value){b1rocket_sil::pin(pin);auto bit=uint64_t(1)<<pin;if(value)b1rocket_sil::gpio|=bit;else b1rocket_sil::gpio&=~bit;}
struct SerialPort {
    bool capture=true;void begin(unsigned long){}void setTX(int){}void setRX(int){}void flush(){}explicit operator bool()const{return true;}
    template<class T>size_t print(const T& value){std::ostringstream stream;stream<<value;auto text=stream.str();if(capture)polaris::sil::log(text);return text.size();}
    size_t print(unsigned char value){return print(unsigned(value));}
    template<class T>size_t print(const T& value,int base){std::ostringstream stream;if(base==HEX)stream<<std::hex;stream<<value;return print(stream.str());}
    size_t print(unsigned char value,int base){return print(unsigned(value),base);}
    template<class T>size_t println(const T& value){return print(value)+print("\n");}
    template<class T>size_t println(const T& value,int base){return print(value,base)+print("\n");}
    size_t println(){return print("\n");}
};
inline SerialPort Serial,Serial1{false};
struct TwoWire {void setSDA(int){}void setSCL(int){}void begin(){}void setClock(unsigned long){}void beginTransmission(int){}void write(int){}int endTransmission(bool=true){return 0;}void requestFrom(int,uint8_t){}int available(){return 1;}int read(){return 0x60;}};
inline TwoWire Wire,Wire1;
struct SPIBus {void setRX(int){}void setTX(int){}void setSCK(int){}void setCS(int){}};
inline SPIBus SPI;
class Servo {
    int pin_=-1;
public:
    int attach(int pin,int=500,int=2400){b1rocket_sil::pin(pin);pin_=pin;return 1;}
    void write(int angle){if(pin_<0)throw std::runtime_error("Servo has not been attached");b1rocket_sil::servo[pin_]=std::clamp(angle,0,180);}
    int read()const{return pin_<0?0:b1rocket_sil::servo[pin_];}
};
class File {
    std::string name_;
public:
    File()=default;explicit File(const char* name):name_(name){if(!polaris::sil::file_exists(name_))polaris::sil::write_file(name_,"");}
    explicit operator bool()const{return !name_.empty();}
    size_t write(const uint8_t* data,size_t size){if(name_.empty())return 0;polaris::sil::append_file(name_,std::string_view(reinterpret_cast<const char*>(data),size));return size;}
    template<class T>size_t print(const T& value){std::ostringstream stream;stream<<value;auto text=stream.str();return write(reinterpret_cast<const uint8_t*>(text.data()),text.size());}
    void flush(){}void close(){name_.clear();}
};
struct SDCard {bool begin(int){return true;}bool exists(const char* name){return polaris::sil::file_exists(name);}File open(const char* name,int){return File(name);}};
inline SDCard SD;
class Adafruit_BME280 {
public:
    enum {MODE_NORMAL,SAMPLING_X1,SAMPLING_X16,SAMPLING_NONE,FILTER_X4,STANDBY_MS_0_5};
    bool begin(int,TwoWire*){return b1rocket_sil::sensors().pressure_enabled;}
    void setSampling(int,int,int,int,int,int){}
    float readPressure(){return b1rocket_sil::sensors().pressure_enabled?float(b1rocket_sil::sensors().pressure_pa):std::nanf("");}
};
constexpr int LSM6DSV16X_OK=0,LSM6DSV16X_I2C_ADD_L=0x6a,LSM6DSV16X_STREAM_MODE=1;
class LSM6DSV16XSensor {
    int axes(int32_t* values){if(b1rocket_sil::fifo.empty())return -1;auto sample=b1rocket_sil::fifo.front();b1rocket_sil::fifo.pop_front();std::copy(sample.axes.begin(),sample.axes.end(),values);return 0;}
public:
    LSM6DSV16XSensor(TwoWire*,int){}int begin(){return 0;}
    int Enable_X(){b1rocket_sil::acceleration=true;return 0;}int Enable_G(){b1rocket_sil::angular_velocity=true;return 0;}
    int Set_X_FS(int32_t value){if(value<=0)throw std::runtime_error("Invalid acceleration range");b1rocket_sil::acceleration_fs_g=value;return 0;}
    int Set_G_FS(int32_t value){if(value<=0)throw std::runtime_error("Invalid angular velocity range");b1rocket_sil::angular_fs_deg_s=value;return 0;}
    int Set_X_ODR(float){return 0;}int Set_G_ODR(float){return 0;}int FIFO_Set_X_BDR(float){return 0;}int FIFO_Set_G_BDR(float){return 0;}int Set_SFLP_ODR(float){return 0;}
    int Enable_Rotation_Vector(){b1rocket_sil::orientation=true;return 0;}int FIFO_Set_Mode(int){return 0;}
    int FIFO_Get_Num_Samples(uint16_t* value){*value=uint16_t(b1rocket_sil::fifo.size());return 0;}
    int FIFO_Get_Tag(uint8_t* tag){if(b1rocket_sil::fifo.empty())return -1;*tag=b1rocket_sil::fifo.front().tag;return 0;}
    int FIFO_Get_X_Axes(int32_t* values){return axes(values);}int FIFO_Get_G_Axes(int32_t* values){return axes(values);}
    int FIFO_Get_Rotation_Vector(float* values){if(b1rocket_sil::fifo.empty())return -1;auto sample=b1rocket_sil::fifo.front();b1rocket_sil::fifo.pop_front();std::copy(sample.quaternion.begin(),sample.quaternion.end(),values);return 0;}
    int FIFO_Get_Data(uint8_t* values){std::fill_n(values,6,0);if(!b1rocket_sil::fifo.empty())b1rocket_sil::fifo.pop_front();return 0;}
};

// Included by exactly one program source. The controller contract remains generic.
void sil_step(const polaris::sil::Sensors& sensors,polaris::sil::Commands& commands){
    b1rocket_sil::source=&sensors;static bool initialized=false;if(!initialized){setup();initialized=true;}
    b1rocket_sil::enqueue();loop();commands.channels[0]=b1rocket_sil::servo[PIN_SERVO]==SERVO_OPEN_DEG;
}
