#pragma once
#include "Arduino.h"
#include <vector>
class TwoWire:public Stream {
    int bus_,sda_=-1,scl_=-1,address_=0;bool started_=false;std::vector<uint8_t> out_,in_;size_t at_=0;
public:
    explicit TwoWire(int bus):bus_(bus){}
    bool setSDA(int pin){sda_=pin;return true;}
    bool setSCL(int pin){scl_=pin;return true;}
    bool setPins(int sda,int scl){sda_=sda;scl_=scl;return true;}
    void begin();
    bool begin(int sda,int scl,uint32_t=0){setPins(sda,scl);begin();return true;}
    void end(){started_=false;}
    void setClock(uint32_t){}
    void setTimeOut(uint16_t){}
    void beginTransmission(int address){address_=address;out_.clear();}
    uint8_t endTransmission(bool stop=true);
    size_t requestFrom(int address,size_t size,bool stop=true);
    int available()override{return int(in_.size()-at_);}
    int read()override{return at_<in_.size()?in_[at_++]:-1;}
    int peek()override{return at_<in_.size()?in_[at_]:-1;}
    using Print::write;
    size_t write(uint8_t value)override{out_.push_back(value);return 1;}
    size_t write(int value){return write(uint8_t(value));}
    size_t write(const uint8_t* data,size_t size)override{out_.insert(out_.end(),data,data+size);return size;}
    int bus()const{return bus_;}int sda()const{return sda_;}int scl()const{return scl_;}bool started()const{return started_;}
};
extern TwoWire Wire,Wire1;
