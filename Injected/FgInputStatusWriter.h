#pragma once

#include "../Common/Protocol.h"

// This header belongs only to FgInputHooks.cpp. Status is independent of
// the optional Synthetic FG observer and of capture/tracing modes.
namespace FgInputStatusWriter {
namespace Model = ReflexProbeFgInputStatus;
using ReflexProbeProtocol::SharedState;
using ReflexProbeProtocol::FgInputData;

inline SRWLOCK lock = SRWLOCK_INIT;

// Try once. Never wait on the game thread; invalidate the old observation
// on contention before accepting newer evidence. The controller rejects a
// snapshot while the independent missed flag is set.
class Update {
public:
    explicit Update(SharedState* shared) : shared_(shared)
    {
        if (!TryAcquireSRWLockExclusive(&lock)) {
            InterlockedExchange(&shared_->fgInputStatusMissed, 1);
            return;
        }
        entered_ = true;
        InterlockedIncrement(&shared_->fgInputStatusSequence);
        if (InterlockedExchange(&shared_->fgInputStatusMissed, 0)) {
            shared_->fgInputStatus = {};
            shared_->fgInputStatus.observationGap = 1;
        }
    }
    ~Update()
    {
        if (entered_) {
            InterlockedIncrement(&shared_->fgInputStatusSequence);
            ReleaseSRWLockExclusive(&lock);
        }
    }
    Update(const Update&) = delete;
    Update& operator=(const Update&) = delete;
    explicit operator bool() const { return entered_; }
    Model::RawState& State() { return shared_->fgInputStatus; }
private:
    SharedState* shared_;
    bool entered_ = false;
};

inline Model::RawViewport* Find(Model::RawState& state, uint32_t id)
{
    Model::RawViewport* free = nullptr;
    for (auto& viewport : state.viewports) {
        if (viewport.used && viewport.id == id) return &viewport;
        if (!viewport.used && !free) free = &viewport;
    }
    if (!free) {
        state.viewportOverflow = 1;
        return nullptr;
    }
    free->used = 1;
    free->id = id;
    return free;
}

inline void Options(SharedState* shared, uint32_t viewport)
{
    Update update(shared);
    if (update)
        if (auto* v = Find(update.State(), viewport)) v->fgOptionsSeen = 1;
}

inline void Constants(SharedState* shared, uint32_t viewport, uint32_t frame,
    bool synthetic, bool accepted)
{
    Update update(shared);
    if (!update) return;
    auto* v = Find(update.State(), viewport);
    if (!v) return;
    auto* sample = Model::FindConstantFrame(*v, frame);
    if (!sample) return;
    const auto state = !accepted ? Model::State::Unknown :
        synthetic ? Model::State::Synthetic : Model::State::Game;
    Model::Assign(sample->values, state, Model::Lifetime::Unknown, synthetic, GetTickCount64());
}

inline void Token(SharedState* shared, bool synthetic, bool accepted, bool nonNull)
{
    Update update(shared);
    if (!update) return;
    const auto state = !accepted ? Model::State::Unknown :
        !nonNull ? Model::State::ExplicitNull :
        synthetic ? Model::State::Synthetic : Model::State::Game;
    Model::Assign(update.State().frameToken, state, Model::Lifetime::Unknown, synthetic, GetTickCount64());
}

inline void Tags(SharedState* shared, const FgInputData& d, uint32_t uncertain,
    bool frameBased, bool synthetic, bool accepted)
{
    // Unrelated resource IDs do not consume viewport slots or replace
    // tracked inputs. Absence from one tag call is not a clear.
    const uint32_t touched = (d.tagMask | uncertain) & Model::kResourceMask;
    if (!touched && !frameBased) return;
    Update update(shared);
    if (!update) return;
    auto& raw = update.State();
    Model::RawViewport* v = nullptr;
    if (touched) v = Find(raw, d.viewport);
    else {
        // A new explicit frame with only unrelated tags expires the
        // previous frame's evidence for an already tracked viewport.
        for (auto& item : raw.viewports)
            if (item.used && item.id == d.viewport) { v = &item; break; }
    }
    if (!v || (frameBased && !Model::SelectTagFrame(*v, d.frame))) return;
    auto* pairs = frameBased ? v->frameTags : v->legacyTags;
    (frameBased ? v->frameTagsSeen : v->legacyTagsSeen) = 1;
    if (uncertain) raw.observationGap = 1;
    const uint64_t now = GetTickCount64();
    for (size_t i = 0, remaining = touched; remaining; ++i, remaining >>= 1) {
        if (!(remaining & 1u)) continue;
        const auto bit = 1u << i;
        auto value = Model::State::Unknown;
        auto lifetime = Model::Lifetime::Unknown;
        const bool nonNull = (d.nonNullMask & bit) != 0;
        const bool null = (d.nullMask & bit) != 0;
        // Conflicting duplicate tags and unsupported metadata are unknown,
        // not proof that the last entry won. A failed API call is unknown.
        if (accepted && !(uncertain & bit) && nonNull != null) {
            if (nonNull) value = synthetic ? Model::State::Synthetic : Model::State::Game;
            else value = i == 6 ? Model::State::TagOnly : Model::State::ExplicitNull;
            const unsigned kinds = ((d.nowMask & bit) != 0) +
                ((d.evaluateMask & bit) != 0) + ((d.presentMask & bit) != 0);
            if (kinds == 1) {
                if (d.nowMask & bit) lifetime = Model::Lifetime::OnlyNow;
                else if (d.evaluateMask & bit) lifetime = Model::Lifetime::UntilEvaluate;
                else lifetime = Model::Lifetime::UntilPresent;
            }
        }
        Model::Assign(pairs[i], value, lifetime, synthetic, now);
    }
}

inline void Reset(SharedState* shared)
{
    Update update(shared);
    if (update) update.State() = {};
}
} // namespace FgInputStatusWriter
