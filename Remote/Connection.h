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
    bool Poll(Snapshot& latest, bool& updated);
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
