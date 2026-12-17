#pragma once
#include "Arduino.h"
#define _GPS_MPH_PER_KNOT 1.15077945
#define _GPS_MPS_PER_KNOT 0.51444444
#define _GPS_KMPH_PER_KNOT 1.852
// NMEA reader with the interface of the TinyGPSPlus library (GGA and RMC sentences).
class TinyGPSPlus {
    struct Item {
        bool valid=false,updated=false;unsigned long at=0;
        void commit(){valid=updated=true;at=millis();}
        bool isValid()const{return valid;}bool isUpdated()const{return updated;}
        uint32_t age()const{return valid?uint32_t(millis()-at):0xffffffffu;}
    };
    struct Decimal:Item {double number=0;int32_t value(){updated=false;return int32_t(std::lround(number*100));}double take(){updated=false;return number;}};
    struct Location:Item {double latitude=0,longitude=0;double lat(){updated=false;return latitude;}double lng(){updated=false;return longitude;}};
    struct Packed:Item {uint32_t raw=0;uint32_t value(){updated=false;return raw;}protected:uint32_t part(uint32_t divisor,uint32_t modulus){updated=false;return raw/divisor%modulus;}};
    struct Date:Packed {uint16_t year(){return uint16_t(part(1,100)+2000);}uint8_t month(){return uint8_t(part(100,100));}uint8_t day(){return uint8_t(part(10000,100));}};
    struct Time:Packed {uint8_t hour(){return uint8_t(part(1000000,100));}uint8_t minute(){return uint8_t(part(10000,100));}uint8_t second(){return uint8_t(part(100,100));}uint8_t centisecond(){return uint8_t(part(1,100));}};
    struct Speed:Decimal {double knots(){return take();}double mph(){return take()*_GPS_MPH_PER_KNOT;}double mps(){return take()*_GPS_MPS_PER_KNOT;}double kmph(){return take()*_GPS_KMPH_PER_KNOT;}};
    struct Course:Decimal {double deg(){return take();}};
    struct Altitude:Decimal {double meters(){return take();}double kilometers(){return take()*.001;}double feet(){return take()/.3048;}double miles(){return take()/1609.344;}};
    struct Hdop:Decimal {double hdop(){return take();}};
    struct Integer:Item {uint32_t number=0;uint32_t value(){updated=false;return number;}};
    std::string line_;uint32_t chars_=0,passed_=0,failed_=0,fixed_=0;
    bool accept();
public:
    Location location;Date date;Time time;Speed speed;Course course;Altitude altitude;Integer satellites;Hdop hdop;
    bool encode(char c);
    TinyGPSPlus& operator<<(char c){encode(c);return *this;}
    uint32_t charsProcessed()const{return chars_;}
    uint32_t sentencesWithFix()const{return fixed_;}
    uint32_t failedChecksum()const{return failed_;}
    uint32_t passedChecksum()const{return passed_;}
    static double distanceBetween(double lat1,double lng1,double lat2,double lng2);
    static double courseTo(double lat1,double lng1,double lat2,double lng2);
};
