#pragma once
#include "Simulation/run_simulation.hpp"
namespace polaris::desktop {
// A SIL problem the user can act on. detail: code, name, key (message), category, list/index (wiring row), value, compiler.
class SilError:public std::runtime_error {
public:
    SilError(const std::string& text,Json detail):std::runtime_error(text),detail(std::move(detail)){}
    Json detail;
};
// The enabled programs of one calculation. Compiles on simulation start; unchanged sources reuse a verified binary.
class SilProgram {
public:
    SilProgram(const Json& state,std::shared_ptr<std::atomic<bool>>,bool capture_output=true);
    // monitor: keep the serial text of this flight for the serial monitor.
    void configure(RunConfig&,const std::string& label,bool monitor=false);
    Json report()const;
    Json monitor(const std::string& failed_label={})const;
    // Writes the files of one flight below directory/target/<program>/ and returns their relative names.
    QStringList writeArtifacts(const QString& directory,const std::string& target,const std::string& label)const;
private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};
}
