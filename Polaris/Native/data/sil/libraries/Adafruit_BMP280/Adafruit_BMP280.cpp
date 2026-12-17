#include "Adafruit_BMP280.h"
#include "polaris_sil.hpp"
using namespace polaris_board;
bool Adafruit_BMP280::begin(uint8_t address,uint8_t chip){wire_->begin();part_=identified(*wire_,address,0xD0,chip);return part_>=0;}
float Adafruit_BMP280::readTemperature(){auto* s=measured(part_);return s?float(s->temperature_c):NAN;}
float Adafruit_BMP280::readPressure(){auto* s=measured(part_);return s?float(s->pressure_pa):NAN;}
