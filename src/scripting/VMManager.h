#pragma once

#include "scripting/BindingRegistry.h"
#include "scripting/ScriptTypes.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace vortex::scripting {

// Per-script bookkeeping. Defined here so the map below holds a complete type.
struct ScriptInfo {
    ScriptId id = 0;
    std::string name;
    ScriptState state = ScriptState::Loaded;
    CapabilitySet grants;
    lua_State* thread = nullptr;
    int threadRef = 0;               // registry ref that keeps the thread alive
    uint32_t version = 0;            // increments on every load, reload, and rollback
    std::string source;              // source of the version currently loaded
    std::string goodSource;          // source of the last version that completed a run
    bool hasGood = false;            // goodSource is valid
    bool unconfirmed = false;        // loaded or reloaded, first run not finished yet
};

struct ScriptSummary {
    ScriptId id;
    std::string name;
    ScriptState state;
    uint32_t version;
};

struct VMConfig {
    size_t memoryLimitBytes = 64ull * 1024 * 1024;
    // Wall-clock budget per resume. Luau's interrupt hook does not expose an
    // instruction count, so the budget is time-based.
    std::chrono::milliseconds timeSlice{250};
};

// Owns one Luau state. Each script runs on its own thread, sandboxed, and sees
// only the bindings it was granted.
//
// Hot reload: reload() compiles the new source before touching the running
// version. If the new version fails during its first run, the VM rolls back to
// the last version that completed a run.
//
// Not thread-safe: call from one thread only.
class VMManager {
public:
    using ErrorSink = std::function<void(const ScriptError&)>;
    using LogSink = std::function<void(uint64_t seq, LogLevel, ScriptId, std::string_view script, std::string_view msg)>;

    explicit VMManager(VMConfig cfg = {});
    ~VMManager();

    VMManager(const VMManager&) = delete;
    VMManager& operator=(const VMManager&) = delete;

    void setErrorSink(ErrorSink sink) { errorSink_ = std::move(sink); }
    void setLogSink(LogSink sink) { logSink_ = std::move(sink); }

    // Adds a host binding. Affects scripts loaded or reloaded after this call.
    void addBinding(BindingSpec spec) { registry_.add(std::move(spec)); }

    // Compiles and prepares a script. Returns an id even on failure; a failed
    // compile yields state Failed and an error record.
    ScriptId load(std::string name, std::string_view source, CapabilitySet grants);

    // Replaces a script's source. Returns false and keeps the running version if
    // the new source does not compile.
    bool reload(ScriptId id, std::string_view source);

    // Resumes the script for one time slice and returns its resulting state.
    ScriptState run(ScriptId id) { return run(id, cfg_.timeSlice); }
    // Same, with an explicit wall-clock budget for this resume only.
    ScriptState run(ScriptId id, std::chrono::milliseconds budget);

    // Releases the script's thread. Refused while the script is Running.
    void unload(ScriptId id);

    ScriptState stateOf(ScriptId id) const;
    std::string nameOf(ScriptId id) const;
    std::vector<ScriptSummary> list() const;
    const std::vector<ScriptError>& errors() const { return errors_; }

    // Called by bindings. Attributed to the running script, if any.
    void emitLog(LogLevel level, std::string_view msg);
    // Host-originated message, attributed to "<host>".
    void hostLog(LogLevel level, std::string_view msg);

private:
    struct AllocState {
        size_t used = 0;
        size_t limit = 0;
    };

    struct Prepared {
        lua_State* thread = nullptr;
        int ref = 0;
    };

    static void* allocate(void* ud, void* ptr, size_t osize, size_t nsize);
    static void onInterrupt(lua_State* L, int gc);

    bool prepare(const CapabilitySet& grants, const std::string& name, std::string_view source,
                 Prepared& out, std::string& err);
    void rollback(ScriptInfo& s);
    ScriptInfo* find(ScriptId id);
    const ScriptInfo* find(ScriptId id) const;
    void reportError(const ScriptInfo& s, ErrorPhase phase, std::string message, std::string traceback);
    void dispatchLog(LogLevel level, ScriptId id, std::string_view name, std::string_view msg);

    VMConfig cfg_;
    AllocState alloc_;  // address must stay stable: Luau holds it as the allocator's ud
    lua_State* L_ = nullptr;
    BindingRegistry registry_;

    std::map<ScriptId, ScriptInfo> scripts_;  // map keeps ScriptInfo addresses stable
    ScriptId nextId_ = 1;
    uint64_t logSeq_ = 0;

    ScriptInfo* current_ = nullptr;
    std::chrono::steady_clock::time_point deadline_{};
    bool deadlineActive_ = false;
    bool budgetHit_ = false;

    ErrorSink errorSink_;
    LogSink logSink_;
    std::vector<ScriptError> errors_;
};

}  // namespace vortex::scripting
