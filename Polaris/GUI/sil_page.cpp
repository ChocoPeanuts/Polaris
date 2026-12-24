#include "GUI/sil_page.hpp"
#include "GUI/messages.hpp"
#include "GUI/sil_editor.hpp"
#include "GUI/sil_files.hpp"
#include "GUI/sil_libraries.hpp"
#include "GUI/sil_presets.hpp"
#include "Simulation/fin_sets.hpp"
#include <QPushButton>
#include <QScrollBar>
#include <QTextBlock>
#include <QApplication>
#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QMessageBox>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <set>

namespace polaris::desktop {
namespace {
using Choices=QList<QPair<QString,QString>>;
QString qt(const std::string& value){return QString::fromStdString(value);}
class MonitorLog final:public QPlainTextEdit {
public:std::function<void(const QString& line)> opened;explicit MonitorLog(QWidget* parent):QPlainTextEdit(parent){setReadOnly(true);setUndoRedoEnabled(false);setLineWrapMode(QPlainTextEdit::NoWrap);setFont(sil_code_font());}
protected:void mouseDoubleClickEvent(QMouseEvent* event)override{QPlainTextEdit::mouseDoubleClickEvent(event);if(opened)opened(cursorForPosition(event->position().toPoint()).block().text());}
};
// The board picture: scrolls sideways only when the board is longer than the page.
class BoardScroll final:public QScrollArea {
public:SilBoardView* board;explicit BoardScroll(QWidget* parent):QScrollArea(parent),board(new SilBoardView(this)){setFrameShape(QFrame::NoFrame);setAlignment(Qt::AlignCenter);setWidget(board);viewport()->setAutoFillBackground(false);board->setAutoFillBackground(false);setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);}
    void fit(){setFixedHeight(board->height()+(board->width()>width()?horizontalScrollBar()->sizeHint().height():0));}
protected:void resizeEvent(QResizeEvent* event)override{QScrollArea::resizeEvent(event);fit();}
};
const char* failure_key(const std::string& kind){return kind=="silent"?"#LOC_SIL_FailureSilent":"#LOC_SIL_FailureFrozen";}
// Mounting direction and failure of one sensor or part. Closing the window keeps the values.
class PartDialog final:public QDialog {
public:
    PartDialog(const Json& catalog,const Json& part,const Json& sensors,const QString& title,QWidget* parent):QDialog(parent),catalog_(catalog),part_(part){
        setObjectName("sil.part.details");setWindowTitle(title);auto* layout=new QVBoxLayout(this);layout->setContentsMargins(14,14,14,14);layout->setSizeConstraint(QLayout::SetFixedSize);auto text=[&](const char* key){return translated(catalog_,key);};
        auto box=[&](const char* key){auto* group=new QGroupBox(text(key),this);auto* grid=new QGridLayout(group);grid->setColumnStretch(0,1);grid->setHorizontalSpacing(24);layout->addWidget(group);return grid;};auto put=[](QGridLayout* grid,int row,QWidget* label,QWidget* input){grid->addWidget(label,row,0);grid->addWidget(input,row,1,Qt::AlignLeft);};
        if(sil_oriented(part_,sensors)){
            auto* grid=box("#LOC_SIL_Mounting");Choices noses;for(const auto& nose:sil_noses())noses.push_back({nose.id,nose.id});nose_=dropdown(this,noses,sil_nose(part_).id,84);nose_->setObjectName("sil.part.nose");put(grid,0,new QLabel(text("#LOC_SIL_Nose"),this),nose_);
            angle_=sil_number(this,catalog_,"part.angle",part_.value("angle",Json(0)),84,[this](const Json& value){part_["angle"]=value;});angle_->setObjectName("sil.part.angle");axis_=new QLabel(this);axis_->setObjectName("sil.part.axis");put(grid,1,axis_,sil_with_unit(this,angle_,"deg"));
            connect(nose_,&QComboBox::currentIndexChanged,this,[this](){if(nose_->currentIndex()<0)return;part_["nose"]=nose_->currentData().toString().toStdString();refresh();});}
        auto* sensor=sil_find(sensors,part_.at("type").get<std::string>());Choices kinds={{text("#LOC_SIL_NoPrograms"),"none"},{text("#LOC_SIL_FailureSilent"),"silent"}};if(sensor)kinds.push_back({text("#LOC_SIL_FailureFrozen"),"frozen"});
        auto* grid=box("#LOC_SIL_Failure");kind_=dropdown(this,kinds,qt(part_.value("failure",std::string("none"))),140);kind_->setObjectName("sil.part.failure");put(grid,0,new QLabel(text("#LOC_SIL_FailureKind"),this),kind_);
        time_=sil_number(this,catalog_,"part.failure_s",part_.value("failure_s",Json(0)),84,[this](const Json& value){part_["failure_s"]=value;});time_->setObjectName("sil.part.failure_s");put(grid,1,new QLabel(text("#LOC_SIL_FailureTime"),this),sil_with_unit(this,time_,"s"));
        connect(kind_,&QComboBox::currentIndexChanged,this,[this](){if(kind_->currentIndex()<0)return;part_["failure"]=kind_->currentData().toString().toStdString();refresh();});refresh();ui_spacing(this);
        history_=new DialogHistory(this,catalog_,[this](){return part_;},[this](const Json& value){part_=value;if(nose_){QSignalBlocker block(nose_);nose_->setCurrentIndex(nose_->findData(sil_nose(part_).id));angle_->setValue(part_.value("angle",Json(0)));}QSignalBlocker block(kind_);kind_->setCurrentIndex(kind_->findData(qt(part_.value("failure",std::string("none")))));time_->setValue(part_.value("failure_s",Json(0)));refresh();});
    }
    void done(int result)override{if(auto* focus=focusWidget())focus->clearFocus();QDialog::done(result);}
    // Values that equal the defaults are left out.
    Json part()const{auto value=part_;if(value.value("nose",std::string("+Z"))=="+Z")value.erase("nose");if(value.value("angle",Json(0))==0)value.erase("angle");if(value.value("failure",std::string("none"))=="none"){value.erase("failure");value.erase("failure_s");}else if(!value.contains("failure_s"))value["failure_s"]=0;return value;}
private:
    const Json& catalog_;Json part_;QComboBox *nose_=nullptr,*kind_;NumericEntry *angle_=nullptr,*time_;QLabel* axis_=nullptr;DialogHistory* history_=nullptr;
    void refresh(){if(axis_)axis_->setText(translated(catalog_,"#LOC_SIL_AxisAngle").replace("<<1>>",sil_nose(part_).side));time_->setEnabled(part_.value("failure",std::string("none"))!="none");if(history_)history_->record();}
};
}

// The frame of the pin box the board picture sets.
class ChosenMark:public QWidget {
public:
    explicit ChosenMark(QWidget* box):QWidget(box){setAttribute(Qt::WA_TransparentForMouseEvents);setGeometry(box->rect());show();raise();}
protected:
    void paintEvent(QPaintEvent*)override{QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);painter.setPen(QPen(sil_color("part"),2));painter.drawRoundedRect(QRectF(rect()).adjusted(1,1,-1,-1),2,2);}
};
// One program: source, wiring and serial monitor.
class SilCodePanel final:public QWidget {
public:
    std::function<void(const Json& code)> edited;std::function<void(bool boards,const QString& selected)> presets;std::function<void(const QString& library,const QString& file,int line)> libraries;std::function<void(bool redo)> history;
    SilCodePanel(const Json& catalog,const Json& code,const Json& boards,const Json& sensors,const Choices& targets,QWidget* parent):QWidget(parent),catalog_(catalog),code_(code),boards_(boards),sensors_(sensors),targets_(targets){
        auto* layout=new QVBoxLayout(this);layout->setContentsMargins(8,8,8,8);layout->setSpacing(8);auto* top=new QHBoxLayout;top->setSpacing(8);
        name_=new QLineEdit(qt(code_.at("name")),this);name_->setObjectName("sil.name");name_->setPlaceholderText(text("#LOC_Common_Name_Label"));name_->setAccessibleName(text("#LOC_Common_Name_Label"));name_->setFixedWidth(ui_pixels(this,240));top->addWidget(name_);top->addSpacing(14);connect(name_,&QLineEdit::editingFinished,this,[this](){takeName();});
        top->addStretch();layout->addLayout(top);
        inner_=new SilViews(this);inner_->setObjectName("sil.views");inner_->addTab(program(),text("#LOC_SIL_Program"));wiring_=new QWidget(inner_);(new QVBoxLayout(wiring_))->setContentsMargins(8,8,8,8);inner_->addTab(wiring_,text("#LOC_SIL_Wiring"));inner_->addTab(monitor(),text("#LOC_SIL_Monitor"));layout->addWidget(inner_,1);
        typing_.setSingleShot(true);typing_.setInterval(600);connect(&typing_,&QTimer::timeout,this,[this](){flush();});rewire_.setSingleShot(true);rewire_.setInterval(0);connect(&rewire_,&QTimer::timeout,this,[this](){wire();});wire();showFiles();ui_spacing(this);
    }
    void setCode(const Json& code,const Json& boards,const Json& sensors){// A change made elsewhere: Undo, Redo or the preset window.
        const bool files=code.at("files")!=code_.at("files");auto rest=[](Json value){value.erase("files");value.erase("name");return value;};const bool wiring=boards!=boards_||sensors!=sensors_||rest(code)!=rest(code_);stale_|=boards!=boards_||sensors!=sensors_||code.value("board",Json())!=code_.value("board",Json());code_=code;boards_=boards;sensors_=sensors;
        if(files)showFiles();if(wiring)wire();
        if(name_->text()!=qt(code_.at("name")))name_->setText(qt(code_.at("name")));if(files!=wiring)inner_->setCurrentIndex(files?0:1);
    }
    void setTargets(const Choices& targets){if(targets_==targets)return;targets_=targets;if(page_){refreshTargets();markRows();}}
    void setProblems(const Json& problems){if(problems_==problems)return;problems_=problems;markRows();}
    void setMonitor(const Json& lines){
        compiler_.clear();logs_.clear();if(lines.is_array())for(const auto& chunk:lines){// Text arrives in pieces.
            auto& log=logs_[chunk.at(0).get<int>()];auto pieces=qt(chunk.at(1)).replace("\r\n","\n").replace('\r','\n').split('\n');if(log.isEmpty())log=pieces;else{log.back()+=pieces.takeFirst();log+=pieces;}}
        for(auto& log:logs_)if(!log.isEmpty()&&log.back().isEmpty())log.pop_back();showPorts();
    }
    void setCompilerText(const QString& value){logs_.clear();compiler_=value;showPorts();inner_->setCurrentIndex(2);}
    void showWiring(){inner_->setCurrentIndex(1);}
    // While a pin box is chosen, the board picture sets its pin; any other click or Esc ends this.
    bool eventFilter(QObject* watched,QEvent* event)override{
        if(event->type()==QEvent::FocusIn||event->type()==QEvent::MouseButtonPress){auto* combo=qobject_cast<QComboBox*>(qobject_cast<QLineEdit*>(watched)?watched->parent():watched);if(combo&&combo->property("sil_pin").toBool()){if(isAncestorOf(combo))choosePin(combo);return QWidget::eventFilter(watched,event);}}
        if(pin_box_&&event->type()==QEvent::MouseButtonPress){
            // Taken before the open list sees the click, so that one click closes the list and sets the pin.
            auto* mouse=static_cast<QMouseEvent*>(event);const auto global=mouse->globalPosition().toPoint();auto* popup=QApplication::activePopupWidget();auto* board=picture_->board;const auto at=board->mapFromGlobal(global);
            if(mouse->button()==Qt::LeftButton&&!(popup&&popup->geometry().contains(global))&&board->visibleRegion().contains(at))if(const int number=board->pinAt(at);number>=0){QPointer<QComboBox> combo=pin_box_;choosePin(nullptr);combo->hidePopup();if(combo)combo->setCurrentIndex(combo->findData(QString::number(number)));return true;}
            if(watched->isWidgetType()&&watched!=board){bool own=false;for(auto* object=watched;object;object=object->parent())own|=object==pin_box_;if(!own)choosePin(nullptr);}
        }
        else if(pin_box_&&event->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape)choosePin(nullptr);
        return QWidget::eventFilter(watched,event);
    }
    void flush(){takeName();if(!typing_.isActive())return;typing_.stop();code_["files"][size_t(file_)]["text"]=editor_->toPlainText().toStdString();touch();}
private:
    const Json& catalog_;Json code_,boards_,sensors_,problems_=Json::array();QLineEdit* name_;QComboBox *files_,*ports_;Choices targets_;QTabWidget* inner_;QWidget* wiring_;SilCodeEditor* editor_;QLabel* cursor_;MonitorLog* log_;QLineEdit* search_;
    int file_=0;QTimer typing_,rewire_;QMap<int,QStringList> logs_;QString compiler_;
    // The wiring page: each row widget with the settings it was made from, so that a change replaces only the rows it concerns.
    struct Card {SilCard* frame;Json made;};std::vector<Card> cards_[2];QVBoxLayout* lists_[2]={};QWidget* page_=nullptr;QScrollArea* area_=nullptr;int added_=-1;bool stale_=false;// stale_: the choices of every row changed; added_: the list that got a new row.
    BoardScroll* picture_=nullptr;QPointer<QComboBox> pin_box_;QPointer<QWidget> pin_mark_;QComboBox* board_choice_=nullptr;NumericEntry* power_=nullptr;
    QString text(const std::string& key)const{return translated(catalog_,key);}
    void touch(bool rebuild=false){
        if(edited)edited(code_);if(rebuild){rewire_.start();return;}
        if(!rewire_.isActive()){for(int list:{0,1})if(const auto& rows=code_.at(list?"outputs":"parts");rows.size()==cards_[list].size())for(size_t i=0;i<rows.size();++i)cards_[list][i].made=rows[i];}
        markRows();
    }
    void takeName(){auto name=name_->text().trimmed();if(name.isEmpty()){name_->setText(qt(code_.at("name")));return;}if(name.toStdString()==code_.at("name"))return;code_["name"]=name.toStdString();touch();}
    // ---- Program ----
    QWidget* program(){
        auto* pane=new QWidget(inner_);auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(8,8,8,8);layout->setSpacing(8);auto* bar=new QHBoxLayout;bar->setSpacing(8);
        bar->addWidget(sil_button(pane,text("#LOC_SIL_SourceImport"),"sil.source.import",[this](){load();}));bar->addWidget(sil_button(pane,text("#LOC_SIL_SourceExport"),"sil.source.export",[this](){store();}));bar->addWidget(sil_button(pane,text("#LOC_SIL_Libraries"),"sil.source.libraries",[this](){if(libraries)libraries({},{},0);}));
        files_=dropdown(pane,{},{},220);files_->setObjectName("sil.source.file");bar->addWidget(files_);bar->addStretch();layout->addLayout(bar);connect(files_,&QComboBox::currentIndexChanged,this,[this](int index){if(index<0||index==file_)return;flush();file_=index;showText();});
        editor_=new SilCodeEditor(pane);editor_->setObjectName("sil.source.editor");editor_->history=[this](bool redo){if(history)history(redo);};layout->addWidget(editor_,1);connect(editor_,&QPlainTextEdit::textChanged,this,[this](){typing_.start();});
        cursor_=new QLabel(pane);cursor_->setObjectName("sil.source.cursor");cursor_->setProperty("muted",true);layout->addWidget(cursor_);connect(editor_,&QPlainTextEdit::cursorPositionChanged,this,[this](){showCursor();});return pane;
    }
    void showCursor(){auto cursor=editor_->textCursor();cursor_->setText(text("#LOC_SIL_Cursor").replace("<<1>>",QString::number(cursor.blockNumber()+1)).replace("<<2>>",QString::number(cursor.positionInBlock()+1)));}
    void showText(){const bool first=editor_->document()->isEmpty();editor_->replaceText(qt(code_.at("files").at(size_t(file_)).at("text")));if(first)editor_->openLine(1,false);typing_.stop();showCursor();}
    void showFiles(){
        const auto& files=code_.at("files");{QSignalBlocker block(files_);files_->clear();for(const auto& file:files)files_->addItem(qt(file.at("name")));file_=std::min(file_,int(files.size())-1);files_->setCurrentIndex(file_);files_->setVisible(files.size()>1);}
        showText();
    }
    void openLine(const QString& line){
        static const QRegularExpression place(R"(^\s*([^:(]+)[:(](\d+)(?:[:,]\d+)?\)?\s*:)");auto match=place.match(line);if(compiler_.isEmpty()||!match.hasMatch())return;auto path=match.captured(1);path.replace('\\','/');const int number=match.captured(2).toInt();const auto& files=code_.at("files");
        for(size_t i=0;i<files.size();++i)if(qt(files[i].at("name")).compare(path,Qt::CaseInsensitive)==0){inner_->setCurrentIndex(0);files_->setCurrentIndex(int(i));editor_->openLine(number);return;}
        if(auto slash=path.indexOf('/');slash>0&&libraries)libraries(path.left(slash),path.mid(slash+1),number);
    }
    void load(){
        auto path=QFileDialog::getOpenFileName(this,text("#LOC_SIL_SourceImport"),{},text("#LOC_SIL_SourceFilter"));if(path.isEmpty())return;typing_.stop();
        try{auto files=sil_program_files(path);const bool unnamed=qt(code_.at("name")).startsWith(text("#LOC_Button_New"));code_["files"]=std::move(files);if(unnamed)code_["name"]=QFileInfo(path).completeBaseName().toStdString();name_->setText(qt(code_.at("name")));file_=0;showFiles();touch();}
        catch(const std::exception& error){QMessageBox::warning(this,text("#LOC_Error_LoadFailed"),error_text(catalog_,error.what()));}
    }
    void store(){
        flush();const auto& file=code_.at("files").at(size_t(file_));auto path=QFileDialog::getSaveFileName(this,text("#LOC_SIL_SourceExport"),qt(file.at("name")),text("#LOC_SIL_SourceFilter"));if(path.isEmpty())return;
        try{write_bytes(file_path(path),file.at("text").get<std::string>(),FileMode::Replace);}catch(const std::exception& error){QMessageBox::warning(this,text("#LOC_Error_SaveFailed"),error_text(catalog_,error.what()));}
    }
    // ---- Serial monitor ----
    QWidget* monitor(){
        auto* pane=new QWidget(inner_);auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(8,8,8,8);layout->setSpacing(8);auto* bar=new QHBoxLayout;bar->setSpacing(8);bar->addWidget(new QLabel(text("#LOC_SIL_Port"),pane));ports_=dropdown(pane,{{"Serial","0"}},"0",130);ports_->setObjectName("sil.monitor.port");bar->addWidget(ports_);bar->addSpacing(14);
        search_=new QLineEdit(pane);search_->setObjectName("sil.monitor.search");search_->setPlaceholderText(text("#LOC_Output_Custom_Search"));search_->setFixedWidth(ui_pixels(this,240));search_->setClearButtonEnabled(true);bar->addWidget(search_);bar->addStretch();layout->addLayout(bar);log_=new MonitorLog(pane);log_->setObjectName("sil.monitor.log");log_->opened=[this](const QString& line){openLine(line);};layout->addWidget(log_,1);
        connect(ports_,&QComboBox::currentIndexChanged,this,[this](){showLog();});connect(search_,&QLineEdit::textChanged,this,[this](){showLog();});return pane;
    }
    void showPorts(){auto current=ports_->currentData().toString();{QSignalBlocker block(ports_);ports_->clear();ports_->addItem("Serial","0");for(auto it=logs_.begin();it!=logs_.end();++it)if(it.key())ports_->addItem("Serial"+QString::number(it.key()),QString::number(it.key()));ports_->setCurrentIndex(std::max(0,ports_->findData(current)));}showLog();}
    void showLog(){
        if(!compiler_.isEmpty()){log_->setPlainText(compiler_);return;}QStringList shown;auto wanted=search_->text();for(const auto& line:logs_.value(ports_->currentData().toInt()))if(wanted.isEmpty()||line.contains(wanted,Qt::CaseInsensitive))shown<<line;log_->setPlainText(shown.join('\n'));
    }
    // ---- Wiring ----
    const Json* board()const{return sil_find(boards_,code_.value("board",std::string{}));}
    QString partName(const Json& part)const{auto type=part.value("type",std::string{});if(type=="flight")return text("#LOC_SIL_FlightPin");if(type=="separation")return text("#LOC_SIL_SeparationPin");if(sil_card(part))return text("#LOC_SIL_Card");auto* sensor=sil_find(sensors_,type);return sensor?qt(sensor->value("name",std::string{})):QString{};}
    QMap<int,SilPinUse> uses()const{
        QMap<int,SilPinUse> result;const auto mark=QString::fromUtf8("、");
        auto add=[&](const Json& number,const QString& part,const QString& role,QColor colour,const char* list,size_t row){
            if(!number.is_number_integer()||part.isEmpty())return;for(const auto& problem:problems_)if(problem.value("list",std::string{})==list&&problem.value("index",-1)==int(row))colour=sil_color("bad");
            auto found=result.find(number.get<int>());if(found==result.end()){result.insert(number.get<int>(),{part,role,colour});return;}
            if(!found->part.split(mark).contains(part))found->part+=mark+part;if(found->role.isEmpty())found->role=role;if(colour==sil_color("bad"))found->color=colour;
        };
        const auto& parts=code_.at("parts");for(size_t i=0;i<parts.size();++i)for(const auto& pin:sil_part_pins(parts[i],sensors_))add(parts[i].value("pins",Json::object()).value(pin.role,Json()),partName(parts[i]),pin.role=="PIN"?QString{}:qt(pin.role),sil_color(sil_signal(parts[i])?"signal":"part"),"parts",i);
        const auto& outputs=code_.at("outputs");for(size_t i=0;i<outputs.size();++i){const auto id=qt(outputs[i].value("target",std::string{}));for(const auto& target:targets_)if(target.second==id)add(outputs[i].value("pin",Json()),target.first,{},sil_color("output"),"outputs",i);}return result;
    }
    void markRows(){
        for(int list:{0,1})for(int row=0;row<int(cards_[list].size());++row){QStringList tips;for(const auto& problem:problems_)if(problem.value("list",std::string{})==(list?"outputs":"parts")&&problem.value("index",-1)==row)if(auto tip=text(problem.at("key")).replace("<<1>>",qt(problem.value("name",std::string{}))).replace("<<2>>",qt(problem.value("value",std::string{})));!tips.contains(tip))tips<<tip;cards_[list][size_t(row)].frame->setBad(!tips.isEmpty(),tips.join('\n'));}
        if(board_choice_)board_choice_->setStyleSheet(board()?QString{}:"QComboBox {border:2px solid #e05252;}");
        if(picture_){picture_->board->setBoard(board()?*board():Json::object(),uses());picture_->fit();}
    }
    Choices pinChoices(const std::string& role)const{// Pins made for the role first, then every other digital pin.
        Choices first,rest;if(board())for(const char* side:{"left","right"})for(const auto& pin:board()->value(side,Json::array())){
            if(!pin.value("number",Json()).is_number_integer())continue;auto functions=pin.value("functions",Json::array());auto has=[&](const std::string& name){return std::find(functions.begin(),functions.end(),name)!=functions.end();};
            QPair<QString,QString> choice{qt(pin.value("label",std::string{})),QString::number(pin.at("number").get<int>())};if(!role.empty()&&has(role))first.push_back(choice);else if(has("digital"))rest.push_back(choice);}
        auto order=[](const auto& a,const auto& b){return a.second.toInt()<b.second.toInt();};std::stable_sort(first.begin(),first.end(),order);std::stable_sort(rest.begin(),rest.end(),order);return first+rest;
    }
    QComboBox* pin(QWidget* parent,const std::string& role,const Json& value,const std::function<void(int)>& chosen){
        auto* combo=dropdown(parent,pinChoices(role),value.is_number_integer()?QString::number(value.get<int>()):QString{},112);combo->setProperty("sil_pin",true);for(QWidget* watched:{static_cast<QWidget*>(combo),static_cast<QWidget*>(combo->lineEdit())})watched->installEventFilter(this);
        connect(combo,&QComboBox::currentIndexChanged,this,[this,combo,chosen](){if(combo->currentIndex()<0)return;if(combo==pin_box_)choosePin(nullptr);chosen(combo->currentData().toInt());});return combo;
    }
    void choosePin(QComboBox* combo){
        if(pin_box_==combo)return;delete pin_mark_.data();if(!pin_box_&&combo)qApp->installEventFilter(this);if(!combo)qApp->removeEventFilter(this);pin_box_=combo;QSet<int> numbers;
        if(combo){pin_mark_=new ChosenMark(combo);for(int i=0;i<combo->count();++i)numbers<<combo->itemData(i).toInt();}picture_->board->setChoices(numbers);
    }
    // A pin belongs to one part or output: the row it is given to takes it from the others. Parts on the same bus go on sharing its lines.
    bool takePin(const char* list,size_t row,const std::string& role,int number){
        bool taken=false;const Json self=list==std::string("parts")?code_.at("parts")[row]:Json::object();const auto bus=self.value("bus",std::string{});auto& parts=code_["parts"];
        for(size_t i=0;i<parts.size();++i)if(parts[i].contains("pins"))for(auto it=parts[i]["pins"].begin();it!=parts[i]["pins"].end();++it){
            const bool own=list==std::string("parts")&&i==row;if(it.value()!=number||(own&&it.key()==role))continue;
            if(!own&&it.key()==role&&role!="CS"&&role!="PIN"&&!bus.empty()&&parts[i].value("bus",std::string{})==bus)continue;it.value()=nullptr;taken=true;}
        auto& outputs=code_["outputs"];for(size_t i=0;i<outputs.size();++i)if((list!=std::string("outputs")||i!=row)&&outputs[i].value("pin",Json())==number){outputs[i]["pin"]=nullptr;taken=true;}
        return taken;
    }
    Choices buses(const Json& part)const{
        auto* sensor=sil_find(sensors_,part.value("type",std::string{}));const auto connections=sil_card(part)?Json::array({"SPI"}):sensor?sensor->value("connections",Json::array()):Json::array();
        std::set<std::string> names;if(board())for(const char* side:{"left","right"})for(const auto& pin:board()->value(side,Json::array()))for(const auto& function:pin.value("functions",Json::array())){auto name=function.get<std::string>();auto space=name.find(' ');if(space!=std::string::npos)names.insert(name.substr(0,space));}
        Choices result;for(const auto& connection:connections)for(const auto& name:names)if(name.rfind(connection.get<std::string>(),0)==0)result.push_back({qt(name),qt(name)});return result;
    }
    std::set<int> usedPins(size_t except)const{
        std::set<int> result;const auto& parts=code_.at("parts");for(size_t i=0;i<parts.size();++i)if(i!=except&&parts[i].contains("pins"))for(const auto& pin:parts[i].at("pins"))if(pin.is_number_integer())result.insert(pin.get<int>());
        for(const auto& output:code_.at("outputs"))if(output.value("pin",Json()).is_number_integer())result.insert(output.at("pin").get<int>());return result;
    }
    // Pins of a newly chosen part or connection: those of a part already on the same bus, otherwise the first free pins made for it.
    void assign(size_t row){
        auto& part=code_["parts"][row];auto used=usedPins(row);Json pins=Json::object();const auto bus=part.value("bus",std::string{});
        for(const auto& pin:sil_part_pins(part,sensors_)){
            if(pin.role!="CS"&&pin.role!="PIN")for(size_t i=0;i<code_.at("parts").size();++i){const auto& other=code_.at("parts")[i];if(i!=row&&other.value("bus",std::string{})==bus&&other.contains("pins")&&other.at("pins").contains(pin.role)){pins[pin.role]=other.at("pins").at(pin.role);break;}}
            if(pins.contains(pin.role))continue;pins[pin.role]=nullptr;if(pin.label.empty()||!board())continue;if(const int found=sil_default_pin(*board(),pin.label,used);found>=0){pins[pin.role]=found;used.insert(found);}
        }
        part["pins"]=std::move(pins);
    }
    void address(size_t row){
        auto& part=code_["parts"][row];part.erase("address");if(part.value("bus",std::string{}).rfind("I2C",0)!=0)return;auto* sensor=sil_find(sensors_,part.at("type").get<std::string>());auto addresses=sensor?sensor->value("addresses",Json::array()):Json::array();part["address"]=addresses.empty()?Json(nullptr):addresses.front();
        for(const auto& candidate:addresses){bool taken=false;for(size_t i=0;i<code_.at("parts").size();++i)taken|=i!=row&&code_.at("parts")[i].value("bus",std::string{})==part.at("bus")&&code_.at("parts")[i].value("address",Json())==candidate;if(!taken){part["address"]=candidate;break;}}
    }
    void choosePart(size_t row,const std::string& type){
        auto& part=code_["parts"][row];
        if(type=="flight"||type=="separation"){auto pins=part.value("pins",Json::object());part=Json{{"type",type},{"pins",{{"PIN",pins.value("PIN",Json())}}},{"level",part.value("level",std::string("HIGH"))}};return;}
        part=Json{{"type",type}};auto options=buses(part);part["bus"]=options.isEmpty()?std::string{}:options.front().second.toStdString();address(row);assign(row);
    }
    // Rows read their number from the card: it changes when a row above is removed.
    QHBoxLayout* card(int list,SilCard*& frame){frame=new SilCard(lists_[list]->parentWidget());auto* column=new QVBoxLayout(frame);column->setContentsMargins(8,5,8,5);column->setSpacing(2);auto* line=new QHBoxLayout;column->addLayout(line);line->setSpacing(8);return line;}
    void finishCard(QHBoxLayout* line,const char* list,SilCard* frame){
        line->addStretch();frame->more=more_button(frame,catalog_);line->addWidget(frame->more);
        connect(frame->more,&QToolButton::clicked,this,[this,list,frame](){const size_t row=size_t(frame->row);auto* menu=popup_menu(this);if(const auto& rows=code_.at(list);list==std::string("parts")&&row<rows.size()&&(sil_card(rows[row])||sil_find(sensors_,rows[row].value("type",std::string{}))))menu->addAction(text("#LOC_SIL_Details"),this,[this,row](){details(row);});menu->addAction(text("#LOC_Button_Delete"),this,[this,list,row](){auto& rows=code_[list];if(row<rows.size())rows.erase(rows.begin()+row);touch(true);});popup_below(menu,frame->more);});
    }
    void details(size_t row){
        if(row>=code_.at("parts").size())return;const auto before=code_.at("parts")[row];PartDialog dialog(catalog_,before,sensors_,partName(before),window());dialog.exec();if(auto value=dialog.part();value!=before){code_["parts"][row]=std::move(value);touch(true);}
    }
    // Values of the details window that differ from the defaults, in one line below the row.
    QString detailText(const Json& part)const{
        QStringList shown;auto number=[&](const char* key){auto value=part.value(key,Json(0));return value.is_string()?qt(value):QString::number(value.get<double>());};if(sil_oriented(part,sensors_)&&(part.contains("nose")||part.contains("angle")))shown<<text("#LOC_SIL_MountingText").replace("<<1>>",sil_nose(part).id).replace("<<2>>",sil_nose(part).side).replace("<<3>>",number("angle"));
        if(auto kind=part.value("failure",std::string{});!kind.empty())shown<<text("#LOC_SIL_FailureText").replace("<<1>>",number("failure_s")).replace("<<2>>",text(failure_key(kind)));return shown.join(QString::fromUtf8("　"));
    }
    SilCard* partRow(size_t at){
        const auto& part=code_.at("parts")[at];SilCard* frame=nullptr;auto* line=card(0,frame);auto type=part.value("type",std::string{});auto label=[&](const QString& value){line->addWidget(new QLabel(value,frame));};
        Choices types;for(const auto& sensor:sensors_)types.push_back({qt(sensor.value("name",std::string{})),qt(sensor.at("id"))});types.push_back({text("#LOC_SIL_Card"),"sd"});types.push_back({text("#LOC_SIL_FlightPin"),"flight"});types.push_back({text("#LOC_SIL_SeparationPin"),"separation"});
        auto* choice=dropdown(frame,types,qt(type),170);choice->setObjectName("sil.part.type");line->addWidget(choice);connect(choice,&QComboBox::currentIndexChanged,this,[this,frame,choice](){if(choice->currentIndex()<0)return;choosePart(size_t(frame->row),choice->currentData().toString().toStdString());touch(true);});line->addSpacing(8);
        auto setPin=[this,frame](const std::string& role){return [this,frame,role](int number){code_["parts"][size_t(frame->row)]["pins"][role]=number;touch(takePin("parts",size_t(frame->row),role,number));};};auto current=part.value("pins",Json::object());
        if(sil_signal(part)){
            label(text("#LOC_SIL_Pin"));auto* combo=pin(frame,{},current.value("PIN",Json()),setPin("PIN"));combo->setObjectName("sil.part.pin.PIN");line->addWidget(combo);line->addSpacing(8);label(text(type=="flight"?"#LOC_SIL_AfterLiftoff":"#LOC_SIL_AfterSeparation"));
            auto* level=dropdown(frame,{{"HIGH","HIGH"},{"LOW","LOW"}},qt(part.value("level",std::string("HIGH"))),86);level->setObjectName("sil.part.level");line->addWidget(level);connect(level,&QComboBox::currentIndexChanged,this,[this,frame,level](){code_["parts"][size_t(frame->row)]["level"]=level->currentData().toString().toStdString();touch();});
        }else if(auto* sensor=sil_find(sensors_,type);sensor||sil_card(part)){
            label(text("#LOC_SIL_Connection"));auto* bus=dropdown(frame,buses(part),qt(part.value("bus",std::string{})),84);bus->setObjectName("sil.part.bus");line->addWidget(bus);
            connect(bus,&QComboBox::currentIndexChanged,this,[this,frame,bus](){if(bus->currentIndex()<0)return;const size_t row=size_t(frame->row);code_["parts"][row]["bus"]=bus->currentData().toString().toStdString();address(row);assign(row);touch(true);});
            if(sensor&&part.value("bus",std::string{}).rfind("I2C",0)==0){
                label(text("#LOC_SIL_Address"));Choices addresses;for(const auto& value:sensor->value("addresses",Json::array()))addresses.push_back({sil_hex(value),QString::number(value.get<int>())});auto given=part.value("address",Json());auto* address_choice=dropdown(frame,addresses,given.is_number_integer()?QString::number(given.get<int>()):QString{},84);address_choice->setObjectName("sil.part.address");line->addWidget(address_choice);
                connect(address_choice,&QComboBox::currentIndexChanged,this,[this,frame,address_choice](){if(address_choice->currentIndex()<0)return;code_["parts"][size_t(frame->row)]["address"]=address_choice->currentData().toInt();touch();});
            }
            line->addSpacing(8);for(const auto& role:sil_part_pins(part,sensors_)){label(qt(role.role));auto* combo=pin(frame,role.label,current.value(role.role,Json()),setPin(role.role));combo->setObjectName("sil.part.pin."+qt(role.role));line->addWidget(combo);}
        }
        finishCard(line,"parts",frame);if(auto shown=detailText(part);!shown.isEmpty()){auto* note=new QLabel(shown,frame);note->setObjectName("sil.part.note");note->setProperty("muted",true);static_cast<QVBoxLayout*>(frame->layout())->addWidget(note);}return frame;
    }
    Choices freeTargets(size_t row)const{// Without the targets of the other rows.
        auto result=targets_;const auto& outputs=code_.at("outputs");for(size_t i=0;i<outputs.size();++i)if(i!=row)for(qsizetype k=result.size();k--;)if(result[k].second==qt(outputs[i].value("target",std::string{})))result.removeAt(k);return result;
    }
    void refreshTargets(){
        const auto& outputs=code_.at("outputs");for(size_t i=0;i<cards_[1].size()&&i<outputs.size();++i)if(auto* combo=cards_[1][i].frame->findChild<QComboBox*>("sil.output.target")){
            auto wanted=freeTargets(i);bool same=combo->count()==wanted.size();for(int k=0;same&&k<combo->count();++k)same=combo->itemData(k).toString()==wanted[k].second&&combo->itemText(k)==wanted[k].first;if(same)continue;
            QSignalBlocker block(combo);combo->clear();for(const auto& choice:wanted)combo->addItem(choice.first,choice.second);const int current=combo->findData(qt(outputs[i].value("target",std::string{})));combo->setCurrentIndex(current);if(current<0)combo->setEditText({});}
    }
    SilCard* outputRow(size_t at){
        const auto& output=code_.at("outputs")[at];SilCard* frame=nullptr;auto* line=card(1,frame);
        auto choose=[&](const char* key,const Choices& choices,int width,bool rebuild=false){auto* combo=dropdown(frame,choices,qt(output.value(key,std::string{})),width);combo->setObjectName(QString("sil.output.")+key);line->addWidget(combo);connect(combo,&QComboBox::currentIndexChanged,this,[this,frame,key,combo,rebuild](){if(combo->currentIndex()<0)return;auto& row=code_["outputs"][size_t(frame->row)];const bool before=sil_surface(row.value("target",std::string{})).has_value();row[key]=combo->currentData().toString().toStdString();touch(rebuild||before!=sil_surface(row.value("target",std::string{})).has_value());if(key==std::string("target"))refreshTargets();});};
        auto number=[&](const char* label,const char* key,const char* unit){line->addWidget(new QLabel(text(label),frame));auto* entry=sil_number(frame,catalog_,(std::string("output.")+key).c_str(),output.value(key,Json(0)),60,[this,frame,key](const Json& value){auto& row=code_["outputs"][size_t(frame->row)];if(row.value(key,Json())==value)return;row[key]=value;touch();});entry->setObjectName(QString("sil.output.")+key);line->addWidget(sil_with_unit(frame,entry,unit));};
        choose("target",freeTargets(at),180);line->addSpacing(8);
        line->addWidget(new QLabel(text("#LOC_SIL_Pin"),frame));auto* combo=pin(frame,{},output.value("pin",Json()),[this,frame](int value){code_["outputs"][size_t(frame->row)]["pin"]=value;touch(takePin("outputs",size_t(frame->row),{},value));});combo->setObjectName("sil.output.pin");line->addWidget(combo);line->addSpacing(8);
        // A control fin or the gimbal follows its servo: the settings of the linkage are those of the Control page.
        if(sil_surface(output.value("target",std::string{}))){finishCard(line,"outputs",frame);return frame;}
        choose("method",{{text("#LOC_SIL_Servo"),"servo"},{text("#LOC_SIL_PinDigital"),"digital"}},104,true);if(sil_servo(output))number("#LOC_SIL_ActingAngle","angle","deg");else choose("level",{{"HIGH","HIGH"},{"LOW","LOW"}},86);
        line->addSpacing(8);number("#LOC_SIL_ActingDelay","delay_ms","ms");finishCard(line,"outputs",frame);return frame;
    }
    // Removed inputs must not report a value for a row that no longer exists.
    void discard(QWidget* widget){if(pin_box_&&widget->isAncestorOf(pin_box_))choosePin(nullptr);for(auto* child:widget->findChildren<QObject*>())child->blockSignals(true);if(auto* parent=widget->parentWidget();parent&&parent->layout())parent->layout()->removeWidget(widget);widget->hide();widget->deleteLater();}
    void fillRows(int list){
        const Json& rows=code_.at(list?"outputs":"parts");auto& cards=cards_[list];size_t head=0,tail=0;
        if(!stale_){while(head<cards.size()&&head<rows.size()&&cards[head].made==rows[head])++head;while(tail<cards.size()-head&&tail<rows.size()-head&&cards[cards.size()-1-tail].made==rows[rows.size()-1-tail])++tail;}
        for(size_t i=head;i<cards.size()-tail;++i)discard(cards[i].frame);cards.erase(cards.begin()+std::ptrdiff_t(head),cards.end()-std::ptrdiff_t(tail));
        for(size_t row=head;row<rows.size()-tail;++row){auto* frame=list?outputRow(row):partRow(row);ui_spacing(frame);lists_[list]->insertWidget(int(row),frame);frame->show();cards.insert(cards.begin()+std::ptrdiff_t(row),{frame,rows[row]});}
        for(size_t row=0;row<cards.size();++row){auto* frame=cards[row].frame;auto name=QString("sil.%1.%2").arg(list?"outputs":"parts").arg(row);frame->row=int(row);frame->setObjectName(name);frame->more->setObjectName(name+".more");}if(list)refreshTargets();
    }
    QGroupBox* power(QWidget* parent){
        auto* group=new QGroupBox(text("#LOC_SIL_Power"),parent);auto* row=new QHBoxLayout(group);row->setContentsMargins(8,6,6,8);
        power_=sil_number(group,catalog_,"power.on_s",code_.at("power").at("on_s"),60,[this](const Json& value){if(code_["power"].value("on_s",Json())==value)return;code_["power"]["on_s"]=value;touch();});power_->setObjectName("sil.power.on_s");row->addWidget(new QLabel(text("#LOC_SIL_PowerOn"),group));row->addWidget(sil_with_unit(group,power_,"s"));
        return group;
    }
    void build(){
        auto* layout=static_cast<QVBoxLayout*>(wiring_->layout());
        page_=new QWidget(wiring_);auto* page=new QVBoxLayout(page_);page->setContentsMargins(0,0,0,0);page->setSpacing(8);layout->addWidget(page_);
        auto* top=new QHBoxLayout;top->setSpacing(14);auto* left=new QVBoxLayout;left->addStretch();left->addWidget(new QLabel(text("#LOC_SIL_Board"),page_));
        board_choice_=dropdown(page_,{},{},190);board_choice_->setObjectName("sil.board");left->addWidget(board_choice_);connect(board_choice_,&QComboBox::currentIndexChanged,this,[this](){if(board_choice_->currentIndex()<0)return;code_["board"]=board_choice_->currentData().toString().toStdString();stale_=true;touch(true);});
        auto* edit=sil_button(page_,text("#LOC_SIL_EditPresets"),"sil.board.presets",[this](){if(presets)presets(true,qt(code_.value("board",std::string{})));});left->addWidget(edit);left->addSpacing(10);auto* supply=power(page_);left->addWidget(supply);left->addStretch();top->addLayout(left);
        picture_=new BoardScroll(page_);picture_->setObjectName("sil.board.picture");top->addWidget(picture_,1,Qt::AlignVCenter);page->addLayout(top);
        auto* area=new QScrollArea(page_);area->setObjectName("sil.wiring.rows");area->setFrameShape(QFrame::NoFrame);area->setWidgetResizable(true);auto* content=new QWidget(area);auto* rows=new QVBoxLayout(content);rows->setContentsMargins(0,0,0,0);rows->setSpacing(10);
        auto group=[&](int list,const char* title){auto* box=new QGroupBox(text(title),content);lists_[list]=new QVBoxLayout(box);lists_[list]->setSpacing(6);rows->addWidget(box);return box;};
        auto* items=group(0,"#LOC_SIL_Parts");auto* bar=new QHBoxLayout;bar->addWidget(sil_button(items,text("#LOC_SIL_Add"),"sil.parts.add",[this](){code_["parts"].push_back({{"type",""}});added_=0;touch(true);}));bar->addWidget(sil_button(items,text("#LOC_SIL_EditPresets"),"sil.parts.presets",[this](){if(presets)presets(false,{});}));bar->addStretch();lists_[0]->addLayout(bar);
        auto* box=group(1,"#LOC_Common_Output_Label");lists_[1]->addWidget(sil_button(box,text("#LOC_SIL_Add"),"sil.outputs.add",[this](){addOutput();}),0,Qt::AlignLeft);rows->addStretch();
        area->setWidget(content);area_=area;area->viewport()->setAutoFillBackground(false);content->setAutoFillBackground(false);page->addWidget(area,1);ui_spacing(page_);const int column=std::max(board_choice_->width(),supply->sizeHint().width());board_choice_->setFixedWidth(column);supply->setFixedWidth(column);
    }
    void wire(){
        rewire_.stop();WidgetUpdateGuard updates(wiring_);if(!page_)build();
        {QSignalBlocker block(board_choice_);bool same=board_choice_->count()==int(boards_.size());for(int i=0;same&&i<board_choice_->count();++i)same=board_choice_->itemData(i).toString()==qt(boards_[size_t(i)].at("id"))&&board_choice_->itemText(i)==qt(boards_[size_t(i)].value("name",std::string{}));
            if(!same){board_choice_->clear();for(const auto& value:boards_)board_choice_->addItem(qt(value.value("name",std::string{})),qt(value.at("id")));}
            const int at=board_choice_->findData(qt(code_.value("board",std::string{})));board_choice_->setCurrentIndex(at);if(at<0)board_choice_->setEditText({});}
        if(!power_->hasFocus())power_->setValue(code_.at("power").at("on_s"));fillRows(0);
        fillRows(1);stale_=false;settleRows();markRows();
    }
    // Gives the rows their final size before the next picture is drawn; otherwise one frame shows them squeezed into the old height.
    void settleRows(){
        auto* content=area_->widget();for(auto* list:lists_)if(list){list->activate();list->parentWidget()->updateGeometry();}content->layout()->activate();content->resize(content->width(),std::max(content->minimumSizeHint().height(),area_->viewport()->height()));content->layout()->activate();for(auto* list:lists_)if(list)list->activate();
        if(added_>=0&&lists_[added_]&&!cards_[added_].empty()){auto* box=lists_[added_]->parentWidget();area_->verticalScrollBar()->setMaximum(std::max(0,content->height()-area_->viewport()->height()));area_->ensureVisible(0,box->y()+box->height(),0,0);}added_=-1;
    }
    void addOutput(){
        std::set<std::string> used;for(const auto& output:code_.at("outputs"))used.insert(output.value("target",std::string{}));std::string target;
        for(const auto& choice:targets_)if(target.empty()&&!used.count(choice.second.toStdString()))target=choice.second.toStdString();
        code_["outputs"].push_back({{"target",target},{"pin",nullptr},{"method","servo"},{"angle",sil_field("output.angle").at("default")},{"level","HIGH"},{"delay_ms",0}});added_=1;touch(true);
    }
};

QString SilPage::text(const char* key)const{return translated(catalog_,key);}
SilPage::SilPage(const Json& catalog,bool payload,QWidget* parent):QWidget(parent),catalog_(catalog),payload_(payload){
    setObjectName(payload?"sil.payload":"sil.vehicle");setProperty("state_key","sil.codes");auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
    tabs_=new SilTabs(this,catalog_,200,true);tabs_->setObjectName("sil.codes");layout->addWidget(tabs_,1);tabs_->created=[this](){add();};tabs_->selected=[this](const QString& id){if(!id.isEmpty())panel(id);};
    tabs_->renamed=[this](const QString& id,const QString& name){flush();(*code(id))["name"]=name.toStdString();commit({{"sil.codes",codes_.dump()}});if(auto shown=panels_.value(id))shown->setCode(*code(id),boards_,sensors_);};
    tabs_->copied=[this](const QString& id){flush();auto copy=*code(id);auto added=sil_new_id();copy["id"]=added;copy["name"]=sil_new_name(codes_,qt(copy.at("name"))).toStdString();codes_.push_back(std::move(copy));commit({{"sil.codes",codes_.dump()}});tabs_->select(qt(added));};
    tabs_->removed=[this](const QString& id){flush();sil_erase(codes_,id);Json values={{"sil.codes",codes_.dump()}};auto found=std::find(active_.begin(),active_.end(),id.toStdString());if(found!=active_.end()){active_.erase(found);values["sil.active"]=Json(active_).dump();}commit(std::move(values));};
    tabs_->moved=[this](const QStringList& ids){flush();sil_reorder(codes_,ids);commit({{"sil.codes",codes_.dump()}});};
    tabs_->toggled=[this](const QString& id,bool on){auto name=id.toStdString();auto found=std::find(active_.begin(),active_.end(),name);if(on&&found==active_.end())active_.push_back(name);else if(!on&&found!=active_.end())active_.erase(found);commit({{"sil.active",Json(active_).dump()}});};
}
Json* SilPage::code(const QString& id){return sil_item(codes_,id);}
bool SilPage::own(const Json& code)const{return (code.value("body",std::string{})=="payload")==payload_;}
QList<QPair<QString,QString>> SilPage::targets(const Json& state)const{
    // What the body itself has comes first; the name of the other body is put before its parts.
    Choices result;static const std::map<std::string,const char*> names={{"main","#LOC_SIL_MainParachute"},{"second","#LOC_Common_SecondParachute_Label"},{"separation","#LOC_Output_Custom_Event_PAYLOAD_SEPARATION"},{"ignition","#LOC_SIL_PayloadIgnition"},{"payload_parachute","#LOC_SIL_PayloadParachute"},{"tvc_x","#LOC_Control_TVC_X_Label"},{"tvc_y","#LOC_Control_TVC_Y_Label"},{"payload_tvc_x","#LOC_Control_PayloadTVC_X_Label"},{"payload_tvc_y","#LOC_Control_PayloadTVC_Y_Label"}};
    auto add=[&](std::initializer_list<const char*> ids){for(const char* id:ids)result.push_back({text(names.at(id)),id});};
    auto surfaces=[&](bool payload){
        if(payload)add({"payload_tvc_x","payload_tvc_y"});else add({"tvc_x","tvc_y"});
        const auto body=payload==payload_?QString{}:text(payload?"#LOC_Common_Payload_Label":"#LOC_Common_Vehicle_Label")+" ";
        const auto sets=fin_sets(state,payload);for(const auto& set:*sets)for(int i=1;i<=fin_count(set);++i)result.push_back({body+qt(set.value("name",std::string{}))+" "+text(("#LOC_Control_Fin_"+std::to_string(i)+"_Short").c_str()),qt(sil_fin_target(payload,set.at("id").get<std::string>(),i))});};
    if(payload_)add({"ignition","payload_parachute"});else{add({"main","second","separation","ignition","payload_parachute"});}
    surfaces(payload_);if(payload_)add({"main","second","separation"});surfaces(!payload_);return result;
}
void SilPage::commit(Json values){for(auto it=values.begin();it!=values.end();++it)texts_[it.key()]=it.value().get<std::string>();refreshTabs();if(changed)changed(values);}
void SilPage::edited(const Json& value){if(error_.is_object()&&error_.value("code",Json())==value.at("id"))error_=nullptr;auto* stored=code(qt(value.at("id")));if(!stored)return;*stored=value;commit({{"sil.codes",codes_.dump()}});}
SilCodePanel* SilPage::panel(const QString& id){
    auto& shown=panels_[id];if(shown)return shown;auto* pane=tabs_->pane(id);auto* value=code(id);if(!pane||!value)return nullptr;shown=new SilCodePanel(catalog_,*value,boards_,sensors_,targets_,pane);pane->layout()->addWidget(shown);
    shown->edited=[this](const Json& next){edited(next);};shown->presets=[this](bool boards,const QString& selected){editPresets(boards,selected);};shown->libraries=[this](const QString& library,const QString& file,int line){editLibraries(library,file,line);};shown->history=[this](bool redo){if(history)history(redo);};
    for(const auto& entry:monitor_)if(entry.at("code")==id.toStdString())shown->setMonitor(entry.at("lines"));refreshProblems();return shown;
}
void SilPage::refreshTabs(){QList<SilTabs::Item> items;for(const auto& value:codes_)if(own(value))items<<SilTabs::Item{qt(value.at("id")),qt(value.value("name",std::string{})),std::find(active_.begin(),active_.end(),value.at("id").get<std::string>())!=active_.end()};tabs_->setItems(items);}
void SilPage::refreshProblems(){
    for(auto it=panels_.begin();it!=panels_.end();++it)if(it.value()){Json own=Json::array();for(const auto& problem:problems_)if(problem.at("code")==it.key().toStdString())own.push_back(problem);if(error_.is_object()&&error_.value("code",Json())==it.key().toStdString())own.push_back(error_);it.value()->setProblems(own);}
}
void SilPage::setState(const Json& state){
    auto fresh=[&](const char* key){auto value=state.value(key,std::string{});auto found=texts_.find(key);if(found!=texts_.end()&&found->second==value)return false;texts_[key]=std::move(value);return true;};
    const bool codes=fresh("sil.codes"),active=fresh("sil.active"),boards=fresh("sil.boards"),sensors=fresh("sil.sensors");if(fresh("sil.libraries"))libraries_=sil_own_libraries(*sil_libraries(state));
    if(boards)boards_=*sil_boards(state);if(sensors)sensors_=*sil_sensors(state);if(active||codes)active_=sil_active(state);
    if(auto next=targets(state);next!=targets_){targets_=std::move(next);for(const auto& value:panels_)if(value)value->setTargets(targets_);}
    if(codes){const auto next=*sil_codes(state);size_t before=0,after=0;for(const auto& value:codes_)before+=own(value);for(const auto& value:next)after+=own(value);changed_here_|=before!=after;}
    if(codes||boards||sensors){
        error_=nullptr;QString moved;int count=0;if(codes){const auto next=*sil_codes(state);for(const auto& value:next)if(auto* old=code(qt(value.at("id")));old&&*old!=value&&own(value)){changed_here_=true;moved=qt(value.at("id"));++count;}codes_=next;}
        if(codes||active)refreshTabs();for(auto it=panels_.begin();it!=panels_.end();)if(!it.value()||!code(it.key()))it=panels_.erase(it);else{it.value()->setCode(*code(it.key()),boards_,sensors_);++it;}
        if(count==1)tabs_->select(moved);
    }else if(active)refreshTabs();
    if(auto id=tabs_->current();!id.isEmpty())panel(id);problems_=sil_problems(state);refreshProblems();
}
void SilPage::flush(){if(auto value=panels_.value(tabs_->current()))value->flush();}
void SilPage::runStarted(){flush();error_=nullptr;library_errors_=Json::array();monitor_=Json::array();for(const auto& value:panels_)if(value)value->setMonitor(Json::array());refreshProblems();}
QString SilPage::runFinished(const Json& result){
    if(auto monitor=result.value("sil_monitor",Json());monitor.is_array())monitor_=std::move(monitor);for(const auto& entry:monitor_)if(auto value=panels_.value(qt(entry.at("code"))))value->setMonitor(entry.at("lines"));
    auto error=result.value("sil_error",Json());if(!error.is_object()||!error.contains("key"))return {};auto id=qt(error.value("code",std::string{}));
    if(auto* failed=code(id);failed&&own(*failed)){const bool compiler=error.value("category",std::string{})=="compile",row=!error.value("list",std::string{}).empty();if(compiler||row){tabs_->select(id);auto* shown=panel(id);if(compiler){const auto log=qt(error.value("compiler",std::string{}));library_errors_=sil_library_errors(sil_all_libraries(libraries_),log);shown->setCompilerText(log);}else{error_=error;refreshProblems();shown->showWiring();}if(opened)opened();}}
    return translated(catalog_,error.at("key")).replace("<<1>>",qt(error.value("name",std::string{}))).replace("<<2>>",qt(error.value("value",std::string{})));
}
void SilPage::add(){
    flush();auto id=sil_new_id();Json code;
    code["id"]=id;code["name"]=sil_new_name(codes_,text("#LOC_Button_New")).toStdString();code["body"]=payload_?"payload":"vehicle";code["files"]=Json::array();code["files"].push_back({{"name","sketch.ino"},{"text","void setup() {\n\n}\n\nvoid loop() {\n\n}\n"}});code["board"]=boards_.empty()?Json(""):boards_.front().at("id");
    code["power"]={{"on_s",sil_field("power.on_s").at("default")}};code["parts"]=Json::array();code["outputs"]=Json::array();
    codes_.push_back(std::move(code));commit({{"sil.codes",codes_.dump()}});tabs_->select(qt(id));
}
void SilPage::editPresets(bool boards,const QString& selected){
    flush();auto& current=boards?boards_:sensors_;SilPresetDialog dialog(catalog_,current,boards,selected,window());dialog.exec();if(dialog.items()==current)return;
    current=dialog.items();error_=nullptr;for(auto it=panels_.begin();it!=panels_.end();++it)if(it.value())if(auto* value=code(it.key()))it.value()->setCode(*value,boards_,sensors_);commit({{boards?"sil.boards":"sil.sensors",current.dump()}});
}
void SilPage::editLibraries(const QString& library,const QString& file,int line){
    if(const auto all=sil_all_libraries(libraries_);!file.isEmpty()&&std::none_of(all.begin(),all.end(),[&](const Json& value){return qt(sil_library_folder(value.at("name")))==library;}))return;
    flush();SilLibraryDialog dialog(catalog_,libraries_,codes_,library_errors_,window());if(!file.isEmpty())dialog.openLine(library,file,line);dialog.exec();if(dialog.items()==libraries_)return;libraries_=dialog.items();commit({{"sil.libraries",libraries_.dump()}});
}
}
