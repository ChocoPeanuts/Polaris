#pragma once
#include "Arduino.h"
class SoftwareSerial:public HardwareSerial {static int next();public:SoftwareSerial(int rx,int tx,bool=false):HardwareSerial(next(),rx,tx){}bool listen(){return true;}};
