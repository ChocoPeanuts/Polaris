#include "Design/export.hpp"
#include "Design/barrowman.hpp"
#include <QPainter>
namespace polaris::desktop {
QSize design_picture_size(bool barrowman,bool detail){return barrowman?(detail?QSize(2106,1494):QSize(1980,720)):QSize(1500,1050);}
namespace {
// Pictures paint in their logical canvas (design_picture_size); design_picture scales the painter to any pixel size.
void paint_barrowman(QPainter& p,const Json& result,bool detail){
    const auto& fin=result.at("best").at("fin");const auto& g=result.at("geometry");const QSize image=design_picture_size(true,detail);QFont font("DejaVu Sans");font.setPixelSize(25);p.setFont(font);p.setPen(QPen(Qt::black,1.75));
    auto number=[](double value){if(std::abs(value)<.0005)value=0;auto text=QString::number(value,'f',3);while(text.endsWith('0'))text.chop(1);if(text.endsWith('.'))text.chop(1);return text;};
    auto label=[&](QPointF at,const QString& text,bool vertical=false,Qt::Alignment align=Qt::AlignHCenter|Qt::AlignBottom){p.save();p.translate(at);if(vertical)p.rotate(-90);auto box=QFontMetricsF(p.font()).boundingRect(text).adjusted(-3,-2,3,2);double x=align&Qt::AlignLeft?0:align&Qt::AlignRight?-box.width():-box.width()/2;double y=align&Qt::AlignVCenter?-box.height()/2:align&Qt::AlignTop?0:-box.height();QRectF rect(x,y,box.width(),box.height());p.fillRect(rect,Qt::white);p.setPen(Qt::black);p.drawText(rect,Qt::AlignCenter,text);p.restore();};
    auto arrow=[&](QPointF a,QPointF b,bool both=true){p.setPen(QPen(Qt::black,1.75));p.drawLine(a,b);auto tip=[&](QPointF end,QPointF other){auto d=other-end;double length=std::hypot(d.x(),d.y());if(length<1e-8)return;d/=length;QPointF normal(-d.y(),d.x());p.drawLine(end,end+d*10+normal*3.5);p.drawLine(end,end+d*10-normal*3.5);};tip(a,b);if(both)tip(b,a);};
    if(detail){
        std::vector<QPointF> polygon;double origin=fin.at("polygon_tail_m")[0][0],base=fin.at("polygon_tail_m")[3][1];
        for(const auto& v:fin.at("polygon_tail_m"))polygon.emplace_back((origin-v[0].get<double>())*1000,(v[1].get<double>()-base)*1000);
        double root=fin.at("root_chord_m").get<double>()*1000,tip=fin.at("tip_chord_m").get<double>()*1000,lead=fin.at("leading_edge_chord_m").get<double>()*1000,span=fin.at("span_m").get<double>()*1000,thickness=fin.at("thickness_m").get<double>()*1000;
        if(!std::isfinite(root+tip+lead+span+thickness)||root<=0||span<=0||thickness<=0||tip<0)throw std::invalid_argument("Invalid fin blueprint dimensions");
        double left=0,right=0;for(auto q:polygon){left=std::min(left,q.x());right=std::max(right,q.x());}double axial=polygon[3].x(),drop=polygon[0].y(),gap=.1*std::max({right-left,span,10.}),bottom=-5.6*gap-thickness;
        double xmin=left-.8*gap,xmax=right+3.6*gap,ymin=bottom-1.2*gap,ymax=span+4.2*gap;QRectF area(image.width()*.06,image.height()*.06,image.width()*.88,image.height()*.88);double scale=std::min(area.width()/(xmax-xmin),area.height()/(ymax-ymin));
        auto map=[&](double x,double y){return area.center()+QPointF((x-(xmin+xmax)/2)*scale,((ymin+ymax)/2-y)*scale);};
        auto line=[&](double x1,double y1,double x2,double y2){p.setPen(QPen(Qt::black,1.5));p.drawLine(map(x1,y1),map(x2,y2));};
        QPolygonF shape;for(auto q:polygon)shape<<map(q.x(),q.y());p.setBrush(Qt::NoBrush);p.setPen(QPen(Qt::black,3.5));p.drawPolygon(shape);p.setPen(QPen(Qt::black,3));p.drawRect(QRectF(map(left,bottom+thickness),map(right,bottom)));
        for(double x:{0.,axial})if(left<x&&x<right){p.setPen(QPen(Qt::black,1.5,Qt::DashLine));p.drawLine(map(x,bottom),map(x,bottom+thickness));}
        auto dimension=[&](double value){return number(value)+" mm";};
        auto horizontal=[&](double x1,double x2,double y1,double y2,double y,const QString& text){if(std::abs(x2-x1)<1e-9)return;line(x1,y1,x1,y+(y>=y1?1:-1)*gap*.12);line(x2,y2,x2,y+(y>=y2?1:-1)*gap*.12);arrow(map(x1,y),map(x2,y));label(map((x1+x2)/2,y+gap*.1),text);};
        horizontal(0,axial,drop,0,-3*gap,dimension(axial));
        if(drop>1e-9){auto path=polygon;path.push_back(polygon[0]);for(size_t i=3;i+1<path.size();++i){auto a=path[i],b=path[i+1],delta=b-a;double length=std::hypot(delta.x(),delta.y());if(length<=1e-9)continue;QPointF normal(-delta.y()/length,delta.x()/length);auto start=a+normal*gap*.6,end=b+normal*gap*.6;line(a.x(),a.y(),start.x(),start.y());line(b.x(),b.y(),end.x(),end.y());arrow(map(start.x(),start.y()),map(end.x(),end.y()));auto mid=(start+end)/2;label(map(mid.x(),mid.y()),dimension(length));}double xd=left-gap*.45;for(double y:{0.,drop})line(xd,y,0,y);arrow(map(xd,0),map(xd,drop));label(map(xd-gap*.12,drop/2),dimension(drop),true);}
        horizontal(lead,lead+tip,span,span,span+gap,dimension(tip));horizontal(0,lead,drop,span,span+gap,dimension(lead));horizontal(axial,lead+tip,0,span,-4*gap,dimension(lead+tip-axial));
        double xd=right+gap;line(axial,0,xd+gap*.12,0);line(lead+tip,span,xd+gap*.12,span);arrow(map(xd,0),map(xd,span));label(map(xd+gap*.16,span/2),dimension(span),true);
        for(auto pair:{std::pair<double,double>{bottom,-1},{bottom+thickness,1}}){line(right,pair.first,xd+gap*.12,pair.first);arrow(map(xd,pair.first),map(xd,pair.first+pair.second*gap*.65),false);}label(map(xd+gap*.2,bottom+thickness/2),dimension(thickness),false,Qt::AlignLeft|Qt::AlignVCenter);
    }else{
        double length=g.at("length"),diameter=g.at("diameter");std::array<std::string,4> names={"cone","ogive","parabolic","ellipse"};auto nose=g.at("nose_shape").get<std::string>();BodyGeometry body={length,diameter,g.at("nose_length"),g.at("tail_length"),g.at("tail_diameter"),g.at("fin_count"),double(std::find(names.begin(),names.end(),nose)-names.begin())};
        QRectF area(180,80,1740,510);double xmin=-length*50,xmax=length*1050,half=diameter*500;std::vector<Json> sets={fin.at("polygon_tail_m")};if(result.contains("upper_fins"))sets.push_back(result.at("upper_fins").at("polygon_tail_m"));for(const auto& set:sets)for(const auto& q:set)half=std::max(half,q[1].get<double>()*1000);half=std::max(half*1.15,(xmax-xmin)*area.height()/area.width()/2);double scale=std::min(area.width()/(xmax-xmin),area.height()/(2*half));auto map=[&](double x,double y){return area.center()+QPointF((x-(xmin+xmax)/2)*scale,-y*scale);};
        auto ticks=[](double raw){double power=std::pow(10.,std::floor(std::log10(raw))),ratio=raw/power;return (ratio<1.5?1:ratio<3?2:ratio<7?5:10)*power;};double step=ticks((xmax-xmin)/8);
        font.setPixelSize(22);p.setFont(font);for(double x=std::ceil(xmin/step)*step;x<=xmax;x+=step){p.setPen(QPen(QColor("#dddddd"),1));p.drawLine(map(x,-half),map(x,half));label(map(x,-half)+QPointF(0,14),number(x),false,Qt::AlignHCenter|Qt::AlignTop);}double ys=ticks(half/3);for(double y=std::ceil(-half/ys)*ys;y<=half;y+=ys){p.setPen(QPen(QColor("#dddddd"),1));p.drawLine(map(xmin,y),map(xmax,y));label(map(xmin,y)+QPointF(-15,0),number(y),false,Qt::AlignRight|Qt::AlignVCenter);}
        QPolygonF upper;for(size_t i=0;i<=160;++i){double u=1-double(i)/160,x=length-body[2]*i/160;upper<<QPointF(x*1000,diameter*500*nose_fraction(body,u));}upper<<QPointF(body[3]*1000,diameter*500)<<QPointF(0,(body[3]?body[4]:diameter)*500);QPolygonF outline;for(auto q:upper)outline<<map(q.x(),q.y());for(int i=upper.size()-1;i>=0;--i)outline<<map(upper[i].x(),-upper[i].y());p.setPen(QPen(Qt::black,2.5));p.setBrush(QColor("#dce5ee"));p.drawPolygon(outline);p.setBrush(QColor("#82aecf"));for(const auto& set:sets)for(double sign:{1.,-1.}){QPolygonF shape;for(const auto& q:set)shape<<map(q[0].get<double>()*1000,sign*q[1].get<double>()*1000);p.drawPolygon(shape);}
        auto cg=map(result.at("best").at("configuration").at("cg_tail_m").get<double>()*1000,0),cp=map(result.at("best").at("aerodynamics").at("cp_tail_m").get<double>()*1000,0);p.setPen(QPen(QColor("green"),2));p.setBrush(QColor("green"));p.drawEllipse(cg,7,7);auto cross=[&](QPointF q){p.setPen(QPen(Qt::red,3));p.drawLine(q-QPointF(7,7),q+QPointF(7,7));p.drawLine(q+QPointF(-7,7),q+QPointF(7,-7));};cross(cp);p.setBrush(Qt::NoBrush);p.setPen(QPen(Qt::black,1.5));p.drawRect(area);
        font.setPixelSize(28);p.setFont(font);label({image.width()/2.,48},"Barrowman preliminary design"+(result.value("success",false)?QString{}:QString(" — constraint failure")));label({area.center().x(),690},"Distance from tail [mm]");label({48,area.center().y()},"Radius / span [mm]",true,Qt::AlignHCenter|Qt::AlignVCenter);
        QRectF legend(area.right()-460,area.top()+15,445,112);p.fillRect(legend,Qt::white);p.setPen(QColor("#aaaaaa"));p.drawRect(legend);font.setPixelSize(20);p.setFont(font);p.setPen(Qt::black);p.setBrush(QColor("#dce5ee"));p.drawRect(QRectF(legend.left()+12,legend.top()+12,30,20));p.drawText(QPointF(legend.left()+55,legend.top()+29),"Body (nose and tail included)");p.setPen(QColor("green"));p.setBrush(QColor("green"));p.drawEllipse(QPointF(legend.left()+28,legend.top()+58),6,6);p.setPen(Qt::black);p.drawText(QPointF(legend.left()+55,legend.top()+66),"CG (with fins)");cross({legend.left()+28,legend.top()+90});p.setPen(Qt::black);p.drawText(QPointF(legend.left()+55,legend.top()+98),"CP");
    }return;
}
}
namespace {
double value(const Json& result,const char* key){return result.value(key,Json(NAN)).is_number()?result.at(key).get<double>():NAN;}
QString mm(double metres){return QString::number(metres*1000,'f',1)+" mm";}
QPolygonF cross_outline(QPointF centre,double w,double l){QPolygonF shape;for(auto [x,y]:std::initializer_list<std::pair<double,double>>{{-w,-l},{w,-l},{w,-w},{l,-w},{l,w},{w,w},{w,l},{-w,l},{-w,w},{-l,w},{-l,-w},{-w,-w}})shape<<centre+QPointF(x,y);return shape;}
// Overview: plan form plus the key design values. Detail: one true-shape pattern (no seam allowance).
void paint_parachute(QPainter& p,const Json& result,bool detail){
    const QSize image=design_picture_size(false,detail);
    QFont font("Segoe UI",14);p.setFont(font);p.setPen(Qt::black);
    auto text=[&](const QRectF& rect,const QString& label,int flags=Qt::AlignCenter){p.drawText(rect,flags|Qt::TextWordWrap,label);};
    const auto type=QString::fromStdString(result.value("canopy_type",std::string{}));const bool cross=type=="Cross",hemisphere=type=="Hemispherical";
    auto arrow=[&](QPointF a,QPointF b,const QString& label,bool vertical=false){p.setPen(QPen(Qt::black,1.5));p.drawLine(a,b);for(auto [end,other]:{std::pair{a,b},std::pair{b,a}}){auto d=other-end;double l=std::hypot(d.x(),d.y());if(l<1e-6)continue;d/=l;QPointF nrm(-d.y(),d.x());p.drawLine(end,end+d*10+nrm*4);p.drawLine(end,end+d*10-nrm*4);}
        auto mid=(a+b)/2;p.save();p.translate(mid);if(vertical)p.rotate(-90);text(QRectF(-160,-34,320,30),label);p.restore();};
    p.setBrush(QColor("#dce5ee"));
    if(!detail){
        text({0,15,1500,50},"Polaris parachute design: "+type);
        const QPointF centre(470,530);const double half=380;
        if(cross){double length=value(result,"cross_length_m"),width=value(result,"cross_width_m"),k=2*half/length,w=width*k/2,l=half;
            p.drawPolygon(cross_outline(centre,w,l));}
        else{int count=int(value(result,"gore_count"));double ratio=value(result,"vent_diameter_ratio");QPolygonF skirt,vent;
            for(int i=0;i<=(hemisphere?256:count);++i){double a=2*pi*i/(hemisphere?256:count)-pi/2;skirt<<centre+QPointF(half*std::cos(a),half*std::sin(a));vent<<centre+QPointF(ratio*half*std::cos(a),ratio*half*std::sin(a));}
            p.drawPolygon(skirt);p.setBrush(Qt::white);if(ratio>0)p.drawPolygon(vent);p.setPen(QPen(QColor("#6b7a88"),1.2));
            for(int i=0;i<count;++i){double a=2*pi*i/count-pi/2;p.drawLine(centre+QPointF(ratio*half*std::cos(a),ratio*half*std::sin(a)),centre+QPointF(half*std::cos(a),half*std::sin(a)));}}
        p.setPen(Qt::black);arrow(centre+QPointF(-half,half+50),centre+QPointF(half,half+50),"Dc "+mm(value(result,"constructed_diameter_m")));
        QStringList rows={"Drag coefficient CD0 (S0): "+QString::number(value(result,"drag_coefficient"),'g',4)+" (typical "+QString::number(value(result,"drag_coefficient_min"))+"-"+QString::number(value(result,"drag_coefficient_max"))+")",
            "Nominal area S0: "+QString::number(value(result,"nominal_area_m2"),'g',5)+" m^2","Nominal diameter D0: "+mm(value(result,"nominal_diameter_m")),
            "Constructed diameter Dc: "+mm(value(result,"constructed_diameter_m")),"Inflated diameter (est.): "+mm(value(result,"projected_diameter_m")),
            "Fabric area: "+QString::number(value(result,"fabric_area_m2"),'g',5)+" m^2","CdS: "+QString::number(value(result,"simulator_cds_m2"),'g',5)+" m^2",
            "Design descent: "+QString::number(value(result,"descent_speed_m_s"),'g',4)+" m/s at "+QString::number(value(result,"operational_altitude_m"),'g',5)+" m, rho "+QString::number(value(result,"air_density_kg_m3"),'g',4)+" kg/m^3"};
        rows<<"Descent over the Cd range: "+QString::number(value(result,"descent_speed_min_m_s"),'f',2)+"-"+QString::number(value(result,"descent_speed_max_m_s"),'f',2)+" m/s";
        rows<<"Suspension lines: "+QString::number(int(value(result,"line_count")))+" x "+mm(value(result,"line_length_m"));
        font.setPointSize(13);p.setFont(font);text({930,140,560,800},rows.join("\n\n"),Qt::AlignLeft|Qt::AlignTop);return;
    }
    text({0,15,1500,50},cross?"Cross canopy pattern (seam allowance not included)":"Gore pattern, 1 of "+QString::number(int(value(result,"gore_count")))+" (seam allowance not included)");
    if(cross){double length=value(result,"cross_length_m"),width=value(result,"cross_width_m"),k=820/length;QPointF c(750,560);double l=length*k/2,w=width*k/2;
        p.drawPolygon(cross_outline(c,w,l));
        p.setPen(QPen(QColor("#6b7a88"),1,Qt::DashLine));p.drawRect(QRectF(c-QPointF(w,w),c+QPointF(w,w)));p.setPen(Qt::black);
        arrow(c+QPointF(-l,l-w+40+w),c+QPointF(l,l-w+40+w),"L "+mm(length));arrow(c+QPointF(l+40,-w),c+QPointF(l+40,w),"W "+mm(width),true);return;}
    const double base=value(result,"gore_base_width_m"),top=value(result,"gore_vent_width_m"),height=value(result,"gore_height_m");
    // Hemispherical gore half width (base/2)*sin(phi), phi linear from asin(top/base) at the vent edge to 90 deg at the skirt (as in parachute_design).
    const double edge=std::asin(std::clamp(top/base,0.,1.));auto halfWidth=[&](double s){return base*std::sin(edge+(pi/2-edge)*s/height)/2;};
    const double k=std::min(780/height,1100/base),x0=750,y0=150;QPolygonF gore;std::vector<std::pair<double,double>> profile;
    if(hemisphere)for(int i=0;i<=128;++i){double s=height*i/128;profile.push_back({s,halfWidth(s)});}
    else profile={{0.,top/2},{height,base/2}};
    for(const auto& [s,half]:profile)gore<<QPointF(x0-half*k,y0+s*k);for(auto it=profile.rbegin();it!=profile.rend();++it)gore<<QPointF(x0+it->second*k,y0+it->first*k);p.drawPolygon(gore);
    p.setPen(QPen(QColor("#6b7a88"),1,Qt::DashLine));p.drawLine(QPointF(x0,y0),QPointF(x0,y0+height*k));p.setPen(Qt::black);
    arrow({x0-base*k/2,y0+height*k+45},{x0+base*k/2,y0+height*k+45},"Base "+mm(base));if(top>0)arrow({x0-top*k/2,y0-30},{x0+top*k/2,y0-30},"Top "+mm(top));
    arrow({x0+base*k/2+60,y0},{x0+base*k/2+60,y0+height*k},"Height "+mm(height),true);
    if(hemisphere){font.setPointSize(12);p.setFont(font);QStringList rows={"Half width from the centre line, every 10% of the height:"};for(int i=0;i<=10;++i){double s=height*i/10,half=halfWidth(s);rows<<QString("%1: %2").arg(mm(s),12).arg(mm(half));}text({40,140,340,800},rows.join("\n"),Qt::AlignLeft|Qt::AlignTop);}
}
}
QImage design_picture(const Json& result,bool barrowman,bool detail,QSize target){
    // Vector rendering at the requested pixel size keeps text and thin lines sharp in the on-screen previews.
    // Same dots-per-metre as the export at every size; the painter scale alone sets the pixel size, so fonts keep their proportions.
    const QSize canvas=design_picture_size(barrowman,detail),size=target.isEmpty()?canvas:target;const int dpm=barrowman?7087:3780;
    QImage image(size,QImage::Format_RGB32);image.fill(Qt::white);image.setDotsPerMeterX(dpm);image.setDotsPerMeterY(dpm);
    QPainter p(&image);p.setRenderHints(QPainter::Antialiasing|QPainter::TextAntialiasing|QPainter::SmoothPixmapTransform);p.scale(double(size.width())/canvas.width(),double(size.height())/canvas.height());
    if(barrowman)paint_barrowman(p,result,detail);else paint_parachute(p,result,detail);p.end();return image;}

namespace {
QString report_value(const Json& value){if(value.is_string())return QString::fromStdString(value.get<std::string>());if(value.is_boolean())return value.get<bool>()?"Yes":"No";return QString::fromStdString(value.dump());}
QString report_name(std::string key){QString name=QString::fromStdString(key);name.replace('_',' ');if(!name.isEmpty())name[0]=name[0].toUpper();return name;}
QString report_section(const QString& title,const Json& values,bool millimeters=false){QString text="\n"+title+"\n"+QString(title.size(),'-')+"\n";for(auto it=values.begin();it!=values.end();++it){if(it.value().is_object())text+=report_section(report_name(it.key()),it.value(),millimeters);else{auto key=it.key();auto value=it.value();if(millimeters&&key.size()>2&&key.compare(key.size()-2,2,"_m")==0){key+='m';std::function<void(Json&)> scale=[&](Json& item){if(item.is_number())item=item.get<double>()*1000;else if(item.is_array())for(auto& v:item)scale(v);};scale(value);}text+=report_name(key)+": "+report_value(value)+'\n';}}return text;}
QString design_report(const Json& result,bool barrowman){
    if(barrowman){
        const auto& schema=settings_schema();QString text="POLARIS | BARROWMAN FIN DESIGN\nSTATUS: PASS\n\nINPUT\n-----\n";
        for(auto it=schema.fields().begin();it!=schema.fields().end();++it){if(it.key().rfind("bw.",0)!=0)continue;const auto& input=result.at("input_state");if(!input.contains(it.key()))continue;auto unit=QString::fromStdString(it.value().value("unit",std::string{}));text+=report_name(it.key().substr(3))+(unit.isEmpty()?QString{}:" ["+unit+"]")+": "+report_value(input.at(it.key()))+'\n';}
        text+="\nRESULTS\n=======\n";
        for(const char* key:{"fin","configuration","aerodynamics","fin_drag","constraints"})if(result.at("best").contains(key))text+=report_section(report_name(key),result.at("best").at(key),true);
        if(result.contains("upper_fins"))text+=report_section("Upper fins",result.at("upper_fins"),true);
        text+=report_section("Evaluation conditions",result.at("drag_conditions"));
        text+="\nManufacturing increment [mm]: "+report_value(result.at("rounding_mm"))+"\n";return text;
    }
    // Parachute report: explicit units and reference areas, grouped as on screen.
    auto line=[&](const char* label,const char* key,const char* unit,double scale=1.,int digits=6){if(!result.contains(key)||!result.at(key).is_number())return QString{};return QString(label).leftJustified(40)+": "+QString::number(result.at(key).get<double>()*scale,'g',digits)+(unit[0]?QString(" [")+unit+"]":QString{})+"\n";};
    auto heading=[](const QString& title){return "\n"+title+"\n"+QString(title.size(),'-')+"\n";};
    QString report="POLARIS | PARACHUTE DESIGN\n"+heading("Input");
    report+=QString("Canopy type").leftJustified(40)+": "+QString::fromStdString(result.value("canopy_type",std::string{}))+"\n";
    report+=line("Suspended mass","suspended_mass_kg","kg")+line("Target descent speed","target_descent_speed_m_s","m/s")+line("Gore count","gore_count","-")+line("Vent / constructed diameter","vent_diameter_ratio","-")+line("Cross width / length","cross_width_ratio","-")
        +line("Line length / nominal diameter","line_length_ratio","-")+line("Manufacturing increment","rounding_mm","mm");
    report+=heading("Aerodynamics")+line("Operating altitude","operational_altitude_m","m")+line("Air density","air_density_kg_m3","kg/m^3")+line("Suspended weight","suspended_weight_n","N")+line("Drag coefficient CD0 (S0 reference)","drag_coefficient","-")
        +line("Typical CD0 minimum","drag_coefficient_min","-")+line("Typical CD0 maximum","drag_coefficient_max","-")+line("Simulator CdS","simulator_cds_m2","m^2")
        +line("Design descent speed (rounded dimensions)","descent_speed_m_s","m/s")+line("Descent speed with typical CD0 maximum","descent_speed_min_m_s","m/s")+line("Descent speed with typical CD0 minimum","descent_speed_max_m_s","m/s");
    report+=heading("Canopy geometry")+line("Nominal area S0 (incl. vent)","nominal_area_m2","m^2")+line("Nominal diameter D0","nominal_diameter_m","mm",1000)+line("Constructed diameter Dc","constructed_diameter_m","mm",1000)
        +line("Inflated diameter (estimate)","projected_diameter_m","mm",1000)+line("Fabric area (excl. vent)","fabric_area_m2","m^2")+line("Geometric porosity","geometric_porosity","%",100)+line("Vent diameter","vent_diameter_m","mm",1000);
    report+=heading("Pattern (no seam allowance)")+line("Gore base width","gore_base_width_m","mm",1000)+line("Gore top width","gore_vent_width_m","mm",1000)+line("Gore height","gore_height_m","mm",1000)
        +line("Cross length L","cross_length_m","mm",1000)+line("Cross arm width W","cross_width_m","mm",1000)+line("Cross arm length","cross_arm_length_m","mm",1000);
    report+=heading("Suspension lines")+line("Line count","line_count","-")+line("Effective line length","line_length_m","mm",1000)+line("Total effective line length","total_line_length_m","mm",1000);
    report+=heading("Basis")+"Typical CD0 and Dp/D0: Knacke, Parachute Recovery Systems Design Manual (NWC TP 6575, 1991), Table 5-1.\n"
        "Air density: standard atmosphere at the operating altitude. Weight uses standard gravity.\n"
        "Pattern increment: gore base and height (cross L) are rounded up, gore top (cross W) to the nearest increment; the canopy is derived from the rounded pattern.\n"
        "Seam allowances and knots are not included.\n";
    if(!result.at("warnings").empty()){report+=heading("Design recommendations");for(const auto& warning:result.at("warnings")){
        if(warning=="#LOC_ParachuteDesign_Warning_DescentSpeed")report+="Target descent speed is outside the recommended 8-10 m/s range.\n";
        else if(warning=="#LOC_ParachuteDesign_Warning_Porosity")report+="Vent porosity exceeds 5%; typical CD0 values assume a small vent, so the descent-speed error grows.\n";}}
    return report;
}
}
QString export_design(const Json& result,bool barrowman,const QString& root,const QString& name,bool debug){if(barrowman&&(!result.value("success",false)||result.at("rounding_policy")!="floor"))throw std::invalid_argument("#LOC_DesignError_ExportRequired");QString path=reserve_output_directory(root,name);auto write=[&](const QString& filename,const QByteArray& bytes){save_output_bytes(path+"/"+filename,bytes);};QString report=design_report(result,barrowman);write("result.txt",report.toUtf8());std::array<QImage,2> images={design_picture(result,barrowman,false),design_picture(result,barrowman,true)};parallel_for(2,2,[&](size_t i){QString file=barrowman?(i?"FinBlueprint.png":"Geometry.png"):(i?"GoreDimensions.png":"ParachuteOverview.png");save_output_image(path+"/"+file,images[i]);});if(barrowman&&debug)write("barrowman_debug_log.txt",QString::fromStdString(result.dump(2)).toUtf8());return path;}
}
