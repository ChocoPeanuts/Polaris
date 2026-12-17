#include "SparkFun_LSM6DSV16X.h"
#include "polaris_sil.hpp"
using namespace polaris_board;
bool SparkFun_LSM6DSV16X::ok()const{return measured(part_)!=nullptr;}
bool SparkFun_LSM6DSV16X::begin(TwoWire& wire,uint8_t address){part_=identified(wire,address,0x0F,0x70);return part_>=0;}
bool SparkFun_LSM6DSV16X::setAccelFullScale(uint8_t value){if(value<=LSM6DSV16X_16g)accel_mg_=2000<<value;return ok();}
bool SparkFun_LSM6DSV16X::setGyroFullScale(uint8_t value){gyro_mdps_=value==LSM6DSV16X_4000dps?4e6:125000.*(1<<std::min<int>(value,4));return ok();}
bool SparkFun_LSM6DSV16X::getAccel(sfe_lsm_data_t* out){auto* s=measured(part_);if(!s)return false;float v[3];for(int i=0;i<3;++i)v[i]=float(std::clamp(s->acceleration[i]/9.80665*1000,-accel_mg_,accel_mg_));*out={v[0],v[1],v[2]};return true;}
bool SparkFun_LSM6DSV16X::getGyro(sfe_lsm_data_t* out){auto* s=measured(part_);if(!s)return false;float v[3];for(int i=0;i<3;++i)v[i]=float(std::clamp(s->angular_velocity[i]*RAD_TO_DEG*1000,-gyro_mdps_,gyro_mdps_));*out={v[0],v[1],v[2]};return true;}
