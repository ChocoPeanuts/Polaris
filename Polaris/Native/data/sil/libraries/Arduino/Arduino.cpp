#include "Arduino.h"
#include "polaris_sil.hpp"
#include <random>
using namespace polaris_board;

unsigned long micros(){advance(1);return static_cast<unsigned long>(program_time());}
unsigned long millis(){advance(1);return static_cast<unsigned long>(program_time()/1000);}
void delay(unsigned long milliseconds){advance(uint64_t(milliseconds)*1000);}
void delayMicroseconds(unsigned int microseconds){advance(microseconds);}
void yield(){advance(20);}
void pinMode(int pin,int mode){pin_mode(pin,mode);}
int digitalRead(int pin){advance(1);return pin_read(pin);}
void digitalWrite(int pin,int value){pin_write(pin,value!=0);}
int analogRead(int){advance(1);return 0;}
void analogWrite(int pin,int value){digitalWrite(pin,value>0);}
void attachInterrupt(int pin,void(*handler)(),int mode){pin_interrupt(pin,handler,mode);}
void detachInterrupt(int pin){pin_interrupt(pin,nullptr,0);}
static std::minstd_rand random_state(1);
void randomSeed(unsigned long value){if(value)random_state.seed(value);}
long random(long limit){return limit>0?long(random_state()%static_cast<unsigned long>(limit)):0;}
long random(long low,long high){return low>=high?low:low+random(high-low);}

static std::string number_text(unsigned long long value,int base,bool negative){if(base<2||base>36)base=10;char text[72];char* at=text+sizeof(text);*--at=0;do{int digit=int(value%unsigned(base));*--at=char(digit<10?'0'+digit:'A'+digit-10);value/=unsigned(base);}while(value);if(negative)*--at='-';return at;}
static std::string decimal_text(double value,int places){
    if(std::isnan(value))return "nan";if(std::isinf(value))return "inf";if(value>4294967040.0||value<-4294967040.0)return "ovf";
    std::string text=value<0?"-":"";value=std::abs(value);double rounding=.5;for(int i=0;i<places;++i)rounding/=10;value+=rounding;auto whole=static_cast<unsigned long>(value);double rest=value-double(whole);text+=std::to_string(whole);if(places>0)text+='.';
    while(places-->0){rest*=10;auto digit=unsigned(rest);text+=char('0'+digit);rest-=digit;}return text;
}
size_t Print::print(long v,int base){return print((long long)v,base);}
size_t Print::print(unsigned long v,int base){return print((unsigned long long)v,base);}
size_t Print::print(long long v,int base){return write(base==DEC?number_text(v<0?0ull-static_cast<unsigned long long>(v):static_cast<unsigned long long>(v),10,v<0).c_str():number_text(v>=INT32_MIN&&v<0?uint32_t(v):static_cast<unsigned long long>(v),base,false).c_str());}
size_t Print::print(unsigned long long v,int base){return write(number_text(v,base,false).c_str());}
size_t Print::print(double v,int places){return write(decimal_text(v,places).c_str());}
size_t Print::printf(const char* format,...){va_list args;va_start(args,format);va_list copy;va_copy(copy,args);int size=std::vsnprintf(nullptr,0,format,copy);va_end(copy);std::string text(size>0?size_t(size)+1:1,'\0');if(size>0)std::vsnprintf(text.data(),text.size(),format,args);va_end(args);return size>0?write(text.data(),size_t(size)):0;}
String::String(int v,int base):String((long long)v,base){}
String::String(unsigned v,int base):String((unsigned long long)v,base){}
String::String(long v,int base):String((long long)v,base){}
String::String(unsigned long v,int base):String((unsigned long long)v,base){}
String::String(long long v,int base):text_(number_text(v<0?0ull-static_cast<unsigned long long>(v):static_cast<unsigned long long>(v),base,v<0)){}
String::String(unsigned long long v,int base):text_(number_text(v,base,false)){}
String::String(unsigned char v,int base):String((unsigned long long)v,base){}
String::String(float v,int places):String(double(v),places){}
String::String(double v,int places):text_(decimal_text(v,places)){}
bool String::equalsIgnoreCase(const String& s)const{String a(*this),b(s);a.toLowerCase();b.toLowerCase();return a==b;}
void String::replace(const String& from,const String& to){if(from.text_.empty())return;for(size_t at=0;(at=text_.find(from.text_,at))!=std::string::npos;at+=to.text_.size())text_.replace(at,from.text_.size(),to.text_);}
void String::toLowerCase(){for(auto& c:text_)c=char(std::tolower(static_cast<unsigned char>(c)));}
void String::toUpperCase(){for(auto& c:text_)c=char(std::toupper(static_cast<unsigned char>(c)));}
void String::trim(){auto space=[](char c){return std::isspace(static_cast<unsigned char>(c))!=0;};while(!text_.empty()&&space(text_.back()))text_.pop_back();size_t n=0;while(n<text_.size()&&space(text_[n]))++n;text_.erase(0,n);}
void String::toCharArray(char* out,unsigned size,unsigned from)const{if(!size)return;std::snprintf(out,size,"%s",from<text_.size()?text_.c_str()+from:"");}
int Stream::timedRead(){auto start=millis();do{int c=read();if(c>=0)return c;delay(1);}while(millis()-start<timeout_);return -1;}
size_t Stream::readBytes(char* out,size_t size){size_t n=0;while(n<size){int c=timedRead();if(c<0)break;out[n++]=char(c);}return n;}
size_t Stream::readBytesUntil(char end_mark,char* out,size_t size){size_t n=0;while(n<size){int c=timedRead();if(c<0||c==end_mark)break;out[n++]=char(c);}return n;}
String Stream::readString(){String s;for(int c;(c=timedRead())>=0;)s+=char(c);return s;}
String Stream::readStringUntil(char end_mark){String s;for(int c;(c=timedRead())>=0&&c!=end_mark;)s+=char(c);return s;}
float Stream::parseFloat(){std::string text;for(int c;(c=timedRead())>=0;){if(std::isdigit(c)||c=='.'||(c=='-'&&text.empty()))text+=char(c);else if(!text.empty())break;}return std::strtof(text.c_str(),nullptr);}
long Stream::parseInt(){return long(parseFloat());}

HardwareSerial Serial(0),Serial1(1),Serial2(2),Serial3(3);
void HardwareSerial::begin(unsigned long baud,int,int rx,int tx){if(rx>=0)rx_=rx;if(tx>=0)tx_=tx;baud_=baud;serial_open(port_,baud,tx_,rx_);}
void HardwareSerial::end(){serial_close(port_);}
bool HardwareSerial::setFIFOSize(size_t size){serial_capacity(port_,size);return true;}
int HardwareSerial::available(){advance(1);return int(serial_available(port_));}
int HardwareSerial::read(){return serial_read(port_,false);}
int HardwareSerial::peek(){return serial_read(port_,true);}
size_t HardwareSerial::write(const uint8_t* data,size_t size){return serial_write(port_,data,size);}
