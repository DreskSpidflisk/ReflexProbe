# ReflexProbe

![ReflexProbe Controller](docs/images/ReflexProbe.3.png)

## Primer (non-AI)

Did you know that any game supporting NVIDIA DLSS Frame Generation also supports NVIDIA Reflex?

Did you know that NVIDIA Reflex actually has a built-in framerate limiter, that most games use (ignore No Man's Sky), and this author considers the best of all limiters (ignoring Indiana Jones and The Great Circle)?

Are you tired of having your games turn off framegen when their precious menus are displayed but they still render the game scene, costing you that GPU power and budget?

Are you tired of even having a game not supply the actual input data needed to support framegen?

Do you miss when interfaces were comprised of a sprawl inspired by days when Minesweeper was cutting edge UX design?

And finally, do you appreciate when a program attempts to require as few resources as possible and leaves your registry, disks and your personal stuff alone?

Maybe ReflexProbe is for you.

---

## What is ReflexProbe?

ReflexProbe is a Windows x64 tool for **observing and overriding NVIDIA Reflex and DLSS Frame Generation requests** made by games. A small Win32 controller and injected DLL report the game's **requested → forwarded** settings and API results, and optionally modify what is submitted to NVIDIA's runtime.

**AI disclosure:** ReflexProbe was developed with substantial AI assistance from ChatGPT and Claude. See [AI Disclosure](AI-DISCLOSURE.md) for details about the development process, human contributions, testing, and responsibility.

**Reflex probing** supports modern Streamline (2.x+), legacy Streamline 1.x, and native NVAPI D3D. It can override an explicit frame limit, force Reflex Boost, and optionally count or suppress application-level Reflex Sleep calls.

**DLSS Frame Generation probing** supports modern Streamline, including Multi Frame Generation (MFG). It can inspect FG configuration and optional state queries, override fixed 2X–6X multipliers and selected flags, and **force FG On when a game requests Off, or force FG Off**. The two On choices can wait for an established successful active configuration or try immediately. **Accepted calls are not proof of generated output:** Pragmata, Hogwarts Legacy, and Resident Evil Requiem continued FG with the ordinary Off override, but several other games did not.

**Synthetic FG Inputs** is an optional, supported D3D12 feature for maintaining frame generation through certain transitions where the game stops providing its native FG inputs. It is included in the normal build and selected by default when both Reflex and DLSS FG probing are enabled. DLSS FG probing itself starts disabled. Synthetic FG remains under development. Four reference games have been validated; compatibility and image quality are game-dependent.

**Experimental DXGI Presentation probing** observes swap-chain creation and Present/Present1 requests, with independent opt-in live SyncInterval and ALLOW_TEARING overrides. This is not Vulkan presentation interception or proof of physical tearing.

ReflexProbe has **no overlay and writes no capture data to disk**. Its results are game- and integration-dependent; see [Test Findings](docs/TestFindings.md) for measurements, successes, failures, and limitations, and [Architecture](docs/Architecture.md) for interception boundaries and invariants.

## ReflexProbe Remote

The optional native companion, ReflexProbe Remote (RPR), provides live
observation and authorized configuration control of the Windows controller
over IPv4 (including routed public addresses), using a numeric address or DNS
hostname. It displays operational state,
configuration, availability and the wrapped-function inventory independently
of the local capture log. Up to eight peers can connect; the operator
assigns each peer read-only or read-write access.

Remote support is compiled into the controller by default, but listening
is always off at startup. The controller project's **ReflexProbe Features**
property page exposes **Remote Support** as a local build preference
(validated on Visual Studio 2022 17.5.1); scripted builds can use
`/p:ReflexProbeRemote=false`. See [controller build](Remote/README.md#controller-build).
The controller does not depend on FLTK.

The Linux FLTK client has been tested with the Windows controller,
including extended Death Stranding 2 gameplay and live configuration edits.
The Windows x64 MSVC client has also been built and connected to the Windows
controller with read-write permission; the initial idle snapshot and settings
were displayed correctly. Starting with v1.2.0, the [release downloads](https://github.com/DreskSpidflisk/ReflexProbe/releases)
include a separate prebuilt Windows x64 Remote client. The Linux client is
available from source.

TCP is unencrypted; local approval is not cryptographic authentication.
Network security is the operator's responsibility; use a trusted network or
an appropriately restricted tunnel/firewall when connecting across the internet.
Target selection and
acquisition remain local. The Remote transport includes heartbeat
and opt-in live log delivery. The native client's Log tab subscribes to
new text and retains bounded local history across connections; Clear,
zoom, Word Wrap and Follow affect only the client. The maintainer reported that the corrected Windows graphical view remained
responsive during sustained Raw Debug, including while reading older text.
Version 1.4.0 uses Remote protocol v13 and Controller/DLL IPC 40.
Update the Controller, injected DLL and Remote together; v1.3.0
(Remote v6 / IPC 33) and older builds are incompatible.

See [Remote build and usage](Remote/README.md),
[engineering constraints and validation](Remote/Development.md), and
[remote protocol](Remote/Protocol.md).

## Why ReflexProbe exists

ReflexProbe initially was created to arbitrarily cap a games framerate after discovering that Reflex itself supported the ability.  Normally, a formula was recognized with **Reflex enabled, VSync on, and G-SYNC active** -  testing at 240 Hz revealed a repeatable difference between graphics APIs:

| Rendering API | Observed behavior at 240 Hz |
| --- | --- |
| D3D11 | Approximately **225 FPS** |
| D3D12 | Approximately **225 FPS** |
| Vulkan | Approximately **240 FPS**; no equivalent automatic below-refresh cap |

In these tests the games generally submitted a **zero** explicit Reflex frame interval. That means the D3D below-refresh behavior was not simply the game asking for 225 FPS. The empirical D3D rule fits `cap(R) ≈ 3600R / (3600 + R)`; it is an observation, **not** a claim about NVIDIA's internal implementation.

**VSync On is essential to the measured automatic below-refresh behavior; G-SYNC and Reflex alone are not sufficient.** October 23 D3D12/FG experiments deliberately disabled NVIDIA Control Panel VSync. With game `SyncInterval=0` and explicit Reflex `frameLimitUs=0`, Hogwarts exceeded **900 generated-inclusive FPS** and Witcher 3 Remastered exceeded **1,200**. In Hogwarts, forcing only the application-facing DXGI `SyncInterval=1` restored ~**225 FPS at 240 Hz**, despite NvCPL VSync staying Off. **Dawnwalker and Satisfactory** independently reproduced the same ~225 FPS result after forcing SyncInterval 1 while reporting FG `VSyncAvailable=No`. These experiments do not expose NVIDIA's internal pacing algorithm; see [DXGI findings](docs/TestFindings.md#live-dxgi-vsync-and-presentation-experiments-october-2223-2026).

The original question was: **what Reflex settings does a game submit, and what happens if we change them?** ReflexProbe intercepts that boundary. Vulkan's lack of the same *automatic* cap does **not** mean it cannot honor an *explicit* Reflex limit; DOOM: The Dark Ages does. The same approach now asks whether overriding a game's DLSS FG Off request actually keeps generation running.

Full measurements, exceptions, and per-game evidence: **[Test findings](docs/TestFindings.md)**.

## What about anti-cheat?  (non-AI)

ReflexProbe performs your traditional DLL injection into a process, whether you Launch it directly from ReflexProbe or "Watch" for a process (including full executable path) that it then detects ASAP and injects into.  The exact functions that are wrapped are available in a dropdown aptly named "Functions Wrapped."  Aside from DXGI support, all of these functions are either NVAPI or Streamline related.  In particular, they concern Reflex and Frame Generation functions.

Naturally, any anti-cheat can take issue with process injection, akin to a projects such as ReShade or Special K or anything.  Even if they do not take issue with that, they may not like the wrapping of some of these functions.  The author wishes he could clarify if anti-cheat ultimately cares, but aside from some tests with Valve's Deadlock, which so far have not revealed any problems over about 4 months, nothing is guaranteed.  Use it as you would any non-whitelisted injector.  OBS Game Capture still uses an injected library, though that is whitelisted, as an example of something you might use commonly that has been pretty successful with anti-cheat.  Ultimately, use it with what you are comfortable with, and feel free to report your findings, including the game / product, the anti-cheat you know to be used, the period of time, and what your results were.

## But IS this cheating?  (non-AI)

In good faith, no, I would not consider ReflexProbe's functionality cheating.  If someone benefits from the extra fluidity of consistent Frame Generation, something ReflexProbe can offer, and is not as negatively affected by the lag that comes with the Frame Generation algorithms used, you could argue they are benefiting.  Setting an arbitrary framerate limit is probably not cheating, and any modern GPU can do that through their control panel, though my findings tend to favor the responsiveness of doing it through Reflex.  Otherwise, the standard fair of options differing between PC gamers apply - resolution, native framerate, input devices, audio fidelity, OS configuration / stability, they all still matter which is why the author's argument is that ReflexProbe in good faith is not cheating.

## Features

### Acquisition and diagnostics

| Capability | Behavior |
| --- | --- |
| **Select probes** | Reflex starts enabled; DLSS FG and DXGI Presentation start disabled. Select any combination before acquisition; probe selection is fixed for that target. |
| **Acquisition** | **Launch + Inject**, exact-path **Watch + Inject** for launcher-driven games, with **Attach** planned (not currently exposed). |
| **Capture modes** | **State changes** uses `+ new state` and `- repeated calls for preceding state` markers and numbered-call references. **Raw debug** retains the last **131,072** raw events in RAM. **Bootstrap Only** retains initialization, capture-mode changes and termination messages while skipping runtime diagnostic history. Operational status labels remain active in every mode. Reflex, FG SetOptions, FG GetState and DXGI histories remain distinct. |
| **Diagnostics** | Original **requested → forwarded** values, results, module/backend information, repeated-call and Sleep-count references, build timestamps, protocol tag, and EXE/DLL SHA-256 hashes. |
| **Live override controls** | Reflex frame-limit/Boost, FG Auto/Off/multiplier/menu/retention, and DXGI SyncInterval/ALLOW_TEARING policies can change live; selected interception options are acquisition-time only. |

### Status text zoom

Hold Ctrl and scroll the mouse wheel over the Status / API requests log to adjust its font in 10-percentage-point steps (70%–200%). Select any of the same percentages from the zoom dropdown, including 100% (13-pixel Go Mono) to restore the default. Ctrl+wheel and the dropdown stay synchronized. The regular Go Mono 2.010 font is embedded in the controller and registered privately in memory; no installation or additional runtime files are required. If font registration or initial face selection fails, the original Windows fixed-pitch stock font is used instead. GDI rounds requested font sizes to whole pixels. The zoom selection lasts for the current controller session, including capture mode, Clear and Word Wrap changes. No global hotkey or capture setting is involved.

**Follow** defaults on. Scroll away from the newest output or interact with
the log text to pause following while new diagnostics continue to arrive.
The view retains its place and selection until older history is discarded.
Check Follow, press Ctrl+End in the log, or scroll down to the bottom without
a selection to resume; explicitly enabling Follow clears the selection.
Zoom, Word Wrap and resizing preserve the paused position where possible.
Clear (idle only) restores the startup banner and enables Follow again.
Follow is a local presentation preference, not a capture or Remote setting.

Go Mono is distributed under its [BSD license](Controller/Fonts/Go-Mono-LICENSE.txt), included unmodified from [upstream Go fonts 2.010](https://github.com/golang/image/tree/41969df76e82aeec85fa3821b1e24955ea993001/font/gofont/ttfs). The full notice is also embedded in ReflexProbe.exe and available via **Go Mono license...** in the title-bar system menu.

### Hotkeys

Hotkeys remain temporarily disabled and hidden. Their existing implementation is retained for future configuration; the Remote client does not display or control them.

### NVIDIA Reflex probing

| Capability | Behavior |
| --- | --- |
| **Reflex observation** | Original and forwarded **Off / On / On + Boost** settings through modern Streamline, legacy Streamline 1.x, and native NVAPI D3D. |
| **Frame-limit override** | Checked by default. Select a refresh-rate preset or **Custom** FPS via `frameLimitUs` or NVAPI `minimumIntervalUs`; custom **0** forces no explicit interval. The configured limit can remain effective even when Reflex Low Latency is Off. |
| **Force Boost** | Checked by default. Forward ordinary **On** as **On + Boost**; preserve Off and already-Boosted requests. |
| **Force Apply** | For games that send Reflex settings only when their own menu changes. The button beside **Enable Reflex Probing** becomes available after a 250 ms unapplied change to the frame-limit or Force Boost policy, provided a replayable native request was observed. It repeats that request once with the current overrides from a short-lived thread; no thread exists otherwise. Modern `slReflexSetOptions` version 1 (no extension structures) and native `NvAPI_D3D_SetSleepMode` version 1 (44 bytes, recognized flags; original alignment and reserved bytes preserved verbatim). Streamline 1.x is not supported for Force Apply. If the saved request changed or could not be copied coherently, nothing is sent. Native calls never wait for the replay. Experimental: Streamline documents its setter as not thread safe; NVAPI setter thread safety is unverified. Overlapping calls, device recreation and shutdown are not serialized. The borrowed NVAPI device pointer is not retained with a COM reference. The result is logged even in Bootstrap Only. Streamline success does not prove driver acceptance; verify actual frame rate for both backends. Also available in Remote for read-write peers; the Controller supplies the button availability and rechecks it when pressed. |
| **Reflex Sleep Calls** | Independent **Count** and experimental **Suppress** checkboxes, both off by default. Select either before acquisition to install the existing Sleep wrappers for Streamline 2.x and native NVAPI D3D; both policies can then be toggled locally or by an approved read-write Remote peer. With neither selected at acquisition Sleep is untouched. Suppress returns success without invoking the original Sleep; Count records only counted calls and distinguishes forwarded from suppressed in State Changes and Raw Debug. Bootstrap Only keeps initialization and policy-change messages without runtime capture history. No new threads, locks, or replacement limiter. Suppression may affect pacing, latency, or FG and does not guarantee that existing explicit/automatic caps disappear. **Not implemented for Streamline 1.x.** |
| **Reflex status label** | Displays the last successfully forwarded mode and frame limit. Editing an override does not update the label until a settings call succeeds. |

### DLSS Frame Generation probing

| Capability | Behavior |
| --- | --- |
| **FG SetOptions** | Observe `slDLSSGSetOptions` original/forwarded mode, frame count, multiplier, flags, and result. Independent of Reflex probing. |
| **Force Apply (experimental)** | The local button beside **Enable DLSS Frame Generation Probing** repeats the last accepted replayable game request once on its original viewport, applying the current overrides. Available only after a change remains pending and the game stops submitting settings for 250 ms; games submitting continuously normally need no action. Modern Streamline DLSSGOptions versions 1–5, recognized mode and exact structure type, no extension chain. Preserves the original callback and versioned fields. A newer completed game call or changed policy cancels the action before submission. The result is logged even in Bootstrap Only; successful submission updates the operational label but is not proof of generated output. No new game-side polling or hooks. Experimental: the setter is not thread safe; concurrent game calls, Present, feature unload and shutdown are not serialized. Does not update native Off history or drive Synthetic FG notifications. Also available in Remote for approved read-write peers, with the same Controller-owned readiness and one-shot action as the local button. |
| **Probe GetState** | Optional acquisition-time interception of `slDLSSGGetState` for capability/status and frame-presentation telemetry. Off by default; when off the genuine function pointer is preserved. |
| **Force Auto to On** | Checked by default; forward an `Auto` request as `On` when FG probing is enabled. |
| **Override FG Mode** | **On (After Success)** (default), **On (Always)**, or **Off**. The checkbox starts checked; FG probing itself is off by default. [Mode and history rules below](#fg-off-override). |
| **Override FG multiplier** | Fixed **2X–6X** (generated count 1–5); the override takes precedence over the game's or stored count. Checkbox off and choice **2X** by default. Does not independently enable FG or change Dynamic mode. 5X/6X overrides require a verified Streamline 2.x interposer at least 2.11.1. Older or unverified versions disable those choices and normalize a selected higher multiplier to 4X without unchecking the override. |
| **Override menu detection** | Force fullscreen-menu-detection flag **0x10**; the checkbox starts checked with **Off** selected (applies only with FG probing enabled). |
| **Override FG resource retention** | Force flag **0x08**; the checkbox starts checked with **On** selected (applies only with FG probing enabled). Other flag bits are preserved. |
| **Synthetic FG Inputs** | Optional acquisition-time D3D12 continuity feature; checked by default, inactive until Reflex and FG probing are both enabled. Requires an On mode override, which defaults to On (After Success). |
| **Trace FG Inputs** | Independent opt-in native input metadata and read-only DLSS SR observation; tracing itself does not submit synthetic inputs. |
| **FG Input Status** | Independent off-by-default acquisition-time diagnostic, available with or without Synthetic FG. Observes scalar game/effective FG input submissions without trace events. The FG Inputs tab in both the Controller and Remote displays the structured state. |
| **Detailed FG Log** | Compact or full SetOptions presentation in State changes mode; Raw debug is always detailed. GetState comparison excludes transient presentation counts. |
| **FG status label** | Displays the last **successfully forwarded** FG mode, multiplier and menu flag; failed SetOptions calls and GetState calls do not change it. |
| **Wrapped function inventory** | Click the Functions Wrapped button beside Status / API Requests to list distinct API identities successfully wrapped during this target session (including resolvers). Not a count of calls or individual patch sites. |

Before interposer discovery, all multiplier choices are selectable; any requested 5X/6X override is provisionally forwarded as 4X. This is a software version gate, not a GPU capability check. Native game multipliers are unchanged.

FG probing starts disabled; its preselected overrides apply only when the probe is enabled. Unknown future options structure versions pass through unchanged. Setter `result=0` indicates the forwarded API request was accepted, **not** that frames were actually generated.

### Synthetic FG Inputs

Included in the normal build and available directly from the controller, without additional files, environment-variable configuration or a separate experimental build. Synthetic FG Inputs is preselected, not a requirement for ordinary Reflex or DLSS FG probing. Uncheck it before acquisition to use ordinary FG probing alone.

- Both Reflex and DLSS FG probing are required. The Synthetic FG checkbox retains its selected or deselected preference while either prerequisite is disabled; it cannot activate without both. Selection is locked for the acquisition. Override FG Mode is automatically checked and locked while Synthetic FG is effectively selected. Only the two On choices are available; selecting Synthetic with Off already selected resets it to On (After Success). Deselecting Synthetic or disabling a prerequisite restores the prior standalone checkbox preference and makes Off available again without selecting it.
- Native FG and Reflex activation must first be established. The feature also retains the game's own successfully established Reflex mode during subsequent Off requests. It does not independently activate a game that has never enabled FG or Reflex.
- Trace FG Inputs and GetState observation are optional, not prerequisites. Operational status is reported independently of native input tracing.
- Current scope is D3D12 modern Streamline integrations. Stable input dimensions and formats are expected; dynamic resolution or live DLSS quality changes can make the feature incompatible. Initial menus before native activation, loading and unload transitions are not guaranteed.
- Synthetic inputs intentionally do not reproduce the game's true scene motion and depth. Smearing, interpolation artifacts, heavier mouse response and other quality compromises may occur; using the feature is the user's choice.

The status label distinguishes Disabled, Waiting, Learning, Ready, Active, Incompatible, Suspended, Faulted, Unloaded and Not in DLL. Waiting means a native baseline has not been established; Ready indicates native operation has established the baseline; Active reports intervention, not independently measured generated output.

**Validated on .98 (protocol 32), December 11, 2026:** Cyberpunk 2077, The Witcher 3 Enhanced, Deadzone: Rogue and Death Stranding 2. See [current test findings](docs/TestFindings.md#synthetic-fg-inputs-validation-december-11-2026) for outcomes and limitations, and [isolation architecture](docs/SyntheticFgIsolation.md) for the optional subsystem boundary. Earlier experiments and their failures remain preserved in [historical findings](docs/ExperimentalFgInputs.md) and the [source archive](Quarantine/SyntheticFgInputs/README.md).

**RR validation on .116 (protocol 40):** [The Witcher 3](docs/TestFindings.md#the-witcher-3-remastered-gog--d3d12--proprietary-engine) and [Cyberpunk 2077](docs/TestFindings.md#cyberpunk-2077-gog--d3d12--proprietary-engine) retained Synthetic continuity with RR enabled and during live RR changes.

### FG Input Status

Select FG Input Status before Launch or Watch, independently of Synthetic FG
and Trace FG Inputs. It works in Bootstrap Only. Open **FG Inputs** beside
**Status / API Requests** in the Controller, or beside **Configuration** and
**Log** in Remote. The compact table shows each observed viewport, common
constants and 15 resource rows (including seven Ray Reconstruction inputs)
with Game and Effective columns. Unobserved inputs remain Unknown; scroll
to see every row. Legacy tags
are displayed separately from frame-correlated tags. Check **Detailed FG
Inputs** above the table for process-wide frame token acquisition, FG
SetOptions association and declared resource lifetimes. This is a local
presentation preference (off by default), not a capture or Remote setting.
The normal log continues accumulating while the table is visible. Remote
subscribes when its FG Inputs tab is first opened during a connection;
the view clears when that connection ends.

For machine-readable observations, start the Remote listener (loopback is
sufficient) and run:

```bat
python Remote\inspect_state.py --fg-input-status
```

The inspector prints configuration snapshots and separate FG input reports.
Inputs can be unknown, game-provided, observed without a native resource
pointer, synthetic, or (for backbuffer) tagged without a pointer. A stale
flag indicates older evidence, not necessarily an unavailable resource.
Explicit-frame resource submissions and legacy tags are separate; constants
are correlated with explicit frames when possible and frame token acquisition
is process-wide. No automatic inference of HUD correctness, latency, GPU
resource validity or generated output is made. Leave the checkbox unchecked
to avoid diagnostic bookkeeping. See [state contract](docs/FgInputStatus.md).
Controller, injected DLL and Remote must be matching builds (IPC 40 / Remote v13).

### Experimental DXGI Presentation probing

An acquisition-time checkbox enables DXGI factory/swap-chain, Present/Present1 and ResizeBuffers observation. Two independent live overrides are **unchecked by default**: SyncInterval dropdown 0–4 (initial selection 0) and ALLOW_TEARING Off/On (initial selection Off). Unchecked forwards the game request. Forcing a nonzero SyncInterval clears the incompatible tearing bit; Force On skips ineligible chains rather than changing swap-chain creation.

DXGI's ALLOW_TEARING (0x200) needs an eligible swap chain created with flag 0x800, cannot be used in exclusive fullscreen, and **does not prove actual tearing** or override driver synchronization. The presentation status label shows the last successful *forwarded* `SyncInterval` and human-readable **Allow Tearing: On/Off**, with numeric caching to avoid redundant GUI updates. The window title is static and includes the product version (for example, **ReflexProbe - v1.0.0**); prior live Reflex/FPS title updates and their buffers remain removed. Vulkan presentation is separate and not implemented. See [architecture invariants](docs/Architecture.md#feature-gates-and-non-regression-invariants).

<a id="fg-off-override"></a>

### FG mode override

**On (After Success)** waits for a successful active SetOptions call on the same viewport. **On (Always)** can also force the **first** eligible Off request to On using the game's current frame count (even zero), subject to the independent multiplier override. A successful first forced Off → On can establish history.

Once history exists, **both On choices reuse the last successful active configuration** for subsequent Off requests. Successful native Auto/On calls refresh it; later Off calls and failed calls do not. History remembers the **game's original mode and `numFramesToGenerate`**, including zero, rather than the override's selected multiplier. Other enabled overrides take precedence on forwarding; the On override has **no fallback multiplier or retry**. Synthetic FG Inputs is a separate optional feature.

**Off** forwards recognized modes as actual FG Off, preserving the original generated-frame count. It takes precedence over Auto-to-On and multiplier overrides, which are temporarily disabled without losing their selections. Menu detection and resource retention remain independent. Unchecking Override FG Mode restores normal game mode handling; selecting either On choice restores the saved Auto/multiplier settings. Both local and approved read-write Remote edits apply on the next game setter (or FG Force Apply when eligible).

The ordinary Off override is **not a universal menu workaround**: [Pragmata](docs/TestFindings.md#pragmata-steam--d3d12--re-engine), [Hogwarts Legacy](docs/TestFindings.md#hogwarts-legacy-steam--d3d12--ue4), and [Resident Evil Requiem](docs/TestFindings.md#resident-evil-requiem-steam--d3d12--re-engine) kept FG running with Off overridden in the tested transitions, whereas [other games did not](docs/TestFindings.md#fg-off-override-cross-title-outcomes). NVIDIA [documents](https://github.com/NVIDIA-RTX/Streamline/blob/main/docs/ProgrammingGuideDLSS_G.md#64-disabling-frame-generation) that disabling FG can release resources; ReflexProbe does **not** intercept `slFreeResources()`. See [resource-retention and memory caveats](docs/TestFindings.md#fg-resource-retention-and-its-limits).

## Requirements and building

- Visual Studio 2022 with the **v143** toolset and Windows 10 SDK
- x64 Windows target
- Administrator privileges are required for the Controller. `ReflexProbe.exe` requests elevation at startup through its embedded UAC manifest. ReflexProbe Remote does not require elevation.
- `STREAMLINE_SDK` environment variable pointing at an NVIDIA Streamline SDK root with `include\sl_reflex.h` and `include\sl_dlss_g.h` (this build uses the newer FG option/state fields through options v5 and state v4)
- Streamline SDK **2.14.1** is the version used for the official binary distribution.
- Running the prebuilt binaries requires the Microsoft Visual C++ x64 Redistributable (2015–2022). The Streamline SDK is required only when building from source.

Open [`Projects/MSVC/ReflexProbe/ReflexProbe.sln`](Projects/MSVC/ReflexProbe/ReflexProbe.sln)
and build **Release x64** (or **Debug x64** for development).
Command-line MSBuild defaults to Release x64 through `Projects/MSVC/Directory.Build.rsp`.
In Visual Studio, select Release x64 if the IDE has remembered a different active configuration. Both projects treat warning-level-4 compiler warnings as errors. Output is placed in the repository's `bin\x64\Debug\` or `bin\x64\Release\`.
The separate RPR client solution is documented in the [Remote build guide](Remote/README.md#build-the-windows-x64-client-with-msvc); it is not part of the controller solution. For binary distribution, see the [v1.4.0 release notes](docs/releases/v1.4.0.md) and [local packaging instructions](Projects/MSVC/Release.md).

For a release, update the three product-version components in `Common/Version.h`. All three Windows binaries (controller, DLL and Remote client) receive native Windows version resources at build time; the Controller and Remote window titles (Windows and Linux for Remote) and the Controller startup banner use the same compiled-in version. Product versioning is independent of the shared-memory and Remote protocols, source tag, build timestamps and binary hashes.

| Location | Purpose |
| --- | --- |
| `Controller/` | Win32 UI, process acquisition/injection, capture, and status reporting |
| `Injected/ReflexProbe64.cpp` | In-process Reflex and DLSS FG interception |
| `Injected/SyntheticFg/` | Optional Synthetic FG module included in the normal DLL build |
| `Experiments/SyntheticFgD3D12/` | Independent historical D3D12 resource test; excluded from default build |
| `Common/Protocol.h` | Shared-memory event and policy protocol |
| `Common/RemoteProtocol.h`, `Common/RemoteSettings.h` | Independent Remote protocol and setting messages |
| `Controller/RemoteListener.*`, `Controller/ControllerView.*` | Remote transport and authoritative controller state |
| `Remote/` | Native companion source, portable CMake build, tests and documentation |
| `Projects/MSVC/ReflexProbe/` | Native controller, DLL and opt-in experiment solution/project files |
| `Projects/MSVC/ReflexProbeRemote/` | Separate native client solution/project files; requires FLTK |
| `Projects/MSVC/RepositoryPaths.props` | Shared MSVC repository-relative output and intermediate paths |
| `ThirdParty/FLTK/` | Pinned FLTK source archive and provenance for both client platforms |
| `Common/Version.h` | Manually maintained product version, shared by all Windows binary version resources |

## Usage

1. Start `ReflexProbe.exe`, approve the Windows elevation prompt if shown, and select the **actual x64 game executable**, not a launcher wrapper.
2. Enable **Reflex probing**, **DLSS Frame Generation probing**, **DXGI Presentation probing**, or any selected combination. Configure the desired overrides and optional Sleep counting/suppression / FG GetState interception. Reflex probing, its explicit limit and Force Boost start enabled. FG and DXGI probing start disabled; enabling FG probing activates the selected default policies (Auto to On, mode override **On (After Success)**, menu detection Off and resource retention On). FG multiplier and DXGI overrides start unchecked. Synthetic FG Inputs starts checked but remains inactive until both Reflex and FG probing are enabled; it can be unchecked before acquisition.
3. Use **Launch + Inject** or **Watch + Inject**. Watch is usually best for launcher-driven games or startup-only setters. Probe selection, whether Sleep wrapping is installed, FG GetState, Trace FG Inputs, FG Input Status and Synthetic FG Inputs are locked for the acquisition; Sleep Count/Suppress are live only if wrapping was requested before acquisition; applicable override policies can change live and affect the next game SetOptions call.
4. Observe the **requested → forwarded** values and API result codes. **State changes** is the compact default; **Raw debug** records each event in a bounded RAM ring. **Bootstrap Only** skips controller-side runtime diagnostic processing while retaining initialization/discovery messages, mode-change markers and target exit reporting. Probe operation, live policies, status labels and Functions Wrapped remain available. Existing visible history is retained; entering Bootstrap Only finalizes pending State changes summaries, and leaving starts fresh diagnostic intervals (no reconstruction of the gap). Existing raw data is retained until a new Raw Debug capture or Clear. Event transport and the 50 ms polling interval are unchanged. **Clear**, available while idle, resets the visible history, frees raw capture, and reprints startup diagnostics without disk logging.

The Controller requires elevation regardless of which probes are enabled, so it can access elevated game processes. **Launch + Inject** launches the game with the Controller’s elevated security context; **Watch + Inject** does not change the privileges of a game launched separately. Administrator privileges do not bypass protected-process restrictions.

Refresh-rate presets use the empirically observed NVIDIA under-refresh formula `frameLimitUs = round(1,000,000 / Hz + 1,000,000 / 3600)` (240 Hz → 4444 µs). The initial preset is the current configured refresh rate of the controller's monitor (165 Hz fallback); detection runs once at startup. The FPS field displays the effective target and is editable only in **Custom** mode, which preserves the last custom entry. Custom targets retain `frameLimitUs = round(1,000,000 / FPS)` (165 FPS → 6061 µs); custom **0** forces zero. A successful setter does not necessarily govern presentation.

## Observed behavior

- **Explicit Reflex limits and VSync-associated caps are different:** God of War, Shadow Warrior 3, and Hogwarts Legacy honored explicit limits even with Reflex Off and no observed Sleep calls. Separately, Reflex + G-SYNC + effective VSync repeatedly produced an automatic ~225 FPS ceiling at 240 Hz; disabling VSync permitted output above refresh. Satisfactory also submitted a hidden 16,666 µs (~60 FPS) menu limit.
- **DXGI overrides expose the application/driver distinction:** Hogwarts Legacy, Dawnwalker, Satisfactory, and The Talos Principle 2 responded to forced `SyncInterval=1` with ~225 FPS, even where FG GetState reported `VSyncAvailable=No` on its queried viewport. Talos 2 and The Witcher 3 Remastered independently expose working *in-game* VSync with FG. Driver-forced VSync need not appear as `SyncInterval=1` at the application-facing interception.
- **FG continuation depends on the title and the transition:** Pragmata, Hogwarts Legacy, Resident Evil Requiem, and No Man's Sky kept generation working when requested Off was forwarded as On in their tested scenarios. Other titles did not; an accepted setter alone proves neither generation nor scanout.
- **Synthetic FG is separate from the ordinary Off override:** all four reference D3D12 titles were validated on .98, with limitations on native activation, transitions and image quality. See [Synthetic FG validation](docs/TestFindings.md#synthetic-fg-inputs-validation-december-11-2026).
- **Native FG-On policies are distinct from successful overrides:** Dawnwalker, Spider-Man 2, and Hellraiser: Revival provided sessions without menu-related Off requests. Earlier Talos 2 menu runs likewise kept FG active natively, but a later override-enabled session captured Off requests; its precise native stopping behavior in those intervals was **not measured**.
- **Presentation probing is observational unless independently enabled overrides are selected:** compatible Reflex+DXGI tests succeeded on native NVAPI D3D11 (God of War and Shadow Warrior 3), SL1 Requiem D3D12, and modern Streamline D3D12. No general GPU queue or physical-tearing claim follows from successful Present interception.

Details and limitations: [automatic capping / DXGI experiments](docs/TestFindings.md#live-dxgi-vsync-and-presentation-experiments-october-2223-2026), [FG Off cross-title outcomes](docs/TestFindings.md#fg-off-override-cross-title-outcomes), [per-game evidence](docs/TestFindings.md#per-game-results), and [remaining questions](docs/TestFindings.md#remaining-experimental-questions).

## Tested games and findings

ReflexProbe has been tested across **D3D11, D3D12, and Vulkan** titles using modern Streamline, legacy Streamline 1.x, and native NVAPI Reflex. Outcomes vary by game build and interception surface; successful calls alone do not guarantee frame limiting, Frame Generation, or latency improvements.

The **maintained per-game list**, with distributions, rendering APIs, engines, measured observations, failures and qualifications, is in **[Test Findings — Per-game results](docs/TestFindings.md#per-game-results)**. For comparison of FG menu behavior, see [FG Off override — cross-title outcomes](docs/TestFindings.md#fg-off-override-cross-title-outcomes).

## Interception architecture

Read [Architecture](docs/Architecture.md) before changing discovery or capture: an enabled DXGI probe must not silently expand an already-selected Reflex interception path.

**Modern Streamline:** intercept normal `slGetFeatureFunction` imports and selected `GetProcAddress` IAT lookups in loaded non-system modules, then wrap selected Reflex functions (`slReflexSetOptions`, optional `slReflexSleep` counting/suppression) and/or DLSS FG functions (`slDLSSGSetOptions`, optionally `slDLSSGGetState`). Without FG overrides, SetOptions forwards unchanged. With overrides, it copies only recognized-version caller fields, changes the selected mode/flag bits, forwards the modified structure, and logs both original and forwarded values. With GetState interception disabled, the original function pointer is returned without a wrapper. The scan preserves Streamline's legacy gateway and skips already-hooked resolver slots.

**Legacy Streamline 1.x:** intercept the `sl.reflex.dll` plugin gateway `slGetPluginFunction("slSetConstants")`, with an older `slSetFeatureConstants` fallback. Its Sleep path is not currently counted.

**DXGI Presentation:** only when selected, intercept eligible game-local DXGI modules and swap chains. Presentation-only runs do not wrap Streamline resolvers. A combined run continues DXGI discovery without selecting a second native NVAPI Reflex path merely because the worker stays active. DXGI discovery is a **separate second pass**, absent when Presentation is unchecked. Its game-local provider filter remains independent of the restored pre-DXGI shared Reflex/FG resolver filter.

**Native NVAPI D3D:** intercept the `nvapi_QueryInterface` / direct `NvAPI_D3D_SetSleepMode` resolution seam; optionally count or suppress `NvAPI_D3D_Sleep`. This does not patch code inside `nvapi64.dll`.

The project uses API-boundary pointer substitution rather than an active generic detour library. See **[Test findings: Resolver discovery and regression](docs/TestFindings.md#resolver-discovery-and-regression)** for the observed caller-module differences and regressions.

## Compatibility, limitations, and next steps

ReflexProbe is **x64-only**. It makes no distinction between offline and online games, DRM-free and DRM-protected releases, or targets with and without anti-cheat. Whether injection and API interception work depends on the particular game's integration and protections; DRM and anti-cheat implementations vary, may interfere with these techniques, and may impose restrictions or consequences for using injected software. ReflexProbe is provided **as-is**, without any compatibility guarantee. Users decide where and how to use it.

Native Vulkan `VK_NV_low_latency2` interception and Streamline 1.x Sleep counting/suppression are **not yet implemented**. **Attach (in progress)** is not available in the current interface; its existing late-acquisition implementation is retained for future work and cannot recover previously issued calls or already-cached pointers. The visible Win32 log is bounded, and successful Reflex settings interception does not prove an effective presentation cap.

Modern Streamline FG probing uses the existing module-wide resolver and can be selected without Reflex probing. State changes uses separate Reflex, FG SetOptions and FG GetState histories, keyed by viewport for FG. GetState comparisons use persistent returned fields and omit transient per-call presentation counts; Raw debug retains those values.

**FG presentation filtering:** Compact State changes mode still compares the complete captured FG state, suppressing changes only to fields hidden from the compact view. Repetition summaries reference the previous displayed API call number (plus viewport for FG), not necessarily identical full states throughout. Changing detailed FG display while running flushes pending counts and prints a snapshot without issuing another Streamline call.

Why the ordinary FG Off override succeeds in Pragmata, Hogwarts Legacy, and Resident Evil Requiem but fails in other integrations remains an open question. The supported Synthetic FG feature addresses selected continuity failures, without establishing universal compatibility or explaining NVIDIA's internal behavior. **The Last of Us Part II Remastered is scene-dependent:** it works in paused gameplay menus but does not keep FG running during loading. Spider-Man 2, Dawnwalker, and The Talos Principle 2 keep FG enabled without menu-related Off requests; the resource-lifecycle and presentation interactions beyond accepted API calls remain open. See [Test Findings](docs/TestFindings.md).
