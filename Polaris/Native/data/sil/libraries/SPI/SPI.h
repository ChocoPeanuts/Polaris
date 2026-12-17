#pragma once
#include "Arduino.h"
constexpr int SPI_MODE0=0,SPI_MODE1=1,SPI_MODE2=2,SPI_MODE3=3;
struct SPISettings {SPISettings(uint32_t=0,int=0,int=0){}};
class SPIClass {
    int bus_,miso_=-1,mosi_=-1,sck_=-1,cs_=-1;bool started_=false;
public:
    explicit SPIClass(int bus=0):bus_(bus){}
    bool setRX(int pin){miso_=pin;return true;}
    bool setTX(int pin){mosi_=pin;return true;}
    bool setSCK(int pin){sck_=pin;return true;}
    bool setCS(int pin){cs_=pin;return true;}
    void setMISO(int pin){miso_=pin;}
    void setMOSI(int pin){mosi_=pin;}
    void setSCLK(int pin){sck_=pin;}
    void begin(bool=false);
    void begin(int sck,int miso,int mosi,int cs=-1){sck_=sck;miso_=miso;mosi_=mosi;if(cs>=0)cs_=cs;begin();}
    void end(){started_=false;}
    void beginTransaction(const SPISettings&){}
    void endTransaction(){}
    void setFrequency(uint32_t){}
    uint8_t transfer(uint8_t value);
    uint16_t transfer16(uint16_t value){uint16_t high=transfer(uint8_t(value>>8));return uint16_t(high<<8|transfer(uint8_t(value)));}
    void transfer(void* data,size_t size){auto* p=static_cast<uint8_t*>(data);for(size_t i=0;i<size;++i)p[i]=transfer(p[i]);}
    void transfer(const void* out,void* in,size_t size){auto* a=static_cast<const uint8_t*>(out);auto* b=static_cast<uint8_t*>(in);for(size_t i=0;i<size;++i){uint8_t value=transfer(a?a[i]:uint8_t(0xff));if(b)b[i]=value;}}
    int bus()const{return bus_;}int miso()const{return miso_;}int mosi()const{return mosi_;}int sck()const{return sck_;}
};
extern SPIClass SPI,SPI1;
