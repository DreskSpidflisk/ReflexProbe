#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace ReflexProbeController {

// Native Controller geometry; no control creation or configuration changes.
void LayoutControls(int clientWidth, int clientHeight);
void ApplyMinimumWindowTrackSize(HWND window, MINMAXINFO& info);

} // namespace ReflexProbeController
