#include "ipc/Session.h"

#include <chrono>
#include <exception>

using nlohmann::json;

namespace vortex::ipc {

namespace {

constexpr int kProtocolVersion = 1;
constexpr const char* kHostVersion = "1.0.0";
constexpr int kDefaultTimeoutMs = 250;
constexpr int kMaxTimeoutMs = 10000;
constexpr int kMaxFailedHellos = 3;

// Replaces invalid UTF-8 instead of throwing, so a script cannot break the response stream.
std::string dumpLine(const json& j) {
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::string okLine(const json& id, const json& result) {
    return dumpLine(json{{"id", id}, {"ok", true}, {"result", result}});
}

std::string errLine(const json& id, const char* code, const std::string& message,
                    const json& data = json()) {
    json err{{"code", code}, {"message", message}};
    if (!data.is_null()) {
        err["data"] = data;
    }
    return dumpLine(json{{"id", id}, {"ok", false}, {"error", err}});
}

// Compares in time that depends only on the length, not on where the strings differ.
bool constantTimeEquals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) {
        return false;
    }
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

const char* levelName(scripting::LogLevel level) {
    switch (level) {
        case scripting::LogLevel::Info:  return "info";
        case scripting::LogLevel::Warn:  return "warn";
        case scripting::LogLevel::Error: return "error";
    }
    return "info";
}

std::string lastErrorSince(const scripting::VMManager& vm, size_t before, const char* fallback) {
    const auto& errs = vm.errors();
    if (errs.size() > before && !errs.back().message.empty()) {
        return errs.back().message;
    }
    return fallback;
}

}  // namespace

std::string protocolError(const char* code, const std::string& message) {
    return errLine(json(nullptr), code, message);
}

Session::Session(scripting::VMManager& vm, std::string token) : vm_(vm), token_(std::move(token)) {
    vm_.setLogSink([this](uint64_t, scripting::LogLevel level, scripting::ScriptId id,
                          std::string_view script, std::string_view msg) {
        json data{{"level", levelName(level)},
                  {"scriptId", id},
                  {"script", std::string(script)},
                  {"message", std::string(msg)}};
        pending_.push_back(dumpLine(json{{"event", "log"}, {"seq", ++eventSeq_}, {"data", data}}));
    });
    vm_.setErrorSink([this](const scripting::ScriptError& e) {
        json data{{"scriptId", e.id},
                  {"script", e.script},
                  {"phase", scripting::toString(e.phase)},
                  {"message", e.message}};
        pending_.push_back(dumpLine(json{{"event", "error"}, {"seq", ++eventSeq_}, {"data", data}}));
    });
}

Session::~Session() {
    vm_.setLogSink({});
    vm_.setErrorSink({});
}

std::vector<std::string> Session::handle(const std::string& line) {
    std::string response;
    json req;
    try {
        req = json::parse(line);
    } catch (const std::exception&) {
        response = protocolError("E_PROTOCOL", "request is not valid JSON");
    }

    if (response.empty()) {
        response = req.is_object() ? dispatch(req) : protocolError("E_PROTOCOL", "request must be a JSON object");
    }

    std::vector<std::string> out;
    out.swap(pending_);  // events first, in the order they happened
    out.push_back(response);
    return out;
}

std::string Session::dispatch(const json& req) {
    const json id = req.contains("id") ? req["id"] : json(nullptr);
    try {
        const std::string method = req.value("method", std::string());
        const json p = (req.contains("params") && req["params"].is_object()) ? req["params"] : json::object();

        if (method == "hello") {
            if (p.value("protocol", 0) != kProtocolVersion) {
                return errLine(id, "E_PROTOCOL", "unsupported protocol version");
            }
            if (!constantTimeEquals(p.value("token", std::string()), token_)) {
                if (++failedHellos_ >= kMaxFailedHellos) {
                    close_ = true;
                }
                return errLine(id, "E_AUTH", "token rejected");
            }
            authed_ = true;
            return okLine(id, json{{"protocol", kProtocolVersion},
                                   {"host", "vortex-script-host"},
                                   {"version", kHostVersion}});
        }

        if (!authed_) {
            return errLine(id, "E_AUTH", "send hello with a valid token first");
        }

        if (method == "host.shutdown") {
            shutdown_ = true;
            return okLine(id, json::object());
        }

        if (method == "script.list") {
            json arr = json::array();
            for (const auto& s : vm_.list()) {
                arr.push_back(json{{"id", s.id},
                                   {"name", s.name},
                                   {"state", scripting::toString(s.state)},
                                   {"version", s.version}});
            }
            return okLine(id, json{{"scripts", arr}});
        }

        if (method == "script.load") {
            const std::string name = p.value("name", std::string("remote"));
            const std::string source = p.value("source", std::string());
            if (source.size() > kMaxSourceBytes) {
                return errLine(id, "E_TOO_LARGE", "source exceeds 512 KB");
            }
            scripting::CapabilitySet grants;
            if (p.contains("grants")) {
                if (!p["grants"].is_array()) {
                    return errLine(id, "E_INVALID", "grants must be an array of strings");
                }
                for (const auto& g : p["grants"]) {
                    grants.insert(g.get<std::string>());
                }
            }
            const size_t before = vm_.errors().size();
            const scripting::ScriptId sid = vm_.load(name, source, grants);
            if (vm_.stateOf(sid) == scripting::ScriptState::Failed) {
                return errLine(id, "E_COMPILE", lastErrorSince(vm_, before, "load failed"),
                               json{{"scriptId", sid}});
            }
            return okLine(id, json{{"id", sid}, {"state", scripting::toString(vm_.stateOf(sid))}});
        }

        if (method == "script.reload") {
            const scripting::ScriptId sid = p.value("id", scripting::ScriptId{0});
            const std::string source = p.value("source", std::string());
            if (vm_.stateOf(sid) == scripting::ScriptState::Unloaded) {
                return errLine(id, "E_NOT_FOUND", "no script with that id");
            }
            if (source.size() > kMaxSourceBytes) {
                return errLine(id, "E_TOO_LARGE", "source exceeds 512 KB");
            }
            const size_t before = vm_.errors().size();
            if (!vm_.reload(sid, source)) {
                return errLine(id, "E_COMPILE", lastErrorSince(vm_, before, "reload refused"),
                               json{{"scriptId", sid}});
            }
            return okLine(id, json{{"state", scripting::toString(vm_.stateOf(sid))}});
        }

        if (method == "script.run") {
            const scripting::ScriptId sid = p.value("id", scripting::ScriptId{0});
            int timeoutMs = p.value("timeoutMs", kDefaultTimeoutMs);
            if (timeoutMs < 1) {
                timeoutMs = 1;
            }
            if (timeoutMs > kMaxTimeoutMs) {
                timeoutMs = kMaxTimeoutMs;
            }
            if (vm_.stateOf(sid) == scripting::ScriptState::Unloaded) {
                return errLine(id, "E_NOT_FOUND", "no script with that id");
            }

            const size_t before = vm_.errors().size();
            const scripting::ScriptState st = vm_.run(sid, std::chrono::milliseconds(timeoutMs));
            const json data{{"scriptId", sid}, {"state", scripting::toString(st)}};

            if (vm_.errors().size() > before) {
                const auto& e = vm_.errors().back();
                if (e.phase == scripting::ErrorPhase::Budget) {
                    return errLine(id, "E_TIMEOUT", e.message, data);
                }
                if (st == scripting::ScriptState::Failed) {
                    return errLine(id, "E_RUNTIME", e.message, data);
                }
                // The script failed but was rolled back to its last good version.
                return okLine(id, json{{"state", scripting::toString(st)},
                                       {"error", json{{"phase", scripting::toString(e.phase)},
                                                      {"message", e.message}}}});
            }
            return okLine(id, json{{"state", scripting::toString(st)}});
        }

        if (method == "script.unload") {
            const scripting::ScriptId sid = p.value("id", scripting::ScriptId{0});
            if (vm_.stateOf(sid) == scripting::ScriptState::Unloaded) {
                return errLine(id, "E_NOT_FOUND", "no script with that id");
            }
            vm_.unload(sid);
            return okLine(id, json{{"state", scripting::toString(vm_.stateOf(sid))}});
        }

        return errLine(id, "E_METHOD", "unknown method: " + method);
    } catch (const std::exception& e) {
        return errLine(id, "E_INVALID", e.what());
    }
}

bool serveConnection(LineChannel& ch, scripting::VMManager& vm, const std::string& token) {
    Session session(vm, token);
    std::string line;
    for (;;) {
        const ReadResult r = ch.readLine(line);
        if (r == ReadResult::Closed) {
            break;
        }
        if (r == ReadResult::TooLong) {
            if (!ch.writeLine(protocolError("E_TOO_LARGE", "request line exceeds 1 MB"))) {
                break;
            }
            continue;
        }
        if (line.empty()) {
            continue;
        }

        bool sent = true;
        for (const auto& out : session.handle(line)) {
            if (!ch.writeLine(out)) {
                sent = false;
                break;
            }
        }
        if (!sent || session.closeRequested() || session.shutdownRequested()) {
            break;
        }
    }
    return session.shutdownRequested();
}

}  // namespace vortex::ipc
