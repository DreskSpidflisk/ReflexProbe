#pragma once

// Native FG input tracing. Resolver ownership and SetOptions policy remain in ReflexProbe64.cpp.
#include <windows.h>
#include <sl.h>
#include "../Common/Protocol.h"

namespace FgInputHooks {
using TagForFrameFn = sl::Result(const sl::FrameToken&, const sl::ViewportHandle&,
    const sl::ResourceTag*, uint32_t, sl::CommandBuffer*);

// Optional consumer of native FG input calls. The ordinary hooks know no
// particular consumer: one registers itself during DLL static initialization
// and declares, per session, which input APIs it needs. With no registered
// observer, or a zero mask, none of these callbacks run and the ordinary
// hooks behave exactly as they do without one.
struct InputObserver {
    // Once, from Initialize. Returns FgInputApi bits (1 << api) to intercept.
    uint32_t (*initialize)(ReflexProbeProtocol::SharedState* shared);
    // After the forwarded slDLSSGSetOptions call, with the forwarded values.
    void (*setOptions)(const ReflexProbeProtocol::FgEventData& data, sl::Result result);
    void (*constants)(const sl::Constants& values, uint32_t viewport, uint32_t frame,
        sl::Result result);
    // After the native slSetTagForFrame call returns, with its scalar
    // inspection. The recursion guard is still held; `real` is the original
    // export and may be called directly.
    void (*tagForFrame)(TagForFrameFn* real, const sl::FrameToken& frame,
        const sl::ViewportHandle& viewport, const sl::ResourceTag* tags, uint32_t count,
        const ReflexProbeProtocol::FgInputData& inspected, sl::Result result);
    // A successful DLSS-G slSetFeatureLoaded(false).
    void (*featureUnloaded)();
    // After the native legacy slSetTag call returns, with its scalar inspection.
    void (*tag)(const sl::ViewportHandle& viewport, const sl::ResourceTag* tags,
        uint32_t count, const ReflexProbeProtocol::FgInputData& inspected, sl::Result result);
    // After the native slGetNewFrameToken call returns. `requested` is the
    // caller's explicit index, valid only when `explicitIndex`.
    void (*frameToken)(bool explicitIndex, uint32_t requested, const sl::FrameToken* token,
        sl::Result result);
    // After an intercepted slDLSSGGetState call (only when GetState is wrapped).
    void (*getState)(uint32_t viewport, sl::Result result);
};
// At most one observer. Must be called before Initialize.
bool RegisterInputObserver(const InputObserver* observer);
// FgInputApi bits requested by the observer for this session; 0 = inactive.
uint32_t ObserverApiMask();
// Independent status diagnostic; immutable once the target is acquired.
bool InputStatusEnabled();
// Discovery worker only. Zero means the loaded runtime's UI-alpha tag is unknown.
void SetDiagnosticUiAlphaTag(uint32_t id);
// Synthetic frame-tag path calls the original directly under its existing guard.
void ObserveSyntheticFrameTags(uint32_t viewport, uint32_t frame,
    const sl::ResourceTag* tags, uint32_t count, sl::Result result);

void Initialize(ReflexProbeProtocol::SharedState* shared, void (*reportError)(const wchar_t*));
FARPROC ResolveFgInputExport(uint32_t api, FARPROC address);
void NotifySetOptions(const ReflexProbeProtocol::FgEventData& data, sl::Result result);
void NotifyGetState(uint32_t viewport, sl::Result result);

// The original exports, for an observer's own calls: no tracing and no
// observer callbacks, under the same per-thread recursion guard as the
// hooks. eErrorInvalidState if the export was not intercepted this session
// or the call would recurse.
sl::Result CallOriginalTag(const sl::ViewportHandle& viewport, const sl::ResourceTag* tags,
    uint32_t count, sl::CommandBuffer* cmd);
sl::Result CallOriginalConstants(const sl::Constants& values, const sl::FrameToken& frame,
    const sl::ViewportHandle& viewport);
sl::Result CallOriginalFrameToken(sl::FrameToken*& token, const uint32_t* frameIndex);
}
