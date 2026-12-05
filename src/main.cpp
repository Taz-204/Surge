// Vortex script host.
//   Windows: opens the script window. Text modes: `--selftest`, `--console`.
//            Service modes: `--serve` (named pipe), `--serve-stdio` (protocol over stdin/stdout).
//   Other:   `--selftest`, `--serve-stdio`; otherwise the text console runs.
// Service modes accept `--plugins <config.json>` to load plugin DLLs (Windows).
#include "Console.h"
#include "SelfTest.h"
#include "ServeMode.h"

#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "gui/GuiApp.h"
#include "ipc/PipeServer.h"

namespace {

// The exe uses the Windows subsystem, so it has no console. Attach to the parent's
// console (if launched from a shell) or open a new one, and point the standard streams at it.
// Never used for --serve-stdio: there stdin and stdout are the protocol pipe.
void attachConsoleForText() {
    if (AttachConsole(ATTACH_PARENT_PROCESS) || AllocConsole()) {
        FILE* f = nullptr;
        freopen_s(&f, "CONOUT$", "w", stdout);
        freopen_s(&f, "CONOUT$", "w", stderr);
        freopen_s(&f, "CONIN$", "r", stdin);
    }
}

}  // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE /*previous*/, LPSTR commandLine, int showCommand) {
    const std::vector<std::string> args = vortex::host::splitArgs(commandLine ? commandLine : "");

    if (vortex::host::hasArg(args, "--selftest")) {
        attachConsoleForText();
        return vortex::host::runSelfTest(std::cout) ? 0 : 1;
    }
    if (vortex::host::hasArg(args, "--console")) {
        attachConsoleForText();
        return vortex::host::runConsole(std::cin, std::cout);
    }
    if (vortex::host::hasArg(args, "--serve")) {
        attachConsoleForText();
        return vortex::host::runPipeServe(args);
    }
    if (vortex::host::hasArg(args, "--serve-stdio")) {
        return vortex::host::runServeStdio(args, std::cin, std::cout);
    }
    return vortex::gui::runGui(instance, showCommand);
}

#else

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    if (vortex::host::hasArg(args, "--selftest")) {
        return vortex::host::runSelfTest(std::cout) ? 0 : 1;
    }
    if (vortex::host::hasArg(args, "--serve-stdio")) {
        return vortex::host::runServeStdio(args, std::cin, std::cout);
    }
    if (vortex::host::hasArg(args, "--serve")) {
        std::cerr << "the named pipe server is Windows only; use --serve-stdio\n";
        return 2;
    }
    return vortex::host::runConsole(std::cin, std::cout);
}

#endif
