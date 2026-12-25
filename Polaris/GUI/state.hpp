#pragma once
#include "Output/io.hpp"
#include <optional>
#include <set>
#include <unordered_map>
namespace polaris::app {
std::string position_reference(const Json&,const std::string& key);
enum class StateImportScope { Settings, SimulationCase };
class StateSchema {
public:
    explicit StateSchema(Json schema);
    const Json& fields() const{return schema_->at("fields");}
    const Json& field(const std::string& key)const;
    bool has_field(const std::string& key)const{return field_index_->find(key)!=field_index_->end();}
    Json filter(const Json& state,const std::string& profile,const Json& case_values=Json::object()) const;
    // Reading takes the fields and choices this version has; `complete` adds the default of every other field of the profile.
    Json readable(const Json& saved,const std::string& profile) const;
    std::vector<std::string> missing(const Json& saved,const std::string& profile) const;// The fields that complete() leaves at the defaults.
    Json complete(const Json& saved,const std::string& profile,const Json& defaults) const;
    bool in_profile(const std::string& key,const std::string& profile) const;
    // Settings imports keep the live execution options; runners explicitly request the case scope.
    Json extract(const Json& payload,const std::filesystem::path& source={},StateImportScope scope=StateImportScope::Settings) const;
    Json payload(const Json& state,const std::string& app_version,const std::string& profile="settings",const std::string& mode="",const Json& case_id=nullptr,const Json& case_values=Json::object()) const;
    // Parsing is explicit: imported editable GUI values are preserved by
    // filter/extract; invalid unfinished entries are not silently replaced.
    double numeric_value(const std::string& key,const Json& value) const;
    double length_metres(const std::string& key,const Json& value) const;
    Json defaults(const std::string& now_datetime,const std::string& downloads_directory) const;
    bool in_scope(const std::string& key,const std::string& scope) const;
private:
    std::shared_ptr<const Json> schema_;
    std::shared_ptr<const std::unordered_map<std::string,const Json*>> field_index_;
    bool known_choice(const Json& field,const Json& value) const;
};
// Process-wide schema built once from settings_schema.json; copies share its data.
const StateSchema& settings_schema();
}

namespace polaris::app {
struct HistoryEntry{Json before,after;std::string target;bool quick=false;};// quick: entered in the quick run panel.
class HistoryJournal{
public:
    explicit HistoryJournal(const StateSchema&,size_t limit=300);
    bool quick=false;// Where the next steps are entered.
    Json snapshot(const Json&) const;
    void reset(const Json&);
    void begin_edit(const std::string& key);
    bool finish_edit(const std::string&,const Json&);
    bool commit(const Json&,const Json&,const std::string& target="");
    std::optional<HistoryEntry> undo();
    std::optional<HistoryEntry> redo();
    Json cache_snapshot(const Json& live) const;
    bool can_undo()const{return position_>0;}bool can_redo()const{return position_<entries_.size();}
    const std::vector<HistoryEntry>& entries()const{return entries_;}
private:
    std::vector<std::string> keys_;size_t limit_,position_=0;std::vector<HistoryEntry> entries_;
    Json committed_=Json::object();std::set<std::string> edits_,numeric_keys_;
};
}

namespace polaris::app {
// The save slots, each with the version that saved it last. "newer": see saved_items() in storage.cpp; it goes with the state.
class StateStore{
public:
    // The slot of the debug specifications: always the first one, and only its values can be changed.
    static constexpr const char* debug_id="debug";
    bool has_debug()const{return !slots_.empty()&&slots_[0].at("id")==debug_id;}
    void add_debug(const std::string& name,const Json& state);
    explicit StateStore(StateSchema schema);
    void restore(const Json& slots,const std::string& selected);
    const std::string& selected()const{return selected_;}
    const Json& slots()const{return slots_;}
    std::string add(const std::string& name,const Json& state,const Json& newer);
    std::string duplicate(const std::string& id,const std::string& name);
    void overwrite(const std::string& id,const Json& state,const Json& newer);
    void rename(const std::string& id,const std::string& name);
    void remove(const std::string& id);
    void move(const std::string& id,size_t target);
    Json load(const std::string& id,const Json& defaults)const;const Json& saved(const std::string& id)const{return slots_[index(id)].at("state");}
    Json newer(const std::string& id)const{return slots_[index(id)].value("newer",Json::object());}
    void select(const std::string& id);
private:
    StateSchema schema_;Json slots_=Json::array();std::string selected_;
    size_t index(const std::string&)const;
};
void replace_json(const std::filesystem::path&,const Json&);
// A name usable as the file name of a slot.
bool valid_slot_id(const std::string&);
}
