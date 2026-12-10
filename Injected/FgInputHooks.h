#pragma once

// Input interception and experimental continuity. Resolver ownership and
// SetOptions policy remain in ReflexProbe64.cpp.
#include <windows.h>
#include <sl.h>
#include "../Common/Protocol.h"

namespace FgInputHooks {
void Initialize(ReflexProbeProtocol::SharedState* shared, void (*reportError)(const wchar_t*));
FARPROC ResolveFgInputExport(uint32_t api, FARPROC address);
void UpdateZeroMotionGate(const ReflexProbeProtocol::FgEventData& data, sl::Result result);
void ContinueFgInputs(const sl::ViewportHandle& viewport,
    const ReflexProbeProtocol::FgEventData& data, sl::Result result);
void ContinueDeadzoneInputs(const sl::ViewportHandle& viewport,
    const ReflexProbeProtocol::FgEventData& data, sl::Result result);
}
