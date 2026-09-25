# Nox Engine — Code Analysis, 2026-09-25

Sixth review, at commit `4692a50` (14 commits, +3,147/−991 lines across 55 files since the fifth review at `fa5d8f5` on 2026-07-26 — the branch had been idle for almost two months). This cycle added a new `engine.debugdraw.dll` module (physics collider overlays + a full immediate-mode debug-drawing API), a leveled `Log`/`LogCapture`/Console-panel feature, and extended `IPhysics` with debug readback. `documentation/engine_design.md` was not touched by any of these 14 commits, so its module table, project layout, and "Fixes & Next Steps" backlog are now out of date relative to the code — see the Documentation drift note below.

## Headline finding

The previous backlog held up well: F9's texture row-pitch alignment (which had silently regressed twice before) is genuinely fixed and stable, the orphaned `event_bus.hpp`/`sandbox/` files are physically gone from disk, and the shader normal-transform fix is intact. The new work this cycle — debug drawing and logging — is the strongest code in the repository: both are thoroughly designed (documented invariants, swap-buffer compaction, thread-safe tee'd stdout capture) and both ship with real tests. But two things need attention: the Phase 12 per-entity material/tint system was silently dropped from `game.dll`'s draw path in this cycle (the inspector UI to assign materials still exists and now does nothing for the demo scene), and a leftover debug-instrumentation block (`DrawDebugBox`'s `printf` + static call counter) shipped into a renderer method that turned out to be dead code. Housekeeping items untouched for 2+ cycles (shader debug flags, `GameContext` ownership contradiction, registry triplication, cooker duplication) remain exactly where they were.

---

## Verification of the previous backlog (2026-09-18 review)

| Item | Status | Evidence |
|---|---|---|
| F9 — texture row-pitch alignment | ✅ done | `d3d12_renderer.cpp:976-1013` computes `alignedPitch` and copies row-by-row (`memcpy(mappedBytes + row * alignedPitch, ...)`); footprint `RowPitch` set to `alignedPitch` at `:1033`. No regression since. |
| Shader normal-transform (inverse-transpose) | ✅ done | `mesh_shader.hlsl:7-14,40-48` — `gNormalMat` is a genuine inverse-transpose computed on the CPU per draw (per the 07-13 fix); comments and math match. |
| F11 — physically delete stale `event_bus.hpp` | ✅ done | `engine/core/src/events/` contains only `event_bus.cpp`; the header is gone from disk. |
| Orphaned `sandbox/` (CMakeLists.txt + main.cpp) | ✅ done | `sandbox/` directory no longer exists on disk. |
| Shader debug flags `#ifdef _DEBUG` wrap | ❌ still not done (3rd cycle) | `d3d12_renderer.cpp:699`: `UINT compile_flags = D3DCOMPILE_DEBUG \| D3DCOMPILE_SKIP_OPTIMIZATION;` — unconditional, unchanged. A second, newer instance of the same gap appeared this cycle (see Weaknesses). |
| `GameContext` ownership contradiction | ❌ still not done | `game_context.hpp:12` still says "game.dll must never store the context beyond Init"; `game_module.hpp:36` still stores `GameContext m_ctx` as a member and reads it throughout `Update`/`Shutdown`. |
| Registry triplication → `ResourceRegistry<K,V>` | ❌ still not done | `engine/core/src/resources/{mesh,texture,material}_registry.cpp` remain three separate files; no template exists anywhere in `engine/core/src`. |
| Cooker sources → `engine.cooker.objects` OBJECT library | ❌ still not done | `tools/cooker/CMakeLists.txt:5-9` and `editor/CMakeLists.txt:23-24` both list `obj_parser.cpp`/`cooker.cpp` directly — same TU compiled into `engine.cooker.exe` and `editor.exe`. |
| Stale test count in `engine_design.md` | ⚠️ stale again | Doc says 277+13=290; actual `TEST_CASE` count across `tests/*.cpp` is 300 today (22 files, new `test_log.cpp` alone adds 14). This has been wrong at the end of every review since Phase 8. |
| Static analysis in CI (P5) | ❌ still not done | No `.clang-tidy`, no `/analyze` reference anywhere in `CMakeLists.txt` or CI config found in the repo. |

---

## Strengths

- **`LogCapture` is a genuinely careful piece of systems code.** It redirects fd 1/2 to a pipe, tees to the original console via a duplicated fd, and restores cleanly on `Stop()` (`editor/src/log_capture.cpp:36-93`) — including the non-obvious detail that closing the pipe's own write end (`:68`) is what makes the reader's `_read` see EOF once `stream.fd` is restored in `StopStream`. It's the kind of code that's easy to get subtly wrong (partial-line buffering, `\r\n` double-translation, thread join ordering) and it visibly isn't.
- **`Log`'s thread-safety claim is backed by a real concurrent test.** `test_log.cpp:174-209` spins up 4 threads × 250 interleaved `Log::Warning` calls and asserts every line survives intact and none interleave — this is exactly the kind of test that would have caught a broken claim, not just asserted one.
- **DLL boundary discipline held up under a genuinely large addition.** The entire debug-draw system (`IDebugDraw`, `DebugDrawSettings`, `DebugBodyInfo`) crosses `engine.debugdraw.dll`/`engine.physics.dll` boundaries using only PODs and fixed-size buffers (`DebugLabel::text[64]`) — no `std::string`/`std::vector` anywhere in the interface headers, consistent with the rule established since Phase 1.
- **The debug-draw shape queue is well thought through for a one-frame-lifetime API.** `BeginShape`/`EndShape` reserve-then-commit into a shared point buffer, `AgeAndCompact` (`debug_draw_module.cpp:586-615`) compacts survivors into swap buffers so contiguity is preserved without per-shape allocation, and `RenderShapes` (`:560-584`) merges adjacent same-colour/same-depth records into a single draw call — a real batching optimization, not just a comment claiming one.
- **`test_integrated_soak.cpp`'s F9 regression test is still doing its job** — a non-64-pixel-wide texture upload is exercised every soak run, exactly the kind of test the 09-18 review asked for after F9's silent revert.

---

## Weaknesses and risks

### W1. Phase 12 material/tint assignment silently dropped from the demo content
`git diff fa5d8f5..HEAD -- game/src/game_module.cpp` shows the entire material-resolution block removed from both `Init`/`Shutdown` (no more `m_ctx.materialRegistry->Create(...)`/`Destroy(...)`) and `Update` (draw calls now do `m_ctx.renderer->DrawMesh(cubeMesh, world, Material{checker})` directly, `game_module.cpp:~150-165`, instead of calling `scene->GetMaterial(...)` + `materialRegistry->Resolve(...)` + `Math::CombineTint(...)`). The `MaterialRegistry`, `IScene::SetMaterial`/`GetMaterial`, and the Inspector's per-entity material dropdown (`inspector_panel.hpp`) are all still wired and present — so a user can still open the Inspector, assign a material or tint to the Box or Floor entity, and it will have **no visible effect**, because `game.dll` no longer reads it back. This is a real functional regression in a documented, milestone-complete feature ("Each entity in the scene can have an independently assigned material... editable in the inspector" — `engine_design.md:865`), and nothing in the 14 commits since 07-26 mentions removing it. Worth a decision: was this intentional simplification of the demo scene (in which case say so in the doc and consider hiding/disabling the now-dead inspector controls), or an accidental regression during the physics/debug-draw refactor?

### W2. Leftover debug instrumentation shipped in `DrawDebugBox`, which turned out to be dead code
`d3d12_renderer.cpp:1233-1237`:
```cpp
void D3D12Renderer::DrawDebugBox(const mat4& world, const vec3& color) {
    static int s_callCount = 0;
    if (++s_callCount <= 4)
        printf("DrawDebugBox #%d: pso=%p offscreen=%p\n",
               s_callCount, static_cast<void*>(m_debugPSO.Get()), static_cast<void*>(m_offscreenTarget.Get()));
```
A grep across the repo shows `DrawDebugBox` is called nowhere except three test mocks that stub it out as a no-op (`test_cooker.cpp:288`, `test_mesh_loader.cpp:58`, `test_mesh_registry.cpp:44`). The new generic `DrawDebugLines` path (used by `DebugDrawModule::AppendBox`) has fully superseded it. So this is dead production code carrying a debug printf that would never fire in practice — but if `DrawDebugBox` is ever wired up again (or copy-pasted as a starting point for a new debug primitive), the printf spam ships with it. Either delete the method and its interface declaration (`i_renderer.hpp:95`), or if it's being kept for a future direct-draw use case, strip the instrumentation now.

### W3. `PhysicsModule::Init`'s job-system thread count can underflow to a huge value on unusual hardware
`physics_module.cpp:48`: `static_cast<int>(std::thread::hardware_concurrency()) - 1`. `hardware_concurrency()` is permitted by the standard to return `0` when it cannot be determined (documented behaviour on some sandboxed/containerized environments); `0 - 1` passed to `JPH::JobSystemThreadPool`'s `inNumThreads` becomes `-1`, which per Jolt's contract means "use `hardware_concurrency() - 1`" recursively resolved as an unsigned value internally in some Jolt versions, or an out-of-range thread count in others — behaviour not verified against the vendored Jolt version. Low likelihood on the dev machine this runs on, but worth a one-line `std::max(1u, hardware_concurrency() - 1)` guard since the failure mode (job system misconfiguration) would be silent.

### W4. Degrees↔radians conversion constants duplicated four times
`physics_module.cpp` defines `constexpr float k_to_rad = 3.14159265f / 180.f;` independently in `CreateBody` (:136), `SetTransform` (:210), and the corresponding `k_to_deg` in `GetTransform` (:197) and `GetDebugBodies` (:245) — four separate local copies of the same two constants, all correct today but one edit away from drifting. `Math::TO_RAD` already exists and is used elsewhere (`debug_draw_module.cpp:345`) — worth switching `physics_module.cpp` to it. Small, not urgent.

---

## Where the code is more complex than it needs to be

- **Registry triplication (carried, now a 4th review in a row)** — `mesh_registry.cpp`/`texture_registry.cpp`/`material_registry.cpp` remain near-identical handle/slot/occupied-flag CRUD (~350 combined lines, per the 09-18 count; unchanged this cycle). No new registry was added this cycle, so the case for a `ResourceRegistry<K,V>` template hasn't gotten more urgent, but it also hasn't gotten cheaper to defer — three call sites already need updating whenever the pattern changes (e.g., this cycle nothing touched registries, but the moment a 4th resource type shows up, this becomes unavoidable, per the standing recommendation).
- **Cooker source duplication (carried)** — `obj_parser.cpp`/`cooker.cpp` still compile directly into both `engine.cooker.exe` and `editor.exe`. Same shape of problem that Priority-3b already fixed once for `engine.core`'s resource TUs; an `engine.cooker.objects` OBJECT library is a small, mechanical fix and has been on the list for two cycles now.
- **Two independent shader-compile call sites now have inconsistent — but equally wrong — debug-flag handling.** `d3d12_renderer.cpp:699` unconditionally passes `D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION` for the mesh shader; the new debug-draw shader compiled from an in-memory string (`:1088`) uses `const UINT flags = 0;` with a comment saying "in debug builds" that isn't backed by any `#ifdef`. Fixing the long-standing mesh-shader item and wiring the new debug-draw compile site to the same flag at the same time is now a two-line change instead of one.

---

## Measuring stability

**Already in place** (all confirmed present and unchanged from the 09-18 review): `engine.tests` (300 `TEST_CASE`s across 22 files, up from 290 — see doc-drift note), `engine.soak` (integrated soak + hot-reload race test), `engine.asan` (ASan-instrumented allocator tests), a physics regression baseline at four checkpoints (`test_physics_baseline.cpp`), and a nightly CI job building/running both soak and ASan targets (per the 09-18 finding; not re-verified against the CI YAML this cycle since it wasn't touched, but no commit removed it).

**New this cycle**: `test_log.cpp` adds real concurrency coverage for the new `Log`/`LogCapture` path (14 test cases, including the 1000-line interleaving test above) — a genuine stability-relevant addition, since a broken log tee could silently corrupt or drop lines under load without anyone noticing until a crash needs debugging.

**Still missing, ranked by leverage:**
1. **Static analysis in CI** (carried 3 cycles) — the case doesn't need restating again; F9's row-pitch regression, F2's phantom fix, and the shader-flags checkbox all would plausibly have been caught by `/analyze` or `clang-tidy` running on every push, mechanically, without needing a human to notice.
2. **No render-output regression test for the debug-draw pipeline.** The physics baseline (`test_physics_baseline.cpp`) protects simulation determinism; there's no equivalent for the new debug-line renderer (e.g., verifying `DrawDebugLines` clamps correctly at the `MAX_DEBUG_LINE_VERTS` boundary, or that the depth-tested vs. non-depth-tested PSO selection is exercised). Low cost to add given the existing soak-test infrastructure already probes a real window/GPU.
3. **Frame-time instrumentation doesn't yet cover the debug-draw pass.** The performance panel's GPU timestamp plumbing (F1, fixed in a prior cycle) wraps the whole frame; there's no isolated timing for `DebugDrawModule::Render`, which could matter once physics body counts grow — not urgent at the current 2-entity scene scale, but worth flagging before a scene with hundreds of colliders is used to judge frame budget.

---

## Documentation drift

`documentation/engine_design.md` was not edited in any of the 14 commits since the last review, and is now missing:
- **`engine.debugdraw` is entirely absent** from the Module Breakdown table (`engine_design.md:49-63`) and the Project Layout tree, despite being a full `.dll` module (`engine/debugdraw/CMakeLists.txt`) with its own interface header, 672-line implementation, and factory functions — the same shape as every other listed module.
- **`Log`/`LogCapture`/Console panel** — a new cross-cutting subsystem used by every module (`log.hpp` is explicitly designed to be included from hot-reloaded `game.dll`) with no mention anywhere in the doc.
- **`IPhysics::GetDebugBodies`, `DebugBodyInfo`, `MotionType`** — extensions to an interface documented in Phase 8 with no corresponding update.
- **Test count** (see backlog table above) — stale for the fourth review running.

None of this blocks anything today, but the doc is the thing a new contributor (or a future review) would read first, and the gap is now wide enough that it undersells the actual state of the engine (debug drawing and structured logging are both substantial, well-built systems that the architecture doc doesn't know exist).

---

## Recommended next steps

Ordered by leverage/dependency, not by section above:

1. **Resolve W1 (material regression) first** — it's the only item this cycle that's an actual behavior change nobody appears to have decided on purpose. Either restore the `materialRegistry`/`GetMaterial` wiring in `game_module.cpp::Update`, or explicitly decide the demo scene no longer needs per-entity materials and note it in `engine_design.md` (and consider disabling the now-inert Inspector controls so they don't silently do nothing).
2. **Update `engine_design.md`** — add `engine.debugdraw` to the module table and project layout, document `Log`/`LogCapture`, refresh the test count to 300, and re-flag the still-open items (shader debug flags, `GameContext` ownership, registry triplication, cooker duplication) so the next review starts from an accurate backlog instead of cross-referencing three-cycle-old prose.
3. **Delete or fix `DrawDebugBox`** (W2) — five-minute fix, removes a debug-printf trap from the codebase before it gets copy-pasted into new code.
4. **Fold the debug-draw shader's flag handling into the long-standing `#ifdef _DEBUG` fix** for `d3d12_renderer.cpp:699` — do both compile sites in the same change now that a second site exists (see Complexity section).
5. **Guard `hardware_concurrency() - 1` in `PhysicsModule::Init`** (W3) — one line, removes a theoretical crash/misconfiguration on unusual hardware.
6. **`ResourceRegistry<K,V>` and the cooker OBJECT library** — both carried three cycles now with no new urgency added or removed this cycle; still worth doing opportunistically, cooker extraction being the cheaper of the two.
7. **Static analysis in CI** — still the highest-leverage stability investment not yet made, per the last three reviews.
