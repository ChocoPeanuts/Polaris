#pragma once
#include "Adafruit_Sensor.h"
#include "SPI.h"
#define BMP280_ADDRESS (0x77)
#define BMP280_ADDRESS_ALT (0x76)
#define BMP280_CHIPID (0x58)
class Adafruit_BMP280 {
    TwoWire* wire_;int part_=-1;
public:
    enum sensor_sampling {SAMPLING_NONE,SAMPLING_X1,SAMPLING_X2,SAMPLING_X4,SAMPLING_X8,SAMPLING_X16};
    enum sensor_mode {MODE_SLEEP=0,MODE_FORCED=1,MODE_NORMAL=3,MODE_SOFT_RESET_CODE=0xB6};
    enum sensor_filter {FILTER_OFF,FILTER_X2,FILTER_X4,FILTER_X8,FILTER_X16};
    enum standby_duration {STANDBY_MS_1,STANDBY_MS_63,STANDBY_MS_125,STANDBY_MS_250,STANDBY_MS_500,STANDBY_MS_1000,STANDBY_MS_2000,STANDBY_MS_4000};
    explicit Adafruit_BMP280(TwoWire* wire=&Wire):wire_(wire){}
    bool begin(uint8_t address=BMP280_ADDRESS,uint8_t chip=BMP280_CHIPID);
    void setSampling(sensor_mode=MODE_NORMAL,sensor_sampling=SAMPLING_X16,sensor_sampling=SAMPLING_X16,sensor_filter=FILTER_OFF,standby_duration=STANDBY_MS_1){}
    bool takeForcedMeasurement(){return part_>=0;}
    float readTemperature();
    float readPressure();
    float readAltitude(float seaLevel=1013.25f){return 44330.0f*(1.0f-std::pow(readPressure()/100.0f/seaLevel,0.1903f));}
    float seaLevelForAltitude(float altitude,float pressure){return pressure/std::pow(1.0f-altitude/44330.0f,5.255f);}
    uint8_t sensorID()const{return part_<0?0xff:0x58;}
};
