# Synthetic FG — what it does and why it works

**Status:** explanatory reference, December 13, 2026. Describes the
D3D12 Synthetic FG feature as validated on Cyberpunk 2077, The Witcher 3
Enhanced, Deadzone: Rogue and Death Stranding 2. For the isolation
contract and validation records see
[SyntheticFgIsolation.md](SyntheticFgIsolation.md); for the full
experimental history see [ExperimentalFgInputs.md](ExperimentalFgInputs.md).

This document explains the mechanism at the level of Streamline,
DLSS Frame Generation (DLSS-G) and D3D12. It does not describe the
controller, capture protocol or interception plumbing.

## The premise

A game ships DLSS Frame Generation. Its Streamline plugins are loaded,
the player has enabled FG, and FG works during ordinary gameplay. Then
the game turns FG off by itself: in a pause menu, the map, the
inventory, a loading screen, a return to the main menu, sometimes on
alt-tab.

ReflexProbe's ordinary Override FG Mode (either On choice) can forward the game's Off
request as On. Streamline accepts it: `slDLSSGSetOptions` returns
`eOk`, and `slDLSSGGetState` reports a healthy status. Yet no frames
are generated. GetState reports one presented frame per rendered frame,
not two (or three, or four).

The configuration switch is only part of frame generation. DLSS-G also
needs per-frame inputs from the engine. When a game turns FG off, it
usually also stops supplying those inputs, or explicitly clears them.
An FG configuration of On does not, by itself, satisfy the runtime's
requirements for frame generation. The rendered images may still be
available, but the engine-provided inputs that DLSS-G requires are
missing.

Synthetic FG supplies the missing inputs: neutral, immutable stand-ins
for depth and motion vectors. It submits them only on frames where the
game provides no depth and motion vectors for FG, so that DLSS-G can
keep generating through intervals in which the game turned it off.

## What DLSS-G needs for each frame

DLSS-G interpolates between the previous and the current rendered frame
at presentation time. Streamline's swap-chain integration supplies the
presented image; the engine supplies everything else.

| Input | Streamline buffer ID | Supplied by | Required |
| --- | ---: | --- | --- |
| Backbuffer (final color) | 53 | Streamline swap-chain proxy, automatically | Yes |
| Depth | 0 | Engine tag | Yes |
| Motion vectors | 1 | Engine tag | Yes |
| HUDless color | 2 | Engine tag | No: improves UI handling |
| UI color and alpha | 23 | Engine tag | No: improves UI handling |
| UI alpha | 69 | Engine tag | No |
| Per-frame constants | — | `slSetConstants` for that frame's token | Yes |
| Reflex low latency active | — | Engine Reflex mode and markers | Yes, at runtime |

The constants are the camera description for the frame: view/projection
matrices, `clipToPrevClip` / `prevClipToClip`, jitter offset, motion
vector scale, whether depth is inverted, whether motion vectors are 3D
or jittered, the invalid-motion value, and a reset flag. They are bound
to a frame token, so DLSS-G can match them with the presented frame.

Streamline's documentation lists the backbuffer, depth and motion
vectors as required, and HUDless and UI as optional quality inputs.
It documents removing a tag by submitting a `ResourceTag` with a null
resource.

## What a game actually does when it turns FG off

"FG off" is not one thing. The four reference integrations each
behave differently, and those differences determine what has to be
supplied:

| | Cyberpunk 2077 | Deadzone: Rogue (UE5) | The Witcher 3 Enhanced | Death Stranding 2 (Decima) |
| --- | --- | --- | --- | --- |
| Tagging API | Legacy `slSetTag`, one tag per call | Legacy `slSetTag`, depth/MV batch | `slSetTagForFrame`, sequential per frame | `slSetTagForFrame`, batched on a separate thread |
| Observed depth format and dimensions | `R32_TYPELESS` (39), 1280x720 | `R32G8X24_TYPELESS` (19), 1536x864 | `R32G8X24_TYPELESS` (19), 1280x720 | `R32G8X24_TYPELESS` (19), 1280x720 |
| Observed MV format | `R16G16B16A16_FLOAT` (10) | `R16G16_FLOAT` (34) | `R16G16_FLOAT` (34) | `R16G16_FLOAT` (34) |
| Depth/MV at Off | Tagging stops | Constants and tag batch stop | Explicitly cleared with null tags | FG batch cleared with null tags |
| Constants at Off | Continue | Stop | Continue | Continue |
| Other | Viewport 0 | Configured on viewport 1, queried on 0; zero-header resource descriptors; requests Reflex Off with FG Off | Real depth/MV still tagged for the upscaler between the clears | A separate six-tag scaling batch keeps real depth/MV |

Dimensions are the render (pre-upscale) resolution observed in the
tested settings, not properties of the integrations.

The Witcher 3 example makes the point. With FG off and RR disabled,
the game can still send fourteen tags every frame: null depth, MV, HUDless and UI alpha;
then the real depth and motion vectors with the upscaler's input and
output color; then the same four nulls again. The real inputs exist,
but they are deliberately withdrawn from frame generation. Deeper
menus drop the middle section entirely and send eight nulls.

With Ray Reconstruction enabled (SL 2.14.1 in the December 27 capture),
native FG-On uses 20 tags instead of eight; FG-Off while rendering uses
26 instead of fourteen. Clear-only still uses the same eight nulls.
The .116 recognizer selects the exact observed sequence per setter rather
than caching an RR mode. Only the second depth/MV pair is checked for
private texture preparation; additional RR tags pass through unchanged.
In-game validation confirmed continuity in Witcher 3 with RR on and
toggled off, and preserved Cyberpunk's legacy-tag continuity with RR on
and off. No additional synthetic textures are required for these cases;
the existing resolution limits remain.

## The core idea

Keep the FG configuration On. For each frame where the game leaves no
depth and motion vectors standing for FG, submit a stand-in pair:

- **Depth:** a texture of the game's own depth format and size, filled
  with a constant 0.5.
- **Motion vectors:** a texture of the game's own MV format and size,
  filled with zero.
- **HUDless:** tagged null, as documented, rather than a stale or black
  image.

The following remain the game's own throughout:
- the presented backbuffer and the swap chain;
- the Reflex markers and pacing;
- the constants and frame tokens, wherever the game still sends them.

Where the game stops sending constants, or requests Reflex Off, further
intervention is needed. It is described in
[Constants and frame identity](#constants-and-frame-identity) and
[Reflex](#reflex).

When the game supplies real inputs for FG, they pass through untouched
and always win. A stand-in never overrides native depth or motion
vectors that the game leaves standing for FG. It does override the
game's own null clears: in sequential and batched integrations, the
stand-in is submitted after the game has withdrawn its inputs for that
frame, and it supersedes that withdrawal.

## The stand-in textures

### Learned from the game

The stand-ins' format, size and device are learned from the game, not
assumed. The neutral values they hold are deliberate design choices,
explained below. The first frame on which the game itself runs FG with
a validated depth/MV pair defines them. The game's resources are
inspected through their D3D12 interface and must have:

- a 2D texture dimension, one mip level, one array slice and one sample;
- a single-node device;
- a supported format (below) and a sane size (at most 8192 on a side);
- a tag extent that lies inside the texture.

The stand-ins copy the format, the dimensions and the device. No
pointer to a game resource is kept beyond the call in which it was
seen.

### Formats

| Game depth format | How the stand-in is filled | Stored value |
| --- | --- | --- |
| `R32G8X24_TYPELESS` (19) with `ALLOW_DEPTH_STENCIL` | Cleared through a `D32_FLOAT_S8X24_UINT` view | Depth 0.5, stencil 0 |
| `R32_TYPELESS` with `ALLOW_DEPTH_STENCIL`, or `D32_FLOAT` | Cleared through a `D32_FLOAT` view | 0.5 |
| `R16_TYPELESS` with `ALLOW_DEPTH_STENCIL`, or `D16_UNORM` | Cleared through a `D16_UNORM` view | 0.5, quantized by the hardware |
| `R32_FLOAT` | Uploaded | `0x3F000000` (0.5) |
| `R16_FLOAT` | Uploaded | `0x3800` (0.5) |
| `R16_UNORM` | Uploaded | `0x8000` (32768/65535, about 0.500008) |

| Game MV format | How the stand-in is filled | Stored value |
| --- | --- | --- |
| `R16G16_FLOAT` (34) | Uploaded | All channels zero |
| `R32G32_FLOAT` | Uploaded | All channels zero |
| `R16G16B16A16_FLOAT` (10) | Uploaded | All channels zero, including the two extra channels |

The typeless depth formats are supported only when the game's own
texture was created with `ALLOW_DEPTH_STENCIL`. That flag identifies a
hardware depth target, which determines the typed view through which
the value is cleared. A typeless depth texture without the flag has no
defined interpretation here and is not supported. In every supported
case the stand-in is an independent committed resource that keeps the
game's format.

### Creation, once

1. Create a committed texture in the default heap. Depth-capable
   textures start in `DEPTH_WRITE` with an optimized clear value of 0.5;
   upload targets start in `COPY_DEST`.
2. Fill it:
   - **Depth-capable:** one `ClearDepthStencilView` on a private DSV
     heap (depth and stencil for the packed format).
   - **Everything else:** an upload buffer sized with
     `GetCopyableFootprints`, written row by row at the reported row
     pitch, then `CopyTextureRegion`. The upload is capped at 256 MiB.
3. Transition to `COPY_SOURCE`.
4. Execute on a **private direct queue** with its own allocator and
   command list, signal a fence, and wait for it once on the CPU, with
   a 2-second bound.
5. If GPU completion cannot be established, deliberately leak that one
   bounded set of objects until process exit, rather than release
   objects that may still be in flight.

No game command list, queue or resource is used to create or fill the
stand-ins; game resources are only inspected. This one-time
initialization can briefly stall the calling thread. It does not recur
per frame; only the submission of the stand-ins does.

### Immutable afterwards

After creation the stand-ins are never written, recreated or
transitioned again. Each submission describes them as follows:

- **State:** `COPY_SOURCE`, which is true at all times;
- **Lifecycle:** `eValidUntilPresent`. Streamline need not copy them,
  because they cannot change before presentation;
- **Command list:** none, which that lifecycle permits;
- **Extent:** the learned native extent.

Because the contents never change, submission involves no GPU work by
ReflexProbe, and no synchronization or hazard between ReflexProbe and
Streamline's reads. That is the main reason for constant stand-ins over
anything computed.

### Why 0.5 and zero

**Depth 0.5** avoids both ends of the normalized depth range. 0.0 and
1.0 carry meaning, which reverses with inverted depth:
- with standard Z, 0.0 is the near plane and 1.0 the far plane, sky
  or "nothing";
- with reversed Z it is the opposite.

0.5 is the same normalized value in both conventions, away from both
endpoints. The geometric depth it reconstructs to depends on the
projection and the convention, and is not the same surface in general.
It is not meant to be geometrically correct: it is a flat, valid value
that carries none of the endpoints' special meanings.

**Zero motion** provides a uniform motion-vector field without
attempting to reconstruct the engine's actual motion. It is
intentionally nonrepresentative of scene motion. Any fabricated,
spatially varying field would be wrong in ways that are harder to
predict. Zero is still a value, not an absence. Where synthetic
constants are needed (below), the invalid-motion value is moved from 0
to `FLT_MIN` if necessary, so that the zero vectors are not marked as
invalid motion.

**Null HUDless** uses the documented removal path. A HUDless image that
does not match the presented frame would be worse than none.

## Constants and frame identity

DLSS-G binds the inputs of a frame to that frame's constants through
the frame token. How this is satisfied depends on the game.

**Games that keep sending constants** (The Witcher 3, Death Stranding
2, Cyberpunk 2077 in the tested captures): no constants or tokens are
synthesized. The stand-ins are submitted for the game's current frame,
after the game's own clears for that frame:
- **Witcher 3:** after its final null UI-alpha tag.
- **Death Stranding 2:** on its tagging thread, with its live token.

**Games that stop sending constants** (Deadzone): the stand-ins need a
token and constants of their own.
- **Token.** Request the token for the frame index the render-side
  thread is actually on. Observation showed that the last token in
  global order, the FG setter count and any fixed offset are all
  unreliable frame identities: tokens move backward and forward among
  nearby indices across threads.
- **Thread.** Use the same thread's explicit index first. A guarded
  fallback uses a second token-producing thread's next index, but only
  after it has been observed to agree repeatedly during native frames.
- **Constants.** Submit the last native constants of that game,
  adjusted:
  - `clipToPrevClip` and `prevClipToClip` set to identity (no camera
    motion);
  - jitter offset zero;
  - motion vectors declared 2D and unjittered;
  - invalid-motion value nonzero;
  - `reset` set whenever the frame is not consecutive with the previous
    stand-in frame.

The camera matrices otherwise stay the game's own. With no usable token
for a frame, the frame is skipped, never invented.

## Reflex

DLSS-G depends on Reflex low latency at runtime. Deadzone requests
Reflex Off together with FG Off; with the inputs supplied but Reflex
off, GetState reported bit 1, `eFailReflexNotDetectedAtRuntime`.
Keep Reflex On forwards the game's own last successful On or On+Boost
request when it later asks for Off. It never enables Reflex the game
never enabled.

## Compatibility and isolation constraints

These are the boundaries within which the implementation permits
itself to intervene.

- **Native first.** No stand-in is submitted until the game itself has
  run FG with a validated depth/MV pair. That fixes the owner viewport,
  the tagging topology and the formats. Consequence: a main menu that
  starts with FG off, before any native activation, is not covered.
- **Per frame, not per interval.** A stand-in is submitted only on a
  frame with no native depth/MV, or with a recognized clear pattern,
  while the forwarded FG mode is On.
- **Each native interval revalidates.** Every return to native FG must
  show matching device, format and size again.
- **Mismatch means inactive.** A resolution or device change makes the
  stand-ins incompatible. They are refused, not reallocated. Dynamic
  resolution is out of scope.
- **One strike.** Any failed synthetic call, or DLSS-G unloading after
  a submission, disables the path for the process. No per-frame retries.
- **D3D12 only.** Tagged resources are confirmed to be D3D12 resources
  before they are inspected; Vulkan and other backends are out of scope.
- **No game ownership.** No game resource, command list or token pointer
  is retained.

## How we got here

The path to this design was empirical, title by title.

1. **Positive controls (Cyberpunk).** During ordinary native FG, the
   game's motion vectors were replaced with zero, then its depth with
   flat 0.5, then its HUDless with a null tag. FG kept running at the
   expected cadence with no visible change in startup playback. This
   established that DLSS-G accepted neutral inputs and continued
   generating with them.
2. **First continuity (Cyberpunk).** After the game requested Off and
   its tags stopped, the stand-ins were submitted. Application frame
   cadence stayed halved at 2X while submissions continued. When an
   experimental submission cap ran out, cadence returned to the full
   rate with FG still configured On. Continuity depended on the inputs,
   not on the configuration alone.
3. **Never touch native frames.** Leaving the positive-control
   replacements active in gameplay produced stair-step temporal and
   shading artifacts. From then on native inputs are always preserved,
   and stand-ins only fill gaps. Readiness is re-armed on every native
   interval.
4. **Deadzone.**
   - First a native alternative: the UE Streamline plugin's
     force-tagging switch (`-slforcetagging`,
     `r.Streamline.ForceTagging`), which keeps engine tagging alive
     independently of FG. It had no effect, and the strings were absent
     from the shipped executable.
   - Then frame-token association by thread, synthetic constants and
     Reflex retention. Reflex retention cleared the
     `eFailReflexNotDetectedAtRuntime` status.
   - Then a second-thread token fallback for long intervals without a
     render-side token.
   - Artificial submission caps were removed once behavior was
     understood.
5. **The Witcher 3.** Frame-based tagging with explicit clears.
   Stand-ins were appended after the fourteen-tag clear pattern, then
   also after the eight-null pattern used in the map and the returned
   main menu. With stand-ins learned at 1280x720, changing upscaler
   quality to a 1114x626 input made them incompatible, and they were
   correctly refused. A later run whose native baseline was 1114x626
   worked at that size: what matters is that the size stays constant
   after it is learned. That is why dynamic resolution is listed as out
   of scope.
6. **Death Stranding 2.** A batched topology: the setter and the
   tagging thread differ, the FG batch is cleared as a whole, and a
   separate scaling batch on the same frame keeps real depth and MV.
7. **Consolidation.** The experiments were quarantined, then restored
   as one isolated module. Executable names, fixed viewports and
   attempt budgets were replaced by recognition learned at runtime:
   four topologies (sequential, batched, legacy tags only, legacy token
   and constants), one per owner.

Explored and deliberately not adopted:

- **Borrowing the game's real depth/MV** that are still tagged for the
  upscaler (Witcher 3, Death Stranding 2). Their lifetime, resource
  state and reuse are under the game's control. Handing them to frame
  generation outside the game's own submission is a hazard that the
  immutable stand-ins do not have. Real motion would likely look
  better; the design chose not to depend on resources it does not own.
- **Engine force-tagging** as a general solution: it is plugin- and
  revision-specific.
- **Starting FG with no native activation:** there is nothing
  validated to learn formats, sizes or a device from.
- **Executable or viewport gates** and **time- or count-based
  budgets:** replaced by observed patterns.

## What the generated frames are

**What this investigation established.** During synthetic intervals,
DLSS-G continues to receive the rendered images and camera constants
(the game's own, or its last ones held still), but no longer receives
representative engine depth or motion vectors. The resulting
interpolation is performed with substantially less scene information
than native FG. With those inputs, DLSS-G continued to generate frames
in every validated title.

**What NVIDIA describes.** NVIDIA describes DLSS Frame Generation as
combining the rendered frames, game engine data such as motion vectors
and depth, and an optical flow field estimated from sequential frames.
For DLSS 3, it states that "for each pixel, the DLSS Frame Generation
AI network decides how to use information from the game motion
vectors, the optical flow field, and the sequential game frames"
([Introducing NVIDIA DLSS 3](https://www.nvidia.com/en-us/geforce/news/dlss3-ai-powered-neural-graphics-innovations/)).
For DLSS 4 Multi Frame Generation, it describes the optical flow as
computed by an AI model, alongside a model that uses game data such as
motion vectors and depth
([NVIDIA DLSS 4 Introduces Multi Frame Generation](https://www.nvidia.com/en-us/geforce/news/dlss4-multi-frame-generation-ai-innovations/)).

**What is not established.** This investigation does not establish
how DLSS-G internally interprets the neutral depth and zero motion, or
how it weighs them against its other information. The synthetic
intervals should not be read as image-only interpolation; nor should
they be read as interpolation with valid engine data.

Observed in testing:

- Static and slowly changing menus generally showed the expected
  interpolated smoothness.
- Fast full-screen motion could smear. Fast scrolling of the
  Cyberpunk map is the reference example.
- With HUDless null, UI is interpolated together with the scene rather
  than separated from it.
- Input latency follows frame generation in general: a rendered frame
  is held back for interpolation, and Reflex limits the cost. In the
  tested Cyberpunk configuration, mouse response at 4X was reported as
  slightly heavier. Base frame rate, presentation limits and pacing all
  affect this.

Synthetic intervals are a continuity mechanism, not a reconstruction
of what native FG would have produced.

## Frame generation approaches compared

There are three broad ways to obtain generated frames: inside the game
through a vendor integration, inside the graphics driver, or in a
separate application working from captured output. They differ in
where they sit, what information they have, and who has to cooperate.

Synthetic FG is not a fourth way of generating frames. ReflexProbe
does not generate the interpolated frames; DLSS-G does. Synthetic FG
extends the operation of the first approach, an existing integration,
into intervals where the game turned it off. It is listed beside the
other three for comparison.

| | Native integrated FG | Driver-level FG | Capture-based FG | Synthetic FG (extension of native integrated FG) |
| --- | --- | --- | --- | --- |
| Examples | DLSS FG / MFG, FSR Frame Generation, XeSS Frame Generation | NVIDIA Smooth Motion, AMD Fluid Motion Frames | Lossless Scaling | This document |
| Where it runs | Inside the game, through the vendor SDK | Inside the graphics driver's presentation path | A separate application, after the game's output | Inside the game, through the game's own DLSS-G integration |
| Engine depth and motion | Yes, every frame | No | No | Yes when the game supplies them; neutral stand-ins in the gaps |
| Camera constants | Yes | No | No | The game's own, or its last ones held still |
| UI separation | HUDless/UI inputs when integrated | No | No | Native when supplied; none in synthetic intervals |
| When it is active | When the game enables it | Where the driver supports the game's API | On output it can capture | Where the game integrated DLSS-G and activated it at least once |
| Presentation and pacing | Vendor SDK plus Reflex or equivalent | Driver | Its own presentation of captured frames | The game's DLSS-G presentation and Reflex |
| Hardware | Determined by the vendor SDK | Determined by the driver vendor | Not tied to the game's integration or GPU vendor | NVIDIA RTX with DLSS-G support; D3D12 |
| Who coordinates | Developer, engine, GPU vendor | GPU vendor | Application author | User-side extension of an existing coordinated integration |

### Native integrated FG

The coordinated case. The developer, engine and GPU vendor agree on
inputs, timing, UI composition and when generation is appropriate.

- **Pros:** access to the best information available to any approach:
  real geometry and motion every frame, explicit UI inputs, camera
  constants, and pacing designed together with Reflex or its
  equivalents. Tested by the people who shipped the game. Better
  information does not guarantee a better result; an integration can
  still be implemented poorly.
- **Cons:** only where the developer integrated it, and only when the
  game chooses to run it. If the game turns it off in menus, it is off.

### Driver-level FG

- **Pros:** no game integration required; applies wherever the driver
  supports the game's API; enabled outside the game.
- **Cons:** works from finished frames, without engine depth, motion
  or UI separation. Availability depends on the driver vendor, GPU and
  API. The game is not aware of it.

### Capture-based FG

- **Pros:** independent of the game, the engine and its integrations;
  applies to output it can capture, regardless of whether the game has
  any frame generation support.
- **Cons:** sees only the captured image, without engine data or UI
  separation. Capturing and presenting frames separately from the game
  introduces its own latency and composition considerations. Results
  depend on the capture method and windowing mode.

### Synthetic FG

- **Pros:** uses the vendor's own in-game FG pipeline: the same
  backbuffer, presentation path and Reflex as native FG. Native inputs
  are used whenever the game provides them, so ordinary gameplay is
  native FG. No capture, overlay window or second presentation path.
  It can cover intervals the game itself switches off, within the
  constraints above.
- **Cons:**
  - Requires a game with DLSS-G integrated, an NVIDIA GPU that
    supports it, D3D12, and at least one native activation.
  - In synthetic intervals DLSS-G receives no representative engine
    depth or motion, and UI is not separated.
  - Fixed render resolution; dynamic resolution is unsupported.
  - Relies on observed integration patterns, not a vendor contract, so
    each new title is a compatibility question.

### Where it fits

These approaches are not points on a single quality scale. Native
integration is the case in which everyone involved coordinated.
Driver-level and capture-based FG trade engine information for broader
applicability. Synthetic FG trades broader applicability for staying
inside a game's own frame-generation pipeline. It does not try to
replace native FG; it extends it across the moments a game decided to
stop. Which tradeoff is worth it is the player's decision.
