// The map on which a point is chosen.
#include "GUI/window_parts.hpp"
#include "GUI/messages.hpp"
#include "GUI/map.hpp"
#include <QCache>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QPainterPath>
#include <QWheelEvent>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include "Output/io.hpp"
namespace polaris::desktop {
QCache<QString,QImage>& map_images(){static QCache<QString,QImage> images(50*1024*1024);return images;}
QString map_folder(){return user_directory()+"/maps";}
CoordinateMap::CoordinateMap(QWidget* parent,double latitude,double longitude):QWidget(parent),network_(new QNetworkAccessManager(this)),images_(map_images()){setMinimumSize(ui_pixels(this,300),ui_pixels(this,180));setMouseTracking(true);setPosition(latitude,longitude,true);int index=0;for(int direction:{1,-1}){auto* button=new QToolButton(this);button->setText(direction>0?"+":"−");button->setGeometry(ui_pixels(this,10),ui_pixels(this,10+index++*34),ui_pixels(this,30),ui_pixels(this,30));connect(button,&QToolButton::clicked,this,[this,direction](){zoom(direction);});}}
void CoordinateMap::setPosition(double latitude,double longitude,bool center){marker_=project(latitude,longitude);if(center)center_=marker_;update();}
void CoordinateMap::zoom(int amount){auto latlon=unproject(center_);auto marker=unproject(marker_);zoom_=std::clamp(zoom_+amount,1,18);center_=project(latlon.x(),latlon.y());marker_=project(marker.x(),marker.y());update();}
void CoordinateMap::setZones(const std::vector<app::LandingZone>& zones,int current){zones_=zones;current_=current;update();}
std::array<double,2> CoordinateMap::centre()const{const auto at=unproject(center_);return {at.x(),at.y()};}
void CoordinateMap::fit(){
    if(!isVisible()||width()<10){fit_=true;return;}fit_=false;const auto pin=unproject(marker_);std::vector<std::array<double,2>> all={{pin.x(),pin.y()}};for(const auto& zone:zones_)for(const auto& q:app::landing_zone_outline(zone))all.push_back(q);
    // From near to far: the first scale at which everything has room.
    for(zoom_=17;;--zoom_){marker_=center_=project(pin.x(),pin.y());QPolygonF points;for(const auto& q:all)points<<place(q[0],q[1]);const auto box=points.boundingRect();
        if(zoom_==1||(box.width()<=width()*.8&&box.height()<=height()*.8)){center_+=box.center()-QPointF(width()/2.,height()/2.);break;}}
    update();
}
void CoordinateMap::reveal(){
    if(current_<0||current_>=int(zones_.size()))return;QPolygonF points;for(const auto& q:app::landing_zone_outline(zones_[size_t(current_)]))points<<place(q[0],q[1]);
    if(points.isEmpty()||QRectF(rect()).intersects(points.boundingRect()))return;center_+=points.boundingRect().center()-QPointF(width()/2.,height()/2.);update();
}
QPointF CoordinateMap::place(double lat,double lon)const{const double world=(1<<zoom_)*256./devicePixelRatioF();auto at=project(lat,lon)-center_;at.setX(std::remainder(at.x(),world));return at+QPointF(width()/2.,height()/2.);}
std::vector<std::array<double,2>> CoordinateMap::handles()const{
    if(current_<0||current_>=int(zones_.size()))return {};const auto& zone=zones_[size_t(current_)];if(zone.circle)return {{zone.latitude,zone.longitude}};return zone.points;}
int CoordinateMap::handleAt(const QPointF& at)const{const auto all=handles();for(int i=int(all.size())-1;i>=0;--i)if(QLineF(place(all[size_t(i)][0],all[size_t(i)][1]),at).length()<=ui_pixels(this,9))return i;return -1;}
void CoordinateMap::resizeEvent(QResizeEvent* event){QWidget::resizeEvent(event);if(fit_)QTimer::singleShot(0,this,[this](){if(fit_)fit();});}
void CoordinateMap::paintEvent(QPaintEvent*){
    QPainter p(this);p.fillRect(rect(),palette().color(QPalette::Base));QPointF origin=center_-QPointF(width()/2.,height()/2.);int count=1<<zoom_;double side=256./devicePixelRatioF();
    for(int y=int(std::floor(origin.y()/side));y<=int(std::floor((origin.y()+height())/side));++y)for(int x=int(std::floor(origin.x()/side));x<=int(std::floor((origin.x()+width())/side));++x){if(y<0||y>=count)continue;int tileX=((x%count)+count)%count;QString key=QString("%1/%2/%3").arg(zoom_).arg(tileX).arg(y);QRectF tile(x*side-origin.x(),y*side-origin.y(),side,side);const auto* image=load(key);if(image)p.drawImage(tile,*image);else{p.setPen(palette().color(QPalette::Mid));p.drawRect(tile);}if(!image||old_.count(key)){if(!pending_.count(key)&&!failed_.count(key)&&!qEnvironmentVariableIsSet("POLARIS_UI_OFFLINE")){pending_.insert(key);QNetworkRequest request(QUrl("https://tile.openstreetmap.org/"+key+".png"));request.setRawHeader("User-Agent",QByteArray("Polaris/")+application_version+" (native coordinate picker)");request.setTransferTimeout(15000);auto* reply=network_->get(request);connect(reply,&QNetworkReply::finished,this,[this,reply,key](){pending_.erase(key);QImage image;const auto bytes=reply->readAll();if(reply->error()==QNetworkReply::NoError&&image.loadFromData(bytes)&&image.size()==QSize(256,256)){images_.insert(key,new QImage(image),int(image.sizeInBytes()));old_.erase(key);keep(key,bytes);}else failed_.insert(key);reply->deleteLater();update();});}}}
    p.setRenderHint(QPainter::Antialiasing);
    for(int i=0;i<int(zones_.size());++i){QPolygonF line;for(const auto& q:app::landing_zone_outline(zones_[size_t(i)]))line<<place(q[0],q[1]);const QColor ink=i==current_?palette().color(QPalette::Highlight):QColor(70,70,70);auto fill=ink;fill.setAlpha(i==current_?60:35);
        p.setPen(QPen(ink,i==current_?2.5:1.5));p.setBrush(fill);p.drawPolygon(line);}
    for(const auto& q:handles()){p.setPen(QPen(palette().color(QPalette::Highlight),2));p.setBrush(Qt::white);p.drawEllipse(place(q[0],q[1]),ui_pixels(this,5),ui_pixels(this,5));}
    auto point=marker_-origin;p.save();p.setRenderHint(QPainter::Antialiasing);p.translate(point);p.scale(1/devicePixelRatioF(),1/devicePixelRatioF());QPainterPath pin;pin.moveTo(0,0);pin.cubicTo(-4,-9,-13,-14,-13,-23);pin.cubicTo(-13,-40,13,-40,13,-23);pin.cubicTo(13,-14,4,-9,0,0);p.setBrush(palette().color(QPalette::Highlight));p.setPen(QPen(QColor(0,0,0,160),6,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.drawPath(pin);p.setPen(QPen(Qt::white,3,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.drawPath(pin);p.setPen(Qt::NoPen);p.setBrush(Qt::white);p.drawEllipse(QPointF(0,-23),4,4);p.restore();
}
void CoordinateMap::mousePressEvent(QMouseEvent* event){if(event->button()==Qt::LeftButton){pressed_=event->position();pressCenter_=center_;dragged_=false;handle_=handleAt(pressed_);}}
void CoordinateMap::mouseMoveEvent(QMouseEvent* event){
    if(!(event->buttons()&Qt::LeftButton)){setCursor(handleAt(event->position())>=0?Qt::SizeAllCursor:Qt::ArrowCursor);return;}
    const auto delta=event->position()-pressed_;if(delta.manhattanLength()>4)dragged_=true;if(!dragged_)return;
    if(handle_>=0&&handle_<int(handles().size())){const auto at=unproject(center_+event->position()-QPointF(width()/2.,height()/2.));auto& zone=zones_[size_t(current_)];if(zone.circle){zone.latitude=at.x();zone.longitude=at.y();}else zone.points[size_t(handle_)]={at.x(),at.y()};update();return;}
    center_=pressCenter_-delta;double world=(1<<zoom_)*256./devicePixelRatioF();center_.setY(std::clamp(center_.y(),0.,world));update();
}
void CoordinateMap::mouseReleaseEvent(QMouseEvent* event){
    if(event->button()!=Qt::LeftButton)return;const int handle=std::exchange(handle_,-1);const auto at=center_+event->position()-QPointF(width()/2.,height()/2.),coords=unproject(at);
    if(handle>=0){if(dragged_&&moved)moved(handle,coords.x(),coords.y());return;}if(dragged_)return;
    if(!pin_fixed_)marker_=at;if(selected)selected(coords.x(),coords.y());update();
}
void CoordinateMap::wheelEvent(QWheelEvent* event){zoom(event->angleDelta().y()>0?1:-1);event->accept();}
// A map shown once is kept on disk and shown again without a connection. One older than a week is shown and asked for again.
const QImage* CoordinateMap::load(const QString& key){
    if(auto* image=images_.object(key))return image;const QFileInfo file(map_folder()+"/"+key+".png");if(!file.isFile())return nullptr;
    auto image=std::make_unique<QImage>(file.filePath());if(image->size()!=QSize(256,256))return nullptr;if(file.lastModified().daysTo(QDateTime::currentDateTime())>=7)old_.insert(key);
    const int size=int(image->sizeInBytes());images_.insert(key,image.release(),size);return images_.object(key);}
void CoordinateMap::keep(const QString& key,const QByteArray& bytes){const auto path=map_folder()+"/"+key+".png";try{QDir().mkpath(QFileInfo(path).absolutePath());write_bytes(file_path(path),std::string_view(bytes.constData(),size_t(bytes.size())),FileMode::Replace);}catch(const std::exception&){}}// Without it the map is only asked for again.
QPointF CoordinateMap::project(double lat,double lon)const{double world=(1<<zoom_)*256./devicePixelRatioF();double a=std::clamp(lat,-85.0511287798,85.0511287798)*pi/180;return {(lon+180)/360*world,(1-std::asinh(std::tan(a))/pi)*world/2};}
QPointF CoordinateMap::unproject(QPointF point)const{double world=(1<<zoom_)*256./devicePixelRatioF();double lon=std::fmod(point.x()/world*360,360.);if(lon<0)lon+=360;return {std::atan(std::sinh(pi*(1-2*point.y()/world)))*180/pi,lon-180};}
void Window::coordinate_picker(const QString& latKey,const QString& lonKey){
    QDialog dialog(this);dialog.setWindowTitle(translated(catalog_,"#LOC_CoordPicker_Title"));dialog.resize(ui_pixels(this,760),ui_pixels(this,570));dialog.setMinimumSize(ui_pixels(this,660),ui_pixels(this,450));dialog.setObjectName("coordinate.dialog");auto* layout=new QVBoxLayout(&dialog);layout->setContentsMargins(10,10,10,10);layout->setSpacing(8);
    double lat=0,lon=0;Json shownLat,shownLon;auto use=[&](const std::string& a,const std::string& b,const Json& values){try{lat=schema_.numeric_value(a,values.at(a));lon=schema_.numeric_value(b,values.at(b));}catch(const std::exception&){return false;}shownLat=values.at(a);shownLon=values.at(b);return true;};
    // An unset point (0, 0) other than the launch site, or an unfinished input, opens around the launch site.
    const bool given=use(latKey.toStdString(),lonKey.toStdString(),state_);if((!given||(latKey!="launch.latitude"&&lat==0&&lon==0))&&!use("launch.latitude","launch.longitude",state_))use("launch.latitude","launch.longitude",schema_.defaults({},{}));
    auto* map=new CoordinateMap(&dialog,lat,lon);map->setObjectName("coordinate.map");layout->addWidget(map,1);auto* credits=new QLabel(QString::fromUtf8("<a href=\"https://www.openstreetmap.org/copyright\">© OpenStreetMap contributors</a>")+(latKey=="launch.latitude"?QString::fromUtf8("　<a href=\"https://maps.gsi.go.jp/development/ichiran.html\">")+translated(catalog_,"#LOC_CoordPicker_Elevation_Source")+"</a>":QString{}),&dialog);credits->setOpenExternalLinks(true);credits->setObjectName("coordinate.attribution");credits->setProperty("muted",true);credits->setFont(QFont("Yu Gothic UI",8));credits->setAlignment(Qt::AlignRight);layout->addWidget(credits);auto* latitude=new NumericEntry(&dialog,schema_.field(latKey.toStdString()),catalog_);auto* longitude=new NumericEntry(&dialog,schema_.field(lonKey.toStdString()),catalog_);latitude->preserve_precision=longitude->preserve_precision=true;latitude->setValue(shownLat);longitude->setValue(shownLon);latitude->setObjectName("coordinate.latitude");longitude->setObjectName("coordinate.longitude");
    // Each coordinate keeps its label, entry and unit together on one compact, left-aligned row; the auto-altitude switch follows on the same line.
    auto* form=new QHBoxLayout;form->setSpacing(6);auto pairWith=[&](const char* labelKey,NumericEntry* entry,const QString& key){auto* name=new QLabel(translated(catalog_,labelKey),&dialog);name->setBuddy(entry);entry->setFixedWidth(ui_pixels(entry,150));form->addWidget(name);form->addWidget(entry);auto unit=QString::fromStdString(schema_.field(key.toStdString()).value("unit",std::string{}));if(!unit.isEmpty())form->addWidget(new QLabel(unit,&dialog));};
    pairWith("#LOC_Common_Latitude_Label",latitude,latKey);form->addSpacing(ui_pixels(this,18));pairWith("#LOC_Common_Longitude_Label",longitude,lonKey);form->addSpacing(ui_pixels(this,24));
    // Only the launch site takes its altitude from the map; other coordinates (e.g. a measured landing point) leave launch.altitude alone.
    const bool launchSite=latKey=="launch.latitude";auto* autoAltitude=new Toggle(&dialog,true);autoAltitude->setChecked(ui_settings().value("coordinate_auto_altitude",true));auto* label=new QLabel(translated(catalog_,"#LOC_CoordPicker_AutoAltitude_Label"),&dialog);label->setToolTip(translated(catalog_,"#LOC_CoordPicker_AutoAltitude_Tooltip"));form->addWidget(label);form->addWidget(autoAltitude);label->setVisible(launchSite);autoAltitude->setVisible(launchSite);form->addStretch();layout->addLayout(form);auto* status=new QLabel(&dialog);layout->addWidget(status);auto* buttons=new QHBoxLayout;buttons->addStretch();auto* ok=new QPushButton(translated(catalog_,"#LOC_Button_OK"),&dialog);auto* cancel=new QPushButton(translated(catalog_,"#LOC_Button_Cancel"),&dialog);buttons->addWidget(ok);buttons->addWidget(cancel);layout->addLayout(buttons);
    map->selected=[=](double lat,double lon){int decimals=automatic_input_decimals(ui_settings());latitude->setText(decimals<0?QString::number(lat,'f',8):automatic_input_number(lat,decimals));longitude->setText(decimals<0?QString::number(lon,'f',8):automatic_input_number(lon,decimals));};QPointer<QWidget> mapGuard(map);auto reposition=[=](){bool a,b;double lat=latitude->text().toDouble(&a),lon=longitude->text().toDouble(&b);if(mapGuard&&a&&b&&std::isfinite(lat)&&std::isfinite(lon)&&std::abs(lat)<=90&&std::abs(lon)<=180)map->setPosition(lat,lon,true);};connect(latitude,&QLineEdit::editingFinished,&dialog,reposition);connect(longitude,&QLineEdit::editingFinished,&dialog,reposition);
    QFutureWatcher<Json> worker;auto stop=std::make_shared<std::atomic<bool>>(false);QPointer<QDialog> self(&dialog);auto apply=[this,latKey,lonKey,&dialog,latitude,longitude,status,map,autoAltitude,ok](const Json& result){QString altitude;if(result.contains("altitude")){int decimals=automatic_input_decimals(ui_settings());try{double value=result["altitude"].get<double>();altitude=decimals<0?QString::number(value,'g',12):automatic_input_number(value,decimals);schema_.numeric_value("launch.altitude",altitude.toStdString());}catch(const std::exception&){auto message=decimals<0?translated(catalog_,"#LOC_CoordPicker_AutoAltitude_Error").replace("<<1>>",translated(catalog_,"#LOC_Input_InvalidNumber")):translated(catalog_,"#LOC_Settings_AutoInputDecimals_RangeError").replace("<<1>>",translated(catalog_,"#LOC_Launch_Altitude_Label"));status->setText(message);ok->setEnabled(true);map->setEnabled(true);latitude->setEnabled(true);longitude->setEnabled(true);autoAltitude->setEnabled(true);return;}}auto before=state_;state_[latKey.toStdString()]=latitude->text().toStdString();state_[lonKey.toStdString()]=longitude->text().toStdString();if(result.contains("altitude"))state_["launch.altitude"]=altitude.toStdString();history_.commit(before,state_);apply_state();request_cache_save();dialog.accept();};
    connect(ok,&QPushButton::clicked,&dialog,[&,this](){bool a,b;double lat=latitude->text().toDouble(&a),lon=longitude->text().toDouble(&b);if(!a||!b||!std::isfinite(lat)||!std::isfinite(lon)||std::abs(lat)>90||std::abs(lon)>180){status->setText(translated(catalog_,"#LOC_Input_InvalidNumber"));return;}if(!launchSite){apply(Json::object());return;}ui_cache_["ui_settings"]["coordinate_auto_altitude"]=autoAltitude->isChecked();if(!autoAltitude->isChecked()){apply(Json::object());return;}ok->setEnabled(false);map->setEnabled(false);latitude->setEnabled(false);longitude->setEnabled(false);autoAltitude->setEnabled(false);status->setText(translated(catalog_,"#LOC_CoordPicker_AutoAltitude_Loading"));auto cache=user_directory();worker.setFuture(QtConcurrent::run([cache,lat,lon,stop](){try{return Json{{"altitude",coordinate_altitude(cache,lat,lon,[stop](){return stop->load();})}};}catch(const std::exception& e){return Json{{"error",e.what()}};}}));});
    connect(&worker,&QFutureWatcher<Json>::finished,&dialog,[&](){auto result=worker.result();if(result.contains("error")){status->setText(translated(catalog_,"#LOC_CoordPicker_AutoAltitude_Error").replace("<<1>>",error_text(catalog_,result.at("error").get<std::string>())));ok->setEnabled(true);map->setEnabled(true);latitude->setEnabled(true);longitude->setEnabled(true);autoAltitude->setEnabled(true);}else apply(result);});connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);ui_spacing(&dialog);dialog.exec();QObject::disconnect(latitude,nullptr,&dialog,nullptr);QObject::disconnect(longitude,nullptr,&dialog,nullptr);stop->store(true);if(worker.isRunning())worker.waitForFinished();
}
}
