#pragma once
#include "Wire.h"
#include "SPI.h"
#define LSM6DSV16X_ADDRESS_LOW 0x6A
#define LSM6DSV16X_ADDRESS_HIGH 0x6B
enum {LSM6DSV16X_ODR_OFF,LSM6DSV16X_ODR_AT_1Hz875,LSM6DSV16X_ODR_AT_7Hz5,LSM6DSV16X_ODR_AT_15Hz,LSM6DSV16X_ODR_AT_30Hz,LSM6DSV16X_ODR_AT_60Hz,LSM6DSV16X_ODR_AT_120Hz,LSM6DSV16X_ODR_AT_240Hz,LSM6DSV16X_ODR_AT_480Hz,LSM6DSV16X_ODR_AT_960Hz,LSM6DSV16X_ODR_AT_1920Hz,LSM6DSV16X_ODR_AT_3840Hz,LSM6DSV16X_ODR_AT_7680Hz};
enum {LSM6DSV16X_2g,LSM6DSV16X_4g,LSM6DSV16X_8g,LSM6DSV16X_16g};
enum {LSM6DSV16X_125dps,LSM6DSV16X_250dps,LSM6DSV16X_500dps,LSM6DSV16X_1000dps,LSM6DSV16X_2000dps,LSM6DSV16X_4000dps=12};
enum {LSM6DSV16X_XL_ULTRA_LIGHT,LSM6DSV16X_XL_VERY_LIGHT,LSM6DSV16X_XL_LIGHT,LSM6DSV16X_XL_MEDIUM,LSM6DSV16X_XL_STRONG,LSM6DSV16X_XL_VERY_STRONG,LSM6DSV16X_XL_AGGRESSIVE,LSM6DSV16X_XL_XTREME};
enum {LSM6DSV16X_GY_ULTRA_LIGHT,LSM6DSV16X_GY_VERY_LIGHT,LSM6DSV16X_GY_LIGHT,LSM6DSV16X_GY_MEDIUM,LSM6DSV16X_GY_STRONG,LSM6DSV16X_GY_VERY_STRONG,LSM6DSV16X_GY_AGGRESSIVE,LSM6DSV16X_GY_XTREME};
struct sfe_lsm_data_t {float xData=0,yData=0,zData=0;};
class SparkFun_LSM6DSV16X {
    int part_=-1;double accel_mg_=2000,gyro_mdps_=125000;
    bool ok()const;
public:
    bool begin(uint8_t address=LSM6DSV16X_ADDRESS_LOW){return begin(Wire,address);}
    bool begin(TwoWire& wire,uint8_t address=LSM6DSV16X_ADDRESS_LOW);
    bool isConnected()const{return ok();}
    bool deviceReset(){return ok();}
    bool getDeviceReset(){return ok();}
    bool enableBlockDataUpdate(bool=true){return ok();}
    bool setAccelDataRate(uint8_t,bool=true){return ok();}
    bool setGyroDataRate(uint8_t,bool=true){return ok();}
    bool setAccelFullScale(uint8_t value);
    bool setGyroFullScale(uint8_t value);
    bool enableFilterSettling(bool=true){return ok();}
    bool enableAccelLP2Filter(bool=true){return ok();}
    bool setAccelLP2Bandwidth(uint8_t){return ok();}
    bool enableGyroLP1Filter(bool=true){return ok();}
    bool setGyroLP1Bandwidth(uint8_t){return ok();}
    bool checkStatus(){return ok();}
    bool checkAccelStatus(){return ok();}
    bool checkGyroStatus(){return ok();}
    bool getAccel(sfe_lsm_data_t* out);
    bool getGyro(sfe_lsm_data_t* out);
};
