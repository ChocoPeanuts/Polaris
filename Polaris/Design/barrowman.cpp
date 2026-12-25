#include "barrowman.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
namespace polaris {
namespace {
double number(const Data& d){return std::get<double>(d.value);}
double at(const Data::Object& d,const char* k){return number(d.at(k));}
std::string six(double x){std::ostringstream s;s<<std::setprecision(6)<<x;return s.str();}
void error(const char* code,const char* message,Data::Array args={}){throw BarrowmanError(code,message,args);}
using P=std::array<double,2>;
double orient(P a,P b,P c){return (b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]);}
bool touches(double v,P a,P b,P c){return v==0&&c[0]>=std::min(a[0],b[0])&&c[0]<=std::max(a[0],b[0])&&c[1]>=std::min(a[1],b[1])&&c[1]<=std::max(a[1],b[1]);}
void simple(const std::vector<P>& p){std::vector<P> v;for(size_t i=0;i<p.size();++i)if(p[i]!=p[(i+p.size()-1)%p.size()])v.push_back(p[i]);
 for(size_t i=0;i<v.size();++i)for(size_t j=i+2;j<v.size();++j){if(i==0&&j==v.size()-1)continue;
 auto a=v[i],b=v[(i+1)%v.size()],c=v[j],d=v[(j+1)%v.size()];double x=orient(a,b,c),y=orient(a,b,d),z=orient(c,d,a),w=orient(c,d,b);
 if((x*y<0&&z*w<0)||touches(x,a,b,c)||touches(y,a,b,d)||touches(z,c,d,a)||touches(w,c,d,b))error("Intersection","Self-intersecting fins are not supported.");}}
std::array<double,2> intersections(const std::vector<P>& p,double y){std::vector<double> xs;for(size_t i=0;i<p.size();++i){auto a=p[i],b=p[(i+1)%p.size()];if(std::min(a[1],b[1])<y&&y<std::max(a[1],b[1]))xs.push_back(a[0]+(y-a[1])*(b[0]-a[0])/(b[1]-a[1]));}
 if(xs.size()!=2)error("Intersection","Self-intersecting fins are not supported.");std::sort(xs.begin(),xs.end());return {xs[0],xs[1]};}
std::vector<double> heights(const std::vector<P>& p){std::vector<double> h;for(auto a:p)h.push_back(a[1]);std::sort(h.begin(),h.end());h.erase(std::unique(h.begin(),h.end()),h.end());return h;}
double sum(const std::vector<double>& v){long double s=0;for(double x:v)s+=x;return double(s);}
long double fraction(const BodyGeometry& g,long double u){u=std::clamp(u,0.L,1.L);long double v=(1-u)*(1+u);int shape=int(g[6]);
 if(shape==0)return 1-u;if(shape==3)return sqrtl(v);if(shape==2)return v;
 long double k=(g[1]/2)/g[2],h=(1-k)*(1+k),den=sqrtl(h*h+4*k*k*v)+h;return u==0?1:den>0?2*v/den:0;}
long double integral(const BodyGeometry& g,long double a,long double b,int n){long double total=0;
 for(int i=0;i<(n+1)/2;++i){long double x=cosl(pi*(i+.75L)/(n+.5L)),last,der;
 for(int iteration=0;iteration<32;++iteration){long double p0=1,p1=x;for(int j=2;j<=n;++j){long double p=((2*j-1)*x*p1-(j-1)*p0)/j;p0=p1;p1=p;}der=n*(x*p1-p0)/(x*x-1);last=x;x-=p1/der;if(fabsl(x-last)<=2e-16L)break;}
 long double w=2/((1-x*x)*der*der),u=(a+b)/2-x*(b-a)/2,v=(a+b)/2+x*(b-a)/2;
 total+=w*(fraction(g,u)*fraction(g,u)+fraction(g,v)*fraction(g,v));}
 return total*(b-a)/2;}
long double adaptive(const BodyGeometry& g,long double a,long double b,int depth){auto fine=integral(g,a,b,16),coarse=integral(g,a,b,8);if(depth>=24||fabsl(fine-coarse)<2e-15L*(b-a))return fine;
 return adaptive(g,a,(a+b)/2,depth+1)+adaptive(g,(a+b)/2,b,depth+1);}
}
// Mutual fin interference of a single fin set, as in OpenRocket's Barrowman FinSetCalc: up to four fins the N/2-scaled
// normal force has no correction; 5, 6, 7 and 8 fins are multiplied by 0.948, 0.913, 0.854 and 0.81. The fin-body factor
// 1+R/(s+R) is applied for every fin count, as there.
double fin_count_interference(double count){if(count<=4)return 1;if(count==5)return .948;if(count==6)return .913;if(count==7)return .854;return .81;}
// NACA TN 4197 flutter estimate in the form of Apogee Peak of Flight 291, at the design altitude's sound speed and pressure.
double flutter_velocity(double root,double tip,double span,double thickness,double young_gpa,double poisson,double altitude){
 double ar=2*span/(root+tip),shear=young_gpa*1e9/(2*(1+poisson));auto atm=atmosphere(altitude);
 return atm[3]*std::sqrt(shear/(1.337*std::pow(ar,3)*atm[1]*(tip/root+1)/(2*(ar+2)*std::pow(thickness/root,3))));}
double nose_fraction(const BodyGeometry& g,double u){return double(fraction(g,u));}
std::array<double,6> root_attachment(const BodyGeometry& g,double root,double rear){double shoulder=g[3],slope=shoulder?(g[1]-g[4])/(2*shoulder):0,factor=std::hypot(1.,slope);
 double cone=std::min(root,std::max(0.,shoulder-rear)*factor),x=rear+cone/factor+(root-cone);
 return {x,g[1]/2-slope*std::max(0.,shoulder-x),rear,g[1]/2-slope*std::max(0.,shoulder-rear),shoulder,slope};}
FinNumbers calculate_fin(const BodyGeometry& g,const FinParameters& p,double thick,double density){for(double v:p)if(!std::isfinite(v))error("FinDimensions","Invalid fin dimensions or material. Root chord and span must be positive.");
 double root=p[0],tip=p[1],leading=p[2],span=p[3],offset=p[4];if(root<=0||tip<0||span<=0||!std::isfinite(thick)||thick<=0||!std::isfinite(density)||density<0)error("FinDimensions","Invalid fin dimensions or material. Root chord and span must be positive.");
 auto r=root_attachment(g,root,offset);double x=r[0],front=r[1],rear=r[2],rr=r[3],shoulder=r[4],slope=r[5],tr=rr+span;
 if(tr<=front)error("Span","Trailing span {0} mm must exceed root radial difference {1} mm.",{six(span*1000),six((front-rr)*1000)});
 double projected=x-rear,trailing=leading+tip-projected,scale=std::max({std::abs(leading),std::abs(tip),std::abs(projected),std::abs(rear),std::abs(x)});
 if(std::abs(trailing)<=16*(std::nextafter(scale,INFINITY)-scale))trailing=0;
 double angle=std::atan2(span,-trailing)*180/pi,area,chordmean,cg,cp;
 std::vector<P> poly={{x,front},{x-leading,tr},{x-leading-tip,tr},{rear,rr}};
 if(rear<shoulder&&shoulder<x&&slope)poly.push_back({shoulder,g[1]/2});
 if(front==rr){double cs=projected+tip;area=cs*span/2;chordmean=2*(projected*projected+projected*tip+tip*tip)/(3*cs);
 double sweep=leading*(projected+2*tip)/(3*cs);cg=x-sweep-chordmean/2;cp=x-sweep-chordmean/4;
 }else{simple(poly);std::vector<P> local;for(auto a:poly)local.push_back({a[0]-x,a[1]-rr});std::vector<double> cross,mom;
 for(size_t i=0;i<local.size();++i){auto a=local[i],b=local[(i+1)%local.size()];double c=a[0]*b[1]-b[0]*a[1];cross.push_back(c);mom.push_back((a[0]+b[0])*c);}
 double twice=sum(cross);if(std::abs(twice)<1e-14)error("Area","Fin area is zero.");area=std::abs(twice)/2;cg=x+sum(mom)/(3*twice);
 auto h=heights(local);std::vector<double> load,chords;for(size_t i=1;i<h.size();++i)for(double node:{-1/std::sqrt(3.),1/std::sqrt(3.)}){
 double y=(h[i-1]+h[i])/2+node*(h[i]-h[i-1])/2;auto xs=intersections(local,y);double chord=xs[1]-xs[0];load.push_back((xs[1]-.25*chord)*chord*(h[i]-h[i-1])/2);chords.push_back(chord*chord*(h[i]-h[i-1])/2);}
 cp=x+sum(load)/area;chordmean=sum(chords)/area;}
 double eff=2*area/(projected+tip),rad=(front+rr)/2,mid=std::hypot(eff,leading+(tip-projected)/2);
 double cna=4*g[5]*(eff/g[1])*(eff/g[1])/(1+std::hypot(1.,2*mid/(projected+tip)));cna*=(1+rad/(rad+eff))*fin_count_interference(g[5]);
 return {{root,tip,leading,trailing,span,offset,angle,std::atan2(tr-front,leading)*180/pi,projected,front-rr,eff,area,chordmean,
 g[5]*area*thick*density,area*thick*density,thick,cg,cp,cna},poly};
}
Data::Object fin_data(const FinNumbers& f){const char* names[]={"root_chord_m","tip_chord_m","leading_edge_chord_m","trailing_edge_axial_m","span_m","offset_tail_m","sweep_deg","leading_edge_sweep_deg","root_axial_m","root_drop_m","effective_span_m","area_one_m2","mean_aerodynamic_chord_m","mass_kg","mass_one_kg","thickness_m","cg_tail_m","cp_tail_m","cna"};
 Data::Object r;for(size_t i=0;i<19;++i)r[names[i]]=f.values[i];Data::Array poly;for(auto p:f.polygon)poly.emplace_back(Data::Array{p[0],p[1]});r["polygon_tail_m"]=poly;
 r["sweep_reference"]="trailing_edge_from_forward_horizontal";r["trailing_edge_sweep_deg"]=f.values[6];r["aero_method"]="equal_area_barrowman_with_strip_cp";return r;}
double fin_cp_radius(const FinNumbers& f){const auto& q=f.polygon;double twice=0,moment=0;for(size_t i=0;i<q.size();++i){auto a=q[i],b=q[(i+1)%q.size()];double c=a[0]*b[1]-b[0]*a[1];twice+=c;moment+=(a[1]+b[1])*c;}return moment/(3*twice);}
double fin_skin_friction(double re,double mach){constexpr double tr=500000.;if(re<=tr)return 1.328/std::sqrt(re);double correction=tr*(1/std::pow(3.46*std::log10(tr)-5.6,2)-1.328/std::sqrt(tr));
 return (1/std::pow(3.46*std::log10(re)-5.6,2)-correction/re)*(1-.09*mach*mach)+1.328/std::sqrt(tr)*.09*mach*mach*tr/re;}
namespace {
std::array<double,11> drag_numbers(const BodyGeometry& g,double area,double span,double chord,double cna,double speed,double nu,double q,double mach){double re=speed*chord/nu;
 if(re<1e4||re>1e9)error("DragReynolds","Fin drag screening requires chord Reynolds number 10000..1e9; this shape gives {0:.6g}.",{re});
 double friction=fin_skin_friction(re,mach),reference=pi*g[1]*g[1]/4,cf=friction*2*g[5]*area/reference,ci=cna*cna*std::pow(10*pi/180,2)/3*reference/(g[5]*pi*span*span);
 return {cf,ci,cf+ci,cf+3*ci,q*reference*(cf+ci),q*reference*(cf+3*ci),re,friction,chord,2*span*span/area,reference};
}}
std::array<double,11> fin_drag(const BodyGeometry& g,const FinNumbers& f,double speed,double nu,double q,double mach){const auto& v=f.values;return drag_numbers(g,v[11],v[10],v[12],v[18],speed,nu,q,mach);}
Data::Object fin_drag(const BodyGeometry& g,const Data::Object& f,double speed,double nu,double q,double mach){auto values=drag_numbers(g,at(f,"area_one_m2"),at(f,"effective_span_m"),at(f,"mean_aerodynamic_chord_m"),at(f,"cna"),speed,nu,q,mach);const char* names[]={"cd_friction","cd_induced_mean","cd_mean","cd_max","drag_force_mean_n","drag_force_max_n","reynolds","skin_friction_coefficient","mean_aerodynamic_chord_m","mirrored_aspect_ratio","reference_area_m2"};Data::Object result;for(size_t i=0;i<values.size();++i)result[names[i]]=values[i];return result;
}
}
