#pragma once
#include "Wire.h"
#define SENSORS_GRAVITY_EARTH (9.80665F)
#define SENSORS_GRAVITY_STANDARD SENSORS_GRAVITY_EARTH
#define SENSORS_PRESSURE_SEALEVELHPA (1013.25F)
#define SENSORS_DPS_TO_RADS (0.017453293F)
#define SENSORS_RADS_TO_DPS (57.29577793F)
struct sensors_vec_t {float x=0,y=0,z=0;};
struct sensors_event_t {
    int32_t version=0,sensor_id=0,type=0,reserved0=0,timestamp=0;
    sensors_vec_t acceleration,gyro,magnetic;
    float temperature=0,pressure=0,relative_humidity=0,altitude=0;
};
struct sensor_t {char name[12]={};int32_t version=0,sensor_id=0,type=0;float max_value=0,min_value=0,resolution=0;int32_t min_delay=0;};
class Adafruit_Sensor {public:virtual ~Adafruit_Sensor()=default;virtual bool getEvent(sensors_event_t*)=0;virtual void getSensor(sensor_t*){}};
