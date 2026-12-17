#pragma once
#include "Output/io.hpp"
#include <QString>
namespace polaris::desktop {
using app::Json;
// The files of a program opened from one source: [{name, text}]. A sketch takes the files of its folder that it includes;
// a PlatformIO project takes the sources and headers of src, include and lib.
Json sil_program_files(const QString& path);
// The libraries in a folder: one Arduino library, or every library of a folder that holds several. {name, files, imported}.
Json sil_library_files(const QString& folder);
QString sil_function_key(const std::string& file,const std::string& scope,const std::string& name,const std::string& types);
Json sil_function_hashes(const Json& files);// By function key: what a changed function is told from.
// Compiler messages about libraries: {library, file, key, hash, message}. key: the function, or empty. They hold as long as
// the text of the function, or of the file, has this hash.
Json sil_library_errors(const Json& libraries,const QString& compiler);
std::string sil_text_hash(const std::string& text);
}
