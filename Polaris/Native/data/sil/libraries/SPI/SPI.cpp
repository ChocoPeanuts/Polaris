#include "SPI.h"
#include "polaris_sil.hpp"

SPIClass SPI(0),SPI1(1);
void SPIClass::begin(bool){started_=true;}
uint8_t SPIClass::transfer(uint8_t value){return polaris_board::spi_transfer({bus_,miso_,mosi_,sck_},value);}
