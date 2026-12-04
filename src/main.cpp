// Vortex script host.
//   Windows: opens the script window. `--selftest` runs the checks and exits with 0/1;
//            `--console` runs the text console instead.
//   Other:   `--selftest` runs the checks; otherwise the text console runs.
#include "Console.h"
#include "SelfTest.h"

#include <iostream>
#include <string>

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "gui/GuiApp.h"

namespace {

// The exe uses the Windows subsystem, so it has no console. Attach to the parent's
// console (if launched from a shell) or open a new one, and point the standard streams at it.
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
    const std::string args = commandLine ? commandLine : "";
    if (args.find("--selftest") != std::string::npos) {
        attachConsoleForText();
        return vortex::host::runSelfTest(std::cout) ? 0 : 1;
    }
    if (args.find("--console") != std::string::npos) {
        attachConsoleForText();
        return vortex::host::runConsole(std::cin, std::cout);
    }
    return vortex::gui::runGui(instance, showCommand);
}

#else

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "--selftest") {
        return vortex::host::runSelfTest(std::cout) ? 0 : 1;
    }
    return vortex::host::runConsole(std::cin, std::cout);
}

#endif
