#pragma once
#include "Adafruit_Sensor.h"
#include "SPI.h"
#define BME280_ADDRESS (0x77)
#define BME280_ADDRESS_ALTERNATE (0x76)
class Adafruit_BME280 {
    int part_=-1;
public:
    enum sensor_sampling {SAMPLING_NONE,SAMPLING_X1,SAMPLING_X2,SAMPLING_X4,SAMPLING_X8,SAMPLING_X16};
    enum sensor_mode {MODE_SLEEP=0,MODE_FORCED=1,MODE_NORMAL=3};
    enum sensor_filter {FILTER_OFF,FILTER_X2,FILTER_X4,FILTER_X8,FILTER_X16};
    enum standby_duration {STANDBY_MS_0_5,STANDBY_MS_62_5,STANDBY_MS_125,STANDBY_MS_250,STANDBY_MS_500,STANDBY_MS_1000,STANDBY_MS_10,STANDBY_MS_20};
    bool begin(uint8_t address=BME280_ADDRESS,TwoWire* wire=&Wire);
    void setSampling(sensor_mode=MODE_NORMAL,sensor_sampling=SAMPLING_X16,sensor_sampling=SAMPLING_X16,sensor_sampling=SAMPLING_X16,sensor_filter=FILTER_OFF,standby_duration=STANDBY_MS_0_5){}
    bool takeForcedMeasurement(){return part_>=0;}
    float readTemperature();
    float readPressure();
    float readHumidity(){return part_<0?NAN:50.f;}
    float readAltitude(float seaLevel){return 44330.0f*(1.0f-std::pow(readPressure()/100.0f/seaLevel,0.1903f));}
    float seaLevelForAltitude(float altitude,float pressure){return pressure/std::pow(1.0f-altitude/44330.0f,5.255f);}
    uint32_t sensorID()const{return part_<0?0xff:0x60;}
};
