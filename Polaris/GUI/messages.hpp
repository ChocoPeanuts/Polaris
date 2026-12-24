#pragma once
#include "Simulation/environment.hpp"
#include <QString>
namespace polaris::desktop {
// What a failure says on the screen: the text of a #LOC_ key, the text for a failure the inputs or files can cause, or, for any other,
// that an internal error occurred. The original text goes to the log.
const Json& interface_catalog();// The dictionary of the language in use, where no window is at hand.
QString error_text(const Json& catalog,const QString& error);
inline QString error_text(const Json& catalog,const std::string& error){return error_text(catalog,QString::fromStdString(error));}
inline QString error_text(const Json& catalog,const char* error){return error_text(catalog,QString::fromUtf8(error));}
QString result_error(const Json& catalog,const Json& result);// The error of a run or a design.
}
