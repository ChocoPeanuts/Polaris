#pragma once
#include "SPI.h"
constexpr int FILE_READ=1,FILE_WRITE=0x1a;
#define FILE_APPEND "a"
// The card starts empty in every flight; its files are written next to the SIL results.
class File:public Stream {
    std::string name_;size_t at_=0;bool writable_=false;
public:
    File()=default;
    File(std::string name,bool writable,bool end);
    operator bool()const{return !name_.empty();}
    using Print::write;
    size_t write(uint8_t value)override{return write(&value,1);}
    size_t write(const uint8_t* data,size_t size)override;
    int available()override{return int(size()-at_);}
    int read()override;
    int read(void* out,size_t size);
    int peek()override;
    bool seek(size_t position);
    size_t position()const{return at_;}
    size_t size()const;
    void close(){name_.clear();}
    const char* name()const{return name_.c_str();}
    bool isDirectory()const{return false;}
    File openNextFile(){return {};}
};
class SDClass {
    bool ready_=false;
public:
    bool begin(int cs=-1);
    bool begin(int cs,SPIClass& spi);
    bool begin(int cs,uint32_t){return begin(cs);}
    bool begin(int cs,uint32_t,SPIClass& spi){return begin(cs,spi);}
    bool begin(int cs,SPIClass& spi,uint32_t){return begin(cs,spi);}
    void end(){ready_=false;}
    bool exists(const String& name);
    File open(const String& name,int mode=FILE_READ);
    File open(const String& name,const char* mode);
    bool remove(const String& name);
    bool mkdir(const String&){return ready_;}
};
extern SDClass SD;
