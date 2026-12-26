# ReflexProbe OBS Plugin — Implementation Plan

**Status:** Design only, December 26, 2026. No plugin implementation, build, runtime test, or release is implied by this document.

## Purpose and scope

Provide a small, optional native OBS Studio **input source** displaying selected ReflexProbe configuration and operational state in a recording or stream. The source is another consumer of the existing Remote Management connection, not another probe and not a replacement for ReflexProbe Remote (RPR).

- ReflexProbe Controller remains authoritative; RPR retains full configuration control, diagnostics, log verbosity and FG input inspection.
- OBS displays a configurable subset of the information already available over Remote. It is read-only by design, even if the operator grants the peer read-write access.
- The user positions, scales, crops, blends and composites the source using normal OBS facilities. It should be possible to place it in a scene like the built-in Text or Image source.
- The plugin runs in OBS, not the game or the Controller. It does not inject anything, intercept an application API, install a hook, create a desktop overlay window, or create a swap chain. OBS's own Game Capture implementation is independent and may itself use injection; this proposal does not alter that.
- Windows x64 and Linux x86-64 are the initial platforms. A Linux recording machine can observe a Windows Controller across the network.
- No browser source, Chromium/CEF, JavaScript, HTTP/WebSocket bridge, intermediary process, new service, FLTK or Qt plugin UI, arbitrary command facility, logging subscription, or separate configuration file. No new game-side work, new shared-memory protocol, or listener is intended.
- The output is for recordings/streams or other OBS-composed output, **not** a live overlay visible to someone playing the game directly. Non-injected desktop overlay/VRR research remains a separate investigation.

## Existing code and protocol boundary

Repository reference at planning time: main `62d40ef0e5389029e44a7460b0023d3bf627cf11`; Remote wire version 7, Controller/DLL IPC 34. New implementation should use whatever compatible Remote protocol is current at that time; do not freeze a private v7 decoder or assume an experimental branch already merged.

| Existing source | Intended use |
| --- | --- |
| [Remote/Connection.h](../Remote/Connection.h), [Connection.cpp](../Remote/Connection.cpp) | Portable nonblocking TCP connection, admission wait, heartbeat, bounded polls, deadlines and error reporting |
| [Remote/Snapshot.h](../Remote/Snapshot.h), [Snapshot.cpp](../Remote/Snapshot.cpp) | Validated mixed-frame decoding and latest snapshot |
| [Common/RemoteProtocol.h](../Common/RemoteProtocol.h) | Framing, port, version, peer access and availability |
| [Common/ControlDescriptions.h](../Common/ControlDescriptions.h) | Stable field identities, captions, choice text and radio relationships |
| [Remote/SettingView.h](../Remote/SettingView.h), [Presentation.h](../Remote/Presentation.h) | Reference for projecting the controller configuration into display values; reuse applicable portable helpers without pulling in FLTK or reproducing Remote's UI |
| [Remote/Protocol.md](../Remote/Protocol.md) | Authoritative protocol description |
| [Remote/Development.md](../Remote/Development.md) | Resource bounds, connection semantics and presentation invariants |
| [docs/Architecture.md](Architecture.md) | Separation of controller, target and observation mechanisms |

The existing `rpr_core` CMake target consists of Connection.cpp and Snapshot.cpp and has no GUI dependency. Compile those same translation units (or share the existing target where appropriate) rather than create an OBS-specific network implementation. A small read-only wrapper can expose only Start, Stop, Poll and status; never invoke `RequestSetting`, Force Apply or subscribe to the log or FG Input Status. No OSC, JSON, HTTP or additional messages. Do not modify the Controller or injected DLL to implement this source.

The worker calls `Connection::Poll(latest, updated)` with the optional log and FG-status destinations null. The connection still responds to heartbeat pings. Being read-only means the plugin does not send requests to change settings; it does not mean that it sends no TCP traffic. Preserve the existing version/length/UTF-8 validation and bounded TCP frame assembly, including fragmented/coalesced frames. Treat invalid/incompatible input as a connection failure, never as an instruction to draw unbounded data.

Remote v7 uses a 12-byte RPR1 header and up to 4096 payload bytes. Snapshot type 1 carries acquisition, configuration, operational labels, inventory and access; types 4/5 provide heartbeat. Types 2/3 are edits and results, 6/7 logs, 8/9 FG Input Status. The OBS source needs only the snapshot and heartbeat paths. Use shared constants, not these historical numeric values in new code.

### Admission and lifecycle

- Controller Listening remains off by default; user starts it through Remote Management. Default port 52191. Use loopback for same-machine OBS, an explicitly chosen IPv4 address for another machine. The source consumes a normal peer slot (up to eight total), subject to the existing admission limits. The first eligible loopback connection may be approved read-only automatically; other peers need local approval. Recommend read-only.
- For the first implementation, prefer numeric IPv4 only (including 127.0.0.1), using the shared endpoint validation. Current Connection::Start uses synchronous getaddrinfo for hostnames, outside its TCP deadline. Do not introduce a potentially unbounded wait during OBS source destruction/unload. If hostnames are later desired, establish a cancellable/bounded resolver lifetime first; no detached resolver thread.
- Use the current core's bounded connection (5 s), initial snapshot (125 s, including 120 s approval), and missing-heartbeat (20 s once established) deadlines. Approval wait and heartbeats occur independently of scene rendering. Do not spin or block OBS while waiting for approval.
- One connection and one worker per explicitly enabled source instance. Reuse the same existing OBS source in multiple scenes rather than duplicating it unnecessarily. No process-global network service. Start disconnected; a deliberate Connect/Disconnect control can initiate/end a session. Do not automatically reconnect after failure, nor silently connect to an address on every property update or scene activation. Persist endpoint and display preferences in OBS, not live connection/approval state. Decide whether to offer opt-in connect-on-load later.
- Initially keep an explicitly connected session alive even while the source is hidden, so switching scenes does not cause repeated approval or stale first frames; no texture updates while it is not rendered, and no rasterization work for unchanged display content. Stop on explicit disconnect, source destruction or OBS shutdown. Consider an opt-in visibility policy later only if needed.
- TCP is unencrypted; local approval is not cryptographic authentication. No new firewall rule, credentials, elevation requirement or internet-facing service for the plugin. Prefer loopback or trusted LAN. OBS itself need not run as administrator to receive the Remote connection; its capture permissions are an independent concern.

## Display contract and properties

Use OBS's normal source properties/settings, not a separate window. The first source can have a small group of endpoint and connection properties, followed by checkboxes deciding which rows/sections to show:

- Game/Controller acquisition state (Idle, Watching, Active).
- Operational Reflex mode and last successfully forwarded frame limit.
- Operational DLSS FG mode, multiplier and menu detection.
- Operational DXGI presentation policy and Synthetic FG Inputs state.
- Selected configured overrides (frame-limit policy/value, Boost, FG Off policy, multiplier, menu detection/resource retention, etc.) as separate optional rows. Additional supported configuration can be exposed if requested, without extending the wire protocol.
- Optionally capture mode or wrapped-function count, using existing fields. No large wrapped-function inventory popups or log viewer.

Use `obs_properties_add_text`, `obs_properties_add_int`, `obs_properties_add_bool`, `obs_properties_add_button` and optionally one color property for text. Supply `get_defaults`, `get_properties` and `update` callbacks. Keep initial defaults modest (e.g. Reflex and DLSS FG operational rows); final defaults, naming and spacing are designer decisions. Use ordinary OBS settings persistence for appearance and endpoint preferences. No custom renderer for properties and no font picker is required initially.

Preserve the distinction between **configuration** and **operational state**. In current v7 `Snapshot::texts` indices 0–5 are visible FPS edit text, Reflex, FG, Presentation, Synthetic FG and wrapped-count labels. The first is potentially an uncommitted edit; if displayed, label it as configured/editor value, not actual FPS. Shared choice and availability helpers resolve checkbox/radio states, indices and disabled/locked prerequisites; do not reimplement Controller policy or present an unavailable checked override as currently active. Operational labels retain the Controller's exact meaning: last successfully forwarded settings, not proof the driver is currently enforcing them. FG On is not proof frames are generated. Presentation policy is not proof of physical tearing or VRR. Do not infer FPS, frame pacing, native FG output or G-SYNC engagement from these fields. No new per-frame telemetry is requested.

Before first valid snapshot, display no presumed defaults. Use a small clear connection status (Disconnected, Connecting, Awaiting approval, Incompatible/failed as appropriate) or a blank transparent source with status in properties. On loss of connection, invalidate the current display; preferred initial behavior is to clear old operational rows or visibly mark them stale, never quietly present them as current. A fresh approved snapshot establishes the new baseline. Target exit with an approved connection is an ordinary Idle snapshot, not a disconnect. Remote access promotion/demotion alone should not change any visual content unless a specifically selected status row includes it.

Use a small embedded fixed-cell bitmap font, with original or appropriately licensed glyph data and notices. Start with ASCII for the known captions, labels and numbers; decode UTF-8 safely and use a bounded replacement glyph for unsupported characters. No font file, font discovery, FreeType, GDI+, runtime font rasterizer, outlines/shadows requiring extra passes, or external texture assets. A simple foreground color and transparent background are sufficient. Optional solid background can be generated in the bitmap if desired. Fixed columns, line heights and small padding make alignment deterministic; clip/truncate overlong rows (visibly where useful) and bound total dimensions. OBS supplies transform/scaling and blending. The source should render with stable dimensions while the content changes so text length does not cause the scene transform to jump.

## Native OBS integration

A native module is a DLL on Windows and a shared object on Linux. Use the public libobs C API from C++17, the module declaration/export macros (e.g. OBS_DECLARE_MODULE), and register one `obs_source_info` in `obs_module_load` using `obs_register_source`. Proposed stable source ID: `reflexprobe_state`; proposed display name: ReflexProbe. These names are provisional.

Register an `OBS_SOURCE_TYPE_INPUT` with `OBS_SOURCE_VIDEO`, no audio or asynchronous video output. Use `create`, `destroy`, `get_name`, `get_width`, `get_height`, `get_defaults`, `get_properties`, `update` and `video_render`. No need to install a main-render callback, separate display, filter, output or encoder. Avoid a video_tick callback unless a measured requirement appears. Verify exact callback/flag/effect contracts against the targeted OBS headers; do not depend on private internals. Use the ordinary source effect and `obs_source_draw` (or the appropriate documented sprite/effect path), respecting OBS's alpha and color-space conventions. Test transparency, source filters, scaling and HDR/SDR behavior before claiming compatibility.

The OBS graphics abstraction provides the backend; Windows normally uses D3D11, Linux OpenGL. Do not create our own D3D11/OpenGL device/context or call either API directly. OBS already owns the graphics device, scene and output.

## Threading and texture ownership

OBS plugins are ordinary native code; they may create a normal std::thread. There is no OBS thread-allocation request. libobs's graphics context can be owned by only one thread at a time. The `video_render` callback already has that context. The worker must never enter it or invoke GPU resource functions.

The design is intentionally **one worker, one CPU pixel buffer and one dynamic GPU texture per enabled source** (plus small connection/configuration/formatting state).

### Network and CPU-side work

- The worker owns Connection, Snapshot, last formatted selected rows, and CPU-side formatting/rasterization. No other thread accesses Connection directly; Start, Poll, Stop and Winsock initialization/cleanup have that same owner.
- Current Connection::Poll uses nonblocking socket calls, including connect polling with zero timeout. First cut: call it on the worker with an interruptible timed wait of about 50 ms, matching the existing Controller sampling cadence. Wake for configuration changes or shutdown. Do not BusyWait, Sleep(0), raise thread priority, or add per-video-frame network polls. A readiness-driven socket wait can replace the timed wait later if measurements justify a small reusable core change; no new cross-platform I/O framework.
- Settings callbacks publish a small copied configuration (endpoint, display mask/color/layout) to the worker, not a borrowed obs_data_t or UI pointer. A simple mutex/condition variable for infrequent administrative operations is fine, but **the OBS graphics/render path must never wait on that lock, the network, formatting or the worker**. Release administrative locks before OBS calls, socket operations, joins, or GPU updates.
- Only on a fresh valid snapshot, display preference change or connection status transition, project the selected rows and compare against the last desired display. Compare what will actually be visible, not the entire Snapshot or packet. A raw snapshot may change solely due to permission, hidden fields or Force Apply readiness; those changes must not trigger rasterization/upload. Heartbeats and unchanged connection polls do no text work. Use bounded formatting buffers/reuse storage where practical.
- Rasterize the whole small bitmap in system memory only when the selected, formatted content changes. Zero/clear the CPU bitmap including alpha, copy glyphs and align rows. No GPU round trips, texture mapping or per-glyph API calls on the worker. Prefer one preallocated capacity, chosen and bounded by the display format; avoid allocation on the steady-state render path. The existing Remote parser may allocate strings on new snapshots; do not promise global allocation-free networking.

### Single-buffer handoff (SPSC)

The already uploaded GPU texture is the currently displayed image. It remains available while the worker builds a replacement bitmap. A second GPU texture is not required for that distinction.

Use a small atomic ownership state, e.g. Free / Writing / Ready / Uploading, with release/acquire publication and one writer/one serialized graphics consumer. Not a seqlock over non-atomic pixels: the worker and upload must never access the same pixel memory for writing/reading simultaneously.

- Worker claims Free before writing. It may replace a not-yet-consumed Ready buffer only by atomically claiming that state before touching pixels. This lets newer updates supersede queued older ones even when the source is not currently drawn.
- Worker finishes the entire raster, attaches immutable metadata (generation, dimensions/pitch if needed), then release-publishes Ready.
- Render callback performs a cheap state check and only attempts Ready -> Uploading on a completed image. Acquire publication before reading pixels. If not ready or the claim fails, draw the previous texture without waiting, looping or taking a mutex.
- While Uploading, worker retains/coalesces the latest desired display in its own state and cannot modify pixels. Once upload returns, release Free. Worker retries pending content on its next normal wake if needed; no unbounded queue, spin, per-frame signal or discarded latest update.
- Associate frames with a configuration/connection generation. A stopped or replaced connection must not subsequently publish a live-looking old snapshot. Hide/suppress invalid content until the current status bitmap is ready, or visibly show stale. Render should draw only the current eligible generation. Use fixed-capacity buffer storage for initial layout choices; if resizing becomes necessary, coordinate resource replacement outside steady-state rendering so a published pointer cannot be freed under the consumer.
- No CPU buffer is simultaneously mapped GPU memory. CPU ownership ends after libobs has consumed the bytes in the upload call, not after a manual GPU fence.

### GPU-side work

Create one persistent texture (one mip level, no MSAA) in a valid OBS graphics context with `gs_texture_create(..., GS_BGRA, 1, ..., GS_DYNAMIC)` or corresponding agreed RGBA format. Match the CPU channel order and row pitch. Begin with transparent pixels; no uninitialized image. Create/destroy/recreate only on resource lifecycle or deliberate layout/capacity changes, not every text change. Restrict them to the graphics context by using appropriate callbacks or `obs_enter_graphics` / `obs_leave_graphics` for lifecycle work outside a context.

Conceptual regular render callback (not drop-in code; omitted effect/generation/creation/error handling):

```cpp
if (TryClaimReadyPixels()) {
    gs_texture_set_image(texture, pixels, pitch, false);
    ReleasePixelBuffer();
}
if (texture && DisplayGenerationIsValid())
    obs_source_draw(texture, 0, 0, width, height, false);
```

No additional graphics-context entry in video_render; it is already entered by OBS. Use an appropriate existing effect if the callback requires one. If source rendering is invoked more than once for different OBS views/transforms, a bitmap generation must be uploaded at most once. Every subsequent invocation draws the same texture until another completed generation arrives.

The void `gs_texture_set_image` convenience call does not expose upload success. If useful for diagnostics/retry, use the equivalent public `gs_texture_map` (returns bool), copy rows respecting both pitches, then `gs_texture_unmap`; retain previous display on a failed map and avoid retrying in a busy loop. Decide after the static source experiment. No explicit Flush, GPU fence/wait, readback, staging read, second GPU texture, persistent mapping from another thread, or vendor-specific backend interop in the first version.

**Lifetime:** on disconnect stop the worker's connection and invalidate the display. On destruction signal the worker, interrupt its timed wait, join before freeing source data/CPU storage or unloading module code, then release the texture in the OBS graphics context. Never join with graphics held by our code or while holding an administrative lock required by the worker; the worker never requires OBS graphics/UI access. A hide/show, update, stop or teardown callback may occur in different OBS contexts; synchronize administrative lifetime, ensure a source cannot launch duplicate workers, and verify host callback ordering with the selected OBS version. No detached threads, background callback referencing a freed source, or per-frame thread creation. Disconnected/absent source: no network worker activity; no work merely because the module was loaded. Only draw/ready-check on rendered sources.

## Why this approach: OBS's own text sources

These upstream implementations are references, not code to copy into ReflexProbe. Recheck against the release actually targeted.

- [Windows obs-text/GDI+ source](https://github.com/obsproject/obs-studio/blob/master/plugins/obs-text/gdiplus/obs-text.cpp): TextSource::RenderText measures text, allocates a 32-bit CPU pixel buffer, paints the bitmap with GDI+, then enters graphics. If dimensions differ (or no texture exists), it destroys/recreates a GS_DYNAMIC BGRA texture. Otherwise it calls gs_texture_set_image on the existing texture. TextSource::Render draws the texture with gs_draw_sprite. Update regenerates on settings changes. Tick checks file modification times at nominal one-second intervals in read-from-file mode and reloads/regenerates when needed. The rasterization is done before entering graphics in RenderText; file-mode work is synchronous in its tick callback. Our worker keeps acquisition and rasterization away from OBS's video callbacks, avoids recurring CPU buffer allocation and keeps texture dimensions stable.
- [FreeType source](https://github.com/obsproject/obs-studio/tree/master/plugins/text-freetype2): uses cached glyphs and textured geometry instead of a whole CPU text bitmap per update. An alternative if high-frequency text ever becomes a requirement. The fixed-cell, rarely changed ReflexProbe source does not need a glyph atlas cache or per-character geometry upload.
- [D3D11 texture creation](https://github.com/obsproject/obs-studio/blob/master/libobs-d3d11/d3d11-texture2d.cpp) and [texture map implementation](https://github.com/obsproject/obs-studio/blob/master/libobs-d3d11/d3d11-subsystem.cpp): GS_DYNAMIC maps to D3D11_USAGE_DYNAMIC and CPU write access; mapping uses D3D11_MAP_WRITE_DISCARD. Resource renaming can allow the driver to retain old backing memory for in-flight GPU work while supplying new writable storage. This is why one logical texture can suffice; neither explicit double buffering nor a guarantee of zero wait is implied. See [Microsoft dynamic resources](https://learn.microsoft.com/en-us/windows/win32/direct3d11/how-to--use-dynamic-resources).
- [OpenGL texture implementation](https://github.com/obsproject/obs-studio/blob/master/libobs-opengl/gl-texture2d.c) (also [OBS 30.2.3 source](https://sources.debian.org/src/obs-studio/30.2.3%2Bdfsg-3/libobs-opengl/gl-texture2d.c)): dynamic textures have a pixel unpack buffer; mapping and unmapping provide the upload path. The cited older implementation maps for writing, unmaps and submits the image. Actual backend/version behavior should be verified, not assumed identical to D3D11.
- [OBS graphics context](https://docs.obsproject.com/graphics), [Core Graphics API](https://docs.obsproject.com/reference-libobs-graphics-graphics), [Source API](https://docs.obsproject.com/reference-sources), [Module/plugin documentation](https://docs.obsproject.com/plugins), [OBS Text source documentation](https://obsproject.com/kb/text-sources).

Texture upload can still synchronize or stall on a driver/GPU. D3D11 WRITE_DISCARD is not a nonblocking promise, and the GL backend has its own synchronization behavior. A later implementation may profile map, copy and unmap individually; only consider a second texture or other scheduling after measuring a problem. The plugin does not introduce an explicit wait for the GPU. Worker separation removes network/CPU preparation from the render callback, not the cost of upload or GPU contention itself.

### Size and expected cost (illustrative, not a benchmark)

A 512 x 128 BGRA bitmap is 262,144 bytes (256 KiB) in RAM; one GPU texture has the same nominal image size before allocation alignment, driver backing/renaming, upload storage and bookkeeping. 10 updates/s would copy 2.5 MiB/s of pixels; 60 updates/s would copy 15 MiB/s. These figures are arithmetic, not measured bus traffic or timing, and the final dimensions should fit the selected content rather than pad to power-of-two sizes unnecessarily.

Normal work is one existing-source draw per render invocation, a ready-state check, the normal OBS composition/blending, and an independent low-frequency connection poll/heartbeat. The Controller's current snapshot sampling is nominally 50 ms and sends only changed state; the worker need not regenerate for every poll or every received snapshot. If selected configuration and operational labels remain constant for five hours, there should be no new pixel uploads during those five hours, absent a graphics lifecycle change. A smaller or narrower bitmap reduces upload cost and fragment work; don't use a full-screen transparent texture. No allocations, GPU commands or extra hooks are introduced inside the target process by the plugin; OBS's own GPU composition still shares system resources with the game when on the same machine.

## Build and packaging

Follow the existing repository style (see [Remote build instructions](../Remote/README.md)). Proposed paths:

- `OBS/` — compact C++17 source, pure display projection/bitmap helpers, embedded font data, CMakeLists.txt and a small test if warranted. Keep networking in Remote, not copied into OBS. Avoid a framework just to separate the renderer from the worker.
- `Projects/MSVC/ReflexProbeOBS/ReflexProbeOBS.sln` and .vcxproj — native checked-in Windows project, as for Controller and RPR; use shared RepositoryPaths.props and existing output layout. Version resource from Common/Version.h if applicable. Product/source naming and exact paths can be finalized when implementation starts.
- `ThirdParty/OBS/` — documentation or a pinned, explicitly provisioned development dependency if needed. Prefer a local installed/built matching libobs SDK and an ignored local property override; do not vendor all of OBS or Qt. Do not silently download/build OBS as part of ReflexProbe.

Windows: VS 2022/v143 x64, Debug and Release. Build only the native DLL (proposed `bin\x64\Release\ReflexProbeOBS.dll`); link to the installed OBS host's matching libobs import library and ws2_32 through shared core sources. Headers must include any generated OBS headers from the matching SDK. Allow an ignored `ReflexProbeOBS.local.props` or explicit `OBS_ROOT` for paths. Fail early with clear missing-development-files errors. No dependent FLTK, Qt, OBS frontend API, browser or NVIDIA SDK required. Try the existing static MSVC runtime preference if supported by the matching host/import libraries, but never mix heap ownership across the DLL boundary (OBS allocations freed by OBS APIs, our allocations freed by us). Match host/runtime requirements if a different CRT is necessary; verify /MT or /MD and Debug compatibility rather than mandate it blindly.

Linux: ordinary CMake + Ninja, C++17, native x86-64 toolchain, libobs development headers and matching shared library, Threads::Threads as needed. Build one MODULE library (`.so`, use OBS-compatible module name/prefix). Use PIC for any static core objects linked into it; compiling the same two connection/decoder translation units in the module is equally acceptable and avoids changing RPR's existing build solely for PIC. Prefer `find_package(libobs CONFIG REQUIRED)` / `OBS::libobs` where supplied by the SDK, or a small explicit dependency path fallback if the distro packaging needs it. Do not link a private copy of libobs into the plugin. No X11 or Wayland dependency introduced directly by the source. Reusing the existing portable compiler/runtime preferences is desirable where host-safe; a loadable shared object is not a fully static executable, and libobs ABI, libc/runtime version and distro packaging must be considered. Verify actual dependencies with ldd/readelf and dumpbin /dependents.

Illustrative commands, **not yet implemented or tested**:

```cmd
msbuild Projects\MSVC\ReflexProbeOBS\ReflexProbeOBS.sln /t:Build /p:Configuration=Release /p:Platform=x64
```

```sh
cmake -S OBS -B build-rpr-obs -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-rpr-obs
ctest --test-dir build-rpr-obs --output-on-failure
```

Use the [official OBS plugin template](https://github.com/obsproject/obs-plugintemplate) and [its CMake](https://github.com/obsproject/obs-plugintemplate/blob/master/CMakeLists.txt) as references for the required SDK, module ABI and install layout, not as a requirement to import CI, bootstrap scripts or the full template. Keep our usual local MSBuild/CMake/Ninja workflow; no Docker, mandatory CI, package manager service or new root build system. A standalone core-only test target should work without libobs (like RPR_BUILD_GUI=OFF). Existing default Controller/injected DLL and Remote builds must not require OBS or change their binary contents/versions just because the plugin exists.

Pick and record the first supported OBS version(s) before implementing; use the host version, generated headers and import library from a compatible build. Check which OBS release actually runs on the maintainer's Windows 10 installation; do not force an OS upgrade or assume latest OBS necessarily supports it. Start with native Linux OBS, not Flatpak packaging; a sandboxed installation may require its own paths/runtime compatibility. Verify module loading, exports and host ABI on both platforms. Do not claim universal cross-version or cross-distro compatibility.

Installation should be a standalone opt-in module archive with instructions for the OBS version's normal plugin directory/layout; do not overwrite OBS binaries, require elevation beyond install-directory permissions, or silently install with ReflexProbe. A module needs plugin data/locale files only if we actually choose to ship them; embed small assets. Keep existing release packaging unchanged until it makes sense to publish a separate artifact. Record module SHA-256 and supported OBS/protocol versions. ReflexProbe is 0BSD; OBS is GPLv2 (see [OBS Help FAQ](https://obsproject.com/help)). Use original implementation and licensed font data, preserve notices, and confirm applicable GPL-compatible plugin/source distribution obligations before public binary distribution. Do not relicense unrelated ReflexProbe components or copy OBS implementation code casually. Preserve the repository's AI disclosure.

## Validation / implementation sequence

1. **Static proof of concept:** register the input source and create a small transparent texture containing hardcoded bitmap text; draw it with normal OBS scene composition. Build/load on Windows and Linux, confirm transform, scaling, clipping, alpha, properties, multiple renders, removal and shutdown. Exercise a changed string through the same dynamic texture path and test unchanged text. No Remote changes required.
2. **Read-only live client:** plug in the existing core, numeric endpoint, explicit connection, worker and snapshot handoff. Add a minimal configurable row mask and simple status. Connect locally and from Linux, alongside the existing Remote client. Exercise approval, access demotion/promotion, waiting, target exit/relaunch, mismatched protocol, malformed/oversize messages, disconnect/listener stop, reconnect by explicit action. Verify only snapshot/heartbeat traffic is exchanged, no request, log or FG status subscription. Verify no work is added to game-side API paths.
3. **Resource/lifecycle testing:** rapid selected and unselected field changes, permission-only changes, hidden source, repeated scenes/views, simultaneous properties edits and network input, shutdown during connect or approval, source duplication/removal and failure. Unit-test pure projection, bounded text formatting/rasterization and generation/coalescing rules; test one-buffer ownership under contention (e.g. sanitizer on Linux headless tests). Record any allocations, upload counts and maximum bitmap size. Run existing Remote portable tests and Python inspector unchanged if its core is modified. No new thread or texture while the module is simply installed but unused.
4. **Profile locally:** compare (A) OBS with normal capture only, (B) OBS with its native Text source of similar dimensions, static and changing, (C) our source static and updated at controlled rates. Use identical game/settings/capture/encoder, preview state, resolution and output cadence. In development only, time CPU generation and graphics upload (and map/copy/unmap if necessary), count snapshots versus effective text changes and actual uploads. Track OBS rendering lag, skipped/missed frames, CPU and GPU usage, game frame times (PresentMon if useful), and refresh behavior. Compare distributions/spikes, not just average FPS; no timing/log instrumentation in the release hot path unless explicitly wanted. Validate create/destroy resource stability across repeated sessions. Record actual results separately from this plan.
5. **Polish and optional distribution:** final fields, defaults, font, sizing and module install instructions; verify host compatibility, licensing and artifact dependencies. No reason to expand scope until a useful working source exists.

Desired steady-state invariant: no rasterization, allocation in our render path, upload, network work on the render thread, nor synchronization wait added by us when the displayed state is unchanged. A change can incur one intentional small upload on the next suitable render. Actual timing/VRR impact is an empirical question, not a zero-overhead promise.

## Separate investigation: non-injected desktop overlays and VRR

The OBS source does not solve the live-game overlay problem; it avoids adding a new window to the game's presentation composition. This remains worthwhile for recording/streaming even if non-injected overlays never become dependable.

Prior maintainer observation: HWiNFO's non-injected OSD can disrupt G-SYNC on the gaming system. A [PresentMon issue #659](https://github.com/GameTechDev/PresentMon/issues/659) reports a similar maximum-refresh monitor OSD indication with its overlay enabled, followed by restoration when disabled. This is a report, not a universal VRR rule. The [PresentMon repository](https://github.com/GameTechDev/PresentMon) is useful for inspecting its DirectComposition, separate D3D11 device, composition swap-chain and UIAccess window path. Microsoft documents [DXGI flip model](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/for-best-performance--use-dxgi-flip-model): additional desktop content can change Independent Flip to composed presentation, or permit reverse composition/MPO to preserve an independent path. This makes composition/plane eligibility a plausible explanation for the observed VRR loss, not established causality on the maintainer's actual hardware/driver. A topmost window being non-injected does not imply it is free of presentation effects.

Independently test alternatives with/without each overlay on the same game, actual fullscreen/borderless/windowed mode, foreground focus, G-SYNC and VSync settings, HAGS/MPO as applicable, driver/OS, and monitor hardware refresh display. Compare PresentMon presentation modes and rendered/generated/displayed FPS when those metrics are available. Keep focus unchanged; observed FG suspension and G-SYNC disengagement on loss of focus can otherwise invalidate comparisons. A monitor OSD reading alone cannot reveal the internal presentation algorithm. Also test ordinary OBS capture/preview separately: our plugin introduces no new game overlay window but cannot guarantee OBS capture or preview itself never affects VRR or GPU scheduling.

If a genuinely suitable non-injected overlay mechanism is demonstrated later, it can become its own read-only Remote consumer and reuse the bounded display projection/bitmap work where useful. Do not introduce Windows overlay-specific APIs, UIAccess, global hooks, or presentation modifications into the OBS plugin in anticipation of that experiment.

**KISS:** The aim is a dumb, native, event-driven text source. The cleverness belongs in avoiding work, not in building a second renderer or control application.
