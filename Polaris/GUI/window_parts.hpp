#pragma once
// What the files of the window (window*.cpp, map.cpp) share.
#include "GUI/window.hpp"
#include "GUI/update.hpp"
#include "Simulation/monte_carlo.hpp"
#include "Simulation/custom_run.hpp"
#include "Simulation/fin_sets.hpp"
#include "Simulation/request.hpp"
#include "GUI/sil_page.hpp"
#include "GUI/structure_page.hpp"
#include "GUI/custom_run_dialog.hpp"
#include "Design/export.hpp"
#include "Design/design.hpp"
#include "Output/animation.hpp"
#include <QSplitter>
#include <QTabWidget>
#include <QClipboard>
#include <QScreen>
#include <QScrollBar>
#include <QApplication>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGroupBox>
#include <QScrollArea>
#include <QPushButton>
#include <QHeaderView>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QVersionNumber>
#include <QCloseEvent>
#include <QSignalBlocker>
#include <QTimer>
#include <QDir>
#include <QtConcurrent>
#include <QDateTime>
#include <QFileInfo>
#include <QPointer>
#include <QMouseEvent>
#include <QGridLayout>
#include <QDateTimeEdit>
#include <QDesktopServices>
#include <QUrl>
#include <QKeyEvent>
#include <QProgressDialog>
#include <QContextMenuEvent>
#include <QScopedValueRollback>
#include <QRegularExpression>
#include <QSlider>
#include <QLocale>
#include <QLibraryInfo>
#include <cmath>
#include <QResizeEvent>
#include <QMenu>
#include <QRadioButton>
#include <QPainter>
#include <set>
namespace polaris::desktop {
class ActiveSectionStack:public QStackedWidget {
public:
    using QStackedWidget::QStackedWidget;
    QSize sizeHint()const override {return currentWidget()?currentWidget()->sizeHint():QSize{};}
    QSize minimumSizeHint()const override {return currentWidget()?currentWidget()->minimumSizeHint():QSize{};}
};
// A page of tabs that asks for room only while it is the one shown.
class TabPage final:public QWidget {
public:using QWidget::QWidget;bool current=false;
    QSize sizeHint()const override{return current?QWidget::sizeHint():QSize(0,0);}QSize minimumSizeHint()const override{return current?QWidget::minimumSizeHint():QSize(0,0);}
};
// A section whose title, with its switch, sits on the top border; only the heading remains while the section is hidden.
class ToggleSection:public QWidget {
public:
    explicit ToggleSection(QWidget* parent):QWidget(parent),group(new QGroupBox(this)),head(new QWidget(this)){
        head->setAutoFillBackground(true);auto* line=new QHBoxLayout(head);line->setContentsMargins(5,0,5,0);line->setSpacing(8);
        auto* outer=new QVBoxLayout(this);outer->setContentsMargins(0,0,0,0);outer->setSpacing(0);outer->addWidget(group);setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
    }
    // At least as high as the heading, and never lower than the inputs that are shown.
    QSize sizeHint()const override{return QWidget::sizeHint().expandedTo({0,head->sizeHint().height()});}QSize minimumSizeHint()const override{return QWidget::minimumSizeHint().expandedTo({0,head->sizeHint().height()});}
    void place(){const int height=head->sizeHint().height();layout()->setContentsMargins(0,std::max(0,height/2-ui_pixels(this,8)),0,0);head->adjustSize();head->move(ui_pixels(this,9),0);head->raise();}
    QGroupBox* group;QWidget* head;
protected:
    void resizeEvent(QResizeEvent* event)override {QWidget::resizeEvent(event);place();}
};
class ComponentSections:public QGroupBox {
public:
    ComponentSections(QWidget* parent,const QList<QPair<QString,QString>>& choices):QGroupBox(parent){
        setProperty("component_sections",true);ensurePolished();// The box takes the margins of its own style only when it was styled before.
        setStyleSheet(ui_style("QGroupBox[component_sections=\"true\"] {margin-top:16px;padding-top:12px;}",this));
        auto* body=new QVBoxLayout(this);body->setContentsMargins(10,18,10,10);body->setSpacing(0);
        stack_=new ActiveSectionStack(this);stack_->setObjectName("component.pages");stack_->setFrameShape(QFrame::NoFrame);body->addWidget(stack_);
        selector_=new ChoiceButtons(this,choices);selector_->setObjectName("component.selector");selector_->setAutoFillBackground(true);
        selector_->changed=[this](const QString& value){stack_->setCurrentIndex(value.toInt());};
        connect(stack_,&QStackedWidget::currentChanged,this,[this](int index){
            selector_->setValue(QString::number(index));stack_->updateGeometry();updateGeometry();
            if(auto* owner=parentWidget();owner&&owner->layout()){owner->layout()->invalidate();owner->layout()->activate();}
            if(shown)shown(index);
        });
        setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
    }
    QStackedWidget* pages()const{return stack_;}// The parent of a section: filled there, it is not styled a second time when it is added.
    void addSection(QWidget* content){stack_->addWidget(content);}
    int current()const{return stack_->currentIndex();}
    std::function<void(int)> shown;
    void reveal(QWidget* target){for(int i=0;i<stack_->count();++i)if(stack_->widget(i)->isAncestorOf(target)){stack_->setCurrentIndex(i);break;}}
    QSize minimumSizeHint()const override {auto size=QGroupBox::minimumSizeHint();size.setWidth(std::max(size.width(),selector_->sizeHint().width()+ui_pixels(this,24)));return size;}
protected:
    void resizeEvent(QResizeEvent* event)override {QGroupBox::resizeEvent(event);selector_->adjustSize();selector_->move(ui_pixels(this,12),0);selector_->raise();}
private:
    ActiveSectionStack* stack_;
    ChoiceButtons* selector_;
};
// A page whose sections differ in height: its contents neither change their width nor move when another section is chosen.
class SectionScroll final:public QScrollArea {
public:
    explicit SectionScroll(QWidget* parent):QScrollArea(parent){
        // The room of the bar is kept; the bar is painted only when there is something to scroll.
        struct Bar final:QScrollBar {using QScrollBar::QScrollBar;void paintEvent(QPaintEvent* event)override{if(maximum()>minimum())QScrollBar::paintEvent(event);}};
        setVerticalScrollBar(new Bar(Qt::Vertical,this));setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        timer_.setSingleShot(true);connect(&timer_,&QTimer::timeout,this,[this](){fit();});connect(verticalScrollBar(),&QScrollBar::valueChanged,this,[this](){if(spare_&&spare_->height()>0)timer_.start(0);});
    }
    // Before another section is shown: the page keeps its place although the new section may be short.
    void hold(){if(!widget()||!verticalScrollBar()->value())return;if(!spare_){spare_=new QWidget(widget());widget()->layout()->addWidget(spare_);}spare_->setFixedHeight(verticalScrollBar()->value()+viewport()->height());spare_->show();timer_.start(0);}
private:
    QWidget* spare_=nullptr;QTimer timer_;
    void fit(){// Only as much spare room as the present place needs; none is left at the top.
        const int value=verticalScrollBar()->value(),contents=widget()->minimumSizeHint().height()-spare_->height();const int height=value?std::clamp(value+viewport()->height()-contents,0,spare_->height()):0;if(height!=spare_->height()){spare_->setFixedHeight(height);spare_->setVisible(height>0);}}
};
// The choices that need a file, and what they fall back to without one.
struct FileSource {const char *source,*path,*fallback;};
inline const FileSource fileSources[]={{"engine.thrust_source","engine.thrust_file","Constant"},{"wind.model","wind.file","Power Law"},{"aero.cd_source","aero.cd_file","Constant"},{"aero.cna_source","aero.cna_file","Constant"},{"aero.cp_source","aero.cp_file","Constant"},{"payload.engine.thrust_source","payload.engine.thrust_file","Constant"},{"payload.aero.cd_source","payload.aero.cd_file","Constant"},{"payload.aero.cna_source","payload.aero.cna_file","Constant"},{"payload.aero.cp_source","payload.aero.cp_file","Constant"}};
// A calculation input read from a file (not the animation shapes, which only change the output appearance).
inline bool calculation_file(const FileSource& link){return std::string(link.source).rfind("out.",0)!=0;}
// Whether the file of a path field can be read.
bool reference_available(const Json& state,const char* key);
}
