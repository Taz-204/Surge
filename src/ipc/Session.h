#pragma once

#include "ipc/LineChannel.h"
#include "scripting/VMManager.h"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace vortex::ipc {

// Protocol v1: newline-delimited JSON.
//
// Request:   {"id": <any>, "method": "...", "params": {...}}
// Response:  {"id": <echoed>, "ok": true,  "result": {...}}
//            {"id": <echoed>, "ok": false, "error": {"code": "E_...", "message": "...", "data"?: {...}}}
// Event:     {"event": "log" | "error", "seq": n, "data": {...}}   (sent before the response)
//
// Methods: hello, script.load, script.reload, script.run, script.unload, script.list, host.shutdown.
// Every method except hello requires a successful hello first.
//
// Error codes: E_PROTOCOL, E_AUTH, E_METHOD, E_NOT_FOUND, E_INVALID, E_COMPILE, E_RUNTIME,
//              E_TIMEOUT, E_TOO_LARGE.
//
// One Session per connection. Sessions share the VM, so scripts survive a reconnect.
// The Session owns the VM's log and error sinks while it lives.
class Session {
public:
    Session(scripting::VMManager& vm, std::string token);
    ~Session();

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // Handles one request line. Returns the lines to send: queued events, then the response.
    std::vector<std::string> handle(const std::string& line);

    bool shutdownRequested() const { return shutdown_; }
    bool closeRequested() const { return close_; }  // set after repeated failed hellos

private:
    std::string dispatch(const nlohmann::json& req);

    scripting::VMManager& vm_;
    std::string token_;
    bool authed_ = false;
    bool shutdown_ = false;
    bool close_ = false;
    int failedHellos_ = 0;
    unsigned long long eventSeq_ = 0;
    std::vector<std::string> pending_;
};

// Builds an error line for input that could not be attributed to a request (null id).
std::string protocolError(const char* code, const std::string& message);

// Serves one connection until the peer closes, asks for shutdown, or fails auth repeatedly.
// Returns true if the peer requested host shutdown.
bool serveConnection(LineChannel& ch, scripting::VMManager& vm, const std::string& token);

}  // namespace vortex::ipc
