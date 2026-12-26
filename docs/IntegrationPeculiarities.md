# Integration Peculiarities

Cross-title observations that remain unexplained at the intercepted API
boundary. This is an index of empirical anomalies, not a list of confirmed
game or NVIDIA bugs. Keep detailed test histories in [TestFindings.md](TestFindings.md)
and experimental implementation history in [ExperimentalFgInputs.md](ExperimentalFgInputs.md).
Do not normalize application values, invent fallback calls, or infer internal
runtime behavior merely to reconcile these observations.

## FG configuration and state queries use different viewports

**Status:** Observed in multiple UE5 integrations; significance unresolved.

| Title | SetOptions viewport | GetState viewport | Additional evidence |
| --- | ---: | ---: | --- |
| Blood of the Dawnwalker | 1 | 0 | October 23: FG working; GetState VSyncAvailable Yes to No; forced DXGI SyncInterval 1 restored ~225 FPS at 240 Hz. |
| Satisfactory | 1 | 0 | October 23: same capability transition and successful pacing override during active FG. |
| The Talos Principle 2 | 1 | 0 | October 23: GetState VSyncAvailable Yes; native and overridden SyncInterval 1 worked during FG. |
| Deadzone: Rogue | 1 | 0 | December 10: .59 captured successful native resource tags and constants on viewport 1; native FG works but stops in certain menus despite accepted ordinary Off-to-On overrides. December 11: restored Synthetic FG validated on .98. |

**All four titles are Unreal Engine 5 integrations.** Satisfactory is
a somewhat different case: it originated on UE4 and migrated to UE5.1
with Update 8, rather than being a UE5-native project. Later releases
incorporated DLSS/FG and engine/plugin changes; Lumen is optional and
Nanite is used selectively rather than absent. See the
[Update 8 release notes](https://steamdb.info/patchnotes/11458947/)
and [engine history](https://satisfactory.wiki.gg/wiki/Unreal_Engine).
The common engine family is a useful lead for investigating the shared
Streamline integration, not proof that UE5 itself causes the mismatch.

Dawnwalker and Satisfactory used local interposer 2.7.30.0 and NGX FG
2.14.16.0 in the cited October tests. Talos 2 used local 2.11.1.0.
Deadzone used interposer 2.9.0.0 and NGX FG 2.14.16.0. Cyberpunk
provides a contrasting observed viewport-0 configuration/tagging path.

**Open question:** What does a query on viewport 0 report relative to
the configured viewport 1? The successful operation of FG does not
prove that the identifiers are interchangeable, nor that the application
or runtime is incorrect. The capability report may describe a different
scope; the implementation and exact semantics have not been established.

**December 10 source follow-up:** A publicly accessible copy of NVIDIA's
UE5 plugin (UE 5.7 package; exact match to the games' revisions not
verified) explicitly queries GetState on viewport 0 but configures
SetOptions using the view ID. See [StreamlineDLSSG.cpp](https://github.com/XPOL555/unreal-engine-5.7-dlss4/blob/fa7cfe9b384635178f4a3c6c3d0f366f1b9bdc6c/Plugins/StreamlineCore/Source/StreamlineCore/Private/StreamlineDLSSG.cpp#L577)
and [view ID selection](https://github.com/XPOL555/unreal-engine-5.7-dlss4/blob/fa7cfe9b384635178f4a3c6c3d0f366f1b9bdc6c/Plugins/StreamlineCore/Source/StreamlineCore/Private/StreamlineViewExtension.cpp#L755).
This supplies a concrete source-level explanation for the pattern
in the inspected plugin, without proving identical code in each game
or that every viewport-0 runtime statistic has global semantics.

**Probe policy:** Preserve caller viewport IDs. Keep configuration
history keyed by viewport. Do not reinterpret GetState as a direct
measurement of a different viewport solely because the values look
plausible. The historical viewport mismatch remains an open semantic question; the
restored Synthetic FG feature's successful Deadzone validation does not
establish that viewport 0 and viewport 1 are interchangeable. See the
[December 11 results](TestFindings.md#synthetic-fg-inputs-validation-december-11-2026).

Sources: [October 23 DXGI findings](TestFindings.md#live-dxgi-vsync-and-presentation-experiments-october-2223-2026),
individual Dawnwalker, Satisfactory and Talos 2 sections in TestFindings,
[experimental Deadzone capture history](ExperimentalFgInputs.md).

## Indiana Jones submits active FG with zero generated frames

**Status:** Historical October 12, 2026 observation recovered from prior
test discussion; original raw capture not currently reverified.

The game itself was reported submitting `mode=On` with
`numFramesToGenerate=0` (displayed as **1X**, not a literal 0X output
multiplier). The setter returned **25**, then a following native setter
with a nonzero generation count returned success.

Recovered examples from the earlier analysis:

| Log time | Rejected request | Subsequent accepted request |
| --- | --- | --- |
| 03:42:18, 03:42:47, 03:49:34 | On, 0 generated, result 25 | On, 1 generated (2X), result 0 |
| 04:33:23, 04:34:16, 04:35:43 | On, 0 generated, result 25 | On, 2 generated (3X), result 0 |

The game continued operating. Do not infer that every rejected call
preserved the preceding FG output, or that the engine deliberately
ignored the result; its error-handling implementation was not inspected.
The historical discussion did not establish the reason for the zero
request. Recover and verify the original log if precise attribution or
timing becomes important.

In the [Streamline 2.14.1 result enum](https://github.com/NVIDIA-RTX/Streamline/blob/v2.14.1/include/sl_result.h),
25 is `eErrorInvalidParameter`. The
[DLSS-G options definition](https://github.com/NVIDIA-RTX/Streamline/blob/v2.14.1/include/sl_dlss_g.h)
defines the count as additional frames (1 = 2X, 2 = 3X).
Zero is distinct from an explicit Off request.

A related but separately verified result is already recorded in
[TestFindings.md](TestFindings.md#fixed-mfg-multiplier-limits-dawnwalker-and-indiana-jones-october-11-2026):
Indiana Jones retained 4X after rejected 5X/6X overrides (result 38),
whereas Dawnwalker visibly disengaged FG after an unsupported 6X
override. Do not conflate those probe-forced invalid-state errors with
the game-originated zero-count invalid-parameter calls.

**Probe policy:** Preserve the original count and actual result, and do
not silently repair the game's zero-count submission or retry a failed
call. Only an independently enabled, explicit user override should
change the forwarded value.


## Reflex Sleep suppression can slow a game to 30 FPS, or leave its cap intact

**Status:** Reproduced by the maintainer on December 26, 2026, .111 / IPC 37;
mechanism unresolved.

God of War (native D3D11 NVAPI) and Cyberpunk 2077 (D3D12, Streamline
2.14.16.0) progressively approached 30 FPS when the intercepted Sleep
call was suppressed while Reflex was On + Boost and FG was absent.
Restoring forwarding recovered the configured Reflex limit.
In Cyberpunk, native FG On with FG probing disabled instead continued
honoring changes to the Reflex cap despite confirmed suppression;
a separate 3X override/Synthetic FG run counted 505 suppressed calls
with zero forwarded in one interval.

The comparison implicates an FG-dependent pacing path, not necessarily
the FG DLL itself. The exact downstream mechanism, the reason for the
30 FPS behavior, and the role of SR/RR are not established. The similar
earlier SL1 Requiem collapse under a Force Boost override was a
different experiment, and the earlier working Reflex-Off caps with
zero observed Sleeps are not contradicted by this result.

**Probe policy:** Count and Suppress remain independent opt-in policies.
Suppression returns success without calling the original wrapped Sleep;
it neither replaces the limiter nor guarantees an uncapped frame rate.
Record requested/forwarded setter values, Sleep forwarding counts and
independent FPS observations separately. See [full test results and
remaining controls](TestFindings.md#reflex-sleep-suppression-with-and-without-fg-december-26-2026).
