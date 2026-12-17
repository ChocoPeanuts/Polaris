#pragma once
#include "Arduino.h"
class Servo {
    int pin_=-1,low_=544,high_=2400,pulse_=1472;
    double degrees()const{return (pulse_-low_)*180.0/(high_-low_);}
    void apply();
public:
    int attach(int pin,int low=544,int high=2400);
    void detach();
    bool attached()const{return pin_>=0;}
    void write(int angle);
    void writeMicroseconds(int pulse);
    int read()const{return int(std::lround(degrees()));}
    int readMicroseconds()const{return pulse_;}
    void setPeriodHertz(int){}
};
