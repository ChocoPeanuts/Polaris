#include "Bundle/bundle.hpp"
#include <algorithm>
#include <iostream>
using namespace polaris::bundle;
int wmain(int argc,wchar_t** argv){try{
    if(argc!=4)throw std::runtime_error("Usage: polaris_bundle_builder PACKAGE PAYLOAD MANIFEST");
    auto root=std::filesystem::canonical(argv[1]);std::vector<File> files;uint64_t total=0;size_t manifestSize=52;
    for(const auto& entry:std::filesystem::recursive_directory_iterator(root)){if(entry.is_symlink())throw std::runtime_error("Bundle cannot contain symbolic links");if(entry.is_regular_file()){
        auto path=entry.path().lexically_relative(root);auto name=path.generic_u8string();relative_path(name);auto size=entry.file_size();if(size>limit-total)throw std::runtime_error("Bundle exceeds 512 MiB");
        files.push_back({path,0,size,{}});total+=size;manifestSize+=44+name.size();if(files.size()>4096)throw std::runtime_error("Invalid package file count");
    }}
    std::sort(files.begin(),files.end(),[](const File& a,const File& b){return a.path<b.path;});if(files.empty())throw std::runtime_error("Invalid package file count");
    Bytes payload(size_t(total),0),manifest;manifest.reserve(manifestSize);append(manifest,{reinterpret_cast<const unsigned char*>("PLRSB001"),8});append(manifest,uint32_t(files.size()));
    size_t offset=0;for(auto& file:files){file.offset=offset;auto* destination=payload.data()+offset;read_into(root/file.path,destination,size_t(file.size));file.hash=digest({destination,size_t(file.size)});offset+=size_t(file.size);}
    append(manifest,uint64_t(payload.size()));auto hash=digest({payload.data(),payload.size()});append(manifest,{hash.data(),hash.size()});
    for(const auto& file:files){auto name=file.path.generic_u8string();append(manifest,uint32_t(name.size()));append(manifest,file.size);append(manifest,{file.hash.data(),file.hash.size()});append(manifest,{reinterpret_cast<const unsigned char*>(name.data()),name.size()});}
    auto verified=parse({manifest.data(),manifest.size()});auto packed=compress({payload.data(),payload.size()});if(decompress({packed.data(),packed.size()},verified)!=payload)throw std::runtime_error("Bundle compression verification failed");
    write(argv[2],{packed.data(),packed.size()});write(argv[3],{manifest.data(),manifest.size()});std::cout<<"Bundled "<<files.size()<<" files: "<<payload.size()<<" -> "<<packed.size()<<" bytes\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
