#include "GUI/sil_presets.hpp"
#include <QScrollBar>
#include <QCoreApplication>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QRegularExpressionValidator>
#include <QPushButton>
#include <QScrollArea>

namespace polaris::desktop {
const Json& sil_field(const std::string& name){static const Json& fields=resource_json("settings_schema.json").at("sil_wiring").at("fields");return fields.at(name);}
namespace {
using Choices=QList<QPair<QString,QString>>;
const char* join_mark="、";
// What a sensor can give. A GPS gives its position and velocity in sentences; the other values are read from registers.
struct Quantity {const char *id,*text;std::vector<const char*> units;};
const std::vector<Quantity>& quantities(){static const std::vector<Quantity> all={
    {"accel_x","#LOC_SIL_AccelX",{"g","mg","m/s2"}},{"accel_y","#LOC_SIL_AccelY",{"g","mg","m/s2"}},{"accel_z","#LOC_SIL_AccelZ",{"g","mg","m/s2"}},{"gyro_x","#LOC_SIL_GyroX",{"deg/s","mdps","rad/s"}},{"gyro_y","#LOC_SIL_GyroY",{"deg/s","mdps","rad/s"}},{"gyro_z","#LOC_SIL_GyroZ",{"deg/s","mdps","rad/s"}},
    {"pressure","#LOC_SIL_PressureValue",{"hPa","Pa","kPa","bar"}},{"temperature","#LOC_SIL_Temperature",{"degC"}},{"position","#LOC_Common_Position_Label",{"m"}},{"velocity","#LOC_Common_Velocity_Label",{"m/s"}}};return all;}
const Quantity* quantity_of(const Json& row){for(const auto& item:quantities())if(row.value("quantity",std::string{})==item.id)return &item;return nullptr;}
bool in_sentences(const std::string& id){return id=="position"||id=="velocity";}
bool fits(const std::string& id,const Json& connections){bool uart=false;for(const auto& name:connections)uart|=name=="UART";return !connections.empty()&&uart==in_sentences(id);}
Json output_row(const Quantity& item){
    Json row={{"quantity",item.id},{"unit",item.units[0]},{"noise",0}};if(!in_sentences(item.id))row.update(Json{{"register",nullptr},{"type","int16"},{"order","little"},{"scale",1}});return row;
}
// The value of one count stands either in the output rows or in the measuring range of the three axes, which then share one unit.
struct Measured {const char *id,*text;};
constexpr Measured measured[]={{"accel","#LOC_Output_Custom_Insert_Acceleration"},{"gyro","#LOC_Common_AngularVelocity_Label"}};
void settle_ranges(Json& preset){
    std::map<std::string,std::string> units;for(auto& row:preset.at("outputs")){const auto id=row.value("quantity",std::string{});auto* range=sil_range(preset,id);
        if(range){row.erase("scale");row["unit"]=units.try_emplace(range->at("value"),row.at("unit").get<std::string>()).first->second;}else if(!in_sentences(id)&&row.value("type",std::string{})!="bme280"&&!row.contains("scale"))row["scale"]=1;}
    if(!preset.contains("ranges"))return;auto& ranges=preset["ranges"];for(size_t i=ranges.size();i--;)if(!units.count(ranges[i].at("value")))ranges.erase(ranges.begin()+i);if(ranges.empty())preset.erase("ranges");
}
QStringList function_names(){
    QStringList names={"digital","analog","power"};for(int bus:{0,1})for(const char* role:{"SDA","SCL"})names<<QString("I2C%1 %2").arg(bus).arg(role);for(int bus:{0,1})for(const char* role:{"SCK","MISO","MOSI","CS"})names<<QString("SPI%1 %2").arg(bus).arg(role);
    for(int bus:{0,1,2})for(const char* role:{"TX","RX"})names<<QString("UART%1 %2").arg(bus).arg(role);return names;
}
}
QString sil_hex(const Json& value){return value.is_number_integer()?"0x"+QString::number(value.get<int>(),16).toUpper().rightJustified(2,'0'):QString{};}
NumericEntry* sil_number(QWidget* parent,const Json& catalog,const char* field,const Json& value,int width,const std::function<void(const Json&)>& changed,bool optional){
    const auto& spec=sil_field(field);auto* entry=new NumericEntry(parent,spec,catalog);if(optional)entry->value_transform=[spec](const QString& raw){return raw.isEmpty()?spec.at("default"):Json(raw.toStdString());};entry->setValue(value);entry->setFixedWidth(ui_pixels(parent,width));
    auto schema=std::make_shared<app::StateSchema>(Json{{"format","polaris.settings-schema/1"},{"fields",{{"value",spec}}}});const bool integer=spec.at("type")=="int";
    QObject::connect(entry,&QLineEdit::editingFinished,entry,[entry,schema,integer,changed,optional](){auto raw=entry->text().trimmed().toStdString();if(optional&&raw.empty()){changed(nullptr);return;}try{double number=schema->numeric_value("value",raw);changed(integer?Json(std::int64_t(number)):Json(number));}catch(const std::exception&){changed(raw);}});
    return entry;
}
QString SilPresetDialog::text(const char* key)const{return translated(catalog_,key);}
SilPresetDialog::SilPresetDialog(const Json& catalog,const Json& items,bool boards,const QString& selected,QWidget* parent):QDialog(parent),catalog_(catalog),boards_(boards),items_(items){
    setObjectName(boards_?"sil.boards":"sil.sensors");setWindowTitle(text(boards_?"#LOC_SIL_BoardPresets":"#LOC_SIL_PartPresets"));resize(ui_pixels(this,1120),ui_pixels(this,680));setMinimumSize(ui_pixels(this,760),ui_pixels(this,420));
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(12,12,12,12);tabs_=new SilTabs(this,catalog_,186,false);layout->addWidget(tabs_,1);
    tabs_->selected=[this](const QString& id){fill(id);};tabs_->created=[this](){add();};
    tabs_->renamed=[this](const QString& id,const QString& name){(*item(id))["name"]=name.toStdString();sync(false);};
    tabs_->copied=[this](const QString& id){auto copy=*item(id);copy["id"]=sil_new_id();copy["name"]=sil_new_name(items_,QString::fromStdString(copy.at("name"))).toStdString();auto added=QString::fromStdString(copy.at("id"));items_.push_back(std::move(copy));sync(false);tabs_->select(added);};
    tabs_->removed=[this](const QString& id){sil_erase(items_,id);sync(false);};
    tabs_->moved=[this](const QStringList& ids){sil_reorder(items_,ids);if(history_)history_->record();};
    sync(false);tabs_->select(selected);fill(tabs_->current());ui_spacing(this);
    history_=new DialogHistory(this,catalog_,[this](){return items_;},[this](const Json& value){items_=value;sync(true);});
}
// A value still being typed is kept when the window closes.
void SilPresetDialog::done(int result){if(auto* focus=focusWidget())focus->clearFocus();QDialog::done(result);}
Json* SilPresetDialog::item(const QString& id){if(auto* value=sil_item(items_,id))return value;throw std::logic_error("Unknown SIL preset");}
void SilPresetDialog::sync(bool rebuild){
    QList<SilTabs::Item> tabs;for(const auto& value:items_)tabs<<SilTabs::Item{QString::fromStdString(value.at("id")),QString::fromStdString(value.value("name",std::string{}))};tabs_->setItems(tabs);
    if(rebuild)for(const auto& tab:tabs)if(tabs_->pane(tab.id)->layout()->count()&&tab.id!=tabs_->current())refill(tab.id);if(rebuild&&!tabs_->current().isEmpty())refill(tabs_->current());
    if(history_){history_->watch();history_->record();}
}
void SilPresetDialog::refill(const QString& id){auto* layout=tabs_->pane(id)->layout();WidgetUpdateGuard updates(tabs_);int scroll=0;if(auto* area=tabs_->pane(id)->findChild<QScrollArea*>())scroll=area->verticalScrollBar()->value();while(auto* old=layout->takeAt(0)){for(auto* child:old->widget()->findChildren<QObject*>())child->blockSignals(true);old->widget()->hide();old->widget()->deleteLater();delete old;}if(id==tabs_->current()){fill(id);if(auto* area=tabs_->pane(id)->findChild<QScrollArea*>()){// Final sizes before the next picture is drawn.
    area->show();layout->activate();area->widget()->layout()->activate();for(int pass=0;pass<3;++pass){QCoreApplication::sendPostedEvents(area,QEvent::LayoutRequest);QEvent request(QEvent::LayoutRequest);QCoreApplication::sendEvent(area,&request);}area->widget()->layout()->activate();area->verticalScrollBar()->setValue(scroll);}}}
void SilPresetDialog::fill(const QString& id){
    if(id.isEmpty())return;auto* pane=tabs_->pane(id);if(pane->layout()->count())return;auto* scroll=new QScrollArea(pane);scroll->setObjectName("sil.preset.scroll");scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);auto* content=new QWidget(scroll);
    if(boards_)board(content,id.toStdString());else sensor(content,id.toStdString());scroll->setWidget(content);pane->layout()->addWidget(scroll);ui_spacing(scroll);if(history_)history_->watch();
}
void SilPresetDialog::add(){
    auto id=sil_new_id();Json value={{"id",id},{"name",sil_new_name(items_,text("#LOC_Button_New")).toStdString()}};
    if(boards_)value.update(Json{{"left",Json::array()},{"right",Json::array()}});else value.update(Json{{"connections",Json::array()},{"addresses",Json::array()},{"delay_ms",0},{"outputs",Json::array()},{"identity",Json::array()}});
    items_.push_back(std::move(value));sync(false);tabs_->select(QString::fromStdString(id));
}
// ---- Board ----
QWidget* SilPresetDialog::pins(QWidget* parent,const std::string& id,const char* side,ReorderTable*& table){
    auto* group=new QGroupBox(text(std::string(side)=="left"?"#LOC_SIL_BoardLeft":"#LOC_SIL_BoardRight"),parent);auto* layout=new QVBoxLayout(group);auto list=[this,id,side]()->Json&{return (*item(QString::fromStdString(id)))[side];};
    const Json& rows=list();table=new ReorderTable(int(rows.size()),5,group);table->setObjectName(QString("sil.board.")+side);table->setHorizontalHeaderLabels({"",text("#LOC_SIL_PinLabel"),text("#LOC_SIL_PinNumber"),text("#LOC_SIL_PinFunctions"),""});table->verticalHeader()->hide();table->setShowGrid(false);table->setFrameShape(QFrame::NoFrame);
    table->setSelectionMode(QAbstractItemView::NoSelection);table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    const int widths[]={28,88,62,170,36};int width=0;for(int column=0;column<5;++column){table->setColumnWidth(column,ui_pixels(this,widths[column]));width+=ui_pixels(this,widths[column]);table->horizontalHeader()->setSectionResizeMode(column,QHeaderView::Fixed);}
    auto again=[this,id](){QTimer::singleShot(0,this,[this,id](){refill(QString::fromStdString(id));if(history_)history_->record();});};const int height=ui_pixels(this,36);
    for(int row=0;row<int(rows.size());++row){
        const auto& pin=rows[size_t(row)];table->setRowHeight(row,height);table->setItem(row,0,new QTableWidgetItem("≡"));auto edit=[list,row]()->Json&{return list()[size_t(row)];};
        auto* label=new QLineEdit(QString::fromStdString(pin.value("label",std::string{})),table);label->setObjectName(QString("sil.pin.%1.label.%2").arg(side).arg(row));label->setFixedWidth(ui_pixels(this,82));connect(label,&QLineEdit::editingFinished,this,[edit,label,again](){auto value=label->text().trimmed().toStdString();if(edit().value("label",std::string{})==value)return;edit()["label"]=value;again();});table->setCellWidget(row,1,centered_cell(label));
        auto* number=new QLineEdit(pin.value("number",Json()).is_number_integer()?QString::number(pin.at("number").get<int>()):QString{},table);number->setObjectName(QString("sil.pin.%1.number.%2").arg(side).arg(row));number->setFixedWidth(ui_pixels(this,56));number->setValidator(new QRegularExpressionValidator(QRegularExpression("\\d{0,3}"),number));connect(number,&QLineEdit::editingFinished,this,[edit,number](){edit()["number"]=number->text().isEmpty()?Json(nullptr):Json(number->text().toInt());});table->setCellWidget(row,2,centered_cell(number));
        auto* functions=new QToolButton(table);functions->setObjectName(QString("sil.pin.%1.functions.%2").arg(side).arg(row));functions->setFixedWidth(ui_pixels(this,164));functions->setPopupMode(QToolButton::InstantPopup);auto* menu=new SilCheckMenu(functions);functions->setMenu(menu);
        auto names=function_names();if(pin.contains("functions"))for(const auto& value:pin.at("functions")){auto name=QString::fromStdString(value.get<std::string>());if(!names.contains(name))names<<name;}
        auto title=[this](const QString& name){return name=="digital"?text("#LOC_SIL_PinDigital"):name=="analog"?text("#LOC_SIL_PinAnalog"):name=="power"?text("#LOC_SIL_Power"):name;};
        auto show=[this,edit,functions,title](){QStringList shown;for(const auto& value:edit().value("functions",Json::array()))shown<<title(QString::fromStdString(value.get<std::string>()));auto all=shown.join(QString::fromUtf8(join_mark));functions->setText(functions->fontMetrics().elidedText(all,Qt::ElideRight,ui_pixels(this,136)));functions->setToolTip(all);};
        for(const auto& name:names){auto* action=menu->addAction(title(name));action->setCheckable(true);auto has=pin.value("functions",Json::array());action->setChecked(std::find(has.begin(),has.end(),name.toStdString())!=has.end());
            connect(action,&QAction::toggled,this,[this,edit,show,name=name.toStdString()](bool on){auto& values=edit()["functions"];if(!values.is_array())values=Json::array();auto found=std::find(values.begin(),values.end(),name);if(on&&found==values.end())values.push_back(name);else if(!on&&found!=values.end())values.erase(found);show();if(history_)history_->record();});}
        show();table->setCellWidget(row,3,centered_cell(functions));
        table->setCellWidget(row,4,centered_cell(sil_delete_button(table,catalog_,[list,row,again](){list().erase(list().begin()+row);again();})));
    }
    table->setFixedSize(width+2,table->horizontalHeader()->sizeHint().height()+height*int(rows.size())+4);table->reordered=[list,again](int from,int to){move_row(list(),from,to);again();};
    layout->addWidget(table);auto* add=sil_button(group,text("#LOC_SIL_Add"),QString("sil.board.add.")+side,[list,again](){list().push_back({{"label",""},{"number",nullptr},{"functions",{"digital"}}});again();});layout->addWidget(add,0,Qt::AlignLeft);layout->addStretch();return group;
}
void SilPresetDialog::board(QWidget* pane,const std::string& id){
    auto* row=new QHBoxLayout(pane);row->setContentsMargins(8,8,8,8);row->setSpacing(12);ReorderTable *left=nullptr,*right=nullptr;auto* leftGroup=pins(pane,id,"left",left);auto* picture=new SilBoardPicture(pane);auto* rightGroup=pins(pane,id,"right",right);
    const auto& value=*item(QString::fromStdString(id));QStringList names[2];for(int side:{0,1})for(const auto& pin:value.value(side?"right":"left",Json::array()))names[side]<<QString::fromStdString(pin.value("label",std::string{}));picture->setPins(names[0],names[1]);
    picture->position=[picture,left,right](int side,int index){auto* table=side?right:left;return double(table->viewport()->mapTo(picture->parentWidget(),QPoint(0,table->rowViewportPosition(index)+table->rowHeight(index)/2)).y()-picture->y());};
    picture->setFixedHeight(ui_pixels(this,90)+ui_pixels(this,36)*std::max(1,int(std::max(names[0].size(),names[1].size()))));
    row->addStretch();row->addWidget(leftGroup,0,Qt::AlignTop);row->addWidget(picture,0,Qt::AlignTop);row->addWidget(rightGroup,0,Qt::AlignTop);row->addStretch();
}
// ---- Sensor or part ----
QWidget* SilPresetDialog::hexadecimal(QWidget* parent,const Json& value,int width,const std::function<void(const Json&)>& changed){
    auto* entry=new QLineEdit(sil_hex(value),parent);entry->setFixedWidth(ui_pixels(this,width));entry->setValidator(new QRegularExpressionValidator(QRegularExpression("(0[xX])?[0-9a-fA-F]{0,2}"),entry));
    connect(entry,&QLineEdit::editingFinished,this,[entry,changed](){auto raw=entry->text().trimmed();if(raw.startsWith("0x",Qt::CaseInsensitive))raw.remove(0,2);bool ok=false;int number=raw.toInt(&ok,16);Json value=ok?Json(number):Json(nullptr);entry->setText(sil_hex(value));changed(value);});return entry;
}
// One measuring range: the bits of a register that choose it and, for each setting, the value of one count.
void SilPresetDialog::range(QWidget* parent,QGridLayout* grid,int line,const Json& initial,const std::function<void(const Json&)>& changed,const std::function<void()>& again,QWidget* more){
    auto range=std::make_shared<Json>(initial);auto entries=std::make_shared<std::vector<NumericEntry*>>();auto above=[this](int most){return text("#LOC_Input_AboveMaximum").replace("<<1>>",QString::number(most));};
    // The limits of the inputs depend on each other.
    auto put=[range,entries,changed](const std::function<void(Json&)>& set){set(*range);changed(*range);for(auto* entry:*entries)entry->refreshValidity(true);};
    auto input=[&](const char* field,const Json& value,int width,const std::function<void(Json&,const Json&)>& set){auto* entry=sil_number(parent,catalog_,field,value,width,[put,set](const Json& v){put([&](Json& target){set(target,v);});});entries->push_back(entry);return entry;};
    auto name=range->at("value").get<std::string>();for(const auto& kind:measured)if(name==kind.id){auto* label=new QLabel(text(kind.text),parent);label->setFixedHeight(ui_control_height(parent));grid->addWidget(label,line,0,Qt::AlignTop);}
    grid->addWidget(hexadecimal(parent,range->at("register"),76,[put](const Json& v){put([&](Json& target){target["register"]=v;});}),line,1,Qt::AlignTop);
    auto* bit=input("sensor.bit",range->at("bit"),64,[](Json& target,const Json& v){target["bit"]=v;});bit->setObjectName("sil.part.range.bit."+QString::fromStdString(name));grid->addWidget(bit,line,2,Qt::AlignTop);
    auto* bits=input("sensor.bits",range->at("bits"),64,[](Json& target,const Json& v){target["bits"]=v;});bits->setObjectName("sil.part.range.bits."+QString::fromStdString(name));grid->addWidget(bits,line,3,Qt::AlignTop);
    bits->extra_validation=[range,above](double value){const auto& first=range->at("bit");return first.is_number()&&first.get<int>()+value>8?above(8-first.get<int>()):QString{};};
    auto* cells=new QWidget(parent);auto* table=new QGridLayout(cells);table->setContentsMargins(0,0,0,0);table->setHorizontalSpacing(6);table->setVerticalSpacing(4);const auto& steps=range->at("steps");constexpr int across=5;
    for(size_t i=0;i<steps.size();++i){
        const int row=int(i)/across*2,column=int(i)%across+1;if(column==1){table->addWidget(new QLabel(text("#LOC_SIL_RangeCode"),cells),row,0);table->addWidget(new QLabel(text("#LOC_SIL_Scale"),cells),row+1,0);}
        auto* code=input("sensor.code",steps[i][0],84,[i](Json& target,const Json& v){target["steps"][i][0]=v;});code->setObjectName(QString("sil.part.range.code.%1.%2").arg(QString::fromStdString(name)).arg(i));table->addWidget(code,row,column);
        code->extra_validation=[this,range,above,i](double value){const auto& width=range->at("bits");if(width.is_number()&&value>=1<<width.get<int>())return above((1<<width.get<int>())-1);const auto& all=range->at("steps");for(size_t k=0;k<all.size();++k)if(k!=i&&all[k][0].is_number()&&all[k][0]==value)return text("#LOC_SIL_RangeCodeTwice");return QString{};};
        auto* scale=input("sensor.step",steps[i][1],84,[i](Json& target,const Json& v){target["steps"][i][1]=v;});scale->preserve_precision=true;scale->setObjectName(QString("sil.part.range.step.%1.%2").arg(QString::fromStdString(name)).arg(i));table->addWidget(scale,row+1,column);
    }
    auto* buttons=new QVBoxLayout;buttons->setSpacing(4);const int last=int(steps.size())-1;
    auto button=[&](const char* sign,const char* use,const std::function<void(Json&)>& act){auto* result=new QToolButton(cells);result->setText(sign);result->setObjectName(QString("sil.part.range.%1.%2").arg(use).arg(QString::fromStdString(name)));result->setFixedSize(ui_pixels(this,UiMetrics::action_size),ui_control_height(this));connect(result,&QToolButton::clicked,this,[put,act,again](){put(act);again();});buttons->addWidget(result);return result;};
    button("+","add",[](Json& target){auto& all=target["steps"];const auto& before=all.back()[0];all.push_back(Json::array({before.is_number()?Json(before.get<int>()+1):Json(""),""}));});
    button("\xE2\x88\x92","remove",[](Json& target){auto& all=target["steps"];all.erase(all.size()-1);})->setEnabled(steps.size()>1);
    table->addLayout(buttons,last/across*2,last%across+2,2,1);grid->addWidget(cells,line,4,Qt::AlignLeft|Qt::AlignTop);grid->addWidget(more,line,5,Qt::AlignTop);for(auto* entry:*entries)entry->refreshValidity(true);
}
void SilPresetDialog::sensor(QWidget* pane,const std::string& id){
    auto value=[this,id]()->Json&{return *item(QString::fromStdString(id));};const Json& preset=value();auto again=[this,id,value](){settle_ranges(value());QTimer::singleShot(0,this,[this,id](){refill(QString::fromStdString(id));if(history_)history_->record();});};
    auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(8,8,8,8);layout->setSpacing(12);auto* top=new QHBoxLayout;auto label=[&](const char* key){top->addWidget(new QLabel(text(key),pane));};
    auto connections=preset.value("connections",Json::array());std::string joined;for(const auto& connection:connections)joined+=(joined.empty()?"":",")+connection.get<std::string>();const bool i2c=joined.find("I2C")!=std::string::npos,uart=joined=="UART";
    label("#LOC_SIL_Connection");auto* connection=dropdown(pane,{{"I2C","I2C"},{"SPI","SPI"},{QString::fromUtf8("I2C、SPI"),"I2C,SPI"},{"UART","UART"}},QString::fromStdString(joined),110);connection->setObjectName("sil.part.connection");top->addWidget(connection);
    connect(connection,&QComboBox::currentIndexChanged,this,[value,connection,again](){auto list=Json::array();for(const auto& name:connection->currentData().toString().split(','))if(!name.isEmpty())list.push_back(name.toStdString());auto& rows=value()["outputs"];for(size_t i=rows.size();i--;)if(!fits(rows[i].value("quantity",std::string{}),list))rows.erase(rows.begin()+i);if((value()["connections"]==Json::array({"UART"}))!=(list==Json::array({"UART"})))for(const char* key:{"baud","rate_hz"})value().erase(key);value()["connections"]=std::move(list);again();});
    if(i2c){top->addSpacing(10);label("#LOC_SIL_Address");QStringList addresses;for(const auto& address:preset.value("addresses",Json::array()))addresses<<sil_hex(address);auto* entry=new QLineEdit(addresses.join(", "),pane);entry->setObjectName("sil.part.addresses");entry->setFixedWidth(ui_pixels(this,150));top->addWidget(entry);
        connect(entry,&QLineEdit::editingFinished,this,[value,entry](){auto list=Json::array();QStringList shown;for(auto raw:entry->text().split(QRegularExpression("[,\\s、]+"),Qt::SkipEmptyParts)){if(raw.startsWith("0x",Qt::CaseInsensitive))raw.remove(0,2);bool ok=false;int address=raw.toInt(&ok,16);if(ok&&address>=0&&address<128){list.push_back(address);shown<<sil_hex(address);}}entry->setText(shown.join(", "));value()["addresses"]=std::move(list);});}
    auto entry=[&](const char* key,const char* field,const char* name,const Json& initial,int width,const char* unit,bool optional=false){top->addSpacing(10);label(key);auto* input=sil_number(pane,catalog_,field,preset.value(name,initial),width,[value,name](const Json& v){if(v.is_null())value().erase(name);else value()[name]=v;},optional);input->setObjectName(QString("sil.part.")+name);top->addWidget(sil_with_unit(pane,input,unit));};
    if(uart)entry("#LOC_SIL_Baud","sensor.baud","baud",9600,64,"bps");
    if(!joined.empty()){entry("#LOC_SIL_SamplingFrequency","sensor.rate_hz","rate_hz",uart?Json(1):Json(""),64,"Hz",!uart);entry("#LOC_SIL_MeasurementDelay","sensor.delay_ms","delay_ms",0,64,"ms");}
    top->addStretch();layout->addLayout(top);if(joined.empty()){layout->addStretch();return;}
    auto remove=[this,value,again](QWidget* parent,const char* list,size_t row){return sil_delete_button(parent,catalog_,[value,again,list,row](){auto& rows=value()[list];if(list==std::string("ranges")){const Json range=rows[row];for(auto& output:value()["outputs"])if(sil_range(value(),output.value("quantity",std::string{}))==&rows[row])output["scale"]=range.at("steps").empty()?Json(1):range.at("steps")[0][1];}rows.erase(rows.begin()+row);again();});};
    const auto& outputs=preset.at("outputs");bool registers=false;for(const auto& row:outputs)registers|=!uart&&row.value("type",std::string{})!="bme280";
    auto* group=new QGroupBox(text("#LOC_SIL_OutputData"),pane);auto* grid=new QGridLayout(group);grid->setHorizontalSpacing(8);grid->setVerticalSpacing(6);int column=0;auto heading=[&](const char* key,bool shown){if(shown)grid->addWidget(new QLabel(text(key),group),0,column);++column;};
    heading("#LOC_Common_Value_Label",!outputs.empty());heading("#LOC_SIL_Type",!uart&&!outputs.empty());for(const char* key:{"#LOC_SIL_Register","#LOC_SIL_ByteOrder","#LOC_SIL_Scale"})heading(key,registers);heading("#LOC_Common_Unit_Label",!outputs.empty());heading("#LOC_SIL_Noise",!outputs.empty());
    for(size_t row=0;row<outputs.size();++row){
        const auto& output=outputs[row];const auto* item=quantity_of(output);if(!item)continue;auto edit=[value,row]()->Json&{return value()["outputs"][row];};const int line=int(row)+1;const std::string kind=item->id;const bool calibrated=output.value("type",std::string{})=="bme280",ranged=sil_range(preset,kind)!=nullptr;auto put=[&](QWidget* widget,int at){grid->addWidget(widget,line,at);};
        auto select=[&](const Choices& choices,const char* key,int width,const char* fallback,int at,bool rebuild=false){auto* combo=dropdown(group,choices,QString::fromStdString(output.value(key,std::string(fallback))),width);combo->setObjectName(QString("sil.part.%1.%2").arg(key).arg(row));connect(combo,&QComboBox::currentIndexChanged,this,[this,value,edit,combo,key,rebuild,again](){const auto chosen=combo->currentData().toString().toStdString();if(auto* range=sil_range(value(),edit().at("quantity"));range&&key==std::string("unit")){for(auto& other:value()["outputs"])if(sil_range(value(),other.at("quantity"))==range)other[key]=chosen;}else edit()[key]=chosen;if(rebuild)again();else if(history_)history_->record();});put(combo,at);};
        auto* name=new QLabel(text(item->text),group);name->setMinimumWidth(ui_pixels(this,90));put(name,0);
        if(!uart){
            Choices kinds;for(int bits:{8,16,24,32})for(bool sign:{true,false})kinds.push_back({QString("%1bit %2").arg(bits).arg(text(sign?"#LOC_SIL_Signed":"#LOC_SIL_Unsigned")),QString("%1int%2").arg(sign?"":"u").arg(bits)});if(kind=="pressure"||kind=="temperature")kinds.push_back({"BME280 / BMP280","bme280"});select(kinds,"type",160,"int16",1,true);
            if(!calibrated){put(hexadecimal(group,output.value("register",Json()),76,[edit](const Json& v){edit()["register"]=v;}),2);select({{text("#LOC_SIL_LittleEndian"),"little"},{text("#LOC_SIL_BigEndian"),"big"}},"order",126,"little",3);if(ranged){auto* shown=new QLabel(text("#LOC_SIL_Range"),group);shown->setProperty("muted",true);put(shown,4);}else{auto* scale=sil_number(group,catalog_,"sensor.scale",output.value("scale",Json(1)),116,[edit](const Json& v){edit()["scale"]=v;});scale->preserve_precision=true;put(scale,4);}}}
        Choices choices;for(const char* unit:item->units)choices.push_back({QString::fromUtf8(std::string(unit)=="m/s2"?"m/s²":std::string(unit)=="degC"?"℃":unit),unit});select(choices,"unit",92,"",5,ranged);put(sil_number(group,catalog_,"sensor.noise",output.value("noise",Json(0)),84,[edit](const Json& v){edit()["noise"]=v;}),6);
        put(remove(group,"outputs",row),7);
    }
    // The list stays open while several values are chosen; they are added when it closes.
    using Missing=QList<QPair<QString,std::function<void()>>>;
    auto adder=[this,again](QWidget* parent,const char* name,const Missing& missing){
        auto* add=sil_button(parent,text("#LOC_SIL_Add"),name,[]{});add->setEnabled(!missing.isEmpty());
        connect(add,&QPushButton::clicked,this,[this,add,missing,again](){
            auto* menu=new SilCheckMenu(this);menu->setObjectName(add->objectName()+".menu");for(const auto& item:missing)menu->addAction(item.first)->setCheckable(true);
            connect(menu,&QMenu::aboutToHide,this,[menu,missing,again](){const auto actions=menu->actions();bool changed=false;for(int i=0;i<actions.size();++i)if(actions[i]->isChecked()){missing[i].second();changed=true;}menu->deleteLater();if(changed)again();});popup_below(menu,add);});
        return add;};
    Missing values;for(const auto& item:quantities())if(fits(item.id,connections)&&!sil_gives(preset,item.id))values.push_back({text(item.text),[value,item](){value()["outputs"].push_back(output_row(item));}});
    grid->addWidget(adder(group,"sil.part.output.add",values),int(outputs.size())+1,0,Qt::AlignLeft);grid->setColumnStretch(8,1);layout->addWidget(group);
    if(!uart){
        auto* ranges=new QGroupBox(text("#LOC_SIL_Range"),pane);auto* list=new QGridLayout(ranges);list->setHorizontalSpacing(8);list->setVerticalSpacing(10);const auto rows=preset.value("ranges",Json::array());int at=0;
        if(!rows.empty())for(const char* key:{"#LOC_Common_Value_Label","#LOC_SIL_Register","#LOC_SIL_RangeBit","#LOC_SIL_RangeBits"})list->addWidget(new QLabel(text(key),ranges),0,at++);
        for(size_t row=0;row<rows.size();++row)range(ranges,list,int(row)+1,rows[row],[value,row](const Json& v){value()["ranges"][row]=v;},again,remove(ranges,"ranges",row));
        Missing kinds;for(const auto& kind:measured){const std::string first=std::string(kind.id)+"_";for(const auto& output:outputs)if(output.value("quantity",std::string{}).rfind(first,0)==0&&!sil_range(preset,first)){
            kinds.push_back({text(kind.text),[value,id=std::string(kind.id),scale=output.value("scale",Json(1))](){auto& all=value()["ranges"];if(!all.is_array())all=Json::array();all.push_back({{"value",id},{"register",nullptr},{"bit",0},{"bits",1},{"steps",Json::array({Json::array({0,scale})})}});}});break;}}
        list->addWidget(adder(ranges,"sil.part.range.add",kinds),int(rows.size())+1,0,1,3,Qt::AlignLeft);list->setColumnStretch(6,1);layout->addWidget(ranges);
    }
    if(!uart){
        auto* fixed=new QGroupBox(text("#LOC_SIL_Identity"),pane);auto* table=new QGridLayout(fixed);table->setHorizontalSpacing(8);table->setVerticalSpacing(6);table->addWidget(new QLabel(text("#LOC_SIL_Register"),fixed),0,0);table->addWidget(new QLabel(text("#LOC_Common_Value_Label"),fixed),0,1);const auto& rows=preset.at("identity");
        for(size_t row=0;row<rows.size();++row){int at=0;for(const char* key:{"register","value"})table->addWidget(hexadecimal(fixed,rows[row].value(key,Json()),76,[value,row,key](const Json& v){value()["identity"][row][key]=v;}),int(row)+1,at++);table->addWidget(remove(fixed,"identity",row),int(row)+1,2);}
        table->addWidget(sil_button(fixed,text("#LOC_SIL_Add"),"sil.part.identity.add",[value,again](){value()["identity"].push_back({{"register",nullptr},{"value",nullptr}});again();}),int(rows.size())+1,0,1,2,Qt::AlignLeft);table->setColumnStretch(3,1);layout->addWidget(fixed);
    }
    layout->addStretch();
}
}
