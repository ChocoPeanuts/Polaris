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

QWidget* Window::custom_jobs_panel(QWidget* parent){
    auto* pane=new QWidget(parent);auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(4,4,4,4);custom_jobs_empty_=new QLabel(translated(catalog_,"#LOC_CustomRun_Empty"),pane);layout->addWidget(custom_jobs_empty_);
    custom_jobs_=new ReorderTable(pane);custom_jobs_->setObjectName("custom.run.jobs");custom_jobs_->setColumnCount(4);custom_jobs_->horizontalHeader()->hide();custom_jobs_->verticalHeader()->hide();custom_jobs_->setShowGrid(false);custom_jobs_->setEditTriggers(QAbstractItemView::NoEditTriggers);custom_jobs_->setSelectionMode(QAbstractItemView::NoSelection);custom_jobs_->setColumnWidth(0,ui_pixels(this,28));custom_jobs_->setColumnWidth(1,ui_pixels(this,60));custom_jobs_->setColumnWidth(3,ui_pixels(this,40));custom_jobs_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Stretch);ui_cards(custom_jobs_);layout->addWidget(custom_jobs_);
    custom_jobs_->reordered=[this](int from,int to){auto jobs=custom_jobs(state_);move_row(jobs,from,to);update_field("sim.custom_jobs",jobs.dump());};connect(custom_jobs_,&QTableWidget::cellDoubleClicked,this,[this](int row,int column){if(column==2)edit_custom_job(row);});
    custom_jobs_->setContextMenuPolicy(Qt::CustomContextMenu);connect(custom_jobs_,&QWidget::customContextMenuRequested,this,[this](const QPoint& position){int row=custom_jobs_->rowAt(position.y());if(row>=0)custom_job_menu(row,custom_jobs_->viewport()->mapToGlobal(position));});
    auto* buttons=new QHBoxLayout;auto* add=new QPushButton(translated(catalog_,"#LOC_CustomRun_Add"),pane);add->setObjectName("custom.run.add");add->setProperty("state_key","sim.custom_jobs");fields_.insert("sim.custom_jobs",add);buttons->addWidget(add);connect(add,&QPushButton::clicked,this,[this](){edit_custom_job();});
    buttons->addStretch();layout->addLayout(buttons);
    refresh_custom_jobs();return pane;
}
void Window::refresh_custom_jobs(){
    if(!custom_jobs_)return;auto serialized=QString::fromStdString(state_.value("sim.custom_jobs",std::string("[]")));if(custom_jobs_->property("serialized").toString()==serialized)return;WidgetUpdateGuard updates(custom_jobs_->parentWidget());custom_jobs_->setProperty("serialized",serialized);
    try{auto jobs=custom_jobs(state_);custom_jobs_empty_->setText(translated(catalog_,"#LOC_CustomRun_Empty"));custom_jobs_empty_->setVisible(jobs.empty());custom_jobs_->setVisible(!jobs.empty());auto structure=jobs;for(auto& job:structure)job.erase("enabled");auto signature=QString::fromStdString(structure.dump());if(custom_jobs_->property("structure").toString()==signature&&custom_jobs_->rowCount()==int(jobs.size())){for(size_t i=0;i<jobs.size();++i){auto* toggle=custom_jobs_->cellWidget(int(i),1)->findChild<QToolButton*>();QSignalBlocker block(toggle);toggle->setChecked(jobs[i].value("enabled",true));}return;}custom_jobs_->setProperty("structure",signature);custom_jobs_->setRowCount(0);custom_jobs_->setRowCount(int(jobs.size()));for(size_t i=0;i<jobs.size();++i){int row=int(i);custom_jobs_->setItem(row,0,new QTableWidgetItem("≡"));auto* toggle=new Toggle(custom_jobs_,true);toggle->setChecked(jobs[i].value("enabled",true));custom_jobs_->setCellWidget(row,1,centered_cell(toggle));auto mode=jobs[i].at("mode").get<std::string>();auto label=translated(catalog_,mode=="Single"?"#LOC_Common_Single_Label":mode=="Grid"?"#LOC_Common_Grid_Label":"#LOC_Common_MonteCarlo_Label");auto* item=new QTableWidgetItem(QString::fromStdString(jobs[i].at("name"))+"  /  "+label);custom_jobs_->setItem(row,2,item);auto* more=more_button(custom_jobs_,catalog_);custom_jobs_->setCellWidget(row,3,centered_cell(more));custom_jobs_->setRowHeight(row,ui_pixels(this,UiMetrics::row_height));connect(toggle,&QToolButton::toggled,this,[this,i](bool enabled){auto jobs=custom_jobs(state_);jobs[i]["enabled"]=enabled;update_field("sim.custom_jobs",jobs.dump());});connect(more,&QToolButton::clicked,this,[this,row,more](){custom_job_menu(row,more->mapToGlobal(QPoint(0,more->height())));});}custom_jobs_->setFixedHeight(int(jobs.size())*ui_pixels(this,UiMetrics::row_height)+ui_pixels(this,2));ui_spacing(custom_jobs_);}
    catch(const std::exception& e){custom_jobs_empty_->setText(error_text(catalog_,e.what()));custom_jobs_empty_->show();custom_jobs_->hide();}
}
void Window::edit_custom_job(int index){EditingRowGuard highlight(custom_jobs_,index);try{auto jobs=custom_jobs(state_);auto baseline=state_;baseline["__runtime"]=ui_settings();CustomRunEditor editor(schema_,baseline,index<0?Json::object():jobs.at(index),catalog_,this);if(editor.exec()!=QDialog::Accepted)return;if(index<0)jobs.push_back(editor.result());else jobs[index]=editor.result();validate_custom_jobs(schema_,baseline,jobs,false);update_field("sim.custom_jobs",jobs.dump());}catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_CustomRun_Title"),error_text(catalog_,e.what()));}}
void Window::custom_job_menu(int row,const QPoint& global){
    if(row<0||size_t(row)>=custom_jobs(state_).size())return;
    auto* menu=popup_menu(this);menu_action(menu,translated(catalog_,"#LOC_Button_Edit"),this,[this,row](){edit_custom_job(row);});
    menu_action(menu,translated(catalog_,"#LOC_Button_Delete"),this,[this,row](){auto jobs=custom_jobs(state_);if(size_t(row)>=jobs.size())return;jobs.erase(jobs.begin()+row);update_field("sim.custom_jobs",jobs.dump());});menu->popup(global);
}
}
