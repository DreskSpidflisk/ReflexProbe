# No Mascot For You

Experimental Easter egg design — not an implementation commitment.

## Intent

A small, colored, low-poly lizard wanders over the native ReflexProbe controller interface, occasionally stopping to flick its tongue, then leaves. The technology is as much a part of the Easter egg as the mascot: a tiny CPU software rasterizer inside a native Win32 graphics utility. Aim for an early 3D/N64 aesthetic, not cute pixel art. Prefer human-authored artwork from a friend; no AI-generated mascot artwork.

## Activation and lifetime

- Case-insensitive exact match of `lizard`, `lizardman`, or `dresk` in Game Executable or Arguments.
- Trigger on transition into a matching value; do not repeatedly spawn while the value remains unchanged. Only one mascot at a time.
- Preserve ordinary edit-control and configuration semantics; no launch, configuration mutation, focus stealing or log spam caused by the Easter egg.
- Spawn at a randomly selected client edge, walk toward random interior destinations at constant speed, turn smoothly, occasionally stop and perform an action.
- After approximately 12–20 seconds of activity, select an exit edge and walk out. Destroy the overlay when fully outside. Exact lifetime and speed are experimental.
- No changelog announcement required; this design document may remain public.

## Rendering experiment

Start with approximately 200 triangles or fewer, potentially substantially fewer. Target a small framebuffer (initially 128 × 128), one diffuse/base-color texture, no lighting, no GPU rendering API or shader compiler.

A specialized CPU pipeline may use orthographic projection, interpolated vertex poses, yaw rotation, backface culling, edge-function triangle rasterization, affine UV interpolation, depth testing and nearest or bilinear sampling. Render opaque geometry into a transparent premultiplied BGRA framebuffer. Consider silhouette antialiasing if useful. Texture storage need not match framebuffer format.

Keep simulation, animation phase and presentation independent. Use elapsed time, continuous position and angular interpolation, and interpolate vertex poses rather than tying movement to animation keyframes. Aim for monitor-refresh-rate presentation, including high-refresh displays. Actual compositor cadence and CPU cost must be measured; WM_TIMER alone does not guarantee this.

## Asset format and customization

Prefer experimenting with self-contained glTF 2.0 binary assets (GLB), using the same loader for the embedded mascot and optional `mascot.glb` beside ReflexProbe.exe. A custom compact format remains an alternative if GLB complexity or size proves disproportionate.

Initial proposed GLB subset:

- One mesh, one indexed triangle primitive, one material.
- POSITION and TEXCOORD_0; position-only morph targets.
- One embedded base-color texture (PNG initially; WIC is a candidate decoder).
- Opaque unlit rendering; no normals, lighting, skinning, external resources or general scene rendering.
- Named morph-weight animation clips: `walk` (loop), optional `idle`, `action` (one shot).
- LINEAR and STEP interpolation; no blending between clips. Author compatible transition poses.
- Morph targets are displacements from a base mesh, not literal vertex frames. Evaluate their weights correctly. Quantized attributes are an optional later experiment.
- Tongue flick may use animated geometry or a separate procedural extension/retraction if that fits the eventual asset contract.

Test actual Blender exports before fixing the subset, including node transforms, coordinate conventions, animation names, accessor layout and texture orientation. Reject unsupported required features explicitly. Keep the model replaceable for testing and user expression.

Only check for the override when activated; resolve it relative to the executable, not the working directory. If missing or invalid, fall back to the embedded mascot. No watcher or persistent asset cache. Validate external asset lengths, offsets, counts, indices, finite values, animation data and decoded texture dimensions; impose bounded file, geometry, texture and animation resource limits. No external URI loading. Treat malformed assets as nonfatal.

## Win32 composition

Investigate an owned, nonactivating, input-transparent layered popup using WS_EX_LAYERED, WS_EX_TRANSPARENT, WS_EX_NOACTIVATE and UpdateLayeredWindow with a 32-bit premultiplied BGRA DIB. A small moving surface is preferred over a full-client overlay if practical.

Draw above ordinary native controls without invalidating them on every frame. Dropdowns may cover the mascot. Keep it within the controller client area, handle ownership, Z-order, minimization, movement, DPI and destruction correctly. Do not interfere with normal input or modal dialogs.

Store movement in client-space coordinates (with DPI-aware size/speed), not normalized coordinates that stretch during resizing. Preserve position and heading where possible, recalculate invalid destinations and exit paths, and terminate naturally if resizing removes the mascot from view entirely.

## Dormant cost

The feature practically does not exist until triggered. No overlay HWND, animation thread, timer, framebuffer, depth buffer, decoded texture, loaded model, file probe, graphics initialization or recurring animation work while dormant. Only the edit-change trigger comparison and embedded code/resource footprint remain. Allocate on activation; release all associated resources on exit or controller shutdown. Avoid persistent timer-resolution changes. Normal probing and remote operation must remain unaffected.

## Size targets and validation

A provisional 64 KiB incremental executable budget is a fun engineering target, not a requirement. Earlier rough estimates: 7.5–19 KiB for rasterizer/behavior/overlay code and another 5–15 KiB for a restricted GLB loader. These are unmeasured, not promises. Measure actual Release binary deltas, including imports, resources and linker effects. Compare GLB, quantization and texture compression against a custom format if warranted.

Suggested experiment order:

1. Standalone minimal CPU rasterizer with a crude programmatically constructed test mesh.
2. Validate transparent Win32 composition, resize behavior and high-refresh presentation.
3. Load a small real GLB with morph-weight animation; establish exporter compatibility.
4. Measure code/asset sizes and active CPU cost; verify complete dormant teardown.
5. Obtain human-authored mascot artwork and integrate into ReflexProbe once the experiment is satisfactory.

No implementation, artwork, performance measurements or build validation has been performed as part of this design note.
