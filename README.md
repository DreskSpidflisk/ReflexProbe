# ReflexProbe

ReflexProbe is a Windows x64 tool for **observing and overriding NVIDIA Reflex and DLSS Frame Generation requests** made by games. A small Win32 controller and injected DLL report the game's **requested → forwarded** settings and API results, and optionally modify what is submitted to NVIDIA's runtime.

**Reflex probing** supports modern Streamline (2.x+), legacy Streamline 1.x, and native NVAPI D3D. It can override an explicit frame limit, force Reflex Boost, and optionally count application-level Reflex Sleep calls.

**DLSS Frame Generation probing** supports modern Streamline, including Multi Frame Generation (MFG). It can inspect FG configuration and optional state queries, override fixed 2X–6X multipliers and selected flags, and experimentally **force FG On when a game requests Off**. The Off override can wait for an established successful active configuration or try immediately. **Accepted calls are not proof of generated output:** Pragmata, Hogwarts Legacy, and Resident Evil Requiem continued FG when Off was overridden, but several other games did not.

**Experimental DXGI Presentation probing** observes swap-chain creation and Present/Present1 requests, with independent opt-in live SyncInterval and ALLOW_TEARING overrides. This is not Vulkan presentation interception or proof of physical tearing.

ReflexProbe has **no overlay and writes no capture data to disk**. Its results are game- and integration-dependent; see [Test Findings](docs/TestFindings.md) for measurements, successes, failures, and limitations, and [Architecture](docs/Architecture.md) for interception boundaries and invariants.

## Why ReflexProbe exists

With **Reflex enabled, VSync on, and G-SYNC active**, testing at 240 Hz revealed a repeatable difference between graphics APIs:

| Rendering API | Observed behavior at 240 Hz |
| --- | --- |
| D3D11 | Approximately **225 FPS** |
| D3D12 | Approximately **225 FPS** |
| Vulkan | Approximately **240 FPS**; no equivalent automatic below-refresh cap |

In these tests the games generally submitted a **zero** explicit Reflex frame interval. That means the D3D below-refresh behavior was not simply the game asking for 225 FPS. The empirical D3D rule fits `cap(R) ≈ 3600R / (3600 + R)`; it is an observation, **not** a claim about NVIDIA's internal implementation.

**VSync On is essential to the measured automatic below-refresh behavior; G-SYNC and Reflex alone are not sufficient.** October 23 D3D12/FG experiments deliberately disabled NVIDIA Control Panel VSync. With game `SyncInterval=0` and explicit Reflex `frameLimitUs=0`, Hogwarts exceeded **900 generated-inclusive FPS** and Witcher 3 Remastered exceeded **1,200**. In Hogwarts, forcing only the application-facing DXGI `SyncInterval=1` restored ~**225 FPS at 240 Hz**, despite NvCPL VSync staying Off. **Dawnwalker and Satisfactory** independently reproduced the same ~225 FPS result after forcing SyncInterval 1 while reporting FG `VSyncAvailable=No`. These experiments do not expose NVIDIA's internal pacing algorithm; see [DXGI findings](docs/TestFindings.md#live-dxgi-vsync-and-presentation-experiments-october-2223-2026).

The original question was: **what Reflex settings does a game submit, and what happens if we change them?** ReflexProbe intercepts that boundary. Vulkan's lack of the same *automatic* cap does **not** mean it cannot honor an *explicit* Reflex limit; DOOM: The Dark Ages does. The same approach now asks whether overriding a game's DLSS FG Off request actually keeps generation running.

Full measurements, exceptions, and per-game evidence: **[Test findings](docs/TestFindings.md)**.

## Features

### Acquisition and diagnostics

| Capability | Behavior |
| --- | --- |
| **Select probes** | Reflex starts enabled; DLSS FG and DXGI Presentation start disabled. Select any combination before acquisition; probe selection is fixed for that target. |
| **Acquisition** | **Launch + Inject**, exact-path **Watch + Inject** for launcher-driven games, and **Attach**. |
| **Capture modes** | **State changes** uses `+ new state` and `- repeated calls for preceding state` markers and numbered-call references. **Raw debug** retains the last **131,072** raw events in RAM. Reflex, FG SetOptions, FG GetState and DXGI histories remain distinct. |
| **Diagnostics** | Original **requested → forwarded** values, results, module/backend information, repeated-call and Sleep-count references, build timestamps, protocol tag, and EXE/DLL SHA-256 hashes. |
| **Live override controls** | Reflex frame-limit/Boost, FG Auto/Off/multiplier/menu/retention, and DXGI SyncInterval/ALLOW_TEARING policies can change live; selected interception options are acquisition-time only. |

### NVIDIA Reflex probing

| Capability | Behavior |
| --- | --- |
| **Reflex observation** | Original and forwarded **Off / On / On + Boost** settings through modern Streamline, legacy Streamline 1.x, and native NVAPI D3D. |
| **Frame-limit override** | Checked by default. Select a refresh-rate preset or **Custom** FPS via `frameLimitUs` or NVAPI `minimumIntervalUs`; custom **0** forces no explicit interval. The configured limit can remain effective even when Reflex Low Latency is Off. |
| **Force Boost** | Checked by default. Forward ordinary **On** as **On + Boost**; preserve Off and already-Boosted requests. |
| **Reflex Sleep counting** | Optional acquisition-time wrapping of supported Streamline/NVAPI Sleep calls; **not implemented for Streamline 1.x**. |

### DLSS Frame Generation probing

| Capability | Behavior |
| --- | --- |
| **FG SetOptions** | Observe `slDLSSGSetOptions` original/forwarded mode, frame count, multiplier, flags, and result. Independent of Reflex probing. |
| **FG GetState** | Optional acquisition-time interception of `slDLSSGGetState` for capability/status and frame-presentation telemetry. Off by default; when off the genuine function pointer is preserved. |
| **Force Auto to On** | Checked by default; forward an `Auto` request as `On` when FG probing is enabled. |
| **Override FG Off** | Experimental game-requested **Off → active** override: **After success** (default) or **Always**. The checkbox starts checked; FG probing itself is off by default. [History rules below](#experimental-fg-off-override). |
| **Override FG multiplier** | Fixed **2X–6X** (generated count 1–5); the override takes precedence over the game's or stored count. Checkbox off and choice **2X** by default. Does not independently enable FG or change Dynamic mode. |
| **Override menu detection** | Force fullscreen-menu-detection flag **0x10**; the checkbox starts checked with **Off** selected (applies only with FG probing enabled). |
| **Override FG resource retention** | Force flag **0x08**; the checkbox starts checked with **On** selected (applies only with FG probing enabled). Other flag bits are preserved. |
| **FG Input Tracing** | Opt-in acquisition-time native input metadata and read-only DLSS SR SetOptions observation; no frame-based substitution by itself. |
| **Synthetic FG Inputs** | Opt-in acquisition-time D3D12 frame-based input continuity; requires Reflex and FG probing, implies Override FG Off, independent of FG Input Tracing. Off by default. |
| **Detailed FG Diagnostics** | Compact or full SetOptions presentation in State changes mode; Raw debug is always detailed. GetState comparison excludes transient presentation counts. |
| **FG status label** | Displays last **forwarded** FG mode, multiplier and menu flag; GetState calls do not change it. |
| **Synthetic FG Inputs status** | Independent runtime row; Active means a recent successful synthetic submission, not verified generated presentation. |
| **Wrapped function inventory** | Click the Functions Wrapped button beside Status / API Requests to list distinct API identities successfully wrapped during this target session (including resolvers). Not a count of calls or individual patch sites. |

FG probing starts disabled; its preselected overrides apply only when the probe is enabled. Unknown future options structure versions pass through unchanged. Setter `result=0` indicates the forwarded API request was accepted, **not** that frames were actually generated.

### Experimental Synthetic FG Inputs

An additional opt-in experiment for integrations that explicitly withdraw FG inputs even when an Off-to-On override succeeds. The frame-based continuity implementation recognizes native resource submission patterns, prepares private D3D12 flat-depth and zero-motion textures after native activation, and submits them only on eligible cleared frames. NVIDIA still performs frame generation; ReflexProbe does not generate images.

**Validated in The Witcher 3 Remastered (REDengine, Streamline 2.14.1) and Death Stranding 2 (Decima, 2.11.1).** The former uses sequential resource tags, the latter batched tags and separate configuration/submission threads. Tested gameplay menus retained FG, with native inputs restored on return to gameplay. Witcher 3's returned main menu also retained FG; DS2's did not. These results are independent of the ordinary Off override and do not imply universal compatibility.

Enable both Reflex and FG probing, then the **Synthetic FG Inputs** checkbox before Launch, Watch or Attach (off by default). It checks and locks Override FG Off while retaining the selected Always / After success mode; deselecting Synthetic restores the prior standalone Off override choice. Disabling either probe clears Synthetic. No game launch environment variables are required for the frame-based path. The historical Deadzone and Cyberpunk legacy experiments are not yet integrated into this checkbox. Synthetic FG Inputs independently installs the required constants, frame-tag and feature-load wrappers and performs live resource compatibility checks. FG Input Tracing independently enables comprehensive native input capture, token and legacy-tag wrappers, read-only SR SetOptions and diagnostic descriptor sampling when synthetic inputs are also selected. Both selections lock for the acquired target. With tracing off, only synthetic operational transitions are published, not per-frame input events. The former frame-continuity environment variable no longer activates this path; remove old launch options. The descriptor-only environment variable remains available for diagnostic tracing.

Requires an accepted active configuration, native constants, a recognized input pattern and compatible private resources. No executable-name/viewport database is used by this frame-based path. Stable input dimensions are recommended; **dynamic resolution and arbitrary resolution/device changes are not supported**. Changing DLSS quality may disable synthetic continuity until compatible dimensions return. No invented constants, native texture retention across frames or suppression of feature unload. Synthetic zero motion is not accurate scene motion, and visual quality/presentation cadence are not guaranteed. See [experimental history](docs/ExperimentalFgInputs.md) and [test findings](docs/TestFindings.md).

### Experimental DXGI Presentation probing

An acquisition-time checkbox enables DXGI factory/swap-chain, Present/Present1 and ResizeBuffers observation. Two independent live overrides are **unchecked by default**: SyncInterval dropdown 0–4 (initial selection 0) and ALLOW_TEARING Off/On (initial selection Off). Unchecked forwards the game request. Forcing a nonzero SyncInterval clears the incompatible tearing bit; Force On skips ineligible chains rather than changing swap-chain creation.

DXGI's ALLOW_TEARING (0x200) needs an eligible swap chain created with flag 0x800, cannot be used in exclusive fullscreen, and **does not prove actual tearing** or override driver synchronization. The fourth status row shows the last successful *forwarded* `SyncInterval` and human-readable **Allow Tearing: On/Off**, with numeric caching to avoid redundant GUI updates. The window title is static and includes the product version (for example, **ReflexProbe - v1.0.0**); prior live Reflex/FPS title updates and their buffers remain removed. Vulkan presentation is separate and not implemented. See [architecture invariants](docs/Architecture.md#feature-gates-and-non-regression-invariants).

### Experimental FG Off override

**After success** waits for a successful active SetOptions call on the same viewport. **Always** can also force the **first** eligible Off request to On using the game's current frame count (even zero), subject to the independent multiplier override. A successful first forced Off → On can establish history.

Once history exists, **both modes reuse the last successful active configuration** for subsequent Off requests. Successful native Auto/On calls refresh it; later Off calls and failed calls do not. History remembers the **game's original mode and `numFramesToGenerate`**, including zero, rather than the override's selected multiplier. Other enabled overrides take precedence on forwarding; there is **no fallback multiplier, synthetic call, or retry**.

This is an experimental interception technique, **not a universal menu workaround**: [Pragmata](docs/TestFindings.md#pragmata-steam--d3d12--re-engine), [Hogwarts Legacy](docs/TestFindings.md#hogwarts-legacy-steam--d3d12--ue4), and [Resident Evil Requiem](docs/TestFindings.md#resident-evil-requiem-steam--d3d12--re-engine) kept FG running with Off overridden in the tested transitions, whereas [other games did not](docs/TestFindings.md#fg-off-override-cross-title-outcomes). NVIDIA [documents](https://github.com/NVIDIA-RTX/Streamline/blob/main/docs/ProgrammingGuideDLSS_G.md#64-disabling-frame-generation) that disabling FG can release resources; ReflexProbe does **not** intercept `slFreeResources()`. See [resource-retention and memory caveats](docs/TestFindings.md#fg-resource-retention-and-its-limits).

## Requirements and building

- Visual Studio 2022 with the **v143** toolset and Windows 10 SDK
- x64 Windows target
- `STREAMLINE_SDK` environment variable pointing at an NVIDIA Streamline SDK root with `include\sl_reflex.h` and `include\sl_dlss_g.h` (this build uses the newer FG option/state fields through options v5 and state v4)

Open `ReflexProbe.sln` and build **Debug x64** or **Release x64**. Both projects treat warning-level-4 compiler warnings as errors. Output is placed in `bin\x64\Debug\` or `bin\x64\Release\`.

For a release, update the three product-version components in `Common/Version.h`. Both binaries receive native Windows version resources at build time; the controller title and startup banner use the same version. Product versioning is independent of the shared-memory protocol, source tag, build timestamps and binary hashes.

| Location | Purpose |
| --- | --- |
| `Controller/` | Win32 UI, process acquisition/injection, capture, and status reporting |
| `Injected/ReflexProbe64.cpp` | In-process Reflex and DLSS FG interception |
| `Common/Protocol.h` | Shared-memory event and policy protocol |
| `Common/Version.h` | Manually maintained product version, shared by the controller and DLL version resources |
| `ThirdParty/MinHook` | Pinned historical submodule; **not currently built or used** |

## Usage

1. Start `ReflexProbe.exe` and select the **actual x64 game executable**, not a launcher wrapper.
2. Enable **Reflex probing**, **DLSS Frame Generation probing**, **DXGI Presentation probing**, or any selected combination. Configure the desired overrides and optional Sleep counting / FG GetState interception. Reflex probing, its explicit limit and Force Boost start enabled. FG and DXGI probing start disabled; enabling FG probing activates the selected default policies (Auto to On, Off override **After success**, menu detection Off and resource retention On). FG multiplier and DXGI overrides start unchecked.
3. Use **Launch + Inject**, **Watch + Inject**, or **Attach**. Watch is usually best for launcher-driven games or startup-only setters; Attach cannot recover calls already made or function pointers already cached. Probe selection, Sleep counting, and FG GetState interception are locked for the acquisition; applicable override policies can change live and affect the next game SetOptions call.
4. Observe the **requested → forwarded** values and API result codes. **State changes** is the compact default; **Raw debug** records each event in a bounded RAM ring. **Clear**, available while idle, resets the visible history, frees raw capture, and reprints startup diagnostics without disk logging.

Refresh-rate presets use the empirically observed NVIDIA under-refresh formula `frameLimitUs = round(1,000,000 / Hz + 1,000,000 / 3600)` (240 Hz → 4444 µs). The initial preset is the current configured refresh rate of the controller's monitor (165 Hz fallback); detection runs once at startup. The FPS field displays the effective target and is editable only in **Custom** mode, which preserves the last custom entry. Custom targets retain `frameLimitUs = round(1,000,000 / FPS)` (165 FPS → 6061 µs); custom **0** forces zero. A successful setter does not necessarily govern presentation.

## Observed behavior

- **Explicit Reflex limits and VSync-associated caps are different:** God of War, Shadow Warrior 3, and Hogwarts Legacy honored explicit limits even with Reflex Off and no observed Sleep calls. Separately, Reflex + G-SYNC + effective VSync repeatedly produced an automatic ~225 FPS ceiling at 240 Hz; disabling VSync permitted output above refresh. Satisfactory also submitted a hidden 16,666 µs (~60 FPS) menu limit.
- **DXGI overrides expose the application/driver distinction:** Hogwarts Legacy, Dawnwalker, Satisfactory, and The Talos Principle 2 responded to forced `SyncInterval=1` with ~225 FPS, even where FG GetState reported `VSyncAvailable=No` on its queried viewport. Talos 2 and The Witcher 3 Remastered independently expose working *in-game* VSync with FG. Driver-forced VSync need not appear as `SyncInterval=1` at the application-facing interception.
- **FG continuation depends on the title and the transition:** Pragmata, Hogwarts Legacy, Resident Evil Requiem, and No Man's Sky kept generation working when requested Off was forwarded as On in their tested scenarios. Other titles did not; an accepted setter alone proves neither generation nor scanout.
- **Native FG-On policies are distinct from successful overrides:** Dawnwalker, Spider-Man 2, and Hellraiser: Revival provided sessions without menu-related Off requests. Earlier Talos 2 menu runs likewise kept FG active natively, but a later override-enabled session captured Off requests; its precise native stopping behavior in those intervals was **not measured**.
- **Presentation probing is observational unless independently enabled overrides are selected:** compatible Reflex+DXGI tests succeeded on native NVAPI D3D11 (God of War and Shadow Warrior 3), SL1 Requiem D3D12, and modern Streamline D3D12. No general GPU queue or physical-tearing claim follows from successful Present interception.

Details and limitations: [automatic capping / DXGI experiments](docs/TestFindings.md#live-dxgi-vsync-and-presentation-experiments-october-2223-2026), [FG Off cross-title outcomes](docs/TestFindings.md#fg-off-override-cross-title-outcomes), [per-game evidence](docs/TestFindings.md#per-game-results), and [remaining questions](docs/TestFindings.md#remaining-experimental-questions).

## Tested games and findings

ReflexProbe has been tested across **D3D11, D3D12, and Vulkan** titles using modern Streamline, legacy Streamline 1.x, and native NVAPI Reflex. Outcomes vary by game build and interception surface; successful calls alone do not guarantee frame limiting, Frame Generation, or latency improvements.

The **maintained per-game list**, with distributions, rendering APIs, engines, measured observations, failures and qualifications, is in **[Test Findings — Per-game results](docs/TestFindings.md#per-game-results)**. For comparison of FG menu behavior, see [FG Off override — cross-title outcomes](docs/TestFindings.md#fg-off-override-cross-title-outcomes).

## Interception architecture

Read [Architecture](docs/Architecture.md) before changing discovery or capture: an enabled DXGI probe must not silently expand an already-selected Reflex interception path.

**Modern Streamline:** intercept normal `slGetFeatureFunction` imports and selected `GetProcAddress` IAT lookups in loaded non-system modules, then wrap selected Reflex functions (`slReflexSetOptions`, optional `slReflexSleep`) and/or DLSS FG functions (`slDLSSGSetOptions`, optionally `slDLSSGGetState`). Without FG overrides, SetOptions forwards unchanged. With overrides, it copies only recognized-version caller fields, changes the selected mode/flag bits, forwards the modified structure, and logs both original and forwarded values. With GetState interception disabled, the original function pointer is returned without a wrapper. The scan preserves Streamline's legacy gateway and skips already-hooked resolver slots.

**Legacy Streamline 1.x:** intercept the `sl.reflex.dll` plugin gateway `slGetPluginFunction("slSetConstants")`, with an older `slSetFeatureConstants` fallback. Its Sleep path is not currently counted.

**DXGI Presentation:** only when selected, intercept eligible game-local DXGI modules and swap chains. Presentation-only runs do not wrap Streamline resolvers. A combined run continues DXGI discovery without selecting a second native NVAPI Reflex path merely because the worker stays active. DXGI discovery is a **separate second pass**, absent when Presentation is unchecked. Its game-local provider filter remains independent of the restored pre-DXGI shared Reflex/FG resolver filter.

**Native NVAPI D3D:** intercept the `nvapi_QueryInterface` / direct `NvAPI_D3D_SetSleepMode` resolution seam; optionally count `NvAPI_D3D_Sleep`. This does not patch code inside `nvapi64.dll`.

The project uses API-boundary pointer substitution rather than an active generic detour library. See **[Test findings: Resolver discovery and regression](docs/TestFindings.md#resolver-discovery-and-regression)** for the observed caller-module differences and regressions.

## Compatibility, limitations, and next steps

ReflexProbe is **x64-only**. It makes no distinction between offline and online games, DRM-free and DRM-protected releases, or targets with and without anti-cheat. Whether injection and API interception work depends on the particular game's integration and protections; DRM and anti-cheat implementations vary, may interfere with these techniques, and may impose restrictions or consequences for using injected software. ReflexProbe is provided **as-is**, without any compatibility guarantee. Users decide where and how to use it.

Native Vulkan `VK_NV_low_latency2` interception and Streamline 1.x Sleep counting are **not yet implemented**. The visible Win32 log is bounded, Attach can miss already-cached pointers, and successful Reflex settings interception does not prove an effective presentation cap.

Modern Streamline FG probing uses the existing module-wide resolver and can be selected without Reflex probing. State changes uses separate Reflex, FG SetOptions and FG GetState histories, keyed by viewport for FG. GetState comparisons use persistent returned fields and omit transient per-call presentation counts; Raw debug retains those values.

**FG presentation filtering:** Compact State changes mode still compares the complete captured FG state, suppressing changes only to fields hidden from the compact view. Repetition summaries reference the previous displayed API call number (plus viewport for FG), not necessarily identical full states throughout. Changing detailed FG display while running flushes pending counts and prints a snapshot without issuing another Streamline call.

Further experiments concern why FG Off → On succeeds in Pragmata, Hogwarts Legacy, and Resident Evil Requiem but fails in other integrations. **The Last of Us Part II Remastered is scene-dependent:** it works in paused gameplay menus but does not keep FG running during loading. Spider-Man 2, Dawnwalker, and The Talos Principle 2 keep FG enabled without menu-related Off requests; the resource-lifecycle and presentation interactions beyond accepted API calls remain open. See [Test Findings](docs/TestFindings.md).
