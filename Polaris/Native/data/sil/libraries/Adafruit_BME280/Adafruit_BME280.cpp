#include "Adafruit_BME280.h"
#include "polaris_sil.hpp"
using namespace polaris_board;
bool Adafruit_BME280::begin(uint8_t address,TwoWire* wire){wire->begin();part_=identified(*wire,address,0xD0,0x60);return part_>=0;}
float Adafruit_BME280::readTemperature(){auto* s=measured(part_);return s?float(s->temperature_c):NAN;}
float Adafruit_BME280::readPressure(){auto* s=measured(part_);return s?float(s->pressure_pa):NAN;}
