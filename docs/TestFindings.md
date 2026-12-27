# ReflexProbe — Test Findings

> **Current scope (December 11, 2026):** Synthetic FG Inputs is supported in the normal build as of .98 (protocol 32), merged into main at `7f066fb`. The .93 removal and earlier experimental results remain historical. The four reference titles were revalidated on the development branch before merging; the merge itself is not an additional runtime test. The December 26–27 FG Force Apply, FG mode and Sleep suppression findings were collected on development builds before the v1.4.0 merge.


For a cross-title index of unresolved API observations, see [Integration Peculiarities](IntegrationPeculiarities.md).

This document records the runtime observations, integration differences, and acquisition/regression findings behind [ReflexProbe](../README.md). It is an **empirical test record** for specific game builds and driver conditions, not a statement about every version of those games or undocumented NVIDIA internals. Unless stated otherwise, requested/forwarded fields are captured from intercepted Reflex or FG calls. **Forwarded settings, accepted API results, GetState telemetry, and independently observed frame generation are distinct kinds of evidence.**

**Terminology:** `frameLimitUs=0` means *no explicit Reflex frame-limit interval*, not “Reflex disabled” and not a request for any particular implicit cap. With an active override, **requested** is the game's original setting and **forwarded** is the value passed onward after ReflexProbe policy; this does not assert that the runtime realized those settings. `6329 µs` targets approximately **158.003 FPS**.

**Contents:** [Cross-title results](#cross-title-results) · [Per-game results](#per-game-results) · [Resolver discovery and regression](#resolver-discovery-and-regression) · [Instrumentation and maintenance notes](#instrumentation-and-maintenance-notes)

## Cross-title results

### Reflex Force Apply validation (December 23–24, 2026)

Development IPC 34 / Remote v7 adds an explicit one-shot replay of supported
modern Streamline and native NVAPI Reflex setter requests. The following
are maintainer observations from the development builds before merge, not
new tests on the v1.4.0 binaries.

| Title / backend | Observed Force Apply result |
| --- | --- |
| Death Stranding 2 / Streamline 2.11.1.0 | True main menu, Reflex only: initial 6338 us (157.778 FPS), then 5833 us (171.438 FPS) with result 0 on the explicit call; observed FPS changed from about 158 to 172 without a new game-originated setter. |
| God of War (2018) / native NVAPI D3D | .105, driver module 32.0.16.1047: initial 6338 us; Force Apply changed it to 5833 us and then 16944 us (59.018 FPS), both result 0, without waiting for a game menu change. Maintainer confirmed operation and target exit code 0. |

The maintainer subsequently confirmed the closeout checks: removing the
limit override, independent Force Boost changes, Bootstrap Only logging,
Remote action and access-dependent availability, and reset across target
exit/relaunch. Replay is still experimental: a successful Streamline result
is not proof of driver acceptance, and concurrent calls, device recreation
and shutdown are not serialized. SL1 is not a Force Apply backend. The
portable replay test establishes coherent request publication, not driver
thread safety or a performance benchmark.

### FG Force Apply branch validation (December 26, 2026)

Development branch `fg-apply-now`, source tag
`2026-12-26.111-fg-force-apply-reflex-sleep` (Controller/DLL IPC 37,
Remote v10), retains an experimental one-shot FG setter replay. The
maintainer tested The Witcher 3 Remastered with the merged binaries;
the screenshot and State Changes log show ordinary live override behavior,
not a completed manual FG Force Apply:

- FG setter #22019 followed 849 identical calls after #21169; native 5X
  (four generated frames) was forwarded as 4X (three generated), result 0.
  The Steam overlay reported 43 rendered FPS and 172 FG-inclusive FPS.
- Reflex setter #22090 followed 19,413 identical calls after #2676;
  the game requested zero explicit interval and the new override
  5833 us (171.438 FPS) was forwarded with result 0.
- The high repetition counts and nearly identical cumulative setter
  ordinals support continuous, approximately per-rendered-frame
  submission of both setters in this session. A quiet State Changes
  display is not evidence that a setter is idle. Exact per-frame cadence
  was not measured with Raw Debug in this run.

The finding does not establish that all games submit settings continuously.
The experimental action is retained for a change-only integration or a
controlled test harness. Actual manual FG replay in a live game,
Bootstrap Only manual FG logging, and the end-to-end Remote FG action
remain to be validated; ordinary override behavior is not a substitute.

### Reflex Sleep suppression with and without FG (December 26, 2026)

Development .111 and locally modified .112 builds (IPC 37), Force Boost enabled.
Suppression returns success without forwarding the application's Sleep call.

| Title / configuration | Result |
| --- | --- |
| God of War (2018), native D3D11 NVAPI | FPS gradually declined to ~30; forwarding Sleep restored the cap. |
| Cyberpunk 2077, D3D12 / SL 2.14.16, launched with FG Off | Same reversible ~30 FPS collapse. |
| Cyberpunk, native FG On, FG probing disabled | 157.778 / 171.438 FPS caps remained effective; two intervals recorded 419 and 460 suppressed calls. |
| Cyberpunk, 3X override and Synthetic FG | Cap continued to work; one interval counted 505 suppressed calls and zero forwarded. |
| Cyberpunk, FG initialized On, experimentally forced Off at runtime | Cap remained effective with Sleep suppressed: 2,545 setter calls over ~16 s (~159 rendered FPS). Native 3X resumed normally. Synthetic FG disabled; resource retention On. Sleep suppression confirmed, exact interval split not logged. |

FG initialization and live FG Off produce different pacing behavior in Cyberpunk.
The role of the retained FG infrastructure, SR/RR and the ~30 FPS convergence
remains open. The similar [SL1 Requiem collapse](#a-plague-tale-requiem-gog--d3d12--proprietary-engine)
occurred under Force Boost rather than Sleep suppression.

### Cyberpunk FG mode experiments (December 27, 2026)

Local .112-derived builds temporarily repurposed the 6X selection:

- **Zero generated frames (1X):** 3,186 consecutive calls returned
  `eErrorInvalidParameter` (25); FG continued. Synthetic FG faulted at the
  first rejection after earlier intervention.
- **Explicit mode Off:** 5,685 consecutive successful calls; FG stopped,
  then resumed at 3X without restarting. At a fixed 30 FPS Reflex cap,
  Raw Debug recorded 30 setters/s with FG Off and 10/s at 3X. The game
  continued requesting On throughout the raw interval.
- **Dynamic versus fixed FG:** Synthetic FG remained Waiting in Dynamic
  mode; selecting native 2X restored Synthetic intervention in the map.
  Dynamic is outside the current continuity baseline and multiplier policy.

The explicit mode-Off experiment became Override FG Mode / Off in .113.
Zero generated frames (1X) is not a valid replacement.

### Synthetic FG Inputs validation (December 11, 2026)

The restored optional module was validated on Death Stranding 2 at .97 (protocol 31) and all four reference titles at .98 (protocol 32). The evidence below is drawn from the recorded [development validation](SyntheticFgIsolation.md#legacy-tags-98) and tester observations, not a new independent benchmark of the merged binaries. The ordinary FG Off override and Synthetic FG are distinct configurations; a previous failure of the former is not contradicted by success of the latter.

| Title | Earlier ordinary override outcome | Restored Synthetic FG .98 outcome | Limitations observed |
| --- | --- | --- | --- |
| Cyberpunk 2077 | FG stopped in gameplay menus | Continuity restored; about 4.5 minutes of continuous forced-Off operation; live 2X/4X changes | Heavy smearing during fast map scrolling; slightly heavier mouse response at 4X |
| The Witcher 3 Enhanced | FG stopped in gameplay menus | Paused-menu continuity restored; live 4X/2X changes | Escape-menu hitch also occurs without FG; smooth but interpolated menus |
| Deadzone: Rogue | FG stopped despite successful setter | Menu continuity restored, with Reflex retention | Initial menu lacks native activation; alt-tab intervals did not always require intervention |
| Death Stranding 2 | Some scenes worked, map/inventory did not | Menu continuity restored; native returns observed | Suspended during final shutdown interval, then unloaded |

All four tests used D3D12. These results establish compatibility for the tested transitions, not every menu, driver, multiplier or graphics configuration. Operational Active status and accepted API results are not independent output-rate measurements. Stable resource dimensions were used; dynamic resolution and live quality changes remain limitations. Historical .57–.92 experiments, including failures and regressions, remain in [ExperimentalFgInputs.md](ExperimentalFgInputs.md).

### Automatic below-refresh behavior

Across observed D3D Reflex + VSync + G-SYNC cases, the automatic cap is very well described by adding roughly `1/3600` second of frame-time headroom to the refresh interval:

```text
cap(R) ~= 1 / ((1 / R) + (1 / 3600))
       ~= 3600R / (3600 + R)
```

Examples:

```text
120 Hz -> ~116.13 FPS
144 Hz -> ~138.46 FPS
165 Hz -> ~157.77 FPS
240 Hz -> 225.00 FPS
360 Hz -> ~327.27 FPS
```

This is an empirically reconstructed operational rule, not a claim about unpublished NVIDIA driver source.

The pattern above comes from an observed Reflex + VSync + G-SYNC configuration, especially at 240 Hz. **VSync On was a necessary condition in the original tests, not an effect implied by G-SYNC or Reflex alone.** This is **not** a claim that Vulkan lacks explicit Reflex limiting: DOOM: The Dark Ages demonstrates working explicit limits on Vulkan. Conversely, No Man's Sky demonstrates that accepted explicit settings do not always govern output.

**December 23 — Death Stranding 2 focus observation:** With the game's original
4166 us (240.038 FPS) Reflex interval restored and a 240 Hz display, the
windowed main menu showed approximately 225 FPS when focused with the
G-SYNC indicator present, and approximately 240 FPS after losing focus with
the indicator absent. Enabling windowed/fullscreen G-SYNC did not prevent
that particular focus-dependent transition; the indicator had also appeared
in the focused window with the fullscreen-only setting. This is an empirical
observation of the tested presentation/driver configuration, not a general
rule about every window or G-SYNC mode. Separately, the maintainer has observed
native FG output cease on loss of focus in tested titles. Keep the game focused
when verifying generated output (use Remote on another device if needed);
a successful FG SetOptions result or a displayed configured multiplier is
not evidence that generated frames are currently being presented.

### Live DXGI VSync and presentation experiments (October 22–23, 2026)

These D3D12 / MFG comparisons used the RTX 5090 and a **240 Hz G-SYNC Pulsar**, deliberately with **NVIDIA Control Panel VSync Off**. They distinguish an explicit Reflex `frameLimitUs` limit from the VSync-associated **automatic below-refresh ceiling**.

| Game / condition | Application-facing DXGI and Reflex settings | Observed output |
| --- | --- | --- |
| **Hogwarts Legacy**, FG 3X | Reflex `frameLimitUs=0`, `SyncInterval=0`, `ALLOW_TEARING=On`; NvCPL VSync Off | Steam overlay approximately **304 native / 911 FG-inclusive FPS**, well above 240 Hz. |
| **Hogwarts Legacy**, same active FG | ReflexProbe forwarded DXGI **SyncInterval 0 → 1**, cleared tearing permission; explicit Reflex limit stayed **0** | Output settled around **225 FPS** at 240 Hz; FG GetState in a separate observation reported `VSyncAvailable=Yes`. |
| **The Witcher 3 Remastered** | Game VSync Off, `SyncInterval=0`, no explicit Reflex limit | **Over 1,200 FG-inclusive FPS**; this title separately supports in-game VSync with FG. |
| **Blood of the Dawnwalker**, FG active | Game `SyncInterval=0`, tearing allowed; live override forced **0 → 1** and cleared tearing flag | **Over 1,000 FPS** unmodified versus **~225 FPS** with override; stable GetState capability on viewport 0 was `VSyncAvailable=No`. |
| **Satisfactory**, FG active | DXGI observed **SyncInterval=0** during above-refresh operation; forcing **SyncInterval=1** through ReflexProbe | Output ran well above refresh at 0, then settled near **225 FPS at 240 Hz**. GetState changed **Yes → No** on viewport **0**, while FG SetOptions used viewport **1**; exact uncapped FPS unmeasured. |
| **A Plague Tale: Requiem**, FG Off, 60 Hz | `SyncInterval=0`, compare `ALLOW_TEARING` forced Off versus permitted | Tester reported tearing disappeared when permission was cleared and returned when restored, despite high GPU activity. Subjective visual evidence, not scanout instrumentation. |

An intercepted Present returning `HRESULT=0` supports successful forwarding, **not** proof of what physical scanout did. Driver-forced VSync has historically produced a below-refresh cap in D3D and Vulkan testing, but changing the D3D12 game's `SyncInterval` is not proof of the same internal driver mechanism. **NvCPL-forced VSync does not necessarily appear as `SyncInterval=1` at ReflexProbe's application-facing DXGI boundary**; the game can continue passing 0 even while driver policy governs presentation. Conversely, user-level forwarding of 1 reproduced the familiar ~225 FPS behavior in three D3D12 FG titles, including two reporting `VSyncAvailable=No`. The initial Hogwarts uncapped observation followed live DXGI experiments; later clean comparisons and the other games do **not** establish that earlier toggling *caused* it.

**Repeated UE5 viewport/capability pattern:** Dawnwalker GetState #1 on **viewport 0** briefly reported **Yes**, then #2 **No**, followed by **11,378 repeated No-state queries**; SetOptions used **viewport 1**. Satisfactory independently shows **GetState #1 = Yes**, **1,099 repeats**, **#1101 = No**, and **12,728 further repeats**, also entirely on **viewport 0**, while SetOptions uses **viewport 1**. Both game-local interposers report **2.7.30.0**, current NGX FG plugins **2.14.16.0**, stateVersion **3**, and GetState `maxFramesToGenerate=3` (4X maximum). This consistent Yes → No transition and cross-viewport mismatch is a **pattern, not a proven cause** of the No value or the successful Present override. Neither game demonstrated the flag's value on its FG SetOptions viewport, so these results do **not** establish that the capability field is wrong for the active viewport.

### Historical VSync capability boundaries: SL1, DLSS FG, D3D12, Vulkan

**Legacy Streamline 1.x Reflex is not a VSync capability query.** Its `ReflexConstants` carries mode, explicit `frameLimitUs`, marker-optimization settings and related fields; the corresponding `ReflexSettings` exposes Reflex/latency availability and reporting, **not** a `VSyncAvailable` flag. ReflexProbe's SL1 hook in A Plague Tale: Requiem observes this Reflex-only gateway, not the modern DLSS-G GetState interface. A [preserved SL1 Reflex header](https://github.com/clshortfuse/renodx/blob/main/include/streamline_v1/sl_reflex.h) shows those fields; this fact must **not** be generalized into an assertion that every historic SL1 FG structure lacks all VSync information.

**FG's VSync capability hint is separate:** modern `sl::DLSSGState::bIsVsyncSupportAvailable` belongs to DLSS Frame Generation, not `ReflexConstants`, and NVIDIA [describes it as a hint to expose the VSync UI](https://github.com/NVIDIA-RTX/Streamline/blob/main/include/sl_dlss_g.h). The official [Streamline changelog](https://github.com/NVIDIA-RTX/Streamline/blob/main/changelog.txt) records **application-controlled VSync with DLSS FG added in 2.11.0 for D3D12**; later **2.14.0** added VSync with **Dynamic MFG** and fixed cases where the support flag could be reported incorrectly. This does **not** mean RTX 40-series driver-forced VSync never worked before 2.11, nor does it prove any specific RTX 50-series hardware limitation. Distinguish *game-exposed / application-controlled VSync*, *driver-forced VSync*, and a successful *intercepted DXGI SyncInterval override*.

The current NVIDIA [DLSS-G programming guide, §22.5](https://github.com/NVIDIA-RTX/Streamline/blob/main/docs/ProgrammingGuideDLSS_G.md#225-limitations) explicitly states that **application-controlled VSync with FG is D3D12-only, not Vulkan**. The tester recalls VSync unavailable with FG in **Indiana Jones and the Great Circle on an RTX 4090**; the title is a **Vulkan / Streamline 2.x** integration, so that historical experience is consistent with the API distinction and cannot isolate RTX 4090 versus RTX 5090 behavior. Driver-forced Vulkan VSync and under-refresh limiting were independently observed, but the present DXGI experiment cannot inspect Vulkan Present.

### Explicit limit versus Reflex Low Latency

The Reflex frame limiter and the Reflex Low Latency mode are distinct settings: modern Streamline uses `sl::ReflexOptions::frameLimitUs`; legacy Streamline 1.x used `sl::ReflexConstants::frameLimitUs`; native D3D NVAPI uses `minimumIntervalUs`. A nonzero interval can remain active while the Reflex mode is Off.

Controlled GSyncProbe overrides at **165, 60, and 30 FPS** changed measured App Present Rate, including when Low Latency mode was Off. Most sampled commercial games submitted zero explicit interval; **Satisfactory** is the first in this test set observed intentionally submitting a nonzero Reflex limit of **16,666 µs (~60.002 FPS)** for its main menu. DOOM provides a console variable that maps literally to the requested field.

A game's own separate FPS limiter can coexist with the Reflex limit. In Hogwarts Legacy, reducing the game-defined limit below the forced Reflex ceiling reduced FPS further without any intercepted Reflex state change. Indiana Jones and No Man's Sky also expose separate pre-FG limiters.

### Sleep counting and rendered-frame cadence

| Specimen | Observed application-level Sleep behavior | Interpretation / limit |
| --- | --- | --- |
| **God of War** (native NVAPI, D3D11) | Sleep tracked frame cadence while On; **0** calls during captured Off intervals while a forced explicit limit still worked. | Off does not imply the configured limiter becomes inactive. |
| **Shadow Warrior 3** (native NVAPI) | **0** observed Sleeps while Off; forced explicit interval still worked. | Confirms the behavior in another native integration. |
| **Hogwarts Legacy** (modern Streamline, D3D12) | **0** while Off, thousands while On/Boost; forced limit continued to work while Off. | Independently reproduces the phenomenon outside native NVAPI. |
| **Satisfactory** (modern Streamline) | **0** while Off; long active intervals roughly 65–73 Sleeps/s. | Compatible with pre-FG/rendered cadence, not conclusive FG telemetry. |
| **DOOM: The Dark Ages** (modern Streamline, Vulkan) | **54,639** setter calls vs **54,638** Sleeps across one run. | Near-perfect 1:1 active loop. |
| **Indiana Jones and the Great Circle** (modern Streamline, Vulkan) | **3,856** setters vs **3,854** Sleeps in one run. | Roughly one each per rendered frame in that interval. |
| **No Man's Sky** (modern Streamline, Vulkan) | **10,674** setters, **0** observed Sleeps in one interval. | Accepted limiter did not govern presentation; mechanism unresolved. |
| **A Plague Tale: Requiem** (legacy SL1) | Zero displayed Sleep counts, but **SL1 Sleep interception is not implemented**. | Not evidence that the game omitted Sleep. |

These are counts at the application-visible intercepted boundary. **Zero calls do not prove that NVIDIA performs no internal sleeping/pacing elsewhere.** In the titles with a working explicit cap and no observed Sleep calls, the exact downstream enforcement mechanism remains unknown.

In one DOOM PT + 2X-FG interval, **2,720 Sleeps over ~35 seconds (~77.7/s)** accompanied approximately **158 FPS displayed output**; Dawnwalker has similar evidence. This is consistent with Sleep being called on *real rendered frames* instead of generated frames, but these earlier Reflex-only cadence measurements remain inferential even though ReflexProbe now has separate DLSS-G SetOptions and optional GetState interception.

### FG Off override: cross-title outcomes

These findings concern the two On choices of **Override FG Mode** (formerly Override FG Off).

Modern Streamline FG probing can convert a game's `slDLSSGSetOptions` `Off` request into an active request. **After success** waits for a previous successful active configuration on that viewport. **Always** also tries immediately, forwarding the current game-submitted frame count (even zero) with our enabled overrides. A successful first forced Off → On may establish history. Once history exists, **both modes reuse the last successful active configuration** on later Off requests. Successful native Auto/On calls refresh it; subsequent Off calls and failed calls never replace it. History stores the game's **original mode and `numFramesToGenerate`**, including zero, not the substituted multiplier. There is no automatic 2X fallback or retry.

**SetOptions `result=0` is not proof that Frame Generation continues.** The outcomes below distinguish successful overrides from games that keep FG active natively:

| Game | FG Off override outcome | Qualification |
| --- | --- | --- |
| **Pragmata** | **Success:** Off requests forwarded as On returned `result=0`; Steam's overlay showed continued generation without visible artifacts. Aggressive initial activation also reportedly succeeded. | Verified positive case with overlay observation, specific to this integration. |
| **Resident Evil Requiem** | **Success:** with **After success** enabled, menu/map/inventory/video-playing transitions retained FG when game `Off` was forwarded as `On`; toggling the override off and on changed the forwarded mode correspondingly. | Steam D3D12/RE Engine; GetState **4X maximum**; **After success** was exercised. |
| **Hogwarts Legacy** | **Success:** overriding FG Off to On kept DLSS FG running throughout the tested menus. | User-observed success in a heavily customized UE4 integration; not a general statement about UE4 games or proof that the aggressive **Always** policy was needed. |
| **No Man's Sky** | **Success:** forced FG On retained generation through gameplay and Escape-menu Off requests, keeping animated, non-pausing menus smooth. | GOG/Vulkan; native 53 FPS limiter with 3X FG targeted ~159 generated-inclusive FPS. Without override the menu returned to native cadence. |
| **Deadzone: Rogue** | **Failure despite `result=0`:** FG stopped; GetState presented-frame count dropped from three to one. | An accepted request did not preserve generated output. |
| **Satisfactory** | **Failure:** forced On did not keep FG running; the game also changed Reflex state. | Cannot attribute the result to one mechanism alone. |
| **Cyberpunk 2077** | **Failure in gameplay menus:** FG did not continue under forced On. | GOG/D3D12. |
| **The Witcher 3 Remastered** | **Ordinary override failure; Synthetic FG Inputs success** in tested gameplay menus and returned main menu. | Separate intervention, validated .78–.79; see per-game section. |
| **Death Stranding 2** | **Ordinary override mixed; Synthetic FG Inputs success** in tested gameplay menus, map/cargo and other screens; returned main menu still loses FG. | Decima, .81, two frame-rate caps; native FG resumes on gameplay return. |
| **Blood of the Dawnwalker** | Normal tested menu navigation already kept FG active. | Not an Off-override success. |
| **The Talos Principle 2** | Earlier ordinary menu testing kept FG enabled natively; a later probe recorded game-requested Off transitions. | In the later run `Override FG Off: Always` forwarded Off as On, so the duration of any actual FG interruption was **not** established. |
| **Clive Barker's Hellraiser: Revival** | **No game-requested FG Off** in 461,157 SetOptions calls over ~2 h 26 m across frequent menus. | Native On requests, not a successful Off override or proof of each physically generated output frame. |
| **Marvel's Spider-Man 2** | **FG remains On natively during menu navigation.** No FG Off requests were captured, with the experimental Off override disabled. | Steam/D3D12, proprietary engine; working Reflex limiter and 3X FG multiplier override. |
| **The Last of Us Part II Remastered** | **Mixed result:** animated 3D main menu retains FG natively; **After success** Off → On override keeps FG active in paused gameplay menus, but not on loading screens. | Steam/D3D12/proprietary engine; GetState **4X maximum**; working Reflex limiter. Off → On setters returned `result=0` during the override-enabled interval. |

The intercepted boundary is a game-requested FG configuration call, **not** complete control of resource lifetime, engine enablement, and presentation. **Pragmata, Hogwarts Legacy, Resident Evil Requiem, and No Man's Sky** maintained FG through overridden Off calls. **Dawnwalker, Spider-Man 2, and Hellraiser: Revival** exhibited game-requested native On behavior during the specified menu tests; earlier Talos 2 menu observations also saw FG continue, but its October 23 capture includes Off requests (all forcibly forwarded as On). **The Last of Us Part II Remastered** demonstrated both native FG continuation and a scene-dependent Off override: successful in paused gameplay menus but unsuccessful during loading. Other games failed to keep FG on even with successful forwarded requests.

### Fixed MFG multiplier limits: Dawnwalker and Indiana Jones (October 11, 2026)

On an RTX 5090 with tester-reported driver **610.47**, ReflexProbe's fixed 2X–6X multiplier override was tested against DRM-free GOG builds, leaving each game's selected menu multiplier at 2X. The override operates on game-originated SetOptions and does not require GetState interception.

| Game | Game interposer / NGX FG plugin | Working overrides | Rejected request / fallback |
| --- | --- | --- | --- |
| **Blood of the Dawnwalker** | **2.7.30.0 / 2.14.0.0** | **2X–4X** confirmed, with generated-inclusive output also checked through Steam's overlay. | **6X** returned `38`; **5X** was user-observed disengaging FG but lacked a separate preserved failing setter. Unsupported requests stopped FG; 4X restored it. |
| **Indiana Jones and the Great Circle** | **2.7.32.0 / 2.14.0.0** | **2X–4X**, with GetState reporting a **4X** maximum and presented-frame telemetry reflecting accepted values. | **5X/6X** returned `38`, while FG continued at previously accepted **4X**. |

`38` means **`sl::Result::eErrorInvalidState`**, not a universal mandate to stop generation. Indiana Jones reported `numFramesToGenerateMax=3` (4X). **Dawnwalker's October 11 GetState interception was disabled**; a separate October 23 GetState capture on viewport 0 later reported `maxFramesToGenerate=3` (**4X maximum**). Do not retroactively ascribe the later measurement to the earlier run. Equal FG plugin versions cannot explain the different fallbacks by themselves. GetState's transient per-call presentation counts do not define persistent state-change comparisons.

### FG resource retention and its limits

NVIDIA's [Streamline DLSS-G guide, §6.4](https://github.com/NVIDIA-RTX/Streamline/blob/main/docs/ProgrammingGuideDLSS_G.md#64-disabling-frame-generation) says explicit Off usually releases internal FG allocations and recommends `eRetainResourcesWhenOff` (`0x08`) for short-term Off transitions, with `slFreeResources()` for long-term disablement. **ReflexProbe does not intercept `slFreeResources()`**; forcing the flag cannot guarantee allocations or generation continue. Menu detection can independently influence retention ([§6.5](https://github.com/NVIDIA-RTX/Streamline/blob/main/docs/ProgrammingGuideDLSS_G.md#65-automatically-disabling-dlss-g-in-menus)).

NVIDIA's [§1.1 total FG memory estimates](https://github.com/NVIDIA-RTX/Streamline/blob/main/docs/ProgrammingGuideDLSS_G.md#11-run-time-performance) are about **272 MB at 1080p**, **489 MB at 1440p**, and **725 MB at 4K**. Those are integration-dependent *total footprint estimates*, not measured incremental memory from forcing retention. Retention On/Off remains a separate experiment from forcing the FG mode.

## Per-game results

Game headings consistently identify the **tested distribution / rendering API / engine**. A GOG binary remains categorized as GOG even when launched through another application. Proprietary engines are labeled generically; GSyncProbe is a local test harness. Streamline versions are recorded in the game findings.

### GSyncProbe (Local / D3D11, D3D12, Vulkan / Test Harness)

A controllable D3D11 / D3D12 / Vulkan reference target reproduced ~225 FPS on D3D at 240 Hz with Reflex, VSync, and G-SYNC, versus ~240 FPS on Vulkan without an equivalent automatic cap. It provided direct validation that replacing the explicit Reflex interval with **165, 60, or 30 FPS** changes measured presentation rate, including with Reflex Low Latency Off. Its baseline zero request must not be confused with a game-authored 225 FPS cap.

### Cyberpunk 2077 (GOG / D3D12 / Proprietary Engine)

D3D12, modern Streamline. Repeated Reflex setter calls; all tested modes requested a zero explicit Reflex interval.

**FG Off override:** in gameplay menus, forwarding On rather than the game's requested Off **did not keep FG running**.

**December 11 — restored Synthetic FG Inputs (.98, protocol 32):** GOG Watch, GetState not wrapped. Native input size 1280×720. The recorded forced-Off intervals went Active and returned Ready with native operation, including approximately 4.5 minutes of continuous forced Off. Live 2X/4X changes worked; the tester reported heavy smearing during fast map scrolling and slightly heavier mouse response at 4X. The game did not request Reflex Off in this run. This is separate from the earlier ordinary override failure.

**December 27 — RR regression check (.116, IPC 40):** GOG Watch, legacy
`slSetTag` path, NGX plugins 2.14.16.0, On (After Success), 3X.
Gameplay and map FG worked with RR on and off (53 rendered / 159 inclusive);
Synthetic was Ready in gameplay and Active on the map. The additional RR
rows correctly showed legacy observations, including stale entries after
RR was disabled. Changing output resolution from 1600×1024 to 1600×1200
rejected the new 1067×800 render-size preparation (`0x80070057`), leaving
Synthetic Incompatible and the map without FG. Native FG settings
continued to succeed. Live resolution recovery remains unsupported.
Linux Remote validation also passed: the connected detailed FG Inputs
table displayed all 15 resource rows per tagging path, with Ready/native
gameplay observations transitioning to Active/synthetic depth and MV and
stale RR observations on the map.

**Sleep suppression and FG mode:** See the [suppression comparison](#reflex-sleep-suppression-with-and-without-fg-december-26-2026) and [live FG mode experiments](#cyberpunk-fg-mode-experiments-december-27-2026).

### The Witcher 3 Remastered (GOG / D3D12 / Proprietary Engine)

D3D12, modern Streamline. Reflex probing previously observed repeated Off/On/On + Boost settings with zero explicit interval.

**October 8, 2026 — standalone FG probing:** the DRM-free GOG build was successfully acquired with **Launch + Inject** outside Galaxy and **Watch + Inject** through GOG Galaxy, including **FG-only probing** with Reflex disabled. Both `slDLSSGSetOptions` and optional `slDLSSGGetState` were intercepted; the FG plugin reported **2.14.1.0**.

Successful game requests included **2X** (`numFramesToGenerate=1`), **3X** (`=2`), and **6X** (`=5`) with `mode=On`. GetState reported a **6X maximum** (`numFramesToGenerateMax=5`) and Dynamic MFG support, but no captured `mode=Dynamic` requests. These settings/capabilities alone do **not** measure actual native-rendered or generated-frame output.

Entering/leaving menus produced explicit `Off` / `On` SetOptions calls. Fullscreen menu detection remained **unset** (`flags=0x00000000`) in the captures. UI recomposition was Yes when FG-On and No when FG-Off; updated multipliers appeared on returning to gameplay. Tens of thousands of identical SetOptions submissions were compressed as repetitions, separately from GetState and Reflex. Transient GetState presented-frame counts were not treated as persistent state changes.

**FG Off override outcome:** in gameplay menus, forwarding On over Off **did not keep FG running**. A monitor's ~225 FPS indicator from an earlier test was insufficient to identify actual rendered-versus-generated cadence; further output-rate measurement would require a suitable independent display metric.

**December 10 — Synthetic FG Inputs (.78–.79, protocol 24):** sequential frame-tag recognition and immutable private depth/MV resources preserved FG through gameplay menus, map and returned main menu after native activation. Initial main menu and loading screens are not guaranteed. Tester confirmed gameplay reentry and smooth 4X menu navigation; Escape overlay hitch also occurred without ReflexProbe intervention. Changing DLSS quality from native input 1280×720 to 1114×626 rejected synthetic preparation; restoring 1280×720 restored eligibility. No dynamic-resolution support or resource reallocation is claimed. This supersedes the earlier negative result only for the separate synthetic intervention. See [experimental history](ExperimentalFgInputs.md).

**December 11 — restored Synthetic FG Inputs (.98, protocol 32):** GOG Watch, Always. Native input size 1114×626. Paused-menu intervals reported Active and native returns Ready; live 4X/2X changes worked. The tester described menus as smooth in the expected interpolated manner. Escape-menu opening hitch increased with multiplier but also occurred with FG off; it is not established as a Synthetic FG-specific regression. This run does not establish live quality-change support.

**October 23 — VSync with FG:** In-game VSync Off and `SyncInterval=0`, with no explicit Reflex limit and NvCPL VSync Off, produced **over 1,200 FG-inclusive FPS**. This game can also enable in-game VSync while FG is active; the unbounded case is specifically its VSync Off configuration.

**December 26 — FG Force Apply branch (.111, IPC 37):** Both
Reflex and FG setters continued submitting at a high rate; the ordinary
live override took effect on a native call (5X to 4X, result 0; overlay
43 rendered / 172 FG-inclusive FPS). This game did not demonstrate a
need for a manual FG setter in the tested scene. See
[branch validation](#fg-force-apply-branch-validation-december-26-2026).

**December 27 — Ray Reconstruction (RR, .114–.116, IPC 39–40):**
SL 2.14.1.0. RR initially prevented native baseline validation or suspended
an established Synthetic baseline. Raw captures identified the native
20-tag and forced-Off 26-tag rendering sequences, plus the existing
eight-null clear-only sequence. Both rendering sequences contained the
expected second 1280×720 depth/MV pair (formats 19/34).

.116 recognizes these exact patterns alongside the original 8/14/8
sequences, checks the second depth/MV pair and forwards RR tags unchanged.
Portable pattern tests passed. With On (After Success), 2X and a
1067×800 private texture pair, the maintainer confirmed Synthetic
continuity in gameplay menus with RR enabled from startup and disabled
live (approximately 79 rendered / 158 inclusive in the Escape menu).
Returning to gameplay restored Ready; subsequent menu entry restored
Active. The pause-menu input table alternated between live RR observations
and cleared/unknown rows while FG remained functional. No resource
re-creation or compatibility rejection occurred in this run.

**RR test scope:** Cyberpunk also passed on its legacy tagging path.
Pragmata and Resident Evil Requiem use RR in the tested PT configurations,
with no need for Synthetic in the observed transitions: ordinary forced
On already maintained FG. The maintainer recalls the same ordinary
continuation in Indiana Jones and DOOM: The Dark Ages; their Vulkan
integrations are outside Synthetic's current D3D12 scope.

### Death Stranding 2 (Steam / D3D12 / Decima)

**December 23, 2026 — Reflex Force Apply (IPC 34):** The true main menu accepted a replay of the game's original Streamline request (4166 us, On + Boost). Changing the override from 6338 to 5833 us and pressing Force Apply changed the observed FPS from about 158 to 172; the explicit setter returned result 0. Removing the override and replaying restored 4166 us. See [cross-title Force Apply validation](#reflex-force-apply-validation-december-2324-2026) and [focus observations](#automatic-below-refresh-behavior).

**December 11 — restored Synthetic FG Inputs (.97/.98, protocols 31/32):** .97 was validated on DS2; the .98 Steam Watch run used Always and FG Input Tracing enabled, with native inputs at 1280×720. Menu intervals reported Active, returning Ready with native operation. Startup unload/reload before native activation did not initiate intervention. The last forced-Off interval reported Suspended as the game began quitting, then FG unloaded. This is recorded validation, not proof of uninterrupted generation in every transition.

**December 10, 2026 — .80 observation and .81 Synthetic FG Inputs validation (protocol 25).** Watch + Inject, local Streamline FG/Reflex 2.11.1.0, viewport 0, direct game IAT modern resolver. GetState reports maximum 6X and dynamic MFG support; native higher multipliers were subjectively stuttery in earlier play, not benchmarked here. Ordinary forced On retains FG in some scenes but not map/inventory and other menus.

Raw .80 showed separate setter/query and frame-token/constants/tag threads. Native FG submits five tags (MV, depth, HUDless, UI color/alpha, backbuffer); gameplay-active mask 0x0F, backbuffer null; disabled batch clears all five. A separate six-tag scaling batch continues to supply native depth/MV and constants in captured gameplay menus. Real depth fmt19 and MV fmt34 at 1280×720, single mip/array/sample; HUDless fmt28 and UI fmt29 at 1920×1080. Initial partial FG batch at 1920×1080 is rejected for preparation; SR Quality output 1920×1080 later explicitly observed. DRS flag Off does not imply invariant dimensions.

| .81 validation | Lower cap | 165 Hz |
| --- | ---: | ---: |
| Reflex interval / cap | 16944 us / 59.018 FPS | 6338 us / 157.778 FPS |
| FG SetOptions | 2789 | 10234 |
| FG GetState | 2791 | 10236 |
| SR SetOptions | 2040 | 7657 |
| Native scaling batches | 2040 | 7657 |
| Successful synthetic submissions | 1138 | 2558 |
| Displayed log lines | 222 | 226 |
| Reported preparation/API errors | 0 | 0 |
| Exit | 0 | 0 |

Both captures used Always, fullscreen menu detection Off, retention On, native 2X (override disabled in lower-cap run, forced 2X in higher-cap run). Private textures prepared at frame 845 / 2722 respectively. First native clear frame 981 / 3751, first synthetic submission 982 / 3752; separate threads mean exact setter/frame association is unproven. User confirmed FG persisted across gameplay menus, cargo and other screens and returned to native gameplay; at 165 Hz described operation as extraordinarily good. Returned main menu lost FG. Successful feature unload near exit in both captures is observed but not attributed specifically to menu entry. Initial native On is required; no startup bootstrap.

A small transition hitch was subjectively present with synthetic continuity, with native FG and no FG probing, and subsequently without native FG. No evidence requires a synthetic-path fix; additional latency has not been independently measured. GetState status OK and successful setters/submissions do not prove per-frame presentation. No DRS, higher-multiplier continuity, or post-unload recovery validation.

### A Plague Tale: Requiem (GOG / D3D12 / Proprietary Engine)

D3D12, legacy Streamline **1.0** plugin gateway. Setter calls roughly follow frame cadence and natively request zero interval in the tested modes. Reflex observation and explicit interval override work.

**Forced Boost performance collapse — PresentMon:** the game natively requested plain **Reflex On**, while ReflexProbe forwarded **On + Boost** with a forced **6329 µs (~158 FPS)** interval. During an approximately **29.6-second** capture, presentation progressively slowed toward ~30 FPS, recovering immediately when **On + Boost was selected natively inside the game's menu**:

| Approximate elapsed time | Present rate | Frame interval |
| --- | ---: | ---: |
| 0–4 s | ~158 FPS | ~6.33 ms |
| 5 s | 101.93 FPS | 9.81 ms |
| 7 s | 63.39 FPS | 15.78 ms |
| 10 s | 45.49 FPS | 21.98 ms |
| 13 s | 37.60 FPS | 26.60 ms |
| 16 s | 32.54 FPS | 30.73 ms |
| 18–26 s | ~30 FPS | ~33.33 ms |
| 27 s | 157.91 FPS | ~6.33 ms |

**GPU busy** measured approximately **2.353 ms at ~158 FPS** versus **2.384 ms at ~30 FPS**, while **GPU wait** increased from approximately **3.975 ms to 30.926 ms**. Nearly identical GPU busy times argue against a conventional increased GPU rendering workload and favor a pacing/waiting problem, but **do not isolate** the application, legacy Streamline integration, or driver as the source.

The immediate recovery when the game itself selected native On + Boost is particularly important: a visibly equivalent forwarded On + Boost mode and interval **did not produce equivalent runtime behavior** under interception. This is an SL1 Force Boost caveat, not a universal result for newer Streamline.

**October 22 — SL1 Reflex + DXGI post-regression retests:** With source tag `2026-10-22.41-separated-dxgi-discovery` (protocol 17), separate Reflex-only and **Reflex + DXGI** launches successfully acquired the `sl.reflex.dll!slSetConstants` gateway, retained original `frameLimit=0` versus forwarded **6329 µs** distinction, and exited with **code 0**. The combined run captured swap-chain creation, Present/Present1 and ResizeBuffers, with successful live SyncInterval and tearing-flag substitutions and more than **42,000 Present calls**. A longer run reached beyond **135,000 Present calls** and also exited cleanly. At 60 Hz with FG Off, the tester reported visible tearing when `ALLOW_TEARING` was permitted and its apparent suppression when forced Off with SyncInterval still 0, while the GPU remained busy. This **does not** verify all three probes together in an SL1 title or prove the physical scanout path.

### Blood of the Dawnwalker (GOG / D3D12 / UE5)

UE5.5.3 local build, D3D12, modern dynamically resolved Streamline. Frame Generation enabled caused an Off -> On pair with zero intervals; Frame Generation disabled caused one Off call. With G-SYNC + forced VSync, the FG/Reflex-On case exhibited the familiar ~225 FPS at 240 Hz. **Watch + Inject is runtime-confirmed through GOG Galaxy**: the watcher detected the launcher-created executable, injected successfully, and caught the later sparse Reflex startup calls.

**October 11, 2026 — fixed FG multiplier override:** The game submitted `numFramesToGenerate=1` (2X) rather than changing the count itself. With ReflexProbe substituting the count on game-originated `slDLSSGSetOptions` calls, 2X, 3X, and 4X returned `result=0` and were observed working; the tester also confirmed the distinct application/display rates using Steam's performance overlay after adding the DRM-free executable as a non-Steam game. 5X was observed to disengage FG, but the brief preserved log did not separately capture its failing setter. A 6X request (`numFramesToGenerate=5`) explicitly returned **`38` (`sl::Result::eErrorInvalidState`)**, including when the game was forwarding `mode=Off`; FG visibly disengaged. Returning to 4X restored `result=0` and working FG, without a game crash.

The game-local `sl.interposer.dll` reported **2.7.30.0**, while the NVIDIA NGX-loaded **`sl_dlss_g`** (and `sl_reflex`) plugin reported **2.14.0.0**. Tests used an **RTX 5090**, with the tester reporting NVIDIA driver **610.47**. **GetState interception was disabled**, so there is no captured `numFramesToGenerateMax` for Dawnwalker. The observed working ceiling of 4X suggests a title/runtime constraint, but file versions and result code 38 alone do not identify the exact cause. Do not generalize this title's FG-disengagement behavior to every game. **Normal tested Dawnwalker menus already kept FG running**, independently of an Off-to-On override; that is not evidence of a successful override.

**October 23 — DXGI/VSync/GetState:** With Reflex, FG SetOptions, optional GetState, and DXGI enabled (source tag `2026-10-22.44-shared-resolver-filter`), no explicit Reflex limiter, and NGX plugin **2.14.16.0**, FG GetState on **viewport 0** changed from `VSyncAvailable=Yes` to **No** (then **11,378** repeated calls) and reported **4X maximum**. The game's FG SetOptions called on **viewport 1**; forced 3X calls returned success. During focused FG gameplay with game `SyncInterval=0` and tearing permitted, generated-inclusive output exceeded **1,000 FPS**. Alt-tabbing also made the game submit `SyncInterval=1` / no tearing permission while disabling FG, with ~225 FPS observed. Crucially, while still **focused with FG running**, a live ReflexProbe override `SyncInterval=0 → 1`, `Flags=0x200 → 0` returned `HRESULT=0` and **~225 FPS** at 240 Hz, despite the GetState No report on another viewport. The session exited **code 0**. This documents the behavior, not a general claim about VSync support on every viewport.

### No Man's Sky (GOG / Vulkan / Proprietary Engine)

Vulkan + modern Streamline with an independent Reflex control. ReflexProbe successfully intercepted **10,674** settings calls in one state interval while counting **0 `slReflexSleep` calls**. A forced nonzero `frameLimitUs` was accepted with a successful result but did not impose the requested presentation limit. The game's own limiter is separate and pre-FG. Zero Streamline sleeps is therefore a concrete difference from Indiana Jones, although it does not by itself prove why the limiter is ineffective.

**October 22 — pre-FG limiter and live menu override:** The game-native frame limiter applies **before FG**. A 165 FPS native limit with 3X allows a theoretical **495 FPS** generated-inclusive rate; reducing the native limit to **53 FPS** targets **~159 FPS** with 3X. Starting the game with FG Off still allowed ReflexProbe's forced `slDLSSGSetOptions Off → On` to keep generation working in gameplay. Although the game **requests FG Off on Escape/menu entry**, the same override kept FG running and the animated, multiplayer-nonpausing menus smooth, avoiding a menu cursor running at the native 53 FPS limit. This is a successful forced Off override, not proof that the previously ineffective explicit *Reflex* limiter started working.

### Indiana Jones and the Great Circle (GOG / Vulkan / Motor)

Vulkan + modern Streamline, running MachineGames' **Motor** engine (a customized id Tech 7 fork). Reflex/Frame Generation behavior is gated behind DLSS as the selected upscaler: when DLSS is not selected, the Frame Generation option is hidden and the observed Reflex path is effectively absent. With DLSS active, the game repeatedly submits Reflex On with a zero interval at high frequency. In one 158 FPS run ReflexProbe observed **3,856 settings calls and 3,854 `slReflexSleep` calls**, consistent with approximately one setter and one sleep call per rendered frame during the active gameplay interval. Force Boost and frame-limit override both work, while the game's own limiter remains a separate pre-FG limiter.

**October 11, 2026 — fixed FG multiplier override and GetState capture:** In the DRM-free GOG build, the game's selected multiplier was left at **2X** while ReflexProbe substituted 2X, 3X, 4X, 5X, and 6X. The local `sl.interposer.dll` reported **2.7.32.0**; NVIDIA NGX-loaded `sl_dlss_g` and `sl_reflex` plugins reported **2.14.0.0**. With optional `slDLSSGGetState` interception enabled, **every captured GetState call reported `numFramesToGenerateMax=3` (4X maximum)**, `status=OK`, and `result=0`. Raw capture retained **1,904 GetState calls and 1,904 SetOptions calls** with no missing ordinals. GetState's `numFramesActuallyPresented` (shown in ReflexProbe as `framesPresentedSincePreviousGetState`) followed accepted 2X/3X/4X SetOptions overrides with values **2/3/4**, even though the game's own GetState *input options* continued to say `framesToGenerate=1` (the selected 2X). The returned presentation statistic, not that caller-supplied input field, is the relevant evidence of effective output.

When alt-tabbing away, the game's **own top-right performance metrics** could read **FG 1X**; the Raw log also captured intervals with GetState reporting **one presented frame**, meaning no extra generated frames in those sampled intervals. `mode=On` alone therefore does not guarantee that extra frames were presented on every call. Changes in these per-call presentation counts are deliberately excluded from **State changes** comparisons as transient telemetry; the first GetState call is still displayed, and unchanged persistent fields are summarized as repetitions. The **Detailed FG diagnostics** checkbox only changes SetOptions presentation, not GetState filtering.

Forwarding **5X** (`numFramesToGenerate=4`) and **6X** (`=5`) returned **`38` (`sl::Result::eErrorInvalidState`)** on repeated SetOptions calls (198 and 204 captured calls, respectively), while GetState continued to report a **4X maximum** and predominantly **four presented frames**. **Unlike Dawnwalker, Indiana Jones continued running FG at the last accepted 4X setting**: its in-game metric showed FG 4X, with perceived input behavior and GPU power savings consistent with FG remaining active. Those user-observed effects are distinct from a direct independent measurement of every physically displayed frame. The game displaying the changed 3X/4X values despite an unchanged 2X menu is strongly consistent with it deriving its performance readout from runtime presentation statistics, though the UI's exact implementation was not inspected.

**Scope:** `38` identifies invalid Streamline state; it is not a universal instruction to turn FG off. Indiana Jones's explicitly reported maximum of three generated frames explains why a request for four or five is unsupported in this tested integration, while Dawnwalker's precise limit remains unmeasured. Both games used an NGX feature plugin reporting 2.14.0.0; that common version is diagnostic context, not proof that the plugin version by itself imposes this limit.

### God of War (2018) (GOG / D3D11 / Proprietary Engine)

**December 23, 2026 — native NVAPI Force Apply:** Initial .103 replay eligibility rejected an otherwise accepted v1/44-byte request because the opaque reserved region was nonzero (reported mask `0x003FFFC4`). .105 (`2026-12-24.105-nvapi-force-apply-preserve-opaque`, IPC 34) preserved the alignment/reserved bytes instead of assuming they were zero. The game requested no explicit limit; the override was changed from 6338 to 5833 and then 16944 us via explicit `NvAPI_D3D_SetSleepMode` replays, both result 0. The maintainer confirmed success and the target exited with code 0. No claim of device-lifetime or driver-thread safety follows from this run.

D3D11 + native NVAPI Reflex, independent of whether DLSS is enabled. Runtime-confirmed Off / On / On + Boost observation, with `NvAPI_D3D_SetSleepMode` called only when the menu setting changes. While Reflex was On, `NvAPI_D3D_Sleep` counts tracked approximately frame cadence; during the captured Reflex-Off interval the sleep count was **0**, yet the forced `minimumIntervalUs` limiter remained effective. This demonstrates that, in this shipped native-NVAPI integration on the tested driver, application-observed per-frame sleep calls are not required for the explicit limiter to remain active while low-latency mode is Off. Force Boost and `minimumIntervalUs` override both work.

**October 23, 2026 — Native NVAPI Reflex + DXGI coexistence and menu VSync:** In source tag `2026-10-22.44-shared-resolver-filter`, the GOG D3D11 game was **Launch + Inject** acquired despite an initial `LoadLibraryW` owner/module-snapshot warning: DLL handshake recovered, and the injected plugin acquired `NvAPI_D3D_SetSleepMode` through the application's `GetProcAddress` IAT. Three observed native Reflex setters requested `On + Boost → On → On + Boost` with **explicit interval 0** throughout, all `result=0`; Sleep counting was disabled. DXGI detected a **two-buffer FLIP_DISCARD** swap chain (CreateSwapChainForHwnd, flags `0x800`), subsequent ResizeBuffers, and successful Present interception. Toggling the **game's own VSync** changed Present `SyncInterval=1, Flags=0` to `SyncInterval=0, Flags=0x200` at **15:25:08**, then back to `1, 0` at **15:25:12**; the tester observed ~**225 FPS** with VSync On and unrestricted output when Off. No DXGI overrides were enabled. Game exited **code 0**. **The current run did not test a nonzero explicit Reflex frame-limit override**, although older test sessions did establish it worked.

**Triple Buffering setting:** The game's Display menu offers **Triple Buffering On/Off independently of VSync**. Changing it produced no identified new state in ReflexProbe's current DXGI capture and no observed swap-chain buffer-count change; the chain remained reported as two buffers. This does **not** establish that the setting has no effect: the tool does not intercept application-side render-target buffering, `IDXGIDevice1::SetMaximumFrameLatency`, or all engine frame-queue controls. Buffer count, queued frames and engine internal buffering are distinct; God of War's exact implementation and any latency difference are **unmeasured**, not inferred to be an old `Maximum pre-rendered frames` slider.

**December 26 — Reflex Sleep suppression and Force Apply (.111, IPC 37):**
with Count off and Suppress installed at acquisition, gameplay
progressively slowed toward 30 FPS when Sleep was suppressed; disabling
Suppression restored the configured cap. The game still submitted only
one observed native setter during the shown capture. Force Apply changed
the initial interval 6338 us to 16944 us (59.018 FPS) and then 4444 us
(225.023 FPS), both result 0, during forwarding. See
[the cross-title suppression results](#reflex-sleep-suppression-with-and-without-fg-december-26-2026).
This is a separate test from earlier Reflex-Off / zero-observed-Sleep
behavior; no per-call Sleep totals are available for this run.

### Shadow Warrior 3 (GOG / D3D11 / UE4)

native NVAPI D3D Reflex. The outer `SW3.exe` is an Epic `BootstrapPackagedGame` wrapper, so Launch + Inject targets the wrong process and finds no Reflex path. Watch + Inject against the exact full path `SW3\Binaries\Win64\SW3.exe` catches the real game. SetSleepMode is submitted only on Reflex state changes; frame-limit override and Force Boost work. With Reflex Off, the captured Sleep count was **0** while the forced 6329 us (~158 FPS) limiter still worked. With Reflex On / On + Boost, Sleep counts were approximately frame-cadence. No Frame Generation path is present in the tested title.

**October 22 — native NVAPI + DXGI combined:** Source tag `2026-10-22.41-separated-dxgi-discovery` captured both native `NvAPI_D3D_SetSleepMode` and a DXGI flip-model chain. Forcing DXGI `SyncInterval 0 → 1` and `ALLOW_TEARING 0x200 → 0` returned `HRESULT=0`; Reflex Off / On / Boost settings and explicit 6329 µs override were separately observed. The D3D11 game exited **code 0**. FG probing was selected but **no FG function was observed**, so this is not evidence of a working FG path.

### Clive Barker's Hellraiser: Revival (Steam / D3D12 / UE5)

**October 19, 2026 — working Reflex limit and native FG-On policy across a long session.** The tester played approximately **2 hours 26 minutes** of this later UE5 title, including numerous pause and gameplay menus. **Watch + Inject** successfully acquired `Hellraiser-Win64-Shipping.exe` via its exact full path and resolved modern `slGetFeatureFunction` through the main executable's `GetProcAddress` IAT. The game-local `sl.interposer.dll` reported **2.9.0.0**, while the NVIDIA NGX-loaded `sl.reflex.dll` and `sl.dlss_g.dll` each reported **2.14.16.0**. The exact Unreal Engine minor version was not established from this test.

**Reflex frame limiting worked in actual gameplay.** The initial game requests changed from `mode=Off` to `mode=On`, both with `frameLimitUs=0`. ReflexProbe forwarded **6329 µs (~158.003 FPS)**, upgrading the On request to **On + Boost**; both setter calls returned `result=0`. The tester independently confirmed the cap was effective. This is the original frame-limit function of ReflexProbe, separate from its FG instrumentation.

**The game never submitted an FG Off request in this captured session.** Its first `slDLSSGSetOptions` call at **01:13:50** requested `mode=On`, `framesToGenerate=1` (**2X**), and `fullscreenMenuDetection=Off`. Over the remainder of the session, ReflexProbe compressed **461,156 identical further calls** for viewport **1** into a single repeat summary on exit at **03:40:14** (**461,157 calls total**, with no game-requested FG-mode change). The experimental **Always** Off-to-On override was enabled but never exercised: the game itself consistently requested On, including throughout a session with frequent pause menus. This establishes the native **requested FG policy**, not uninterrupted physically generated output in every menu.

**Runtime 3X override versus in-game controls:** The game's menu offers a general **Frame Generation** choice, including NVIDIA, AMD, and Intel options, but **no multiplier selector**; enabling FG initially required a game restart. The game submitted NVIDIA **2X** while ReflexProbe's fixed multiplier policy forwarded **3X** (`framesToGenerate=1 -> 2`), returning **`result=0`**. The same call also forwarded `retainResourcesWhenOff=Off -> On`; the game's own `fullscreenMenuDetection` was already Off, so forcing it Off changed nothing. The tester notes that editing Unreal Engine `.ini` configuration is another possible route to multiplier control, but this session did not test such an edit. **GetState was not intercepted**, and neither the reported maximum multiplier nor the physically presented 3X output was independently measured in this capture. FG SetOptions interception confirms that ReflexProbe supplied a 3X request unavailable through the game's own menu.

**October 23 — modern Streamline with Presentation disabled:** Under source tag `2026-10-22.44-shared-resolver-filter` / protocol 17, Watch remained armed for about **three hours** before detecting the actual Win64 game executable, then injected successfully. The main executable's `GetProcAddress` IAT resolved modern Reflex (interposer **2.9.0.0**, NGX Reflex **2.14.16.0**) and FG SetOptions (NGX FG **2.14.16.0**). The game submitted **exactly two observed Reflex settings calls**—Off and On, with On forwarded to On + Boost and `frameLimit=0 → 6329 µs`. FG submitted an On/2X request forwarded as On/**3X**, followed by **8,823 repeated SetOptions calls** (viewport 1); the process exited **code 0**. Steam independently showed **~53 native / 158 DLSS FPS**, monitor display **153–158 Hz**. Around **8,824** FG SetOptions calls in the ~176-second active interval average **~50.1/s**, consistent with but not proving one setter per native rendered frame, given imperfectly aligned timing. DXGI was not selected.

### Pragmata (Steam / D3D12 / RE Engine)

D3D12 + modern Streamline 2.8.0. Watch + Inject acquired the Steam-launched executable successfully on the tested Denuvo-protected build, the frame-limit override worked, and Reflex settings were submitted only on option changes while `slReflexSleep` continued at approximately rendered-frame cadence. The tested DRM configuration did not block ReflexProbe's injection/interception path; that observation is specific to this build and is not a claim about every Denuvo integration.

**October 12, 2026 — successful forced FG continuation:** after a successful native active SetOptions call established history, ReflexProbe converted later game-requested `mode=Off` into active `On` settings, retaining the last successful native frame count unless a selected fixed multiplier replaced it. Multiple converted calls returned **`result=0`**, including a tested **3X** forwarding configuration. Steam's overlay showed Frame Generation continuing while the game asked for Off; the tester reported **no artifacts**. The combination of captured successful requests and user-observed generated output makes this the strongest continuation result.

Pragmata also submitted an **initial Off call containing a nonzero native frame count** before any qualifying active state. The later **Always** policy permits forcing that first call On immediately rather than waiting for previous successful On/Auto history, and aggressive initial activation was also reported successful. That observation does not imply other games will behave the same way.

### Resident Evil Requiem (Steam / D3D12 / RE Engine)

**October 14, 2026 — successful FG Off-to-On continuation.** In the tested Steam release, **Watch + Inject** acquired `re9.exe` by its exact path and hooked the modern `slGetFeatureFunction` resolver through `re9.exe GetProcAddress IAT`. The game's `sl.interposer.dll`, `sl.reflex.dll`, and `sl.dlss_g.dll` reported **2.8.0.0**, the same reported Streamline version as the tested Pragmata integration. That version match alone does **not** establish identical RE Engine internals or explain their similar behavior.

**Reflex:** The game's initial On + Boost request contained `frameLimitUs=0`. ReflexProbe forwarded **6329 µs (~158.003 FPS)** and the setter returned **`result=0`**; the tester confirmed that the frame-rate override worked. Reflex Sleep interception was enabled. **FG capability:** optional `slDLSSGGetState` interception on viewport **0**, using `stateVersion=3`, reported `status=OK`, `maxFramesToGenerate=3` (**4X maximum**), and successful results. The game's own FG menu likewise exposes multipliers no higher than 4X. The observed MFG maximum is **not** a test of forcing unsupported 5X or 6X.

**FG mode experiment:** Initially the experimental Off override was disabled and game-requested Off was forwarded unchanged. A successful native `mode=On, framesToGenerate=2` request at **12:55:06** established the per-viewport active history. The operator then toggled **Override FG Off / After success** on, off, and on again **without changing the other active overrides**. Key excerpts (all `slDLSSGSetOptions` calls on viewport **0**):

```text
12:55:28  #17418  mode=Off (0),                         result=0
12:55:30  Override FG Off: After success enabled
12:55:30  #17630  mode=Off (0) -> On (1),              result=0
12:55:50  Override FG Off: disabled
12:55:50  #18900  mode=Off (0),                         result=0
12:56:01  Override FG Off: After success enabled
12:56:01  #20253  mode=Off (0) -> On (1),              result=0
```

The independent fixed **3X** multiplier, **Force Auto to On**, **fullscreen-menu detection forced Off**, and **resource retention forced On** remained enabled; the fixed Reflex limit and Force Boost were also active. This comparison specifically demonstrates that the **Off checkbox changed the forwarded mode while the other selected policies remained constant**, rather than attributing continued generation to an untested single setting. All quoted setters returned success, but the tester's separate observations are what establish the **realized FG-continuation outcome**.

**Observed result:** FG continued successfully when forcing On in the main menu, map, an inventory menu occupying roughly 30% of the screen, and multiple additional menus **including video playback**, with behavior comparable to Pragmata. This is a **successful FG Off override across the observed menu transitions**. Unlike the negative results in Cyberpunk 2077 and The Witcher 3 Remastered, ordinary game-requested menu Off calls could be overridden here while maintaining FG. This run establishes success for **After success**; it does **not** separately validate the aggressive **Always** startup mode.

**Additional diagnostics:** The first captured FG setter was game `mode=Off, framesToGenerate=1` (**2X**) while the fixed multiplier forwarded **2 generated frames (3X)**; mode remained Off because the Off override was not yet enabled. At **12:56:45**, another game `Off` call with native **2X** was forwarded as **On, 3X**, with the menu flag already Off and the retention flag changed from Off to On; it returned `result=0`. The session ended cleanly (`exit code 0`). The final diagnostics recorded **22,675 FG SetOptions calls**, **22,673 Reflex Sleep calls** since the first Reflex state, and a large GetState repetition run (**22,670 repeats since call #5**). Those high call counts are diagnostic context, **not** independent measurements of actual generated frames or their presentation rate. Transient GetState presentation counts were suppressed in State changes mode and must not be interpreted as a continuous FG presentation measurement.

### Deadzone: Rogue (Steam / D3D12 / UE5)

**FG Off override failure despite `result=0`.** Intercepted game-requested `Off` was forwarded as `On` and the API accepted the call, but generation **stopped**. GetState's presented-frame statistic dropped from **three** during active FG to **one** after the disabling transition; other tester-observed performance/display behavior agreed. Accepted SetOptions does not guarantee a corresponding generated output. The exact engine or resource-lifecycle cause was not established.

**December 11 — restored Synthetic FG Inputs (.98, protocol 32):** Steam Watch, GetState wrapped, After success. Menu intervals reported Active; game Reflex Off requests accompanying FG Off were forwarded On + Boost. Two forced-Off intervals without intervention coincided with alt-tab; the recorded interpretation is that native inputs apparently continued, not a confirmed cause. Startup remained a limitation: both saved FG and Reflex settings were observed Off until a graphics setting changed. The initial menu before native activation is not covered. This is a successful retest of the restored feature, not a reversal of the historical ordinary override failure.

### DOOM: The Dark Ages (Steam / Vulkan / id Tech 8)

DOOM is now one of the strongest modern Streamline/Vulkan reference integrations.

Steam Watch + Inject succeeds against the real game process. The tested build ships `sl.interposer.dll` and `sl.reflex.dll` 2.11.1. Changing `r_streamlineReflexMinFrameTimeUs` immediately creates a new captured Reflex state with the literal CVar value as the requested `frameLimitUs`.

A large capture produced:

```text
slReflexSetOptions total: 54639
slReflexSleep total:      54638
difference:                   1
```

Completed state intervals were essentially exact 1:1, strongly indicating that id Tech calls SetOptions and Sleep once per iteration of the same active frame loop. The one-call process-lifetime difference is consistent with exit after a final setter but before a corresponding sleep.

The game's exposed performance-statistics `Frame` counter is map-bound rather than process-bound. It resets across fresh map loads, Restart from Checkpoint, and other map-like state transitions, so a final in-game Frame value must not be compared directly with ReflexProbe's process-lifetime counts unless the measurement is deliberately restricted to one map interval.

Path tracing produced an initially confusing but important transition case. Enabling PT did **not** itself create a Reflex state change. Changing the Reflex-min-frame-time CVar under PT immediately produced the expected new SetOptions state and Sleep calls continued, yet the new nonzero limiter could remain visibly ineffective for several seconds before taking effect. In a later fixed-override run, the PT main menu did not visibly obey the forced 6329 us limit, but after loading a gameplay map the ~158 FPS cap engaged and remained solid. The CVar could still change requested state, but ReflexProbe's fixed override kept the effective interval at 6329 us.

One PT/Frame-Generation interval captured:

```text
2720 sleeps over ~35 seconds
≈ 77.7 sleeps/sec
displayed output ≈ 158 FPS
```

That is nearly a 2X relationship, matching the separate Dawnwalker evidence and strongly suggesting that Reflex Sleep tracks **real rendered frames**, not generated presentation frames, under 2X Frame Generation.

The current interpretation is therefore **not** “Path Tracing breaks Reflex.” The better model is that Frame Generation / renderer / presentation state determines whether the explicit Reflex limiter visibly governs final output, while PT can expose a delayed or state-transition “grace window.” Direct FG telemetry is needed to distinguish those states cleanly instead of inferring them from output FPS alone.

### Satisfactory (Steam / D3D12 / UE5)

Satisfactory exposed a real resolver-coverage hole in ReflexProbe rather than an environmental failure. The real engine process must be acquired through **Watch + Inject** because launching `FactoryGameSteam-Win64-Shipping.exe` directly fails; the bootstrapper is required even though the actual Reflex integration lives in the child engine process.

Build `2026-10-06.22-module-resolver-scan` generalized dynamic `GetProcAddress` interception beyond the main EXE to loaded non-system game / engine / plugin modules. That immediately found Satisfactory's previously invisible route:

```text
sl.interposer.dll: 2.7.30.0
resolver caller:    FactoryGameSteam-Core-Win64-Shipping.dll
sl.reflex.dll:      2.14.0.0 from NVIDIA NGX OTA cache
```

The decisive method report was:

```text
modern slGetFeatureFunction via FactoryGameSteam-Core-Win64-Shipping.dll GetProcAddress IAT
```

This proves that the earlier miss was not a missing Reflex integration and was not primarily a Watch timing failure. ReflexProbe had been watching only the main executable's dynamic resolver seam while this UE-derived integration resolved Streamline from another loaded game module.

Satisfactory also produced the first captured commercial example in this test set of a game deliberately using Reflex's own explicit frame limiter. On the main menu, with Frame Generation active, it repeatedly requested:

```text
mode=On
frameLimitUs=16666
≈ 60.002 FPS
```

That menu cap is not exposed as an independent user setting. With ReflexProbe forcing 6329 us, the same calls became effective at ~158.003 FPS, directly overriding the hidden 60 FPS policy. Satisfactory also has a separate conventional pre-Frame-Generation limiter whose normal default can remain unlimited.

The exposed **Frame Generation** option is tightly coupled to Reflex behavior. In the observed test, it was the only user-facing setting found that forced a new Reflex state. Turning Frame Generation Off submitted Reflex Off with a zero interval; turning it back On submitted Reflex On with a zero interval. Menu / initialization transitions also caused rapid `16666 -> 0 -> 16666` policy changes before settling.

Sleep-call counting was coherent but not yet a direct FG measurement. Long active intervals produced approximately:

```text
2708 sleeps / ~37 s ≈ 73.2 sleeps/s
1872 sleeps / ~26 s ≈ 72.0 sleeps/s
1245 sleeps / ~19 s ≈ 65.5 sleeps/s
```

Captured Reflex-Off intervals produced **0 sleeps**. The active rates are consistent with the existing Dawnwalker / DOOM hypothesis that Reflex Sleep follows rendered-frame rather than FG-inclusive cadence under 2X FG, but this particular older Reflex-only sample remains inferential even though newer ReflexProbe builds now support direct FG telemetry.

**Later FG experiments:** Satisfactory's fixed multiplier override demonstrated **3X and 4X** working despite an exposed default 2X setting. Similar multipliers may also be selectable through Unreal Engine configuration files; the API intervention remains useful diagnostically. In contrast, forcing a game-requested **FG Off** to **On** **did not keep generation running**, even though the forwarded request was accepted. The game also changed Reflex mode during the transition, complicating attribution. An NVIDIA driver-profile override initially interfered with multiplier testing and was reset before the successful 3X/4X results were attributed to the forwarded settings.

**October 23, 2026 — DXGI SyncInterval and GetState VSync capability (full supplied log):** Source tag `2026-10-22.44-shared-resolver-filter`, protocol 17, with Reflex, FG SetOptions/GetState and DXGI selected. Satisfactory's **`slDLSSGGetState #1` at 14:23:06** returned **`VSyncAvailable=Yes`** on **viewport 0**, `stateVersion=3`, `maxFramesToGenerate=3` (**4X max**), `result=0`. After **1,099 repeated calls**, **GetState #1101 at 14:23:25** reported **`VSyncAvailable=No`**, also on **viewport 0**; **12,728 further calls** repeated that No state through 14:25:21. FG **SetOptions used viewport 1** throughout, e.g. first `mode=Off → On` at 14:23:07 and `mode=Auto → On` at 14:23:25. Local Streamline interposer **2.7.30.0**, NGX Reflex/FG plugins **2.14.16.0**—the same versions and Yes → No / viewport 0 versus 1 pattern observed in Dawnwalker.

Without the live DXGI override, the game submitted **both** `SyncInterval=0, ALLOW_TEARING` and intermittent native `SyncInterval=1, Flags=0` during startup/menu transitions; no particular transition cause is assigned to those native requests. During the FG-enabled above-refresh interval it normally submitted **SyncInterval 0**. At **14:24:07**, ReflexProbe enabled forced SyncInterval 1; at **14:24:08**, **DXGI Present #13686** recorded `SyncInterval=0 → 1`, `Flags=0x200 → 0`, `HRESULT=0`. The tester independently observed FPS fall from well above **240 Hz** to approximately **225 FPS** with FG enabled, despite the No capability state reported on the *other* viewport. No exact uncapped FPS or exact displayed-frame timing is claimed. Target exited **code 0**. This is a frame-pacing observation, **not** a reversal of the earlier failure to preserve FG through game-requested Off transitions.

### The Talos Principle 2 (Steam / D3D12 / UE5)

**October 12, 2026 — Reflex frame-limit override works.** The tested UE5 build accepted ReflexProbe's `frameLimitUs=6329` override (approximately **158.003 FPS**), and the tester confirmed that the **explicit Reflex frame limit actually governs the frame rate**. This is the original primary purpose of ReflexProbe, distinct from the later Frame Generation experiments. The captured Reflex transition from the game's `mode=Off, frameLimitUs=0` to `mode=On, frameLimitUs=0` was forwarded with the requested 6329 µs interval and, for On, Force Boost; both setter calls returned `result=0`.

**Frame Generation remains enabled in menus by the game's own policy.** The Talos Principle 2 did not automatically disable FG in menus when first tested and still does not in the updated build. The **experimental FG Off-to-On override was disabled** for this session: continued FG in menus is not an achievement of that override. The log contains a game-requested Off call later in the session, but it does not establish a menu-triggered disable; the tester's observation concerns ordinary menu navigation. This is a useful UE5 counterexample to games that deliberately turn FG Off at menu transitions.

The game originally shipped on **Unreal Engine 5**; its earlier Multi Frame Generation support reached **4X**, and a later update added **5X and 6X**. The tested build's local `sl.interposer.dll`, `sl.reflex.dll`, and `sl.dlss_g.dll` report **2.11.1.0**. `slDLSSGGetState` reported `stateVersion=4`, `maxFramesToGenerate=5` (**6X maximum**), and `dynamicMFGSupported=Yes`. The game explicitly submitted `framesToGenerate=5` (6X); while ReflexProbe's fixed 3X multiplier override was active, this was forwarded as 3X. After the multiplier override was disabled, the game's own `mode=On, framesToGenerate=5` call was forwarded unchanged and returned `result=0`. The reported 6X capability and successful setter are not, by themselves, a measurement of every physically presented generated frame.

Watch + Inject acquired `Talos2-Win64-Shipping.exe` via the game's main `GetProcAddress` IAT. SetOptions used viewport **1**, while the intercepted GetState calls reported viewport **0**; that distinction prevents equating the displayed GetState transient presentation count with direct confirmation of the configured viewport's output.

**October 23, 2026 — native menu VSync and forced DXGI SyncInterval:** With NVIDIA Control Panel VSync Off, the game correctly exposed an effective **VSync toggle while FG was enabled**, alongside a `stateVersion=4` GetState on **viewport 0** reporting `VSyncAvailable=Yes`, `dynamicMFGSupported=Yes` and `maxFramesToGenerate=5` (**6X maximum**). GetState remained stable through **26,832 repeated calls**. The title's local interposer, Reflex and FG DLLs each reported **2.11.1.0**. Its game menu submitted `framesToGenerate=5` (**6X**), but **ReflexProbe's fixed 3X multiplier override was active**, forwarding `5 → 2` on SetOptions (viewport **1**). Thus this session verifies VSync with 3X forwarding and reports 6X capability; it does **not** independently verify VSync while 6X is actually forwarded.

With game VSync **Off**, the game requested `DXGI Present SyncInterval=0, Flags=0x200 (ALLOW_TEARING)` and the tester observed **over 900 FPS**. Enabling in-game VSync resulted in native `SyncInterval=1, Flags=0` at **14:43:39**, with ~**225 FPS** at 240 Hz. Turning the game setting Off returned to `SyncInterval=0` at **14:44:17** and output rose. With the game still requesting zero, enabling ReflexProbe's live override at **14:44:34** forwarded `SyncInterval=0 → 1, Flags=0x200 → 0` (Present #52618), returned `HRESULT=0`, and restored ~**225 FPS**. All tests were in one process; it exited **code 0**. No in-game frame-limiter-to-Reflex correspondence was tested in this run; historical **explicit Reflex override** success remains a separate established result.

**FG Off nuance:** Unlike the earlier ordinary menu testing (with Off override disabled), this session had **Override FG Off: Always** active. The game requested Off at **14:41:27**, **14:43:44**, and **14:44:32**, each forwarded as On and accepted. The next game On requests arrived at **14:43:27**, **14:44:06**, and **14:44:35**: approximately **120 s**, **22 s**, and **3 s** of *game-requested Off state*, respectively. These are **not measured durations of FG actually being disabled**, nor proof those requests were triggered by ordinary pause-menu navigation. We should not characterize the game's historical native FG continuity as universal, or infer Croteam's intentions from the calls alone.

### Hogwarts Legacy (Steam / D3D12 / UE4)

Hogwarts Legacy is a useful historical bridge specimen: it shipped as a **heavily customized late Unreal Engine 4** title in February 2023 with the original RTX 40-series style of ordinary 2X Frame Generation, then later received modern Multi Frame Generation support after the RTX 50-series launch. The current tested build supports 2X / 3X / 4X Frame Generation once FG has been enabled; turning the user-facing FG setting from Off to On or fully back Off requires a restart, while switching between active multipliers does not. This settings-menu restart requirement is separate from the temporary FG Off requests the game issues around menus.

The current build uses D3D12 and resolves modern Streamline through the main executable:

```text
resolver caller:    HogwartsLegacy.exe
sl.interposer.dll:  2.6.10.0
sl.reflex.dll:      2.14.0.0 from NVIDIA NGX OTA cache
```

The observed interception method was:

```text
modern slGetFeatureFunction via HogwartsLegacy.exe GetProcAddress IAT
```

Hogwarts also has its own separate frame-rate limiter. Changing that limiter produced **no Reflex state change**. When configured below ReflexProbe's forced 6329 us (~158.003 FPS) Reflex ceiling, the game's own limiter capped the title further, confirming two independently effective limiting stages.

The more important Reflex behavior is the Off state. During a long captured Reflex-Off interval, Hogwarts produced **0 `slReflexSleep` calls**. After Reflex was enabled, Sleep calls immediately appeared at high frequency; later Off states again produced 0, and re-enabling Reflex restored the calls. Because ReflexProbe had already intercepted and counted thousands of `slReflexSleep` calls before the Off transition, the zeros are not explained by missing the sleep-function resolution.

Despite those zero Sleep calls while Reflex was Off, ReflexProbe's forced nonzero `frameLimitUs` remained effective. This independently reproduces the same key result already seen in God of War's native NVAPI D3D11 path: **application-observed per-frame Reflex Sleep calls are not required for an already-configured explicit Reflex limiter to keep governing frame cadence**. Hogwarts extends that result to modern Streamline on D3D12.

Changing the exposed 2X / 3X / 4X Frame Generation multiplier did not itself produce a Reflex state change. This is consistent with FG policy changing independently while Reflex remains enabled.

**FG Off override success:** in the user's testing, overriding the game's temporary **FG Off** requests to **On** successfully kept DLSS Frame Generation operating throughout **all tested menus**, just as observed in Pragmata. Hogwarts is therefore a second concrete positive example of choosing to keep FG active during ordinary menu navigation. The game's **heavily customized UE4 integration** is substantially unlike a stock UE4 implementation, so this result must **not** be generalized to UE4 titles as a group. This records continued FG operation throughout the tested menus; **Always** was not separately exercised.

**October 23 — D3D12 VSync/FG comparison:** With driver VSync Off, the game's DXGI chain requested `SyncInterval=0` and `ALLOW_TEARING=On`; with **3X FG** and an **explicit Reflex limit of 0**, Steam showed approximately **304 native / 911 FG-inclusive FPS** (well above 240 Hz). Forcing **SyncInterval 1** through ReflexProbe while FG remained enabled restored approximately **225 FPS**; captured Present calls forwarded `0 → 1` and `Flags 0x200 → 0` with `HRESULT=0`. A separate GetState check reported **VSyncAvailable=Yes**. Hogwarts did **not** expose an effective in-game VSync option with FG. The explicit Reflex **158 FPS** override also worked independently (`frameLimit 0 → 6329 µs`); disabling it forwarded 0 unchanged. Because uncapped output was also seen without the DXGI live override in other titles, prior SyncInterval toggling is **not established** as the cause of the uncapped behavior.

### The Last of Us Part II Remastered (Steam / D3D12 / Proprietary Engine)

**October 14, 2026 — mixed FG Off override outcome, working Reflex limiter.** The PC version launched on **April 3, 2025**, with ordinary Frame Generation supported but **without native Multi Frame Generation**. Naughty Dog / Nixxes added MFG for supported RTX 50-series cards in [PC Patch 1.4, May 19, 2025](https://feedback.naughtydog.com/hc/en-us/articles/37637021167124-The-Last-of-Us-Part-II-Remastered-PC-Patch-1-4), alongside DLSS 4 Transformer upscaling and a **Max Generated Frames** setting. This preliminary experiment used the Steam build, D3D12, and the game's proprietary engine.

**Acquisition and capabilities:** **Watch + Inject** acquired the game process `tlou-ii.exe`. The first Reflex backend discovery initially lacked a module path, but the actual `slReflexSetOptions` interception identified `sl.reflex.dll` **2.7.2.0**, resolved via **`tlou-ii.exe direct IAT`**. FG `sl.dlss_g.dll` also reported **2.7.2.0** through the same direct-IAT path. Both `slDLSSGSetOptions` and optional `slDLSSGGetState` were acquired. GetState on viewport **0** reported `stateVersion=3`, `status=OK`, `maxFramesToGenerate=3` (**4X maximum**), and successful results.

**Reflex:** The game submitted `mode=On + Boost, frameLimitUs=0` and ReflexProbe forwarded **6329 µs (~158.003 FPS)** with `result=0`. The tester confirmed that the explicit Reflex frame limit worked. Reflex Sleep call counting was **disabled at acquisition**, so this capture provides no Sleep-call cadence measurements.

**Three FG behaviors within one game:**

- **Animated main menu:** The game's opening menu contains a continuously rendered 3D boat scene, and **FG remained enabled natively** without needing to override Off.
- **Paused gameplay menu:** Pressing Escape normally stopped FG. Enabling **Override FG Off / After success** kept FG operating in that menu. The tester also explored backpack, notes, tutorial images, and other game/menu screens; the in-game menu override worked across those observed interactions. No video-playback menu was encountered.
- **Loading screens:** The game disabled FG during loading. **Forcing an Off request to On did not keep FG operating** through the loading transition.

**Captured mode history:** The first successful native `On` configuration established history on viewport **0**. With **Override FG Off** initially disabled, the game made ordinary Off and On transitions. Enabling **After success** at **13:56:53** then changed the forwarded mode for subsequent Off calls:

```text
13:55:46  FG SetOptions #1:    mode=On (1),  framesToGenerate=2 (3X), result=0
13:56:43  FG SetOptions #5056: mode=Off (0), framesToGenerate=2 (3X), result=0
13:56:46  FG SetOptions #5474: mode=On (1),  framesToGenerate=2 (3X), result=0
13:56:48  FG SetOptions #5611: mode=Off (0), framesToGenerate=2 (3X), result=0
13:56:53  FG policy: Override FG Off / After success enabled
13:56:53  FG SetOptions #6325: mode=Off (0) -> On (1), framesToGenerate=2 (3X), result=0
13:56:58  FG SetOptions #6532: mode=Off (0) -> On (1), framesToGenerate=2 (3X), result=0
```

The game itself submitted **`framesToGenerate=2` (3X)** throughout these sampled states. ReflexProbe's fixed multiplier policy also selected **3X**, so this capture does **not** demonstrate a changed multiplier; it verifies the **Off → On mode substitution**. The game already requested **`fullscreenMenuDetection=Off`** and **`retainResourcesWhenOff=On`**; those flags appeared unchanged under the selected overrides. The loading failure despite accepted Off → On requests distinguishes **successful SetOptions forwarding** from FG actually running.

**Session end:** The log showed **7,005 or more FG SetOptions calls** during the experiment and ended with `Target exited with code 1`. No crash diagnosis is inferred from that exit code alone. The GetState stream reported `1 repeated calls since ... #1`, but the State changes display did not establish a continuous physically presented/generated frame count. The main outcome is an intentionally **mixed, scene-dependent FG continuation result**, not a blanket failure of the hook.

### Marvel's Spider-Man 2 (Steam / D3D12 / Proprietary Engine)

**October 14, 2026 — native FG continuation, working Reflex limiter and 3X override.** The Steam PC release launched **January 30, 2025** without Multi Frame Generation, although ordinary DLSS Frame Generation and Ray Reconstruction were supported. [Patch 10, May 22, 2025](https://steamcommunity.com/ogg/2651280/announcements/detail/530973313390870871), added NVIDIA DLSS 4 Transformer support, **Multi Frame Generation**, and the **Max Generated Frames** setting for supported RTX 50-series GPUs. The tested later Windows executable reports version **2.810.0.0** in Event Viewer. The PC port uses Insomniac's proprietary engine, and a launcher is integrated into the same `Spider-Man2.exe` as the renderer.

**Acquisition and capability:** Steam **Watch + Inject** captured the D3D12 process through `Spider-Man2.exe GetProcAddress IAT`. `sl.interposer.dll`, `sl.reflex.dll`, and `sl.dlss_g.dll` all reported **2.7.2.0**. Both FG SetOptions and optional GetState were intercepted; GetState on viewport **0**, `stateVersion=3`, returned **status OK**, `maxFramesToGenerate=3` (**4X maximum**) and `result=0`.

**FG remains On natively in menus:** The game submitted **`mode=On` throughout the captured gameplay and menus**, with **no FG Off requests**; **Override FG Off was disabled**. FG therefore stayed active without needing an Off-to-On intervention. The game also submitted **`fullscreenMenuDetection=Off`** and **`retainResourcesWhenOff=Off`**. ReflexProbe independently forced resource retention On, but no game Off request occurred, so retention is not required to explain the observed continuity. The tester observed **no visual artifacts or menu-related FG stutter**.

**Working overrides:** The initial game Reflex request `mode=On, frameLimitUs=0` was forwarded as **On + Boost** with **6329 µs (~158.003 FPS)**, returned `result=0`, and the explicit limiter worked. The FG fixed **3X** multiplier also worked, including while the game's requested multiplier changed from 2X to 4X:

```text
13:07:30  FG SetOptions #1:    mode=On, framesToGenerate=1 (2X) -> 2 (3X),
                             fullscreenMenuDetection=Off, retainResourcesWhenOff=Off -> On, result=0
13:08:54  FG SetOptions #4351: mode=On, framesToGenerate=3 (4X) -> 2 (3X),
                             fullscreenMenuDetection=Off, retainResourcesWhenOff=Off -> On, result=0
```

**Reproducible shutdown access violation:** After a delayed **3–4-second** exit with no prior visual artifacts, the initial run exited with **3221225477 (`0xC0000005`)**. Windows Event Viewer identified **`sl.interposer.dll_unloaded`** version **2.7.2.0**, fault offset **`0x0003A8F1`**, in process **6532 (`0x1984`)**, matching the Watch-acquired game. Two further runs also crashed on shutdown: **Reflex probing and overrides enabled, FG probing disabled**, followed by **Reflex probing alone with no overrides and FG probing disabled**. Thus, **neither FG probing nor active overrides is necessary** for this shutdown crash. All runs still involved ReflexProbe injection, so the results do not isolate the cause to the uninstrumented game, Streamline, or the probe. The unloaded-module association is compatible with a module-lifetime/shutdown-order problem but does not prove one.

## Resolver discovery and regression

Some games do not statically import the modern Streamline resolver, and the code that performs dynamic resolution is not necessarily the main executable.

ReflexProbe now has two modern catches:

1. patch a normal import of `slGetFeatureFunction` from `sl.interposer.dll` wherever it appears in a loaded module;
2. patch imported `GetProcAddress` slots across loaded **non-system game / engine / plugin modules**, pass every unrelated lookup through untouched, and substitute `slGetFeatureFunction` only when that symbol is resolved from `sl.interposer.dll`.

The broader resolver scan was added in build `2026-10-06.22-module-resolver-scan`. It deliberately leaves Windows system modules, `ReflexProbe64.dll`, and `sl.interposer.dll`'s dedicated SL1 plugin-gateway path alone. It also refuses to overwrite a `GetProcAddress` IAT slot that no longer points at the canonical Kernel32 resolver, avoiding blind interference with another injector or overlay that already owns that slot.

Blood of the Dawnwalker confirmed the original dynamic path from the main executable. Its local interposer reported `2.7.30.0`, while the loaded Reflex implementation came from NVIDIA's NGX model cache and reported `2.14.0.0`.

Satisfactory then proved why module-wide dynamic discovery is necessary. The main `FactoryGameSteam-Win64-Shipping.exe` process was injected successfully but the old main-EXE-only resolver interception saw nothing even though `sl.reflex.dll` was loaded. The broadened scan immediately found that `FactoryGameSteam-Core-Win64-Shipping.dll` was the module resolving `slGetFeatureFunction`. The interception-method report now includes the actual caller module so this topology is visible in copied logs rather than inferred afterward.

Arming a dynamic-modern `GetProcAddress` interception is **not** treated as completed Reflex discovery. The injected worker continues scanning loaded modules until a concrete Reflex path is captured. This preserves the legacy SL1 case where `sl.interposer.dll` appears later and must have its own `GetProcAddress` import patched before `sl.reflex.dll!slGetPluginFunction("slSetConstants")` is resolved.

The broadened resolver change was regression-tested successfully against three structurally different existing paths:

- **God of War (2018):** native NVAPI D3D path remained healthy, including Force Boost, explicit interval override, and optional Sleep counting.
- **A Plague Tale: Requiem:** Streamline 1.x plugin-gateway interception remained healthy and was not trampled by the modern module scan.
- **DOOM: The Dark Ages:** modern Streamline 2.11.1 Watch interception remained healthy and still resolved through the main EXE, now reported explicitly as `DOOMTheDarkAges.exe GetProcAddress IAT`.

This matters for launcher / Watch mode because a title that submits Reflex options only once or twice at startup must be intercepted before those calls occur, and the relevant resolver can live in a game DLL rather than the process image itself.

### Acquisition hardening: Launch + Inject

An intermittent false failure was reproduced specifically with **Launch + Inject**. The remote `LoadLibraryW` call completed and `ReflexProbe64.dll` went far enough to connect to the controller mapping and publish its injected build stamp, but the controller's single immediate Toolhelp module snapshot still failed to report `ReflexProbe64.dll`. Launch then treated the already-running injection as failed and terminated the game. The failure reproduced even after an earlier successful launch with the same binaries, so it is not considered a fresh-build-only problem.

The hardening is deliberately narrow to reduce regression risk. The existing remote-thread wait, LoadLibrary address calculation, injection mechanics, and immediate module check remain unchanged. Only **Launch + Inject** receives a fallback verification window after an initial module-snapshot miss: for up to one second the controller accepts either the DLL becoming visible in Toolhelp or the injected DLL's existing shared-memory build-stamp handshake as positive proof that injection executed. The remote thread exit code is retained for failure diagnostics but is not used as the sole x64 success test. **Watch + Inject and the historical Attach implementation kept their existing one-shot verification behavior unless testing showed that they needed the same fallback.** Attach is now in progress and not exposed in the current interface.

Attach (in progress; no current UI entry point) remains unverified in the historical commercial-game pass. Even a successful late injection cannot retroactively observe a previously issued startup-only setter or replace an already-cached function pointer.

## Instrumentation and maintenance notes

### Capture behavior

ReflexProbe has two **capture modes**, not a capture-versus-display filter.

#### State changes

**State changes** is the default gameplay mode.

Intercepted calls are forwarded and examined, but identical settings calls are not individually retained in State changes mode. Reflex, FG SetOptions, and FG GetState have separate state runs and repetition counters; FG is keyed by viewport.

- New-state lines use compact **`+ Reflex State:`**, **`+ FG SetOptions:`**, **`+ FG GetState:`**, and **`+ DXGI Present`** markers; completed repetition runs use **`-`**. The startup banner explains both;
- repeated calls and changes confined to fields suppressed by the compact FG view do not each print a new visible state;
- repetition summaries refer to the preceding **numbered API call** and (for FG) **viewport**; optional Reflex Sleep summaries refer to their preceding Reflex settings call;
- no zero-repetition line is printed, and pending counts are flushed on state/display/capture changes or target exit;
- compact FG shows original **requested → forwarded** fields (unchanged values printed once); Detailed FG diagnostics exposes the complete SetOptions fields and Raw debug is fully detailed.

This makes the normal gameplay footprint essentially independent of whether an engine calls the Reflex setter twice per launch or hundreds of times per second for hours.

#### Raw debug

**Raw debug** is an explicit debugging/tuning mode.

Selecting it starts a new raw capture from that point forward. ReflexProbe does not reconstruct or pretend that calls from before Raw debug was selected were captured. Every subsequently drained Reflex setter, FG SetOptions, or FG GetState event is displayed individually and retained in a fixed **131,072-event RAM ring**. When **Count Reflex Sleep Calls** is enabled, each wrapped sleep call is also displayed and retained individually. Settings and sleep calls keep separate call numbers even though they share the same transport ring. Once the ring is full, the oldest retained raw calls are overwritten by new ones.

The ring is allocated only when Raw debug is selected; retained memory use is bounded. Live raw text is still batched at the controller's 50 ms poll cadence, so the Win32 EDIT control receives at most about 20 batch appends per second rather than one mutation per Reflex call.

Switching from State changes to Raw debug first closes the current compressed state run. Switching back stops raw retention and starts a fresh state-change run with the next Reflex call. The most recent raw ring remains in RAM until it is cleared, replaced by a new Raw debug session, or the controller exits.

The **Clear** button empties the visible status log, frees any retained Raw debug ring, and reprints startup diagnostics so a new diagnostic pass can begin without restarting ReflexProbe. It is intentionally available only while idle: it is disabled while a target is injected and while Watch is armed, so Clear never races the injected DLL's 4096-event shared transport ring or discards a live state/sleep-count run.

**ReflexProbe never writes capture data to disk.** There is intentionally no capture logger or export path. SSDs must live.

The shared transport between the injected DLL and controller remains a fixed 4096-event ring. If the controller is ever lapped, it reports the exact number of lost calls and marks capture continuity as broken rather than silently pretending the stream was complete.

### Supported interception paths

#### Modern Streamline (2.x+)

The injected DLL intercepts `slGetFeatureFunction`, either from a normal loaded-module IAT import or through the narrowly scoped loaded-module `GetProcAddress` path described above. When the game asks for `slReflexSetOptions`, ReflexProbe keeps the genuine NVIDIA function pointer and returns a wrapper that observes requested/effective Reflex mode and frame-limit state. When **Count Reflex Sleep Calls** was selected for the target acquisition, the same resolver can also return a thin `slReflexSleep` wrapper used only for call counting. If counting was not selected, ReflexProbe returns the genuine sleep function pointer untouched. The wrapper can independently replace `frameLimitUs` and upgrade only `eLowLatency` (On) to `eLowLatencyWithBoost`; Off and an existing On + Boost request are left unchanged.

#### Native NVAPI D3D Reflex

Pre-Streamline D3D integrations configure Reflex through `NvAPI_D3D_SetSleepMode`. ReflexProbe patches only the main executable's NVAPI resolution seam: a normal `nvapi_QueryInterface` IAT import, a dynamically obtained `nvapi_QueryInterface` through the already-narrow application `GetProcAddress` hook, or a direct `NvAPI_D3D_SetSleepMode` import if one exists. It recognizes NVIDIA's public SetSleepMode interface ID `0xac1ca9e0` and returns a narrow wrapper for that one function. It does not modify code bytes inside `nvapi64.dll`.

The NVAPI request is normalized into the same Off / On / On + Boost plus requested/effective interval telemetry used by the Streamline backends. When **Count Reflex Sleep Calls** was selected for the target acquisition, native `NvAPI_D3D_Sleep` interface ID `0x852cd1d2` is wrapped for the same optional call counting; otherwise the genuine sleep function is left untouched. Frame-limit override changes `minimumIntervalUs`; Force Boost changes only a native request with low-latency mode enabled and Boost disabled. The caller's complete versioned sleep-mode structure is copied and preserved around those fields.

#### Legacy Streamline (1.x)

Streamline 1.x has another layer between the game's public API and Reflex itself. NVIDIA's `sl.reflex.dll` exports `slGetPluginFunction`, and the Streamline loader asks that gateway for the plugin-private `slSetConstants` function that consumes `ReflexConstants`.

ReflexProbe therefore has two SL1 catches:

1. **Primary SL1 path:** patch only `sl.interposer.dll`'s imported `GetProcAddress`; substitute the plugin gateway when it resolves `sl.reflex.dll!slGetPluginFunction`, then substitute the returned `slSetConstants` function.
2. **Fallback SL1 path:** intercept the older public `slSetFeatureConstants` entry point for Reflex feature ID `3` when a title uses it directly.

The old `ReflexConstants` ABI is defined locally with compile-time layout checks. This path is confirmed working in **A Plague Tale: Requiem**, whose local `sl.reflex.dll` reports version `1.0.0.0`.

### Build identity and regression diagnosis

Every controller run records:

- a human-readable source tag and protocol version
- the controller compile timestamp
- SHA-256 of the running `ReflexProbe.exe`
- SHA-256 of the sibling `ReflexProbe64.dll`
- the compile timestamp reported by the actually loaded injected DLL

The hashes make stale or mismatched local binaries obvious. Interception-method metadata is tracked per resolver/backend path rather than through one shared mutable label, so discovering an unrelated NVAPI path cannot overwrite the method later reported for a Streamline hook (or vice versa).

### Historical sleep-wrapper switches

Earlier diagnostic builds had startup-global `--wrap-reflex-sleep` and `--no-wrap-reflex-sleep` switches implemented with `CommandLineToArgvW`. Those switches and their Shell32 dependency were intentionally removed when sleep interception became an acquisition-time UI choice. The last pre-removal implementation is preserved in Git history at commit `63021c8d3c8f727bdaa7733364eac122589410e5`; the original sleep-counting implementation began at `34f7a00dcf84e0f0f60bb74dbbe46bda53d06de4`. If ReflexProbe needs command-line options again, that working parser can be recovered without keeping unused plumbing in the current binary.

### Remaining experimental questions

ReflexProbe's direct `slDLSSGSetOptions` and optional `slDLSSGGetState` interception is **implemented**, not future work. Outstanding questions concern why **Pragmata, Hogwarts Legacy, Resident Evil Requiem, and No Man's Sky** maintain FG after ordinary forced active requests while **Deadzone: Rogue, Satisfactory, Cyberpunk 2077, and The Witcher 3 Remastered** did not in the original ordinary-override tests. Separate historical synthetic experiments demonstrated continuity in selected scenes of Cyberpunk, Deadzone, Witcher 3 and Death Stranding 2. All four were subsequently revalidated with the supported Synthetic FG Inputs feature on .98; see the [December 11 validation](#synthetic-fg-inputs-validation-december-11-2026) and [historical findings](ExperimentalFgInputs.md). The original ordinary override failures remain valid. **The Last of Us Part II Remastered** adds a within-game contrast: an Off override works in paused gameplay menus but does not sustain FG during loading. **Dawnwalker, Marvel's Spider-Man 2, and Hellraiser: Revival** are separate examples with no menu-related FG Off requests in the cited captures; **Talos 2 had older native-continuation observations but later submitted Off requests while the override was active**. Independent Reflex state changes, game-managed resource lifetime, and actual presentation remain difficult to isolate from an accepted configuration call alone. Overriding retention does not block `slFreeResources()`.

Additional tests could investigate 5X/6X support limits, NVIDIA driver-profile interference, and genuine capabilities of legacy Streamline implementations. Native Vulkan `VK_NV_low_latency2` interception and SL1 Sleep counting are not currently implemented.

The test set does not establish the underlying driver pacing mechanism for the Reflex-Off / zero-Sleep / working-limit cases, nor does it identify why No Man's Sky accepted a nonzero interval without following that limit. Those remain open observations rather than resolved explanations.

#### Experimental FG Force Apply (December 24–26, 2026)

The original December 24 design deferred implementation until a title
with change-only FG settings was found. The December 26 development
branch implements the action anyway, independently of Reflex Force
Apply, for further experimentation. It is not yet validated by a
successful manual call in a live game.

- Existing FG events supply most original request data; three replay
  fields preserve eligibility, the original callback address and
  `bReserved15`. The Controller retains the last accepted replayable
  original request and a bounded per-viewport native activation history.
  Known versions 1–5, the exact structure type, recognized mode and no
  extension chain are required. A borrowed callback address does not
  extend its lifetime.
- The existing Controller poll evaluates readiness only; the FG setter
  must be quiet and a change pending for 250 ms. There is no additional
  polling timer or recurring game-side worker. A click starts one thread
  using the original viewport and cancels submission if the saved native
  setter serial or live policy has changed. It does not serialize an
  in-flight setter, Present or shutdown.
- Manual replay shares the live FG override calculation, but does not
  create native activation history or notify the Synthetic FG native
  SetOptions observer. Manual events have separate ordinals and remain
  visible in Bootstrap Only. Local and approved read-write Remote
  actions share Controller-owned readiness.
- DS2, Indiana Jones, Resident Evil Requiem, Deadzone and now Witcher 3
  have continuous setter evidence; a manually applied override has not
  been necessary in their recorded sessions. Do not generalize to other
  titles. The action is retained for real-game or controlled harness
  tests rather than claiming validated universal support.

A suitable native FG harness should compare submitting the same options
every rendered frame against submitting only on initialization or a
settings change, leaving frame tokens, constants, resources and Present
unchanged. First verify native generation without ReflexProbe, then test
a genuine manual replay with Remote while the target remains focused.
See [branch validation plan](../Experiments/FgForceApply/README.md).
The additional replay metadata and Controller-side history processing
are not a measured zero-overhead claim.
