// The structure and control pages: bodies, fin sets, outline and SIL.
#include "GUI/window_parts.hpp"
#include "GUI/area_page.hpp"
namespace polaris::desktop {
namespace {
// Gives the SIL page the height that is left in the window, and not less than what it shows needs.
class FillHeight final:public QObject {
public:
    FillHeight(QScrollArea* scroll,QList<SilPage*> pages):QObject(scroll),scroll_(scroll),pages_(std::move(pages)){scroll->viewport()->installEventFilter(this);scroll->widget()->installEventFilter(this);timer_.setSingleShot(true);connect(&timer_,&QTimer::timeout,this,[this](){fit();});for(auto* page:pages_)page->sized=[this](){fit();};}
protected:bool eventFilter(QObject*,QEvent* event)override{if(event->type()==QEvent::Resize||event->type()==QEvent::LayoutRequest||event->type()==QEvent::Show)timer_.start(0);return false;}
private:QScrollArea* scroll_;QList<SilPage*> pages_;QTimer timer_;
    void fit(){for(auto* page:pages_)if(page->isVisible()){const int above=page->mapTo(scroll_->widget(),QPoint()).y(),height=std::max({ui_pixels(page,560),page->neededHeight(),scroll_->viewport()->height()-above-ui_pixels(page,44)});if(page->height()!=height||page->minimumHeight()!=height)page->setFixedHeight(height);}}
};
// Tabs ask only for the room of the page shown.
void fit_tabs(QTabWidget* tabs){for(int i=0;i<tabs->count();++i){static_cast<TabPage*>(tabs->widget(i))->current=i==tabs->currentIndex();tabs->widget(i)->updateGeometry();}tabs->updateGeometry();}
void hold_page(QWidget* inner){for(auto* parent=inner->parentWidget();parent;parent=parent->parentWidget())if(auto* scroll=dynamic_cast<SectionScroll*>(parent)){scroll->hold();return;}}
}
void Window::fill_height(QScrollArea* scroll){new FillHeight(scroll,{sil_pages_[0],sil_pages_[1]});}
void Window::body_node(QVBoxLayout* layout,const Json& node,const std::string& kind){
    auto* parent=layout->parentWidget();const bool payload=node.value("body",std::string{})=="payload";const auto body=QString::fromUtf8(payload?"payload":"vehicle");
    if(kind=="outline"){outline_=new StructureOutline(parent,schema_,catalog_);outline_->chosen=[this](bool chosen){if(auto* bodies=findChild<QTabWidget*>("structure.bodies"))bodies->setCurrentIndex(chosen);};layout->addWidget(outline_);return;}
    if(kind=="landing_zones"){area_page_=new AreaPage(catalog_,parent);area_page_->changed=[this](const QString& zones){update_field(landing_zones_key,zones.toStdString());};layout->addWidget(area_page_);return;}
    if(kind=="sil"){
        auto* page=new SilPage(catalog_,payload,parent);sil_pages_[payload]=page;page->changed=[this](const Json& values){if(values.size()==1)update_field(QString::fromStdString(values.begin().key()),values.begin().value());else apply_values(values);};page->history=[this](bool redo){replay_history(redo);};page->opened=[this,payload](){show_sil(payload);};layout->addWidget(page);return;}
    if(kind=="body_sections"){
        const auto id=QString::fromStdString(node.at("id"));auto* tabs=new SilViews(parent);tabs->setObjectName(id);
        for(const auto& entry:node.at("bodies")){
            auto* pane=new TabPage(tabs);auto* content=new QVBoxLayout(pane);content->setContentsMargins(10,12,10,10);content->setSpacing(4);if(entry.contains("enable_key"))render_nodes(content,Json::array({{{"layout","toggle_button_row"},{"key",entry.at("enable_key")}}}));
            QList<QPair<QString,QString>> choices;for(const auto& section:entry.at("sections"))choices.push_back({translated(catalog_,section.at("title_key")),QString::number(choices.size())});
            auto* sections=new ComponentSections(pane,choices);sections->setObjectName(id+"."+QString::fromStdString(entry.at("body")));
            for(const auto& section:entry.at("sections")){auto* widget=new QWidget(sections);auto* rows=new QVBoxLayout(widget);rows->setContentsMargins(0,0,0,0);rows->setSpacing(12);render_nodes(rows,section.at("children"));rows->addStretch();sections->addSection(widget);}
            sections->shown=[this,tabs](int){hold_page(tabs);tabs->updateGeometry();refresh_outline();};content->addWidget(sections);content->addStretch();tabs->addTab(pane,translated(catalog_,entry.at("title_key")));}
        connect(tabs,&QTabWidget::currentChanged,this,[this,tabs](int){hold_page(tabs);fit_tabs(tabs);refresh_outline();});fit_tabs(tabs);tabs->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);layout->addWidget(tabs);return;}
    if(kind=="fin_sets"){
        // One tab per set, and the optimisation beside them; it designs the set that was open last.
        auto* tabs=new SilViews(parent);tabs->setObjectName("structure.fins."+body);auto page=[&](const QString& title){auto* pane=new TabPage(tabs);auto* rows=new QVBoxLayout(pane);rows->setContentsMargins(10,12,10,10);rows->setSpacing(12);tabs->addTab(pane,title);return rows;};
        for(const auto& id:fin_set_ids()){
            const auto name=translated(catalog_,fin_set_title(id));auto* own=page(name);auto* section=new ToggleSection(own->parentWidget());section->group->hide();auto* text=new QLabel(name,section->head);section->head->layout()->addWidget(text);
            auto* toggle=new Toggle(section->head);toggle->setFixedSize(ui_pixels(this,52),ui_pixels(this,28));toggle->setObjectName(QString::fromStdString(fin_key(payload,id,"on")));toggle->setAccessibleName(name);section->head->layout()->addWidget(toggle);
            connect(toggle,&QToolButton::toggled,this,[this,payload,id](bool on){apply_values(fin_switch(state_,payload,id,on));});
            auto* rows=new QVBoxLayout(section->group);rows->setContentsMargins(8,18,8,8);rows->setSpacing(0);section->place();own->addWidget(section);own->addStretch();fin_sections_[payload][id]=section;}
        auto* last=page(translated(catalog_,"#LOC_FinDesign_Title"));build_fin_design(last,payload);last->addStretch();
        connect(tabs,&QTabWidget::currentChanged,this,[this,tabs,payload](int current){hold_page(tabs);fit_tabs(tabs);if(current<int(fin_set_ids().size()))choose_fin(payload,fin_set_ids()[size_t(current)]);refresh_outline();});fit_tabs(tabs);tabs->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);layout->addWidget(tabs);return;}
    // The groups of the control fins and the widths of their angles follow the sets: refresh_fins fills them.
    auto* box=new QWidget(parent);box->setObjectName(QString::fromStdString(kind)+"."+body);box->setProperty("fin_rows",QString::fromStdString(kind));box->setProperty("body",body);auto* rows=new QVBoxLayout(box);rows->setContentsMargins(0,0,0,0);rows->setSpacing(kind=="fin_widths"?0:12);layout->addWidget(box);
}
void Window::drop_fields(QWidget* owner){for(auto it=fields_.begin();it!=fields_.end();)if(owner->isAncestorOf(it.value()))it=fields_.erase(it);else ++it;}
void Window::refresh_fins(){
    bool built=false;std::optional<WidgetUpdateGuard> updates;QList<QWidget*> changed;auto build=[&](QWidget* widget){built=true;changed<<widget;if(!updates)updates.emplace(this);};
    for(bool payload:{false,true}){
        const auto sets=fin_sets(state_,payload);auto key=[&](const Json& set,const char* field){return fin_key(payload,set.at("id").get<std::string>(),field);};
        for(auto& [id,section]:fin_sections_[payload]){
            const Json* set=nullptr;for(const auto& each:*sets)if(each.at("id")==id)set=&each;const bool on=set,filled=!section->group->isHidden();
            if(auto* toggle=section->head->findChild<QToolButton*>()){QSignalBlocker block(toggle);toggle->setChecked(on);}if(on==filled)continue;build(section);
            auto* column=static_cast<QVBoxLayout*>(section->group->layout());while(auto* item=column->takeAt(0)){if(auto* old=item->widget()){drop_fields(old);old->hide();old->deleteLater();}delete item;}section->group->setVisible(on);if(!on)continue;
            Json rows=Json::array();rows.push_back({{"layout","slider_entry_row"},{"key",key(*set,"count")},{"from_",2},{"to",8},{"integer",true},{"width",4},{"entry_first",true}});rows.push_back({{"layout","field"},{"key",key(*set,"thickness")}});rows.push_back({{"layout","base_toggle_field"},{"key",key(*set,"position")}});
            for(const char* field:{"root","tip"})rows.push_back({{"layout","field"},{"key",key(*set,field)}});
            rows.push_back({{"layout","choice_stack_row"},{"mode_key",key(*set,"trailing_mode")},{"items",{{{"value","length"},{"key",key(*set,"trailing")}},{{"value","angle"},{"key",key(*set,"trailing_angle")}}}}});
            for(const char* field:{"span","azimuth"})rows.push_back({{"layout","field"},{"key",key(*set,field)}});
            auto* inner=new QWidget(section->group);auto* lines=new QVBoxLayout(inner);lines->setContentsMargins(0,0,0,0);lines->setSpacing(0);render_nodes(lines,rows);column->addWidget(inner);ui_spacing(inner);inner->show();}
        for(const char* kind:{"control_fins","fin_widths"})if(auto* box=findChild<QWidget*>(QString(kind)+(payload?".payload":".vehicle"))){
            const bool widths=box->property("fin_rows")=="fin_widths";QStringList made;for(const auto& set:*sets)made<<QString::fromStdString(set.at("id"))<<(widths?QString(fin_value(set,"control")==true?"1":"0"):QString::number(fin_count(set)));if(box->property("made")==made&&!box->property("made").isNull())continue;
            build(box);box->setProperty("made",made);drop_fields(box);auto* column=static_cast<QVBoxLayout*>(box->layout());while(auto* item=column->takeAt(0)){if(auto* old=item->widget()){old->hide();old->deleteLater();}delete item;}
            auto* inner=new QWidget(box);auto* rows=new QVBoxLayout(inner);rows->setContentsMargins(0,0,0,0);rows->setSpacing(widths?0:12);if(widths)rows->setContentsMargins(0,8,0,8);Json nodes=Json::array();
            for(const auto& set:*sets){const auto name=translated(catalog_,fin_set_title(set.at("id"))).toStdString();
                if(widths){if(fin_value(set,"control")==true)nodes.push_back({{"layout","uncertainty_row"},{"key",key(set,"angle_width")},{"label",name+" "+translated(catalog_,"#LOC_Control_FinWidth_Label").toStdString()}});continue;}
                const int count=fin_count(set);Json used=Json::array();
                for(int first=1;first<=count;first+=4){Json items=Json::array();for(int i=first;i<=std::min(count,first+3);++i)items.push_back({{"key",key(set,("angle_"+std::to_string(i)).c_str())},{"label_key","#LOC_Control_Fin_"+std::to_string(i)+"_Short"},{"width",8}});
                    used.push_back({{"layout","components_row"},{"label_key",first==1?"#LOC_Control_FinWidth_Label":""},{"tooltip_key","#LOC_Control_FinAngle_Tooltip"},{"items",items},{"sil_mark",true}});}
                Json servo=Json::array();for(const char* field:{"servo_neutral","servo_ratio","max_angle","max_rate"})servo.push_back({{"layout","field"},{"key",key(set,field)}});
                used.push_back({{"layout","field_group"},{"title_key","#LOC_Control_Servo_Title"},{"children",servo}});nodes.push_back({{"layout","toggle_section"},{"key",key(set,"control")},{"label",translated(catalog_,set.at("id")=="lower"?"#LOC_Control_LowerFins_Title":"#LOC_Control_UpperFins_Title").toStdString()},{"children",used}});}
            render_nodes(rows,nodes);if(!widths&&nodes.empty()){auto* none=new QLabel(translated(catalog_,"#LOC_Control_NoFins"),inner);none->setProperty("muted",true);rows->addWidget(none);}
            column->addWidget(inner);ui_spacing(inner);inner->show();}
    }
    if(!built)return;for(const auto& key:fields_.uniqueKeys())if(key.contains('/'))sync_field(key);
    for(const char* page:{"page.structure","page.control","page.uncertainty"})if(auto* pane=findChild<QWidget*>(page))align_labels(pane);refresh_enabled();refresh_uncertainty();refresh_variation_signs();for(auto* widget:changed)settle_layouts(widget);
}
void Window::show_outline(){
    if(!outline_)return;auto* bodies=findChild<QTabWidget*>("structure.bodies");if(!bodies)return;const bool payload=bodies->currentIndex()==1;auto* sections=dynamic_cast<ComponentSections*>(findChild<QWidget*>(payload?"structure.bodies.payload":"structure.bodies.vehicle"));const int current=sections?sections->current():-1;outline_->choose(payload,current==1,payload&&current==5);
}
// The drawing and the values of the structure page follow the inputs; a body whose inputs are not complete has no values.
void Window::refresh_structure(){
    if(!outline_)return;std::array<std::optional<BodySummary>,2> values;for(int i:{0,1})try{values[size_t(i)]=body_summary(schema_,state_,i==1);}catch(const std::exception&){}
    summaries_=values;for(bool payload:{false,true})refresh_fin_design(payload);refresh_outline();
}
void Window::refresh_outline(){if(!outline_)return;outline_->setState(state_,summaries_,fin_overlay());show_outline();}
void Window::show_sil(bool payload){
    select_page("control");if(auto* bodies=findChild<QTabWidget*>("control.bodies"))bodies->setCurrentIndex(payload);if(auto* sections=dynamic_cast<ComponentSections*>(findChild<QWidget*>(payload?"control.bodies.payload":"control.bodies.vehicle"));sections&&sil_pages_[payload])sections->reveal(sil_pages_[payload]);
}
SilPage* Window::changed_sil_page(){load_page("control");for(auto* page:sil_pages_)if(page&&page->takeChanged())return page;auto* bodies=findChild<QTabWidget*>("control.bodies");return sil_pages_[bodies&&bodies->currentIndex()==1];}
}
