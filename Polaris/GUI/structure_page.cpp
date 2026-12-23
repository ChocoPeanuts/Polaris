#include "GUI/structure_page.hpp"
#include <QEvent>
#include <QGridLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QScrollBar>
#include <algorithm>
#include <cmath>

namespace polaris::desktop {
using namespace app;
namespace {
const QColor cg_dot("#f7d154"),cp_dot("#ff8a8a"),arrow_color("#6fbf8f");
QString round_text(double value,int decimals){return QString::number(value,'f',decimals);}
QString figures(double value){return QString::number(value,'g',std::abs(value)>=100?4:3);}
// The shape as far as it is complete: a fin set that is not finished is left out, and without its other dimensions a body is a cylinder.
std::optional<BodyShape> drawn_shape(const StateSchema& schema,Json state,bool payload,double front){
    const std::string prefix=input_error_prefix;
    for(int guard=0;guard<64;++guard)try{return body_shape(schema,state,payload,front,true);}
    catch(const std::invalid_argument& error){
        const std::string text=error.what();auto fin=text.rfind(prefix,0)==0?fin_key(text.substr(prefix.size())):std::nullopt;if(!fin)break;
        Json sets=Json::array();const auto held=fin_sets(state,payload);for(const auto& set:*held)if(set.at("id")!=fin->id)sets.push_back(set);state[fin_list_key(payload)]=sets.dump();}
    catch(const std::exception&){break;}
    try{BodyShape b;const std::string body=payload?"payload.structure.":"structure.";b.length=front;b.diameter=b.nose_diameter=schema.length_metres(body+"diameter",state.at(body+"diameter"));if(b.length>0&&b.diameter>0)return b;}catch(const std::exception&){}
    return {};
}
}
std::optional<BodyFront> body_front(const StateSchema& schema,const Json& state,bool payload){
    auto m=[&](const char* key){return schema.length_metres(key,state.at(key));};
    try{
        if(payload){const double length=m("payload.structure.length");return BodyFront{length,length,{},false};}
        BodyFront r{m("structure.length"),m("structure.length"),{},false};if(state.at("payload.enabled")!=true)return r;
        try{const double top=m("payload.structure.length");double mount=m("payload.mount_position");if(state.at("payload.mount_position_base")=="Nose")mount=r.length-mount;
            r.mount=mount;r.exposed=mount+top>=r.length*.99;if(r.exposed&&mount>0&&mount<r.length)r.end=mount;}catch(const std::exception&){}
        return r;
    }catch(const std::exception&){return {};}
}
bool weak_fin_direction(const StateSchema& schema,const Json& state,bool payload)try{
    const auto front=body_front(schema,state,payload);if(!front)return false;const std::string body=payload?"payload.":"";double x=0,y=0,area=0;
    auto add=[&](bool upper,double end,bool own){const auto shape=body_shape(schema,state,upper,end,false);if(own)area=shape.area();for(size_t i=0;i<shape.fins.size();++i)if(shape.fins[i].count==2){const double slope=fin_slope(shape,i).cna(0)*shape.area()/area;x+=slope*std::cos(2*shape.fins[i].azimuth);y+=slope*std::sin(2*shape.fins[i].azimuth);}};
    add(payload,front->end,true);if(front->exposed)add(true,schema.length_metres("payload.structure.length",state.at("payload.structure.length")),false);
    return schema.numeric_value(body+"aero.const_cna",state.at(body+"aero.const_cna"))<std::hypot(x,y)*(1-1e-9);
}catch(const std::exception&){return false;}
class OutlineView final:public QWidget {
public:
    std::function<void(bool)> chosen;QString names[2];double cg=NAN,cp=NAN;bool payload=false,separation=false;
    explicit OutlineView(QWidget* parent):QWidget(parent){setMouseTracking(true);}
    void setState(const StateSchema& schema,const Json& state){
        shapes_[0]=shapes_[1]={};mount_=0;length_=0;exposed_=false;if(auto front=body_front(schema,state,false)){
            length_=front->length;exposed_=front->exposed;shapes_[0]=drawn_shape(schema,state,false,front->end);
            if(front->mount){mount_=*front->mount;if(auto top=body_front(schema,state,true)){shapes_[1]=drawn_shape(schema,state,true,top->end);length_=std::max(length_,mount_+top->length);}}}
        for(int i=0;i<3;++i)try{const std::string key=std::string("payload.separation_velocity_")+"xyz"[i];velocity_[i]=schema.numeric_value(key,state.at(key));}catch(const std::exception&){velocity_[i]=0;}
        fit();
    }
    void fit(){// The whole vehicle in the width there is; a very slender one keeps a readable diameter and scrolls sideways.
        const double s=unit();radius_=0;double diameter=0;for(const auto& shape:shapes_)if(shape){diameter=std::max(diameter,shape->diameter);radius_=std::max(radius_,shape->diameter/2);for(const auto& fin:shape->fins)for(int i=0;i<fin.count;++i)radius_=std::max(radius_,(shape->diameter/2+fin.span)*std::abs(std::sin(fin.azimuth+2*pi*i/fin.count)));}
        const double room=std::max(120*s,room_-left()-right());
        if(!(length_>0)||!(radius_>0)){scale_=0;setFixedSize(int(std::max(200*s,double(room_))),int(190*s));update();return;}
        scale_=std::min(room/length_,150*s/radius_);scale_=std::max(scale_,30*s/diameter);
        setFixedSize(int(std::ceil(std::max(double(room_),left()+right()+length_*scale_))),int(std::ceil(top()+2*std::max(radius_*scale_,56*s)+42*s)));update();
    }
    void setRoom(int width){if(room_==width)return;room_=width;fit();}
protected:
    void changeEvent(QEvent* event)override{QWidget::changeEvent(event);if(event->type()==QEvent::FontChange)fit();else if(event->type()==QEvent::PaletteChange)update();}
    void mousePressEvent(QMouseEvent* event)override{if(event->button()!=Qt::LeftButton)return QWidget::mousePressEvent(event);if(const int at=hit(event->position());at>=0&&chosen)chosen(at==1);}
    void mouseMoveEvent(QMouseEvent* event)override{if(hit(event->position())>=0)setCursor(Qt::PointingHandCursor);else unsetCursor();}
    void paintEvent(QPaintEvent*)override{
        QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);const double s=unit();const bool dark=palette().color(QPalette::Window).lightness()<128;
        const QColor text=palette().color(QPalette::WindowText),muted=palette().color(QPalette::PlaceholderText);
        auto small=font();small.setPointSizeF(small.pointSizeF()*.9);painter.setFont(small);const QFontMetricsF metrics(small);
        if(scale_>0){
            for(int body:{0,1})if(shapes_[body]){
                const bool lit=payload?body==1:true,inside=body==1&&!exposed_;const QColor fill=lit?QColor("#4a78a4"):QColor(dark?"#4b4f51":"#d9dcde"),line=lit?QColor(dark?"#8fb8de":"#2c5577"):muted;
                for(bool front:{false,true}){
                    for(const auto& fin:fins_[body]=fin_paths(body))if(fin.front==front){painter.setPen(QPen(line,fin.edge?2*s:1.2*s));painter.setBrush(fill);painter.drawPath(fin.path);}
                    if(!front){QPen pen(line,1.2*s,inside&&!payload?Qt::DashLine:Qt::SolidLine);painter.setPen(pen);painter.setBrush(inside&&!payload?QBrush(Qt::NoBrush):QBrush(fill));painter.drawPath(bodies_[body]=body_path(body));}}
            }else{bodies_[body]={};fins_[body].clear();}
            // Names under the axis, clear of the dots on it.
            for(int body:{0,1})if(shapes_[body]){const auto& shape=*shapes_[body];const double from=body?mount_:0,at=x(from+shape.length*(body?.42:.36)),half=shape.diameter/2*scale_;const bool lit=payload?body==1:true,fits=half>metrics.height()*1.25;
                const double y=body&&!exposed_&&!payload?axis()-half-metrics.height()*.2:fits?axis()+half*.5+metrics.height()*.35:axis()+half+metrics.height();
                painter.setPen(fits&&!(body&&!exposed_&&!payload)&&lit?QColor(Qt::white):text);painter.drawText(QPointF(at-metrics.horizontalAdvance(names[body])/2,y),names[body]);}
            const double from=payload?mount_:0;const bool close=std::isfinite(cg)&&std::isfinite(cp)&&std::abs(cg-cp)*scale_<metrics.horizontalAdvance("CGCP");
            auto dot=[&](double value,const QString& name,const QColor& color,bool below){if(!std::isfinite(value))return;const QPointF at(x(from+value),axis());painter.setPen(QPen(Qt::white,1.4*s));painter.setBrush(color);painter.drawEllipse(at,5.5*s,5.5*s);
                auto bold=small;bold.setBold(true);painter.setFont(bold);const double width=QFontMetricsF(bold).horizontalAdvance(name),y=below?at.y()+8*s+metrics.ascent():at.y()-9*s;
                QPainterPath letters;letters.addText(at.x()-width/2,y,bold,name);painter.setPen(QPen(QColor(20,28,36,210),2.4*s,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));painter.setBrush(Qt::NoBrush);painter.drawPath(letters);painter.fillPath(letters,color);painter.setFont(small);};
            dot(cp,"CP",cp_dot,close);dot(cg,"CG",cg_dot,false);
            if(separation&&shapes_[1])arrow(painter,s);
            // The scale starts at the tail.
            const double bottom=axis()+std::max(radius_*scale_,56*s)+14*s,span=length_*1000;double step=std::pow(10.,std::floor(std::log10(span)));for(double part:{.5,.2,.1})if(span/step<3)step=std::pow(10.,std::floor(std::log10(span)))*part;
            painter.setPen(QPen(muted,1));painter.drawLine(QPointF(x(0),bottom),QPointF(x(length_),bottom));
            for(int i=0;i*step/5<=span*(1+1e-9);++i){const double at=x(i*step/5000);const bool major=i%5==0;painter.drawLine(QPointF(at,bottom),QPointF(at,bottom+(major?8:4)*s));if(major)painter.drawText(QRectF(at-60*s,bottom+9*s,120*s,metrics.height()+2),Qt::AlignHCenter|Qt::AlignTop,QString::number(i*step/5));}
        }
        axes(painter,metrics,s,text);
    }
private:
    struct Fin {QPainterPath path;bool front,edge;};
    std::optional<BodyShape> shapes_[2];double mount_=0,length_=0,radius_=0,scale_=0;bool exposed_=false;std::array<double,3> velocity_{};int room_=600;
    QPainterPath bodies_[2];std::vector<Fin> fins_[2];
    double unit()const{return ui_pixels(this,100)/100.;}
    double left()const{return 26*unit();}
    double right()const{return 118*unit();}// The axis marker and the arrow.
    double top()const{return 16*unit();}
    double axis()const{return top()+std::max(radius_*scale_,56*unit());}
    double x(double from_tail)const{return left()+from_tail*scale_;}
    QPainterPath body_path(int body)const{
        const auto& b=*shapes_[body];const double from=body?mount_:0,r=b.diameter/2;std::vector<std::pair<double,double>> edge;
        edge.push_back({0,b.end_diameter()/2});if(b.tail_length>0)edge.push_back({b.tail_length,r});
        if(b.nose_length>0)for(int i=0;i<=40;++i)edge.push_back({b.length-b.nose_length+b.nose_length*i/40.,nose_radius(b,i/40.)});else edge.push_back({b.length,r});
        QPainterPath path;path.moveTo(x(from+edge[0].first),axis()-edge[0].second*scale_);for(const auto& point:edge)path.lineTo(x(from+point.first),axis()-point.second*scale_);
        for(auto it=edge.rbegin();it!=edge.rend();++it)path.lineTo(x(from+it->first),axis()+it->second*scale_);path.closeSubpath();return path;
    }
    std::vector<Fin> fin_paths(int body)const{
        std::vector<Fin> result;const auto& b=*shapes_[body];const double from=body?mount_:0,r=b.diameter/2;
        for(const auto& fin:b.fins)for(int i=0;i<fin.count;++i){
            const double angle=fin.azimuth+2*pi*i/fin.count,down=std::sin(angle);const bool edge=std::abs(down)<.02,front=std::cos(angle)>1e-9;if(edge&&!front)continue;
            const double root=axis()+r*down*scale_,tip=axis()+(r+fin.span)*down*scale_,end=from+fin.offset;QPainterPath path;
            path.moveTo(x(end),root);path.lineTo(x(end+fin.root),root);path.lineTo(x(end-fin.trailing+fin.tip),tip);path.lineTo(x(end-fin.trailing),tip);path.closeSubpath();result.push_back({path,front,edge});}
        return result;
    }
    int hit(const QPointF& at)const{for(int body:{1,0}){if(bodies_[body].contains(at))return body;for(const auto& fin:fins_[body])if(fin.path.contains(at))return body;}return -1;}
    static void head(QPainter& painter,QPointF from,QPointF to,double size){const QLineF line(from,to);painter.drawLine(line);if(line.length()<=0)return;const QPointF along=(to-from)/line.length(),side(-along.y(),along.x());QPainterPath path;path.moveTo(to);path.lineTo(to-along*size+side*size*.5);path.lineTo(to-along*size-side*size*.5);path.closeSubpath();painter.fillPath(path,painter.pen().color());}
    void arrow(QPainter& painter,double s)const{// The direction in this view; one along X only is a dot (towards the viewer) or a cross.
        const double z=velocity_[2],y=velocity_[1],size=std::sqrt(velocity_[0]*velocity_[0]+y*y+z*z);if(!(size>0))return;const auto box=bodies_[1].boundingRect();painter.setPen(QPen(arrow_color,2.6*s));painter.setBrush(Qt::NoBrush);
        const double flat=std::hypot(y,z);if(flat<size*.05){const QPointF at(box.center().x(),axis()-box.height()/2-14*s);painter.drawEllipse(at,8*s,8*s);if(velocity_[0]>0){painter.setBrush(arrow_color);painter.drawEllipse(at,2*s,2*s);}else{const double d=5*s;painter.drawLine(at-QPointF(d,d),at+QPointF(d,d));painter.drawLine(at-QPointF(d,-d),at+QPointF(d,-d));}return;}
        const QPointF way(z/flat,y/flat);const double reach=std::min(std::abs(way.x())>1e-9?box.width()/2/std::abs(way.x()):1e9,std::abs(way.y())>1e-9?box.height()/2/std::abs(way.y()):1e9);
        const QPointF start=QPointF(box.center().x(),axis())+way*(reach+8*s);head(painter,start,start+way*(16+30*flat/size)*s,10*s);
    }
    void axes(QPainter& painter,const QFontMetricsF& metrics,double s,const QColor& color)const{
        const QPointF at(width()-66*s,20*s);painter.setPen(QPen(color,1.6*s));painter.setBrush(Qt::NoBrush);head(painter,at+QPointF(6*s,0),at+QPointF(36*s,0),8*s);head(painter,at+QPointF(0,6*s),at+QPointF(0,36*s),8*s);painter.drawEllipse(at,6*s,6*s);painter.setBrush(color);painter.drawEllipse(at,1.4*s,1.4*s);
        const double middle=at.y()+metrics.ascent()/2-1*s;painter.drawText(QPointF(at.x()-12*s-metrics.horizontalAdvance("X"),middle),"X");painter.drawText(QPointF(at.x()+42*s,middle),"Z");painter.drawText(QPointF(at.x()-metrics.horizontalAdvance("Y")/2,at.y()+40*s+metrics.ascent()),"Y");
    }
};
namespace {
class OutlineScroll final:public QScrollArea {
public:OutlineView* view;OutlineScroll(QWidget* parent,OutlineView* content):QScrollArea(parent),view(content){setFrameShape(QFrame::NoFrame);setWidget(content);setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);viewport()->setAutoFillBackground(false);content->setAutoFillBackground(false);}
    void fit(){view->setRoom(width());setFixedHeight(view->height()+(view->width()>width()?horizontalScrollBar()->sizeHint().height():0));}
protected:void resizeEvent(QResizeEvent* event)override{QScrollArea::resizeEvent(event);fit();}
    void wheelEvent(QWheelEvent* event)override{event->ignore();}// The page scrolls.
};
}
StructureOutline::StructureOutline(QWidget* parent,const StateSchema& schema,const Json& catalog):QWidget(parent),schema_(schema),catalog_(catalog),view_(new OutlineView(this)){
    setObjectName("structure.outline");auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(4);auto* line=new QHBoxLayout;line->setContentsMargins(6,0,6,0);line->setSpacing(24);
    for(size_t i=0;i<texts_.size();++i){texts_[i]=new QLabel(this);texts_[i]->setObjectName(QString("structure.value.")+QString::number(i));line->addWidget(texts_[i]);}line->addStretch();layout->addLayout(line);
    scroll_=new OutlineScroll(this,view_);layout->addWidget(scroll_);view_->names[0]=translated(catalog_,"#LOC_Common_Vehicle_Label");view_->names[1]=translated(catalog_,"#LOC_Common_Payload_Label");view_->chosen=[this](bool payload){if(chosen)chosen(payload);};
    setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);showValues();
}
void StructureOutline::changeEvent(QEvent* event){QWidget::changeEvent(event);if(event->type()==QEvent::PaletteChange)showValues();}
void StructureOutline::setState(const Json& state,const std::array<std::optional<BodySummary>,2>& summaries){summaries_=summaries;view_->setState(schema_,state);static_cast<OutlineScroll*>(scroll_)->fit();showValues();}
void StructureOutline::choose(bool payload,bool separation){payload_=payload;view_->payload=payload;view_->separation=separation;showValues();}
void StructureOutline::showValues(){
    const auto& value=summaries_[payload_];const bool dark=palette().color(QPalette::Window).lightness()<128;const auto none=QString::fromUtf8("—");
    view_->cg=value?value->cg:NAN;view_->cp=value?value->cp:NAN;view_->update();texts_[0]->setText(translated(catalog_,payload_?"#LOC_Common_Payload_Label":"#LOC_Common_Vehicle_Label"));
    auto coloured=[&](QLabel* label,const char* key,const QString& text,const char* color){const auto shown=translated(catalog_,key)+QString::fromUtf8("　")+text;label->setText(shown);const auto sheet=QString("color:%1;").arg(color);if(label->styleSheet()!=sheet)label->setStyleSheet(sheet);};
    coloured(texts_[1],"#LOC_Structure_CG_Short",value?round_text(value->cg*1000,0)+" mm":none,dark?"#f7d154":"#8a6500");coloured(texts_[2],"#LOC_Structure_CP_Short",value?round_text(value->cp*1000,0)+" mm":none,dark?"#ff8a8a":"#b83232");
    texts_[3]->setText(translated(catalog_,"#LOC_Structure_Margin_Label")+QString::fromUtf8("　")+(value?round_text((value->cg-value->cp)/value->length*100,1)+" %":none));
}
ShapeCoefficients::ShapeCoefficients(QWidget* parent,const Json& catalog):QWidget(parent){
    setObjectName("shape.coefficients");auto* grid=new QGridLayout(this);grid->setContentsMargins(0,0,0,0);grid->setHorizontalSpacing(8);grid->setVerticalSpacing(8);grid->setColumnStretch(4,1);grid->setProperty("form_grid",true);const auto at=translated(catalog,"#LOC_Aero_AtMach");int row=0;
    auto value=[&](QHBoxLayout* line){auto* label=new QLabel(this);label->setTextInteractionFlags(Qt::TextSelectableByMouse);label->setMinimumWidth(ui_pixels(this,64));values_.push_back(label);line->addWidget(label);};
    auto add=[&](const QString& name,bool axes,const char* unit){grid->addWidget(new QLabel(name,this),row,0);auto* line=new QHBoxLayout;line->setSpacing(6);if(axes)for(const char* axis:{"X","Y"}){line->addWidget(new QLabel(axis,this));value(line);}else value(line);if(*unit)line->addWidget(new QLabel(unit,this));line->addStretch();grid->addLayout(line,row,1,1,4);grid->setRowMinimumHeight(row,ui_control_height(this));++row;};
    add("Cd"+at,false,"");add(translated(catalog,"#LOC_Aero_CP_Label")+at,true,"mm");add("CNa"+at,true,"1/rad");for(const char* key:{"#LOC_Aero_Clp_Label","#LOC_Aero_Cmq_Label","#LOC_Aero_Cnr_Label"})add(translated(catalog,key),false,"");setValues({});
}
void ShapeCoefficients::setValues(const std::optional<BodySummary>& v){
    if(!v){for(auto* label:values_)label->setText(QString::fromUtf8("—"));return;}const QString texts[]={figures(v->cd),round_text(v->cp_axis[0]*1000,0),round_text(v->cp_axis[1]*1000,0),figures(v->cna[0]),figures(v->cna[1]),figures(v->clp),figures(v->cmq),figures(v->cnr)};
    for(size_t i=0;i<values_.size();++i)values_[i]->setText(texts[i]);
}
}
