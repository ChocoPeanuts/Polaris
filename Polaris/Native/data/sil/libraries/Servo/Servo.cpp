#include "Servo.h"
#include "polaris_sil.hpp"

int Servo::attach(int pin,int low,int high){pin_=pin;low_=low;high_=high==low?low+1:high;polaris_board::servo_attach(pin,degrees(),pulse_);return 1;}
void Servo::apply(){if(pin_>=0)polaris_board::servo_angle(pin_,degrees(),pulse_);}
void Servo::detach(){if(pin_>=0)polaris_board::servo_detach(pin_);pin_=-1;}
void Servo::write(int angle){if(angle>=544)return writeMicroseconds(angle);angle=std::clamp(angle,0,180);pulse_=low_+int(std::lround(double(high_-low_)*angle/180));apply();}
void Servo::writeMicroseconds(int pulse){pulse_=std::clamp(pulse,std::min(low_,high_),std::max(low_,high_));apply();}
