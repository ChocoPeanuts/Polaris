// The program of a build (Visual Studio F5, launch_polaris.ps1): opens polaris.dll beside it without Polaris.exe.
#include "Launcher/host.hpp"
#include <windows.h>
extern "C" __declspec(dllimport) int polaris_run(const PolarisHost* host);
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){return polaris_run(nullptr);}
