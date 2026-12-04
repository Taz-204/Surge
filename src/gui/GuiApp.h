#pragma once

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace vortex::gui {

// Opens the main window and runs the message loop until it closes.
int runGui(HINSTANCE instance, int showCommand);

}  // namespace vortex::gui

#endif  // _WIN32
