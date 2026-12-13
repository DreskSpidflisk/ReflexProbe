#pragma once

#include "Snapshot.h"
#include <memory>

namespace Rpr {

// Single UI thread, numeric development endpoints. No outgoing application messages.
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
    const std::string& Status() const { return status_; }
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::string status_ = "Disconnected";
    bool Fail(const std::string& reason);
};

} // namespace Rpr
