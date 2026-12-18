#pragma once
// Reads the files of a ZIP (stored or deflated, with ZIP64 sizes). No Qt: Polaris.exe uses it before a version exists.
#include <zlib.h>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
namespace polaris::package {
class Zip{
    struct Entry{uint64_t offset=0,packed=0,size=0;uint32_t crc=0;uint16_t method=0;};
    std::ifstream stream_;std::map<std::string,Entry> entries_;uint64_t length_=0;
    static uint64_t le(const unsigned char* p,int n){uint64_t v=0;for(int i=n-1;i>=0;--i)v=(v<<8)|p[i];return v;}
    std::vector<unsigned char> bytes(uint64_t at,uint64_t n){
        if(at>length_||n>length_-at)throw std::runtime_error("#LOC_Update_Error_Package");std::vector<unsigned char> b(static_cast<size_t>(n));stream_.seekg(std::streamoff(at));
        if(n&&!stream_.read(reinterpret_cast<char*>(b.data()),std::streamsize(n)))throw std::runtime_error("#LOC_Update_Error_Package");return b;
    }
public:
    explicit Zip(const std::filesystem::path& path):stream_(path,std::ios::binary){
        auto invalid=[]{return std::runtime_error("#LOC_Update_Error_Package");};if(!stream_)throw invalid();stream_.seekg(0,std::ios::end);length_=uint64_t(stream_.tellg());if(length_<22)throw invalid();
        // The end record is within the last 64 KiB (its comment is at most 65535 bytes).
        const uint64_t tail=std::min<uint64_t>(length_,22+65535);auto end=bytes(length_-tail,tail);size_t at=std::string::npos;
        for(size_t i=end.size()-22+1;i-->0;)if(le(&end[i],4)==0x06054b50){at=i;break;}if(at==std::string::npos)throw invalid();
        uint64_t count=le(&end[at+10],2),size=le(&end[at+12],4),offset=le(&end[at+16],4);
        if((count==0xffff||size==0xffffffff||offset==0xffffffff)&&at>=20&&le(&end[at-20],4)==0x07064b50){
            auto locator=le(&end[at-20+8],8);auto record=bytes(locator,56);if(le(&record[0],4)!=0x06064b50)throw invalid();count=le(&record[32],8);size=le(&record[40],8);offset=le(&record[48],8);}
        if(count>65536||size>64ull*1024*1024)throw invalid();auto directory=bytes(offset,size);size_t p=0;
        for(uint64_t i=0;i<count;++i){
            if(p+46>directory.size()||le(&directory[p],4)!=0x02014b50)throw invalid();const auto* h=&directory[p];
            Entry entry;entry.method=uint16_t(le(h+10,2));entry.crc=uint32_t(le(h+16,4));entry.packed=le(h+20,4);entry.size=le(h+24,4);entry.offset=le(h+42,4);
            const size_t name=size_t(le(h+28,2)),extra=size_t(le(h+30,2)),comment=size_t(le(h+32,2));if(p+46+name+extra+comment>directory.size())throw invalid();
            std::string filename(reinterpret_cast<const char*>(h+46),name);
            for(size_t e=0;e+4<=extra;){const auto* x=h+46+name+e;const size_t id=size_t(le(x,2)),n=size_t(le(x+2,2));if(e+4+n>extra)break;
                if(id==1){size_t q=4;auto take=[&](uint64_t& v){if(v==0xffffffff&&q+8<=4+n){v=le(x+q,8);q+=8;}};take(entry.size);take(entry.packed);take(entry.offset);}e+=4+n;}
            p+=46+name+extra+comment;if(!filename.empty()&&filename.back()!='/')entries_[filename]=entry;
        }
    }
    std::vector<std::string> names()const{std::vector<std::string> result;for(const auto& item:entries_)result.push_back(item.first);return result;}
    bool contains(const std::string& name)const{return entries_.count(name)>0;}
    std::vector<unsigned char> read(const std::string& name,uint64_t limit){
        auto found=entries_.find(name);if(found==entries_.end())throw std::runtime_error("#LOC_Update_Error_Damaged");const auto& entry=found->second;
        if(entry.size>limit||(entry.method!=0&&entry.method!=8))throw std::runtime_error("#LOC_Update_Error_Damaged");
        auto header=bytes(entry.offset,30);if(le(&header[0],4)!=0x04034b50)throw std::runtime_error("#LOC_Update_Error_Damaged");
        auto packed=bytes(entry.offset+30+le(&header[26],2)+le(&header[28],2),entry.packed);std::vector<unsigned char> out;
        if(entry.method==0)out=std::move(packed);
        else{out.resize(size_t(entry.size));z_stream z{};if(inflateInit2(&z,-MAX_WBITS)!=Z_OK)throw std::runtime_error("#LOC_Update_Error_Damaged");
            uint64_t in=0,done=0;int status=Z_OK;
            while(status==Z_OK){const uInt step=1u<<30;z.next_in=packed.data()+in;z.avail_in=uInt(std::min<uint64_t>(packed.size()-in,step));z.next_out=out.data()+done;z.avail_out=uInt(std::min<uint64_t>(out.size()-done,step));
                const auto before_in=z.avail_in,before_out=z.avail_out;status=inflate(&z,Z_NO_FLUSH);in+=before_in-z.avail_in;done+=before_out-z.avail_out;if(status==Z_BUF_ERROR&&before_in==z.avail_in&&before_out==z.avail_out)break;if(status==Z_BUF_ERROR)status=Z_OK;}
            inflateEnd(&z);if(status!=Z_STREAM_END||done!=out.size())throw std::runtime_error("#LOC_Update_Error_Damaged");}
        uLong crc=crc32(0L,Z_NULL,0);for(uint64_t at=0;at<out.size();){const uInt n=uInt(std::min<uint64_t>(out.size()-at,1u<<30));crc=crc32(crc,out.data()+at,n);at+=n;}
        if(out.size()!=entry.size||uint32_t(crc)!=entry.crc)throw std::runtime_error("#LOC_Update_Error_Damaged");return out;
    }
};
}
