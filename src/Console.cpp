#include "Console.h"

#include "scripting/VMManager.h"

#include <fstream>
#include <sstream>
#include <string>

namespace vortex::host {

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

void printErrorTo(std::ostream& out, const ScriptError& e) {
    out << "[error] " << e.script << " #" << e.id << " (" << toString(e.phase) << "): " << e.message << "\n";
    if (!e.traceback.empty()) {
        out << e.traceback << "\n";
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

void printHelp(std::ostream& out) {
    out <<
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

int runConsole(std::istream& in, std::ostream& out) {
    VMManager vm;
    vm.setLogSink([&out](uint64_t seq, LogLevel level, ScriptId id, std::string_view script, std::string_view msg) {
        out << "[" << seq << "] " << levelTag(level) << " " << script;
        if (id != 0) {
            out << " #" << id;
        }
        out << ": " << msg << "\n";
    });
    vm.setErrorSink([&out](const ScriptError& e) { printErrorTo(out, e); });

    out << "Vortex script host (console)\n";
    printHelp(out);

    std::string line;
    while (true) {
        out << "\nvortex> " << std::flush;
        if (!std::getline(in, line)) {
            break;  // end of input
        }

        std::istringstream args(line);
        std::string cmd;
        if (!(args >> cmd)) {
            continue;
        }

        if (cmd == "quit" || cmd == "exit") {
            break;
        } else if (cmd == "help") {
            printHelp(out);
        } else if (cmd == "load") {
            std::string name;
            std::string path;
            args >> name >> path;
            if (name.empty() || path.empty()) {
                out << "usage: load <name> <file> [grant ...]\n";
                continue;
            }
            std::string src;
            if (!readFile(path, src)) {
                out << "cannot read " << path << "\n";
                continue;
            }
            CapabilitySet grants;
            std::string grant;
            while (args >> grant) {
                grants.insert(grant);
            }
            const ScriptId id = vm.load(name, src, grants);
            out << "loaded '" << name << "' as #" << id << " (" << toString(vm.stateOf(id)) << ")\n";
        } else if (cmd == "run") {
            std::string text;
            ScriptId id = 0;
            args >> text;
            if (!parseId(text, id)) {
                out << "usage: run <id>\n";
                continue;
            }
            out << "#" << id << " -> " << toString(vm.run(id)) << "\n";
        } else if (cmd == "reload") {
            std::string text;
            std::string path;
            ScriptId id = 0;
            args >> text >> path;
            if (!parseId(text, id) || path.empty()) {
                out << "usage: reload <id> <file>\n";
                continue;
            }
            std::string src;
            if (!readFile(path, src)) {
                out << "cannot read " << path << "\n";
                continue;
            }
            if (vm.reload(id, src)) {
                out << "reloaded #" << id << "; run it to try the new version\n";
            } else {
                out << "reload rejected; #" << id << " is still " << toString(vm.stateOf(id)) << "\n";
            }
        } else if (cmd == "unload") {
            std::string text;
            ScriptId id = 0;
            args >> text;
            if (!parseId(text, id)) {
                out << "usage: unload <id>\n";
                continue;
            }
            vm.unload(id);
            out << "#" << id << " -> " << toString(vm.stateOf(id)) << "\n";
        } else if (cmd == "list") {
            const auto scripts = vm.list();
            if (scripts.empty()) {
                out << "no scripts loaded\n";
            }
            for (const auto& s : scripts) {
                out << "#" << s.id << "  " << s.name << "  " << toString(s.state) << "  v" << s.version << "\n";
            }
        } else if (cmd == "errors") {
            if (vm.errors().empty()) {
                out << "no errors recorded\n";
            }
            for (const auto& e : vm.errors()) {
                printErrorTo(out, e);
            }
        } else {
            out << "unknown command: " << cmd << " (type help)\n";
        }
    }

    out << "bye\n";
    return 0;
}

}  // namespace vortex::host
