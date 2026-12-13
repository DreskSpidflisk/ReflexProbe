#pragma once

namespace ReflexProbeController {

// Controller-thread only. No network resources exist before Start.
bool StartRemoteListener(int& error);
void StopRemoteListener();
bool RemoteListening();
// Bounded nonblocking service. False denotes a listener failure.
bool PumpRemoteListener(int& error);

} // namespace ReflexProbeController
