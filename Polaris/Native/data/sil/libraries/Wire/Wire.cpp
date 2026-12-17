#include "Wire.h"
#include "polaris_sil.hpp"
using namespace polaris_board;

TwoWire Wire(0),Wire1(1);
static int answering(const TwoWire& wire,int address){return i2c_part({wire.bus(),wire.sda(),wire.scl(),wire.started()},address);}
void TwoWire::begin(){started_=true;in_.clear();at_=0;}
uint8_t TwoWire::endTransmission(bool){int part=answering(*this,address_);if(part<0)return 2;i2c_write(part,out_.data(),out_.size());out_.clear();return 0;}
size_t TwoWire::requestFrom(int address,size_t size,bool){in_.clear();at_=0;int part=answering(*this,address);if(part<0)return 0;for(size_t i=0;i<size;++i)in_.push_back(i2c_read(part));return size;}
