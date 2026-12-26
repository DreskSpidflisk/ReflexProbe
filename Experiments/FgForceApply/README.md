# FG Force Apply — branch validation

The branch tests manual replay of a game's accepted modern Streamline
`slDLSSGSetOptions` request with the live FG policy. It does not add native FG
support to games that never submit the setter. It is an experimental local
Controller action; no Remote v7 change. The shared-memory protocol is 35
(rebuild the EXE and DLL together; product version is unchanged).

## Portable policy check

From the repository root with g++:

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Werror Experiments/FgForceApply/PolicyTest.cpp -o /tmp/fg-policy-test
/tmp/fg-policy-test
```

Compares the shared policy calculation against the pre-branch behavior across
versions, modes, flags, multipliers and verified-history cases. Checks viewport
isolation, zero-frame history, bootstrap retention, table exhaustion and
refreshing an existing entry. This does not build or test the Windows DLL.

## First Windows test

1. Rebuild both Controller and injected DLL in the usual x64 MSVC solution.
   Confirm source tag `2026-12-26.108-fg-force-apply` and protocol 35.
2. Use The Witcher 3 with native DLSS FG enabled; start with FG overrides
   disabled and Synthetic FG Inputs unchecked. Do not require GetState, input
   tracing or Presentation Probing. Confirm a successful native SetOptions.
3. Hold the scene steady with the game focused. If using Remote, change the
   multiplier there and observe the Controller without changing focus first.
   A repeatedly called native setter should apply the override itself. For a
   change-only setter, the local Force Apply button should enable after the
   pending/quiet interval. A quiet State Changes log alone is insufficient to
   prove setter frequency; use a short Raw Debug capture if needed.
4. Press the local button and inspect the explicit FG Force Apply log entry:
   original viewport, request, new forwarded options and API result.
   Return focus to the game and verify actual generated/rendered FPS; focus
   changes may cause the game to submit settings or disengage FG. No claim of
   successful generation follows from result=0 alone.
5. Change the override again and repeat, then disable it and verify that the
   original game's value can be restored. Check that an accepted manual call
   grays the button, rejected calls leave a pending change, game setters have
   independent ordinals, and the button resets when the target exits.
6. Repeat in Bootstrap Only: the manual line should still be present with
   detailed fields while native runtime history remains suppressed. In a
   continuous-setter title (e.g. DS2), ordinary setting edits should work
   without the button flashing. Also verify that Reflex Force Apply remains
   unchanged and that both header buttons have the same spacing.
7. Later, test Off override and Synthetic FG interactions independently. A
   manual Off-to-On call does not establish native history or drive Synthetic
   notifications. Only the next genuine game call can do this.

Setters are explicitly not thread safe. The completed-call ordinal check
cannot detect every in-flight setter or guarantee behavior during Present,
plugin reload or shutdown. The branch deliberately adds no game-thread
serialization, automatic retry or crash recovery. A hung call remains
in-flight and its button stays disabled rather than accumulating threads.
