#include "LSM6DSV16XSensor.h"
#include "polaris_sil.hpp"
using namespace polaris_board;
LSM6DSV16XStatusTypeDef LSM6DSV16XSensor::ok()const{return measured(part_)?LSM6DSV16X_OK:LSM6DSV16X_ERROR;}
static std::vector<LSM6DSV16XSensor*>& sensors(){static std::vector<LSM6DSV16XSensor*> all;return all;}
LSM6DSV16XSensor::LSM6DSV16XSensor(TwoWire* wire,uint8_t address):wire_(wire),address_(address){sensors().push_back(this);tick_sensors=[](){for(auto* sensor:sensors())sensor->tick();};}
LSM6DSV16XSensor::~LSM6DSV16XSensor(){auto& all=sensors();all.erase(std::remove(all.begin(),all.end(),this),all.end());}
LSM6DSV16XStatusTypeDef LSM6DSV16XSensor::begin(){part_=identified(*wire_,address_,0x0F,0x70);return ok();}
void LSM6DSV16XSensor::axes(bool gyro,int32_t* out){
    auto* now=measured(part_);if(!now||!(gyro?gyro_:accel_)){std::fill_n(out,3,0);return;}const auto& s=*now;
    for(int i=0;i<3;++i)out[i]=int32_t(std::lround(gyro?std::clamp(s.angular_velocity[i]*RAD_TO_DEG,-gyro_dps_,gyro_dps_)*1000:std::clamp(s.acceleration[i]/9.80665,-accel_g_,accel_g_)*1000));
}
void LSM6DSV16XSensor::push(const Word& word){if(fifo_.size()>=512){if(mode_==LSM6DSV16X_FIFO_MODE)return;fifo_.pop_front();}fifo_.push_back(word);}
void LSM6DSV16XSensor::tick(){
    auto* now=measured(part_);if(!now)return;constexpr double step=.001;
    if(rotation_){// Game rotation vector: levelled by gravity when it starts, then integrated from the angular velocity.
        const auto& s=*now;auto& q=attitude_;
        if(!aligned_){double x=s.acceleration[0],y=s.acceleration[1],z=s.acceleration[2],n=std::sqrt(x*x+y*y+z*z);if(n>0){x/=n;y/=n;z/=n;if(z<-.999999){q[0]=1;q[1]=q[2]=q[3]=0;}else{q[0]=y;q[1]=-x;q[2]=0;q[3]=1+z;}aligned_=true;}}
        else{double h[3];for(int i=0;i<3;++i)h[i]=s.angular_velocity[i]*step/2;double x=q[0],y=q[1],z=q[2],w=q[3];q[0]=x+w*h[0]+y*h[2]-z*h[1];q[1]=y+w*h[1]+z*h[0]-x*h[2];q[2]=z+w*h[2]+x*h[1]-y*h[0];q[3]=w-x*h[0]-y*h[1]-z*h[2];}
        double n=std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]);for(double& v:q)v/=n;
    }
    if(!mode_)return;Word word;
    if(accel_)for(due_[0]+=accel_rate_*step;due_[0]>=1;due_[0]-=1){word.tag=2;axes(false,word.axes);push(word);}
    if(gyro_)for(due_[1]+=gyro_rate_*step;due_[1]>=1;due_[1]-=1){word.tag=1;axes(true,word.axes);push(word);}
    if(rotation_)for(due_[2]+=rotation_rate_*step;due_[2]>=1;due_[2]-=1){word.tag=0x13;for(int i=0;i<4;++i)word.vector[i]=float(attitude_[i]);push(word);}
}
LSM6DSV16XStatusTypeDef LSM6DSV16XSensor::take(int32_t* out){if(fifo_.empty())return LSM6DSV16X_ERROR;std::copy_n(fifo_.front().axes,3,out);fifo_.pop_front();return ok();}
LSM6DSV16XStatusTypeDef LSM6DSV16XSensor::FIFO_Get_Rotation_Vector(float* xyzw){if(fifo_.empty())return LSM6DSV16X_ERROR;std::copy_n(fifo_.front().vector,4,xyzw);fifo_.pop_front();return ok();}
LSM6DSV16XStatusTypeDef LSM6DSV16XSensor::FIFO_Get_Data(uint8_t* bytes){std::fill_n(bytes,6,uint8_t(0));if(fifo_.empty())return LSM6DSV16X_ERROR;fifo_.pop_front();return ok();}
