#include "Output/io.hpp"
// The only source that knows the version: a package of another version rebuilds this file alone.
namespace polaris::app {
const char* const application_version="v" POLARIS_VERSION;
const char* const development_resources=POLARIS_RESOURCE_DIR;
const char* const development_cmake=POLARIS_CMAKE_COMMAND;
bool developer_version(){static const bool value=[]{std::string text=application_version;return text.substr(text.find('.')+1,2)!="0.";}();return value;}
std::string version_label(){return std::string(application_version)+(developer_version()?" (Developer)":"");}
}
