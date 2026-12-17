#include "SoftwareSerial.h"
int SoftwareSerial::next(){static int id=10;return id++;}
