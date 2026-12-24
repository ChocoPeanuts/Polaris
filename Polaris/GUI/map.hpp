#pragma once
#include <QCache>
#include <QImage>
#include <QString>
namespace polaris::desktop {
// The map images of this run, by their address.
QCache<QString,QImage>& map_images();
}
