# Synthetic FG — D3D12 isolation contract

Status: supported, opt-in DLL module on main since `7f066fb` (December 11, 2026). Included in the normal build; ongoing development does not make it an experimental-only feature.
.97 (protocol 31) restored the .92 frame-tag logic and is runtime-validated
on Death Stranding 2 (2026-12-11). .98 (protocol 32) adds the legacy
slSetTag path for Cyberpunk 2077 and Deadzone: Rogue plus Keep Reflex On;
runtime-validated on both (2026-12-11). See [Implementation](#implementation-97) and
[Legacy tags](#legacy-tags-98).
Historical starting baseline: main at `5a4197b` (.96, protocol 30); standalone resource
validation on `experiment/synthetic-fg-d3d12`
([standalone experiment](../Experiments/SyntheticFgD3D12/README.md)).

## Purpose and current implementation

Synthetic FG Inputs is a supported optional graphics feature intended to
maintain DLSS Frame Generation during certain transitions where a game
normally stops providing its FG inputs. The ordinary probes remain useful
without it. The restored in-game implementation is distinct from the
standalone D3D12 resource validation application. Four reference titles
were runtime-validated on .98; this is not a universal compatibility claim.
Synthetic inputs deliberately do not reproduce native scene motion and depth,
so interpolation artifacts and input-response compromises are possible.
Users choose whether the continuity benefit is worth those tradeoffs.

The standalone tests establish resource behavior in isolation. They are
not a substitute for feature-level validation and are not an additional
product requirement. The initial standalone test phase is complete.

## Golden rule

Synthetic FG may depend on the ordinary probes; the ordinary probes must never
depend on Synthetic FG. The module can be excluded at compile time, while
normal builds include it. The user-facing option is runtime, opt-in, and
disabled by default. No special build or command-line option is required
for ordinary use.

The core remains the owner of its existing acquisition, API observations,
native configuration policies, capture and UI. The graphics-resource component has no independent
acquisition or interception system. Removing its implementation must not
change the behavior of Reflex, DLSS FG, DXGI, native input tracing, or hotkeys.

## Scope

- Initial reference: Death Stranding 2, D3D12, based on historical empirical
  success at .81 (`0b8e74dbbda8130362aabae67fcf7b226aa9a009`).
- Additional validated D3D12 references on .98: Deadzone: Rogue,
  Cyberpunk 2077 and The Witcher 3 Enhanced. See the dated validation below.
- Vulkan, OpenGL, other graphics backends and universal backend detection
  are outside the currently supported scope. No assumption that arbitrary opaque
  handles are D3D12 objects.
- The dedicated module owns Synthetic FG resource behavior. The ordinary
  probes retain acquisition, observation and policy ownership. Both frame-based
  and legacy-tag integrations are represented in the current D3D12 feature.

## Dependency and feature boundaries

1. Keep Synthetic FG implementation and types in a dedicated module.
   Avoid feature-specific state in unrelated core data structures. Any future
   optional boundary must remain narrow and independent of implementation
   details, and removing the feature must leave a working core.
2. Runtime enablement is explicit, session-only and off at startup.
   Treat it as an acquisition-time choice consistent with the existing
   probe selection lifecycle. Disabled means no Synthetic FG resource
   allocation, work, capture or state transitions, not merely suppression
   of its log output.
3. Ordinary probe policies remain independently usable. Synthetic FG has
   explicit prerequisites supplied by the existing probes; it cannot operate
   independently. Native input tracing
   and Raw debug remain optional. The controller may enforce the explicit
   checkbox relationships below, but the graphics module may not change
   ordinary probe policies itself.
4. Preserve controller authority over ordinary FG multiplier changes and
   hotkeys. No second policy writer or override of UI intent.
5. No game profile database, general plugin framework or speculative
   rendering-backend hierarchy. Additional graphics implementations must
   be justified by evidence and remain separately removable.
6. No disk capture, unbounded event retention, per-frame logging when
   tracing is off, or artificial duration budget.

## Current controller relationships

The Synthetic FG Inputs checkbox was restored in .97, originally unchecked at
startup, with the relationships of the historical .91 controller design.
As of .107 (December 25, 2026), it starts checked; DLSS FG probing itself
still starts disabled:

- Reflex probing and DLSS FG probing are prerequisites; the feature cannot
  operate when either is absent. Do not silently select either probe. Keep the
  checked/unchecked Synthetic FG preference while either prerequisite is off;
  effective selection, status, policy and acquisition still require both.
- Effective selection of Synthetic FG requires the existing FG Off override;
  the controller owns the visible check state and lock. The existing
  After success / Always choice remains independent and editable under its
  normal UI rules. Restore the prior standalone FG Off override selection
  when Synthetic FG is deselected or either prerequisite is disabled.
- Acquisition-time locking follows the existing probe controls. The runtime
  module must independently respect prerequisite availability, rather
  than treating a checked GUI box as proof that dependencies exist.
- Ordinary FG Off override remains usable without Synthetic FG. Removing
  the optional feature must leave its ordinary behavior unchanged.

Existing probes retain ownership of their interfaces. D3D12 is
an explicit scope restriction, so universal backend discovery and additional
initialization observation are not initial requirements. No ordinary probe
interfaces should be removed merely because the feature is D3D12-only.

## Graphics acceptance criteria

For feature-level validation, distinguish native FG operation
from Synthetic FG behavior. Resource-level tests on an application-owned
D3D12 device have already passed; those results do not establish FG operation
or resource lifetime in another application's rendering pipeline.
Native rendering remains authoritative;
uncertain resource identity, dimensions, formats, lifetime or feature state
must cause the feature to remain inactive or suspend safely. Never report
accepted API calls as proof of generated output.

Current validation assumes stable resource dimensions and formats. Dynamic
resolution, live DLSS quality changes and automatic texture reallocation are
explicitly deferred. Incompatibility must cause safe inactivity rather than
continued use of an incompatible resource. Validate startup, ordinary
rendering, menu-like transitions, return to ordinary rendering, multiplier
changes, feature unload and extended execution. Confirm bounded resource use and
unchanged ordinary behavior when the optional feature is disabled or
excluded. A controlled application result is not a DS2 compatibility result.

## Evidence and preservation

The .81 result is a historical DS2 success, not a current-build claim.
The .92 complete source (`fc226fd774d3689320249c4cee0eed6aeeac83b0`)
and six quarantined files remain preserved. See
[historical consolidation](SyntheticContinuityConsolidation.md),
[experimental findings](ExperimentalFgInputs.md), and
[quarantine](../Quarantine/SyntheticFgInputs/README.md).

Preserve the historical findings and archive. The quarantined files stay
byte-for-byte; the active copies live in `Injected/SyntheticFg/`.

## Historical development sequence

1. Preserve the baseline and record the isolation requirements (complete).
2. Validate independent D3D12 graphics-resource behavior (complete on WARP
   and RTX 5090; see the standalone experiment README).
3. Implement the dependency boundary and restore the module and checkbox
   (.97, complete).
4. DS2 runtime validation against the .81 evidence (complete, .97).
5. Legacy slSetTag path for Cyberpunk and Deadzone (.98, complete).
6. Wider compatibility and dynamic resolution remain future research,
   not current support claims.

## Implementation (.97)

The following is the preserved .97 implementation and validation record;
.98 extended support and main now includes both revisions.

Boundary. `FgInputHooks::InputObserver` (Injected/FgInputHooks.h) is a
generic consumer interface. An observer registers itself during DLL static
initialization and returns, per session, the input APIs it needs. The
ordinary hooks name no consumer; with none registered, or a zero mask,
they are unchanged.

Module. `Injected/SyntheticFg/`:

| File | Origin |
| --- | --- |
| `SyntheticFg.cpp` | New: registration, enablement, status publication. |
| `FrameTagContinuity.h/.cpp` | Quarantined .92 logic. Only change: per-call diagnostics use a module-local `Note`, not trace-event fields. |
| `FgPrivateTextures.h/.cpp` | Quarantined .92 copies, unchanged. |

The module activates only when the session selected Synthetic FG with
Reflex and DLSS FG probing. It then requests slSetConstants,
slSetTagForFrame and slSetFeatureLoaded (the same set .83-.92 used
without tracing). Status, topology, last HRESULT/size and a success count
go to shared state; the controller logs each transition once.

Compile-time exclusion: build ReflexProbe64 with
`/p:ReflexProbeSyntheticFg=false`. The controller then reports
"Not in DLL" if the checkbox is used.

Differences from .92: synthetic submissions no longer appear as FG input
trace events, and status transitions come from shared state rather than
capture-ring events. The capture event layout is unchanged (504 bytes).

Validation history: the pre-quarantine Synthetic FG work succeeded, in
order, on Cyberpunk 2077, The Witcher 3 (Enhanced), Deadzone: Rogue (UE5)
and Death Stranding 2 (Decima); Deadzone later regressed. .97 is
validated on Death Stranding 2 (2026-12-11). Cyberpunk 2077, The Witcher 3
and Deadzone are not yet retested on .97.
Cyberpunk 2077 (.97): status stayed Waiting, as expected: it tags with
the legacy slSetTag, which .97 does not observe.

## Legacy tags (.98)

The following records the .98 implementation and its validation before
merging into main.

Cyberpunk (.57) and Deadzone (.74) both tagged FG inputs with the legacy
slSetTag, in different shapes:

| | Cyberpunk .57 | Deadzone .74 |
| --- | --- | --- |
| Tags | one per call | depth/MV batch |
| Viewport | 0 | 1 (GetState on 0) |
| Token and constants on the setter thread | not used | explicit token, native constants |
| Resource descriptors | v1 | zero header |
| Reflex | game kept it on | retained after a game Off request |

`LegacyTagContinuity.h/.cpp` replaces both env/exe-gated experiments with
one path learned at runtime:

- Candidate viewport: the latest accepted native On setter. Owner: the
  candidate on which a native depth/MV pair is first validated (fixed).
- Each native On interval must re-validate depth and MV: format family,
  size, single mip/array/sample, one node, extent inside the texture.
  The first sight allocates the private pair (FgPrivateTextures); later
  sights must match device, format and size, or the path is refused.
- Token style is selected once a native On frame shows, on the setter
  thread, an explicit token, constants for that frame, and depth/MV tags.
  Otherwise tags only.
- Forced-Off setter (game Off, override forwarded On) whose frame had no
  native depth/MV tags: tag private depth, private MV, null HUDless
  (eValidUntilPresent, null command list) on the owner viewport. In token
  style, when the game set no constants of its own, first request the
  token (same thread, or the guarded second-thread fallback from .74) and
  set the last native constants with identity clip transforms, zero
  jitter and reset after a gap. No usable token: skip that frame.
- A GetState after the setter thread's setter ends its frame (.74), when
  GetState interception is enabled.
- Any failed synthetic call or setter after a submission faults the path;
  DLSS-G unload disables it.

Observer additions: callbacks after slSetTag, slGetNewFrameToken and
wrapped GetState, and `CallOriginalTag/Constants/FrameToken`, which call
the original exports under the existing recursion guard without tracing.

Keep Reflex On (ordinary policy, FgKeepReflexOn): in the modern
slReflexSetOptions hook, after the game's own successful On/Boost request,
a later Off request forwards the remembered mode; a rejected call clears
it. Never activates Reflex the game did not. Synthetic FG selects it.

Differences from the experiments: no executable or viewport gates; no
1800-call Cyberpunk budget; HUDless readiness is not required; extents
need not be full-size; tag order is depth, MV, HUDless for both.

Not covered: the initial Deadzone main menu, where the game requests Off
before any native activation (.74); nothing native to learn from yet.

Validation (.98, 2026-12-11, State changes logs):

- Cyberpunk 2077 (GOG, Watch, GetState not wrapped): token style selected
  on the first native frames; private pair 1280x720. Every forced-Off
  interval went Active and every native return to Ready, including about
  4.5 minutes of continuous forced Off; 2X/4X switched live. Reflex was
  never requested Off. Tester: works well; heavy smearing on fast map
  scrolls and slightly heavier mouse at 4X, as expected from zero motion.
- Deadzone: Rogue (Steam, Watch, GetState wrapped, After success): token
  style selected after the first native On. Menu intervals went Active;
  each game Reflex Off request alongside FG Off was forwarded On + Boost.
  Two forced-Off intervals without intervention coincide with alt-tab,
  where the game asks FG Off but, apparently, keeps its own inputs.
- Deadzone startup: the game applies neither its saved FG nor its Reflex
  setting (both Off) until a graphics setting changes; left as is.
- The Witcher 3 Enhanced (GOG, Watch, Always): sequential path selected;
  private pair 1114x626. Every paused-menu interval went Active and every
  return to Ready; 4X/2X switched live. Tester: menus smooth in the
  expected interpolated way. A stutter on opening the Esc menu grows with
  the multiplier but also occurs with FG off: game behavior.

- Death Stranding 2 (Steam, Watch, Always, FG Input Tracing on): batched
  path; private pair 1280x720. The startup unload/reload before any native
  On is ignored, as intended. Menu intervals went Active and native returns
  Ready. The last forced-Off interval went Suspended as the game began
  quitting (reset constants, no scaling witness), then DLSS-G unloaded.

All four reference titles (Death Stranding 2, Cyberpunk 2077, Deadzone:
Rogue, The Witcher 3 Enhanced) are validated on .98.

December 27 (.116): the sequential observer additionally recognizes the
captured Witcher 3 RR 20/26-tag patterns. It selects per setter, retaining
the existing owner, token, constants, resource and final-clear checks.
The batched and legacy paths and synthetic submissions are unchanged.
The SDK-independent matcher has a standalone test:
`g++ -std=c++17 -O2 Experiments/FgFrameTagPatterns/PatternTest.cpp -o pattern-test && ./pattern-test`.
Runtime validation passed in Witcher 3 (sequential, 2X) and Cyberpunk
(legacy, 3X), including live RR changes and menu intervention. Cyberpunk's
subsequent resolution change correctly rejected incompatible resources;
live reallocation remains out of scope.

Keep commits granular. Future merges to main require separate approval.
Source review is not compilation, and compilation is not runtime validation.
