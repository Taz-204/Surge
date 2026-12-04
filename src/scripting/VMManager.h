#pragma once

#include "scripting/BindingRegistry.h"
#include "scripting/ScriptTypes.h"

#include <chrono>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace vortex::scripting {

struct ScriptInfo;  // defined in VMManager.cpp

struct VMConfig {
    size_t memoryLimitBytes = 64ull * 1024 * 1024;
    // Wall-clock budget per resume. Luau's interrupt hook does not expose an
    // instruction count, so the budget is time-based.
    std::chrono::milliseconds timeSlice{250};
};

// Owns one Luau state. Each script runs on its own thread, sandboxed,
// and sees only the bindings it was granted.
//
// Not thread-safe: call from the VM thread only. The host is responsible for
// marshalling IPC requests onto it.
class VMManager {
public:
    using ErrorSink = std::function<void(const ScriptError&)>;
    using LogSink = std::function<void(LogLevel, ScriptId, std::string_view script, std::string_view msg)>;

    explicit VMManager(VMConfig cfg = {});
    ~VMManager();

    VMManager(const VMManager&) = delete;
    VMManager& operator=(const VMManager&) = delete;

    void setErrorSink(ErrorSink sink) { errorSink_ = std::move(sink); }
    void setLogSink(LogSink sink) { logSink_ = std::move(sink); }

    // Add a host binding. Affects scripts loaded after this call.
    void addBinding(BindingSpec spec) { registry_.add(std::move(spec)); }

    // Compiles and prepares a script. Returns an id even on failure; a failed
    // compile yields state Failed and an error record.
    ScriptId load(std::string name, std::string_view source, CapabilitySet grants);

    // Resumes the script for one time slice and returns its resulting state.
    ScriptState run(ScriptId id);

    // Releases the script's thread. Refused while the script is Running.
    void unload(ScriptId id);

    ScriptState stateOf(ScriptId id) const;
    const std::vector<ScriptError>& errors() const { return errors_; }

    // Called by bindings. Attributes the message to the currently running script, if any.
    void emitLog(LogLevel level, std::string_view msg);

private:
    struct AllocState {
        size_t used = 0;
        size_t limit = 0;
    };

    static void* allocate(void* ud, void* ptr, size_t osize, size_t nsize);
    static void onInterrupt(lua_State* L, int gc);

    ScriptInfo* find(ScriptId id);
    const ScriptInfo* find(ScriptId id) const;
    void reportError(const ScriptInfo& s, ErrorPhase phase, std::string message, std::string traceback);

    VMConfig cfg_;
    AllocState alloc_;  // address must stay stable: Luau holds it as the allocator's ud
    lua_State* L_ = nullptr;
    BindingRegistry registry_;

    std::map<ScriptId, ScriptInfo> scripts_;  // map keeps ScriptInfo addresses stable
    ScriptId nextId_ = 1;

    ScriptInfo* current_ = nullptr;
    std::chrono::steady_clock::time_point deadline_{};
    bool deadlineActive_ = false;
    bool budgetHit_ = false;

    ErrorSink errorSink_;
    LogSink logSink_;
    std::vector<ScriptError> errors_;
};

}  // namespace vortex::scripting
