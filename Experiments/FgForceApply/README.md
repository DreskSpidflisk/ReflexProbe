# FG Force Apply — experimental validation

This experiment tests manual replay of a game's accepted modern Streamline
`slDLSSGSetOptions` request with the live FG policy. It does not add native FG
support to games that never submit the setter. The experimental action is
available locally and to approved read-write Remote peers. Remote protocol 13
includes FG readiness and fixed action field 33; shared-memory IPC is
40. Included in v1.4.0; rebuild the EXE, DLL and Remote together.

## Portable policy check

From the repository root with g++:

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Werror Experiments/FgForceApply/PolicyTest.cpp -o /tmp/fg-policy-test
/tmp/fg-policy-test
```

Compares the shared policy calculation against the pre-branch behavior across
versions, modes, flags, multipliers and verified-history cases. Checks viewport
isolation, zero-frame history, bootstrap retention, table exhaustion and
refreshing an existing entry. Also checks Force Off over every combination, preserving native frame count and independent flags. This does not build or test the Windows DLL.

## December 26 Windows checkpoint

The merged .111 binaries were built and exercised by the maintainer.
The Witcher 3 Remastered showed continuous native FG and Reflex setters:
849 repeated FG calls, 19,413 repeated Reflex calls, and near-identical
cumulative setter ordinals. The ordinary live 5X-to-4X FG override
succeeded (overlay: 43 rendered / 172 FG-inclusive FPS). This is not
evidence of a manually injected FG setter; the title did not need the
button in that scene. God of War native Reflex Force Apply still worked
on the combined branch. See [Test Findings](../../docs/TestFindings.md#fg-force-apply-branch-validation-december-26-2026).

Also exercised on .111: independent Reflex Sleep suppression, including
a reversible ~30 FPS collapse without FG and continued Reflex limit
enforcement with native FG enabled in Cyberpunk. See
[Sleep suppression findings](../../docs/TestFindings.md#reflex-sleep-suppression-with-and-without-fg-december-26-2026).
Neither result is proof of game-side FG Force Apply execution.

Retain the experiment and seek a genuine change-only FG setter. A
controlled native FG test application (GSyncProbe if it has suitable
FG integration, or a separate minimal harness) could submit SetOptions
every frame vs. only on initialization/settings changes, with identical
frame tags, constants and presentation in both modes. Verify native
generation without ReflexProbe first. Only then test manual changes,
preferably from Remote while the game retains focus.

## Controller resize retest (.112)

The maintainer reported ghosted Remote Management / Listening text and
button fragments in the status toolbar while resizing .111. The layout
now suppresses repaint and copying of old client pixels during individual
moves, then explicitly repaints the completed arrangement. Geometry,
control creation order and both protocols are unchanged. Verify the
header and Clear / Word Wrap / Follow toolbar by dragging width and height
independently, shrinking and expanding repeatedly, maximizing/restoring,
and switching both diagnostic tabs. Repeat with Remote listening on/off
and with the wrapped Reflex policy row. The maintainer subsequently reported that the resize artifacts no longer reproduced.

## Remaining Windows test

1. Rebuild both Controller and injected DLL in the usual x64 MSVC solution.
   For v1.4.0, confirm source tag `2026-12-27.118-fg-input-section-bold`
   and IPC 40. Build the matching Remote client (wire protocol 13).
2. Use a title or harness with native DLSS FG enabled (Witcher 3 remains a
   continuous-setter control); start with FG overrides
   disabled and Synthetic FG Inputs unchecked. Do not require GetState, input
   tracing or Presentation Probing. Confirm a successful native SetOptions.
3. Hold the scene steady with the game focused. If using Remote, change the
   multiplier there and observe the Controller without changing focus first.
   A repeatedly called native setter should apply the override itself. For a
   change-only setter, the local Force Apply button should enable after the
   pending/quiet interval. A quiet State Changes log alone is insufficient to
   prove setter frequency; use a short Raw Debug capture if needed.
4. Prefer pressing FG Force Apply from an approved read-write Remote on
   another machine, keeping the game focused. Inspect the explicit FG Force
   Apply log entry (original viewport, request, new forwarded options and
   API result) and actual generated/rendered FPS. Repeat with the local
   button; focus changes may cause the game to submit settings or disengage
   FG. No claim of successful generation follows from result=0 alone.
5. Change the override again and repeat, then disable it and verify that the
   original game's value can be restored. Check that an accepted manual call
   grays the button, rejected calls leave a pending change, game setters have
   independent ordinals, and the button resets when the target exits.
6. Repeat in Bootstrap Only: the manual line should still be present with
   detailed fields while native runtime history remains suppressed. In a
   continuous-setter title (e.g. DS2), ordinary setting edits should work
   without the button flashing. Also verify that Reflex Force Apply remains
   unchanged and that both header buttons have the same spacing.
7. Confirm Remote mirrors local button readiness, read-only peers cannot
   invoke either button, and promoting/demoting access updates both. Check
   that both headers fit at minimum width and retain identical button sizing.
8. Use Override FG Mode / Off with Synthetic unchecked, then return to an On choice or uncheck the override. A
   manual Off-to-On call does not establish native history or drive Synthetic
   notifications. Only the next genuine game call can do this.

Setters are explicitly not thread safe. The completed-call ordinal check
cannot detect every in-flight setter or guarantee behavior during Present,
plugin reload or shutdown. The branch deliberately adds no game-thread
serialization, automatic retry or crash recovery. A hung call remains
in-flight and its button stays disabled rather than accumulating threads.
