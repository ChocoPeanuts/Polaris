#pragma once
#include "Wire.h"
#include "SPI.h"
#include <deque>
constexpr int LSM6DSV16X_I2C_ADD_L=0x6A,LSM6DSV16X_I2C_ADD_H=0x6B;
typedef enum {LSM6DSV16X_OK=0,LSM6DSV16X_ERROR=-1} LSM6DSV16XStatusTypeDef;
constexpr int LSM6DSV16X_BYPASS_MODE=0,LSM6DSV16X_FIFO_MODE=1,LSM6DSV16X_STREAM_TO_FIFO_MODE=3,LSM6DSV16X_BYPASS_TO_STREAM_MODE=4,LSM6DSV16X_STREAM_MODE=6;
class LSM6DSV16XSensor {
    using Status=LSM6DSV16XStatusTypeDef;
    struct Word {uint8_t tag=0;int32_t axes[3]={};float vector[4]={};};
    TwoWire* wire_;int address_,part_=-1,mode_=0;bool accel_=false,gyro_=false,rotation_=false,aligned_=false;
    double accel_g_=2,gyro_dps_=125,accel_rate_=0,gyro_rate_=0,rotation_rate_=120,due_[3]={},attitude_[4]={0,0,0,1};std::deque<Word> fifo_;
    Status ok()const;
    void axes(bool gyro,int32_t* out);
    Status take(int32_t* out);
    void push(const Word& word);
public:
    LSM6DSV16XSensor(TwoWire* wire,uint8_t address=LSM6DSV16X_I2C_ADD_H);
    ~LSM6DSV16XSensor();
    void tick();// One millisecond of sensor time, called by the runtime.
    Status begin();
    Status end(){return ok();}
    Status ReadID(uint8_t* id){*id=0x70;return ok();}
    Status Enable_X(){accel_=true;return ok();}
    Status Disable_X(){accel_=false;return ok();}
    Status Enable_G(){gyro_=true;return ok();}
    Status Disable_G(){gyro_=false;return ok();}
    Status Set_X_FS(int32_t g){accel_g_=g<=2?2:g<=4?4:g<=8?8:16;return ok();}
    Status Set_G_FS(int32_t dps){gyro_dps_=dps<=125?125:dps<=250?250:dps<=500?500:dps<=1000?1000:dps<=2000?2000:4000;return ok();}
    Status Get_X_FS(int32_t* g){*g=int32_t(accel_g_);return ok();}
    Status Get_G_FS(int32_t* dps){*dps=int32_t(gyro_dps_);return ok();}
    Status Get_X_Sensitivity(float* v){*v=float(accel_g_*.0305);return ok();}
    Status Get_G_Sensitivity(float* v){*v=float(gyro_dps_*.035);return ok();}
    Status Set_X_ODR(float){return ok();}
    Status Set_G_ODR(float){return ok();}
    Status Get_X_Axes(int32_t* mg){axes(false,mg);return ok();}
    Status Get_G_Axes(int32_t* mdps){axes(true,mdps);return ok();}
    Status Get_X_DRDY_Status(uint8_t* ready){*ready=part_>=0&&accel_;return ok();}
    Status Get_G_DRDY_Status(uint8_t* ready){*ready=part_>=0&&gyro_;return ok();}
    Status Set_SFLP_ODR(float hz){rotation_rate_=hz;return ok();}
    Status Enable_Rotation_Vector(){rotation_=true;return ok();}
    Status Disable_Rotation_Vector(){rotation_=false;return ok();}
    Status FIFO_Set_X_BDR(float hz){accel_rate_=hz;return ok();}
    Status FIFO_Set_G_BDR(float hz){gyro_rate_=hz;return ok();}
    Status FIFO_Set_Mode(uint8_t mode){mode_=mode;if(!mode)fifo_.clear();return ok();}
    Status FIFO_Reset(){fifo_.clear();return ok();}
    Status FIFO_Set_Watermark_Level(uint8_t){return ok();}
    Status FIFO_Set_Stop_On_Fth(uint8_t){return ok();}
    Status FIFO_Get_Num_Samples(uint16_t* count){*count=uint16_t(fifo_.size());return ok();}
    Status FIFO_Get_Full_Status(uint8_t* full){*full=fifo_.size()>=512;return ok();}
    Status FIFO_Get_Tag(uint8_t* tag){if(fifo_.empty())return LSM6DSV16X_ERROR;*tag=fifo_.front().tag;return ok();}
    Status FIFO_Get_X_Axes(int32_t* mg){return take(mg);}
    Status FIFO_Get_G_Axes(int32_t* mdps){return take(mdps);}
    Status FIFO_Get_Rotation_Vector(float* xyzw);
    Status FIFO_Get_Data(uint8_t* bytes);
};
