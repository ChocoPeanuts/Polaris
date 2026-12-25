#include "GUI/area_page.hpp"
#include <QApplication>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
namespace polaris::desktop {
using namespace polaris::app;
AreaPage::AreaPage(const Json& catalog,QWidget* parent):QWidget(parent),catalog_(catalog){
    setObjectName("area.page");auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(6);
    map_=new CoordinateMap(this,0,0);map_->setObjectName("area.map");map_->setPinFixed(true);map_->setFixedHeight(ui_pixels(this,360));map_->setToolTip(translated(catalog_,"#LOC_Area_Map_Tooltip"));layout->addWidget(map_);
    auto* credits=new QLabel(QString::fromUtf8("<a href=\"https://www.openstreetmap.org/copyright\">© OpenStreetMap contributors</a>"),this);credits->setOpenExternalLinks(true);credits->setProperty("muted",true);credits->setFont(QFont("Yu Gothic UI",8));credits->setAlignment(Qt::AlignRight);layout->addWidget(credits);
    tabs_=new SilTabs(this,catalog_,200,true,"#LOC_SIL_Add");tabs_->setObjectName("area.zones");layout->addWidget(tabs_);
    tabs_->created=[this](){const auto id=sil_new_id();edit([&](Json& zones){zones.push_back({{"id",id},{"name",sil_new_name(zones,translated(catalog_,"#LOC_Area_NewName")).toStdString()},{"enabled",true},{"shape","Circle"},{"latitude",coordinate_number(launch_[0]).toStdString()},{"longitude",coordinate_number(launch_[1]).toStdString()},{"radius",landing_zone_schema().field("radius").at("default")},{"points",Json::array()}});});tabs_->select(QString::fromStdString(id));};
    tabs_->renamed=[this](const QString& id,const QString& name){edit([&](Json& zones){(*sil_item(zones,id))["name"]=name.toStdString();});};
    tabs_->copied=[this](const QString& id){const auto added=sil_new_id();edit([&](Json& zones){Json copy=*sil_item(zones,id);copy["id"]=added;copy["name"]=sil_new_name(zones,QString::fromStdString(copy.at("name"))).toStdString();zones.push_back(std::move(copy));});tabs_->select(QString::fromStdString(added));};
    tabs_->removed=[this](const QString& id){edit([&](Json& zones){sil_erase(zones,id);});};tabs_->moved=[this](const QStringList& ids){edit([&](Json& zones){sil_reorder(zones,ids);});};
    tabs_->toggled=[this](const QString& id,bool on){edit([&](Json& zones){(*sil_item(zones,id))["enabled"]=on;});};
    tabs_->selected=[this](const QString&){draw();map_->reveal();};
    map_->selected=[this](double latitude,double longitude){point(tabs_->current(),-1,latitude,longitude);};map_->moved=[this](int index,double latitude,double longitude){point(tabs_->current(),index,latitude,longitude);};
}
void AreaPage::edit(const std::function<void(Json&)>& change){
    if(auto* focus=QApplication::focusWidget();focus&&isAncestorOf(focus))focus->clearFocus();// A number still being typed comes first.
    auto zones=zones_;change(zones);if(changed)changed(QString::fromStdString(zones.dump()));
}
// index -1: a new corner; a circle has only its centre.
void AreaPage::point(const QString& id,int index,double latitude,double longitude){
    const Json at={coordinate_number(latitude).toStdString(),coordinate_number(longitude).toStdString()};
    edit([&](Json& zones){auto* zone=sil_item(zones,id);if(!zone)return;if(zone->value("shape",std::string("Circle"))=="Circle"){(*zone)["latitude"]=at[0];(*zone)["longitude"]=at[1];return;}
        auto& points=(*zone)["points"];if(!points.is_array())points=Json::array();if(index<0)points.push_back(at);else if(size_t(index)<points.size())points[size_t(index)]=at;});
}
void AreaPage::setState(const Json& state){
    std::array<double,2> launch=launch_;try{launch={std::stod(state.at("launch.latitude").is_string()?state.at("launch.latitude").get<std::string>():state.at("launch.latitude").dump()),std::stod(state.at("launch.longitude").is_string()?state.at("launch.longitude").get<std::string>():state.at("launch.longitude").dump())};}catch(const std::exception&){}
    const auto text=state.at(landing_zones_key).get<std::string>();const bool moved=!shown_||launch!=launch_;if(!moved&&text==text_)return;
    launch_=launch;text_=text;try{zones_=landing_zone_list(state);}catch(const std::exception&){zones_=Json::array();}
    QList<SilTabs::Item> items;for(const auto& zone:zones_){const auto problem=landing_zone_problem(zone);items<<SilTabs::Item{QString::fromStdString(zone.at("id")),QString::fromStdString(zone.value("name",std::string{})),landing_zone_enabled(zone),problem.empty()?QString{}:translated(catalog_,problem)};}
    tabs_->setItems(items);for(const auto& zone:zones_)fill(zone);tabs_->setMaximumHeight(items.isEmpty()?tabs_->tabBar()->sizeHint().height()+ui_pixels(this,10):QWIDGETSIZE_MAX);
    if(moved)map_->setPosition(launch[0],launch[1],false);draw();if(moved)map_->fit();shown_=true;
}
void AreaPage::draw(){
    // A zone that is not finished is drawn as far as its numbers go.
    const auto& schema=landing_zone_schema();std::vector<LandingZone> shapes;int current=-1;
    for(const auto& zone:zones_){LandingZone shape;shape.enabled=landing_zone_enabled(zone);shape.circle=zone.value("shape",std::string("Circle"))=="Circle";
        try{if(shape.circle){shape.latitude=schema.numeric_value("latitude",zone.at("latitude"));shape.longitude=schema.numeric_value("longitude",zone.at("longitude"));shape.radius=schema.numeric_value("radius",zone.at("radius"));}
            else for(const auto& at:zone.at("points"))shape.points.push_back({schema.numeric_value("latitude",at.at(0)),schema.numeric_value("longitude",at.at(1))});}catch(const std::exception&){shape.circle=false;shape.points.clear();}
        if(QString::fromStdString(zone.at("id"))==tabs_->current())current=int(shapes.size());shapes.push_back(std::move(shape));}
    map_->setZones(shapes,current);
}
void AreaPage::fill(const Json& zone){
    const auto id=QString::fromStdString(zone.at("id"));auto* pane=tabs_->pane(id);if(!pane)return;auto shown=zone;shown.erase("name");shown.erase("enabled");
    // Only a pane whose zone changed elsewhere (or in its form) is built again.
    const auto text=QString::fromStdString(shown.dump());if(pane->property("zone").toString()==text)return;
    const bool circle=zone.value("shape",std::string("Circle"))=="Circle";const auto points=zone.value("points",Json::array());const auto form=circle?QString("circle"):QString::number(points.size());const bool built=pane->property("form").toString()==form;pane->setProperty("zone",text);pane->setProperty("form",form);
    auto set=[&](const char* name,const Json& value){if(auto* entry=dynamic_cast<NumericEntry*>(pane->findChild<QWidget*>(QString(name))))entry->setValue(value);};
    if(built){if(circle)for(const char* field:{"latitude","longitude","radius"})set(field,zone.at(field));else for(size_t i=0;i<points.size();++i)for(int c:{0,1})set((QString(c?"longitude.":"latitude.")+QString::number(i)).toUtf8().constData(),points[i].at(size_t(c)));return;}
    auto* column=static_cast<QVBoxLayout*>(pane->layout());column->setContentsMargins(10,12,10,10);while(auto* item=column->takeAt(0)){if(auto* old=item->widget()){old->hide();old->setParent(this);old->deleteLater();}delete item;}
    auto* box=new QWidget(pane);auto* grid=new QGridLayout(box);grid->setContentsMargins(0,0,0,0);grid->setHorizontalSpacing(8);grid->setVerticalSpacing(8);
    auto label=[&](const std::string& key){return new QLabel(translated(catalog_,key),box);};const auto& schema=landing_zone_schema();
    auto entry=[&](const char* field,const QString& name,const Json& value,const std::function<void(Json&,const std::string&)>& store){
        auto* input=new NumericEntry(box,schema.field(field),catalog_);input->setObjectName(name);input->setFixedWidth(ui_pixels(this,130));input->setValue(value);
        connect(input,&QLineEdit::editingFinished,this,[this,id,input,store](){const auto value=input->text().trimmed().toStdString();auto zones=zones_;auto* zone=sil_item(zones,id);if(!zone)return;store(*zone,value);if(zones!=zones_&&changed)changed(QString::fromStdString(zones.dump()));});
        return sil_with_unit(box,input,QString::fromStdString(schema.field(field).value("unit",std::string{})));};
    QList<QPair<QString,QString>> choices;for(const auto& choice:schema.field("shape").at("choices"))choices<<qMakePair(translated(catalog_,schema.field("shape").at("choice_keys").at(choice.get<std::string>()).get<std::string>()),QString::fromStdString(choice));
    auto* shape=new ChoiceButtons(box,choices);shape->setObjectName("shape");shape->setValue(circle?"Circle":"Polygon");shape->changed=[this,id](const QString& value){edit([&](Json& zones){(*sil_item(zones,id))["shape"]=value.toStdString();});};
    int row=0;grid->addWidget(label("#LOC_Area_Shape_Label"),row,0);grid->addWidget(shape,row++,1,1,3,Qt::AlignLeft);
    if(circle)for(const char* field:{"latitude","longitude","radius"}){grid->addWidget(label(schema.field(field).at("label_key")),row,0);grid->addWidget(entry(field,field,zone.value(field,schema.field(field).at("default")),[key=std::string(field)](Json& zone,const std::string& value){if(zone.value(key,Json())!=value)zone[key]=value;}),row++,1,Qt::AlignLeft);}
    else{
        if(!points.empty()){grid->addWidget(label("#LOC_Common_Latitude_Label"),row,1);grid->addWidget(label("#LOC_Common_Longitude_Label"),row++,2);}
        for(size_t i=0;i<points.size();++i){grid->addWidget(new QLabel(QString::number(i+1),box),row,0,Qt::AlignRight|Qt::AlignVCenter);
            for(int c:{0,1})grid->addWidget(entry(c?"longitude":"latitude",QString(c?"longitude.":"latitude.")+QString::number(i),points[i].at(size_t(c)),[i,c](Json& zone,const std::string& value){auto& at=zone.at("points").at(i).at(size_t(c));if(at!=value)at=value;}),row,1+c,Qt::AlignLeft);
            grid->addWidget(sil_delete_button(box,catalog_,[this,id,i](){edit([&](Json& zones){auto& all=(*sil_item(zones,id))["points"];if(i<all.size())all.erase(all.begin()+std::ptrdiff_t(i));});}),row++,3);}
        grid->addWidget(sil_button(box,translated(catalog_,"#LOC_Area_AddPoint"),"area.add_point",[this,id](){const auto at=map_->centre();point(id,-1,at[0],at[1]);}),row++,1,Qt::AlignLeft);
    }
    grid->setColumnStretch(4,1);column->addWidget(box);column->addStretch();ui_spacing(pane);box->show();
}
}
