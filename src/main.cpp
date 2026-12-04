// Demo harness: exercises isolation, capability denial, compile errors, and the time budget.
#include "scripting/VMManager.h"

#include <iostream>

using namespace vortex::scripting;

int main() {
    VMConfig cfg;
    cfg.timeSlice = std::chrono::milliseconds(200);
    VMManager vm(cfg);

    vm.setLogSink([](LogLevel level, ScriptId id, std::string_view script, std::string_view msg) {
        const char* tag = level == LogLevel::Info ? "info" : level == LogLevel::Warn ? "warn" : "error";
        std::cout << "[" << tag << "] " << script << " #" << id << ": " << msg << "\n";
    });
    vm.setErrorSink([](const ScriptError& e) {
        std::cerr << "[error] " << e.script << " (" << toString(e.phase) << "): " << e.message << "\n";
        if (!e.traceback.empty()) {
            std::cerr << e.traceback << "\n";
        }
    });

    // 1. Infinite loop: must be stopped by the budget, not hang the host.
    const ScriptId spin = vm.load("spin", "while true do end", {"log"});
    // 2. No "log" grant: vortex.log does not exist for this script.
    const ScriptId denied = vm.load("denied", R"(vortex.log.info("should not run"))", {});
    // 3. Binding misuse: raises a Binding-phase error.
    const ScriptId badArg = vm.load("bad_arg", "vortex.log.info({})", {"log"});
    // 4. Syntax error: fails at compile time.
    const ScriptId broken = vm.load("broken", "local x = = 1", {"log"});
    // 5. Healthy script: must still run after the failures above.
    const ScriptId hello = vm.load("hello", R"(vortex.log.info("hello from a sandboxed script"))", {"log"});

    for (ScriptId id : {spin, denied, badArg, broken, hello}) {
        vm.run(id);
    }

    std::cout << "\nFinal states:\n";
    const std::pair<const char*, ScriptId> names[] = {
        {"spin", spin}, {"denied", denied}, {"bad_arg", badArg}, {"broken", broken}, {"hello", hello},
    };
    for (const auto& [name, id] : names) {
        std::cout << "  " << name << ": " << toString(vm.stateOf(id)) << "\n";
    }

    vm.unload(hello);
    std::cout << "  hello after unload: " << toString(vm.stateOf(hello)) << "\n";
    std::cout << "Errors recorded: " << vm.errors().size() << "\n";
    return 0;
}
