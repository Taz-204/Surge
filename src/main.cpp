// Vortex script host: one executable.
// On start it runs a built-in self-test, then opens an interactive console in the same window.
#include "scripting/VMManager.h"

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace vortex::scripting;

namespace {

const char* levelTag(LogLevel level) {
    switch (level) {
        case LogLevel::Info:  return "info ";
        case LogLevel::Warn:  return "warn ";
        case LogLevel::Error: return "error";
    }
    return "?    ";
}

void printLog(uint64_t seq, LogLevel level, ScriptId id, std::string_view script, std::string_view msg) {
    std::cout << "[" << seq << "] " << levelTag(level) << " " << script;
    if (id != 0) {
        std::cout << " #" << id;
    }
    std::cout << ": " << msg << "\n";
}

void printError(const ScriptError& e) {
    std::cout << "[error] " << e.script << " #" << e.id << " (" << toString(e.phase) << "): " << e.message << "\n";
    if (!e.traceback.empty()) {
        std::cout << e.traceback << "\n";
    }
}

bool readFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

bool parseId(const std::string& text, ScriptId& out) {
    try {
        size_t used = 0;
        const unsigned long v = std::stoul(text, &used);
        if (used != text.size()) {
            return false;
        }
        out = static_cast<ScriptId>(v);
        return true;
    } catch (...) {
        return false;
    }
}

bool runSelfTest() {
    std::cout << "Running self-test...\n";

    std::vector<std::string> logs;
    int passed = 0;
    int total = 0;
    auto check = [&](const std::string& what, bool ok) {
        ++total;
        if (ok) {
            ++passed;
        }
        std::cout << (ok ? "  PASS  " : "  FAIL  ") << what << "\n";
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

    std::cout << "Self-test: " << passed << "/" << total << " passed\n";
    return passed == total;
}

void printHelp() {
    std::cout <<
        "Commands:\n"
        "  load <name> <file> [grant ...]  compile and load a script (grants, e.g. log)\n"
        "  run <id>                        run a script for one time slice\n"
        "  reload <id> <file>              hot-reload; rolls back if the new version fails its first run\n"
        "  unload <id>                     release a script\n"
        "  list                            show scripts\n"
        "  errors                          show recorded errors\n"
        "  help, quit\n";
}

}  // namespace

int main() {
    std::cout << "Vortex script host\n\n";
    const bool selfTestOk = runSelfTest();
    std::cout << (selfTestOk ? "\nSelf-test passed.\n" : "\nSelf-test had failures.\n");

    VMManager vm;
    vm.setLogSink(printLog);
    vm.setErrorSink(printError);
    std::cout << "\n";
    printHelp();

    std::string line;
    while (true) {
        std::cout << "\nvortex> " << std::flush;
        if (!std::getline(std::cin, line)) {
            break;  // end of input
        }

        std::istringstream in(line);
        std::string cmd;
        if (!(in >> cmd)) {
            continue;
        }

        if (cmd == "quit" || cmd == "exit") {
            break;
        } else if (cmd == "help") {
            printHelp();
        } else if (cmd == "load") {
            std::string name;
            std::string path;
            in >> name >> path;
            if (name.empty() || path.empty()) {
                std::cout << "usage: load <name> <file> [grant ...]\n";
                continue;
            }
            std::string src;
            if (!readFile(path, src)) {
                std::cout << "cannot read " << path << "\n";
                continue;
            }
            CapabilitySet grants;
            std::string grant;
            while (in >> grant) {
                grants.insert(grant);
            }
            const ScriptId id = vm.load(name, src, grants);
            std::cout << "loaded '" << name << "' as #" << id << " (" << toString(vm.stateOf(id)) << ")\n";
        } else if (cmd == "run") {
            std::string text;
            ScriptId id = 0;
            in >> text;
            if (!parseId(text, id)) {
                std::cout << "usage: run <id>\n";
                continue;
            }
            std::cout << "#" << id << " -> " << toString(vm.run(id)) << "\n";
        } else if (cmd == "reload") {
            std::string text;
            std::string path;
            ScriptId id = 0;
            in >> text >> path;
            if (!parseId(text, id) || path.empty()) {
                std::cout << "usage: reload <id> <file>\n";
                continue;
            }
            std::string src;
            if (!readFile(path, src)) {
                std::cout << "cannot read " << path << "\n";
                continue;
            }
            if (vm.reload(id, src)) {
                std::cout << "reloaded #" << id << "; run it to try the new version\n";
            } else {
                std::cout << "reload rejected; #" << id << " is still " << toString(vm.stateOf(id)) << "\n";
            }
        } else if (cmd == "unload") {
            std::string text;
            ScriptId id = 0;
            in >> text;
            if (!parseId(text, id)) {
                std::cout << "usage: unload <id>\n";
                continue;
            }
            vm.unload(id);
            std::cout << "#" << id << " -> " << toString(vm.stateOf(id)) << "\n";
        } else if (cmd == "list") {
            const auto scripts = vm.list();
            if (scripts.empty()) {
                std::cout << "no scripts loaded\n";
            }
            for (const auto& s : scripts) {
                std::cout << "#" << s.id << "  " << s.name << "  " << toString(s.state)
                          << "  v" << s.version << "\n";
            }
        } else if (cmd == "errors") {
            if (vm.errors().empty()) {
                std::cout << "no errors recorded\n";
            }
            for (const auto& e : vm.errors()) {
                printError(e);
            }
        } else {
            std::cout << "unknown command: " << cmd << " (type help)\n";
        }
    }

    std::cout << "bye\n";
    return selfTestOk ? 0 : 1;
}
