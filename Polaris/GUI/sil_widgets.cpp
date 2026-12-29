#include "GUI/sil_widgets.hpp"
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace polaris::desktop {
namespace {
const QColor board_fill("#1f4d3a"),board_metal("#9aa4ad"),board_chip("#14181d"),board_pin("#b89a4a"),board_text("#e7efe9");
// Tabs of one width, or (0) as wide as their text.
class EvenTabBar final:public QTabBar {
public:explicit EvenTabBar(int width):width_(width){setElideMode(Qt::ElideRight);setExpanding(false);setDrawBase(false);setStyleSheet("QTabBar::scroller{width:0px;} QTabBar::tear{width:0px;border:none;}");}
protected:
    QSize sizeHint()const override{return count()?QTabBar::sizeHint():QSize(0,ui_control_height(this)+ui_pixels(this,6));}// The add button beside the tabs needs the height without tabs too.
    QSize minimumSizeHint()const override{return count()?QTabBar::minimumSizeHint():sizeHint();}
    QSize tabSizeHint(int index)const override{auto size=QTabBar::tabSizeHint(index);if(width_)size.setWidth(ui_pixels(this,width_));return size;}
    QSize minimumTabSizeHint(int index)const override{return tabSizeHint(index);}
    void wheelEvent(QWheelEvent* event)override{turn(event);}
public:
    // The arrow buttons of Qt move the row of tabs by one tab and leave the chosen one; they are not shown themselves.
    QToolButton* arrow(bool right)const{return findChild<QToolButton*>(right?"ScrollRightButton":"ScrollLeftButton");}
    void turn(QWheelEvent* event){// The wheel moves the row of tabs, as in a drop-down list.
        if(auto* name=findChild<QLineEdit*>("sil.tab.name"))name->clearFocus();
        const auto turned=event->angleDelta();turned_+=turned.y()?turned.y():turned.x();for(;std::abs(turned_)>=120;turned_+=turned_>0?-120:120)if(auto* button=arrow(turned_<0);button->isVisible())button->click();event->accept();
    }
private:int width_,turned_=0;
};
// The name of a tab, edited in its place: Enter or leaving takes it, Esc does not.
class TabName final:public QLineEdit {
public:
    TabName(const QString& name,QTabBar* bar,int index):QLineEdit(name,bar){
        setObjectName("sil.tab.name");setProperty("history_ignore",true);auto area=bar->tabRect(index);if(auto* left=bar->tabButton(index,QTabBar::LeftSide))area.setLeft(left->geometry().right());if(auto* right=bar->tabButton(index,QTabBar::RightSide))area.setRight(right->geometry().left());
        area.setWidth(std::max(area.width(),ui_pixels(bar,110)));area.moveRight(std::min(area.right(),bar->width()));const int height=std::min(area.height(),ui_control_height(bar));setGeometry(area.left()+2,area.top()+(area.height()-height)/2,area.width()-4,height);
        selectAll();show();raise();setFocus();
    }
    std::function<void(const QString&)> taken;
protected:
    bool event(QEvent* event)override{if(event->type()==QEvent::ShortcutOverride&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape){event->accept();return true;}return QLineEdit::event(event);}
    void keyPressEvent(QKeyEvent* event)override{
        if(event->key()==Qt::Key_Escape||event->key()==Qt::Key_Return||event->key()==Qt::Key_Enter){event->accept();finish(event->key()!=Qt::Key_Escape);}else QLineEdit::keyPressEvent(event);}
    // Qt reports editingFinished only for a changed text. The menu of the field keeps it open.
    void focusOutEvent(QFocusEvent* event)override{QLineEdit::focusOutEvent(event);if(event->reason()!=Qt::PopupFocusReason)finish(true);}
private:
    bool done_=false;
    void finish(bool take){if(done_)return;done_=true;hide();deleteLater();const auto name=text().trimmed();if(take&&!name.isEmpty()&&taken)taken(name);}
};
// One end of a row of tabs: moves it by one tab, dimmed while there is nothing further on this side.
class TabArrow final:public QAbstractButton {
public:
    TabArrow(QWidget* parent,EvenTabBar* bar,bool right):QAbstractButton(parent),bar_(bar),target_(bar->arrow(right)),right_(right){
        setObjectName(right?"sil.tabs.right":"sil.tabs.left");setFocusPolicy(Qt::NoFocus);setAutoRepeat(true);setAttribute(Qt::WA_Hover);setFixedWidth(ui_pixels(this,26));fit(static_cast<QWidget*>(bar)->sizeHint().height());
        connect(this,&QAbstractButton::clicked,target_,&QToolButton::click);target_->installEventFilter(this);bar->installEventFilter(this);follow();
    }
    QSize sizeHint()const override{return {width()-1,height()};}// Its inner edge is the edge of the first tab.
protected:
    bool eventFilter(QObject* object,QEvent* event)override{if(object==target_&&(event->type()==QEvent::EnabledChange||event->type()==QEvent::ShowToParent||event->type()==QEvent::HideToParent))follow();else if(object==bar_&&event->type()==QEvent::Resize)fit(bar_->height());return QAbstractButton::eventFilter(object,event);}
    void paintEvent(QPaintEvent*)override{
        QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);if(isEnabled()&&(underMouse()||isDown()))painter.fillRect(rect(),palette().color(QPalette::Button));
        painter.setPen(QPen(palette().color(QPalette::Mid),1));painter.drawRect(QRectF(rect()).adjusted(.5,1.5,-.5,1));// The line of the page closes it below.
        auto colour=palette().color(QPalette::WindowText);if(!isEnabled())colour.setAlphaF(.3f);const double s=height()/30.,x=width()/2.+(right_?2:-2)*s,y=height()/2.,back=(right_?-4:4)*s;
        painter.setPen(QPen(colour,1.6*s,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));painter.drawPolyline(QPolygonF({{x+back,y-5*s},{x,y},{x+back,y+5*s}}));
    }
private:
    EvenTabBar* bar_;QToolButton* target_;bool right_;
    void fit(int height){setFixedHeight(height);if(right_)parentWidget()->setFixedHeight(height);}
    void follow(){setEnabled(!target_->isHidden()&&target_->isEnabled());}
};
}
QColor sil_color(const char* use){std::string name=use;return name=="part"?QColor("#7db7ff"):name=="signal"?QColor("#f0c274"):name=="output"?QColor("#7fce9a"):QColor("#e05252");}
QWidget* sil_with_unit(QWidget* parent,QWidget* input,const QString& unit){
    auto* holder=new QWidget(parent);holder->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);auto* row=new QHBoxLayout(holder);row->setContentsMargins(0,0,0,0);row->setSpacing(6);
    input->setParent(holder);row->addWidget(input);row->addWidget(new QLabel(unit,holder));return holder;
}
QPushButton* sil_button(QWidget* parent,const QString& text,const QString& name,const std::function<void()>& clicked){
    auto* button=new QPushButton(text,parent);button->setObjectName(name);button->setAutoDefault(false);QObject::connect(button,&QPushButton::clicked,parent,[clicked](){clicked();});return button;
}

SilBoardView::SilBoardView(QWidget* parent):QWidget(parent){setMouseTracking(true);}
QRectF SilBoardView::body()const{return {10*scale_,(50+23*levels_[0])*scale_,width()-14*scale_,150*scale_};}
int SilBoardView::pinAt(const QPointF& at)const{// The column of a pin, from its role outside the board to its name.
    const auto board=body();for(int side:{0,1}){const double depth=side?board.bottom()-at.y():at.y()-board.top();if(depth<-20*scale_||depth>26*scale_)continue;const int index=int(std::floor((at.x()-40*scale_)/pitch_));if(index>=0&&index<pins_[side].size()&&choices_.contains(pins_[side][index].number))return pins_[side][index].number;}return -1;
}
void SilBoardView::hover(int number){if(hovered_==number)return;hovered_=number;if(number<0)unsetCursor();else setCursor(Qt::PointingHandCursor);update();}
void SilBoardView::setChoices(const QSet<int>& numbers){if(choices_==numbers)return;choices_=numbers;hover(numbers.contains(hovered_)?hovered_:-1);update();}
void SilBoardView::mouseMoveEvent(QMouseEvent* event){hover(pinAt(event->position()));QWidget::mouseMoveEvent(event);}
void SilBoardView::leaveEvent(QEvent* event){hover(-1);QWidget::leaveEvent(event);}
QFont SilBoardView::small()const{auto value=font();value.setPointSizeF(value.pointSizeF()*.76);return value;}
double SilBoardView::column(int index)const{return 40*scale_+pitch_*(index+.5);}
const SilPinUse* SilBoardView::use(const Pin& pin)const{auto found=pin.number<0?uses_.end():uses_.find(pin.number);return found==uses_.end()?nullptr:&found.value();}
void SilBoardView::setBoard(const Json& board,const QMap<int,SilPinUse>& uses){
    uses_=uses;for(int side:{0,1}){pins_[side].clear();for(const auto& pin:board.value(side?"left":"right",Json::array()))pins_[side].push_back({QString::fromStdString(pin.value("label",std::string{})),pin.value("number",Json()).is_number_integer()?pin.at("number").get<int>():-1});}
    arrange();
}
void SilBoardView::changeEvent(QEvent* event){QWidget::changeEvent(event);if(event->type()==QEvent::FontChange||event->type()==QEvent::StyleChange)arrange();}
void SilBoardView::arrange(){
    QFontMetricsF metrics(small());scale_=std::max(ui_pixels(this,100)/100.,metrics.height()/14.);pitch_=24*scale_;
    for(const auto& side:pins_)for(const auto& pin:side)pitch_=std::clamp(metrics.horizontalAdvance(pin.label)+3*scale_,pitch_,36*scale_);
    const int count=std::max(1,int(std::max(pins_[0].size(),pins_[1].size())));setFixedWidth(int(std::ceil(60*scale_+count*pitch_)));const double gap=4*scale_;
    for(int side:{0,1}){
        const auto& pins=pins_[side];auto& names=names_[side];names.clear();levels_[side]=1;
        // Neighbouring pins of one part share a name; one unused pin between them (a GND) does not split it.
        for(int i=0;i<pins.size();){
            auto* first=use(pins[i]);if(!first){++i;continue;}int last=i;for(int k=i+1;k<pins.size()&&k-last<=2;++k)if(auto* other=use(pins[k])){if(other->part!=first->part)break;last=k;}
            Name name;name.first=i;name.last=last;name.use=*first;name.centre=(column(i)+column(last))/2;name.width=metrics.horizontalAdvance(first->part)+14*scale_;name.left=std::clamp(name.centre-name.width/2,1.,std::max(1.,width()-1-name.width));names<<name;i=last+1;
        }
        // Names that would overlap become flags: each starts at its own pins and the ones nearer the open side stand higher.
        for(int i=0;i<names.size();){
            int k=i;auto more=[&](){while(k+1<names.size()&&names[k].left+names[k].width+gap>names[k+1].left)++k;};more();
            if(k>i){
                const double stem=8*scale_;bool mirror=false;
                for(int end=-1;end!=k;){// A flag may reach the next name, which then joins them.
                    end=k;mirror=names[k].centre-stem+names[k].width>width()-1;if(!mirror){names[k].left=names[k].centre-stem;more();}}
                for(int z=i;z<=k;++z)names[z].left=mirror?names[z].centre+stem-names[z].width:names[z].centre-stem;
                if(mirror){for(int z=i;z<=k;++z)for(int j=0;j<z;++j)if(names[j].left+names[j].width+gap>names[z].left)names[z].level=std::max(names[z].level,names[j].level+1);}
                else for(int z=k;z>=i;--z)for(int j=z+1;j<=k;++j)if(names[z].left+names[z].width+gap>names[j].left)names[z].level=std::max(names[z].level,names[j].level+1);
            }
            i=k+1;
        }
        for(const auto& name:names)levels_[side]=std::max(levels_[side],name.level);
    }
    setFixedHeight(int(std::ceil((252+23*(levels_[0]+levels_[1]))*scale_)));update();
}
void SilBoardView::paintEvent(QPaintEvent*){
    QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);const double s=scale_;
    const auto board=body();painter.setPen(QPen(palette().color(QPalette::PlaceholderText),1));painter.setBrush(board_fill);painter.drawRoundedRect(board,8*s,8*s);
    painter.setPen(Qt::NoPen);painter.setBrush(board_metal);painter.drawRect(QRectF(2*s,board.center().y()-20*s,30*s,40*s));painter.setBrush(board_chip);painter.drawRect(QRectF(board.center().x()-17*s,board.center().y()-17*s,34*s,34*s));painter.setFont(small());QFontMetricsF metrics(small());
    for(int side:{0,1}){
        const auto& pins=pins_[side];auto away=[&](double distance){return side?board.bottom()+distance*s:board.top()-distance*s;};
        for(int i=0;i<pins.size();++i){
            double x=column(i),y=away(-8);auto* used=use(pins[i]);painter.setPen(Qt::NoPen);painter.setBrush(used?used->color:board_pin);painter.drawEllipse(QPointF(x,y),4.5*s,4.5*s);
            if(pins[i].number>=0&&choices_.contains(pins[i].number)){const bool hovered=pins[i].number==hovered_;painter.setPen(QPen(board_text,(hovered?2.4:1.2)*s));painter.setBrush(Qt::NoBrush);painter.drawEllipse(QPointF(x,y),(hovered?7:6.2)*s,(hovered?7:6.2)*s);}
            painter.setPen(board_text);painter.drawText(QRectF(x-pitch_/2,side?y-21*s:y+6*s,pitch_,15*s),Qt::AlignCenter,metrics.elidedText(pins[i].label,Qt::ElideRight,pitch_));
        }
        for(const auto& name:names_[side]){
            const double distance=26+23*name.level;
            for(int i=name.first;i<=name.last;++i){auto* used=use(pins[i]);if(!used)continue;painter.setPen(QPen(used->color,1));if(used->role.isEmpty())painter.drawLine(QPointF(column(i),away(0)),QPointF(column(i),away(distance)));else{painter.setPen(palette().color(QPalette::WindowText));painter.drawText(QRectF(column(i)-20*s,side?away(3):away(17),40*s,14*s),Qt::AlignCenter,used->role);}}
            painter.setPen(QPen(name.use.color,1));if(!name.use.role.isEmpty()){painter.drawLine(QPointF(column(name.first)-9*s,away(20)),QPointF(column(name.last)+9*s,away(20)));painter.drawLine(QPointF(name.centre,away(20)),QPointF(name.centre,away(distance)));}
            QRectF frame(name.left,side?away(distance):away(distance+19),name.width,19*s);painter.setBrush(palette().color(QPalette::Window));painter.drawRoundedRect(frame,4*s,4*s);painter.setPen(palette().color(QPalette::WindowText));painter.drawText(frame,Qt::AlignCenter,name.use.part);
        }
    }
}
SilBoardPicture::SilBoardPicture(QWidget* parent):QWidget(parent){setFixedWidth(ui_pixels(this,180));}
void SilBoardPicture::setPins(const QStringList& left,const QStringList& right){pins_[0]=left;pins_[1]=right;update();}
void SilBoardPicture::paintEvent(QPaintEvent*){
    QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);const double s=ui_pixels(this,100)/100.;QRectF board(6*s,14*s,width()-12*s,height()-20*s);
    painter.setPen(QPen(palette().color(QPalette::PlaceholderText),1));painter.setBrush(board_fill);painter.drawRoundedRect(board,8*s,8*s);painter.setPen(Qt::NoPen);painter.setBrush(board_metal);painter.drawRect(QRectF(board.center().x()-19*s,6*s,38*s,22*s));painter.setBrush(board_chip);painter.drawRect(QRectF(board.center().x()-14*s,board.center().y()-14*s,28*s,28*s));
    QFontMetricsF metrics(font());for(int side:{0,1})for(int i=0;i<pins_[side].size();++i){
        double x=side?board.right()-11*s:board.left()+11*s,y=position?position(side,i):0,room=board.width()/2-34*s;painter.setPen(Qt::NoPen);painter.setBrush(board_pin);painter.drawEllipse(QPointF(x,y),5*s,5*s);
        painter.setPen(board_text);painter.drawText(QRectF(side?x-10*s-room:x+10*s,y-metrics.height()/2,room,metrics.height()),(side?Qt::AlignRight:Qt::AlignLeft)|Qt::AlignVCenter,metrics.elidedText(pins_[side][i],Qt::ElideRight,room));
    }
}
void SilCard::setBad(bool bad,const QString& tip){setToolTip(tip);if(bad_==bad)return;bad_=bad;update();}
void SilCard::paintEvent(QPaintEvent*){QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);painter.setPen(QPen(bad_?sil_color("bad"):palette().color(QPalette::Mid),bad_?2:1));painter.setBrush(Qt::NoBrush);painter.drawRoundedRect(QRectF(rect()).adjusted(1,1,-1,-1),4,4);}

SilViews::SilViews(QWidget* parent):QTabWidget(parent){setTabBar(new EvenTabBar(0));}
SilTabs::SilTabs(QWidget* parent,const Json& catalog,int width,bool toggles,const char* add_key):QTabWidget(parent),catalog_(catalog),toggles_(toggles){
    auto* bar=new EvenTabBar(width);setTabBar(bar);setMovable(true);setUsesScrollButtons(true);setCornerWidget(new TabArrow(this,bar,false),Qt::TopLeftCorner);
    auto* corner=new QWidget(this);auto* ends=new QHBoxLayout(corner);ends->setContentsMargins(0,0,0,0);ends->setSpacing(0);ends->addWidget(new TabArrow(corner,bar,true));auto* row=buttons_=new QHBoxLayout;row->setContentsMargins(6,0,0,3);row->setSpacing(6);ends->addLayout(row);auto* add=sil_button(corner,translated(catalog_,add_key),"sil.new",[this](){if(created)created();});add->setFixedWidth(ui_pixels(this,UiMetrics::button_width));row->addWidget(add);setCornerWidget(corner);
    connect(this,&QTabWidget::currentChanged,this,[this](int){if(!loading_&&selected)selected(current());});
    connect(this,&QTabWidget::tabBarDoubleClicked,this,[this](int index){rename(index);});
    tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);connect(tabBar(),&QWidget::customContextMenuRequested,this,[this](const QPoint& at){if(const int tab=tabBar()->tabAt(at);tab>=0)menu(widget(tab)->property("item").toString())->popup(tabBar()->mapToGlobal(at));});
    connect(tabBar(),&QTabBar::tabMoved,this,[this](int,int){if(loading_||!moved)return;QStringList ids;for(int i=0;i<count();++i)ids<<widget(i)->property("item").toString();moved(ids);});
}
void SilTabs::addButton(const QString& text,const QString& name,const std::function<void()>& clicked){buttons_->insertWidget(0,sil_button(cornerWidget(),text,name,clicked));}
// Also beside the tabs, up to the buttons.
void SilTabs::wheelEvent(QWheelEvent* event){if(event->position().y()<tabBar()->height())static_cast<EvenTabBar*>(tabBar())->turn(event);else QTabWidget::wheelEvent(event);}
int SilTabs::index(const QString& id)const{for(int i=0;i<count();++i)if(widget(i)->property("item").toString()==id)return i;return -1;}
QString SilTabs::current()const{auto* pane=currentWidget();return pane?pane->property("item").toString():QString{};}
void SilTabs::select(const QString& id){int at=index(id);if(at>=0)setCurrentIndex(at);}
void SilTabs::setItems(const QList<Item>& items){
    bool same=items.size()==count();for(int i=0;same&&i<items.size();++i)same=widget(i)->property("item").toString()==items[i].id;
    if(!same){
        WidgetUpdateGuard updates(this);loading_=true;auto shown=current();int position=currentIndex();while(count())removeTab(0);QStringList ids;
        for(const auto& item:items){
            ids<<item.id;auto*& pane=panes_[item.id];if(!pane){pane=new QWidget(this);pane->setProperty("item",item.id);auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(0,0,0,0);}
            int at=addTab(pane,item.name);auto* more=more_button(this,catalog_);more->setObjectName("sil.tab.more");connect(more,&QToolButton::clicked,this,[this,id=item.id,more](){popup_below(menu(id),more);});tabBar()->setTabButton(at,QTabBar::RightSide,more);
            if(toggles_){auto* toggle=new Toggle(this,true);toggle->setObjectName("sil.tab.toggle");toggle->setAccessibleName(item.name);connect(toggle,&QToolButton::toggled,this,[this,id=item.id](bool on){if(toggled)toggled(id,on);});tabBar()->setTabButton(at,QTabBar::LeftSide,toggle);}
        }
        for(auto it=panes_.begin();it!=panes_.end();)if(!ids.contains(it.key())){it.value()->deleteLater();it=panes_.erase(it);}else ++it;
        int target=index(shown);setCurrentIndex(target>=0?target:std::min(std::max(position,0),count()-1));loading_=false;if(selected&&current()!=shown)selected(current());
    }
    for(int i=0;i<items.size();++i){if(tabText(i)!=items[i].name)setTabText(i,items[i].name);tabBar()->setTabToolTip(i,items[i].error.isEmpty()?items[i].name:items[i].name+"\n"+items[i].error);tabBar()->setTabTextColor(i,items[i].error.isEmpty()?QColor():sil_color("bad"));if(auto* toggle=qobject_cast<QToolButton*>(tabBar()->tabButton(i,QTabBar::LeftSide))){QSignalBlocker block(toggle);toggle->setChecked(items[i].on);}}
}
QMenu* SilTabs::menu(const QString& id){
    auto* menu=popup_menu(this);menu_action(menu,translated(catalog_,"#LOC_Button_Rename"),this,[this,id](){rename(index(id));});if(copied)menu_action(menu,translated(catalog_,"#LOC_Button_Duplicate"),this,[this,id](){copied(id);});
    menu_action(menu,translated(catalog_,"#LOC_Button_Delete"),this,[this,id](){if(removed)removed(id);});return menu;
}
void SilTabs::rename(int index){
    if(index<0||!renamed||tabBar()->findChild<QLineEdit*>("sil.tab.name"))return;setCurrentIndex(index);const auto id=widget(index)->property("item").toString(),previous=tabText(index);
    auto* name=new TabName(previous,tabBar(),index);name->taken=[this,id,previous](const QString& text){if(text!=previous&&this->index(id)>=0)renamed(id,text);};// The tab may be gone by now.
}
void SilCheckMenu::mouseReleaseEvent(QMouseEvent* event){if(auto* action=actionAt(event->position().toPoint());action&&action->isCheckable()){action->trigger();return;}QMenu::mouseReleaseEvent(event);}
QToolButton* sil_delete_button(QWidget* parent,const Json& catalog,const std::function<void()>& remove){
    auto* more=more_button(parent,catalog);QObject::connect(more,&QToolButton::clicked,parent,[parent,more,remove,label=translated(catalog,"#LOC_Button_Delete")](){auto* menu=popup_menu(parent);menu_action(menu,label,parent,remove);popup_below(menu,more);});return more;
}
Json* sil_item(Json& items,const QString& id){for(auto& value:items)if(value.at("id")==id.toStdString())return &value;return nullptr;}
void sil_erase(Json& items,const QString& id){for(size_t i=0;i<items.size();++i)if(items[i].at("id")==id.toStdString()){items.erase(items.begin()+i);return;}}
void sil_reorder(Json& items,const QStringList& ids){// Items that are not named keep their places.
    Json ordered=items;int next=0;for(size_t i=0;i<items.size();++i)if(ids.contains(QString::fromStdString(items[i].at("id"))))ordered[i]=*sil_item(items,ids[next++]);items=std::move(ordered);}
std::string sil_new_id(){return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();}
QString sil_new_name(const Json& items,const QString& base){auto taken=[&](const QString& name){for(const auto& item:items)if(QString::fromStdString(item.value("name",std::string{}))==name)return true;return false;};return taken(base)?numbered_copy_name(base,taken):base;}
FlowLayout::~FlowLayout(){for(auto& each:items_)delete each.item;}
void FlowLayout::addItem(QLayoutItem* item){items_.push_back({item,std::exchange(gap_,false)});}
QLayoutItem* FlowLayout::itemAt(int i)const{return i>=0&&i<count()?items_[size_t(i)].item:nullptr;}
QLayoutItem* FlowLayout::takeAt(int i){if(i<0||i>=count())return nullptr;auto* item=items_[size_t(i)].item;items_.erase(items_.begin()+i);return item;}
std::vector<FlowLayout::Group> FlowLayout::groups()const{
    std::vector<Group> result;bool open=false;
    for(size_t i=0;i<items_.size();++i){
        const auto size=items_[i].item->sizeHint();if(open){auto& group=result.back();group.last=i;group.width+=spacing()+size.width();group.height=std::max(group.height,size.height());}else result.push_back({i,i,size.width(),size.height(),spacing()*(items_[i].gap?2:1)});
        open=qobject_cast<QLabel*>(items_[i].item->widget());}
    return result;
}
int FlowLayout::place(const QRect& area,bool move)const{
    const auto all=groups();int y=area.y();
    for(size_t first=0;first<all.size();){
        size_t end=first+1;int width=all[first].width,height=all[first].height;while(end<all.size()&&width+all[end].before+all[end].width<=area.width()){width+=all[end].before+all[end].width;height=std::max(height,all[end].height);++end;}
        if(move){int x=area.x();for(size_t i=first;i<end;++i){if(i>first)x+=all[i].before;for(size_t k=all[i].first;k<=all[i].last;++k){auto* item=items_[k].item;const auto size=item->sizeHint();item->setGeometry({QPoint(x,y+(height-size.height())/2),size});x+=size.width()+(k<all[i].last?spacing():0);}}}
        y+=height;first=end;if(first<all.size())y+=spacing()/2;}
    return y-area.y();
}
int FlowLayout::heightForWidth(int width)const{return place({0,0,width,0},false);}
QSize FlowLayout::sizeHint()const{QSize size;for(const auto& group:groups())size=QSize(size.width()+(size.width()?group.before:0)+group.width,std::max(size.height(),group.height));return size;}
QSize FlowLayout::minimumSize()const{QSize size;for(const auto& group:groups())size=size.expandedTo({group.width,group.height});return size;}
void FlowLayout::setGeometry(const QRect& area){QLayout::setGeometry(area);place(area,true);}
}
