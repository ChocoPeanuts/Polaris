#pragma once
// Arduino core functions for programs running under Polaris SIL. Time is the board clock driven by the simulation; pins
// and buses are resolved against the wiring entered in Polaris (board.cpp).
#include <math.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>

constexpr int HIGH=1,LOW=0,INPUT=0,OUTPUT=1,INPUT_PULLUP=2,INPUT_PULLDOWN=3,CHANGE=4,FALLING=2,RISING=3;
constexpr int DEC=10,HEX=16,OCT=8,BIN=2;
enum BitOrder {LSBFIRST=0,MSBFIRST=1};typedef int PinStatus;typedef int PinMode;
constexpr int SERIAL_8N1=0x06;
#define PI 3.1415926535897932384626433832795
#define HALF_PI 1.5707963267948966192313216916398
#define TWO_PI 6.283185307179586476925286766559
#define DEG_TO_RAD 0.017453292519943295769236907684886
#define RAD_TO_DEG 57.295779513082320876798154814105
#define PROGMEM
#define IRAM_ATTR
#define ICACHE_RAM_ATTR
#define __not_in_flash_func(name) name
#define F(text) (text)
#define PSTR(text) (text)
class __FlashStringHelper;
#define PGM_P const char*
#define FPSTR(text) (text)
#define strlen_P std::strlen
#define strcpy_P std::strcpy
#define strcmp_P std::strcmp
#define memcpy_P std::memcpy
#define pgm_read_byte(address) (*reinterpret_cast<const uint8_t*>(address))
#define pgm_read_word(address) (*reinterpret_cast<const uint16_t*>(address))
#define pgm_read_dword(address) (*reinterpret_cast<const uint32_t*>(address))
#define pgm_read_float(address) (*reinterpret_cast<const float*>(address))
#define bitRead(value,bit) (((value)>>(bit))&1)
#define bitSet(value,bit) ((value)|=(1UL<<(bit)))
#define bitClear(value,bit) ((value)&=~(1UL<<(bit)))
#define bitWrite(value,bit,on) ((on)?bitSet(value,bit):bitClear(value,bit))
#define lowByte(value) (uint8_t((value)&0xff))
#define highByte(value) (uint8_t((value)>>8))
#define digitalPinToInterrupt(pin) (pin)

typedef uint8_t byte;
typedef bool boolean;
typedef uint16_t word;
using std::abs;
template<class T,class U>constexpr std::common_type_t<T,U> min(const T& a,const U& b){return a<b?std::common_type_t<T,U>(a):std::common_type_t<T,U>(b);}
template<class T,class U>constexpr std::common_type_t<T,U> max(const T& a,const U& b){return a<b?std::common_type_t<T,U>(b):std::common_type_t<T,U>(a);}
template<class T,class U,class V>constexpr std::common_type_t<T,U,V> constrain(const T& x,const U& low,const V& high){return x<low?low:x>high?high:x;}
template<class T>constexpr T sq(const T& x){return x*x;}
constexpr double radians(double x){return x*DEG_TO_RAD;}
constexpr double degrees(double x){return x*RAD_TO_DEG;}
inline long map(long x,long a,long b,long c,long d){return b==a?c:(x-a)*(d-c)/(b-a)+c;}

inline bool isDigit(int c){return std::isdigit(c)!=0;}inline bool isAlpha(int c){return std::isalpha(c)!=0;}inline bool isSpace(int c){return std::isspace(c)!=0;}
inline char* dtostrf(double value,signed char width,unsigned char places,char* out){std::sprintf(out,"%*.*f",int(width),int(places),value);return out;}

unsigned long millis();
unsigned long micros();
void delay(unsigned long milliseconds);
void delayMicroseconds(unsigned int microseconds);
void yield();
void pinMode(int pin,int mode);
int digitalRead(int pin);
void digitalWrite(int pin,int value);
int analogRead(int pin);
void analogWrite(int pin,int value);
inline void analogReadResolution(int){}
inline void analogWriteResolution(int){}
inline void analogWriteFreq(uint32_t){}
inline void analogWriteRange(uint32_t){}
inline void tone(int,unsigned,unsigned long=0){}
inline void noTone(int){}
void attachInterrupt(int pin,void(*handler)(),int mode);
void detachInterrupt(int pin);
inline void interrupts(){}
inline void noInterrupts(){}
void randomSeed(unsigned long seed);
long random(long limit);
long random(long low,long high);

class String {
    std::string text_;
public:
    String()=default;
    String(const char* s):text_(s?s:""){}
    String(const std::string& s):text_(s){}
    explicit String(char c):text_(1,c){}
    explicit String(int v,int base=DEC);
    explicit String(unsigned v,int base=DEC);
    explicit String(long v,int base=DEC);
    explicit String(unsigned long v,int base=DEC);
    explicit String(long long v,int base=DEC);
    explicit String(unsigned long long v,int base=DEC);
    explicit String(unsigned char v,int base=DEC);
    explicit String(float v,int places=2);
    explicit String(double v,int places=2);
    const char* c_str()const{return text_.c_str();}
    unsigned length()const{return unsigned(text_.size());}
    bool isEmpty()const{return text_.empty();}
    bool reserve(unsigned n){text_.reserve(n);return true;}
    char charAt(unsigned i)const{return i<text_.size()?text_[i]:0;}
    void setCharAt(unsigned i,char c){if(i<text_.size())text_[i]=c;}
    char operator[](unsigned i)const{return charAt(i);}
    char& operator[](unsigned i){return text_[i];}
    template<class T>bool concat(const T& v){*this+=v;return true;}
    String& operator+=(const String& s){text_+=s.text_;return *this;}
    String& operator+=(const char* s){if(s)text_+=s;return *this;}
    String& operator+=(char c){text_+=c;return *this;}
    template<class T,class=std::enable_if_t<std::is_arithmetic_v<T>>>String& operator+=(T v){return *this+=String(v);}
    bool equals(const String& s)const{return text_==s.text_;}
    bool equalsIgnoreCase(const String& s)const;
    int compareTo(const String& s)const{return text_.compare(s.text_);}
    bool startsWith(const String& s)const{return text_.compare(0,s.text_.size(),s.text_)==0;}
    bool endsWith(const String& s)const{return text_.size()>=s.text_.size()&&text_.compare(text_.size()-s.text_.size(),s.text_.size(),s.text_)==0;}
    int indexOf(char c,unsigned from=0)const{auto i=text_.find(c,from);return i==std::string::npos?-1:int(i);}
    int indexOf(const String& s,unsigned from=0)const{auto i=text_.find(s.text_,from);return i==std::string::npos?-1:int(i);}
    int lastIndexOf(char c)const{auto i=text_.rfind(c);return i==std::string::npos?-1:int(i);}
    String substring(unsigned from)const{return from<text_.size()?String(text_.substr(from)):String();}
    String substring(unsigned from,unsigned to)const{if(from>to)std::swap(from,to);return from<text_.size()?String(text_.substr(from,to-from)):String();}
    void replace(const String& from,const String& to);
    void remove(unsigned i){if(i<text_.size())text_.erase(i);}
    void remove(unsigned i,unsigned n){if(i<text_.size())text_.erase(i,n);}
    void toLowerCase();
    void toUpperCase();
    void trim();
    long toInt()const{return std::strtol(text_.c_str(),nullptr,10);}
    float toFloat()const{return std::strtof(text_.c_str(),nullptr);}
    double toDouble()const{return std::strtod(text_.c_str(),nullptr);}
    void toCharArray(char* out,unsigned size,unsigned from=0)const;
    friend bool operator==(const String& a,const String& b){return a.text_==b.text_;}
    friend bool operator==(const String& a,const char* b){return a.text_==(b?b:"");}
    friend bool operator!=(const String& a,const String& b){return a.text_!=b.text_;}
    friend bool operator!=(const String& a,const char* b){return !(a==b);}
    friend bool operator<(const String& a,const String& b){return a.text_<b.text_;}
};
template<class T>String operator+(String a,const T& b){a+=b;return a;}
inline String operator+(const char* a,const String& b){String r(a);r+=b;return r;}

class Print;
class Printable {public:virtual ~Printable()=default;virtual size_t printTo(Print&)const=0;};
class Print {
public:
    virtual ~Print()=default;
    virtual size_t write(uint8_t value)=0;
    virtual size_t write(const uint8_t* data,size_t size){size_t n=0;while(n<size&&write(data[n]))++n;return n;}
    size_t write(const char* s){return s?write(reinterpret_cast<const uint8_t*>(s),std::strlen(s)):0;}
    size_t write(const char* s,size_t size){return write(reinterpret_cast<const uint8_t*>(s),size);}
    size_t print(const char* s){return write(s);}
    size_t print(const __FlashStringHelper* s){return write(reinterpret_cast<const char*>(s));}
    size_t print(const String& s){return write(s.c_str(),s.length());}
    size_t print(const Printable& v){return v.printTo(*this);}
    size_t print(char c){return write(uint8_t(c));}
    size_t print(unsigned char v,int base=DEC){return print((unsigned long)v,base);}
    size_t print(int v,int base=DEC){return print(long(v),base);}
    size_t print(unsigned v,int base=DEC){return print((unsigned long)v,base);}
    size_t print(long v,int base=DEC);
    size_t print(unsigned long v,int base=DEC);
    size_t print(long long v,int base=DEC);
    size_t print(unsigned long long v,int base=DEC);
    size_t print(double v,int places=2);
    size_t println(){return write("\r\n",2);}
    template<class...A>size_t println(const A&...a){size_t n=print(a...);return n+println();}
    size_t printf(const char* format,...);
    virtual void flush(){}
};
class Stream:public Print {
    unsigned long timeout_=1000;
    int timedRead();
public:
    virtual int available()=0;
    virtual int read()=0;
    virtual int peek()=0;
    void setTimeout(unsigned long milliseconds){timeout_=milliseconds;}
    size_t readBytes(char* out,size_t size);
    size_t readBytes(uint8_t* out,size_t size){return readBytes(reinterpret_cast<char*>(out),size);}
    size_t readBytesUntil(char end,char* out,size_t size);
    String readString();
    String readStringUntil(char end);
    long parseInt();
    float parseFloat();
};
// Port 0 is the USB serial monitor; the others are UARTs on pins. Text written to any port is shown in the serial monitor.
class HardwareSerial:public Stream {
    int port_,tx_=-1,rx_=-1;unsigned long baud_=0;
public:
    explicit HardwareSerial(int port):port_(port){}
    HardwareSerial(int port,int rx,int tx):port_(port),tx_(tx),rx_(rx){}
    void begin(unsigned long baud=115200,int=SERIAL_8N1,int rx=-1,int tx=-1);
    void end();
    bool setTX(int pin){tx_=pin;return true;}
    bool setRX(int pin){rx_=pin;return true;}
    bool setPinout(int tx,int rx){tx_=tx;rx_=rx;return true;}
    bool setFIFOSize(size_t);
    void setRxBufferSize(size_t n){setFIFOSize(n);}
    explicit operator bool()const{return true;}
    int available()override;
    int availableForWrite(){return 32;}
    int read()override;
    int peek()override;
    using Print::write;
    size_t write(uint8_t value)override{return write(&value,1);}
    size_t write(const uint8_t* data,size_t size)override;
    int port()const{return port_;}int tx()const{return tx_;}int rx()const{return rx_;}unsigned long baud()const{return baud_;}
};
using SerialUART=HardwareSerial;
extern HardwareSerial Serial,Serial1,Serial2,Serial3;

#include "polaris_board.h"
void setup();
void loop();
void setup1();
void loop1();
