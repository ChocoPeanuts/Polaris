// Custom outputs and the runs of the custom mode.
#include "GUI/window_parts.hpp"
#include "GUI/messages.hpp"
namespace polaris::desktop {
QWidget* Window::custom_list(QWidget* parent){
    custom_list_=new CustomOutputList(parent,output_,catalog_,[this](){return state_;},[this](const std::string& value){update_field("out.custom_outputs",value);});fields_.insert("out.custom_outputs",custom_list_);return custom_list_;
}
void Window::refresh_custom_comparisons(){
    if(!custom_comparisons_)return;WidgetUpdateGuard updates(custom_comparisons_);auto* grid=static_cast<QGridLayout*>(custom_comparisons_->layout());while(auto* item=grid->takeAt(0)){delete item->widget();delete item;}
    try{auto specs=Json::parse(state_.value("out.custom_outputs",std::string("[]")));auto flags=Json::parse(state_.value("out.custom_compare_outputs",std::string("{}")));if(!specs.is_array()||!flags.is_object())return;int count=0;
        for(const auto& spec:specs){if(spec.value("format",std::string{})!="png")continue;auto name=custom_output_filename(spec);auto* cell=new QWidget(custom_comparisons_);auto* row=new QHBoxLayout(cell);row->setContentsMargins(6,0,6,0);auto* toggle=new Toggle(cell,true);toggle->setObjectName("out.custom.compare."+name);toggle->setChecked(flags.value(name.toStdString(),false));row->addWidget(toggle);auto* label=new QLabel("compare_"+name,cell);label->setWordWrap(true);label->setMinimumWidth(0);label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);row->addWidget(label,1);grid->addWidget(cell,count/2,count%2);++count;
            connect(toggle,&QToolButton::toggled,this,[this,name](bool enabled){auto values=Json::parse(state_.at("out.custom_compare_outputs").get<std::string>());values[name.toStdString()]=enabled;update_field("out.custom_compare_outputs",values.dump());});
        }grid->setColumnStretch(0,1);grid->setColumnStretch(1,1);ui_spacing(custom_comparisons_);
    }catch(const std::exception&){ }
}

namespace {
Json* outline_group(Json& outline,const std::string& id){for(auto& node:outline)if(!node.contains("job")&&node.at("id")==id)return &node;return nullptr;}
void drop_job(Json& outline,const std::string& id){for(size_t i=0;i<outline.size();++i){auto& node=outline[i];if(node.contains("job")){if(node.at("job")==id){outline.erase(outline.begin()+i);return;}}else for(size_t k=0;k<node["jobs"].size();++k)if(node["jobs"][k]==id){node["jobs"].erase(node["jobs"].begin()+k);return;}}}
}
QWidget* Window::custom_jobs_panel(QWidget* parent){
    auto* pane=new QWidget(parent);auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(4,4,4,4);custom_jobs_empty_=new QLabel(translated(catalog_,"#LOC_CustomRun_Empty"),pane);layout->addWidget(custom_jobs_empty_);
    custom_jobs_=new ReorderTable(pane);custom_jobs_->setObjectName("custom.run.jobs");custom_jobs_->setColumnCount(4);custom_jobs_->horizontalHeader()->hide();custom_jobs_->verticalHeader()->hide();custom_jobs_->setShowGrid(false);custom_jobs_->setEditTriggers(QAbstractItemView::NoEditTriggers);custom_jobs_->setSelectionMode(QAbstractItemView::NoSelection);custom_jobs_->setColumnWidth(0,ui_pixels(this,28));custom_jobs_->setColumnWidth(1,ui_pixels(this,60));custom_jobs_->setColumnWidth(3,ui_pixels(this,40));custom_jobs_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Stretch);ui_cards(custom_jobs_);layout->addWidget(custom_jobs_);
    custom_jobs_->regrouped=[this](int from,int group,int after){move_custom_row(from,group,after);};
    connect(custom_jobs_,&QTableWidget::cellDoubleClicked,this,[this](int row,int column){if(column!=2)return;if(custom_jobs_->outline[size_t(row)].container)custom_jobs_->editItem(custom_jobs_->item(row,2));else edit_custom_job(custom_rows_[size_t(row)]);});
    connect(custom_jobs_,&QTableWidget::itemChanged,this,[this](QTableWidgetItem* item){
        if(item->column()!=2||size_t(item->row())>=custom_rows_.size())return;auto outline=custom_outline(state_);auto* group=outline_group(outline,custom_rows_[size_t(item->row())]);if(!group)return;
        const auto name=item->text().trimmed();{QSignalBlocker blocked(custom_jobs_);item->setText(name.isEmpty()?QString::fromStdString(group->at("name")):name);}if(!name.isEmpty()){(*group)["name"]=name.toStdString();update_field("sim.custom_groups",outline.dump());}});
    custom_jobs_->setContextMenuPolicy(Qt::CustomContextMenu);connect(custom_jobs_,&QWidget::customContextMenuRequested,this,[this](const QPoint& position){int row=custom_jobs_->rowAt(position.y());if(row>=0)custom_job_menu(row,custom_jobs_->viewport()->mapToGlobal(position));});
    auto* buttons=new QHBoxLayout;auto* add=new QPushButton(translated(catalog_,"#LOC_CustomRun_Add"),pane);add->setObjectName("custom.run.add");add->setProperty("state_key","sim.custom_jobs");fields_.insert("sim.custom_jobs",add);buttons->addWidget(add);connect(add,&QPushButton::clicked,this,[this](){edit_custom_job();});
    auto* group=new QPushButton(translated(catalog_,"#LOC_CustomRun_AddGroup"),pane);group->setObjectName("custom.run.add_group");group->setProperty("state_key","sim.custom_groups");fields_.insert("sim.custom_groups",group);buttons->addWidget(group);connect(group,&QPushButton::clicked,this,[this](){add_custom_group();});
    buttons->addStretch();layout->addLayout(buttons);
    refresh_custom_jobs();return pane;
}
void Window::refresh_custom_jobs(){
    if(!custom_jobs_)return;auto text=[this](const char* key){return state_.value(key,std::string("[]"));};
    const auto serialized=QString::fromStdString(text("sim.custom_jobs")+text("sim.custom_groups")+text("sim.custom_closed"));if(custom_jobs_->property("serialized").toString()==serialized)return;WidgetUpdateGuard updates(custom_jobs_->parentWidget());custom_jobs_->setProperty("serialized",serialized);
    try{
        const auto jobs=custom_jobs(state_),outline=custom_outline(state_),closed=Json::parse(text("sim.custom_closed"));auto find=[&](const Json& id)->const Json&{for(const auto& job:jobs)if(job.at("id")==id)return job;throw std::invalid_argument("#LOC_CustomRun_InvalidJobs");};
        struct Line{std::string id;QString text;bool enabled;QString count;};std::vector<Line> lines;std::vector<ReorderTable::Node> nodes;
        auto add=[&](const Json& id,int group,bool off){const auto& job=find(id);const auto mode=job.at("mode").get<std::string>();lines.push_back({id,QString::fromStdString(job.at("name"))+"  /  "+translated(catalog_,mode=="Single"?"#LOC_Common_Single_Label":mode=="Grid"?"#LOC_Common_Grid_Label":"#LOC_Common_MonteCarlo_Label"),job.value("enabled",true),{}});nodes.push_back({group,false,false,off});};
        for(const auto& node:outline)if(node.contains("job"))add(node.at("job"),-1,false);
            else{const bool enabled=node.at("enabled"),shut=std::find(closed.begin(),closed.end(),node.at("id"))!=closed.end();const auto& members=node.at("jobs");size_t active=0;for(const auto& id:members)active+=find(id).value("enabled",true);
                const int row=int(lines.size());lines.push_back({node.at("id"),QString::fromStdString(node.at("name")),enabled,QString("%1 / %2").arg(active).arg(members.size())});nodes.push_back({-1,true,shut,!enabled});if(!shut)for(const auto& id:members)add(id,row,!enabled);}
        custom_jobs_empty_->setText(translated(catalog_,"#LOC_CustomRun_Empty"));custom_jobs_empty_->setVisible(lines.empty());custom_jobs_->setVisible(!lines.empty());
        QString structure;for(size_t i=0;i<lines.size();++i)structure+=QString::fromStdString(lines[i].id)+'\n'+lines[i].text+'\n'+QString("%1 %2 %3\n").arg(nodes[i].group).arg(nodes[i].container).arg(nodes[i].closed);
        QSignalBlocker blocked(custom_jobs_);const bool rebuild=custom_jobs_->property("structure").toString()!=structure||custom_jobs_->rowCount()!=int(lines.size());const int height=ui_pixels(this,UiMetrics::row_height);
        if(rebuild){custom_jobs_->setProperty("structure",structure);custom_jobs_->setRowCount(0);custom_jobs_->setRowCount(int(lines.size()));custom_rows_.clear();for(const auto& line:lines)custom_rows_.push_back(line.id);}
        custom_jobs_->outline=nodes;
        for(size_t i=0;i<lines.size();++i){const int row=int(i);
            if(rebuild){
                custom_jobs_->setItem(row,0,new QTableWidgetItem("≡"));auto* item=new QTableWidgetItem(lines[i].text);custom_jobs_->setItem(row,2,item);custom_jobs_->setRowHeight(row,height);
                auto* toggle=new Toggle(custom_jobs_,true);toggle->setObjectName("custom.run.enabled");auto* cell=centered_cell(toggle);custom_jobs_->setCellWidget(row,1,cell);connect(toggle,&QToolButton::toggled,this,[this,row](bool enabled){enable_custom_row(row,enabled);});
                auto* more=more_button(custom_jobs_,catalog_);auto* end=centered_cell(more,Qt::AlignVCenter|Qt::AlignRight);end->layout()->setContentsMargins(0,0,ui_pixels(this,5),0);custom_jobs_->setCellWidget(row,3,end);connect(more,&QToolButton::clicked,this,[this,row,more](){custom_job_menu(row,more->mapToGlobal(QPoint(0,more->height())));});
                if(nodes[i].container){
                    auto* fold=new QToolButton(cell);fold->setObjectName("custom.run.fold");fold->setText(nodes[i].closed?"▶":"▼");fold->setStyleSheet("QToolButton {border:none;background:transparent;padding:0;}");fold->setFixedSize(ui_pixels(this,26),ui_pixels(this,26));cell->layout()->setContentsMargins(0,0,custom_jobs_->lead(row),0);fold->move(custom_jobs_->columnWidth(1)+ui_pixels(this,2),(height-fold->height())/2);fold->show();connect(fold,&QToolButton::clicked,this,[this,row](){fold_custom_group(row);});
                    auto* count=new QLabel(end);count->setObjectName("custom.run.count");count->setAlignment(Qt::AlignRight|Qt::AlignVCenter);static_cast<QBoxLayout*>(end->layout())->insertWidget(0,count,1);
                }
            }
            auto* toggle=custom_jobs_->cellWidget(row,1)->findChild<QToolButton*>("custom.run.enabled");{QSignalBlocker block(toggle);toggle->setChecked(lines[i].enabled);}if(auto* count=custom_jobs_->cellWidget(row,3)->findChild<QLabel*>("custom.run.count"))count->setText(lines[i].count);
        }
        custom_jobs_->setFixedHeight(int(lines.size())*height+ui_pixels(this,2));if(rebuild)ui_spacing(custom_jobs_);custom_jobs_->placeCells();custom_jobs_->viewport()->update();
    }catch(const std::exception& e){custom_jobs_empty_->setText(error_text(catalog_,e.what()));custom_jobs_empty_->show();custom_jobs_->hide();}
}
void Window::enable_custom_row(int row,bool enabled){
    const auto id=custom_rows_[size_t(row)];if(custom_jobs_->outline[size_t(row)].container){auto outline=custom_outline(state_);if(auto* group=outline_group(outline,id))(*group)["enabled"]=enabled;update_field("sim.custom_groups",outline.dump());return;}
    auto jobs=custom_jobs(state_);for(auto& job:jobs)if(job.at("id")==id)job["enabled"]=enabled;update_field("sim.custom_jobs",jobs.dump());
}
void Window::fold_custom_group(int row){
    const auto& id=custom_rows_[size_t(row)];const bool open=custom_jobs_->outline[size_t(row)].closed;Json closed=Json::array();
    for(const auto& node:custom_outline(state_))if(!node.contains("job")){const bool shut=node.at("id")==id?!open:[&]{for(size_t i=0;i<custom_rows_.size();++i)if(node.at("id")==custom_rows_[i])return custom_jobs_->outline[i].closed;return false;}();if(shut)closed.push_back(node.at("id"));}
    update_field("sim.custom_closed",closed.dump());
}
void Window::move_custom_row(int from,int group,int after){
    const auto id=custom_rows_[size_t(from)];auto outline=custom_outline(state_);const Json before=outline;
    // The place on the top level behind a row: behind its group when it is a member.
    auto behind=[&]{if(after<0)return size_t(0);const int owner=custom_jobs_->outline[size_t(after)].group;const auto& key=custom_rows_[size_t(owner>=0?owner:after)];for(size_t i=0;i<outline.size();++i)if(outline[i].value(outline[i].contains("job")?"job":"id",std::string{})==key)return i+1;return outline.size();};
    if(custom_jobs_->outline[size_t(from)].container){Json node;for(size_t i=0;i<outline.size();++i)if(!outline[i].contains("job")&&outline[i].at("id")==id){node=outline[i];outline.erase(outline.begin()+i);break;}outline.insert(outline.begin()+behind(),node);}
    else{drop_job(outline,id);
        if(group<0)outline.insert(outline.begin()+behind(),Json{{"job",id}});
        else if(auto* node=outline_group(outline,custom_rows_[size_t(group)])){auto& members=(*node)["jobs"];size_t at=after==-2?members.size():0;if(after>=0)for(size_t i=0;i<members.size();++i)if(members[i]==custom_rows_[size_t(after)])at=i+1;members.insert(members.begin()+at,id);}}
    if(outline!=before)update_field("sim.custom_groups",outline.dump());
}
void Window::add_custom_group(){
    auto outline=custom_outline(state_);const auto base=translated(catalog_,"#LOC_CustomRun_Group");QString name;for(int n=1;;++n){name=base+QString::number(n);bool taken=false;for(const auto& node:outline)taken|=!node.contains("job")&&QString::fromStdString(node.at("name"))==name;if(!taken)break;}
    outline.push_back({{"id",QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString()},{"name",name.toStdString()},{"enabled",true},{"jobs",Json::array()}});update_field("sim.custom_groups",outline.dump());
    refresh_custom_jobs();const int row=custom_jobs_->rowCount()-1;for(QWidget* p=custom_jobs_->parentWidget();p;p=p->parentWidget())if(auto* area=qobject_cast<QScrollArea*>(p)){QTimer::singleShot(0,this,[this,area](){area->ensureWidgetVisible(custom_jobs_->parentWidget()->findChild<QPushButton*>("custom.run.add_group"));});break;}
    custom_jobs_->editItem(custom_jobs_->item(row,2));
}
void Window::edit_custom_job(const std::string& id,const std::string& group){
    const auto shown=std::find(custom_rows_.begin(),custom_rows_.end(),id);EditingRowGuard highlight(custom_jobs_,shown==custom_rows_.end()?-1:int(shown-custom_rows_.begin()));
    try{auto jobs=custom_jobs(state_);Json* job=nullptr;for(auto& value:jobs)if(value.at("id")==id)job=&value;CustomRunEditor editor(schema_,state_,job?*job:Json::object(),catalog_,this);if(editor.exec()!=QDialog::Accepted)return;if(job)*job=editor.result();else jobs.push_back(editor.result());validate_custom_jobs(schema_,state_,jobs,false);
        Json values={{"sim.custom_jobs",jobs.dump()}};if(!group.empty()){auto outline=custom_outline(state_);if(auto* node=outline_group(outline,group))(*node)["jobs"].push_back(editor.result().at("id"));values["sim.custom_groups"]=outline.dump();}
        apply_values(values);
    }catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_CustomRun_Title"),error_text(catalog_,e.what()));}
}
void Window::delete_custom_row(const std::string& id){
    auto jobs=custom_jobs(state_),outline=custom_outline(state_);auto erase=[&](const Json& key){for(size_t i=0;i<jobs.size();++i)if(jobs[i].at("id")==key){jobs.erase(jobs.begin()+i);return;}};
    if(auto* group=outline_group(outline,id)){const Json members=group->at("jobs");bool all=false;
        if(!members.empty()&&!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Dialog_Confirm_Title"),translated(catalog_,"#LOC_CustomRun_DeleteGroup_Message").replace("<<1>>",QString::fromStdString(group->at("name"))),{},{},translated(catalog_,"#LOC_CustomRun_DeleteJobs_Option"),&all))return;
        const auto at=group-&outline[0];outline.erase(outline.begin()+at);for(size_t i=0;i<members.size();++i)if(all)erase(members[i]);else outline.insert(outline.begin()+at+i,Json{{"job",members[i]}});
    }else{drop_job(outline,id);erase(id);}
    apply_values({{"sim.custom_jobs",jobs.dump()},{"sim.custom_groups",outline.dump()}});
}
void Window::custom_job_menu(int row,const QPoint& global){
    if(row<0||size_t(row)>=custom_rows_.size())return;const auto id=custom_rows_[size_t(row)];auto* menu=popup_menu(this);
    if(custom_jobs_->outline[size_t(row)].container){menu_action(menu,translated(catalog_,"#LOC_Button_Rename"),this,[this,row](){if(row<custom_jobs_->rowCount())custom_jobs_->editItem(custom_jobs_->item(row,2));});menu_action(menu,translated(catalog_,"#LOC_CustomRun_Add"),this,[this,id](){edit_custom_job({},id);});}
    else menu_action(menu,translated(catalog_,"#LOC_Button_Edit"),this,[this,id](){edit_custom_job(id);});
    menu_action(menu,translated(catalog_,"#LOC_Button_Delete"),this,[this,id](){delete_custom_row(id);});menu->popup(global);
}
}
