# Experimental FG input continuity

> **Historical record (December 11, 2026):** This document describes the earlier experimental revisions and their .93 quarantine, not the current active implementation. Synthetic FG Inputs was restored as an isolated, supported opt-in feature in .97/.98 and merged into main at `7f066fb`. See [current isolation reference](SyntheticFgIsolation.md), [current test findings](TestFindings.md#synthetic-fg-inputs-validation-december-11-2026) and [historical source quarantine](../Quarantine/SyntheticFgInputs/README.md). Observations, failures and plans below are preserved as originally recorded.


Branch-only experiment; not a release. Enable DLSS Frame Generation probing,
Experimental FG input trace, and Intercept FG GetState calls before acquisition.
Use Raw debug for a short gameplay -> menu -> gameplay sequence. State changes
groups metadata by API, viewport and submitted tag mask, ignoring advancing
frame indices. Raw debug is the authoritative per-call sequence; a disappearing
stream has no transition event of its own.

Core SL2 exports: slSetConstants, slSetTag, slSetTagForFrame, slGetNewFrameToken,
slSetFeatureLoaded (DLSS-G calls only). Existing direct IAT and application
GetProcAddress discovery are used. Extra startup scans are bounded to the
first 300 attempts (~51 seconds plus scan overhead). Cached pointers and late
modules may escape observation. Hook armed does not prove calls occurred.
The diagnostic dynamic resolver only wraps a module after the worker has
classified it as modern Streamline and found its feature resolver. Early
lookups before classification are forwarded unchanged, so dynamic pointers
cached in that interval can also escape observation. Do not perform file
version queries inside the application resolver: the first Deadzone test
(Dec 9) produced EXCEPTION_STACK_OVERFLOW through Steam overlay reentrancy.
The second test reached Streamline 2.9.0 and armed slGetNewFrameToken, then
stack-overflowed in its forwarding wrapper through the overlay. Diagnostic
wrapping now requires a worker-verified export pointer owned by the interposer
and an application caller/module (existing PresentationDxgi module filter,
independent of enabling DXGI probing). Foreign or mismatching pointers are
left untouched, which can reduce coverage. Per-API thread-local recursion
guards report a forwarding error and return eErrorInvalidState on recursive
entry instead of overflowing the stack; this is an error path, not normal
observation, and may still cause the game to reject a call.

Tag masks are per call, not a complete frame or persistent resource table:

| Mask | Resource |
| --- | --- |
| 0x01 | Depth |
| 0x02 | Motion vectors |
| 0x04 | HUDless color |
| 0x08 | UI color and alpha |
| 0x10 | Linear depth |
| 0x20 | High-resolution depth |
| 0x40 | Backbuffer |
| 0x80 | UI alpha |

nonNull means the descriptor and native handle were non-null; null means
either was null. Both bits can occur for duplicate tags in a batch.
now/eval/present are submitted lifetime masks. Uninspected includes nonselected,
unsupported or truncated descriptors. No GPU contents are inspected or validated.
Constants record reset, cameraMotionIncluded and depthInverted as numeric SL
Boolean values; UINT32_MAX means uninspected. Frame "-" means unknown/not
applicable. The documented renderingGameFrames member was absent from the
inspected 2.7.30, 2.8.0 and 2.14.16 Constants headers.
All original calls and return codes are preserved. No substitution, resource
allocation, retention, or disk capture. Local tags passed through
slEvaluateFeature are not traced in this first pass. Protocol 18 requires
a matched EXE/DLL pair.


## First substitution positive control (.48–.50, protocol 19)

The previous paragraphs describe passive input tracing. This separate
branch-only experiment is disabled by default. Set
`REFLEXPROBE_EXPERIMENT_ZERO_MOTION=1` in the environment inherited by the
**target Cyberpunk2077.exe process**, not merely the controller. Launch the
GOG executable directly after Watch is armed. Enable FG probing and the
experimental input trace. No DXGI probing is required. Clear the environment
variable for an unmodified control. Keep all other settings identical
(4X and the same ~59 FPS Reflex limit for the startup comparison).

The substitution runs only for viewport 0 following a successful native
FG On request forwarded as On. It replaces a single extension-free volatile
floating-point motion-vector tag (RG16F, RG32F, or RGBA16F) with a private,
identically sized zero-filled D3D12
texture. It preserves the tag extent, lifecycle and original command-buffer
argument. A private direct queue uploads zeros once and establishes completion
with a fence before exposing the texture. No game-owned GPU memory is written
or retained. The source pointer is inspected during its valid tag call only.
No additional allocations on later calls; a new device, format, or dimension
passes through. A failed setup passes through; if GPU completion is uncertain,
one bounded allocation set is retained until process exit. One setup attempt
per target; initialization may briefly stall the render thread (2 s wait bound
after submission, driver calls themselves may block). The successful dummy
texture and device reference also live until process exit.

The log appends zeroMV=applied/unsupported/init-failed/mismatch/busy plus
DXGI format, dimensions and setup HRESULT to attempted motion-vector tags.
The normal result is still the actual slSetTag return code. An applied tag
does not prove FG generated frames. Because slSetTag is global, other SL
features using motion vectors may also see the replacement: restrict the
first test to startup playback and quit at the menu. This is deliberately
NOT missing-tag synthesis or an FG-only resource override. The menu has no
observed slSetTag calls to substitute; adding our own tags at the correct
presentation boundary is a separate experiment. No old pointers are replayed.
Protocol 19 requires a matched EXE/DLL pair. Raw storage remains RAM-only.

In the .49 Cyberpunk startup capture at 01:12:27–01:12:52, all 374
motion-vector substitution attempts were rejected by the eligibility path
with format 10 (RGBA16F), size 1280x720, and successful original tag
forwarding. The .50 change admits RGBA16F without changing the texture
format, upload algorithm, or any other eligibility guard. All four channels
of the substitute are zero; semantics of the original extra channels are
not established. Runtime initialization and substitution remain unverified.


## Second positive control (.51, protocol 19)

The .50 capture at 01:19:28–01:19:53 contained 384 equivalent applied
RGBA16F 1280x720 zero-motion substitutions, successful tag returns, and
normal exit. The ~15 application frames/sec with the 4X/~59 FPS settings
remained consistent with active FG; the tester noticed no visual degradation.
The capture does not directly count generated presentations.

To add flat depth, set both variables in the target's batch launcher:
```bat
set "REFLEXPROBE_EXPERIMENT_ZERO_MOTION=1"
set "REFLEXPROBE_EXPERIMENT_FLAT_DEPTH=1"
```
The new flag requires the original opt-in. It substitutes only the single
volatile kBufferTypeDepth tag on the same native-On viewport, not linear
depth, other tag types, or missing tags. Constant normalized depth is 0.5
(approximately 0.5 for R16_UNORM), avoiding either depth-range endpoint.
Constants, depthInverted, color tags and frame tokens remain untouched.
A second independent bounded allocation slot reuses the existing upload and
fence path for R32_FLOAT, R16_FLOAT and R16_UNORM. D32_FLOAT/D16_UNORM
and their depth-stencil-capable single-plane typeless resources instead use
a private DSV clear followed by transition to COPY_SOURCE and fence completion.
Other formats, including combined depth/stencil formats, pass through;
original metadata and actual return code remain in the log, with
flatDepth=applied/unsupported/init-failed/mismatch/busy. Existing zeroMV
status remains separate by tag type; no protocol layout changes.
As before, other SL features may consume these resources; startup-only test.
There is no claim that constant depth is geometrically correct, and no
claim that the new branch is native-build or runtime verified.


## Third positive control (.52, protocol 19)

The .51 raw startup capture at 01:26:26–01:26:51 contains 376 applied
zero-motion RGBA16F 1280x720 tags and 376 applied flat-depth R32_TYPELESS
1280x720 tags, all result=0. All 10,698 recorded API returns are successful;
normal process exit. Sustained ~14.75 application frames/sec at 4X and
59.018 FPS cap, with no visual degradation reported. Generated presentation
counts were not sampled during playback.

Streamline v2.14.1 ProgrammingGuideDLSS_G.md section 5.1 lists backbuffer
(automatically intercepted), depth and motion vectors as required; HUDless
and UI inputs improve UI handling. ProgrammingGuide.md documents removal
of a tag by passing a ResourceTag with a null resource pointer. The next
control tests that documented behavior in Cyberpunk, rather than supplying
a black or stale color buffer.

Add a third target environment variable, retaining the preceding two:
```bat
set "REFLEXPROBE_EXPERIMENT_ZERO_MOTION=1"
set "REFLEXPROBE_EXPERIMENT_FLAT_DEPTH=1"
set "REFLEXPROBE_EXPERIMENT_CLEAR_HUDLESS=1"
```
Only the single, extension-free, volatile HUDless tag on the native-On
viewport zero path is replaced by a null-resource HUDless tag with
eValidUntilPresent, retaining the original command-buffer argument.
The log preserves original metadata and appends hudless=clear-forwarded
(or unsupported), with the actual Streamline return code. No synthetic
success, no additional texture allocation, no changes to other tags,
constants or frame tokens. The backbuffer is still provided by the
existing Streamline swap-chain integration. This does not clear every
possible UI-related tag or claim the ten uninspected tag types are absent.
This remains a startup-only positive control; missing-tag synthesis in
menus is not implemented yet. Other SL features may consume shared tags.
No native build or runtime verification of .52 has been performed.


## First continuity attempt (.54, protocol 19)

The .52 capture at 01:34:48–01:35:13 had 363 successful submissions of
each private motion, private depth and cleared HUDless tag (1089 total).
All 10627 recorded API results were successful; normal exit and sustained
~14.75 application frames/sec at 4X. Tester saw smooth interpolation.
At SetOptions #488 the original mode returned Off, still forwarded On,
and all observed resource tagging ceased. Direct presentation counts
were not sampled.

Add REFLEXPROBE_EXPERIMENT_CONTINUE_INPUTS=1 to the preceding three
target environment variables. Only after successful native-On controls,
on the first forced-Off-to-On interval, send the already allocated
1280x720 RGBA16F motion and R32_TYPELESS depth resources plus null HUDless
tag directly through the verified SL interposer after successful
SetOptions. Preserve learned extents; the resources are immutable and
fence-complete. Use eValidUntilPresent, with no command list, as documented
in the v2.14.1 core guide. No game resource or command list retained.
Original options result unchanged; the extra tag call has its own real
result and syntheticInputs=forwarded marker. Stop after first error,
600 attempts or leaving the interval. This is deliberately a startup to
main-menu experiment, not a generic menu classifier, not resize-safe
or a solution for gameplay. Quit at the main menu after observing motion
and monitor FPS. No new presentation hook, allocation or protocol layout.
Native build and runtime unverified.


## First continuity result and extended window (.55, protocol 19)

The .54 capture (01:45:43–01:46:37) used After success, no multiplier
override (native 2X), and a 16944 us / 59.018 FPS Reflex cap. It contains
26902 successful recorded API results, 695 native-On frames with all
three controls applied, and 600 successful synthetic slSetTag calls
after the original mode changed to Off at SetOptions #815. No native
tag calls occur in the subsequent forced-Off interval. Application
constants cadence stays at 29–30/sec through 01:46:32, as expected for
2X. At 01:46:33 the 600-call experimental limit is reached (last synthetic
tag after SetOptions #1414); cadence returns to 59/sec at 01:46:34,
with forced On still accepted. 125 further SetOptions calls lack
synthetic tags. The tester reported normal cinematic motion and
apparently inactive FG at the final main menu. Exact menu entry time
and generated presentation counts were not independently captured.
Normal process exit; no reported transport overrun.

This is strong cadence-based evidence of continuity dependent on the
private input submissions, not direct presentation-count confirmation.
Extend only the bounded submission budget from 600 to 1800, to avoid
cutting off during the breach/menu transition. Retain all existing gates,
formats, lifetimes, stop-on-error behavior, environment variables,
and first-interval restriction. Same 2X settings recommended for the
next comparison. Quit after observing the menu, without entering
gameplay. At the tested 2X cadence the new budget is approximately
61 seconds; at 59 application frames/sec about 30 seconds.
No native build or runtime verification of .55.


## Preserve native rendering inputs (.56, protocol 19)

The .55 capture (02:05:13–02:06:43, 8,597,388 bytes, 64,879 lines)
uses Always, 4X override, 6338 us / 157.778 FPS cap. All 64,822
recorded API results were successful; no reported transport overrun;
normal exit. SetOptions #284–1280: 997 native-On frames, all three
substitutions applied. #1281–2745: 1465 forced-Off-to-On frames with
synthetic tags only, 39–40 constants/sec in most full seconds. The
1800-call limit was not reached. #2746–3406: 661 native-On frames with
all three positive-control substitutions applied again; synthetic
submission had stopped. #3407–3732: Off-to-On, no synthetic tags,
application cadence returned toward 158/sec. Tester reported better
but still laggy menu mouse, no menu visual artifacts, then severe
temporal/stair-step and shading artifacts during gameplay. Actual
presentation order, generated counts and exact latency not measured.

The positive controls deliberately corrupt native data and are not a
suitable normal gameplay path. When all four environment flags are
enabled, prepare the same private textures from native descriptors and
learn extents from successful original tag submissions; forward all
native tag calls unchanged, including HUDless. Log zeroMV=prepared,
flatDepth=prepared and hudless=observed (actual original API result
retained). Once first continuity interval finishes, stop preparing as
well. Keep standalone substitution controls available with the fourth
flag absent. Synthetic submission itself is unchanged: private motion,
depth and null HUDless only on the first eligible forced-Off interval,
bounded to 1800 calls. No changes to resource formats, constants,
frame tokens, hooks or protocol layout. The synthetic path now clears
HUDless at the transition rather than during preceding native frames;
continuity with this change has not yet been validated. This is not
repeated-interval, resize or generalized game support. Native build
and runtime unverified.


## Native preservation verified; rearm each interval (.57, protocol 19)

The .56 capture (02:21:00–02:22:33, 9,267,567 bytes, 71,187 lines)
uses Always, 4X, 6338 us / 157.778 FPS. All 71,130 recorded API
results were zero, no reported transport loss, normal exit.
SetOptions #320–1271: 952 native-On frames, 952 each prepared
motion/depth and observed HUDless, 12,376 original tag calls.
#1272–2658: 1,387 forced-Off-to-On frames, exactly 1,387 synthetic
tag calls, no native tags, mostly 39–40 constants/sec.
#2659–3294: 636 native-On frames, 8,268 original tag calls.
Later Off intervals #3295–3571, #3608–3980 and #4009–4333
received no synthetic tags; native On intervals #3572–3607 and
#3981–4008 resumed native tags. Off-only full seconds reached
157–158 application frames/sec. No positive-control replacements
anywhere in capture. Tester reported normal gameplay, smooth
menus and no perceived mouse lag; subsequent menus did not
demonstrate continuity because of the first-interval restriction.
GetState #6 at 02:22:24 reports 4 presentations (transient) after
native On resumed; not independent proof of synthetic presentations.

Rearm the 1800-call budget after each accepted native-On interval,
requiring fresh compatible native depth, motion and HUDless
observations. Preserve original native tags as in .56, reuse the
same immutable private resources, retain fixed dimensions/formats,
and keep the permanent fault latch on synthetic tag failure or
successful feature unload after any synthetic attempt. No rearm
merely because an Off interval reaches its cap; native On must
return. Failed setter after synthetic use also stops the experiment.
Same four environment variables, settings and test procedure.
Still not resize-safe, generic or directly presentation-count verified.
Native build and runtime of .57 unverified.


## Repeated continuity validated in Cyberpunk (.57)

Capture 02:36:00–02:37:27, 8,046,328 bytes, 60,484 lines,
60,426 recorded API results, all zero. No reported capture loss;
normal exit. Build 02:35:30, protocol 19, Always, 4X, 6338 us
(157.778 FPS), native Reflex On forwarded On + Boost throughout.

After the initial unprepared startup, native tagging starts at
SetOptions #298. The four subsequent native-On intervals
#298–1253, #2305–2807, #2942–3081, #3260–3284 comprise 1624
frames with 13 original tags per frame, all forwarded unchanged
(21,112 tag calls). Each interval includes compatible motion/depth
preparation and HUDless observation; zero native substitutions.
The four forced-Off intervals #1254–2304, #2808–2941,
#3082–3259, #3285–3381 contain exactly 1051, 134, 178 and 97
synthetic submissions respectively (1460 total), one per setter,
zero native tag calls, all result zero. Each synthetic call tags
private depth and motion plus null HUDless. Most complete seconds
maintain 39–40 application frames, consistent with 4X; none of the
four intervals reaches the 1800-call budget. The initial unprepared
startup is not covered by continuity.

Tester reports severe, recognizable FG-like artifacts while dragging
the 3D map, but prefers continued interpolation even with artifacts.
This is strong combined cadence, API and subjective evidence of
repeated continuity, not direct generated-presentation counting.
All five GetState calls occurred during startup, before the first
setter. No independent latency measurements. The exact map interval
was not timestamped by the tester.

Next comparison: run the same .57 binaries through Steam with the
overlay active, preserving the four target environment flags and
settings (4X, 6338 us). Verify overlay FG reporting through native
and synthetic phases and check for previous resolver/overlay
recursion or missing trace coverage. No Steam-specific code or
behavior changes for this comparison. Lower multipliers can be
tested separately afterward. Fixed resource format/size, per-interval
budget and Cyberpunk-only scope remain experimental.


## Steam overlay corroboration and live multiplier changes (.57)

The initial Steam comparison omitted the target environment flags;
do not classify it as a Steam compatibility failure. Repeated
comparison with the flags enabled succeeded according to the tester:
Steam overlay reported DLSS FG almost all the time after startup,
including menus, with generally acceptable quality except rapid
mouse scrubbing. Subjectively preferable in several ways to driver FG;
no controlled comparative latency or image-quality measurement.

Retained capture 02:56:58–02:58:32: 13,896,917 bytes, 108,019 lines,
108,000 recorded API results, all zero. 5,142 synthetic submissions,
20,476 original tag calls, 1,575 each motion/depth preparations and
1,576 HUDless observations, zero native substitutions. Normal exit.
Startup header discarded by rolling display, so build identity and
initial coverage not independently verifiable from this paste.
Transport overrun at 02:58:21 lost 2,824 calls; raw retention limit
reached at 02:58:23. All counts refer only to retained evidence.

With 6338 us / 157.778 FPS cap and Always override:
* #2229–4654: Off to On 2X, 2426 setters, first 1800 synthetic
  submissions, last at 02:57:31. Cadence 78–79/sec until budget
  exhausted, then as high as 158/sec. 626 subsequent setters
  without synthetic submissions.
* #5296–7020: Off to On, 841 synthetic at 2X, 624 at 3X,
  260 at 4X. Cadence settles near 79, 53, 39–40/sec respectively,
  but also returns to 157–158/sec briefly at 2X and 3X despite
  continuing successful synthetic calls.
* #7122–8801: Off to On, 1077 recorded synthetic calls at 4X,
  367 at 2X; 236 setter indices absent in transport gap.
  4X cadence 39–40/sec through 02:58:14, then often near
  158/sec despite synthetic submissions, before changing to 2X
  and settling near 78–79/sec again.
* #8852–9024: Off to On 2X, 173 synthetic calls, normal exit.
Native On intervals still forward original resources unmodified.

Steam compatibility demonstrated for this run. Live multiplier
changes produce expected stable cadence in synthetic phases.
Continuity is not literally uninterrupted: first budget cutoff
and additional native-rate excursions even with successful tags.
No timestamped overlay capture or GetState results in retained
portion to resolve those excursions; investigate separately.
Retain .57 behavioral baseline; no code changes in this commit.


## Deadzone input discovery (.58, protocol 20)

The .57 Deadzone retest (03:06:37 onward, Streamline interposer
2.9.0.0, NGX 2.14.16.0) again showed no experimental input hook
armed and no input events. The existing FG setter and getter
worked; SetOptions viewport 1, GetState viewport 0. The user
did not set the environment flags; even with them, .57's explicit
Cyberpunk executable gate and viewport/format requirements exclude
Deadzone. This is not a failed test of synthetic continuity.

Add bounded discovery observations for each of the five input
exports: worker verification/missing/foreign ownership; dynamic
resolver requests and rejection reasons; named direct IAT imports
and mismatches; successful wrapper acquisition; and feature resolver
requests. Named imports are diagnostic only, not authority to
patch. A reason is emitted once per API per process, at most 75
notes, through shared pending bits rather than the capture ring.
Controller drains them into the status log. No changes to original
forwarding eligibility, synthetic input code, or discovery duration.
No additional loader/version queries in resolver. Absence of a
request is not proof that the game never called that API (early
cached pointers, delay imports, another resolver or indirect
boundary remain possible). Notes are observations, not chronological
call traces; each controller poll may group several reasons.

Test Deadzone through normal Steam launch, Watch, FG trace enabled,
state-change capture sufficient for discovery notes (Raw optional),
same FG/GetState/Reflex settings as .57. No environment flags.
Both binaries must be rebuilt for protocol 20. Native compile and
runtime unverified.


## Deadzone early resolver race (.59, protocol 20)

.58 capture 03:24:05–03:24:59, normal exit, confirms every
one of the five input APIs had a GetProcAddress request rejected
before matching interposer verification and a worker-verified
export observation. The frame-token API also had a caller-excluded
observation. Notes are grouped by controller poll, not ordered
events. None armed. FG SetOptions viewport 1 and GetState viewport
0 remain unchanged. This supports the startup race as an actionable
cause, not proof that every early caller was eligible.

For DeadzoneSteam-Win64-Shipping.exe only, when the worker has not
yet published the matching interposer, independently inspect the
mapped PE64 export directory. Require direct named executable
exports for the modern feature resolver and slSetTagForFrame,
and exact equality between the requested direct export and the
actual returned pointer. Reject forwarded exports, invalid metadata,
and other pointers. No recursive GetProcAddress, version query,
LoadLibrary, code patch, or global worker publication from this
path. Existing application caller filter, atomic original binding,
per-API recursion guard and later worker-verified path remain.
Two new one-shot diagnostic reasons; shared layout unchanged.
No changes to Cyberpunk or synthetic eligibility.

Next test: same Deadzone Steam Watch configuration, FG trace on,
state changes, no env flags. Look for early direct PE verification,
dynamic hook armed, and actual input events. Native compile/runtime
unverified. Export identity is not a guarantee against inline
detours; the existing recursion guard remains essential.


## Deadzone resource capture established (.59) and detail decoder (.60)

.59 capture 03:30:21–03:31:15, 499,115 bytes / 3481 lines.
All five input wrappers armed via dynamic resolver with early PE
verification; frame token caller exclusion also observed (the
eligible request was wrapped). Normal exit, all displayed results
zero. 7869 frame-token calls and 1653 constants calls (including
state repeats), 3306 explicitly displayed tag calls plus one
reported equivalent tag call. Every displayed tag call uses
viewport 1; 1653 batches of four and 1653 batches of two.
All were entirely uninspected by the existing decoder. Native
constants viewport 1 version 2 reset 0 camera motion 1 depth
inverted 1. Tags disappear from displayed Off intervals and
resume with native On. State-change grouping does not establish
exact per-frame tag absence; raw capture needed if ambiguous.
Reflex Off accompanies later FG Off intervals. No synthetic
continuity attempted.

NVIDIA public v2.9.0 and v2.14.1 sl_core_types.h / sl_struct.h
declare ResourceTag and Resource v1 and identical ResourceTag
layout. Do not infer an ABI mismatch or absent resources solely
from the mask. .60 adds Deadzone-only first-four-tag descriptor
metadata (version, first GUID word, type, lifecycle, resource
version/GUID, native presence, descriptor format/dimensions/state
and extent). Validate full known GUID and version before reading
fields or continuing the array; no native object dereference or
GPU query. Unknown fields print UINT32_MAX. Native descriptor
format/dimensions may be unset for D3D12; not GetDesc results.
No changes to existing tag mask or forwarding/substitution behavior.
State-change grouping now includes count to separate alternating
two- and four-tag batches. Protocol 21; rebuild both. Same Watch
test, no env flags; short raw capture preferred to verify per-frame
resource disappearance if needed, state changes sufficient for
metadata. Native compilation and runtime unverified.


## Deadzone .60 descriptor evidence and startup question

Capture 03:37:47–03:38:32, normal exit, 143 displayed lines.
All five input wrappers armed. State changes now compress the two
alternating tag batches. No synthetic substitution or environment flags.
First 396 FG setters requested Off, forwarded On/2X successfully.
At 03:38:02 setter #397 requested native On/3X, forwarded On/2X;
#447 requested On/2X. Probe multiplier override remained 2X.
The exact menu transition/operator action is not timestamped.
An earlier .47 capture also started with native Reflex and FG Off,
before early PE verification and tag decoding were implemented.
This is evidence against attributing the initial Off request to .59/.60,
not proof of no hook-related regression. For a controlled startup
comparison, hold game settings and all other probe options fixed,
disable experimental FG input trace, launch normally and do not change
the multiplier until initial main-menu behavior has been observed.

Native viewport 1 tags have valid v1 ResourceTag headers, life=0
(eOnlyValidNow). Four-tag batch IDs 0,1,54,2 with extents 1536x864,
1536x864, 0x0, 1920x1080; two-tag batch IDs 53,23 both 1920x1080.
Depth, motion vectors, HUDless, backbuffer and UI color/alpha are
thus present as tag types. Each resource descriptor is non-null
but its inspected header has version 0 and first GUID word 0.
Native pointer, format, dimensions and state were deliberately not
read; UINT32_MAX in display means unknown, not actual descriptor
values. This explains the old zero tag masks without establishing
an ABI mismatch or a null native texture. Do not feed these descriptors
into the Cyberpunk substitution code without validating their layout
and actual native resource metadata. No behavioral code changes.


## Deadzone trace-disabled startup control and zero-header observation (.61)

.60, 03:46:46–03:47:28: repeated startup with experimental input
trace disabled, all other probe settings retained. Tester reports
FG initially inactive, briefly active during startup, then inactive
on reaching main menu. Changing native Reflex settings did not
reactivate FG; changing in-game multiplier did. Captured setters
#1–2141 requested Off/2X, forwarded On/2X; #2142–2514 requested
On/3X, forwarded On/2X, all successful. The forwarded mode,
multiplier and FG flags did not change at reactivation. GetState
viewport 0 shows VSyncAvailable Yes to No at #2558, with the
first displayed transient presentation count still one. State
changes omits later transient changes; tester's output observation
is separate evidence. The reported brief startup activation is
not independently established by these persistent setter states.
This rules out experimental input wrappers as a necessary cause
of the menu behavior, not all other probe effects.

Earlier .60 traced run has 1193 native-On setter calls
(#397–788, #859–1526, #1910–2042), 1193 constants calls,
1193 four-tag batches and 1194 two-tag batches including repeats.
The close count correspondence supports game-side resource
submission gating. Exact temporal absence is not proven from
grouped repeats alone. No change to Reflex or FG override policy.

.61 extends only the Deadzone detail decoder. For a descriptor
with full zero GUID, version zero and null extension pointer,
read the candidate public Resource v1 scalar fields under a
narrow SEH guard. Explicitly label them layout=zero-header-candidate;
unknown values remain UINT32_MAX if the reads fail. No COM calls,
native pointer dereferences, pointer retention, allocations,
synthetic use, or changes to the existing strict tag mask.
The candidate layout remains unverified, and non-null native
presence does not prove that the object is a valid D3D12 resource.
Shared structure layout unchanged (protocol 21). Native Windows
compile/runtime unverified. Rebuild both binaries, reenable input
trace, state changes, no env flags; activate native FG as before
and briefly exercise menu transitions.


## Historical binary startup regression control (December 10)

Tester reran the October 23 controller and DLL, source tag
2026-10-22.44-shared-resolver-filter, protocol 17. Controller SHA-256
e9ac4008f62057dc6926fa9c6441dfa17eeb210e4c4de9924d3a366d4481f31a;
DLL SHA-256
8b9c3f774777550f582cc75617eab38d281ebb0987cda1fff994868bd3333512.
Initial non-elevated Watch attempt at 03:48:54 failed at OpenProcess
with Win32 error 5; tester confirmed forgetting elevation. Rerun
elevated succeeded at 03:51:47. Same local interposer 2.9.0.0 and
NGX Reflex/FG 2.14.16.0 as the .60 comparisons.

Presentation off, Reflex and FG SetOptions/GetState on, Always Off
override, fixed 2X, retention on, menu detection off, Force Boost;
6329 us cap (versus 6338 us in .60). Initial Reflex Off at 03:51:51.
FG setters #1–516 requested Off/2X, forwarded On/2X, result 0.
At 03:52:03 #517 requested native On/2X, forwarded On/2X, result 0;
403 repeats through normal exit 03:52:11. Reflex changed to On
with original 16666 us, then 0, then 16666 us, all forwarded
On + Boost/6329 us. GetState viewport 0 changed VSyncAvailable
Yes to No at #943; SetOptions viewport 1. Tester confirms similar
main-menu activation trouble with the historical binary and recalls
the longstanding initial 60 FPS menu cap. This is a historical
binary control against a regression introduced by the new input hooks,
not a no-probe baseline or a byte-identical comparison of game and
driver versions. No behavioral changes required from this control.


## Deadzone .61 zero-header observation result (December 10)

Source tag 2026-12-10.61-fg-deadzone-zero-header-observation,
protocol 21, controller build 03:59:31. Trace-enabled capture
04:03:43–04:04:27. All five input hooks armed with early export
verification; normal exit. All displayed API results zero.
SetOptions 3975 calls (846 native On, 3129 native Off), all
forwarded On/2X, GetState 4800, Reflex SetOptions 8. Frame-token
calls 10025, constants 846, four-tag batches 846, two-tag batches
847 (including equivalent-call counts). Again the native-On
setter count matches constants and four-tag submissions exactly;
grouped capture does not prove temporal absence on every Off frame.

All six v1 tags on viewport 1 have life=0 and zero-header-candidate
Resource descriptors. Candidate scalar observations:

| Tag ID | Native present | Descriptor format | Descriptor dimensions | State | Tagged extent |
| --- | --- | --- | --- | --- | --- |
| 0 | 1 | 0 | 0x0 | 0x8E0 | 1536x864 |
| 1 | 1 | 0 | 0x0 | 0x800 | 1536x864 |
| 54 | 0 | 0 | 0x0 | 0x0 | 0x0 |
| 2 | 1 | 0 | 0x0 | 0x800 | 1920x1080 |
| 53 | 1 | 0 | 0x0 | 0x800 | 1920x1080 |
| 23 | 1 | 0 | 0x0 | 0x800 | 1920x1080 |

The plausible COPY_SOURCE state values (depth additionally carries
read-state bits) support the candidate v1 layout, but do not validate
the native objects. Descriptor dimensions and format are unset;
actual D3D12 GetDesc remains necessary before creating replacement
textures. Existing strict decoder still reports all tags uninspected,
as intended. No substitutions, native GPU calls or synthetic constants
were attempted. Native compile and execution of .61 are confirmed.

Next session: establish native resource type/format/dimensions with
narrow read-only validation on known D3D12 tags; learn viewport 1
and account for batch submissions, differing render/output extents,
and the apparent loss of constants during Off intervals. Do not
blindly replay old pointers or assume Cyberpunk's resource dimensions
and viewport. No new build or further testing requested tonight.


## Deadzone native resource descriptions (.62, protocol 22)

Following the successful .61 test, validate the candidate resource
layout against the actual ID3D12Resource interface. For the first
eligible non-null depth, motion, HUDless, backbuffer and UI-color
tag of each type, require the already accepted descriptor header
and scalar reads, eTex2d, null memory/view, then query
ID3D12Resource and read GetDesc. Cache only POD metadata, with
one attempt per tag type for the process lifetime, under a try-lock.
Release the temporary COM reference immediately. SEH guards the
diagnostic reads/calls; this reduces crash exposure but cannot
guarantee recovery from an invalid COM object or driver failure.
No game pointer is retained, no commands recorded or submitted,
no GPU allocations, no changes to native tags/constants/FG
options, no synthetic inputs. Tag 54 is NoWarpMask in SL 2.9.0
and was null in .61, so it is not sampled.

Report firstNativeDesc=ok with dimension, format, actual dimensions,
array size, mip count, sample count/quality and resource flags.
Otherwise report descriptor-rejected, QI-failed (HRESULT), or
exception. Cached descriptions are explicitly first samples,
not live validation of later resources or changes in resolution.
The original descriptor scalars remain visible separately.
Protocol 22 expands metadata; rebuild both binaries.
Native compilation/runtime of .62 unverified.

Test: normal Steam launch, Watch, input tracing enabled, State
changes, no environment variables. Activate native FG with
the game multiplier as necessary. Briefly enter/leave a menu.
This is preparation for a Deadzone-specific continuity experiment,
not a fix for FG dropout. Constants cessation will additionally
require a fresh frame-token/timing strategy before synthetic
constants are attempted.


## Deadzone .62 confirmed native descriptions; .63 private preparation

12:57:10–12:58:03, normal exit, all five input hooks armed.
4504 FG setters: 3079 Off, 1363 On, 62 Auto (all forwarded On/2X).
GetState 5285, Reflex setters 23, frame tokens 10471, constants
1425, four-tag batches 1425, two-tag batches 1426. On plus Auto
exactly matches constants and four-tag counts. Grouped metadata
does not establish per-frame timing. All five first native COM
queries succeeded (2D, one mip/array/sample, quality zero):

| Tag | Format | Actual size | Resource flags |
| --- | --- | --- | --- |
| Depth | 19 R32G8X24_TYPELESS | 1536x864 | 0x02 |
| MV | 34 R16G16_FLOAT | 1536x864 | 0x04 |
| HUDless | 24 R10G10B10A2_UNORM | 1920x1080 | 0x05 |
| Backbuffer | 24 R10G10B10A2_UNORM | 1920x1080 | 0x05 |
| UI | 90 B8G8R8A8_TYPELESS | 1920x1080 | 0x04 |

.63 adds separately gated preparation in ExperimentalDeadzone.h.
Requires exact Deadzone executable, FG input trace, viewport 1,
REFLEXPROBE_EXPERIMENT_DEADZONE_PREPARE=1 and the observed
four-tag batch with compatible verified first samples. Requery
the two current native objects and their devices once; require
1536x864, formats 19/34, single-sample 2D, depth-stencil flag
and same single-node D3D12 device. Private separate slots use the
existing bounded private queue/fence initializer. New optional
packed-depth path uses D32_FLOAT_S8X24_UINT DSV and clears depth
to 0.5 and stencil to 0, then transitions all subresources to
COPY_SOURCE. Motion is zero-initialized. Existing Cyberpunk
initializer defaults do not enable packed depth. No native
resource pointer is retained, no native tags or constants are
changed, no synthetic inputs submitted. This is a one-attempt
preparation control, not an FG continuity test. Potential one-time
CPU wait/hitch during creation; no per-frame allocation/COM queries
from preparation. Private textures retained until exit, as in
Cyberpunk. The output deadzonePrepare=prepared refers to successful
private allocation/initialization, not SL acceptance of synthetic
resources. Failure records stage and HRESULT. Protocol layout
unchanged (22); appended status values require matched binaries.
Native compile/runtime unverified. Next: establish safe fresh token
and constants timing before using prepared resources.


## Deadzone .63 private preparation result (December 10)

13:08:32–13:09:50; controller build 13:05:32, protocol 22.
All five input hooks armed. First four-tag batch at 13:09:14
(input #15709) reports deadzonePrepare=prepared hr=0x00000000
and native tag result=0. All five first native descriptions match
.62. Tester confirmed environment set on Steam via Process
Explorer; preparation success demonstrates the gate was active
in the target. No perceived hitch, normal exit. No synthetic
inputs were submitted, so this confirms initialization, not
DLSS-G acceptance of the private resources.

8661 FG setters: 7237 Off, 1424 On, all forwarded On/2X.
GetState 9485, Reflex setters 25, frame token calls 23661,
constants 1423, four-tag batches 1423, two-tag batches 1424.
All displayed results zero. Native On count is within one of
constants/four-tag count; do not assert exact equality here.
The grouped capture does not show per-frame ordering or token
association. First observed constants frame 5433 happens to
match the first native On setter ordinal; ordinals are not
frame identities.

Before synthetic constants: public Streamline v2.9.0
[slGetNewFrameToken implementation](https://github.com/NVIDIA-RTX/Streamline/blob/v2.9.0/source/core/sl.api/sl.cpp)
advances the ring for a null frameIndex or an explicit index
different from the current token, and reuses the current slot
for the same explicit index. Arbitrary extra requests can
rotate frame handles even when the intent is to retrieve an
earlier frame. Do not retain a token pointer across frames or
guess a new index from a setter ordinal. First use the already
available .63 Raw debug capture to correlate actual returned
frame indices, constants, tags, setter calls and transitions.
Short run, same preparation environment; no rebuild needed.
Thread and requested-index diagnostics can be added later if
the existing sequence is insufficient.


## UE plugin source follow-up: try native resource continuity first

The tester offered access to their UE source. The connected GitHub
account did not expose an UnrealEngine repository (EpicGames and
owner fork lookups returned 404). Independently inspected a public
reference copy of NVIDIA's UE5.7 plugin, not established as the exact
Deadzone SL 2.9 integration. Relevant source references (analysis
only; no proprietary implementation copied into ReflexProbe):

- [StreamlineDLSSG.cpp](https://github.com/XPOL555/unreal-engine-5.7-dlss4/blob/fa7cfe9b384635178f4a3c6c3d0f366f1b9bdc6c/Plugins/StreamlineCore/Source/StreamlineCore/Private/StreamlineDLSSG.cpp#L88):
  r.Streamline.ForceTagging defaults false; command-line
  -slforcetagging also enables force tagging. The resource
  tagging decision includes force tagging independently of FG state.
- [StreamlineViewExtension.cpp](https://github.com/XPOL555/unreal-engine-5.7-dlss4/blob/fa7cfe9b384635178f4a3c6c3d0f366f1b9bdc6c/Plugins/StreamlineCore/Source/StreamlineCore/Private/StreamlineViewExtension.cpp#L766):
  the tagging decision gates the render work, including constants
  and the four-resource batch; SetOptions can still run when
  that work is skipped. UI/backbuffer tagging is separately
  gated by the same tagging decision in StreamlineDLSSG.cpp.
- [StreamlineD3D12RHI.cpp](https://github.com/XPOL555/unreal-engine-5.7-dlss4/blob/fa7cfe9b384635178f4a3c6c3d0f366f1b9bdc6c/Plugins/StreamlineCore/Source/StreamlineD3D12RHI/Private/StreamlineD3D12RHI.cpp#L382):
  explicitly zeros the Resource structure, explaining the
  observed zero GUID/version pattern in this reference implementation.
- [StreamlineRHI.cpp](https://github.com/XPOL555/unreal-engine-5.7-dlss4/blob/fa7cfe9b384635178f4a3c6c3d0f366f1b9bdc6c/Plugins/StreamlineCore/Source/StreamlineRHI/Private/StreamlineRHI.cpp#L246):
  frame-token provider caches the last requested 32-bit engine
  frame counter under a lock; the render and Reflex paths can
  request tokens for different engine counters. This strengthens
  the case against relying on the most recently seen token.
- [Streamline 2.9.0 guide](https://github.com/NVIDIA-RTX/Streamline/blob/v2.9.0/docs/ProgrammingGuide.md#210-frame-tracking)
  documents explicit previous/next frame index lookup; DLSS-G guide
  requires matching constants and presented-frame indices and
  cautions against duplicate constants. Native frame association
  remains preferable to guessed synthetic constants.

Next controlled test: same .63 binary and ordinary override settings,
add only -slforcetagging to Deadzone's Steam launch options; no console
or synthetic preparation environment required. Keep the native FG
menu setting otherwise unchanged. Trace input calls, preferably
short Raw debug to determine whether constants and tags persist
during original Off requests, and observe actual FG output. If the
flag is recognized but an additional view-extension activation gate
blocks submission, investigate that separately; do not add both
flags in the first comparison. This is a native-input strategy,
not proof of success before the test. Retain synthetic preparation
as an independent experiment for titles lacking such a switch.


## Deadzone .63 Raw debug baseline before force-tagging

December 10, 13:15:32–13:16:18, protocol 22. Complete pasted log
parsed (21639 physical lines, 21557 API calls, all result 0, no
reported transport overruns or retention loss, exit 0). Preparation
successful, no synthetic submissions. 3663 setters, 4469 GetState,
14 Reflex setters, 9786 token requests, 1208 constants, 1208 four-tag
batches, 1209 two-tag batches. Original mode intervals:

| Setter ordinals | Original mode | Constants associated with next setter |
| --- | --- | ---: |
| 1–1321 | Off | 0 |
| 1322–1930 | On | 609 |
| 1931–2000 | Off | 0 |
| 2001–2599 | On | 599 |
| 2600–3663 | Off | 0 |

Every constants submission's frame index equals the immediately
preceding captured token request's returned frame index. All 609
first-interval constants frame indices equal the next setter ordinal;
all 599 second-interval constants frame indices are exactly 255
greater than the next setter ordinal. These are observed associations,
not a guaranteed API contract. Frame tokens can move backward and
forward among nearby frame indices.

Between setters #1930 at 13:15:56 and #1931 at 13:15:59:
298 GetState calls (one reporting two presentations, then 297
reporting one), 768 token requests, five Reflex setters, one trailing
two-tag batch, no constants or four-tag batches, and no FG setters.
The application-supplied GetState options eventually request Off.
This confirms a gap in setter traffic while observed FG output stops;
it is not proof of the internal reason. A synthetic continuation
triggered exclusively by FG setters would not cover that gap.
The tester also reports returning to the main menu leaves FG inactive.

Next comparison remains -slforcetagging with normal Always override
and input tracing, without synthetic submission. No new binary needed.
The UE force-tagging mechanism is an engine/plugin-specific option,
not a replacement for the general synthetic research path.


## Deadzone -slforcetagging comparison (December 10)

.63, protocol 22, 13:26:07–13:27:05, Raw debug, 22551 physical
lines and 22465 recorded API calls, all result 0, no reported
transport overruns or retention loss, normal exit. Tester confirmed
-slforcetagging; preparation environment remained enabled and
private initialization succeeded. No synthetic submissions.

3110 FG setters, all forwarded On/2X, 3873 GetState, 14 Reflex
setters, 11951 token requests, 1172 constants, 1172 four-tag
batches, 1173 two-tag batches.

| Setter ordinals | Original mode | Constants before next setter |
| --- | --- | ---: |
| 1–948 | Off | 0 |
| 949–1329 | On | 381 |
| 1330–1398 | Off | 0 |
| 1399–2190 | On | 791 |
| 2191–3110 | Off | 0 |

Frame indices were 2551 greater than the corresponding next
setter ordinal in the first native On interval and 2805 greater
in the second. No constants or four-tag batches occurred between
Off setters. Two trailing two-tag batches are associated with
transition gaps rather than evidence of continuous tagging.
GetState reports two presentations during native On and one
through the Off intervals, with transitional exceptions.
Between #1329 and #1330 (13:26:42–45), 297 GetState calls
(one two-presentation, then 296 one-presentation), 766 tokens,
five Reflex setters, one trailing two-tag batch and no constants
or four-tag batches. Tester suspected Alt-Tab in the similar
prior run; exact focus events are not recorded.

Conclusion: the launch parameter did not preserve native
inputs in this test. The capture does not prove the switch was
recognized by this plugin revision. The UE5.7 reference code is
not established to match Deadzone's UE plugin. Before another
launch-flag test, inspect the shipped game executable for the
ASCII/UTF-16 strings slforcetagging and r.Streamline.ForceTagging.
Presence is a lead, not proof of an active implementation;
absence is not conclusive if code/data are transformed.
If the CVar is present, an independently controlled Engine.ini
[SystemSettings] r.Streamline.ForceTagging=1 test may distinguish
the CVar path from argument parsing. Otherwise prioritize the
generic synthetic path and identify rendering-thread frame-token
association without guessing from setters or retaining token
pointers. No code changes; no rebuild.


The tester subsequently ran Sysinternals Strings64 against the shipped
DeadzoneSteam-Win64-Shipping.exe, filtering for slforcetagging and
r.Streamline.ForceTagging. Neither matched. This corroborates the
negative runtime test; no claim that the string scan proves absence
from all loaded modules or transformed data. Stop pursuing this
specific flag in Deadzone; retain it as a possible option for other
UE plugin revisions. Remove the flag for subsequent comparisons.

## .64 frame association observation (protocol 23)

The raw captures show that the immediately preceding token in global
capture order is often a different frame from the render frame:
for example, baseline Off setter #1931 follows token 2187, and the
next token reports 2186. During native On, constants use the
immediately preceding token's returned index, but token traffic
also advances and moves backward. Do not derive frame identity from
setter ordinal, latest global token, or presumed fixed offset.

Add thread ID to captured FG input and FG options events only when
Deadzone preparation and input trace are enabled. For frame-token
requests also record the explicit input index or implicit request,
before forwarding. Raw export shows tid and requestedFrame.
No new interception, no synthetic calls, no retained token pointer.
State changes excludes the changing requested frame index; no
thread-based grouping changes. Reuse the expected x64 alignment
padding in the shared/controller event and API-specific unions in
FgInputData rather than enlarging the per-event payload; native
structure sizes still need build verification. Protocol 23 requires
both binaries rebuilt. Test short Raw debug with the same preparation
environment, no force-tagging argument. Identify render-thread token
availability on Off setters before selecting a synthetic trigger.
No native compile/runtime verification yet.


## .64 native thread-association result (December 10)

14:13:03–14:13:37, .64/protocol 23, Raw debug. 15224 physical
lines, 15138 API calls, all result 0, no reported transport loss,
exit 0. Preparation successful. No main-menu FG multiplier toggle
this run, per tester. 2678 setters (832 Off, 624 On, 1222 Off),
3483 GetState, 5 Reflex setters, 7099 tokens, 624 constants,
624 four-tag and 625 two-tag batches. All tokens explicitly
indexed; all returned indices match. Thread 9412: all setters,
constants and tags, 3511 tokens and 3482 GetState. Thread 13308:
3588 tokens and one GetState. Render-side/game-thread roles
inferred, not independently named. All 624 constants match the
latest same-thread token; all also have a token since the prior
setter and GetState. The first Off interval has 311/832 such
fresh associations; final Off has 871/1222, including 347
consecutive setters #1459–1805 without a fresh token and 518
consecutive fresh associations #2161–2678. Do not treat a stale
token or the other thread's token as current.

## .65 first bounded Deadzone continuity control

Additional opt-in REFLEXPROBE_EXPERIMENT_DEADZONE_CONTINUE=1
requires PREPARE, exact executable and FG input trace. Thread-local
observation of explicit tokens, accepted v2 unchained native constants
and compatible accepted four-tag batch. Native accepted On/Auto on
viewport 1 arms only on matching fresh observations. GetState vp0
and each setter consume freshness. Forced-Off accepted On with
nonzero generated count can attempt only when fresh same-thread index
advances and no accepted native constants or primary tags for the
current cycle. At most 600 attempts total, fault on first failed
synthetic call or mismatched token or successful DLSS-G unload.
Re-request the observed explicit index (documented API, potential
ring advancement if other thread changed the current token); use
the returned pointer only within the call, never cache it. Replay
native camera description with identity temporal transforms, zero
jitter, 2D unjittered motion, nonzero invalid-motion sentinel, and
reset after a frame gap. Submit private packed depth/zero motion
and null HUDless using eValidUntilPresent; no native resource
substitution, no borrowing a game command list. Legacy tag's
logged frame is probe association only. Separate synthetic token,
constants and tag events show actual API results. Skips missing
fresh indices rather than manufacturing them. No guarantee of
continued validity if resolution/device changes after native tags
stop; first controlled run keep settings fixed. Optional UI/backbuffer
tags are not changed. Expected partial coverage only. Protocol layout
unchanged (23), rebuild matched binaries. Native compilation and
runtime acceptance unverified.

Q2RTX-MOD reference at 57c4c51d94f7e59778016e563c47e875d245eb8b:
direct NGX D3D12/Vulkan integration in src/refresh/d3d12/ngx_dlssg.cpp,
src/refresh/vkpt/DLSSG.cpp, dlssg_ngx.hpp and DLSS.c. Author's
empirical observations include invalid-motion sentinel vs zero motion,
projection/depth compatibility, create-time MFG count and separate
per-evaluation indices. Advertised 6X is not independently verified
as temporally distinct; code comments describe MFG midpoint issues.
GPL/MIT mixed licensing, research reference only, no implementation
copied into ReflexProbe.


## .65 first synthetic result (December 10)

14:55:57–14:56:37, Raw debug, protocol 23. Complete capture
parsed: 16822 physical lines, 16736 recorded API calls, all
result 0; no reported overruns, exit 0. Preparation succeeded.
2830 FG setters, 3635 GetState, 8 Reflex setters, 7071 tokens
(including 421 synthetic lookups), 1204 constants (783 native,
421 synthetic), 1988 tags (1567 native, 421 synthetic).
All 421 synthetic sequences succeeded. Frame ranges 1831,
2664–2735, 2737–3084 (1, 72, 348). Three synthetic reset=1
events, 418 reset=0. Each synthetic tag's next GetState reports
two presentations and status 0x2. All setters forwarded On/2X.

| Original mode | Setter range |
| --- | --- |
| Off | 1–921 |
| On | 922–1575 |
| Off | 1576–1908 |
| On | 1909–2037 |
| Off | 2038–2830 |

GetState totals: 774 On/2/status0, 10 On/1/status0,
2006 Off/1/status0, 424 Off/1/status2, 421 Off/2/status2.
No common-constants-invalid status reported. SDK 2.9.0 and
2.14.1 sl_dlss_g.h both define bit 1 as
eFailReflexNotDetectedAtRuntime. Reflex Off #5 at 14:56:22
and #8 at 14:56:25 precede the synthetic sequences; native
On restored between them. Positive runtime presentation
evidence, not proof of distinct generated images or visual
quality; tester visual confirmation pending. Final 348-frame
sequence ends at capture end, not the 600 attempt limit.

## .66 independent Reflex retention control

Optional REFLEXPROBE_EXPERIMENT_DEADZONE_KEEP_REFLEX=1 requires
both Deadzone experiment flags and FG input tracing. Only modern
Reflex SetOptions is affected. Learn a successful native On or
On+Boost request; subsequently convert Off to On, then apply the
existing Force Boost policy. Do not alter initial startup Off.
Clear authorization on failed Reflex setter. This retains Reflex
mode requests for the rest of the opted-in session; it is not a
general-purpose UI override and cannot force the engine to keep
calling Reflex sleep/markers. Existing capture reports original
and effective mode. No changes to synthetic input timing, budget,
formats, native tags or protocol layout. This isolates the effect
of preserving Reflex options on the observed status bit; no
promise that it will clear the bit or fill missing-token intervals.
Native compilation and runtime unverified.


## .66 Reflex retention result (December 10)

15:11:36–15:12:16, protocol 23, Raw debug. 17036 physical
lines (17037 including the trailing empty file-view line), 16949
API calls, all result 0, no reported overruns, exit 0.
3107 setters (713 native On, 2394 Off), 3907 GetState, 11
Reflex setters, 7049 tokens (6680 native, 369 synthetic), 1081
constants (712 native, 369 synthetic), 1794 tags (1425 native,
369 synthetic). Initial Reflex Off untouched; later Off #5,
#8, #11 forwarded On+Boost. All 3907 GetState statuses zero.
Off/1: 2825; Off/2: 369; On/1: 10; On/2: 703. All 369
synthetic submissions followed by status 0/two presentations.
Tester visually confirmed FG stayed active on return to main
menu at end, but otherwise switched off as normal.

Synthetic frame ranges 1717, 2135, 2784–2788, 3000–3361
(1, 1, 5, 362); four reset=1. 600 attempt limit not reached.
Final 362-frame interval continues until last captured GetState
#3907. Final native Off interval #2254–3107 has two gaps
without fresh same-thread tokens: #2254–2529 (276) and
#2535–2745 (211). Off intervals #1462–1787 and #1880–2217
each permit only one synthetic submission. The missing
render-side token, rather than Reflex status or attempt budget,
is the remaining limiting condition in this capture.

Two token-producing threads, 11764 (render-side) and 13608
(other engine thread, role inferred). Latest other-thread
index at native setters with an associated constants submission
is one ahead of the constants frame in 709/712 cases and
equal in 3/712. During missing-render-token intervals after
native activation, the other thread continues issuing indices
sequentially (e.g. 2508–2783 and 2789–2999 at setters
#2254–2529 and #2535–2745). The other-thread index is not
universally the current render frame: do not globally replace
the same-thread source or infer frame numbers from setter
ordinals. These observations suggest a bounded fallback worth
testing, not proof of correct synchronization.

## .67 separately gated observed-next-index fallback

Additional REFLEXPROBE_EXPERIMENT_DEADZONE_OTHER_THREAD=1
requires the existing preparation/continuity gates. Keep Reflex
retention enabled for the next comparison. Two atomic packed
thread/index slots hold only scalar explicit successful token
observations. A third token-producing thread permanently disables
the fallback, not the existing same-thread continuity path.
Learn the other thread only on accepted native On/Auto with
matching constants, native tags and fresh render token, and
require eight matching native observations where its index is
equal or one ahead. Mismatch resets the learning streak.
When no fresh same-thread token exists, use only the learned
other thread's observed index if exactly last submitted + 1.
No new inferred index, no setter-ordinal calculation, no
retained token pointer. Do not fall back if a fresh same-thread
token exists but is stale. Log source=other-thread-next on
the synthetic token event, using its otherwise unused count.
The frame-to-presentation association remains a hypothesis
during missing-token intervals, even with these guards. Explicit
token lookup may still rotate the runtime token ring. No changes
to resource/constant construction, Reflex policy, native forwarding
or the existing total 600-attempt limit; early successful
continuation may exhaust the budget before later menus.
No capture layout changes, protocol 23. Native compile/runtime
unverified. Test the first failing transition briefly before
extending budget or adding new triggers.

Historical research: PureDark's March 22, 2024 Dragon's
Dogma 2 DLSS3 enabler forced native FG activation and instructed
users to enable Reflex and DLSS. Contemporary reports associate
Reflex Off with pink/purple output; other crashes/freezes remained.
Capcom officially exposed FG May 31, 2024. The historical evidence
does not establish why Capcom initially withheld the option.
Reference: https://www.patreon.com/posts/dragons-dogma-2-100837988
and https://forums.developer.nvidia.com/t/dlss-g-is-in-invalid-state-reflex-not-enabled/276654 .
This is consistent with our .65 status-2 and .66 status-0
comparison; it does not prove visual correctness of synthetic
inputs or full Reflex marker continuity.


## .67 bounded cross-thread continuity result (December 10)

15:21:00–15:21:59, Raw debug, protocol 23. Build 15:20:14
(controller), 15:20:13 (DLL). Complete capture parsed: 31467
physical lines, 31385 API calls, all result 0, no reported
capture loss, exit 0. 5096 FG setters (3815 native Off, 1281
On), 5890 GetState, 23 Reflex setters, 15339 token requests
(14739 native, 600 synthetic), 1878 constants (1278 native,
600 synthetic), 3159 tag submissions (2559 native, 600
synthetic). All GetState statuses zero; initial Reflex Off
unchanged, subsequent seven Off requests forwarded On+Boost.
Private preparation successful. Threads 7724 and 6476.

Exactly 600 synthetic sequences, 581 same-thread and 19
other-thread fallback. All next GetState calls report two
presentations; aggregate GetState input options/presentations:
Off/1 4008, Off/2 599, On/1 15, On/2 1268. One synthetic
reset=1, 599 reset=0. GetState input options are caller input
and not a separate internal FG state.

| Native Off setter interval | Synthetic sequences | Other-thread | GetState 1 | GetState 2 |
| --- | ---: | ---: | ---: | ---: |
| 1–813 (initial) | 0 | 0 | 1108 | 0 |
| 1345–1579 | 235 | 5 | 0 | 235 |
| 1728–1790 | 62 | 4 | 1 | 62 |
| 1894–2059 | 166 | 5 | 0 | 166 |
| 2219–3195 | 137 | 5 | 840 | 137 |
| 3349–3769 | 0 | 0 | 421 | 0 |
| 3875–4043 | 0 | 0 | 169 | 0 |
| 4126–5096 | 0 | 0 | 1064 | 0 |

The table groups GetState calls in capture order between
setter intervals, not by caller-supplied input mode.
Initial startup GetState calls before the first setter are
not included. The 600th synthetic sequence follows setter
2355 at 15:21:35, frame 2609: token #11996, constants
#11997, tag #11998; GetState #3056 reports two presentations
and status 0. Setter 2356 onward cannot submit synthetic
inputs because the session-wide budget is exhausted.
Tester observed normally FG-disabling menus continued FG
longer than usual, then eventually stopped. The exhausted
budget explains the fourth interval's sustained dropout
and prevents further continuity in subsequent intervals;
the capture does not prove exact menu-entry times or
independently verify distinct generated image content.
Early Off intervals show near-complete runtime-reported
continuity. This is a positive result for the fallback,
not a proof that cross-thread association is universally safe.

## .68 extended continuity control

Only behavioral change: increase Deadzone's session-wide
attempt limit from 600 to 12000, centralize both checks in
ExperimentalDeadzone::kAttemptLimit. Keep the same four
opt-ins and all existing guards, including stop on API
failure or unload. No changes to resources, constants,
token selection, Reflex retention, native forwarding or
capture layout. Cyberpunk unchanged. Keep resolution
fixed, test a menu for at least 15–20 seconds, then
re-enter gameplay and repeat. Budget remains finite;
at about 79 rendered frames/sec it permits roughly 152
seconds of cumulative synthetic activity, not wall-clock
session time. Native compile/runtime unverified.


## .68 successful extended Deadzone continuity (December 10)

15:29:19 injection; final captured API call 15:30:28; exit 0
15:30:31. Protocol 23, Raw debug, 38705 physical lines,
38618 API calls, all result 0, no reported transport/retention
loss. 4968 setters (839 initial Off, 1369 On, 2760 subsequent
Off), 5795 GetState, 20 Reflex setters, 18213 token requests
(15455 native, 2758 synthetic), 4126 constants (1368 native,
2758 synthetic), 5496 tags (2738 native, 2758 synthetic).
Private preparation successful. Render-side tid 11532, other
tid 10080. Six subsequent Reflex Off requests forwarded
On+Boost. All 5795 GetState statuses zero. Each of the 2758
synthetic sequences was followed by a GetState with two
presentations. 2730 same-thread associations, 28 alternative
source, two synthetic reset=1. Budget used 2758/12000.
Tester confirmed all tested menus maintained visually acceptable
2X FG, barely noticed an artifact; higher multipliers pending.

| Native Off setter interval | Synthetic sequences | Other-thread | GetState 1 | GetState 2 |
| --- | ---: | ---: | ---: | ---: |
| 1–839 (initial) | 0 | 0 | 1133 | 0 |
| 1596–2533 | 938 | 5 | 0 | 939 |
| 2676–3065 | 390 | 5 | 0 | 390 |
| 3244–3404 | 160 | 3 | 1 | 160 |
| 3516–3891 | 376 | 5 | 0 | 376 |
| 4049–4285 | 237 | 5 | 0 | 237 |
| 4311–4968 | 657 | 5 | 95 | 657 |

Grouping by preceding setter, excluding startup GetState
before first setter. 2758/2760 post-native-Off setters
received synthetic inputs. Two missed setters are not a
persistent dropout. Final interval includes 94 single-
presentation GetState calls during a short setter-free
interruption: between #4504 and #4505 there are 18, then
between #4505 and #4506 there are 76; #4505 itself submits
frame 4758 successfully via fallback and its next GetState
reports two. #4506 resumes normal synthetic submission at
4759. Cause of interruption not established; no focus events
recorded. Other two single-presentation GetState calls are
#3977 and #5044 on transitions. Last frame 5221 synthetic
accepted and GetState #5795 reports two/status0. This is
strong positive evidence for practical 2X continuity, not
proof of uninterrupted interpolation at every presentation,
arbitrary resolutions, indefinite runtime or higher multipliers.

## .69 remove artificial Deadzone attempt budget

Remove both session-count termination checks and the numeric
limit, retaining the diagnostic attempt counter as uint64_t.
No other behavioral changes: all four existing gates,
same-thread preference, guarded other-thread fallback,
native input forwarding, Reflex retention, API-failure and
unload stops, private texture preparation and fixed-size
resource constraints remain. No per-frame allocation added,
no protocol change. Cyberpunk experiment retains its own
existing cap; not changed in this Deadzone-only commit.
Native compilation/runtime unverified. Next substantive
test is higher supported multipliers (3X/4X), not another
arbitrary endurance target. Keep resolution unchanged until
resource invalidation/recreation is addressed.


## .69 4X continuity and native HUD comparison (December 10)

Tester successfully built .69/protocol 23, with the four
Deadzone experiment flags and forced 4X, 6338 us output
cap. Tester reported menu continuity and visually acceptable
4X synthetic output, but conspicuously low-cadence HUD
updates during native gameplay. Capture confirms synthetic
frame 3191 at the end, setter #2938, followed by GetState
#3741 with four presentations and status 0; exit 0. Native
requests were 2X in this experimental run, forwarded 4X.

Tester subsequently performed a native game-selected 4X
control without the experimental insertions and reproduced
the same HUD behavior. The tester had previously played
Deadzone at no more than 2X. At the configured cap, ideal
rendered cadence is 78.889 FPS at 2X and 39.444 FPS at 4X.
The reduced HUD update cadence is therefore consistent with
native behavior rather than an observed continuity regression.
Actual per-element update rates and interpolation policy were
not instrumented. The native-control visual report is from
the tester, not a separately supplied control capture.

Result: practical 2X and 4X synthetic menu continuity with
no observed native gameplay degradation in these comparisons.
This is not proof of pixel-identical native output, correct
interpolation under all conditions, or all-resolution support.
No behavioral changes; no rebuild needed for this record.

## .70 QoL: extract input hooks

Move the core SL2 input hooks, diagnostic publication, native descriptor
sampling and both experimental submission paths into FgInputHooks.cpp,
with a narrow header for resolver binding and post-setter dispatch. The
shared mapping and error callback are bound after protocol validation,
before hook installation. Resolver discovery and FG option policy stay
in ReflexProbe64.cpp. No intended changes to native forwarding,
experimental gates, frame limits, tags, capture layout or protocol 23.
Inline experiment state is shared across translation units (C++17).
Native build/runtime not verified.

Satisfactory clarification: tester recalls ordinary menus maintaining FG
and a distinct failed experiment attempting to keep Reflex active when
requested Off. Historical TestFindings describes a failed FG Off override;
retain that historical record pending a targeted capture rather than
conflate Reflex Off with DLSS-G Off or overwrite the observation.

## .71 shared private allocator and learned initial dimensions

Extract private D3D12 texture initialization to FgPrivateTextures.cpp/h.
Both reference paths retain their own authorization and resource slots.
Remove fixed 1280x720 and 1536x864 restrictions from continuity; use
validated native initial descriptions and full-size extents, keep known
format contracts, single-node/single-mip/array/sample and size bounds.
Deadzone validates current depth and MV COM descriptions on each primary
batch, rather than treating cached diagnostic samples as live descriptions.
Synthetic resource metadata comes from the actual private texture desc.
Mismatch refuses readiness, preserves allocations, and allows native
forwarding. No replacement allocation on resize yet: retirement and
changes while tags are absent remain unresolved. Additional native COM
queries may impose overhead; measure before production. No new game
eligibility, no protocol layout change, native build not verified.

## .72 generic read-only input discovery

Remove the executable-name restriction from explicit token-index/thread
telemetry, bounded scalar tag details and early direct modern SL2 export
verification when the input probe is selected. Early verification still
requires the named interposer module, direct exact export identity,
modern resolver/frame-tag exports, and application caller ownership.
No file-version API in the resolver. No input-probe behavior with tracing
disabled. Full v1 GUID validation for strict tag masks; zero-header
payloads remain diagnostic candidates, not accepted v1 masks.
The native COM first-sample diagnostic remains restricted to known Deadzone
D3D12, not applied to arbitrary Vulkan handles. No executable-independent
synthetic eligibility yet. No extra shared event bytes; more populated
metadata and potentially more verbose Raw output when tracing is selected.
Next Witcher trace can expose tag layouts, frame associations and native
Off behavior without any experiment environment variables. Native build
and runtime unverified; no stable main changes.

## .73 QoL: compact tagged capture payload

Audit the transport writers, controller drain and format/state dispatch:
all already select FG options, FG input or presentation by event kind.
Replace the three simultaneous payloads with an anonymous POD union in
both transport and controller capture. Reflex-only calls have no active
payload requirement. Keep existing sequence publication and recheck,
raw capacity 131072, transport capacity 4096, and RAM-only policy.
Protocol 24; rebuild both binaries. x64 layout arithmetic predicts
712 -> 520 bytes per transport event (2.78125 -> 2.03125 MiB ring)
and 704 -> 520 bytes per captured event (88 -> 65 MiB raw allocation).
Static assertions enforce the new sizes at native build time. These are
layout estimates, not measured process working sets. The largest FG
input payload still sets the union size even with tracing off; an optional
sidecar remains a possible later improvement, not implemented here.
No intended output/logging or compression changes. Native build and
all-probe regression unverified.

## .74 QoL: isolate continuity policy dispatch

Remove both game-specific experiment header dependencies from the main
injected translation unit. Expose narrow input-module dispatch for FG
setter/state and Reflex retention, preserving original/effective request
logging and Force Boost ordering. The main hooks bypass experimental
callbacks when input tracing is disabled. Cyberpunk readiness update
also bypassed unless its positive-control gate is selected. No new
experimental eligibility, no protocol change from 24, no UI changes.
The previous environment gates remain reference controls. This ends the
initial QoL series: generic scalar observation is ready for a new title,
but generic synthetic authorization, safe resize retirement, independent
UI policy and optional diagnostic sidecar remain future work.
Native build and runtime unverified.


## .74 Deadzone post-refactor regression (December 10)

16:09:29 injection, 16:11:35 exit 0, protocol 24, State changes.
Controller and DLL report build 16:08:27. All five input hooks
armed; early direct export identity checks succeeded. Forced 2X,
6338 us, retention On, menu detection Off, Auto-to-On and Always
Off-to-On, Force Boost, four existing experiment flags. Preparation
succeeded for 1536x864 depth/MV. Tester confirmed normal gameplay
into one map and menu continuity after manually changing the FG
setting at initial main menu. Steam stopped indicating FG during
hard loading screens. No persistent dropout reported.

Complete compressed capture: 5894 physical lines, 70360 represented
API calls (state records plus repeat counts), no reported capture
overruns or nonzero API results. 8747 setters (1240 initial Off,
5581 native On, 1926 subsequent Off), 10422 GetState, 23 Reflex
setters, 51168 input calls: 28649 native tokens, 1925 synthetic
tokens (1905 same-thread, 20 other-thread), 5581 native constants,
1925 synthetic constants, 11163 native tags, 1925 synthetic tags.
Synthetic sequence coverage 1925/1926 post-activation Off setters.
All displayed GetState status values OK. GetState compression
intentionally excludes transient framesPresented; repeated calls
cannot be interpreted as identical presentation counts.

Initial main menu: initial Reflex Off at 16:09:33, FG setter #1
at 16:09:36 native Off forwarded On/2X. First observed native
constants #3300, depth/MV tag batch #3302 and native On setter
#1241 (4X forwarded 2X) at 16:09:47. No native input readiness
before that. Tester reports settings already indicated enabled FG,
but actual FG started only after changing the game setting.
Continuity requires prior valid native activation, so cannot
bootstrap this initial condition. Exact reason engine initially
requests Off remains unknown; do not attribute to QoL refactor.
First synthetic sequence at 16:09:58. The 16:10:23–29 gap between
reported Reflex Off/one-presentation sample and next FG setter
transition is consistent with loading interruption, not proof
of its exact boundaries or mechanism. No presentation hook in
this capture. Do not force FG through hard loads without a
demonstrated input/presentation path or benefit.

## .75 State changes token stream correction

5718 of 5894 lines were token records/repeat notices. Native
and same-thread synthetic explicit lookups shared a state stream
because both use count=0. Their differing synthetic status caused
alternating per-frame display. Key token streams additionally by
synthetic status and explicit/implicit request type; existing
count key separates the other-thread fallback. Retain equivalence
checks and repeat counts within each stream, result transitions,
all Raw debug data, and existing 32-stream capacity. Constants
and tag stream grouping unchanged. Clarify trace startup banner:
tracing alone does not substitute inputs, but separately opted-in
experiments can. No injected behavior or protocol change.
Native compilation and new compression output unverified.


## .75 Witcher 3 clean frame-based capture (December 10)

GOG DX12, Watch, PID 3776, build 16:17:07 controller / 16:17:06 DLL,
protocol 24, Streamline Reflex and DLSS-G 2.14.1.0. Forced 2X,
16944 us (59.018 FPS), Force Boost, Auto-to-On, Always Off-to-On,
retention On, menu detection Off. Injection 16:25:30, exit 0
16:26:07. 36515 physical lines, 36443 API calls: 21125 token
lookups, 11904 frame-based tags, 1197 FG setters, 324 GetState,
946 constants, 946 Reflex setters, one feature-loaded call (true).
All result 0; no reported transport or retention loss. No legacy
tag calls. All FG setters, constants, tags and state queries use
viewport 348957 in this capture. All 946 Reflex requests native On
forwarded Boost. GetState status OK throughout: 317 two-present,
five one-present and two initial zero-present samples. Native Off
intervals do not have regular GetState calls; do not infer menu
presentation counts from native On samples.

Native setter ranges: 1-484 Off, 485-603 On, 604-658 Off,
659-710 On, 711-916 Off, 917-1067 On, 1068-1197 Off.
All 875 native Off setters accepted as On. After first native On,
all 391 Off setter intervals contain the same 14-tag sequence:
null 0/1/2/69, nonnull 0/1/0/1/3/4, null 0/1/2/69.
Example setter #604, frame 353, input #13254-13283. Native
depth and motion vectors remain available, likely for upscaling;
their actual use by an evaluation has not been instrumented.
Tags 3/4 are scaling input/output color, 69 is UI alpha, verified
against SL v2.14.1 include/sl_core_types.h. Do not replace the
nonnull inputs or earlier null batch blindly. Native Off is not
simply missing resource submission. The later clearing of depth/MV
is a candidate intervention point, but evaluation ordering, resource
identity/state and lifetimes still require validation. Real depth/MV
states are 0x400/0x8, later MV state 0; extent 1280x720. Native
HUDless/UI alpha 1920x1080 state 0x4. Frame zero startup depth/MV
extent 1920x1080; not a suitable sole template for gameplay.
Resource header v1 and actual native pointers present; scalar format
and dimensions 0. Actual texture formats unknown.

## .76 bounded explicit D3D12 descriptor observation

Add REFLEXPROBE_EXPERIMENT_D3D12_DESCRIPTORS=1 opt-in for a known
D3D12 target, with tracing enabled. Generic (no new game names).
Use existing guarded COM QI/GetDesc/Release, only verified v1
texture descriptors with native pointer and no Vulkan memory/view.
Separate bounded 32-entry cache by viewport, tag ID, extent and
reported state; include scaling input/output and UI alpha. No
native pointers retained, no GPU work or tag substitutions.
First-sample snapshots, not live per-frame descriptor validation;
formats can change without a key change. At most 32 queries,
no eviction, contention skips. Existing Deadzone diagnostic and
readiness path unchanged. No protocol layout change. Native
compilation unverified. Use a short 60 Hz test through gameplay
and one FG-disabling menu, no other experimental flags.


## .76 Witcher 3 descriptor result (December 10)

The initial .76 run had no descriptor records; tester confirmed the
environment variable absent from the game process. Switching the non-Steam
GOG shortcut to the known Cyberpunk cmd.exe /d /c call batch arrangement
worked. Batch sets the D3D12 descriptor variable and launches witcher3.exe
with start "" /D "%~dp0" "%~dp0witcher3.exe". Exact reason inline Steam
launch options did not propagate the variable is unknown.

Successful .76 run PID 6660, Watch 16:57:05, exit 0 at 16:57:35,
build 16:34:19 controller/16:34:18 DLL, protocol 24. EXE SHA-256
7838d09a5c7d9a102944d1d0654e5aed4beac63aa97245739ce0c9f01ae26db6,
DLL 046782c472f5c0e1158f696b83d416715009be1f9e3af70eef8812ec191ce066.
Complete 26816 physical lines; 26744 API calls: 15410 tokens, 8854
frame-based tags, 929 setters, 682 constants, 682 Reflex setters,
186 GetState, one feature-loaded call. All API results 0; no
reported loss. GetState statuses 0: 180 two-present, four one-present,
two zero-present. Native setters 1-505 Off, 506-624 On, 625-736 Off,
737-801 On, 802-929 Off. All 240 post-activation Off intervals match
the 14-tag pattern described above. On intervals: 178 full eight-tag
sequences (nonnull 0/1/0/1/3/4/2/69), six shorter 0/1/2/69.
Owner thread 3516; observed viewport 348957, not a permanent ID.
2894 successful cached native descriptor records across ten distinct
keys. Initial depth/MV 1920x1080; gameplay second pair depth format 19
R32G8X24_TYPELESS and MV format 34 R16G16_FLOAT, 1280x720.
Native depth flags 0x20 (no ALLOW_DEPTH_STENCIL), MV flags 0x25.
HUDless fmt 28 and UI alpha fmt 61, 1920x1080, both flags 0x25.
Scaling input/output fmt 10, 1280x720/1920x1080, flags 0x25.
At frame 258 sample actual depth/MV 960x540 but tag extent 1280x720;
cached first MV sample persists for state 0x8. Later state 0 MV
sample confirms 1280x720. Not evidence that every state 0x8 MV
allocation is 960x540. Live source validation is required.

## .77 first frame-based continuity intervention

Separate FrameTagContinuity.cpp/h. Explicit opt-in requires both
REFLEXPROBE_EXPERIMENT_D3D12_DESCRIPTORS=1 and
REFLEXPROBE_EXPERIMENT_FRAME_TAG_CONTINUITY=1 plus FG input trace.
No executable, viewport, or literal resolution matching. Learn one
owner from accepted native On/Auto, require exact full native-On
eight-tag sequence and current valid native v2 constants before
arming. Shorter native sequences do not arm. Same-thread exact
frame-based tag identity, validated v1 single tags with present
lifetime, full-size second depth/MV pair, device and actual COM
desc validation (not descriptor cache), no resource pointers from
the game retained. One immutable private texture per type; packed
depth privately allocated with ALLOW_DEPTH_STENCIL, flat depth 0.5,
zero RG16F MV. Validate current source dimensions/device against
private slots; no resize recreation. Require the complete native
Off 14-tag sequence and same-frame native constants; append exactly
one two-resource frame-based tag batch after final native null UI
alpha. All original calls preserved, their results unchanged.
HUDless and UI alpha remain null. No synthetic constants or new
frame token lookups, no legacy tag calls. Direct original tag call
inside existing frame-tag recursion guard, with null command list
for valid-until-present resources. Separate synthetic log marker.
Disarm on mismatched sequences/unsupported layouts and disable on
synthetic failure or successful feature unload. This is a narrow
observable-pattern experiment, not general frame-based support.
Allocation may cause a bounded one-time stall. Native constants
may not be ideal for synthetic depth/MV; actual FG and image
quality unverified. COM live validation adds experimental overhead.
Possible asynchronous SDK consumption/ordering behavior remains
to be tested. Native Windows build unverified. Protocol 24 layout
unchanged, rebuild both for new status labels. Keep 60 Hz and 2X,
add the second variable to the existing working GOG batch.


## .77 Witcher 3 first continuity result (December 10)

Tester reports FG remained active in normal in-game menus after starting
gameplay. Initial main menu still lacked FG; return to main menu was
not tested. This matches the deliberate post-native-On arming policy,
not proof that the main menu can never be supported.

Watch PID 15288 at 17:09:49, exit code 0 at 17:10:30.
Both builds 17:07:50, protocol 24, source .77.
EXE SHA-256 3391a8cacf03a3a6321a87b877d57fe2d896817aee24c5c950cb208c5e7bd36c;
DLL 38d2f4bfb38be87233bdc82508233bebaec5a9a6fb1222e95fa189a8dd9a57dc.
Full 7099921-byte capture parsed: 39077 physical lines, 39004 API
calls, all result 0. 22741 token requests, 12500 frame-based tag calls
(12234 native, 266 synthetic), 1332 setters, 196 GetState,
1117 constants, 1117 Reflex setters, one feature-loaded call.
No reported loss. Both private allocations succeeded at frame 664,
17:10:13, native input #20659 and #20662, formats 19 and 34,
1280x720. No preparation rejection records. Owner thread 8912,
viewport 348957. Native setter ranges 1-872 Off (startup), 873-991 On,
992-1004 Off, 1005-1079 On, 1080-1332 Off. Synthetic submissions
exactly once per each of the 266 post-activation Off intervals,
frames 777-789 and 865-1117, none during native On/startup.
All 266 intervals contained the complete 14-tag native sequence
and a native constants submission for the corresponding frame.
First synthetic input #23732 (line 25694), immediately after null
UI alpha #23731; last #36356 (line 39073), result 0.
All GetState statuses OK: 191 two-present, three one-present,
two zero-present. One two-present sample in first Off interval
(#122); no GetState calls in final 253-setter Off interval.
Tester observation is the evidence for visible continuity there,
not a per-frame GetState measurement. No synthetic constants or
token lookup calls. No image-quality or higher-multiplier claim.
Next: same .77, no rebuild, return to main menu after gameplay,
observe menu continuity and subsequent gameplay reentry. Do not
change implementation until that behavior is known.


## .77 Witcher 3 follow-up: partial menu continuity, not universal

Tester clarified ordinary in-game overlay menu retains FG, but map and
returned main menu do not. Initial main menu also remains unsupported.
Second run PID 1384, Watch 17:11:25, exit 0 17:12:14, same .77 hashes
as previous capture. Full 8110525-byte file parsed: 43854 physical
lines, 43782 API calls, all result 0, no reported capture loss.
25426 token requests, 14056 frame-based tag calls (318 synthetic),
1481 FG setters, 372 GetState (366 two-present, four one-present,
two zero-present), 1223 constants, 1223 Reflex setters, one feature
load. Prepared private 1280x720 fmt19/34 at frame 256 (input #10628
and #10630). All 611 post-activation native Off setter intervals:
620-654 35 synthetic, 675-706 32, 851-922 72, 954-955 2,
956-1107 zero (152), 1164-1340 177, 1341-1481 zero (141).
318/318 full fourteen-tag patterns receive one synthetic batch;
0/293 eight-null-tag patterns receive one. At setter 956 frame 705
17:12:00 (line 26622), and setter 1341 frame 1090 17:12:10
(line 39989), the intermediate scaling/depth/MV tags disappear.
The new pattern is null 0/1/2/69, native constants and Reflex On,
null 0/1/2/69. Same viewport/thread. Seven extra setters #1343-1349
repeat frame 1091 with no new constants. Last synthetic at frame
1089 input #37109. UI phase identity inferred from tester report and
ordering, not individually timestamped by the game. Previous result
was a narrower success than initially characterized.

## .78 opt-in clear-only frame-tag continuity

Extend existing explicitly authorized frame-tag experiment, no extra
environment variable. Recognize the two exact native Off patterns
by the fifth tag, require same owner/viewport/frame, original
successful native tags, prior native-On readiness and current native
constants for each new synthetic frame. For the eight-null pattern
reuse the immutable private pair, submit after final null UI alpha.
No new native pointers, no synthetic constants, no additional token
lookup. Repeated frame IDs accepted only after a completed clear-only
frame, require the same complete clear-only pattern, skip repeat
synthetic submissions. No startup bootstrap. Preserve live COM source
validation for the long pattern. No live dimension/device validation
is possible in the null-only path: last validated private extent is
an experimental assumption and resize/device changes are not covered.
Distinct syntheticInputs=frame-tag-clear-only marker. Same protocol 24
layout, rebuild both for status labels. Windows compile and actual FG
through map/main menu unverified.


## .78 Witcher 3 clear-only continuity validation (December 10)

Tester confirms map and returned main menu retain FG, unlike .77.
Initial main menu remains inactive. This run deliberately uses After
success instead of Always; startup Off requests remain Off. Native
activation is still required by the experimental input state machine.
Do not confuse startup bootstrap with preservation of established FG.

Watch PID 8724 at 17:19:17, exit 0 at 17:20:23. Source .78,
protocol 24, both builds 17:18:23. EXE SHA-256
b80f017735be1ce018e65cbd080095f2ca172e5d1076b05b22f491fd06b7a369;
DLL 3d408149f529bcdfb7578ad8388ca896e33e4dd4ffd370e8a2e09698c75672cf.
Full 9984594-byte log parsed locally: 54917 physical lines, 54844 API
calls, all result 0, no reported loss. 31965 tokens, 17220 frame-based
tags (16312 native, 908 synthetic), 1892 setters, 1671 constants,
1671 Reflex setters, 424 GetState, one feature-loaded call.
GetState statuses all OK: 419 two-present, three one-present, two
zero-present. Private fmt19/34 1280x720 prepared at frame 348,
17:19:36, inputs #12425/#12430. Owner thread 11624, viewport 348957.

Native setter intervals: 1-555 Off unchanged, 556-674 On,
675-715 Off (41 long synthetic), 716-756 On, 757-842 Off
(86 long), 843-896 On, 897-1153 Off (2 long, 255 clear-only),
1154-1202 On, 1203-1549 Off (2 long, 345 clear-only),
1550-1708 On, 1709-1892 Off (68 long, 109 clear-only, seven repeated
frame setters skipped). All 915 post-activation Off requests
forwarded On. 908 distinct eligible frames received exactly one
synthetic batch, 199 long and 709 clear-only; no duplicates and none
during native On/startup. Setters 1779-1785 repeat frame 1564
without new constants, correctly skipped. Repeated native clears
could overwrite previous tags for that same frame; absence of a
new rendered presentation is not independently proven. First
clear-only synthetic input #23214, frame 685, 17:19:48. Final
synthetic #50854, frame 1671, 17:20:22, result 0. No preparation
rejection. User's overlay observation supports actual menu FG,
not a per-frame proof of generated image delivery or uniqueness.

Scope: successful 2X preservation through observed menus after
native activation. Startup FG, resolution changes, higher multiplier
quality, device changes, and general frame-based integration
compatibility remain unverified. Recommend retaining the post-success
scope rather than expanding to independent startup bootstrap now.


## .78 Witcher 3 4X subjective quality and capture compression

Tester reports excellent mouse feel with 4X, smooth map and other
menus, but awful stutter in the Escape overlay menu coincident with
log spam. Normal 165 Hz configuration, 6338 us (157.778 FPS),
After success, State changes, protocol 24, same .78 binary hashes.
Watch PID 15404 at 17:26:08, exit 0 at 17:27:37.
Full 2383163-byte compressed capture parsed locally: 8228 physical
lines, 127905 represented API calls, 75596 token lookups, 38868
frame-based tags, 4110 constants, 4110 Reflex setters, 4325 FG
setters, 896 GetState, one feature-load call. No displayed nonzero
API result or reported transport loss. Native setter ranges:
1-1833 Off unchanged, 1834-1989 On, 1990-2021 Off, 2022-2250 On,
2251-3403 Off, 3404-3833 On, 3834-3961 Off, 3962-4040 On,
4041-4325 Off. 1598 post-activation Off requests and 1598 represented
synthetic batches (448 long, 1150 clear-only). Preparation at frame
1625, inputs #45646/#45648, fmt19/34 1280x720. Only one displayed
GetState status (OK, initial transient 0); repeat counts do not
establish actual presentation counts or timing.

6735 displayed tag records. Native On frames repeatedly alternate
MV state 0x8 and 0x0, and scaling tag IDs 3/4 share the same zero
mask; the long Off pattern additionally alternates null and live
depth/MV. Clear-only interval compresses well. Log spam therefore
occurs in gameplay too, and is especially large in the long Off
path. It is not repeated synthetic failure. Correlation with stutter
is not proof of causality. Cached firstNativeDesc dimensions must
not be interpreted as per-frame live dimensions.

## .79 controller single-frame-tag compression

For single-tag frame-based calls, extend the existing stream key
with detail count, actual tag ID, native presence, and reported
resource state. These are independent resource-submission roles,
not necessarily sequential state changes within one role. Keep
full metadata and result equivalence checks within each stream;
record repeat counts and initial metadata per role. Returning to
an already-seen role does not itself emit a new state line; FG
setter transitions remain logged. Raw debug and injected behavior
unchanged. Existing bounded stream capacity and overflow warning
retained; more complex integrations could exhaust that capacity.
No protocol layout change. Native compile and performance effect
unverified. Retest Escape at same settings after rebuilding both
for consistent build identification, without additional Raw trace.
If stutter persists with quiet logging, investigate timing of the
live COM validation / original tag submission and actual frame
delivery separately from compression.


## .80 resolution and SR diagnostics (protocol 25)

After .79 successful Witcher 3 gameplay reentry, changing SR Quality input
dimensions from 1280x720 to 1114x626 rejected synthetic preparation with
E_INVALIDARG; restoring original dimensions restored operation. Native
calls succeeded. Immutable slots are process-lifetime, not a dynamic
texture cache; a private initialization fence does not establish when
Streamline has finished consuming later submissions. DRS remains unsupported.
.80 separates preparation annotations from ordinary single-tag streams,
reports retained/requested dimensions, adds FG DRS/input/output metadata,
observes ResizeBuffers1, and adds read-only slDLSSSetOptions observations.

## .81 batched continuity (December 10, protocol 25)

Decima .80 raw capture: setter/GetState thread 13260; token/constants/tag
thread 18240. FG batch IDs 1,0,2,23,53; active mask 0x0F, null 0x40,
all-clear mask 0x4F. Scaling batch of six precedes the FG batch and
contains native depth/MV even when FG is cleared. Native constants persist
in captured gameplay menus. At frame 878 native FG depth fmt19 and MV
fmt34 are 1280x720; HUDless fmt28/UI fmt29 are 1920x1080. Initial frame 27
partial 1920x1080 depth/MV batch lacks HUDless/UI. No resource preparation
from that partial batch.

.81 selects one topology, sequential or batched, and independently learns
setter and batch owner on the same viewport. Batched preparation requires
complete live FG batch, same-frame valid constants and accepted native
active configuration. During forced Off, require a matching current-frame
scaling depth/MV pair and exact native five-tag clear batch before submitting
the existing immutable private depth/MV pair on the tagging thread with
the live token. No borrowing native resources, no synthetic constants,
no HUDless/UI/backbuffer substitution. Latest successful setter is a policy
gate, not a proven frame association. Initial unload before native active
is permitted; subsequent successful unload faults continuity for the process.
Sequential path remains, but post-.81 regression testing is outstanding.

### .81 Decima runtime validation

Both EXE/DLL built Dec 10 19:29:45, EXE SHA-256
e2c36200b5b487e8e16c9b100a25bfafcec7800eb7a6ffec9dde8519faf385cf,
DLL e63de0075ec6f140f9a1b95f75577f1b4dd1fb2f57a6c9b79ee75945b33dae1b.
Steam Watch, viewport 0, 2.11.1.0, Always, menu detection Off, retention On.

19:30:25–19:31:47: 16944 us (59.018 FPS), native 2X without multiplier
override, 2789 setters, 2791 GetState, 2040 SR setters/scaling batches,
1138 successful synthetic batches. Preparation frame 845, first clear
981, first synthetic 982. 222 displayed lines, exit 0.
19:43:01–19:45:02: 6338 us (157.778 FPS), forced 2X, 10234 setters,
10236 GetState, 7657 SR setters/scaling batches, 2558 successful synthetic
batches. Preparation frame 2722, first clear 3751, first synthetic 3752.
226 displayed lines, exit 0. Neither run reports preparation or API
failure. SR Quality output 1920x1080 corroborates startup size transition.
User confirms menus/cargo smooth, native gameplay recovery, returned main
menu loses FG. Successful unload near each exit; attribution to main
menu vs shutdown unproven. Minor transition hitch also observed in
Reflex-only control (19:49:05–19:50:33, FG probing disabled) and user's
subsequent native-FG-off test. No measured timing attribution, no reason
to loosen continuity guards on this evidence.

## .82 acquisition-time Synthetic FG Inputs GUI (protocol 26)

Promote only the frame-based sequential/batched continuity path to an
unchecked-by-default GUI checkbox. Selecting it checks and locks FG input
trace; unselecting it leaves trace checked and editable. Acquisition locks
both controls. Shared configuration explicitly authorizes the DLL; old
FRAME_TAG_CONTINUITY environment variable no longer activates this path.
D3D12 descriptor inspection is enabled automatically for synthetic inputs;
the descriptor-only variable remains available for trace-only diagnostics.
SR SetOptions observation now follows input trace independently of synthetic
intervention. Correct SR repeat label. No changes to recognition, private
resource lifetime or submission policy. Older legacy experiments retain
their separate explicit environment gates. Rebuild both binaries; Windows
UI layout, compile and runtime regression validation outstanding.

## .83 independent input interception and tracing (protocol 27)

Supersedes the .82 checkbox dependency: Synthetic FG Inputs and FG Input
Tracing are independently selected before acquisition. Synthetic-only wraps
slSetConstants, slSetTagForFrame and slSetFeatureLoaded in addition to ordinary
FG SetOptions; no legacy slSetTag, slGetNewFrameToken or SR SetOptions wrapper
is needed by this path. Trace-only continues to observe native inputs and SR;
both selected retain full trace and intervention. Neither selected leaves input
interception disabled. Historical legacy environment-gated experiments are
not promoted to this GUI and retain their existing explicit trace requirements.

Synthetic-only retains local tag metadata and live compatibility checks, but
skips diagnostic descriptor sampling and per-call input publication. Operational
records identify topology selection, private texture preparation, first accepted
synthetic submission in an interval, native configuration return, compatibility
rejection, suspension on recognized invalidation, fault or feature unload. They
are not presented-frame measurements or comprehensive per-frame eligibility
reports. Raw debug does not restore omitted input calls. New status semantics
require protocol 27 and matching binaries. No change to private texture creation,
submission patterns or setter forwarding. GUI uses three FG rows, title-case
captions and the existing minimum width. Windows compile/runtime validation pending.

## .85 runtime status and inventory (protocol 28)

Four status rows: Reflex, DLSS FG, Synthetic FG Inputs, Present. Synthetic
activity is based on operational state plus a recent successful synthetic
submission (500 ms freshness threshold), independent of trace and log capture.
The status heading opens a read-only inventory of distinct installed/returned
API wrappers. Counts represent session history, not a live unhook audit.
No change to synthetic resource recognition, allocation or forwarding policy.
Windows build and runtime validation pending.
