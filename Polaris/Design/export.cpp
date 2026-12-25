#include "Design/export.hpp"
#include "Design/barrowman.hpp"
#include <QPainter>
namespace polaris::desktop {
QSize design_picture_size(bool detail){return detail?QSize(2106,1494):QSize(1980,720);}
namespace {
// Pictures paint in their logical canvas (design_picture_size); design_picture scales the painter to any pixel size.
void paint_barrowman(QPainter& p,const Json& result,bool detail){
    const auto& fin=result.at("best").at("fin");const QSize image=design_picture_size(detail);QFont font("DejaVu Sans");font.setPixelSize(25);p.setFont(font);p.setPen(QPen(Qt::black,1.75));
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
        const double length=result.at("length_m");double half=0;for(const auto& line:result.at("profiles"))for(const auto& q:line)half=std::max(half,q[1].get<double>()*1000);
        QRectF area(180,80,1740,510);double xmin=-length*50,xmax=length*1050;std::vector<Json> sets={fin.at("polygon_tail_m")};for(const auto& set:result.at("other_fins"))sets.push_back(set);for(const auto& set:sets)for(const auto& q:set)half=std::max(half,q[1].get<double>()*1000);half=std::max(half*1.15,(xmax-xmin)*area.height()/area.width()/2);double scale=std::min(area.width()/(xmax-xmin),area.height()/(2*half));auto map=[&](double x,double y){return area.center()+QPointF((x-(xmin+xmax)/2)*scale,-y*scale);};
        auto ticks=[](double raw){double power=std::pow(10.,std::floor(std::log10(raw))),ratio=raw/power;return (ratio<1.5?1:ratio<3?2:ratio<7?5:10)*power;};double step=ticks((xmax-xmin)/8);
        font.setPixelSize(22);p.setFont(font);for(double x=std::ceil(xmin/step)*step;x<=xmax;x+=step){p.setPen(QPen(QColor("#dddddd"),1));p.drawLine(map(x,-half),map(x,half));label(map(x,-half)+QPointF(0,14),number(x),false,Qt::AlignHCenter|Qt::AlignTop);}double ys=ticks(half/3);for(double y=std::ceil(-half/ys)*ys;y<=half;y+=ys){p.setPen(QPen(QColor("#dddddd"),1));p.drawLine(map(xmin,y),map(xmax,y));label(map(xmin,y)+QPointF(-15,0),number(y),false,Qt::AlignRight|Qt::AlignVCenter);}
        p.setPen(QPen(Qt::black,2.5));p.setBrush(QColor("#dce5ee"));for(const auto& line:result.at("profiles")){QPolygonF outline;for(const auto& q:line)outline<<map(q[0].get<double>()*1000,q[1].get<double>()*1000);for(auto it=line.rbegin();it!=line.rend();++it)outline<<map((*it)[0].get<double>()*1000,-(*it)[1].get<double>()*1000);p.drawPolygon(outline);}
        p.setBrush(QColor("#82aecf"));for(const auto& set:sets)for(double sign:{1.,-1.}){QPolygonF shape;for(const auto& q:set)shape<<map(q[0].get<double>()*1000,sign*q[1].get<double>()*1000);p.drawPolygon(shape);}
        auto cg=map(result.at("best").at("configuration").at("launch_cg_tail_m").get<double>()*1000,0),cp=map(result.at("best").at("aerodynamics").at("cp_tail_m").get<double>()*1000,0);p.setPen(QPen(QColor("green"),2));p.setBrush(QColor("green"));p.drawEllipse(cg,7,7);auto cross=[&](QPointF q){p.setPen(QPen(Qt::red,3));p.drawLine(q-QPointF(7,7),q+QPointF(7,7));p.drawLine(q+QPointF(-7,7),q+QPointF(7,-7));};cross(cp);p.setBrush(Qt::NoBrush);p.setPen(QPen(Qt::black,1.5));p.drawRect(area);
        font.setPixelSize(28);p.setFont(font);label({image.width()/2.,48},"Barrowman preliminary design"+(result.value("success",false)?QString{}:QString(" — constraint failure")));label({area.center().x(),690},"Distance from tail [mm]");label({48,area.center().y()},"Radius / span [mm]",true,Qt::AlignHCenter|Qt::AlignVCenter);
        QRectF legend(area.right()-460,area.top()+15,445,112);p.fillRect(legend,Qt::white);p.setPen(QColor("#aaaaaa"));p.drawRect(legend);font.setPixelSize(20);p.setFont(font);p.setPen(Qt::black);p.setBrush(QColor("#dce5ee"));p.drawRect(QRectF(legend.left()+12,legend.top()+12,30,20));p.drawText(QPointF(legend.left()+55,legend.top()+29),"Body (nose and tail included)");p.setPen(QColor("green"));p.setBrush(QColor("green"));p.drawEllipse(QPointF(legend.left()+28,legend.top()+58),6,6);p.setPen(Qt::black);p.drawText(QPointF(legend.left()+55,legend.top()+66),"CG at launch");cross({legend.left()+28,legend.top()+90});p.setPen(Qt::black);p.drawText(QPointF(legend.left()+55,legend.top()+98),"CP");
    }return;
}
}
QImage design_picture(const Json& result,bool detail,QSize target){
    // Vector rendering at the requested pixel size keeps text and thin lines sharp in the on-screen previews.
    // Same dots-per-metre as the export at every size; the painter scale alone sets the pixel size, so fonts keep their proportions.
    const QSize canvas=design_picture_size(detail),size=target.isEmpty()?canvas:target;const int dpm=7087;
    QImage image(size,QImage::Format_RGB32);image.fill(Qt::white);image.setDotsPerMeterX(dpm);image.setDotsPerMeterY(dpm);
    QPainter p(&image);p.setRenderHints(QPainter::Antialiasing|QPainter::TextAntialiasing|QPainter::SmoothPixmapTransform);p.scale(double(size.width())/canvas.width(),double(size.height())/canvas.height());
    paint_barrowman(p,result,detail);p.end();return image;}

namespace {
QString report_value(const Json& value){if(value.is_string())return QString::fromStdString(value.get<std::string>());if(value.is_boolean())return value.get<bool>()?"Yes":"No";return QString::fromStdString(value.dump());}
QString report_name(std::string key){QString name=QString::fromStdString(key);name.replace('_',' ');if(!name.isEmpty())name[0]=name[0].toUpper();return name;}
QString report_section(const QString& title,const Json& values,bool millimeters=false){QString text="\n"+title+"\n"+QString(title.size(),'-')+"\n";for(auto it=values.begin();it!=values.end();++it){if(it.value().is_object())text+=report_section(report_name(it.key()),it.value(),millimeters);else{auto key=it.key();auto value=it.value();if(millimeters&&key.size()>2&&key.compare(key.size()-2,2,"_m")==0){key+='m';std::function<void(Json&)> scale=[&](Json& item){if(item.is_number())item=item.get<double>()*1000;else if(item.is_array())for(auto& v:item)scale(v);};scale(value);}text+=report_name(key)+": "+report_value(value)+'\n';}}return text;}
QString design_report(const Json& result){
    const auto& schema=settings_schema();QString text="POLARIS | BARROWMAN FIN DESIGN\nSTATUS: PASS\n\nINPUT\n-----\n";
    text+="Body: "+report_name(result.at("body"))+"\nFin set: "+(result.at("fin_set")=="lower"?"Fin 1":"Fin 2")+"\n";
    for(auto it=result.at("input").begin();it!=result.at("input").end();++it){auto unit=QString::fromStdString(schema.field("bw."+it.key()).value("unit",std::string{}));text+=report_name(it.key())+(unit.isEmpty()?QString{}:" ["+unit+"]")+": "+report_value(it.value())+'\n';}
    for(auto [title,name]:{std::pair{"BEFORE","before"},{"AFTER","best"}}){text+=QString("\n")+title+"\n"+QString(QString(title).size(),'=')+"\n";for(const char* key:{"fin","configuration","aerodynamics","fin_drag","constraints"})if(const auto& side=result.at(name);side.contains(key)&&side.at(key).is_object())text+=report_section(report_name(key),side.at(key),true);}
    text+=report_section("Evaluation conditions",result.at("drag_conditions"));
    text+="\nManufacturing increment [mm]: "+report_value(result.at("rounding_mm"))+"\n";return text;
}
}
QString export_design(const Json& result,const QString& root,const QString& name,bool debug){if(!result.value("success",false)||result.at("rounding_policy")!="floor")throw std::invalid_argument("#LOC_DesignError_ExportRequired");QString path=reserve_output_directory(root,name);auto write=[&](const QString& filename,const QByteArray& bytes){save_output_bytes(path+"/"+filename,bytes);};QString report=design_report(result);write("result.txt",report.toUtf8());std::array<QImage,2> images={design_picture(result,false),design_picture(result,true)};parallel_for(2,2,[&](size_t i){QString file=i?"fin_blueprint.png":"geometry.png";save_output_image(path+"/"+file,images[i]);});if(debug)write("barrowman_debug_log.txt",QString::fromStdString(result.dump(2)).toUtf8());return path;}
}
