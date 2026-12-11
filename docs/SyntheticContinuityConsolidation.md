# Synthetic FG Inputs consolidation

> **Historical record (December 11, 2026):** This document describes the earlier experimental revisions and their .93 quarantine, not the current active implementation. Synthetic FG Inputs was restored as an isolated, supported opt-in feature in .97/.98 and merged into main at `7f066fb`. See [current isolation reference](SyntheticFgIsolation.md), [current test findings](TestFindings.md#synthetic-fg-inputs-validation-december-11-2026) and [historical source quarantine](../Quarantine/SyntheticFgInputs/README.md). Observations, failures and plans below are preserved as originally recorded.


## Scope and checkpoint

The .90 checkpoint is e64b3f29. .91 implements the controller prerequisites:
both Reflex and FG probing, implied and locked FG Off override, independent
Always / After success choice, restoration of the standalone Off override
selection on deselection. .92 separates validated frame-based readiness
from preparation of a single private texture. No legacy strategy has been
promoted by these commits. Protocol 29 is unchanged.

The target is one experimental acquisition-time feature, not a game
profile system. Native activation is required. Diagnostic capture is
optional, all session knowledge is in RAM, and there is no artificial
duration budget. The user may accept a brief discovery interruption.
Ordinary FG Off override remains supported without Synthetic.

## Existing mechanisms and actual dependencies

| Path | Evidence from validated tests | Outstanding integration work |
| --- | --- | --- |
| Sequential frame tags | Witcher 3 .79, ordered native On and cleared-frame sequences, native current constants, private depth/MV pair | Current GUI path; clear-only frames cannot independently witness changed dimensions. |
| Batched frame tags | DS2 .81, separate setter and tag thread, native same-frame scaling witness, full FG batch or cleared batch | Current GUI path; current setter state is not an exact frame association. |
| Legacy batched tags with constants | Deadzone .74, zero-header resource payloads, four-tag batch, explicit token, native constants, setter-thread association, observed alternative thread index, Reflex retention | Still separate historical experimental gates; legacy tag/token observation, native-interface evidence and operational eligibility must be decoupled from trace. GetState boundary role needs audit. |
| Legacy sequential tags | Cyberpunk historical positive controls and continuation | Separate legacy continuation from native-tag replacement controls; remove old 1800-attempt interval limit only after validation; establish native-interface evidence and owner/frame association. |

The historical Deadzone test used 1925 synthetic sequences for 1926
post-activation Off setters. Its four environment switches represented
independent experiments, not a supported configuration interface.
The .90 capture with only the checkbox enabled does not exercise that
legacy path. Do not characterize this as proof of a packed-policy regression.

## Runtime recognition requirements

1. Observe an accepted native activation, actual tag topology and native
   frame identity before allowing any intervention. No executable or
   fixed viewport-number eligibility in the intended unified path.
2. Separate operational observations from capture records. Observing a
   legacy API does not itself authorize synthetic calls. Do not turn on
   Raw debug or FG Input Tracing implicitly.
3. Establish positive rendering-API evidence before interpreting native
   handles as COM resources. A nonnull pointer, a plausible scalar layout,
   a loaded D3D12 module, or a matching tag count alone is insufficient.
   The older legacy paths used a known D3D12 executable gate. In particular
   the zero-header resource payload in the legacy batched path has no
   normal version identity. Do not remove that gate until equivalent
   evidence exists. Preserve live COM/resource compatibility checks.
4. Select only one validated strategy for a given owner; disallow competing
   synthetic submissions. A missing API call is meaningful only at a
   demonstrated observation boundary. Do not infer missing inputs from
   arbitrary time delays or a successful setter alone.
5. Reflex retention is authorized by Synthetic when required after native
   activation; Force Boost remains optional. Retention must not become a
   global ordinary Reflex override. It is not implemented by .91/.92.
6. Suspend on incompatible dimensions or ambiguous association. Revalidate
   from fresh native evidence; never recycle an allocation while its
   consumption lifetime is unknown. A failed synthetic operation must not
   be retried every frame under unchanged conditions. Recovery after
   feature unload or a fault needs a validated lifetime/epoch transition.
7. Operational status and success counters must remain bounded. No new
   per-frame capture publication with trace off. Active denotes accepted
   recent submission, not measured generated output.

## Regression checks before promotion

- Ordinary Reflex-only, FG-only and presentation-only modes: unchanged.
- Synthetic off: ordinary Off override and diagnostics independent.
- Synthetic selected: both probes required, Off override locked, mode
  editable, restoration on deselection; watch and acquired target locks.
- Witcher 3 and DS2: trace off, native gameplay, menus, return to gameplay,
  repeated transitions; compare previous baseline at equivalent settings.
- Deadzone and Cyberpunk: do not claim checkbox support until the legacy
  paths are integrated and tested without historical launch options.
- Stable multi-hour play: no unbounded operational history, new recurring
  resource allocations, disk output or synthetic frame-count limit.
- Incompatible formats/dimensions and feature unload: do not manufacture
  successful output or report readiness without a validated native baseline.

Keep the historical code available until the unified feature reproduces
its validated behavior. No automatic retry of experimental combinations,
game database, or assertion of universal compatibility.
