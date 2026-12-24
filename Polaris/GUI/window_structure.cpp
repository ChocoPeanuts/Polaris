// The structure and control pages: bodies, fin sets, outline and SIL.
#include "GUI/window_parts.hpp"
#include "GUI/area_page.hpp"
namespace polaris::desktop {
namespace {
// Gives the SIL page the height that is left in the window, and not less than it needs to work with.
class FillHeight final:public QObject {
public:
    FillHeight(QScrollArea* scroll,QList<QWidget*> pages):QObject(scroll),scroll_(scroll),pages_(std::move(pages)){scroll->viewport()->installEventFilter(this);scroll->widget()->installEventFilter(this);timer_.setSingleShot(true);connect(&timer_,&QTimer::timeout,this,[this](){fit();});}
protected:bool eventFilter(QObject*,QEvent* event)override{if(event->type()==QEvent::Resize||event->type()==QEvent::LayoutRequest||event->type()==QEvent::Show)timer_.start(0);return false;}
private:QScrollArea* scroll_;QList<QWidget*> pages_;QTimer timer_;
    void fit(){for(auto* page:pages_)if(page->isVisible()){const int above=page->mapTo(scroll_->widget(),QPoint()).y(),height=std::max(ui_pixels(page,560),scroll_->viewport()->height()-above-ui_pixels(page,44));if(page->height()!=height||page->minimumHeight()!=height)page->setFixedHeight(height);}}
};
void hold_page(QWidget* inner){for(auto* parent=inner->parentWidget();parent;parent=parent->parentWidget())if(auto* scroll=dynamic_cast<SectionScroll*>(parent)){scroll->hold();return;}}
}
void Window::fill_height(QScrollArea* scroll){new FillHeight(scroll,{sil_pages_[0],sil_pages_[1]});}
void Window::body_node(QVBoxLayout* layout,const Json& node,const std::string& kind){
    auto* parent=layout->parentWidget();const bool payload=node.value("body",std::string{})=="payload";const auto body=QString::fromUtf8(payload?"payload":"vehicle");
    if(kind=="outline"){outline_=new StructureOutline(parent,schema_,catalog_);outline_->chosen=[this](bool chosen){if(auto* bodies=findChild<QTabWidget*>("structure.bodies"))bodies->setCurrentIndex(chosen);};layout->addWidget(outline_);return;}
    if(kind=="landing_zones"){area_page_=new AreaPage(catalog_,parent);area_page_->changed=[this](const QString& zones){update_field(landing_zones_key,zones.toStdString());};area_page_->number=[this](double value){const int decimals=automatic_input_decimals(ui_settings());return decimals<0?QString::number(value,'f',8):automatic_input_number(value,decimals);};layout->addWidget(area_page_);return;}
    if(kind=="shape_aero"){auto* values=new ShapeCoefficients(parent,catalog_);coefficients_[payload]=values;layout->addWidget(values);return;}
    if(kind=="sil"){
        auto* page=new SilPage(catalog_,payload,parent);sil_pages_[payload]=page;page->changed=[this](const Json& values){if(values.size()==1)update_field(QString::fromStdString(values.begin().key()),values.begin().value());else apply_values(values);};page->history=[this](bool redo){replay_history(redo);};page->opened=[this,payload](){show_sil(payload);};layout->addWidget(page);return;}
    if(kind=="body_sections"){
        const auto id=QString::fromStdString(node.at("id"));auto* tabs=new SilViews(parent);tabs->setObjectName(id);
        for(const auto& entry:node.at("bodies")){
            auto* pane=new TabPage(tabs);auto* content=new QVBoxLayout(pane);content->setContentsMargins(10,12,10,10);content->setSpacing(4);if(entry.contains("enable_key"))render_nodes(content,Json::array({{{"layout","toggle_button_row"},{"key",entry.at("enable_key")}}}));
            QList<QPair<QString,QString>> choices;for(const auto& section:entry.at("sections"))choices.push_back({translated(catalog_,section.at("title_key")),QString::number(choices.size())});
            auto* sections=new ComponentSections(pane,choices);sections->setObjectName(id+"."+QString::fromStdString(entry.at("body")));
            for(const auto& section:entry.at("sections")){auto* widget=new QWidget(sections);auto* rows=new QVBoxLayout(widget);rows->setContentsMargins(0,0,0,0);rows->setSpacing(12);render_nodes(rows,section.at("children"));rows->addStretch();sections->addSection(widget);}
            sections->shown=[this,tabs](int){hold_page(tabs);tabs->updateGeometry();show_outline();};content->addWidget(sections);content->addStretch();tabs->addTab(pane,translated(catalog_,entry.at("title_key")));}
        auto fit=[tabs](int current){for(int i=0;i<tabs->count();++i){static_cast<TabPage*>(tabs->widget(i))->current=i==current;tabs->widget(i)->updateGeometry();}tabs->updateGeometry();};
        connect(tabs,&QTabWidget::currentChanged,this,[this,tabs,fit](int current){hold_page(tabs);fit(current);show_outline();});fit(0);tabs->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);layout->addWidget(tabs);return;}
    if(kind=="fin_sets"){
        const auto list=QString::fromUtf8(fin_list_key(payload));auto* tabs=new SilTabs(parent,catalog_,170,false,"#LOC_SIL_Add");tabs->setObjectName("fins."+list);tabs->setProperty("body",body);fin_tabs_[payload]=tabs;
        auto edit=[this,payload,list](const std::function<void(Json&)>& change){commit_focused_edit();auto sets=*fin_sets(state_,payload);change(sets);update_field(list,sets.dump());};
        tabs->created=[this,edit,tabs](){const auto id=sil_new_id();edit([&](Json& sets){sets.push_back({{"id",id},{"name",sil_new_name(sets,translated(catalog_,"#LOC_Structure_FinName")).toStdString()}});});tabs->select(QString::fromStdString(id));};
        tabs->renamed=[edit](const QString& id,const QString& name){edit([&](Json& sets){(*sil_item(sets,id))["name"]=name.toStdString();});};
        tabs->copied=[edit,tabs](const QString& id){const auto added=sil_new_id();edit([&](Json& sets){Json copy=*sil_item(sets,id);copy["id"]=added;copy["name"]=sil_new_name(sets,QString::fromStdString(copy.at("name"))).toStdString();sets.push_back(std::move(copy));});tabs->select(QString::fromStdString(added));};
        tabs->removed=[edit](const QString& id){edit([&](Json& sets){sil_erase(sets,id);});};tabs->moved=[edit](const QStringList& ids){edit([&](Json& sets){sil_reorder(sets,ids);});};
        layout->addWidget(tabs);return;}
    // The groups of the control fins and the widths of their angles follow the sets: refresh_fins fills them.
    auto* box=new QWidget(parent);box->setObjectName(QString::fromStdString(kind)+"."+body);box->setProperty("fin_rows",QString::fromStdString(kind));box->setProperty("body",body);auto* rows=new QVBoxLayout(box);rows->setContentsMargins(0,0,0,0);rows->setSpacing(kind=="fin_widths"?0:12);layout->addWidget(box);
}
void Window::drop_fields(QWidget* owner){for(auto it=fields_.begin();it!=fields_.end();)if(owner->isAncestorOf(it.value()))it=fields_.erase(it);else ++it;}
void Window::refresh_fins(){
    bool built=false;
    for(bool payload:{false,true}){
        const auto sets=fin_sets(state_,payload);auto key=[&](const Json& set,const char* field){return fin_key(payload,set.at("id").get<std::string>(),field);};
        if(auto* tabs=fin_tabs_[payload]){
            QList<SilTabs::Item> items;QSet<QString> ids;for(const auto& set:*sets){const auto id=QString::fromStdString(set.at("id"));ids<<id;items<<SilTabs::Item{id,QString::fromStdString(set.value("name",std::string{}))};}
            for(int i=0;i<tabs->count();++i)if(!ids.contains(tabs->widget(i)->property("item").toString()))drop_fields(tabs->widget(i));
            tabs->setItems(items);
            for(const auto& set:*sets){auto* pane=tabs->pane(QString::fromStdString(set.at("id")));if(pane->property("filled").toBool())continue;pane->setProperty("filled",true);pane->layout()->setContentsMargins(10,12,10,10);
                Json rows=Json::array();rows.push_back({{"layout","slider_entry_row"},{"key",key(set,"count")},{"from_",2},{"to",8},{"integer",true},{"width",4},{"entry_first",true}});rows.push_back({{"layout","field"},{"key",key(set,"thickness")}});rows.push_back({{"layout","base_toggle_field"},{"key",key(set,"position")}});
                for(const char* field:{"root","tip"})rows.push_back({{"layout","field"},{"key",key(set,field)}});
                rows.push_back({{"layout","choice_stack_row"},{"mode_key",key(set,"trailing_mode")},{"items",{{{"value","length"},{"key",key(set,"trailing")}},{{"value","angle"},{"key",key(set,"trailing_angle")}}}}});
                for(const char* field:{"span","azimuth"})rows.push_back({{"layout","field"},{"key",key(set,field)}});
                auto* column=static_cast<QVBoxLayout*>(pane->layout());render_nodes(column,rows);column->addStretch();ui_spacing(pane);built=true;}
            const int height=items.isEmpty()?tabs->tabBar()->sizeHint().height()+ui_pixels(this,10):QWIDGETSIZE_MAX;if(tabs->maximumHeight()!=height)tabs->setMaximumHeight(height);
        }
        for(const char* kind:{"control_fins","fin_widths"})if(auto* box=findChild<QWidget*>(QString(kind)+(payload?".payload":".vehicle"))){
            const bool widths=box->property("fin_rows")=="fin_widths";QStringList made;for(const auto& set:*sets)made<<QString::fromStdString(set.at("id"))<<QString::fromStdString(set.value("name",std::string{}))<<(widths?QString(fin_value(set,"control")==true?"1":"0"):QString::number(fin_count(set)));if(box->property("made")==made&&!box->property("made").isNull())continue;
            box->setProperty("made",made);drop_fields(box);auto* column=static_cast<QVBoxLayout*>(box->layout());while(auto* item=column->takeAt(0)){if(auto* old=item->widget()){old->hide();old->deleteLater();}delete item;}
            auto* inner=new QWidget(box);auto* rows=new QVBoxLayout(inner);rows->setContentsMargins(0,0,0,0);rows->setSpacing(widths?0:12);if(widths)rows->setContentsMargins(0,8,0,8);Json nodes=Json::array();
            for(const auto& set:*sets){const auto name=set.value("name",std::string{});
                if(widths){if(fin_value(set,"control")==true)nodes.push_back({{"layout","uncertainty_row"},{"key",key(set,"angle_width")},{"label",name+" "+translated(catalog_,"#LOC_Control_FinWidth_Label").toStdString()}});continue;}
                const int count=fin_count(set);Json group=Json::array();group.push_back({{"layout","toggle_button_row"},{"key",key(set,"control")}});Json used=Json::array();
                for(int first=1;first<=count;first+=4){Json items=Json::array();for(int i=first;i<=std::min(count,first+3);++i)items.push_back({{"key",key(set,("angle_"+std::to_string(i)).c_str())},{"label_key","#LOC_Control_Fin_"+std::to_string(i)+"_Short"},{"width",8}});
                    used.push_back({{"layout","components_row"},{"label_key",first==1?"#LOC_Control_FinWidth_Label":""},{"tooltip_key","#LOC_Control_FinAngle_Tooltip"},{"items",items},{"sil_mark",true}});}
                Json servo=Json::array();for(const char* field:{"servo_neutral","servo_ratio","max_angle","max_rate"})servo.push_back({{"layout","field"},{"key",key(set,field)}});
                used.push_back({{"layout","field_group"},{"title_key","#LOC_Control_Servo_Title"},{"children",servo}});group.push_back({{"layout","field_group"},{"visible_by",key(set,"control")},{"children",used}});
                nodes.push_back({{"layout","section"},{"title",name},{"children",group}});}
            render_nodes(rows,nodes);if(!widths&&nodes.empty()){auto* none=new QLabel(translated(catalog_,"#LOC_Control_NoFins"),inner);none->setProperty("muted",true);rows->addWidget(none);}
            column->addWidget(inner);ui_spacing(inner);inner->show();built=true;}
    }
    if(!built)return;for(const auto& key:fields_.uniqueKeys())if(key.contains('/'))sync_field(key);
    for(const char* page:{"page.structure","page.control","page.uncertainty"})if(auto* pane=findChild<QWidget*>(page))align_labels(pane);refresh_enabled();refresh_uncertainty();refresh_variation_signs();
}
void Window::show_outline(){
    if(!outline_)return;auto* bodies=findChild<QTabWidget*>("structure.bodies");if(!bodies)return;const bool payload=bodies->currentIndex()==1;auto* sections=dynamic_cast<ComponentSections*>(findChild<QWidget*>(payload?"structure.bodies.payload":"structure.bodies.vehicle"));const int current=sections?sections->current():-1;outline_->choose(payload,current==1,payload&&current==5);
}
// The drawing and the values of the structure page follow the inputs; a body whose inputs are not complete has no values.
void Window::refresh_structure(){
    if(!outline_)return;std::array<std::optional<BodySummary>,2> values;for(int i:{0,1})try{values[size_t(i)]=body_summary(schema_,state_,i==1);}catch(const std::exception&){}
    outline_->setState(state_,values);for(int i:{0,1})if(coefficients_[i])coefficients_[i]->setValues(state_.value(i?"payload.aero.model":"aero.model",std::string{})=="Shape"?values[size_t(i)]:std::nullopt);show_outline();
}
void Window::show_sil(bool payload){
    select_page("control");if(auto* bodies=findChild<QTabWidget*>("control.bodies"))bodies->setCurrentIndex(payload);if(auto* sections=dynamic_cast<ComponentSections*>(findChild<QWidget*>(payload?"control.bodies.payload":"control.bodies.vehicle"));sections&&sil_pages_[payload])sections->reveal(sil_pages_[payload]);
}
SilPage* Window::changed_sil_page(){load_page("control");for(auto* page:sil_pages_)if(page&&page->takeChanged())return page;auto* bodies=findChild<QTabWidget*>("control.bodies");return sil_pages_[bodies&&bodies->currentIndex()==1];}
}
