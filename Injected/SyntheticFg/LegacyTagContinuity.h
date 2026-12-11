#pragma once
#include <windows.h>
#include <sl.h>
#include "../../Common/Protocol.h"

// Synthetic FG for integrations that tag FG inputs with the legacy slSetTag,
// which carries no frame token. Everything is learned from the game's own
// native On frames: the setter viewport, the depth/MV formats and sizes, and
// whether the setter thread pairs an explicit frame token and constants with
// its tags. While the game asks for Off and the forced-On override keeps FG
// running, a setter whose frame had no native depth/MV tags gets private
// immutable textures in their place, and, where the game set no constants of
// its own, a token and constants derived from its last native frame.
// No executable, engine or viewport database.
namespace LegacyTagContinuity {
using StatusSink = void(*)(uint32_t status, uint32_t viewport, uint32_t frame,
    uint32_t hr, uint32_t width, uint32_t height);
using SuccessSink = void(*)();
void Initialize(bool enabled, StatusSink status, SuccessSink success);
void ObserveOptions(const ReflexProbeProtocol::FgEventData& data, sl::Result result);
void ObserveState(uint32_t viewport, sl::Result result);
void ObserveToken(bool explicitIndex, uint32_t requested, const sl::FrameToken* token,
    sl::Result result);
void ObserveConstants(const sl::Constants& values, uint32_t viewport, uint32_t frame,
    sl::Result result);
void ObserveTag(uint32_t viewport, const sl::ResourceTag* tags, uint32_t count,
    sl::Result result);
void OnUnload();
}
