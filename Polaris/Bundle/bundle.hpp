#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <compressapi.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <type_traits>
#include <vector>

namespace polaris::bundle {
using Bytes=std::vector<unsigned char>;
using Digest=std::array<unsigned char,32>;
constexpr uint64_t limit=512ull*1024*1024;
struct View{const unsigned char* data;size_t size;};
inline void fail(const char* message){throw std::system_error(GetLastError(),std::system_category(),message);}
struct Handle{
    HANDLE value;
    explicit Handle(HANDLE h):value(h){}
    ~Handle(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;
};
inline std::wstring wide(const std::string& text){
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0);
    if(!n&&!text.empty())throw std::runtime_error("Invalid UTF-8 in bundle");
    std::wstring result(n,L'\0');if(n)MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),result.data(),n);return result;
}
class Hash{
    BCRYPT_HASH_HANDLE hash_=nullptr;
    static BCRYPT_ALG_HANDLE algorithm(){
        struct Provider{BCRYPT_ALG_HANDLE value=nullptr;Provider(){if(BCryptOpenAlgorithmProvider(&value,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)throw std::runtime_error("SHA-256 provider unavailable");}~Provider(){BCryptCloseAlgorithmProvider(value,0);}};
        static Provider provider;return provider.value;
    }
public:
    Hash(){if(BCryptCreateHash(algorithm(),&hash_,nullptr,0,nullptr,0,0)<0)throw std::runtime_error("Cannot create SHA-256");}
    ~Hash(){if(hash_)BCryptDestroyHash(hash_);}
    void add(View bytes){if(!bytes.size)return;if(bytes.size>limit||BCryptHashData(hash_,const_cast<PUCHAR>(bytes.data),ULONG(bytes.size),0)<0)throw std::runtime_error("Cannot hash bundle");}
    Digest finish(){Digest result{};if(BCryptFinishHash(hash_,result.data(),ULONG(result.size()),0)<0)throw std::runtime_error("Cannot finish SHA-256");return result;}
};
inline Digest digest(View bytes){Hash hash;hash.add(bytes);return hash.finish();}
inline std::wstring hex(const Digest& hash){constexpr wchar_t digits[]=L"0123456789abcdef";std::wstring result;for(auto b:hash){result+=digits[b>>4];result+=digits[b&15];}return result;}
inline void read_bytes(HANDLE file,unsigned char* data,size_t size){
    size_t at=0;while(at<size){DWORD got=0,n=DWORD(std::min<size_t>(size-at,1024*1024));if(!ReadFile(file,data+at,n,&got,nullptr)||!got)fail("Cannot read bundle bytes");at+=got;}
}
inline HANDLE open_read(const std::filesystem::path& path,const char* error){
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);if(file==INVALID_HANDLE_VALUE)fail(error);return file;
}
inline Bytes read(const std::filesystem::path& path){
    Handle file(open_read(path,"Cannot read bundle file"));
    LARGE_INTEGER size{};if(!GetFileSizeEx(file.value,&size)||size.QuadPart<0||uint64_t(size.QuadPart)>limit)throw std::runtime_error("Invalid bundle file size");
    Bytes result(size_t(size.QuadPart));read_bytes(file.value,result.data(),result.size());return result;
}
inline void read_into(const std::filesystem::path& path,unsigned char* data,size_t expected){
    Handle file(open_read(path,"Cannot read bundle file"));
    LARGE_INTEGER size{};if(!GetFileSizeEx(file.value,&size)||size.QuadPart<0||uint64_t(size.QuadPart)!=expected||expected>limit)throw std::runtime_error("Package file size changed during bundling");
    read_bytes(file.value,data,expected);
}
inline Digest file_digest(const std::filesystem::path& path){
    Handle file(open_read(path,"Cannot verify runtime file"));
    Hash hash;Bytes buffer(1024*1024);for(;;){DWORD got=0;if(!ReadFile(file.value,buffer.data(),DWORD(buffer.size()),&got,nullptr))fail("Cannot verify runtime bytes");if(!got)break;hash.add({buffer.data(),got});}return hash.finish();
}
inline void write(const std::filesystem::path& path,View bytes){
    Handle file(CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));if(file.value==INVALID_HANDLE_VALUE)fail("Cannot write runtime file");
    size_t at=0;while(at<bytes.size){DWORD n=DWORD(std::min<size_t>(bytes.size-at,1024*1024)),done=0;if(!WriteFile(file.value,bytes.data+at,n,&done,nullptr)||!done)fail("Cannot write runtime bytes");at+=done;}
}
template<class T>void append(Bytes& bytes,T value){static_assert(std::is_trivially_copyable_v<T>);auto* begin=reinterpret_cast<const unsigned char*>(&value);bytes.insert(bytes.end(),begin,begin+sizeof(T));}
inline void append(Bytes& bytes,View value){if(value.size)bytes.insert(bytes.end(),value.data,value.data+value.size);}
struct Reader{
    View bytes;size_t at=0;
    View take(size_t n){if(n>bytes.size-at)throw std::runtime_error("Truncated bundle manifest");View result{bytes.data+at,n};at+=n;return result;}
    template<class T>T get(){auto source=take(sizeof(T));T result;std::memcpy(&result,source.data,sizeof(T));return result;}
};
inline std::filesystem::path relative_path(const std::string& name){
    if(name.empty()||name.size()>1024||name.find_first_of("\\:\0",0,3)!=std::string::npos||name.front()=='/'||name.back()=='/'||name.find("//")!=std::string::npos)throw std::runtime_error("Invalid bundle path");
    for(unsigned char c:name)if(c<32)throw std::runtime_error("Invalid bundle path character");
    std::filesystem::path path(wide(name));for(const auto& part:path){auto s=part.wstring();if(s.empty()||s==L"."||s==L".."||s.back()==L'.'||s.back()==L' '||s.find_first_of(L"<>\"|?*\r\n")!=std::wstring::npos)throw std::runtime_error("Invalid bundle path component");auto base=s.substr(0,s.find(L'.'));for(const wchar_t* reserved:{L"CON",L"PRN",L"AUX",L"NUL",L"COM1",L"COM2",L"COM3",L"COM4",L"COM5",L"COM6",L"COM7",L"COM8",L"COM9",L"LPT1",L"LPT2",L"LPT3",L"LPT4",L"LPT5",L"LPT6",L"LPT7",L"LPT8",L"LPT9"})if(CompareStringOrdinal(base.c_str(),int(base.size()),reserved,-1,TRUE)==CSTR_EQUAL)throw std::runtime_error("Reserved bundle path");}
    return path.make_preferred();
}
struct File{std::filesystem::path path;uint64_t offset=0,size=0;Digest hash{};};
struct Manifest{uint64_t size=0;Digest hash{};std::vector<File> files;};
inline Manifest parse(View bytes){
    Reader reader{bytes};auto magic=reader.take(8);if(std::memcmp(magic.data,"PLRSB001",8))throw std::runtime_error("Unknown bundle format");
    auto count=reader.get<uint32_t>();Manifest result;result.size=reader.get<uint64_t>();auto hash=reader.take(32);std::memcpy(result.hash.data(),hash.data,32);if(!count||count>4096||result.size>limit)throw std::runtime_error("Invalid bundle limits");
    struct Less{bool operator()(const std::wstring& a,const std::wstring& b)const{return CompareStringOrdinal(a.c_str(),int(a.size()),b.c_str(),int(b.size()),TRUE)==CSTR_LESS_THAN;}};std::set<std::wstring,Less> names;uint64_t offset=0;
    for(uint32_t i=0;i<count;++i){auto n=reader.get<uint32_t>();if(n>1024)throw std::runtime_error("Invalid bundle name length");File file;file.size=reader.get<uint64_t>();file.offset=offset;auto h=reader.take(32);std::memcpy(file.hash.data(),h.data,32);auto name=reader.take(n);file.path=relative_path(std::string(reinterpret_cast<const char*>(name.data),n));if(file.size>result.size-offset||!names.insert(file.path.wstring()).second)throw std::runtime_error("Invalid bundle member");offset+=file.size;result.files.push_back(std::move(file));}
    if(reader.at!=bytes.size||offset!=result.size)throw std::runtime_error("Bundle manifest size mismatch");return result;
}
inline Bytes compress(View bytes){
    COMPRESSOR_HANDLE handle=nullptr;if(!CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&handle))fail("Cannot create bundle compressor");
    struct Close{COMPRESSOR_HANDLE h;~Close(){CloseCompressor(h);}} close{handle};SIZE_T size=0;
    if(Compress(handle,bytes.data,bytes.size,nullptr,0,&size)||GetLastError()!=ERROR_INSUFFICIENT_BUFFER||size>limit)throw std::runtime_error("Cannot size compressed bundle");
    Bytes result(size);if(!Compress(handle,bytes.data,bytes.size,result.data(),result.size(),&size))fail("Cannot compress bundle");result.resize(size);return result;
}
inline Bytes decompress(View bytes,const Manifest& manifest){
    DECOMPRESSOR_HANDLE handle=nullptr;if(!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&handle))fail("Cannot create runtime decompressor");
    struct Close{DECOMPRESSOR_HANDLE h;~Close(){CloseDecompressor(h);}} close{handle};Bytes result(size_t(manifest.size));SIZE_T size=0;
    if(!Decompress(handle,bytes.data,bytes.size,result.data(),result.size(),&size)||size!=result.size()||digest({result.data(),result.size()})!=manifest.hash)throw std::runtime_error("Embedded runtime integrity failure");return result;
}
}
