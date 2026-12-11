# Synthetic FG — D3D12 isolation contract

Status: design only. Synthetic FG remains quarantined and unavailable in this build.
Baseline: main at `5a4197b` (.96, protocol 30).
Branch: `experiment/synthetic-fg-d3d12`.

## Golden rule

Synthetic FG may depend on the ordinary probes; the ordinary probes must never
depend on Synthetic FG. Isolation must be strong enough that the experiment
could be excluded at compile time, although the intended user-facing option
is runtime, opt-in, and disabled by default. No build-time switch or
command-line parser is required now.

The core remains the owner of its existing acquisition, API observations,
native configuration policies, capture and UI. The experiment is not another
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
- The graphics module deals with explicitly established D3D12 resources,
  private depth/motion-vector allocations, compatibility, resource lifetime,
  and bounded experimental state. It does not own process acquisition,
  arbitrary memory access, resolver discovery or protection circumvention.
- No expansion of process access or interception coverage is part of this
  initial design. Graphics work can be evaluated independently in a
  controlled application using documented graphics interfaces.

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
3. Ordinary probe policies remain independently usable. The experiment
   cannot silently enable other features, change their defaults, or make
   native input tracing / Raw debug mandatory. If prerequisites are absent,
   report unavailable rather than changing unrelated settings.
4. Preserve controller authority over ordinary FG multiplier changes and
   hotkeys. No second policy writer or experimental override of UI intent.
5. No game profile database, general plugin framework or speculative
   rendering-backend hierarchy. Additional graphics implementations must
   be justified by evidence and remain separately removable.
6. No disk capture, unbounded event retention, per-frame logging when
   tracing is off, or artificial duration budget.

## Graphics acceptance criteria

In a controlled D3D12 application, establish native FG operation first.
Evaluate resource compatibility and lifetime using resources owned or
explicitly provided by that application. Native rendering remains authoritative;
uncertain resource identity, dimensions, formats, lifetime or feature state
must cause the experiment to remain inactive or suspend safely. Never report
accepted API calls as proof of generated output.

Validate startup, ordinary rendering, menu-like transitions, return to
ordinary rendering, multiplier changes, incompatible resolution changes,
feature unload and extended execution. Confirm bounded resource use and
unchanged ordinary behavior when the optional feature is disabled or
excluded. A controlled application result is not a DS2 compatibility result.

## Evidence and preservation

The .81 result is a historical DS2 success, not a current-build claim.
The .92 complete source (`fc226fd774d3689320249c4cee0eed6aeeac83b0`)
and six quarantined files remain preserved. See
[historical consolidation](SyntheticContinuityConsolidation.md),
[experimental findings](ExperimentalFgInputs.md), and
[quarantine](../Quarantine/SyntheticFgInputs/README.md).

Do not rewrite historical findings or delete the archive. No restoration
of quarantined runtime code, new probe implementation, new transport
fields or changes to current defaults are authorized by this design alone.
Assess individual implementation steps separately; third-party integration
remains unresolved and is not promised by this document.

## Development sequence

1. Record this contract and preserve the baseline.
2. Define and test independent graphics-resource behavior in a controlled
   D3D12 application, retaining simple C++ and documented interfaces.
3. Review the optional module boundary and prove disabled/excluded
   non-regression before considering integration.
4. Evaluate DS2 separately against its historical results, without claiming
   a new successful test until actual runtime evidence exists.
5. Consider Deadzone and other D3D12 requirements only after the initial
   scope has been validated. Do not generalize unsupported behavior.

Keep commits granular. Do not merge to main without separate approval.
Source review is not compilation, and compilation is not runtime validation.
