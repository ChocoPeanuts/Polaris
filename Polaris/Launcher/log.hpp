#pragma once
// The log of the application, written by Polaris.exe and then by polaris.dll: user\polaris_log.txt.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
namespace polaris::package {
// The file of this start, handed to the DLL and to a restarted program: they add to it.
constexpr const wchar_t* log_variable=L"POLARIS_LOG";
inline std::filesystem::path given_log(){std::wstring text(32768,L'\0');const auto size=GetEnvironmentVariableW(log_variable,text.data(),DWORD(text.size()));text.resize(size<text.size()?size:0);return text;}
// A start replaces the log of the one before. A file in use belongs to a Polaris still open: another name is taken.
inline std::filesystem::path open_log(std::ofstream& stream,const std::filesystem::path& folder,const std::filesystem::path& given={}){
    std::error_code error;std::filesystem::create_directories(folder,error);
    if(!given.empty())for(int i=0;i<20;++i){stream.clear();stream.open(given,std::ios::binary|std::ios::app,_SH_DENYWR);if(stream)return given;Sleep(50);}
    for(int i=1;i<10;++i){const auto path=folder/(i==1?L"polaris_log.txt":L"polaris_log_"+std::to_wstring(i)+L".txt");stream.clear();stream.open(path,std::ios::binary|std::ios::trunc,_SH_DENYWR);if(stream)return path;}
    return {};
}
inline void log_line(std::ofstream& stream,const std::string& stage,const std::string& text){
    if(!stream.is_open())return;SYSTEMTIME t{};GetLocalTime(&t);char stamp[40];std::snprintf(stamp,sizeof(stamp),"%04d-%02d-%02d %02d:%02d:%02d.%03d",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    std::string line=text;for(auto& c:line)if(c=='\n'||c=='\r')c=' ';stream<<stamp<<" | "<<stage<<" | "<<line<<'\n';stream.flush();
}
}
