#pragma once
#include "Adafruit_Sensor.h"
#include "SPI.h"
#define LPS2X_I2CADDR_DEFAULT 0x5D
typedef enum {LPS22_RATE_ONE_SHOT,LPS22_RATE_1_HZ,LPS22_RATE_10_HZ,LPS22_RATE_25_HZ,LPS22_RATE_50_HZ,LPS22_RATE_75_HZ} lps22_rate_t;
typedef enum {LPS25_RATE_ONE_SHOT,LPS25_RATE_1_HZ,LPS25_RATE_7_HZ,LPS25_RATE_12_5_HZ,LPS25_RATE_25_HZ} lps25_rate_t;
class Adafruit_LPS2X {
protected:
    int part_=-1,identity_;
    explicit Adafruit_LPS2X(int identity):identity_(identity){}
public:
    bool begin_I2C(uint8_t address=LPS2X_I2CADDR_DEFAULT,TwoWire* wire=&Wire,int32_t=0);
    bool getEvent(sensors_event_t* pressure,sensors_event_t* temperature);
    void reset(){}
};
class Adafruit_LPS22:public Adafruit_LPS2X {
    lps22_rate_t rate_=LPS22_RATE_25_HZ;
public:
    Adafruit_LPS22():Adafruit_LPS2X(0xB1){}
    void setDataRate(lps22_rate_t rate){rate_=rate;}
    lps22_rate_t getDataRate()const{return rate_;}
};
class Adafruit_LPS25:public Adafruit_LPS2X {
    lps25_rate_t rate_=LPS25_RATE_25_HZ;
public:
    Adafruit_LPS25():Adafruit_LPS2X(0xBD){}
    void setDataRate(lps25_rate_t rate){rate_=rate;}
    lps25_rate_t getDataRate()const{return rate_;}
    void powerDown(bool){}
};
