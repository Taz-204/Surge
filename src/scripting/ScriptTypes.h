#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_set>

namespace vortex::scripting {

using ScriptId = uint32_t;
using CapabilitySet = std::unordered_set<std::string>;

enum class ScriptState {
    Loaded,     // compiled and bound, not yet run
    Running,    // currently inside lua_resume
    Suspended,  // yielded, waiting to be resumed by the host
    Finished,   // returned normally
    Failed,     // compile, runtime, binding, or budget error
    Unloaded,   // thread released; terminal
};

enum class ErrorPhase { Compile, Runtime, Binding, Budget };

enum class LogLevel { Info, Warn, Error };

struct ScriptError {
    ScriptId id;
    std::string script;
    ErrorPhase phase;
    std::string message;
    std::string traceback;  // best effort; empty if unavailable
    std::chrono::system_clock::time_point at;
};

inline const char* toString(ScriptState s) {
    switch (s) {
        case ScriptState::Loaded:    return "Loaded";
        case ScriptState::Running:   return "Running";
        case ScriptState::Suspended: return "Suspended";
        case ScriptState::Finished:  return "Finished";
        case ScriptState::Failed:    return "Failed";
        case ScriptState::Unloaded:  return "Unloaded";
    }
    return "?";
}

inline const char* toString(ErrorPhase p) {
    switch (p) {
        case ErrorPhase::Compile:  return "compile";
        case ErrorPhase::Runtime:  return "runtime";
        case ErrorPhase::Binding:  return "binding";
        case ErrorPhase::Budget:   return "budget";
    }
    return "?";
}

}  // namespace vortex::scripting
