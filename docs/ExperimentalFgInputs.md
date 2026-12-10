# Experimental FG input continuity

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
