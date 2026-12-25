#pragma once
#include "Simulation/landing_area.hpp"
#include <QCache>
#include <QImage>
#include <QString>
#include <QWidget>
#include <functional>
#include <set>
class QNetworkAccessManager;
namespace polaris::desktop {
// The map images of this run, by their address.
QCache<QString,QImage>& map_images();
QString map_folder();// The map images kept on disk.
// A map with a pin. Dragging moves the map, the wheel and the buttons zoom.
class CoordinateMap:public QWidget {
public:
    CoordinateMap(QWidget* parent,double latitude,double longitude);
    std::function<void(double,double)> selected;// A clicked point.
    std::function<void(int,double,double)> moved;// A corner (or the centre) of the current zone was dragged to a point.
    void setPosition(double latitude,double longitude,bool center);
    void setPinFixed(bool fixed){pin_fixed_=fixed;}// A click does not move the pin.
    void setZones(const std::vector<app::LandingZone>&,int current);// Their outlines, dashed and empty for a zone that is off; the current one with its corners.
    void fit();// Shows the pin and every zone.
    void reveal();// Moves to the current zone when no part of it is in view.
    std::array<double,2> centre()const;// Latitude, longitude.
    void zoom(int amount);
protected:
    void paintEvent(QPaintEvent*)override;void resizeEvent(QResizeEvent*)override;
    void mousePressEvent(QMouseEvent*)override;void mouseMoveEvent(QMouseEvent*)override;void mouseReleaseEvent(QMouseEvent*)override;void wheelEvent(QWheelEvent*)override;
private:
    const QImage* load(const QString& key);static void keep(const QString& key,const QByteArray& bytes);
    QNetworkAccessManager* network_;QCache<QString,QImage>& images_;std::set<QString> pending_,failed_,old_;int zoom_=14;QPointF center_,marker_,pressed_,pressCenter_;bool dragged_=false,pin_fixed_=false,fit_=false;
    std::vector<app::LandingZone> zones_;int current_=-1,handle_=-1;
    QPointF project(double lat,double lon)const;QPointF unproject(QPointF point)const;
    QPointF place(double lat,double lon)const;// In this widget, on the copy of the world nearest to the middle.
    std::vector<std::array<double,2>> handles()const;int handleAt(const QPointF&)const;
};
}
