#include "SD.h"
#include "polaris_sil.hpp"
using namespace polaris_board;

SDClass SD;
static std::string card_name(const String& name){std::string s=name.c_str();while(!s.empty()&&(s[0]=='/'||s[0]=='.'))s.erase(0,1);return s;}
File::File(std::string name,bool writable,bool at_end):name_(std::move(name)),writable_(writable){if(writable&&!card_file(name_))card_write(name_,"");at_=at_end?size():0;}
size_t File::size()const{auto* data=card_file(name_);return data?data->size():0;}
size_t File::write(const uint8_t* data,size_t size){if(name_.empty()||!writable_||!card_answers())return 0;card_write(name_,{reinterpret_cast<const char*>(data),size},true);at_=this->size();return size;}
int File::peek(){if(!card_answers())return -1;auto* data=card_file(name_);return !data||at_>=data->size()?-1:uint8_t((*data)[at_]);}
int File::read(){int c=peek();if(c>=0)++at_;return c;}
int File::read(void* out,size_t size){size_t n=0;for(int c;n<size&&(c=read())>=0;)static_cast<uint8_t*>(out)[n++]=uint8_t(c);return int(n);}
bool File::seek(size_t position){if(position>size())return false;at_=position;return true;}
bool SDClass::begin(int cs){return begin(cs,SPI);}
bool SDClass::begin(int cs,SPIClass& spi){return ready_=card_begin({spi.bus(),spi.miso(),spi.mosi(),spi.sck()},cs);}
bool SDClass::exists(const String& name){return ready_&&card_answers()&&card_file(card_name(name));}
File SDClass::open(const String& name,int mode){auto file=card_name(name);if(!ready_||!card_answers()||file.empty()||(mode==FILE_READ&&!card_file(file)))return {};return File(file,mode!=FILE_READ,mode!=FILE_READ);}
File SDClass::open(const String& name,const char* mode){bool read_only=!mode||(mode[0]=='r'&&!mode[1]);if(ready_&&card_answers()&&mode&&mode[0]=='w')card_write(card_name(name),"");return open(name,read_only?FILE_READ:FILE_WRITE);}
bool SDClass::remove(const String& name){return ready_&&card_answers()&&card_remove(card_name(name));}
