#pragma once
#include "Output/writer.hpp"
namespace polaris::desktop {
QString export_design(const Json& result,bool barrowman,const QString& root,const QString& name,bool debug=false);
QImage design_picture(const Json& result,bool barrowman,bool detail,QSize target={});
QSize design_picture_size(bool barrowman,bool detail);
}
