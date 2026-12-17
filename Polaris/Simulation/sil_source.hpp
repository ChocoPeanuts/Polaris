#pragma once
#include <set>
#include <string>
#include <utility>
#include <vector>
namespace polaris::app {
// C++ source text of SIL programs and libraries, read without a compiler: enough to list, change and remove functions.
// Code made by macros is not found; it is edited in the whole file.
struct SilDirective {size_t at;int kind;};// 0: #if..., 1: #else or #elif, 2: #endif
// The text with comments, string contents and preprocessor lines blanked out; every position and line break stays.
std::string sil_code_only(const std::string& text,std::vector<SilDirective>* directives=nullptr);
// A function with a body, or a declaration. scope: its classes ("A::B"; empty for a plain function). types: parameter
// types without names and default values, and "const". Positions: begin (with the comment above it), head (first
// character of the code), open and close (the two ends of the parameter list), body ("{", or ";"), end.
// block: the namespace brace around it, or 0. conditional: inside #if, other than the guard of a header.
struct SilFunction {std::string scope,name,types;size_t begin=0,head=0,open=0,close=0,body=0,end=0,block=0;bool conditional=false;};
struct SilClass {std::string name;size_t open=0,close=0,members=npos;bool is_struct=false;static constexpr size_t npos=std::string::npos;};// members: after its first "public:".
struct SilOutline {std::vector<SilFunction> functions,declarations;std::vector<SilClass> classes;};
SilOutline sil_outline(const std::string& text);
struct SilFile {std::string name,text;};
struct SilEdit {size_t file=0,begin=0,end=0;std::string text;};
// Where a function of `file` is declared apart from its body: {file, declaration}, or file==files.size().
struct SilPlace {size_t file;SilFunction item;};
SilPlace sil_declaration(const std::vector<SilFile>& files,const SilFunction& function);
// The edit that makes the declaration follow a changed first line; text empty when nothing changes. Default values and words
// such as virtual or static stay.
bool sil_follow(const std::vector<SilFile>& files,const std::string& before_text,const SilFunction& before,const std::string& after_text,const SilFunction& after,SilEdit& edit);
std::vector<SilEdit> sil_remove(const std::vector<SilFile>& files,size_t file,const SilFunction& function);// Body and declaration.
// A new empty function `name`() of a class, or a plain one: the body and the declaration. first: the body.
std::vector<SilEdit> sil_insert(const std::vector<SilFile>& files,const std::string& scope,const std::string& name);
std::vector<std::string> sil_includes(const std::string& text);// Names in its #include lines.
// Functions with a body that is there twice: {file, begin}. Left out where it can be intended: #if branches and templates,
// and between files namespaces, static and inline.
std::set<std::pair<size_t,size_t>> sil_repeated(const std::vector<SilFile>& files,const std::vector<SilOutline>& outlines);
size_t sil_uses(const std::vector<std::string>& texts,const std::string& name);// Calls and other mentions followed by "(".
void sil_apply(std::vector<SilFile>& files,const SilEdit& edit);
}
