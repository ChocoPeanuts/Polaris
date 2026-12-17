#include "Simulation/geomagnetic.hpp"
#include <fstream>
#include <sstream>
#include <cmath>
#include <regex>
namespace polaris::app {
namespace {
double decimal_year(std::string text){
    std::smatch match;
    static const std::regex format(R"(^\s*([0-9]{4})[-/]([0-9]{1,2})[-/]([0-9]{1,2})(?:[ T]([0-9]{1,2}):([0-9]{1,2})(?::([0-9]{1,2}(?:\.[0-9]+)?))?(?:Z|[+-]([0-9]{2}):([0-9]{2}))?)?\s*$)");
    if(!std::regex_match(text,match,format))throw std::invalid_argument("Invalid WMM2025 date/time syntax");
    if(match[7].matched&&(std::stoi(match[7])>23||std::stoi(match[8])>59))throw std::invalid_argument("Invalid date/time timezone");
    if(!match[4].matched)text=match[1].str()+"-"+match[2].str()+"-"+match[3].str()+" 00:00";
    else text=match[1].str()+"-"+match[2].str()+"-"+match[3].str()+" "+match[4].str()+":"+match[5].str()+(match[6].matched?":"+match[6].str():std::string{});
    for(auto& c:text)if(c=='/'||c=='T')c=c=='/'?'-':' ';
    int year,month,day,hour,minute;double seconds=0;char sep1,sep2,sep3;
    std::istringstream s(text);s>>year>>sep1>>month>>sep2>>day>>hour>>sep3>>minute;
    if(!s||sep1!='-'||sep2!='-'||sep3!=':'||year<2025||year>2029||month<1||month>12||hour<0||hour>23||minute<0||minute>59)throw std::invalid_argument("Invalid WMM2025 date/time");
    if(s.peek()==':'){s.get();s>>seconds;if(!s||seconds<0||seconds>=60)throw std::invalid_argument("Invalid seconds");}
    bool leap=year%4==0&&(year%100!=0||year%400==0);int lengths[]={31,leap?29:28,31,30,31,30,31,31,30,31,30,31};
    if(day<1||day>lengths[month-1])throw std::invalid_argument("Invalid calendar day");int days=day-1;for(int i=0;i<month-1;++i)days+=lengths[i];
    return year+(days*86400.+hour*3600.+minute*60.+seconds)/((leap?366.:365.)*86400.);
}
}
Json magnetic_field(const std::filesystem::path& path,double lat,double lon,double height,const std::string& datetime){
    if(!std::isfinite(lat)||!std::isfinite(lon)||!std::isfinite(height)||lat< -90||lat>90||lon< -180||lon>180||height< -1000||height>850000)throw std::invalid_argument("WMM coordinate outside domain");
    double year=decimal_year(datetime),epoch;std::string model,date;std::ifstream f(path);if(!f)throw std::runtime_error("WMM coefficients unavailable");f>>epoch>>model>>date;
    constexpr int z=13;double c[z][z]{},cd[z][z]{},k[z][z]{},sn[z*z]{};int count=0;std::string line;std::getline(f,line);
    while(std::getline(f,line)){std::istringstream row(line);int n,m;double g,h,gd,hd;row>>n;if(n==999999999||n==9999)break;row>>m>>g>>h>>gd>>hd;if(!row)continue;
        if(n<1||n>12||m<0||m>n)throw std::invalid_argument("Invalid WMM coefficient degree");c[m][n]=g;cd[m][n]=gd;if(m){c[n][m-1]=h;cd[n][m-1]=hd;}++count;
    }
    if(epoch!=2025||model!="WMM-2025"||count!=90)throw std::invalid_argument("Invalid WMM2025 coefficient set");
    sn[0]=1;for(int n=1;n<z;++n){sn[n]=sn[n-1]*(2*n-1)/n;double j=2;
        for(int m=0;m<=n;++m){k[m][n]=((n-1.)*(n-1.)-m*m)/((2*n-1.)*(2*n-3.));if(m){int idx=n+m*z;sn[idx]=sn[n+(m-1)*z]*std::sqrt(((n-m+1.)*j)/(n+m));j=1;c[n][m-1]*=sn[idx];cd[n][m-1]*=sn[idx];}c[m][n]*=sn[n+m*z];cd[m][n]*=sn[n+m*z];}}
    double alt=height/1000.,a=6378.137,b=6356.7523142,re=6371.2,a2=a*a,b2=b*b,c2=a2-b2,a4=a2*a2,b4=b2*b2,c4=a4-b4;
    double sr=std::sin(lat*(pi/180)),cr=std::cos(lat*(pi/180)),sl=std::sin(lon*(pi/180)),cl=std::cos(lon*(pi/180));
    double q=std::sqrt(a2-c2*sr*sr),q1=alt*q,ratio=(q1+a2)/(q1+b2),q2=ratio*ratio,ct=sr/std::sqrt(q2*cr*cr+sr*sr),st=std::sqrt(std::max(0.,1-ct*ct));
    double r=std::sqrt(alt*alt+2*q1+(a4-c4*sr*sr)/(q*q)),d=std::sqrt(a2*cr*cr+b2*sr*sr),ca=(alt+d)/r,sa=c2*cr*sr/(r*d);
    double sp[z]{},cp[z]{},pp[z]{},p[z][z]{},dp[z][z]{},tc[z][z]{};cp[0]=pp[0]=p[0][0]=1;sp[1]=sl;cp[1]=cl;
    double ar=(re/r)*(re/r),br=0,bt=0,bp=0,bpp=0,dt=year-epoch;
    for(int n=1;n<z;++n){ar*=re/r;for(int m=0;m<=n;++m){
        if(n==m){p[m][n]=st*p[m-1][n-1];dp[m][n]=st*dp[m-1][n-1]+ct*p[m-1][n-1];}
        else if(n==1&&m==0){p[m][n]=ct*p[m][n-1];dp[m][n]=ct*dp[m][n-1]-st*p[m][n-1];}
        else{p[m][n]=ct*p[m][n-1]-(m<=n-2?k[m][n]*p[m][n-2]:0);dp[m][n]=ct*dp[m][n-1]-st*p[m][n-1]-(m<=n-2?k[m][n]*dp[m][n-2]:0);}
        if(m>1){sp[m]=sp[1]*cp[m-1]+cp[1]*sp[m-1];cp[m]=cp[1]*cp[m-1]-sp[1]*sp[m-1];}
        tc[m][n]=c[m][n]+dt*cd[m][n];if(m)tc[n][m-1]=c[n][m-1]+dt*cd[n][m-1];
        double par=ar*p[m][n],t1=tc[m][n]*cp[m]+(m?tc[n][m-1]*sp[m]:0),t2=tc[m][n]*sp[m]-(m?tc[n][m-1]*cp[m]:0);
        bt-=ar*t1*dp[m][n];bp+=m*t2*par;br+=(n+1.)*t1*par;if(st==0&&m==1){pp[n]=n==1?pp[n-1]:ct*pp[n-1]-k[m][n]*pp[n-2];bpp+=m*t2*ar*pp[n];}
    }}
    bp=st==0?bpp:bp/st;double x=-bt*ca-br*sa,y=bp,vertical=bt*sa-br*ca,horizontal=std::hypot(x,y);
    return {{"model",model},{"epoch",epoch},{"decimal_year",year},{"declination_deg",std::atan2(y,x)*(180/pi)},
        {"north_intensity_nt",x},{"east_intensity_nt",y},{"vertical_intensity_nt",vertical},{"horizontal_intensity_nt",horizontal},{"total_intensity_nt",std::hypot(horizontal,vertical)}};
}
}
