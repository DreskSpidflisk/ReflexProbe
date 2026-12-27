# ReflexProbe — Architecture and Non-Regression Invariants

> Persistent engineering reference for ReflexProbe's Windows x64 controller and injected DLL. Updated for the December 11, 2026 .98 (protocol 32) merge and the December 17 Controller UI layout refactor; retains the October presentation-probing regression history. Not a claim that all paths are build- or runtime-verified. Read current source and `docs/TestFindings.md` alongside it.

## Reference documents and source map

- `README.md`: user-visible features, defaults and build instructions. `docs/TestFindings.md`: empirical, per-game observations that must **not be retroactively rewritten** when instrumentation changes.
- `Common/Protocol.h`: versioned POD shared-memory policy/events, build tag and 4,096-event transport ring. Change protocol version whenever the layout changes; rebuild controller and DLL together.
- `Controller/ReflexProbe.cpp`: Controller window, native child creation (`CreateControllerControls`), message handling, settings and navigation. `Controller/ControllerInternal.h`: internal state shared between Controller modules.
- `Controller/ControllerLayout.cpp` and `.h`: native Win32 geometry, measured control widths, minimum window tracking size, stacked probe sections, packed rows and the diagnostic content region. The layout positions existing child HWNDs; it does not create, reparent or change settings. This is **not** a browser or custom graphics toolkit.
- `Common/ControlDescriptions.h`: shared stable field identities, captions, control types, radio relationships and logical group order, independent of native geometry. `Controller/ControllerView.cpp` and `.h`: read-only projection of current Controller configuration and availability.
- `Controller/Process.cpp`: Launch / exact-path Watch / Attach (in progress; retained internally, no current UI entry point), initial policy, injection and startup diagnostics.
- `Controller/Capture.cpp`: Reflex and FG events, state-change compression, optional Sleep accounting, Raw debug. `Controller/PresentationCapture.cpp`: DXGI formatting and per-swap-chain Present comparisons. `Controller/Status.cpp`: bounded Win32 EDIT display, session-local font zoom and Follow state.
- `Injected/ReflexProbe64.cpp`: module discovery, Reflex/Streamline/NVAPI/FG function-pointer substitution, overrides and event publication. `Injected/PresentationDxgi.cpp`: independently enabled DXGI factory/swap-chain observation and Present overrides.

- `Injected/SyntheticFg/`: optional Synthetic FG Inputs module, included in the normal DLL build; see [Synthetic FG isolation](SyntheticFgIsolation.md). The standalone D3D12 resource test is independent and not part of the default build.

## FG multiplier eligibility

The existing DLL discovery worker classifies the interposer version and publishes
one compatibility state. The common forwarding and Force Apply policy caps only
explicit 5X/6X overrides at 4X until Streamline 2.x ≥ 2.11.1 is verified. The
Controller uses its existing poll to normalize the selection and publish the
ceiling to Remote; no API calls, new polling loop, or per-frame version read.
Native multipliers, Dynamic mode and existing Synthetic FG dependencies are unchanged.

## Experimental FG Force Apply

- Reuse the existing per-call FG event, ordinal and timestamp. The only added SetOptions capture is the exact-version/type/no-extension replay eligibility, original error callback address, and version-2 reserved field. These are retained privately in RAM, excluded from state-change comparisons and never forwarded as callback addresses over Remote. The 504-byte x64 ring event does not grow; the command slot extends the shared mapping, so both binaries must be rebuilt.
- The Controller remembers the latest accepted replayable original request, not an overridden copy or a ring index, and mirrors the existing bounded per-viewport Off history from successful native events. A rejected native request leaves the last accepted candidate; an accepted incompatible request invalidates it. A lost/out-of-order event invalidates history; an accepted new request permits replay again, except Off-policy replay requiring uncertain history. Capture mode, clearing diagnostic runs and log page selection are not replay eligibility controls.
- A shared SDK-independent policy calculation applies the same existing order to the ordinary wrapper, Controller prediction and the one-shot thread. No extra game-thread lock, RMW counter, worker or presentation hook. The existing verified-history lock and its ordinary game-call update semantics are retained; the manual thread uses the Controller's history snapshot, never that lock. A 250 ms quiet game-setter interval plus 250 ms of a pending change uses the Controller's existing 50 ms poll, not a new timer. Button state changes only when needed.
- Only on a click, publish an immutable IPC command before creating the short-lived thread. One FG thread at a time; it checks that the latest completed setter ordinal and current policy have not changed before submission, retains the setter module during the call and preserves the original viewport, callback and supported option fields. The counter check detects stale completed requests, not a game setter already in flight. No synchronization with Present, feature unload or shutdown is added; crashes/hangs are possible. No callback or plugin lifetime guarantee beyond the setter module reference is inferred.
- A manual FG setter event has a separate ordinal from game SetOptions/GetState. It is logged explicitly in all capture modes including Bootstrap Only, and updates the operational label only upon success. It never refreshes native Off history or calls `FgInputHooks::NotifySetOptions`; a manual Off-to-On request does not itself establish Synthetic FG continuity. Use actual generated FPS/visual behavior, not just result=0, to evaluate success.
- Local and Remote buttons use the same Controller action and readiness; Remote includes FG readiness and fixed action field 33. No game-side changes are needed for Remote. Test instructions and policy equivalence exercise: [Experiments/FgForceApply](../Experiments/FgForceApply/README.md).

## Remote companion boundary

Remote provides a separate controller-side observation and configuration
transport with a native FLTK client. This development branch uses independent Remote
protocol v13 and Controller/DLL IPC 40. The controller remains authoritative: read-write
requests use existing local setting commit paths, and the last accepted edit
wins. Configuration availability, acquisition locks and game-side policy
application semantics remain unchanged; target selection and acquisition
remain local. The exceptions are the fixed Reflex and FG Force Apply actions,
which reuse Controller eligibility and the corresponding one-shot target
threads. They are available only to approved read-write peers.

Remote is compiled in by default, explicitly enabled by Start Listening,
and can be excluded with `ReflexProbeRemote=false`. It reuses the controller's
existing nominal 50 ms timer and introduces no worker thread or injected DLL
changes. Configuration snapshots, heartbeat, opt-in chronological log messages and
separately subscribed FG input reports share a connection but remain distinct message types.
Live text is converted once into a bounded shared queue only when a
peer subscribes; per-peer cursors prevent slow consumers from blocking
the controller. The client consumes live text in its existing poll,
with a connection-scoped opt-in and a separate bounded FLTK log buffer.
Releases v1.2.0 and v1.3.0 use Remote v4 and v6 respectively; v1.4.0 uses
v11 (IPC 38). The development branch uses v13 (IPC 40) and requires matching controller/client builds. See [Remote development](../Remote/Development.md) for resource
constraints, validation history and outstanding work, and
[Remote protocol](../Remote/Protocol.md) for the wire contract.

## Feature gates and non-regression invariants

**Golden rule: shipping a probe does not activate it. With its checkbox unchecked, it must not install that probe's interception or alter another selected probe's discovery, backend ownership, or runtime behavior. Additional enabled probes must not implicitly expand an already-established Reflex interception path.**

1. **Reflex unchecked:** no Reflex setter interception, no SL1 or native NVAPI Reflex pointer substitution, no Reflex Sleep interception.
2. **DLSS FG unchecked:** no FG SetOptions or GetState wrapper and no FG overrides. With FG checked but **GetState unchecked**, the genuine `slDLSSGGetState` pointer is returned untouched.
3. **DXGI Presentation unchecked:** no DXGI factory, swap-chain, Present, Present1 or ResizeBuffers hook; no presentation overrides. Compiled code and visible controls alone do not change a target.
4. **Presentation only:** shared GetProcAddress machinery may inspect selected game-local DXGI exports, but **must not substitute `slGetFeatureFunction`, the SL1 plugin gateway, Reflex/NVAPI setters, Sleep or FG functions**. Resolver plumbing is shared; feature authorization is not.
5. **Combined probes:** a Presentation-enabled worker can keep discovering DXGI modules after a Streamline Reflex path is selected. This extended worker lifetime **must not install an additional native NVAPI Reflex interceptor** because DXGI is enabled. FG may independently need later resolver discovery; do not terminate its legitimate search prematurely.
6. **Acquisition-time decisions:** the three probe selections, Reflex Sleep wrapping, FG GetState wrapping, Trace FG Inputs, FG Input Status and Synthetic FG Inputs are fixed for a target. Trace enables native input observation and read-only SR SetOptions observation. Input Status requests the native input hooks without trace events or SR observation and is independent of Synthetic FG. **Live policies:** Sleep Count/Suppress are independent live bits when wrapping was requested at acquisition (Watch locks both while armed). Wrappers read one aligned policy word per call; suppression skips the original and returns success, counting alone publishes the existing Sleep event with a disposition flag. Without Count there is no per-call event, QPC, or serial increment. No hooks are installed or removed by live edits. Native markers, setters and FG are unchanged. State Changes counts only observed sleeps during enabled counting intervals, with forwarded/suppressed breakdown; Raw Debug identifies synthetic success; Bootstrap Only logs policy changes without runtime history. Suppression is experimental, not a replacement cap. Permitted Reflex/FG/DXGI override values/enable checkboxes can be changed for subsequent intercepted calls. Unchecked overrides mean the game value is forwarded; selected startup overrides apply only within their enabled probe. Synthetic FG Inputs is supported in the normal build, preselected by default, and requires both Reflex and FG probing. FG probing remains off by default. The stored Synthetic FG checkbox preference survives temporarily disabling either prerequisite without activating the runtime feature. Native tracing remains independent. Effective Synthetic FG locks Override FG Mode on, removes the Off choice (resetting it to On (After Success) if selected), and retains the game's previously established Reflex mode. Otherwise, Off uses a new bit in the existing policy word, preserves the submitted frame count, and supersedes Auto-to-On and multiplier overrides; the shared policy applies to native forwarding and Force Apply. Their GUI preferences remain intact. The Remote uses authoritative checkbox/availability state, with Controller validation of the mode index.
7. **No unrequested side effects:** no capture files, no overlay, no swap-chain recreation, no editing application data, no unrelated API wrapper for an unchecked feature. Use RAM for diagnostic retention.

## Reflex path ownership

| Backend | Existing hook and compatibility fact |
| --- | --- |
| Modern Streamline 2.x+ | `slGetFeatureFunction` from direct IAT or game-module `GetProcAddress`, then `slReflexSetOptions` when Reflex selected and optional `slReflexSleep` when Sleep Count or Suppress selected. Resolver can be in a game DLL, not just the EXE (Satisfactory). |
| Legacy Streamline 1.x | Primary plugin gateway: `sl.reflex.dll!slGetPluginFunction("slSetConstants")` through the interposer. Older public `slSetFeatureConstants` Reflex ID 3 is fallback. **SL1 Sleep counting/suppression is not implemented.** Requiem uses the plugin path. |
| Native NVAPI D3D | Game-facing `nvapi_QueryInterface` / `NvAPI_D3D_SetSleepMode` function seam, with optional `NvAPI_D3D_Sleep`; no patching code bytes in `nvapi64.dll`. **God of War (2018) and Shadow Warrior 3 are confirmed native NVAPI users.** |

Resolver discovery must allow late module loading: SL1 may load its interposer after injection, and modern Streamline can resolve in another game DLL. Main-EXE-only scanning would break already-confirmed titles. Watch should target the actual x64 executable, not a bootstrap wrapper.

### October 22 regression: DXGI changed discovery lifetime

- Pre-DXGI Reflex-only code exited its worker after a Streamline import was found when FG probing was off. The *first* experimental DXGI commit added an additional requirement that Presentation probing be off, thereby keeping Reflex discovery alive in Reflex+Presentation sessions.
- Requiem then produced alternating apparent `6329` and `0 -> 6329` microsecond events, all labelled native NVAPI despite a successfully intercepted SL1 plugin gateway. This demonstrates a logging/attribution problem and strong evidence of overlapping interception; it does **not** prove the calls were nested on one thread or that GPU pacing oscillated.
- Pre-existing weakness: `SharedState::backend` is **mutable discovery/status information**; the original event records had no backend field, and the controller relabelled buffered events using the last global backend. Fix: publish backend identity **per Reflex event** at the originating hook, including optional Sleep events.
- October 22 follow-up runs on protocol 17 / source tag 40: Reflex-only and Reflex+FG successfully intercepted SL1 Requiem and maintained the requested 6329-microsecond forwarding. Reflex+FG+DXGI captured thousands of DXGI Presents but no Reflex hook; Reflex+DXGI with both Presentation overrides unchecked found the SL1 gateway and then the game exited with code 1 before the first Reflex settings event. These are **failures**, not confirmations that the first isolation repair worked. The code-1 exit cause is still unproven.
- Subsequent source repair: restore pre-DXGI Streamline/FG scan ordering; run DXGI import scanning in a separate *second* pass, only when enabled; stop resampling a finished Reflex path when only DXGI remains pending. The original FG-disabled prerequisite accidentally prevented marking an SL1 Reflex path when FG was selected; that condition was corrected. Keep native NVAPI and requested/forwarded equality semantics intact.
- **October 22–23 follow-up runtime evidence:** Requiem successfully acquired its SL1 backend with **Reflex + DXGI**, captured tens of thousands of Presents, forwarded live policies, and exited code 0. Shadow Warrior 3 confirmed native NVAPI + DXGI; Hogwarts Legacy and Dawnwalker confirmed modern Streamline + FG + DXGI and live SyncInterval overrides, with Dawnwalker optional GetState also active. This supersedes the claim that *nothing* was runtime tested after the original failures, **not** the historically recorded failures themselves. An exhaustive three-probe SL1 combination remains unverified.
- **Shared resolver filter restored:** `ShouldPatchGetProcAddressResolver()` again follows the pre-DXGI exclusion: only **`sl.interposer.dll`** and **`ReflexProbe64.dll`**, in addition to existing Windows-system-directory exclusions. The more restrictive DXGI-specific `PresentationDxgi::ShouldProbeModule()` still excludes `sl.*`, `nvapi64.dll` and the injected DLL. Never broaden the shared Reflex/FG filter just to protect optional DXGI interception.
- **Residual uncertainty:** NVAPI could have been hooked *before* Streamline was selected. Do not conceal genuine game requests by removing requested-value equality or globally dropping native calls. Verify actual call ownership if overlapping events persist.

## Event and UI invariants

- Each Reflex settings event records originating backend, requested mode/interval, forwarded mode/interval, API result, and settings-call number. Sleep has a separate sequence. Per-event backend determines formatting and SL1 Sleep capability, **not** latest global backend.
- `SameReflexState` deliberately compares requested **and** forwarded values plus backend/result. A genuine `0 -> 6329` transition is meaningful even if the override keeps forwarded 6329. Fix duplicate source events instead of weakening this comparison.
- State-change mode collapses identical logical calls; Raw debug retains at most 131,072 calls **in RAM**, no disk writes, and is meant for focused diagnostics. The Win32 EDIT log is bounded and batched; transport gaps are reported rather than hidden.
- FG SetOptions/GetState histories are distinct, and transient GetState frame-count fields are excluded from persistent settings equivalence. DXGI Present/Present1 states aggregate by swap chain and method.
- State-change log transitions use `+` and preceding-state repetition summaries use `-`; Raw retains its original API-call event presentation. UI labels are cached by their effective visible values. The window title is static (**ReflexProbe - v** followed by the product version), not a repeatedly updated Reflex/FPS report.
- Operational Reflex, FG and Present labels display the last successfully forwarded values, whether game-supplied or overridden. Policy edits alone, failed calls and FG GetState queries do not update them. Success signifies acceptance of the API request, not independently measured runtime behavior.
- The **Present** status row displays only successfully observed *forwarded* SyncInterval and ALLOW_TEARING On/Off. It does not claim physical tearing, displayed FPS, or PresentMon-equivalent scanout classification; it avoids Win32 text changes when those two visible fields are unchanged.
- `frameLimitUs=0` is no explicit Reflex frame limit, **not** Reflex Off. A successful intercepted setter is not proof of observed framerate or functioning FG.
- UI is native Win32: checkboxes, radios, combo boxes, editable FPS field, measured inline widths, explicit group spacing, and `WM_COMMAND`; inspect the latest supplied screenshot and `Controller/ControllerLayout.cpp` before UI modifications. Feature selections lock for the current target; live overrides remain available when their family is selected.

- Status font zoom is controller-local and session-only. Ctrl+wheel over the log adjusts the embedded Go Mono font; the percentage dropdown selects 70%–200%, including 100% to reset to the default. The font and its license are embedded resources, privately registered and released with the controller. Zoom does not change capture data, timing policies, or the injected DLL.
- Follow defaults on and is local to the native EDIT view. When paused, save its first visible character and selection, suppress intermediate redraw during an append, then restore the retained character and selection with native EDIT messages. Prefix trimming remaps offsets; an evicted anchor falls back to the oldest surviving text and discard notice. Zoom, wrapping and resize preserve the character anchor where possible. The following append path does not capture viewport state. No new polling, threads, DLL instrumentation, wire fields or history limits are introduced.

### December 19, 2026: Controller Log validation and performance observations

The maintainer reported successful native Windows testing of Controller Follow
and spot-tested the merged Remote log on main. In a basic Process Explorer
comparison without a connected Remote client, Raw Debug used approximately
0.68–1.05% total CPU; State changes and Bootstrap Only were reported below
0.01%. Changing Follow, disabling word wrap and minimizing the Controller
made no meaningful difference to sustained utilization in that observation.
These readings are not a controlled benchmark or a breakdown of game,
capture, formatting and native EDIT costs.

With a full Controller log, changing zoom to 200% blocked the UI for roughly
five seconds, and changing to 70% for roughly three seconds. The maintainer
reproduced comparable delays on main before the Follow change. Disabling word
wrap appeared to reduce the delay by about 0.25 seconds. The zoom stall is
therefore pre-existing; its exact cause has not been timed independently.
The synchronous native font change and viewport restoration are candidates.
If investigated, time those operations separately before changing the log
widget or retention limit. Defer this optimization independently of FG
Inputs work.

## Diagnostic UI

- Preserve the existing native controls, resizable window, and current Log behavior. The December 17 layout branch was locally built and tested by the maintainer, including resizing, dropdowns, capture mode, Clear, zoom, word wrap and Watch availability.
- Native Controller layout positions existing sibling HWNDs without immediate repaint or copying their old client pixels, then invalidates and repaints the parent and all child controls once the arrangement is complete. Preserve Z order and native control geometry; do not repaint individual controls mid-layout. This addresses reported resize-time stale caption/button fragments in the Remote Management header and Log toolbar (.112); Windows visual retesting is pending. No runtime polling or capture-path change.
- The diagnostic content region is isolated from the configuration groups in `LayoutDiagnosticContent`. `Controller/DiagnosticPane.cpp` owns native tab/page creation, visibility and the owner-data report list. The Log EDIT remains the owner of its bounded display text and selection; changing pages does not recreate it.
- Native tab/list-view common-control linkage and initialization are unconditional for the Controller; this does not introduce FLTK or network dependencies into a Remote-disabled build. Both MSVC build variants still require validation.
- Keep configuration descriptions separate from diagnostic data. The FG Inputs views share the structured current observations defined in [FG Input Status](FgInputStatus.md) through `Common/FgInputStatusPresentation.h`, distinguishing unknown, explicit null, game-provided, synthetic and tag-only states. Local and remote viewers share the meaning of these states; do not infer input availability from a formatted log or a synthetic-mode label.
- Keep capture mode, diagnostic page selection and text presentation independent. Zoom, word wrap and Follow are log presentation preferences, not capture policies. Detailed FG Inputs is an independent, local presentation preference in each viewer: the compact view shows game/effective evidence and the detailed view restores lifetimes and additional metadata without changing IPC, wire messages or acquisition. Functions Wrapped remains outside the Controller diagnostic pages; it describes the entire acquisition. Current Clear behavior resets idle capture history, restores the startup banner and enables Follow; it must not acquire a different meaning merely because a different page is visible.
- `AppendLiveStatus` is the formatted-diagnostic boundary for newly emitted text, including Raw Debug batches. Local replay and trimming bypass it. The v5 transport forwards the emitted text only to subscribed approved peers, independently of the local presentation and without scraping the EDIT, replaying history or retaining unbounded text. The configuration-only snapshot still excludes target paths, arguments and process IDs; the emitted diagnostic text may contain identifying information.
- The transport and client Log branches did not alter the DLL IPC, instrumentation or runtime dependencies; the separate FG Input Status branch advances IPC to 33 and Remote to 6. Remote has native Configuration, Log and FG Inputs tabs below its operational region; `Remote/LogPane.h` owns the local buffer and toolbar, `Remote/FgInputsPane.h` owns the current-state table, and `ClientWindow` owns independent connection-scoped subscriptions. The client keeps log history across connection changes, independently of the controller; FG Inputs does not retain previous connection state. The graphical pages originally added no IPC or wire revision; the expanded 15-resource report uses IPC 40 / Remote v13. As before, local status reads occur only when the tab is visible and not minimized, and Remote renders only changed reports when visible. The existing collector and Remote subscription remain independent of capture and page visibility.

## DXGI Presentation experiment

- Enabled only by its own checkbox. Swap-chain factory and vtable hooks are scoped to game-local modules and retain predecessor mapping and recursion guards; earlier Steam overlay recursion and stack-overflow findings make these constraints non-negotiable.
- Independent unchecked-by-default live overrides: SyncInterval choices **0–4** (selected 0 initially); ALLOW_TEARING **Off/On** radios (Off selected initially). Unchecked is Game Default; do not add a redundant Game Default dropdown entry.
- Present/Present1 log original and forwarded SyncInterval/flags plus HRESULT. Only edit `DXGI_PRESENT_ALLOW_TEARING` (0x200) in flags, preserving unrelated bits. Forcing nonzero SyncInterval clears incompatible tearing bit.
- Force tearing On only for appropriate nonexclusive chains created with `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING` (0x800); otherwise log skip, never rewrite creation flags. Preserve DXGI_PRESENT_TEST calls.
- `ALLOW_TEARING` grants permission, **not proof of physical tearing**; driver-enforced VSync/G-SYNC or other pacing may still apply. Present timestamps are captured after call return rather than at scanout.
- **Observed frame pacing:** at 240 Hz with FG and explicit `frameLimitUs=0`, `SyncInterval=0` plus driver VSync Off permitted >900 or >1,000 FPS in tested D3D12 titles, while forcing `SyncInterval=1` restored the familiar ~225 FPS ceiling. This is **observed runtime behavior**, not proof of NVIDIA's internal frame-pacer implementation. Dawnwalker GetState reported `VSyncAvailable=No` on viewport 0 while its FG SetOptions used viewport 1; do not equate those viewport-specific claims or promise universal compatibility.
- No Vulkan Present mode or Vulkan Reflex extension interception is implemented by DXGI hooks.

## Compatibility anchors from TestFindings

| Game | Must preserve |
| --- | --- |
| God of War (2018), GOG / D3D11 | Native NVAPI sparse setters; Force Boost, override and optional Sleep. Working explicit limit with Reflex Off and zero observed Sleep. |
| Shadow Warrior 3, GOG / D3D11 | Native NVAPI; exact-path Watch of inner Win64 binary; sparse setters, explicit limit and optional Sleep. |
| A Plague Tale: Requiem, GOG / D3D12 | SL1 private plugin hook and zero original intervals; no SL1 Sleep capture. Its separately observed forced-Boost pacing collapse measured with PresentMon remains a historical finding. |
| Satisfactory, Steam / D3D12 | Modern resolver from `FactoryGameSteam-Core-Win64-Shipping.dll`, not just main EXE. |
| DOOM: The Dark Ages, Steam / Vulkan | Modern Streamline explicit limit and Watch behavior, independent of DXGI interception. |

## Review, changes, and verification

- Check disabled, individually enabled and combined probe paths before changes. Respect untouched optional Sleep/GetState function pointers and avoid changing Win32 layout as part of an interception fix.
- Keep discovery ownership, event schema/protocol, feature gates and documentation in separate meaningful commits. Production `main` remains untouched without separate authorization.
- Protocol changes require building both matching controller and injected DLL; build identity includes tag, protocol, timestamps, binary hashes. **Source review is not a successful compile; compile is not a game-runtime test.**
- Source-only checks performed through GitHub are **not** local Windows compilation or execution by this reviewer. Separately, user-provided October 22–23 logs do demonstrate multiple successful local Windows builds and runtime tests, including Requiem Reflex+DXGI, Shadow Warrior 3 NVAPI+DXGI, and modern Streamline FG+DXGI in Hogwarts/Dawnwalker. Do not infer success in untested combinations.
- Remaining isolation questions concern unusual resolver ownership and unsupported integrations; preserve disabled-DXGI normal-play priority, and avoid turning every new observation into a broad regression-test mandate. The historical Requiem failures remain documented in the preceding section.
- Only add actual measurements to `docs/TestFindings.md`. Keep uncertainty explicit and separate code invariants from empirical results.

## Runtime status and wrapper inventory (.85, protocol 28)

- A monotonic per-target 32-bit mask represents 30 named API identities. Mark at successful IAT/vtable installations and returned function-pointer substitutions, not discovery. GetProcAddress is one API identity regardless of resolver site. Separate DXGI methods and SL1 plugin constants retain distinct identities. It is an inventory of installations during the session, not a live audit of module unloads, restored slots or stale cached pointers. No call-path increment for inventory.
- Controller polls the mask with the existing 50 ms poll, updates the inventory button only when changed, and opens a native read-only popup from the same cached mask. Cleanup resets the count. No extra timer.
- Synthetic FG Inputs operational status was removed in .93 and restored in .97/.98. It is reported separately from native input tracing and the ordinary Reflex, FG and Present labels. Status transitions are distinct from the bounded native capture history. Disabled, Waiting, Learning, Ready, Active, Incompatible, Suspended, Faulted, Unloaded and Not in DLL describe the module's reported condition, not independently measured generated output.
