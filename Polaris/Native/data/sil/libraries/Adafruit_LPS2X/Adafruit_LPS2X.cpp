#include "Adafruit_LPS2X.h"
#include "polaris_sil.hpp"
using namespace polaris_board;
bool Adafruit_LPS2X::begin_I2C(uint8_t address,TwoWire* wire,int32_t){wire->begin();part_=identified(*wire,address,0x0F,identity_);return part_>=0;}
bool Adafruit_LPS2X::getEvent(sensors_event_t* pressure,sensors_event_t* temperature){auto* s=measured(part_);if(!s)return false;auto time=int32_t(millis());if(pressure){*pressure={};pressure->timestamp=time;pressure->pressure=float(s->pressure_pa/100);}if(temperature){*temperature={};temperature->timestamp=time;temperature->temperature=float(s->temperature_c);}return true;}
