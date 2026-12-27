# FG Input Status — state contract (development)

Independent diagnostic, unchecked by default. Requires DLSS FG probing, not
Reflex, Trace FG Inputs or Synthetic FG. Remains selectable when Synthetic FG
is selected, but like the input tracing and Synthetic FG controls is locked
during Watch and active acquisition. Hooks cannot be retroactively installed
reliably in an already acquired target. All capture modes, including Bootstrap
Only, are independent of this option.

## Evidence and limits

The existing recognized tag IDs are depth (0), motion vectors (1), HUD-less
color (2), UI color/alpha (23), linear depth (49), high-resolution depth (48),
backbuffer (53), and version-dependent UI alpha. Seven additional observed
Ray Reconstruction inputs are albedo (7), specular albedo (8), normal /
roughness (14), color before transparency (40), specular hit distance (42),
screen-space subsurface scattering guide (58), and version-dependent
responsivity mask (68 in 2.12–2.14). The 15 rows are an observed inventory,
not a list of all Streamline buffer types. Common constants and frame-token acquisition
are tracked as separate API observations.

The public SDK header identifies UI alpha as 68 in
[2.11.1](https://github.com/NVIDIA-RTX/Streamline/blob/v2.11.1/include/sl_core_types.h)
and as 69 in
[2.12.0](https://github.com/NVIDIA-RTX/Streamline/blob/v2.12.0/include/sl_core_types.h)
through the verified 2.14.1 generation; 68 is the responsivity mask in the
newer SDK. See [Streamline issue 113](https://github.com/NVIDIA-RTX/Streamline/issues/113).
The discovery worker caches the diagnostic interpretation from the loaded
interposer's file version using its existing version read: 2.11.1 maps 68;
2.12–2.14 map 69; other or unverified versions leave UI alpha and responsivity mask unknown.
Early hooks remain conservative until classification. This is a runtime
version inference, not proof of the application's compile-time SDK. Trace
details retain raw numerical IDs; the trace and status masks use the
version-aware interpretation. The synthetic observer retains its historical
mask and exact raw pattern checks, and the actual submitted tags are unchanged.

NVIDIA's [DLSS-G integration guide](https://github.com/NVIDIA-RTX/Streamline/blob/main/docs/ProgrammingGuideDLSS_G.md)
distinguishes the final color acquired from the swap chain from the optional
backbuffer subrect tag. A null backbuffer resource tag is therefore not
evidence that final color is unavailable. The other no-native-pointer states
describe observed tag metadata, not GPU resource contents or whether another
path provides the input. The guide on main is a reference, not a claim that
every historical SDK version observes identical requirements. Native tag
lifetime is reported as declared; nothing here hooks Present or independently
proves a resource remains valid, its contents are correct, or FG consumed it.

- Track only scalar, accepted observations. Failed or unrecognized resource
  metadata, or contradictory duplicate tags, cannot establish positive
  evidence. An absent tag in a partial call is not an explicit clear.
- Game and effective columns are independent: a native submission replaces
  both; a successful synthetic submission replaces only effective evidence.
  Synthetic status comes from the actual original API invocation in either
  continuity path, never the global Synthetic FG label.
- Explicit frame tags are scoped per viewport and latest observed tag token.
  A newer tag token starts a fresh unknown set; a late older tag cannot
  overwrite it. Per-viewport constants have eight bounded token slots so
  constants submitted ahead of resource tags do not erase or falsely associate
  older tags. Only matching constants are shown for an explicit tagged frame;
  absent matches remain unknown. Without frame tags, show latest constants
  separately. Concurrent calls are observed at completion, not guessed at a GPU execution order.
  Legacy tags have no explicit token and are reported separately
  as latest per-resource submissions; do not combine them into a frame.
- Frame token acquisition is process-wide, not proof that any particular
  viewport used it. It is likewise not a GPU prediction of input latency.
- The stale threshold is 1000 ms since a positive or explicit-null observation.
  Stale is a separate flag; does not turn previous evidence into known absence.
  A viewport is marked FG-associated only after an accepted FG SetOptions.
  Other Streamline features can share input APIs, so unassociated viewports
  are still visible and cannot be presumed to generate frames.
- Monotonic 32-bit frame tokens are compared modulo wrap within half-range;
  late observations outside the bounded constants cache cannot be matched.
  Successful FG unload clears the observations. New acquisition starts with
  fresh shared memory; no dynamic-resolution resource recreation is attempted.

## Cost and boundaries

When the diagnostic is disabled, no status writer lock, timestamp, extra
resource scan, state update or IPC read is performed by the game path. If
neither tracing nor Synthetic FG is selected, no input hook is requested.
Status-only mode uses the existing bounded scalar tag scan; it does not
enable native descriptor sampling, SR SetOptions observation, per-call trace
events, presentation interception, synthetic resources or another worker.

When enabled, the collector's fixed eight viewport slots and eight constants
slots per viewport use only scalar state. One try-exclusive writer scope
publishes to shared memory with odd/even sequence and a missed-observation
flag. No writer waits, including on contention; a miss invalidates older
evidence before further publication. Capacity excess is explicitly reported,
not aliased to another viewport. No heap allocation, GPU query or disk I/O
is introduced by the collector. The Controller attempts bounded coherent
reads only on demand; a busy writer defers the report until another poll.

The status extension uses IPC 40 / Remote v13 (event record remains 504 bytes).
The existing subscription/report now contains 15 resource pairs per tag path.
At most 553 wire bytes per report, one current report per poll per subscriber,
no frame counter in the semantic delta key, no per-frame network logging.
Remote compiled-out and Synthetic FG compiled-out remain supported build
variants. No source-only branch claims performance or runtime validation.

## Maintainer validation

### December 21, 2026 — Windows DS2

The maintainer built the matching Windows Controller, DLL and Remote with
MSVC, tested the Python inspector over TCP, and supplied state and raw trace
captures for Death Stranding 2. The installed interposer, common and FG
plugin files reported 2.11.1.0 (da40c631, v2.11.1-rc0).

- Before acquisition the report waited without fabricated resource evidence;
  Watch locked the acquisition-time settings. Main-menu tags explicitly
  cleared depth, motion vectors, HUD-less color and UI color/alpha; constants
  were initially unknown. Freshness changed and recovered when submissions
  paused and resumed.
- With Synthetic FG and status enabled, native gameplay supplied frame
  tokens, constants, depth, motion vectors, HUD-less color and UI color/alpha.
  The map and paused game menu retained game tokens and constants, explicitly
  cleared the four resource pointers, and accepted synthetic depth and motion
  vector replacements only. Returning to gameplay restored native resources
  and the Ready label; a subsequent menu reactivated Synthetic FG. The
  maintainer confirmed that the map still generated frames after the
  version-aware UI-alpha diagnostic correction.
- With Synthetic FG and Input Tracing disabled, status enabled, and Bootstrap
  Only selected, gameplay again reported native inputs; the map reported
  explicit nulls without synthetic substitutions, and gameplay restored the
  native inputs. The maintainer confirmed that the map did not generate
  frames. Intermediate partial-frame reports showed only the inputs observed
  at that instant, rather than retaining unobserved HUD resources as native.
- No observation gaps or viewport overflow were reported in these captures.
  Linear depth, high-resolution depth and separate UI alpha remained unknown.
  A raw trace contained 3,900 five-tag FG submissions accounted for by
  IDs 0, 1, 2, 23 and 53, and 1,159 six-tag calls with scaling input/output
  and depth/motion IDs among the four detailed entries. The latter calls
  have two undescribed tags, so the trace is not proof that every submitted
  resource ID throughout the process was known. The version-specific UI-alpha
  mapping was not independently exercised by a confirmed UI-alpha tag.

These results validate the observed DS2 transitions, not every title, tag
generation or build variant. No comparative performance measurement has been
made for this feature. The legacy-tag path, explicit UI-alpha submissions,
status-off regression, post-exit reset, capacity and concurrency tests and
compile exclusions remain to be confirmed.

### Validation procedure

Rebuild matching Controller, DLL and Remote using the normal MSVC solution,
then use a loopback listener and:

```bat
python Remote\inspect_state.py --fg-input-status
```

For a non-loopback listener, add `--host` with the listening IPv4 address
and `--port` if it differs from 52191; approve the peer read-only in Remote
Management. Optional combined observation: add `--live-log`. The inspector is not a
configuration writer; choose FG Input Status in the Controller before
acquisition. Configuration snapshots and status reports are distinct JSON
records. Confirm:

1. Disabled status, both with and without Synthetic FG / tracing; no input
   wrappers merely because status code exists. Recheck Remote and Synthetic
   FG compile exclusions.
2. Native status only, including Bootstrap Only, with known native FG
   gameplay, menu transitions, resource clears and target exit.
3. Status plus Synthetic FG in DS2 (frame tags) and a legacy-tag reference
   title (e.g. Cyberpunk 2077). Confirm game and effective fields distinguish
   actual observed native clears and accepted synthetic depth/motion tags.
   Confirm unobserved HUD/UI remain unknown or explicitly no-pointer as
   observed, not fabricated from the module state.
4. Compare the status-off and status-on Controller/game performance if desired;
   this is an opt-in cost, not a measured zero-overhead guarantee.
5. Check native and Remote checkbox availability with FG enabled, with
   Synthetic FG selected and not selected; locked during acquisition; startup
   and post-exit state do not retain a previous target's observations.
6. Verify protocol decoder fixtures (Python `--self-test` and optional existing
   CTest suite), subscription authorization, unchanged-state suppression,
   and concurrent status/log clients. Compare ordinary feature behavior.

## Graphical diagnostic pages

The Controller uses a native tab strip and report list alongside the original
Status / API Requests EDIT. The Remote client uses a third FLTK tab and table.
Both display the same shared presentation model in
`Common/FgInputStatusPresentation.h`. The default compact view shows a
section for each viewport and observed tag path, common constants and all
15 recognized resource rows with Game and Effective columns, even when
Unknown. Both tables scroll vertically. Check
**Detailed FG Inputs** to additionally show process-wide frame token
acquisition, per-viewport FG SetOptions association, and both declared
resource-lifetime columns. The shared model retains the full report so
switching views is immediate and does not affect collection or transmission.
Each viewer owns its own unchecked-by-default preference, including
read-only Remote clients; it is distinct from **Detailed FG Log**.

Provided identifies game-supplied evidence, No pointer identifies an
explicit native-null observation, and Unknown is unobserved. A stale
suffix retains the original observation. Tag only refers to the backbuffer
subrect tag. Disabled, waiting, observation gap and viewport capacity are
visible status messages; an ordinary populated table needs no status
message. Legacy tags are latest accepted observations, not part of the
frame table. Resource lifetimes describe the declared period of validity,
not the actual GPU content or DLSS-G resource retention across Off/On.

The Controller only reads and formats the status for the local page while
that page is selected and the window is not minimized; the existing Remote
subscriber path is independent. The Remote client subscribes on first
opening the tab per connection, retains the most recent report while hidden,
and only formats changed observations when visible. A disconnected client
clears the current report, unlike the retained Log history. No tab changes
capture mode, the acquisition-time diagnostic selection, or input hooks.
No new timer, wire messages, injected code or capture events are introduced.

### Graphical validation checklist

The maintainer exercised the Controller and Windows Remote FG Inputs pages
in DS2 during development, including the compact/detailed presentation and
layout refinements. The checklist below remains useful for release and
future regression testing; it is not a claim that every case was tested.

- With FG Input Status unchecked, verify Disabled in both views, including
  when Synthetic FG is enabled. With it checked and no observations, verify
  Waiting. Switch capture modes, including Bootstrap Only.
- Compare the Controller, Remote and Python output in DS2 gameplay, map and
  pause menu; check native/synthetic/null, stale and backbuffer tag-only
  states. Run a legacy-tag title when available.
- Resize both windows, switch diagnostic tabs and Detailed FG Inputs,
  navigate by keyboard, and verify log history, zoom, wrap, Follow and
  Clear remain intact. Check the inventory remains accessible on both
  Controller pages. Verify compact and detailed views fit at minimum
  width and the preference remains local across tab and connection changes.
- Connect before and after acquisition, subscribe from read-only and
  read-write peers, switch away and return, disconnect/reconnect, and exit
  the target. Verify no previous target/connection state is presented as
  current. Log subscription and retention must remain independent.
- Rebuild the Controller with Remote support omitted; FG Inputs remains
  available locally. Also build the native Remote on Windows and Linux.

## Deferred engineering considerations

December 21, 2026 review of the graphical branch and the earlier collector:
the maintainer's priority remains gaming performance, with diagnostics opt-in
and game-thread work absent when not needed. These are investigation notes,
not new behavior or release requirements.

- **Frame coherence:** a coherent snapshot can describe a partially submitted
  explicit frame. A new tagged frame clears the preceding frame's tag
  evidence, and later submissions fill its rows. In DS2, the scaling and FG
  tag batches can therefore appear separately. A previous-frame view could
  reduce intermediate Unknown/native-only observations, but would need
  explicit handling of late submissions, constants, freshness and stopped
  frame progression. A newer token is not proof the previous frame was
  complete or consumed. Keep the current semantics for now; do not add
  Present interception just to improve a diagnostic display.
- **Writer contention:** the existing try-once writer drops conflicting
  observations and conservatively invalidates evidence. DS2 validation
  reported no observation gaps. If actual contention warrants improvement,
  investigate narrower invalidation or other nonblocking publication. Do not
  spin, wait, retry acquisition on the game thread, or sacrifice game
  latency for diagnostic completeness.
- **Streamline version lookup:** the existing discovery worker can repeat
  interposer version reads. Consider a memory-resident cache if profiling
  justifies it, with correct invalidation on module unload/replacement;
  preserve the existing conservative diagnostic classification and resolver
  ownership checks. No per-frame file or version lookup is desired.

### Planned demand-driven collection (separate branch)

Keep acquisition-time authorization separate from a live collection flag.
FG Input Status is disabled by default. In an idle Controller the checkbox is
editable; Watch locks it. During an acquired target, enable live checkbox
changes only where the existing authorized interception paths support the
diagnostic. Do not install additional hooks just to permit a live toggle.

Collection should be active only while the global FG Input Status setting is
enabled and the local Controller or at least one subscribed Remote is viewing
FG Inputs. Leaving the page or disconnecting withdraws that viewer's demand;
multiple viewers share one collector. When the last viewer leaves, suspend
diagnostic bookkeeping. Resume with fresh evidence, without treating old
observations or unavailable SetOptions history as current. A read-only Remote
may request authorized observations but cannot change the global setting.

Reuse the existing polling and interception paths; no new timer, worker,
waiting or extra diagnostic scans, timestamps, writer locks or publication on
the disabled path. Existing authorized wrappers may remain installed even
while collection is dormant. Detailed FG Inputs stays a viewer-local
presentation preference. Keep capture mode, log history, Trace FG Inputs and
Synthetic FG behavior independent.

See [Remote development notes](../Remote/Development.md) for transport
considerations. Measure comparable native builds before claiming a
performance result; stub-host comparisons are not Windows gameplay evidence.
