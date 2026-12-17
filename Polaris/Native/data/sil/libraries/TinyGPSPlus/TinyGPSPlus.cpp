#include "TinyGPSPlus.h"
#include <vector>
bool TinyGPSPlus::encode(char c){++chars_;if(c=='$'){line_="$";return false;}if(line_.empty())return false;if(c!='\r'&&c!='\n'){if(line_.size()>120)line_.clear();else line_+=c;return false;}bool result=accept();line_.clear();return result;}
bool TinyGPSPlus::accept(){
    auto star=line_.find('*');if(star==std::string::npos||star+2>=line_.size())return false;unsigned sum=0;for(size_t i=1;i<star;++i)sum^=static_cast<unsigned char>(line_[i]);
    if(std::strtoul(line_.substr(star+1,2).c_str(),nullptr,16)!=sum){++failed_;return false;}++passed_;std::vector<std::string> f;std::string item;for(size_t i=1;i<=star;++i){if(i==star||line_[i]==','){f.push_back(item);item.clear();}else item+=line_[i];}
    if(f[0].size()!=5)return false;auto type=f[0].substr(2);auto number=[&](size_t i){return i<f.size()?std::strtod(f[i].c_str(),nullptr):0.;};auto filled=[&](size_t i){return i<f.size()&&!f[i].empty();};
    auto angle=[&](size_t i){double v=number(i),whole=std::floor(v/100);double result=whole+(v-whole*100)/60;return f[i+1]=="S"||f[i+1]=="W"?-result:result;};auto set_time=[&]{if(filled(1)){time.raw=uint32_t(std::lround(number(1)*100));time.commit();}};
    if(type=="GGA"&&f.size()>9){bool fix=number(6)>0;set_time();if(fix&&filled(2)&&filled(4)){location.latitude=angle(2);location.longitude=angle(4);location.commit();++fixed_;}satellites.number=uint32_t(number(7));satellites.commit();if(filled(8)){hdop.number=number(8);hdop.commit();}if(fix&&filled(9)){altitude.number=number(9);altitude.commit();}return true;}
    if(type=="RMC"&&f.size()>9){bool fix=f[2]=="A";set_time();if(filled(9)){date.raw=uint32_t(number(9));date.commit();}if(fix){location.latitude=angle(3);location.longitude=angle(5);location.commit();++fixed_;speed.number=number(7);speed.commit();if(filled(8)){course.number=number(8);course.commit();}}return true;}
    return false;
}
double TinyGPSPlus::distanceBetween(double a,double b,double c,double d){double p=radians(a),q=radians(c),x=std::sin((q-p)/2),y=std::sin(radians(d-b)/2);return 2*6372795*std::asin(std::sqrt(std::min(1.,x*x+std::cos(p)*std::cos(q)*y*y)));}
double TinyGPSPlus::courseTo(double a,double b,double c,double d){double p=radians(a),q=radians(c),l=radians(d-b),angle=degrees(std::atan2(std::sin(l)*std::cos(q),std::cos(p)*std::sin(q)-std::sin(p)*std::cos(q)*std::cos(l)));return angle<0?angle+360:angle;}
