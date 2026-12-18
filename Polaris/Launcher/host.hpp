#pragma once
// What Polaris.exe hands to the polaris.dll of a version. Raise host_interface when this changes:
// Polaris.exe opens only a version of the same interface.
extern "C" {
struct PolarisHost{
    int size;// sizeof(PolarisHost)
    const wchar_t* home;// The Polaris folder
    const wchar_t* launcher;// Polaris.exe of the Polaris folder, used to restart
    const wchar_t* version;// The folder of this version
    void* context;
    void(*ready)(void* context);// The window has opened
};
typedef int(*PolarisInterface)();
typedef int(*PolarisRun)(const PolarisHost* host);
}
namespace polaris::package {constexpr int host_interface=1;}
