#include "Output/io.hpp"
#include "GUI/state.hpp"
#include "Simulation/request.hpp"
#include <iostream>
#include <atomic>
#include <csignal>
namespace {std::atomic<bool> cancelled{false};void stop(int){cancelled.store(true);}int result_code(const polaris::app::Json& result){const auto& status=result.at("status");return status=="SUCCESS"?0:status=="ABORTED"?3:4;}}
int run(int argc,char** argv){
    using namespace polaris::app;
    try{
        if(argc<2){std::cerr<<"Usage: polaris_native run INPUT OUTPUT | verify INPUT EXPECTED | resolve-state SCHEMA STATE ENV OUTPUT | run-state SCHEMA STATE ENV OUTPUT | verify-state SCHEMA STATE ENV EXPECTED | import-state SCHEMA INPUT OUTPUT | registry OUTPUT\n";return 2;}
        std::string command=argv[1];
        if(command=="--version"&&argc==2){std::cout<<"Polaris "<<application_version<<'\n';return 0;}
        if(command=="registry"&&argc==3){write_json(std::filesystem::u8path(argv[2]),to_json(polaris::registry_data()));return 0;}
        if(command=="import-state"&&argc==5){StateSchema schema(read_json(std::filesystem::u8path(argv[2])));auto input=std::filesystem::u8path(argv[3]);write_json(std::filesystem::u8path(argv[4]),{{"state",schema.extract(read_json(input),input)}});return 0;}
        if((command=="resolve-state"||command=="run-state"||command=="verify-state")&&argc==6){
            StateSchema schema(read_json(std::filesystem::u8path(argv[2])));auto source=std::filesystem::u8path(argv[3]);
            auto resolved=resolve_gui_state(schema,read_gui_state(schema,read_json(source),source),read_json(std::filesystem::u8path(argv[4])),source);
            if(command=="resolve-state"){write_json(std::filesystem::u8path(argv[5]),resolved);return 0;}
            std::signal(SIGINT,stop);auto config=read_run_config(resolved);config.cancel=[](){return cancelled.load();};auto result=run_result(config);
            if(command=="verify-state"){compare_results(read_json(std::filesystem::u8path(argv[5])),result);std::cout<<"PASS: state calculation\n";}
            else write_json(std::filesystem::u8path(argv[5]),result);return result_code(result);
        }
        if((command=="run"||command=="verify")&&argc==4){
            std::signal(SIGINT,stop);auto config=read_run_config(read_json(std::filesystem::u8path(argv[2])));config.cancel=[](){return cancelled.load();};
            auto result=run_result(config);
            if(command=="verify"){compare_results(read_json(std::filesystem::u8path(argv[3])),result);std::cout<<"PASS: "<<argv[2]<<'\n';}
            else{write_json(std::filesystem::u8path(argv[3]),result);std::cout<<result.at("status").get<std::string>()<<'\n';}
            return result_code(result);
        }
        throw std::invalid_argument("Invalid command or arguments");
    }catch(const polaris::NumericalError& e){std::cerr<<"Numerical error: "<<e.what()<<'\n';return 4;}
    catch(const std::exception& e){std::cerr<<"Error: "<<e.what()<<'\n';return 2;}
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv){
    std::vector<std::string> strings;std::vector<char*> args;
    for(int i=0;i<argc;++i)strings.push_back(std::filesystem::path(argv[i]).u8string());
    for(auto& s:strings)args.push_back(s.data());return run(argc,args.data());
}
#else
int main(int argc,char** argv){return run(argc,argv);}
#endif
