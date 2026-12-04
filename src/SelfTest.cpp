#include "SelfTest.h"

#include "scripting/VMManager.h"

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

    out << "Self-test: " << passed << "/" << total << " passed\n";
    return passed == total;
}

}  // namespace vortex::host
