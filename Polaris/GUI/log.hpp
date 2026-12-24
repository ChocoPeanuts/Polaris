#pragma once
#include <QString>
namespace polaris::desktop {
// The diagnostic log of the developer version: dev/debug_log.txt.
bool set_application_debug(bool enabled);
void application_debug(const QString& stage,const QString& message={});
}
