#include "SelfTest.h"

#include "ipc/LineChannel.h"
#include "ipc/Session.h"
#include "plugins/PluginBinding.h"
#include "scripting/VMManager.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace vortex::host {

using namespace vortex::scripting;

bool runSelfTest(std::ostream& out) {
    out << "Running self-test...\n";

    std::vector<std::string> logs;
    int passed = 0;
    int total = 0;
    auto check = [&](const std::string& what, bool ok) {
        ++total;
        if (ok) {
            ++passed;
        }
        out << (ok ? "  PASS  " : "  FAIL  ") << what << "\n";
    };
    auto sawLog = [&](const std::string& text) {
        for (const auto& line : logs) {
            if (line == text) {
                return true;
            }
        }
        return false;
    };

    VMConfig cfg;
    cfg.timeSlice = std::chrono::milliseconds(200);
    VMManager vm(cfg);
    vm.setLogSink([&](uint64_t, LogLevel, ScriptId, std::string_view, std::string_view msg) {
        logs.emplace_back(msg);
    });
    vm.setErrorSink([](const ScriptError&) {});  // expected errors are checked by phase below

    auto lastPhase = [&]() { return vm.errors().back().phase; };

    // Failure isolation
    const ScriptId spin = vm.load("spin", "while true do end", {"log"});
    check("infinite loop is stopped by the time budget",
          vm.run(spin) == ScriptState::Failed && lastPhase() == ErrorPhase::Budget);

    const ScriptId denied = vm.load("denied", R"(vortex.log.info("x"))", {});
    check("ungranted binding is absent for that script",
          vm.run(denied) == ScriptState::Failed && lastPhase() == ErrorPhase::Runtime);

    const ScriptId badArg = vm.load("bad_arg", "vortex.log.info({})", {"log"});
    check("binding misuse is reported as a binding error",
          vm.run(badArg) == ScriptState::Failed && lastPhase() == ErrorPhase::Binding);

    const ScriptId broken = vm.load("broken", "local x = = 1", {"log"});
    check("syntax error is reported at compile time",
          vm.stateOf(broken) == ScriptState::Failed && lastPhase() == ErrorPhase::Compile);

    const ScriptId hello = vm.load("hello", R"(vortex.log.info("hello"))", {"log"});
    check("healthy script still runs after the failures above",
          vm.run(hello) == ScriptState::Finished && sawLog("hello"));
    vm.unload(hello);
    check("unload releases the script", vm.stateOf(hello) == ScriptState::Unloaded);

    // Hot reload with rollback
    logs.clear();
    const ScriptId app = vm.load("app", R"(vortex.log.info("v1"))", {"log"});
    check("app v1 runs", vm.run(app) == ScriptState::Finished && sawLog("v1"));

    check("reload with a syntax error is rejected",
          !vm.reload(app, "local x = = 1") && vm.stateOf(app) == ScriptState::Finished);

    check("reload with a new version is accepted",
          vm.reload(app, R"(error("v2 broke"))"));

    check("v2 fails its first run and is rolled back to v1",
          vm.run(app) == ScriptState::Loaded);

    logs.clear();
    check("rolled-back v1 runs again",
          vm.run(app) == ScriptState::Finished && sawLog("v1"));

    // Plugin trampoline: a fake plugin binding, called from a script.
    logs.clear();
    plugins::PluginBinding fake{
        +[](void*, const char* in, char* buf, size_t cap) -> int {
            std::snprintf(buf, cap, "fake:%s", in);
            return VORTEX_PLUGIN_OK;
        },
        nullptr, "vortex.fake.echo", true};
    VMManager fvm(cfg);
    fvm.setLogSink([&](uint64_t, LogLevel, ScriptId, std::string_view, std::string_view msg) {
        logs.emplace_back(msg);
    });
    fvm.setErrorSink([](const ScriptError&) {});
    fvm.addBinding(BindingSpec{"vortex.fake.echo", "fake", &plugins::pluginTrampoline, &fake});

    const ScriptId fakeUser = fvm.load("fake_user", R"(vortex.log.info(vortex.fake.echo("hi")))", {"fake", "log"});
    check("plugin binding returns its string to the script",
          fvm.run(fakeUser) == ScriptState::Finished && sawLog("fake:hi"));

    const ScriptId fakeDenied = fvm.load("fake_denied", R"(vortex.fake.echo("x"))", {});
    check("ungranted plugin binding is absent for that script",
          fvm.run(fakeDenied) == ScriptState::Failed && fvm.errors().back().phase == ErrorPhase::Runtime);

    // Protocol: Session over a separate VM, so its sinks do not mix with the checks above.
    using nlohmann::json;
    VMManager pvm(cfg);
    const std::string token = "test-token-0123456789abcdef";
    ipc::Session session(pvm, token);
    auto callAll = [&](const std::string& raw) {
        std::vector<json> replies;
        for (const auto& l : session.handle(raw)) {
            replies.push_back(json::parse(l));
        }
        return replies;
    };
    auto last = [](const std::vector<json>& v) { return v.back(); };

    check("protocol: requests before hello are refused",
          last(callAll(R"({"id":1,"method":"script.list"})"))["error"]["code"] == "E_AUTH");
    check("protocol: wrong token is refused",
          last(callAll(R"({"id":2,"method":"hello","params":{"protocol":1,"token":"nope"}})"))["error"]["code"] == "E_AUTH");
    check("protocol: correct token is accepted",
          last(callAll(R"({"id":3,"method":"hello","params":{"protocol":1,"token":"test-token-0123456789abcdef"}})"))["ok"] == true);

    const json loadReply = last(callAll(
        R"json({"id":4,"method":"script.load","params":{"name":"proto","source":"vortex.log.info(\"from protocol\")","grants":["log"]}})json"));
    const ScriptId protoId = loadReply["result"]["id"].get<ScriptId>();
    check("protocol: script.load returns an id", loadReply["ok"] == true);

    json runReq{{"id", 5}, {"method", "script.run"}, {"params", json{{"id", protoId}}}};
    const std::vector<json> runReplies = callAll(runReq.dump());
    bool sawProtoLog = false;
    for (const auto& r : runReplies) {
        if (r.value("event", std::string()) == "log" && r["data"]["message"] == "from protocol") {
            sawProtoLog = true;
        }
    }
    check("protocol: script.run finishes and streams its log event",
          last(runReplies)["result"]["state"] == "Finished" && sawProtoLog);

    const json spinReply = last(callAll(
        R"({"id":6,"method":"script.load","params":{"name":"proto_spin","source":"while true do end","grants":[]}})"));
    json spinRun{{"id", 7}, {"method", "script.run"},
                 {"params", json{{"id", spinReply["result"]["id"]}, {"timeoutMs", 50}}}};
    check("protocol: a runaway script returns E_TIMEOUT",
          last(callAll(spinRun.dump()))["error"]["code"] == "E_TIMEOUT");

    check("protocol: a compile error returns E_COMPILE",
          last(callAll(R"({"id":8,"method":"script.load","params":{"name":"bad","source":"local x = = 1"}})"))["error"]["code"] == "E_COMPILE");
    check("protocol: malformed JSON returns E_PROTOCOL",
          last(callAll("not json"))["error"]["code"] == "E_PROTOCOL");

    {
        // An oversized line is refused, and the connection then continues to serve.
        VMManager svm(cfg);
        std::string big(ipc::kMaxLineBytes + 16, 'x');
        std::istringstream in(big + "\n");
        std::ostringstream out2;
        ipc::StreamChannel ch(in, out2);
        ipc::serveConnection(ch, svm, token);
        check("protocol: an oversized line returns E_TOO_LARGE",
              out2.str().find("E_TOO_LARGE") != std::string::npos);
    }

    const bool shutdownAcked = last(callAll(R"({"id":9,"method":"host.shutdown"})"))["ok"] == true;
    check("protocol: host.shutdown is acknowledged and requested",
          shutdownAcked && session.shutdownRequested());

    out << "Self-test: " << passed << "/" << total << " passed\n";
    return passed == total;
}

}  // namespace vortex::host
