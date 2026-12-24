#pragma once
#include <QString>
namespace polaris::desktop {
// The log of the application: user/polaris_log.txt, replaced at each start; a restart from within the application adds to it.
// No input values are written.
void open_application_log();
void close_application_log();
void application_log(const QString& stage,const QString& message={});
}
