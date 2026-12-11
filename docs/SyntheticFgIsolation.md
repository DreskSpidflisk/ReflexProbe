# Synthetic FG — D3D12 isolation contract

Status: the .92 continuity logic is restored as an optional DLL module on
`experiment/synthetic-fg-ds2-core` (.97, protocol 31). Built on Windows
and runtime-validated on Death Stranding 2 (2026-12-11). Other titles are
not yet retested on .97. See [Implementation](#implementation-97).
Baseline: main at `5a4197b` (.96, protocol 30); standalone resource
validation on `experiment/synthetic-fg-d3d12`
([standalone experiment](../Experiments/SyntheticFgD3D12/README.md)).

## Purpose and current implementation

Synthetic FG is an experimental graphics feature intended to investigate
continuity of DLSS Frame Generation during transitions where a game
normally stops providing its FG inputs. The ordinary probes remain useful
without it. Historical game results and current implementation status are
separate: the new branch contains a validated standalone D3D12 resource
component, not a working in-game Synthetic FG implementation.

The standalone tests establish resource behavior in isolation. They are
not a substitute for feature-level validation and are not an additional
product requirement. The initial standalone test phase is complete.

## Golden rule

Synthetic FG may depend on the ordinary probes; the ordinary probes must never
depend on Synthetic FG. Isolation must be strong enough that the experiment
could be excluded at compile time, although the intended user-facing option
is runtime, opt-in, and disabled by default. No build-time switch or
command-line parser is required now.

The core remains the owner of its existing acquisition, API observations,
native configuration policies, capture and UI. The graphics-resource component has no independent
acquisition or interception system. Removing its implementation must not
change the behavior of Reflex, DLSS FG, DXGI, native input tracing, or hotkeys.

## Scope

- Initial reference: Death Stranding 2, D3D12, based on historical empirical
  success at .81 (`0b8e74dbbda8130362aabae67fcf7b226aa9a009`).
- Future candidate: Deadzone: Rogue, also D3D12. Its legacy integration is
  a distinct historical experiment, not a compatibility claim.
- Vulkan, OpenGL, other graphics backends and universal backend detection
  are outside this initial scope. No assumption that arbitrary opaque
  handles are D3D12 objects.
- The module observes native Streamline frame-input calls through the
  ordinary hooks, owns a private D3D12 depth/motion-vector pair, and submits
  that pair with `slSetTagForFrame` when the game's own FG inputs stop
  during a forced-Off interval. Process acquisition and export resolution
  remain with the ordinary probes.

## Dependency and feature boundaries

1. Keep experimental implementation and types in a dedicated module.
   Avoid experimental state in unrelated core data structures. Any future
   optional boundary must remain narrow and independent of implementation
   details, and removing the feature must leave a working core.
2. Runtime enablement is explicit, session-only and off at startup.
   Treat it as an acquisition-time choice consistent with the existing
   probe selection lifecycle. Disabled means no experimental resource
   allocation, work, capture or state transitions, not merely suppression
   of its log output.
3. Ordinary probe policies remain independently usable. Synthetic FG has
   explicit prerequisites supplied by the existing probes; it cannot operate
   independently. Native input tracing
   and Raw debug remain optional. The controller may enforce the explicit
   checkbox relationships below, but the graphics module may not change
   ordinary probe policies itself.
4. Preserve controller authority over ordinary FG multiplier changes and
   hotkeys. No second policy writer or experimental override of UI intent.
5. No game profile database, general plugin framework or speculative
   rendering-backend hierarchy. Additional graphics implementations must
   be justified by evidence and remain separately removable.
6. No disk capture, unbounded event retention, per-frame logging when
   tracing is off, or artificial duration budget.

## Intended controller relationships

The Synthetic FG Inputs checkbox is restored in .97, unchecked at startup,
with the relationships of the historical .91 controller design:

- Reflex probing and DLSS FG probing are prerequisites; the experiment cannot
  operate when either is absent. Do not silently select either probe.
- Selecting Synthetic FG explicitly requires the existing FG Off override;
  the controller owns the visible check state and lock. The existing
  After success / Always choice remains independent and editable under its
  normal UI rules. Restore the prior standalone FG Off override selection
  when Synthetic FG is deselected.
- Acquisition-time locking follows the existing probe controls. The runtime
  experiment must independently respect prerequisite availability, rather
  than treating a checked GUI box as proof that dependencies exist.
- Ordinary FG Off override remains usable without Synthetic FG. Removing
  the optional feature must leave its ordinary behavior unchanged.

Existing probes retain ownership of their interfaces. D3D12 is
an explicit scope restriction, so universal backend discovery and additional
initialization observation are not initial requirements. No ordinary probe
interfaces should be removed merely because the experiment is D3D12-only.

## Graphics acceptance criteria

For any future feature-level validation, distinguish native FG operation
from experimental behavior. Resource-level tests on an application-owned
D3D12 device have already passed; those results do not establish FG operation
or resource lifetime in another application's rendering pipeline.
Native rendering remains authoritative;
uncertain resource identity, dimensions, formats, lifetime or feature state
must cause the experiment to remain inactive or suspend safely. Never report
accepted API calls as proof of generated output.

Initial validation assumes stable resource dimensions and formats. Dynamic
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

## Development sequence

1. Preserve the baseline and record the isolation requirements (complete).
2. Validate independent D3D12 graphics-resource behavior (complete on WARP
   and RTX 5090; see the standalone experiment README).
3. Implement the dependency boundary and restore the module and checkbox
   (.97, complete).
4. DS2 runtime validation against the .81 evidence (complete, .97).
5. Other D3D12 titles, Deadzone's legacy path, Vulkan and dynamic
   resolution later, each as separately removable work.

## Implementation (.97)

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
5. Deadzone and other D3D12 compatibility remain separate, unvalidated
   questions for the current implementation.

Keep commits granular. Do not merge to main without separate approval.
Source review is not compilation, and compilation is not runtime validation.
