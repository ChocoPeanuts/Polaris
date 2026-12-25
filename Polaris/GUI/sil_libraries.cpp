#include "GUI/sil_libraries.hpp"
#include "GUI/sil_editor.hpp"
#include "GUI/sil_files.hpp"
#include "Simulation/sil_source.hpp"
#include <QScrollBar>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <set>

namespace polaris::desktop {
namespace {
using app::SilFile;using app::SilFunction;
QString qt(const std::string& value){return QString::fromStdString(value);}
// What is wrong with the functions of a library, by {file, begin}, and with the rest of it.
struct Faults {std::vector<app::SilOutline> outlines;std::map<std::pair<size_t,size_t>,QString> functions;QString other;};
Faults faults(const std::vector<SilFile>& files,const Json& id,const Json& errors,const QString& twice){
    Faults result;for(const auto& file:files)result.outlines.push_back(app::sil_outline(file.text));for(const auto& place:app::sil_repeated(files,result.outlines))result.functions[place]=twice;
    for(const auto& error:errors)if(error.at("library")==id)for(size_t i=0;i<files.size();++i)if(error.at("file")==files[i].name){
        const auto message=qt(error.at("message"));if(error.at("key")==""){if(error.at("hash")==sil_text_hash(files[i].text)&&result.other.isEmpty())result.other=message;continue;}
        for(const auto& f:result.outlines[i].functions)if(sil_function_key(files[i].name,f.scope,f.name,f.types).toStdString()==error.at("key")&&sil_text_hash(files[i].text.substr(f.begin,f.end-f.begin))==error.at("hash"))result.functions.try_emplace({i,f.begin},message);}
    return result;
}
std::vector<SilFile> files_of(const Json& item){std::vector<SilFile> result;for(const auto& file:item.at("files"))result.push_back({file.at("name").get<std::string>(),file.at("text").get<std::string>()});return result;}
int line_of(const std::string& text,size_t at){return 1+int(std::count(text.begin(),text.begin()+ptrdiff_t(std::min(at,text.size())),'\n'));}
}
// One library: its functions by class with the code of the chosen one, or its files. The files are what is stored; the
// list of functions is read from them.
class SilLibraryPane final:public QWidget {
public:
    std::function<void()> changed;
    SilLibraryPane(const Json& catalog,std::function<Json&()> item,const Json& libraries,const Json& programs,const Json& errors,QWidget* parent):QWidget(parent),catalog_(catalog),item_(std::move(item)),libraries_(libraries),programs_(programs),errors_(errors){
        auto* layout=new QVBoxLayout(this);layout->setContentsMargins(8,8,8,8);error_=new QLabel(this);error_->setObjectName("sil.library.error");error_->setWordWrap(true);error_->hide();layout->addWidget(error_);views_=new SilViews(this);views_->setObjectName("sil.library.views");layout->addWidget(views_);views_->addTab(functionPage(),text("#LOC_Common_Functions_Label"));views_->addTab(filePage(),text("#LOC_SIL_Files"));
        typing_.setSingleShot(true);typing_.setInterval(600);connect(&typing_,&QTimer::timeout,this,[this](){save();});connect(views_,&QTabWidget::currentChanged,this,[this](){flush();show();});ui_spacing(this);reload();
    }
    void reload(){
        typing_.stop();files_=files_of(item_());
        file_=std::clamp(file_,0,std::max(0,int(files_.size())-1));scan();show();
    }
    void flush(){if(!typing_.isActive())return;typing_.stop();save();}
    void setError(const QString& value){error_->setText("<span style=\"color:"+sil_color("bad").name()+"\">"+value.toHtmlEscaped()+"</span>");error_->setVisible(!value.isEmpty());}// Of the whole library.
    void openLine(const QString& name,int line){for(size_t i=0;i<files_.size();++i)if(qt(files_[i].name).compare(name,Qt::CaseInsensitive)==0){views_->setCurrentIndex(1);choice_->setCurrentIndex(int(i));source_->openLine(line);return;}}
private:
    struct Entry {size_t file;SilFunction function;QString key,label;bool changed;QString fault;};
    const Json& catalog_;std::function<Json&()> item_;const Json &libraries_,&programs_,&errors_;std::vector<SilFile> files_;std::vector<Entry> entries_;std::vector<std::string> classes_;
    QTabWidget* views_;QTreeWidget* list_;QLineEdit* search_;SilCodeEditor *code_,*source_;QLabel *place_,*error_;QComboBox* choice_;QTimer typing_;bool typed_function_=false,listing_=false;
    int file_=0;// The file of the file view.
    // The function being edited: its place in the files, its key, and its last complete text.
    struct Edited {bool any=false;size_t file=0,begin=0,size=0;QString key;std::string text;SilFunction function;bool complete=false;} edited_;
    QString text(const char* key)const{return translated(catalog_,key);}
    static QString label(const SilFunction& f){const bool constant=f.types=="const"||(f.types.size()>6&&f.types.compare(f.types.size()-6,6," const")==0);return qt(f.name+"("+(constant?f.types.substr(0,f.types=="const"?0:f.types.size()-6)+") const":f.types+")"));}
    void save(){if(typed_function_)saveFunction();else saveFile();}
    QWidget* functionPage(){
        auto* page=new QWidget(views_);auto* layout=new QHBoxLayout(page);layout->setContentsMargins(8,8,8,8);auto* split=new QSplitter(page);split->setChildrenCollapsible(false);layout->addWidget(split);
        auto* left=new QWidget(split);auto* column=new QVBoxLayout(left);column->setContentsMargins(0,0,0,0);auto* bar=new QHBoxLayout;search_=new QLineEdit(left);search_->setObjectName("sil.library.search");search_->setProperty("history_ignore",true);search_->setPlaceholderText(text("#LOC_Output_Custom_Search"));search_->setClearButtonEnabled(true);bar->addWidget(search_,1);
        auto* add=new QPushButton(text("#LOC_SIL_Add"),left);add->setObjectName("sil.library.function.add");add->setAutoDefault(false);bar->addWidget(add);column->addLayout(bar);
        connect(add,&QPushButton::clicked,this,[this,add](){flush();auto* choices=popup_menu(this);for(const auto& name:classes_)menu_action(choices,qt(name),this,[this,name](){insert(name);});menu_action(choices,text("#LOC_SIL_NoClass"),this,[this](){insert({});});popup_below(choices,add);});
        list_=new QTreeWidget(left);list_->setObjectName("sil.library.functions");list_->setColumnCount(3);list_->setHeaderHidden(true);auto* header=list_->header();header->setStretchLastSection(false);header->setMinimumSectionSize(1);header->setSectionResizeMode(0,QHeaderView::Stretch);header->setSectionResizeMode(1,QHeaderView::ResizeToContents);header->setSectionResizeMode(2,QHeaderView::ResizeToContents);list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);column->addWidget(list_,1);
        connect(search_,&QLineEdit::textChanged,this,[this](){filter();});
        connect(list_,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem* item){if(listing_||!item||!item->parent())return;auto key=item->data(0,Qt::UserRole).toInt();flush();if(size_t(key)<entries_.size())choose(size_t(key));});
        auto* right=new QWidget(split);auto* body=new QVBoxLayout(right);body->setContentsMargins(0,0,0,0);place_=new QLabel(right);place_->setProperty("muted",true);place_->setObjectName("sil.library.place");body->addWidget(place_);code_=new SilCodeEditor(right);code_->setObjectName("sil.library.code");body->addWidget(code_,1);connect(code_,&QPlainTextEdit::textChanged,this,[this](){typed_function_=true;typing_.start();});
        split->setStretchFactor(0,0);split->setStretchFactor(1,1);split->setSizes({ui_pixels(this,360),ui_pixels(this,700)});return page;
    }
    QWidget* filePage(){
        auto* page=new QWidget(views_);auto* layout=new QVBoxLayout(page);layout->setContentsMargins(8,8,8,8);auto* bar=new QHBoxLayout;choice_=dropdown(page,{},{},280);choice_->setObjectName("sil.library.file");choice_->setProperty("history_ignore",true);bar->addWidget(choice_);auto* more=more_button(page,catalog_);more->setObjectName("sil.library.file.more");bar->addWidget(more);bar->addWidget(sil_button(page,text("#LOC_SIL_Add"),"sil.library.file.add",[this](){name(-1);}));bar->addStretch();layout->addLayout(bar);
        connect(choice_,&QComboBox::currentIndexChanged,this,[this](int index){if(index<0||index==file_)return;flush();file_=index;showFile();});
        connect(more,&QToolButton::clicked,this,[this,more](){auto* choices=popup_menu(this);menu_action(choices,text("#LOC_Button_Rename"),this,[this](){name(file_);});auto* remove=menu_action(choices,text("#LOC_Button_Delete"),this,[this](){flush();files_.erase(files_.begin()+file_);store();reload();});remove->setEnabled(files_.size()>1);popup_below(choices,more);});
        source_=new SilCodeEditor(page);source_->setObjectName("sil.library.source");layout->addWidget(source_,1);connect(source_,&QPlainTextEdit::textChanged,this,[this](){typed_function_=false;typing_.start();});return page;
    }
    void name(int index){// A new file, or a new name for one.
        flush();bool ok=false;auto given=QInputDialog::getText(this,text(index<0?"#LOC_SIL_Add":"#LOC_Button_Rename"),text("#LOC_Common_Name_Label"),QLineEdit::Normal,index<0?QString{}:qt(files_[size_t(index)].name),&ok).trimmed();if(!ok||given.isEmpty())return;
        static const QRegularExpression valid(R"(^(?!.*\.\.)[A-Za-z0-9_+.-]+(?:/[A-Za-z0-9_+.-]+)*\.(?:h|hpp|hh|inl|ipp|tpp|c|cpp|cc|cxx)$)");bool taken=false;for(size_t i=0;i<files_.size();++i)taken|=int(i)!=index&&qt(files_[i].name).compare(given,Qt::CaseInsensitive)==0;
        if(taken||!valid.match(given).hasMatch()){QMessageBox::warning(this,text("#LOC_SIL_Libraries"),text("#LOC_SIL_Error_FileName").replace("<<1>>",given));return;}
        if(index<0){files_.push_back({given.toStdString(),std::string(given.contains(".h")?"#pragma once\n":"")+"#include <Arduino.h>\n"});file_=int(files_.size())-1;}else files_[size_t(index)].name=given.toStdString();
        store();scan();show();
    }
    void store(){Json files=Json::array();for(const auto& file:files_)files.push_back({{"name",file.name},{"text",file.text}});item_()["files"]=std::move(files);if(changed)changed();}
    // ---- The list ----
    void scan(){
        const Json& item=item_();const auto imported=item.value("imported",Json());std::vector<Entry> entries;classes_.clear();const auto wrong=faults(files_,item.at("id"),errors_,text("#LOC_SIL_Error_FunctionTwice"));
        for(size_t i=0;i<files_.size();++i){
            const auto& outline=wrong.outlines[i];
            for(const auto& f:outline.functions){auto key=sil_function_key(files_[i].name,f.scope,f.name,f.types);const bool differs=imported.is_object()&&imported.value(key.toStdString(),std::string{})!=sil_text_hash(files_[i].text.substr(f.begin,f.end-f.begin));auto fault=wrong.functions.find({i,f.begin});entries.push_back({i,f,key,label(f),differs,fault==wrong.functions.end()?QString{}:fault->second});}
            for(const auto& value:outline.classes)if(std::find(classes_.begin(),classes_.end(),value.name)==classes_.end())classes_.push_back(value.name);}
        bool same=entries.size()==entries_.size();for(size_t i=0;same&&i<entries.size();++i)same=entries[i].key==entries_[i].key&&entries[i].changed==entries_[i].changed&&entries[i].fault==entries_[i].fault;entries_=std::move(entries);if(!same)fillList();
    }
    void fillList(){
        listing_=true;WidgetUpdateGuard updates(list_);const int scroll=list_->verticalScrollBar()->value();std::set<QString> closed;if(search_->text().isEmpty())for(int i=0;i<list_->topLevelItemCount();++i)if(auto* item=list_->topLevelItem(i);!item->isExpanded())closed.insert(item->text(0));
        list_->clear();std::map<std::string,QTreeWidgetItem*> groups;
        for(size_t i=0;i<entries_.size();++i){
            const auto& entry=entries_[i];auto*& group=groups[entry.function.scope];if(!group){group=new QTreeWidgetItem(list_,{entry.function.scope.empty()?text("#LOC_SIL_NoClass"):qt(entry.function.scope)});group->setFlags(Qt::ItemIsEnabled);group->setFirstColumnSpanned(true);}
            auto* row=new QTreeWidgetItem(group,{entry.label,entry.changed?text("#LOC_SIL_Changed"):QString{}});row->setToolTip(0,entry.fault.isEmpty()?entry.label:entry.label+"\n"+entry.fault);if(!entry.fault.isEmpty())row->setForeground(0,sil_color("bad"));row->setData(0,Qt::UserRole,int(i));auto* more=sil_delete_button(list_,catalog_,[this,i](){remove(i);});more->setObjectName("sil.library.function.more");list_->setItemWidget(row,2,more);}
        for(auto& [scope,group]:groups)group->setExpanded(!closed.count(group->text(0)));filter();list_->verticalScrollBar()->setValue(scroll);listing_=false;mark();
    }
    QTreeWidgetItem* row(size_t entry)const{for(int i=0;i<list_->topLevelItemCount();++i)for(int k=0;k<list_->topLevelItem(i)->childCount();++k)if(auto* item=list_->topLevelItem(i)->child(k);size_t(item->data(0,Qt::UserRole).toInt())==entry)return item;return nullptr;}
    void filter(){
        const auto wanted=search_->text().trimmed();for(int i=0;i<list_->topLevelItemCount();++i){auto* group=list_->topLevelItem(i);bool any=false;
            for(int k=0;k<group->childCount();++k){auto* item=group->child(k);const bool shown=wanted.isEmpty()||item->text(0).contains(wanted,Qt::CaseInsensitive)||group->text(0).contains(wanted,Qt::CaseInsensitive);item->setHidden(!shown);any|=shown;}
            group->setHidden(!any);if(!wanted.isEmpty())group->setExpanded(true);}
    }
    int currentEntry()const{if(edited_.any)for(size_t i=0;i<entries_.size();++i)if(entries_[i].file==edited_.file&&entries_[i].function.begin==edited_.begin)return int(i);return -1;}
    void mark(){listing_=true;int entry=currentEntry();list_->setCurrentItem(entry<0?nullptr:row(size_t(entry)));listing_=false;}
    // ---- The chosen function ----
    void show(){
        if(views_->currentIndex()==1){showFile();return;}
        int at=-1;if(edited_.any)for(size_t i=0;i<entries_.size();++i)if(entries_[i].key==edited_.key){at=int(i);break;}if(at<0&&!entries_.empty())at=list_->topLevelItemCount()?list_->topLevelItem(0)->child(0)->data(0,Qt::UserRole).toInt():0;
        if(at<0){edited_={};place_->clear();code_->replaceText({});code_->setReadOnly(true);mark();return;}choose(size_t(at));mark();
    }
    void choose(size_t index){
        const auto& entry=entries_.at(index);const auto& file=files_[entry.file];const bool other=!edited_.any||edited_.key!=entry.key;edited_=Edited{};edited_.any=true;edited_.file=entry.file;edited_.begin=entry.function.begin;edited_.size=entry.function.end-entry.function.begin;edited_.key=entry.key;
        auto value=file.text.substr(edited_.begin,edited_.size);remember(value);code_->setReadOnly(false);code_->setFirstLine(line_of(file.text,edited_.begin));code_->replaceText(qt(value));if(other)code_->openLine(1,false);showPlace();typing_.stop();
    }
    void showPlace(){// The file of the chosen function, and its error.
        if(int at=currentEntry();at>=0){const auto& entry=entries_[size_t(at)];auto shown=qt(files_[entry.file].name).toHtmlEscaped();if(!entry.fault.isEmpty())shown+="&nbsp;&nbsp;<span style=\"color:"+sil_color("bad").name()+"\">"+entry.fault.toHtmlEscaped()+"</span>";place_->setText(shown);}
    }
    bool remember(const std::string& value){auto outline=app::sil_outline(value);edited_.complete=outline.functions.size()==1;if(!edited_.complete)return false;edited_.text=value;edited_.function=outline.functions[0];return true;}
    void saveFunction(){
        if(!edited_.any)return;auto value=code_->toPlainText().toStdString();const auto before=edited_.function;const auto before_text=edited_.text;files_[edited_.file].text.replace(edited_.begin,edited_.size,value);const auto difference=ptrdiff_t(value.size())-ptrdiff_t(edited_.size);edited_.size=value.size();
        if(remember(value)){
            app::SilEdit edit;const auto end=edited_.begin+edited_.size;if(!before_text.empty()&&app::sil_follow(files_,before_text,before,value,edited_.function,edit)&&(edit.file!=edited_.file||edit.end<=edited_.begin||edit.begin>=end)){if(edit.file==edited_.file&&edit.end<=edited_.begin)edited_.begin+=edit.text.size()-(edit.end-edit.begin);app::sil_apply(files_,edit);}
            scan();if(int at=currentEntry();at>=0)edited_.key=entries_[size_t(at)].key;showPlace();code_->setFirstLine(line_of(files_[edited_.file].text,edited_.begin));mark();
        }else for(auto& entry:entries_)if(entry.file==edited_.file&&entry.function.begin>edited_.begin){auto& f=entry.function;for(auto* at:{&f.begin,&f.head,&f.open,&f.close,&f.body,&f.end})*at=size_t(ptrdiff_t(*at)+difference);}
        store();
    }
    void insert(const std::string& scope){
        if(files_.empty())return;std::string name="newFunction";auto taken=[&]{for(const auto& entry:entries_)if(entry.function.name==name)return true;return false;};for(int n=2;taken();++n)name="newFunction"+std::to_string(n);
        auto edits=app::sil_insert(files_,scope,name);std::sort(edits.begin(),edits.end(),[](const auto& a,const auto& b){return a.begin>b.begin;});for(const auto& edit:edits)app::sil_apply(files_,edit);store();search_->clear();scan();
        for(size_t i=0;i<entries_.size();++i)if(entries_[i].function.name==name){
            choose(i);mark();if(auto* item=row(i))list_->scrollToItem(item);const auto at=code_->toPlainText().indexOf(qt(name));auto cursor=code_->textCursor();cursor.setPosition(int(at));cursor.setPosition(int(at+qt(name).size()),QTextCursor::KeepAnchor);code_->setTextCursor(cursor);code_->setFocus(Qt::OtherFocusReason);break;}
    }
    void remove(size_t index){
        flush();if(index>=entries_.size())return;const auto entry=entries_[index];auto files=files_;for(const auto& edit:app::sil_remove(files,entry.file,entry.function))app::sil_apply(files,edit);
        std::vector<std::string> texts;for(const auto& file:files)texts.push_back(file.text);const auto& own=item_().at("id");for(const auto* items:{&libraries_,&programs_})for(const auto& other:*items)if(other.at("id")!=own)for(const auto& file:other.at("files"))texts.push_back(file.at("text").get<std::string>());const auto uses=app::sil_uses(texts,entry.function.name);
        QMessageBox box(QMessageBox::Question,text("#LOC_Button_Delete"),text("#LOC_SIL_DeleteFunction").replace("<<1>>",entry.label).replace("<<2>>",QString::number(uses)),QMessageBox::NoButton,this);box.setObjectName("sil.library.delete");auto* yes=box.addButton(text("#LOC_Button_Delete"),QMessageBox::AcceptRole);box.addButton(text("#LOC_Button_Cancel"),QMessageBox::RejectRole);box.exec();if(box.clickedButton()!=yes)return;
        files_=std::move(files);if(edited_.any&&edited_.key==entry.key)edited_={};store();scan();show();
    }
    // ---- A whole file ----
    void showFile(){
        {QSignalBlocker block(choice_);choice_->clear();for(const auto& file:files_)choice_->addItem(qt(file.name));file_=std::clamp(file_,0,std::max(0,int(files_.size())-1));choice_->setCurrentIndex(files_.empty()?-1:file_);}
        source_->setReadOnly(files_.empty());const auto shown=source_->property("file").toInt();source_->replaceText(files_.empty()?QString{}:qt(files_[size_t(file_)].text));if(shown!=file_+1){source_->setProperty("file",file_+1);source_->openLine(1,false);}typing_.stop();
    }
    void saveFile(){if(files_.empty())return;files_[size_t(file_)].text=source_->toPlainText().toStdString();store();scan();}
};

QString SilLibraryDialog::text(const char* key)const{return translated(catalog_,key);}
SilLibraryDialog::SilLibraryDialog(const Json& catalog,const Json& items,const Json& programs,const Json& errors,QWidget* parent):QDialog(parent),catalog_(catalog),items_(items),programs_(programs),errors_(errors){
    items_=app::sil_all_libraries(items_);for(auto& item:items_)if(!item.contains("imported"))item["imported"]=sil_function_hashes(item.at("files"));setObjectName("sil.libraries");setWindowTitle(text("#LOC_SIL_Libraries"));resize(ui_pixels(this,1180),ui_pixels(this,720));setMinimumSize(ui_pixels(this,760),ui_pixels(this,420));
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(12,12,12,12);tabs_=new SilTabs(this,catalog_,200,false);tabs_->addButton(text("#LOC_SIL_SourceImport"),"sil.library.import",[this](){load();});tabs_->setMovable(false);layout->addWidget(tabs_,1);
    tabs_->selected=[this](const QString& id){if(!id.isEmpty())pane(id);};tabs_->created=[this](){add();};
    tabs_->renamed=[this](const QString& id,const QString& name){flush();(*sil_item(items_,id))["name"]=name.toStdString();sync();};
    tabs_->removed=[this](const QString& id){flush();panes_.remove(id);sil_erase(items_,id);sync();};
    sync();if(!tabs_->current().isEmpty())pane(tabs_->current());ui_spacing(this);
    history_=new DialogHistory(this,catalog_,[this](){flush();return items_;},[this](const Json& value){items_=value;for(auto it=panes_.begin();it!=panes_.end();)if(!it.value()||!sil_item(items_,it.key()))it=panes_.erase(it);else ++it;sync();for(const auto& shown:panes_)if(shown)shown->reload();if(!tabs_->current().isEmpty())pane(tabs_->current());});
}
void SilLibraryDialog::flush(){for(const auto& value:panes_)if(value)value->flush();}
Json SilLibraryDialog::items(){flush();return app::sil_own_libraries(items_);}
void SilLibraryDialog::done(int result){flush();QDialog::done(result);}
SilLibraryPane* SilLibraryDialog::pane(const QString& id){
    if(auto shown=panes_.value(id))return shown;auto* holder=tabs_->pane(id);if(!holder||!sil_item(items_,id))return nullptr;
    auto* shown=new SilLibraryPane(catalog_,[this,id]()->Json&{auto* value=sil_item(items_,id);if(!value)throw std::logic_error("Unknown SIL library");return *value;},items_,programs_,errors_,holder);panes_[id]=shown;holder->layout()->addWidget(shown);shown->changed=[this,id](){check(id);showTabs();if(history_)history_->record();};if(history_)history_->watch();showTabs();return shown;
}
void SilLibraryDialog::check(const QString& id){
    const auto& value=*sil_item(items_,id);auto wrong=faults(files_of(value),value.at("id"),errors_,text("#LOC_SIL_Error_FunctionTwice"));faults_[id]={wrong.other,wrong.functions.empty()?QString{}:wrong.functions.begin()->second};
}
void SilLibraryDialog::showTabs(){
    const auto conflicts=app::sil_library_conflicts(items_,programs_);QList<SilTabs::Item> tabs;
    for(const auto& value:items_){
        const auto id=qt(value.at("id"));auto [whole,function]=faults_.value(id);if(auto conflict=conflicts.find(value.at("id").get<std::string>());conflict!=conflicts.end())whole=text("#LOC_SIL_Error_Conflict").replace("<<1>>",qt(conflict->second.value)).replace("<<2>>",qt(conflict->second.other));
        tabs<<SilTabs::Item{id,qt(value.value("name",std::string{})),false,whole.isEmpty()?function:whole};if(auto shown=panes_.value(id))shown->setError(whole);}
    tabs_->setItems(tabs);
}
void SilLibraryDialog::sync(){for(const auto& value:items_)check(qt(value.at("id")));showTabs();if(history_){history_->watch();history_->record();}}
void SilLibraryDialog::load(){
    auto folder=QFileDialog::getExistingDirectory(this,text("#LOC_SIL_SourceImport"));if(folder.isEmpty())return;flush();QString last;
    try{
        auto loaded=sil_library_files(folder);if(loaded.empty())throw std::invalid_argument("#LOC_SIL_Error_LibraryEmpty");
        for(auto& library:loaded){
            library["id"]=sil_new_id();last=qt(library.at("id"));items_.push_back(std::move(library));}
    }catch(const std::exception& error){QMessageBox::warning(this,text("#LOC_Error_LoadFailed"),text(error.what()));}
    sync();if(!last.isEmpty())tabs_->select(last);
}
void SilLibraryDialog::add(){flush();auto id=sil_new_id();Json value={{"id",id},{"name",sil_new_name(items_,text("#LOC_Button_New")).toStdString()},{"files",Json::array()}};value["files"].push_back({{"name","library.h"},{"text","#pragma once\n#include <Arduino.h>\n"}});items_.push_back(std::move(value));sync();tabs_->select(qt(id));}
void SilLibraryDialog::openLine(const QString& library,const QString& file,int line){for(const auto& value:items_)if(qt(app::sil_library_folder(value.at("name")))==library){auto id=qt(value.at("id"));tabs_->select(id);if(auto* shown=pane(id))shown->openLine(file,line);return;}}
}
