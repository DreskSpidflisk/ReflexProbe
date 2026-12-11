#pragma once
#include <windows.h>
#include <sl.h>
#include "../../Common/Protocol.h"

// Explicit D3D12 experiment for a frame-based integration that clears
// FG resources after its scaling tags. No executable/viewport database.
namespace FrameTagContinuity {
using TagFn = sl::Result(const sl::FrameToken&, const sl::ViewportHandle&,
    const sl::ResourceTag*, uint32_t, sl::CommandBuffer*);
// Per-call diagnostic outcome, local to this module. It replaces the .92
// annotations that rode on the shared trace event.
enum class Outcome : uint32_t { None, Prepared, Rejected, Synthetic, SyntheticClearOnly };
struct Note {
    Outcome outcome = Outcome::None;
    uint32_t hr = 0, format = 0, width = 0, height = 0;
};
void Initialize(bool enabled);
using StatusSink = void(*)(uint32_t status, uint32_t viewport, uint32_t frame,
    uint32_t hr, uint32_t width, uint32_t height);
void SetStatusSink(StatusSink sink);
using SuccessSink = void(*)();
void SetSuccessSink(SuccessSink sink);
void ReportObservation(uint32_t viewport, uint32_t frame, const Note& note, sl::Result result);
bool Enabled();
void ObserveOptions(const ReflexProbeProtocol::FgEventData& data, sl::Result result);
void ObserveConstants(const sl::Constants& values, uint32_t viewport,
    uint32_t frame, sl::Result result);
bool ObserveTag(const sl::ResourceTag* tags, uint32_t count,
    const ReflexProbeProtocol::FgInputData& data, sl::Result result, Note& note);
bool Submit(TagFn* real, const sl::FrameToken& frame,
    const sl::ViewportHandle& viewport, Note& note, sl::Result& result);
void OnUnload();
}
