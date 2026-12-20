#pragma once

#include "Snapshot.h"
#include <memory>

namespace Rpr {

// Single UI thread, numeric development endpoints; one outstanding setting edit.
class Connection {
public:
    Connection();
    ~Connection();
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    bool Start(const char* host, const char* port);
    void Stop();
    bool Active() const { return static_cast<bool>(impl_); }
    // Supply a log destination on each poll to opt into live-only text.
    // It is cleared at the start of the poll and receives the bounded batch
    // decoded during that poll, even when configuration is unchanged.
    // Once requested, keep supplying it until disconnect. FG status uses its
    // own opt-in destination and update flag, independent of log/configuration.
    // The FG Inputs graphical page is a later branch; no status subscription
    // occurs merely because the graphical client connects.
    bool Poll(Snapshot& latest, bool& updated, std::string* liveLog = nullptr,
        ReflexProbeFgInputStatus::Report* fgStatus = nullptr, bool* fgUpdated = nullptr);
    bool RequestSetting(ReflexProbeUi::Field field, uint32_t value = 0,
        std::string_view fps = {});
    bool SettingPending() const;
    bool TakeSettingResult(ReflexProbeRemoteProtocol::SettingResult& result);
    const std::string& Status() const { return status_; }
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::string status_ = "Disconnected";
    bool Fail(const std::string& reason);
};

} // namespace Rpr
