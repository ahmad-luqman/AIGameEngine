# AGENTS.md — Suevite Engine Development Guide

Suevite is a desktop 3D engine built for agent-driven development (C++20, CMake, Vulkan via nvrhi) for Windows, macOS
and Linux. It is early alpha (0.1), and its code is held to production standards: the rules below are not
relaxed because of that. The engine was named Basalt until #76, then Breccia until the rename to Suevite: older commits,
PRs and agent notes use the old names (`Basalt` or `Breccia` → `Suevite`, `basalt` or `breccia` → `suevite`, `BASALT_`
or `BRECCIA_` → `SUEVITE_`, the `BS_` or `BR_` macro prefix → `SV_`; the `.b*` file extensions stayed). Nothing from
before the rename is migrated: files with an old `Format` marker (`BasaltScene`, `BrecciaScene` and so on) are rejected,
the editor's per-user folder is now `SueviteEditor` (older preferences and layouts are not found), `BASALT_*` and
`BRECCIA_*` environment variables are not read, and a build tree configured before the rename stops at configure
(top-level `CMakeLists.txt`). Scope and non-goals are in `ROADMAP.md` (Scope). This file is the source of truth for how
to work in this repository. Read it fully before changing code. Task-specific procedures live in
`.claude/skills/*/SKILL.md`.

## Repository layout

| Path | Contents |
|------|----------|
| `Suevite/Source/Suevite/` | Engine static library (`Suevite`). One folder per module (see below). |
| `Suevite/Shaders/` | GLSL shaders, compiled to SPIR-V at build time and **embedded** in the binary. `Include/*.glsl` are shared headers. |
| `Suevite/Templates/Starter/` | The starter game `project.create {"template": "starter"}` copies, a project of its own, **embedded** in the binary. |
| `Suevite-Editor/` | Editor executable (`SueviteEditor`): ImGui UI, gizmos, automation server. Never shipped. |
| `Suevite-Runtime/` | Runtime executable (`SueviteRuntime`): plays an exported game. No editing code. |
| `Suevite-CLI/` | Headless command-line tool (`suevite`): project/scene authoring, validation, export. |
| `Tests/` | doctest unit tests (`SueviteTests`, headless), the feature-test project, and an optional GPU render test. |
| `Samples/` | Example games built through the automation API (e.g. `Samples/Tetris`), tested by ctest. |
| `Benchmarks/Agents/` | The agent benchmark: the same games built by an agent in Suevite and other engines, and the evaluator that plays them (its README). |
| `cmake/` | Dependency pins (`Dependencies.cmake`), warnings, shader and license embedding, format check. |
| `scripts/` | `build.sh`, `test.sh`, `format.sh`; release tooling `package_release.py`, `sign-macos.sh`, `sign-windows.py`, `ci-universal-vulkan.sh` (macOS universal Vulkan libraries). |

Engine modules (`Suevite/Source/Suevite/<Module>/`): `Core` (application, window, input incl. gamepads, log, file
system, `.bpak` archives and file watching, command line, crash reports), `Events`, `Math`, `Renderer` (device, scene renderer, IBL, debug lines), `ImGui`, `Scene`
(EnTT scene, components, component registry, serialization, prefab instances, overrides, nesting and variants), `Asset` (glTF, images, primitives, material
files, asset cache), `Physics` (Jolt), `Audio` (miniaudio, with Ogg Vorbis and Opus through `AudioDecoders`: buses, per-source low-pass and Doppler, reverb sends into per-bus reverbs, a voice limit, occlusion, a limiter after Master), `Particles` (CPU particle simulation), `Animation` (glTF TRS sampling, blends, crossfades, 1D/2D blend spaces with phase sync and velocity matching, animation events, bone transforms and attachments, data-driven state machines and per-state root motion, layers with joint masks, shared mask assets, additive clips and their own state machines, two-bone/look-at/FABRIK IK with foot placement and foot locking, spring bones with angle limits, per-chain colliders and physics-body collisions, morph targets, retargeted clip libraries with shared joint maps and reference poses, per-entity playback), `UI` (game UI: UI
component layout, widgets and their mouse/keyboard/gamepad interaction, immediate-mode `UI.*`, TrueType fonts;
drawn through ImGui after the scene), `Scripting` (Lua 5.4 + sol2; timers, coroutines, events), `Project`
(project files, exporter and platform packages, save data), `Network` (ENet UDP transport and an in-process simulated
link, the wire protocol, snapshot replication and host/client sessions), `Automation` (command API, session, TCP server,
editor history and selection).

Other directories: `Docs/` (scripting API, rendering guide, generated command/component references), `Tests/Data/FeatureTest`
(the project that exercises every feature).

## Architecture

- **Asset identity.** Project-owned `AssetRegistry` reads `.meta` UUIDs. Scene/prefab disk saves encode declared
  `ComponentInfo::AssetFields` as UUID/path objects; runtime snapshots keep paths. `asset.move`/`asset.rename`
  migrate legacy references and carry sidecars; loading never writes metadata. KTX2/BC7 imports use `asset.compress_texture` (separate output, content cache in `Cache/Textures`, originals retained in the project, and left out of archives when a same-named `.ktx2` sits beside them and nothing else mentions them). Basis ETC1S/UASTC transcode in the texture load job; renderer uploads block mips. Material files (`.bmaterial`, `Asset/MaterialAsset`) hold the full `MaterialData` with texture references as UUID/path objects (engine-written) or paths, and migrate with moves; `Material.Material` names one or a model's `#material/N`, replacing the inline values, and inline overrides render through the same `MaterialData` path (`MaterialAsset::FromComponent`). Sub-asset keys split in `Asset/AssetKey.h`. See `Docs/AssetPipeline.md`.
- **One data path.** Components are plain structs. `ComponentRegistry` gives each a strict JSON reader/
  writer that every consumer shares: scene and prefab files, Lua `GetComponent/SetComponent`, the
  automation commands and the editor inspector. Adding a component = one registry entry (see the
  `suevite-add-component` skill).
- **Physics capacity.** `PhysicsCapacity` fixes what a world holds when it starts. Jolt reserves `MaxContactConstraints` times
  `cMaxConstraintSize` of temporary memory on every step, so the temp allocator's block is sized from it (and falls back to
  malloc: an overflow must not abort). Past a limit Jolt drops contacts; `ReportUpdateErrors` logs each kind once per world, and
  `JoltAssertFailed` lets Debug reach that log.
- **World transforms are cached by value.** `TransformComponent`s are written through plain references everywhere, so no write
  announces itself: `Scene::ResolveWorldTransform` compares an entity's local transform, parent and parent's version with what
  its entry was computed from, and `Scene::GetWorldTransformVersion` (unique in the scene, never reused) tells what is derived
  from a transform whether it is stale. Main thread only. `PhysicsWorld::Step` uses it to touch only bodies that are awake or
  whose entity changed: `BodyRecord::SyncedVersion` is the version both last agreed on, so code that moves a body or writes its
  entity's pose must leave the two versions different or record the new one. A sleeping body's pose is not written again.
- **Destruction is linear.** `Scene::FlushPendingDestruction` handles one batch: child lists are pruned once at its end
  (`PruneChildren`; until then they may name entities that no longer resolve), ordered sets are `UuidList`s
  (`Core/UuidList.h`), physics finds an entity's contacts and joints through indexes, and work over every joint waits for
  `PhysicsWorld::EndDestruction`. Nothing on that path may scan everything per entity (`debrisDestroyMs` in the benchmark).
- **Fixed-step interpolation.** With `ProjectConfig::InterpolatePhysics` (kept by the session), `PoseInterpolation` holds what
  the last fixed step moved. A `Scene::ShownPoses` scope swaps the poses between the last two steps into the
  `TransformComponent`s and puts the simulated ones back bit for bit: around `OnLateUpdate` and every system after it, in
  `SceneRenderer::Render` and `GetPrimaryRenderCamera`. All else (the step, network, saves, hashes) sees simulated poses, so new
  code that draws, or places things against the picture, opens the scope, and nothing may step physics inside one.
- **Physics updates in place.** A dirty entity goes through `PhysicsWorld::Impl::UpdateInPlace` before any rebuild.
  `BodyRecord` keeps the `RigidBodyComponent` and `ColliderSettings` it was built from: `BodyNeedsRebuild` and
  `ColliderSettings::SameChildren` say what only a rebuild can apply (Type, IsTrigger, FixedRotation, Layer, other
  children or meshes). Anything else keeps the body and its contacts, and leaves it asleep when no value changed: settings
  through Jolt's setters, colliders through `SwapBodyShape`, which joints hear of through `NotifyShapeChanged` when the center of mass
  moves, instead of the rebuild a rescale needs (their anchors scale with the body). A changed surface or collider on a
  static or kinematic body wakes what rests on it, which Jolt's islands do not link. Joints (`JointNeedsRebuild`), characters
  (`ApplyCharacterSettings`, `UpdateCharacter`, `ResizeCharacter`) and ragdolls (`RagdollNeedsRebuild`) follow the same split.
- **Runtime state lives in systems.** `PhysicsWorld`, `ScriptEngine`, `AudioSystem`, `AnimationSystem` and `ParticleSystem` exist
  only while a scene plays (physics, animation and particles also while it simulates; particles and animation additionally
  have isolated edit-mode Preview systems, `Scene::UpdateParticlePreview`/`UpdateAnimationPreview`, which never write the
  edit scene) and key their state by entity
  UUID; they react to EnTT component signals. `UIInteraction` (widget hover, hold and focus) exists only in Play
  and re-reads the widgets every frame. Gameplay random streams (Lua's random numbers, particle
  emitters and runtime entity UUIDs) are seeded from the session's seed, `Scene::GetRandomSeed` (the project's `RandomSeed`).
- **Post-processing.** The highest-priority enabled `PostProcessComponent` (lowest UUID on ties) overrides legacy scene exposure/tonemapper/SSAO settings. Opaque HDR TAA precedes transparency/particles, bloom and histogram exposure; exposure precedes tonemapping. TAA takes precedence over FXAA once history is valid (reset frames use FXAA); FXAA precedes FSR and overlays. TAA camera and entity/mesh-node histories belong to each renderer and reset with captures, cuts, scene/view changes and failures. Environment rebakes reject temporal color history. Exposure history belongs to each renderer; captures reset it. `Graphics` Lua preferences are a session copy of project defaults and survive `Scene.Load` without saving the project.
- **Animation graphs and root motion.** `Animator.StateMachine` names a shared `.banimgraph` asset
  (`AnimationGraph`, cached/reloaded by `AssetManager`, authored through `asset.write/read`). Runtime
  parameters and triggers belong to each playback. Transitions use array priority, at most one per update;
  successful transitions consume their trigger conditions. `Animator.RootMotion` is the master gate and
  graph states also opt in; `RootJoint` explicitly names the extraction node. Animation advances after
  scripts and before physics; horizontal root displacement queues for character fixed steps, retaining
  gameplay vertical input (and, during fades to or from states without root motion, the faded share of gameplay
  horizontal input), or updates the world transform. Attachments and events run after physics and
  LateUpdate, before particles.
- **Animation authoring.** The editor's Animation Graph draft saves through `asset.write`; it preserves graph state/parameter
  references on rename and prunes dependent edges on deletion. `.banimmask` and `.bjointmap` files share one headless
  `JointAssetDraft<Asset>` (typed, validated by the parser that loads the file) and one `JointAssetPanel<Asset>` (windows that
  show only with a file open, saved through `asset.write`); a preview model belongs to the window, never the file, and defaults
  to an Animator using the asset. `PropertyAnimationComponent` stores
  registry-field tracks with normalized keys, each on its entity or a `Target` (`PropertyAnimation::ResolveTarget`): numbers
  (registry-tagged quaternion rotations use slerp) and always-stepped integers, booleans, strings, enums (`Text` keys) and
  asset references (`Asset` keys, which the system's clocks request on creation), top-level or through list elements picked
  by index or unique name (`PropertyAnimation::ResolveField`, shared by validation, sampling, capture and the editor's
  `ListFields`; each list is patched once per sample). `ComponentInfo::AnimatableFields` limits physics configuration to what
  physics applies in place, and is empty for PropertyAnimation, Prefab and Script. `PropertyAnimationSystem` owns runtime clocks in Play/Simulate,
  samples after scripts and before skeletal animation/physics through grouped `ComponentRegistry` patches, and
  logs/suspends failed timelines until edited or explicitly repaired. `animation.key/sample/control` share these paths;
  Lua uses `ControlPropertyAnimation` and `GetPropertyAnimationStatus`. See `Docs/ScriptingAPI.md`.
- **Layers, IK and spring bones.** A pose is built in stages: the base playback (`Playback::Local`, which fades, snapshots and root
  stripping use), then `Animator.Layers` in order (`Pose`; each layer's clip or graph, mask and reference pose are resolved
  again only when its clip, graph, blend, reference, mask or loaded `.banimgraph`/`.banimmask` (by identity, resolved once
  per update) changes, and the root-motion exclusion when the root-motion joint does), then the IK and spring bone
  overlays, composed into `Globals`. A `StateMachine` layer runs a nested `Playback` (`IsLayer`: no root motion or
  overlays) in `LayerState::Graph`: transitions and clocks advance in `AdvanceLayers` on the main thread, and `Finish`
  only samples it (`SampleBase`), so pose jobs stay disjoint; parameters and triggers reach every graph declaring the
  name, except `OwnParameters` layers, which take `SetLayerParameter`/`SetLayerTrigger` (the same `WriteParameter`). A layer
  with `Events` fires the Animator's markers through the base's `CollectEvents` and `AdvanceSpace` for the share of the update
  its weight shows (`FadingWeight::ShownShare`), before the base and from a budget of the layers' own, so they cannot crowd
  out base markers (`AnimationEventSink`; a null `Budget` fires nothing, which is what the zero-second catch-up calls pass);
  the record names the layer. `InverseKinematicsComponent` chains solve in
  `AnimationSystem::LateUpdate` (after physics and OnLateUpdate, before attachments) from `Pose`, never from the last
  solution; the solved joints' local transforms are kept as an overlay so a pose evaluated again that frame (Play in a
  callback) keeps the IK. Fabrik limits (`ResolveFabrikLimits`, in radians, empty when nothing limits, so a free chain takes the
  plain solver) are swing-twist about each joint's rest bone in its own space, measured from its rest rotation, not the
  animation (the solver's shortest-arc turns add no twist, so only a rest frame gives a twist range meaning). `LimitedFabrik`
  places bones backward against the next joint's cone and forward in rotations, limiting each joint; coordinate-descent sweeps
  follow, as clamped passes stall against tight limits, and the closest pose wins. A limited Ground chain is solved even when
  `Settled`, since the animated pose may lie outside its limits. Targets apply as script target, then the component's `Target` (FollowTarget chains), then
  ground; FootLock chains hold a planted joint's position across the up axis (its height follows the animation and the
  ground) from when its target is slower than `LockSpeed` until a lift, a carry or leaving the ground, and release at once
  when another target applies, FootLock turns off, or the entity's IK does not run. Foot rays use
  `PhysicsWorld::RaycastAll` and skip the entity, its descendants and its
  character controller's entity and descendants. IK targets and weights live in the system keyed by entity (they
  survive playback resets); layer state belongs to the playback. Solvers (`Animation/InverseKinematics.h`) are
  stateless free functions that handle mirrored (negative-determinant) parents. `SpringBoneComponent` chains swing after
  IK and the ragdoll pass, from `Pose` plus the IK and ragdoll overlays (never their own last solution), as world-space points
  (`Animation/SpringBones.h`, substeps of at most 1/120 s) kept in the system by entity; their joints go into a second overlay
  that `Finish` applies after the IK one. Each substep limits a point's swing (`MaxAngle`), then pushes it out of the
  chain's colliders (all of the component's, or those its `Colliders` list names) and, with `CollidePhysics`, out of the
  bodies a per-chain, per-frame `PhysicsShapeSnapshot` (`PhysicsWorld::CollectShapes`:
  nearest 32, the character's own bodies skipped through `FindCharacter`, as for IK foot rays, seen through the chain's
  `Layer` and the collision matrix) gathered; `Continuous` chains then sweep each point's move (`PhysicsShapeSnapshot::Sweep`, a Jolt
  shape cast, against bodies; sphere tracing, `SweepShape`, against colliders). The edit preview swings springs too, with
  `CollidePhysics` against the scene's static bodies:
  `StaticPhysicsShapes` builds them from the components (`BuildColliderShape`) with no world, which would write `BodyRecord`s
  into the edit registry, and yields the same snapshots (`PhysicsShapeSnapshot::FromCandidates`). Ground chains stand on the same
  bodies in the preview through its `RaycastAll` (the one refresh per update lives in `LateUpdate`).
- **Ragdolls.** `RagdollComponent` holds authored settings; `PhysicsWorld` owns the Jolt ragdoll, its selected skin
  joints and frozen recovery pose. Capsules and swing-twist frames derive from the rest skeleton, and activation starts
  on the current pose. Active ragdolls (other than `KinematicRoot` rigs, below) suspend the entity's body/controller and inherit the body's linear/angular motion (a controller's linear motion); live rebuilds preserve
  physical placement and joint motion. Animation keeps
  ticking, but a rig that owns its root (`RagdollOwnsRoot`) makes root motion, IK and springs yield to the physical overlay. Powered rigs
  (strength x `MotorTorque` > 0; the strength is a per-entity `FadingWeight` in `PhysicsWorld`, configured from
  `MotorStrength`, faded by `SetRagdollMotorStrength`, surviving rebuilds) set swing-twist position
  motors toward the layered animation once per physics frame (`DriveRagdollMotors`, targets from the portable
  decomposition, from clips sampled with the portable `Math::Slerp`; a `Bones` entry's `MotorStrength` scales its joint's
  limit); a rig never powered never touches its motors, and motor and balance settings never rebuild
  (`RagdollNeedsRebuild`). A `KinematicRoot` rig keeps the entity's body or character, root motion and IK: `RagdollOwnsRoot`, not
  `HasRagdollPose`, is what makes animation yield. Its root part is a kinematic body moved each fixed step
  (`FollowRagdollRoot`, after characters move, dividing the frame's animated move among its steps) and a jump faster than
  `RagdollRootMaxSpeed`, whatever made it, carries the whole rig (`IsRagdollTeleport`). The overlay leaves the root to the
  animation and places limbs relative to the root body, so a frame without a fixed step does not tear them. The passes
  solve IK, ragdoll, springs, with `Finish` still applying IK, springs, ragdoll: a chain on the rig's joints below its root
  yields, and one on nodes below them hangs from the physical joint. A limb against the entity's own body is filtered by
  collision group in `BodyPairFilter` (a `SimShapeFilter`: Jolt's continuous collision job honors it, never a collide
  callback; not a `{uuid, uuid}` ignored pair, as limbs of one rig share a UUID and must collide), a controller on an
  ancestor through `LiveState::Character` in `IgnoredPairs`, and each character's own `NonCharacterBodyFilter` skips its
  rig. `EndContacts` takes the bodies an entity lost, so a rig and the body it keeps end only their own contacts.
  Balance (`BalanceRagdoll`, each fixed step, since Jolt clears forces) is rigid-body forces, not a joint: tilt correction
  about the center of mass, a capped upward push toward the animated `StandHeight`, and a brake, relative to the supporting
  body, for the grip the lift took off the feet, gated on `FindRagdollSupport` (a rig's parts report their contact normals every step,
  `BodyMaterial::TracksContacts`: a wall is no support, nor ground that tilted past 60 degrees) and `BalanceMaxTilt`. It uses no angles, so it needs no libm: only Jolt's math and `DecomposeRagdollTransform`, as
  its forces reach the determinism hashes. Recovery
  removes the bodies, optionally starts a get-up clip, and blends local transforms from the frozen pose; gameplay
  supplies the height when recovering onto a different ground level, and a `KinematicRoot` entity stays where it is. Positive uniform transforms are required.
  `scene.hash` includes physical joints and recovery weight; saves/copies contain configuration only. Ragdoll TRS
  decomposition avoids platform libm rounding, and recovery rotations and clip sampling and pose blends use Jolt's
  portable interpolation (`Math::Slerp`), so the layered poses ragdoll motors read agree across platforms (root motion's yaw
  uses `Math::Atan2`/`YawRotation`, as it reaches physics through characters and kinematic roots; IK still uses libm, and
  feeds no physics).
- **Morph targets and retargeting.** Morph deltas are imported per submesh (`MeshSource::MorphDeltas`, following vertex
  reordering) and drawn in the vertex shader from a per-model delta texture (set 2, vertex stage) with each draw's
  nonzero weights packed into draw records alongside the palettes. Weights live in the pose
  (`AnimationLocalPose::MorphWeights`, per node at `MeshNode::MorphWeightOffset`), so clips, fades, blends and layers mix
  them; script weights are a per-playback overlay matched by target name, kept by the system while a model cannot load.
  `Animator.ClipLibraries` clips are baked onto the model's nodes (`Animation/Retargeting`: model-space rest-relative
  rotations, root displacement scaled by the leg-length ratio) into an immutable `AnimationClipSet` (`Load` and `Plan` are
  shared with the inspector warnings and `animator.retarget`; `Build` bakes) that the `AnimationSystem` caches by model
  and loaded libraries and joint maps (`.bjointmap`, `AnimationJointMap`, loaded like masks; inline `Joints` override its
  pairs), resolving both once per update; reference clips (`ReferenceClip`, `ModelReferenceClip`) replace a skeleton's rest
  orientations, never its positions, a pair's `Offset` turns the source's in model space on top of them (`ApplyRestOffsets`,
  children along), and a missing reference or unloadable map adds no clips; every playback clip index refers to that set, never
  to `MeshSource::Animations` directly. List elements declare asset and entity fields as `List[].Field`, at any depth
  (`ForEachFieldValue`), which persistence, moves, validation, thumbnails, prefab references and entity remapping share. A
  list is one value to prefab merges, and 0 in a list element's entity field is the entity holding the list, so a reference
  whose source entity is gone keeps its ID there and fails where it is used, as in a fresh instance of the file.
- **Game UI geometry.** `UILayout` is shared by drawing, hit testing, `ui.layout` and viewport handles.
  Rects remain in untransformed canvas units; affine transforms compose through descendants. Clips intersect
  as canvas-aligned scissors (rotated clipping parents use their transformed bounds). Scroll views clip
  automatically and offset their content; keyboard/gamepad navigation reveals focused descendants.
  Protected script callbacks restore their caller's clip stack on return, error or coroutine yield. Text cursors, dropdown popup/highlight and keyboard focus-ring
  visibility belong to `UIInteraction`, while authored text, dropdown `Selected` indices and scroll offsets
  stay in components.
- **Prefab instances.** `PrefabComponent` on an instance root names its `.bprefab` (normalized) and tracks `Members`
  (source entity ID → instance UUID, keeping IDs of entities the instance deleted; only entities inside the root's tree
  count, so moving one out deletes it from the instance) and `Baseline` (the source records as last merged, with
  source-space references; asset fields are UUID/path objects on disk). Overrides are derived, never stored
  (`Prefab::ComputeOverrides`, `prefab.overrides`). `Scene/Prefab` merges three ways field by field (objects by key,
  other values whole, float and Euler round trips tolerated); the root's Translation/Rotation are placement, never
  overrides. A merge touches only its own instance and validates data and hierarchy before mutating; references to
  deleted members keep their reserved IDs, other missing source references fall back to the root or none (in a list element they stay as the file has them), and outside
  references that collide with source IDs are tagged `External`. Prefab writes (`prefab.create/apply/save`,
  `asset.write`, `asset.refresh`, editor file-watcher reloads) merge into the instances of the edit scene and of the
  scene waiting for prefab editing (also during Play, never into the play copy); `scene.open`/`project.open` merge
  outdated tracked instances, and `project.validate` warns about scenes still holding outdated ones. Instances created
  during Play keep no baseline. `prefab.create` gives files fresh source IDs (kept on rewrites through the instance link,
  then name matching) and links the saved tree as an instance, unless it belongs to another instance or prefab (a
  variant's root links to the new variant). Untracked instances are adopted (children matched by name) by `prefab.refresh/revert/apply`
  or the merge after a write of their own prefab (`scene.open` skips them). `prefab.open` swaps in an isolated scene; the waiting scene keeps its path,
  dirty state, selection and (editor) undo history, and edit boundaries other than `prefab.save/close`, plus
  `project.export`, are rejected until `prefab.close`.
- **Nested prefabs and variants.** In a `.bprefab`, a record whose `Prefab` component names another file stands for that
  file's tree, and its `Overrides` (a JSON merge patch keyed by entity IDs in the holding file, whose asset fields are
  encoded like a baseline's) hold only what differs; a variant is a prefab whose root is such a record, so both share
  one reader, writer and merge. `Prefab::ReadFile` expands them recursively (cycles, `MaxNestingDepth` and
  `MaxExpandedEntities` are errors) into flat records whose nested IDs derive from the nested root's ID through a
  composable `NestedId`: unpacking at any level keeps every ID below it, files are never rewritten when what they nest
  changes, and overrides and references stay valid. A prefab write merges into its own instances and into the tracked
  instances whose source read that file (`ReadReport::Files`, keyed by `FileKey`, which ignores ASCII case on Windows and
  macOS; identity checks use `SameFile`). In a scene the outermost instance tracks all flat records, and nested roots keep
  a marker (`Prefab` alone, also in baseline records, which carries moves and validation through `AssetFields`):
  `EnclosingInstance` finds their owner, they never merge alone (`PrepareMerge` rejects them), `prefab.apply/refresh/revert`
  on them are rejected, `prefab.overrides` reports `enclosing`, and `prefab.unpack` there is an override. A listed nested
  root that tracked itself meanwhile (a copy, or moved out and back) counts as the instance's on the read side, and its
  next merge makes it a marker. Unpacking an outer instance (`Prefab::Unpack`) catches up with its prefab, then tracks its
  nested instances exactly through the former link; while still nested, only `prefab.open` tracks them.
  `Prefab::ToFileEntities` turns flat records back into nested ones on every write, diffing against what the nested
  prefabs say now, so writers first catch up (`MergeOutdatedNested`: every source is read before anything merges), and
  `SavePrefabEntities` refuses a result it could not read back. Operations over many instances read through a
  `SourceCache`. A nested root's position and rotation are the holding prefab's (always in its overrides); a variant's root
  is saved with none of its own and follows its base. An override of an entity the nested prefab dropped does nothing, and
  an addition under it moves to the root on read, or to its nearest kept ancestor in a live merge; `ReadReport::Warnings`
  says so, and the commands that read or write a prefab return it (`prefab.info`, `project.validate`, `asset.write`, and the
  `warnings` of the other `prefab.*` commands). Format version 4; a `Prefab` component in a prefab file declaring an older
  version, or none, is ignored, and `asset.move` removes it when it upgrades the file. Limits: a nested tree keeps its
  prefab's sibling order, and a kept nested root that returns keeps deletions of what it lost meanwhile.
- **New projects.** `project.create`'s `template` is `empty` (default), `basic` (a saved start scene: `CreateDefaultScene`,
  shared with `scene.new`, plus a ground) or `starter` (`Project/ProjectTemplates`: the embedded files of
  `Suevite/Templates/Starter`, under the new name). The editor's New Project prompt runs the same command. Change the
  starter as any project, with the CLI; the `StarterTemplate` ctest creates it and runs its `play_test.json`.
- **Shipping.** `ProjectConfig` holds `Version` (3 or 4 16-bit numbers, `ParseProjectVersion`), `Company` (Name and
  Company are capped at `MaxTextLength`) and `Icon` (a PNG asset reference, encoded and moved like `StartScene`; an
  unresolved one stays an `asset-uuid:` key). `project.export {"package": true}` packages for the host: a `.app`
  (`Contents/Resources` holds the project, `Frameworks` the Vulkan loader and MoltenVK), a Windows executable with icon
  and version resources, or an AppDir plus AppImage (appimagetool optional). `Project/Packaging`'s `Build*`, `Encode` and
  `Resize` functions are pure byte builders; `LoadIconImage`/`LoadProjectIcon` read the PNG and only
  `WriteWindowsResources` is platform-specific. The runtime finds its project with
  `Exporter::GetExportedProjectDirectory` and sets the window icon on Windows and X11 (macOS and Wayland show the
  package's). `project.export {"archive": true}` writes `Assets.bpak` (`Core/PackArchive`: a sorted index carrying the
  asset UUIDs instead of `.meta` files, zstd only where it shrinks, every count/offset/size checked before allocating).
  The runtime mounts it (`Exporter::MountExportedArchive`, before `Project::Load`); `FileSystem::Mount` serves
  `ReadTextFile`/`ReadBinaryFile`/`Exists`/`GetRegularFileSize` from it (a damaged entry fails, never falling back to
  disk). cgltf's file callbacks (which keep only each buffer's declared bytes), miniaudio (a VFS) and font stamps ask
  `FileSystem::FindMounted` (Lua `require`'s searcher reads through `FileSystem` and asks `FindMounted` only whether a
  module is in the archive), and `AssetRegistry::Refresh` reads the UUIDs from the index
  (`GetMountedArchive`). A new reader that bypasses `FileSystem` must do one of these. `Core/CrashReporter`
  (installed in `EntryPoint.h` and the CLI's `main`, off under ASan) writes reports with stack traces and the last log
  lines (with `/usr/bin/addr2line` on Linux, the executable's frames named; on Windows a minidump from a watchdog thread) to `<user data>/<app>/Crashes`, formatting only into fixed buffers (no allocation or fork on POSIX), then ends the
  process (re-raising the signal on POSIX; the exception code, or the C runtime's abort code 3, on Windows). A thread the
  engine starts holds a `CrashReporter::ThreadStack` for its life, so its stack overflow is reported too. Dialogs are the
  windowed runtime's only (`SetDialogEnabled`), which also shows failed starts through `ShowErrorDialog`. A `.bpak` Store
  entry can be read in part (`PackArchive::ReadStored`, unhashed), which is how audio clips of 1 MiB or more are read from it, `AudioSource.Stream`
  or not, and MP3 and FLAC are always stored for that; `PackArchiveWriter` compresses a batch at a time on the job system and writes
  in path order, so its bytes stay deterministic.
  Exports never keep the runtime's signature (a release's, once signed, is Suevite's publisher's): Windows exports
  remove it (`RemoveAuthenticodeSignature`, a pure byte function) before resources are written, and macOS exports are
  signed ad hoc (`/usr/bin/codesign`, which also drops the hardened runtime whose library validation would refuse the
  bundled Vulkan libraries). macOS exports take the Vulkan libraries next to the runtime first (the tools archive's) and
  warn when one lacks an architecture of the runtime (`MachOArchitectures`). Developers sign with
  `scripts/sign-macos.sh` (a bundle or a folder of loose code) or `scripts/sign-windows.py` (signtool). macOS builds
  target macOS 13.3 by default (`CMAKE_OSX_DEPLOYMENT_TARGET`, set in the top-level `CMakeLists.txt` before `project()`,
  stated in exported `Info.plist`s). Tags run `.github/workflows/release.yml` (`scripts/package_release.py`, the signing
  scripts): macOS universal (arm64 + x86_64, Jolt's x86-64 half at SSE4.2, with the loader and MoltenVK from
  `scripts/ci-universal-vulkan.sh`, every shipped Mach-O checked for both and the x86-64 half started under Rosetta),
  macOS signed ad hoc or with a Developer ID, Windows signed when its secrets are set. See `Docs/Shipping.md`.
- **Editor file dialogs.** Path prompts add native pickers (`Suevite-Editor/Source/FileDialogs`, nativefiledialog-extended,
  editor only). Linux uses the XDG portal and needs D-Bus development files at build time; without them the editor
  builds with typed paths only, and a picker that fails at runtime leaves the typed path usable.
- **Network sessions.** `NetworkSystem` (owned by `Scene`, `Scene::StartNetwork`, ended with Play) is an authoritative
  host or a client over a `NetTransport`: `EnetTransport` (UDP, IPv4) or `SimulatedNetwork` (in-process, seeded, driven by
  `Advance`, which the unit tests use). It receives before scripts (outside the destruction deferral, so a client's own
  networked entities, removed when the host accepts it, are gone before the host's spawns arrive) and sends after the last
  system at the project's `Network.TickRate`. `NetworkedComponent` marks what replicates; `ComponentInfo::ReplicatedFields`
  (top-level, never asset fields) is what updates after the spawn, which carries the tree (non-networked descendants are
  copied once) as scene records with the host's UUIDs (`SceneSerializer::CreateEntityTreeWithIds`, asset paths kept inside
  the project); a spawn of an entity the client has is that entity (it takes the replicated fields, parent and replicated
  components, gains the spawn's descendants it lacks, and keeps the rest). Values travel as `NetValue` (binary registry JSON) and
  land through `ComponentRegistry`. `ReplicationSender` is pure bookkeeping per connection and direction: each message
  carries what differs from the last acknowledged value or what an unacknowledged message carried differently, so once a
  message is applied only records that waited for the budget are missing; despawns repeat until acknowledged even if the
  entity is back; priority accumulators and a token-bucket budget share `MaxBytesPerSecond`. Decoders and senders share
  `NetProtocol::CheckUpdate`/`CheckSpawn`. The handshake checks `NetProtocol::Version`, `ReplicationSchema::GetHash` (every
  field, type and enum option) and the project's Name/Version; every end has a `NetDisconnectReason`. Owner-authority
  entities take their owner's fields (checked on the host; the owner still hears component additions and removals); peers
  drive dynamic bodies and character controllers they do not decide kinematically (`PhysicsWorld::SetDrivenExternally`, an
  override the component never sees, in sorted order; a driven character follows its transform). Clients draw runtime UUIDs
  from a salted stream; scene loads are refused during a session. Scripts never run inside the session: `Receive` queues
  `NetworkEvent`s (connections, script messages, RPCs) that `Scene::OnUpdate` hands to `ScriptEngine::Update`, and Lua's
  `Network.Host/Connect/Disconnect` apply at the end of the frame (`Scene::RequestNetworkStart/Stop`) with transports from the
  scene's `NetTransportFactory` (UDP by default, the automation session's `SimulatedNetwork` under the CLI). Script messages
  are their own `Script` messages, never named like a connection event; RPCs call only methods a script's `Rpcs` table
  declares, checked against the sender the host stamps; a host keeps a client's as bytes and releases them at
  `MaxMessagesPerSecond`, and a client keeps them in order behind an RPC waiting for its entity. A client shows remote transforms `InterpolationDelay`
  behind the snapshots' host clock (absent fields are held as of the previous snapshot; a local edit stops a track). A
  `Predicted` character moves on its owning client from recorded `CharacterInput`s (`PhysicsWorld` input recording), which
  the host applies with `StepCharacter` (credited by its own fixed steps, clamped to `Networked.MaxInputSpeed`; a silent
  owner's character is stepped without inputs) and the client replays from the host's `CharacterState` in each snapshot. A host records networked bodies' poses per tick for `RaycastAt` (lag compensation,
  `PhysicsWorld::RaycastWithPoses`, which casts against stored poses rather than moving bodies). `AutomationSession` hosts
  in-process clients (`net.*`), stepped before the play scene, with game input muted for all but `net.focus`'s peer
  (`Input::SetGameMuted`, which, unlike focus, blocks nothing). See `Docs/Networking.md`.
- **Play mode runs a copy.** `Scene::Copy` duplicates the edit scene (same UUIDs) for play/simulate;
  stopping discards it. In the editor the game runs in the Game tab (primary camera at the project's window
  size, letterboxed; the game UI takes the pointer while the Game image is hovered and navigation while the Game
  tab has focus); the
  scene view keeps the editor camera in every mode.
- **Editor caches.** Content-browser previews are cached in `<project>/Cache/Thumbnails`, outside `Assets/`
  (never exported; new projects ignore `Cache/` in git). Editor preferences (camera speed, theme, recent projects,
  auto reload) and the window layout are per user (`Automation/EditorPreferences`, `<user data>/SueviteEditor/`).
- **One file watcher.** `AutomationSession` owns a polling `FileWatcher` (Core) on the active project's `Assets/`;
  `ReloadAssets` drops what changed files affect from `AssetManager` (models through `MeshSource::ExternalFiles`) and,
  while the game runs, hot reloads scripts (`ScriptEngine::ReloadScripts`: instances keep their fields, then
  `OnReload`; Play only). The editor scans on a worker thread and applies the results each frame on the main thread
  (while autoReload is on); agents call `asset.refresh`; files the session writes itself (`OnFileWritten`) are
  acknowledged and never reported.
- **Stopping scripts.** The project's `ScriptInstructionLimit` bounds one call into Lua (`ScriptCallBudget`), by a count hook
  that coroutines inherit and that raises only inside a `ScriptOwnerScope`, so C++ reaches a script's code through a scope around
  a protected call: reading a table a script controls takes `ScriptOwnerScope::Index`, or raw access (metamethods, which a plain
  read runs unprotected, would hang the host or abort it), and globals come from the registry (`ToStringRegistryKey`). A call that
  ran out has failed even if it caught the error, so each site asks `ScriptOwnerScope::Failed`, not `result.valid()`, and fails
  what it ran in place: there is no queue of stops. What the spent call would still have started waits (`IsSpent`, `Pending`).
  A count hook slows Lua whatever its count (up to 2.7 times in tight code), so the runtime turns it off
  (`ScriptEngine::DisableInstructionLimit`); the editor and the CLI keep it. It counts instructions, not time, as a watchdog
  thread would need `lua_sethook` from another thread, could not see a script's own coroutines and would count blocking bindings.
  `sol::lib::debug` stays closed: `debug.sethook` would remove it.
- **Input: host reads vs game reads.** `Input` holds every event (editor shortcuts and camera read it); the game
  (Lua's `Input`, input actions) reads `GameInput`, which sees only what the host routes to it: `Input::SetGameFocus`
  (keyboard, gamepads) and `SetGamePointer` (mouse), the same flags as `GameUI`'s navigation and pointer (the editor
  follows its Game view; runtime and headless route everything). Lua mouse coordinates are game-view units
  (`GameUI::ToGamePosition`: the editor maps to the game resolution). Input actions are the project's
  `Input.binput` (`InputActionMap`, `ProjectConfig::InputActions`, `project.set inputActions`); a play session reads
  a copy in `Scene` that Lua may rebind until play stops. `Input::SetCursorMode` only stores the game's request;
  the runtime and the editor's Game view apply it. The runtime sets the game's view (its window) before scripts run
  and every frame. The editor sets geometry, resolution and routing before every scene update and as Play starts
  (`AutomationSession::BeforeRuntimeStart`), and calls `AutomationSession::RecordViewChange` (as `play.step` does)
  so replays see routing changes; a recording begun before play marks play's start (`playStart`).
- **Gameplay services live in the ScriptEngine.** Timers and coroutines (`ScriptTasks`) and events
  (`ScriptEvents`) belong to the script instance that created them and end with it; `Storage` save data
  (`Project/SaveData`) goes to the per-user data directory (`Platform::GetUserDataDirectory`, overridden by
  `SUEVITE_USER_DATA_DIR`, which tests set so they never touch the real one). `Scene.Load` switches scenes
  in place at the end of the frame (`Scene::RequestLoad`), so the Lua state and persistent entities
  survive.
- **Automation first.** `CommandRegistry` (Automation/BuiltinCommands.cpp) is the API for tools and AI
  agents. The editor performs its edits through the same commands, so the GUI cannot do anything the
  API cannot. `AutomationServer` closes a connection whose first non-blank frame opens no JSON object or array, before a handler
  sees it, so an HTTP request from a web page runs nothing, and one that does not first send the editor's access token (`AutomationToken`: new at each start, in a file only the user can read, published once the port listens and before a client is served; never optional, never logged). Edit-mode scene mutations must call `AutomationSession::MarkDirty` (or `MarkEdited` in
  built-in commands); its revision counter tells editor history which commands need capture, including
  partial edits before a failure. Commands that save/replace edit state or start/restart Play declare
  `CommandPolicy::EditBoundary`; undo/redo/transaction commands declare `HistoryControl`. Hosts:
  `suevite` CLI (headless) and the editor's TCP server (127.0.0.1:7420, adds
  `editor.*` commands and screenshots). Docs: Docs/AutomationCommands.md (generated), Docs/MCP.md (agent setup/protocol). CommandInfo declares
  InputSchema: validation, help and MCP tool definitions share it, and `ImageResults`, the result fields naming images it wrote, which MCP attaches (never an image written after the reply); editor TCP clients can use MCP too.
  `AutomationEventHub` (created by the session, shared with TCP connections, thread-safe) feeds `events.*`: the session's `SceneEventListener` on the
  play copy reports contacts, animation events and script errors, a `LogHistory` listener log lines; legacy TCP connections stream
  their subscriptions (`AutomationServer::ClientHandler::TakePending`). Agent checks: `scene.snapshot`/`scene.diff`
  (`Scene/SceneDiff`), `assert.*`, `render.compare`.
- **CPU jobs and streaming.** `Core/JobSystem` is the shared work-stealing pool, including Jolt physics.
  Cache APIs stay on the main thread; asset workers capture project context and publish isolated results
  through `AssetManager::PublishCompleted`. Blocking getters join requests. Interactive renderers opt into
  streaming; captures keep blocking loads. `SUEVITE_PROFILE` enables Tracy outside Dist. `memory.stats`
  reports logical asset payload, GPU buffer and Lua heap charges (see Docs/Rendering.md).
- **Throughput.** Opaque/masked geometry batches by shared mesh/range, texture bindings and pipeline flags.
  Draw records keep each instance's transforms, material index, pick token, skin offset/count and previous-state record index; vertex
  shaders address `DrawIndex + gl_InstanceIndex` with `startInstanceLocation = 0`. Batch discovery order is
  deterministic; grouping can change exact coplanar opaque depth-tie winners. Blended draws keep their
  stable back-to-front order. Camera and each shadow frustum filter batches independently. Skin culling
  uses per-submesh joint influence bounds built by `AddSubmesh`; assets/topology stay immutable after
  publication. Animation control, clocks, events, root motion and asset resolution stay on the main thread;
  large sets of due poses run as disjoint playback jobs joined before physics. `LODDistance`/`LODInterval`
  opt into pose throttling from the primary camera while gameplay clocks and late solvers run at full rate.
  Per-update model/graph resolution and per-render static-mesh resolution do not retain caches across calls.
- **Occlusion culling.** `SceneMeshes` gathers what a frame draws and what is in view before `SceneRenderer` picks lights, and
  `OcclusionBuffer` (headless) hides meshes, lights and sun shadow casters behind the largest opaque meshes. The picture must
  stay the same to the pixel (`OcclusionGPU`): an occluder must be drawn exactly as rasterized (same index range, transform,
  jittered projection and culled faces, uploaded, no alpha test), so a new way for a mesh to have holes, move in the vertex shader or
  be skipped must return `nullopt` from the opaque query. Opaque batches are ordered by content (`setTextures` names), never by
  address or first appearance, since the last of two surfaces at equal depth wins. What is in view but hidden still requests
  its textures (`touchTextures`).
- **Releasing assets.** `Scene.Load` of another scene starts an `AssetManager::MarkRequests` mark, and `AssetReleaseDelay` later
  `AssetManager::ReleaseUnused` drops what neither the scene's components name (`ComponentInfo::CollectAssets`: the field lists
  again, with a `FieldReader` that only gathers) nor anyone requested since. So a system that uses an asset no component names
  must request it by key each frame or hold its `Ref`, and a host with other live scenes adds theirs through
  `Scene::SetAssetKeeper` (the session: the edit scene, a scene waiting for prefab editing, network clients).
- **GPU memory.** `GpuMemory` (one per `GraphicsDevice`, `GetMemory`) places the meshes and textures `RenderResources` uploads in
  shared nvrhi heaps through virtual resources (textures and buffers apart, `Core/RangeAllocator`). It holds a reference to each
  resource, and `Collect`, which `Present` calls after nvrhi's garbage collection, frees a range once that is the only one left,
  so whatever still holds a handle (a binding set, a command list) keeps the memory. nvrhi picks a heap's memory type without
  asking, hence `GpuMemorySource::CanShareHeap`. Past the budget (`GraphicsSettings::GpuMemoryBudget`, else the driver's)
  `SceneRenderer::EvictPastBudget` drops copies idle for `RenderResources::IdleFrames` and the cached binding sets that hold
  them: a new cache of binding sets with asset textures must be pruned there too. A renderer made without
  `SceneRendererSpecification::Memory` neither shares heaps nor evicts.
- **Rendering in the CLI.** `render.*` there goes through `OffscreenCapture` (Renderer), which starts an offscreen device at
  the first render, so every other command still runs without a GPU. It owns an ImGui context that is current only during a
  capture: headless text measurement has its own (`UIRenderer`), and `UIFonts` caches per context. The editor's captures share
  `DrawGameUIOverlay` with it.
- **Headless core.** Everything except Renderer/ImGui/Window runs without a GPU; unit tests, the CLI and
  the feature test rely on that.

## Applications

| Binary | Purpose |
|--------|---------|
| `SueviteEditor [--project P] [--port N\|--no-server] [--gpu G]` | Editor GUI + automation server |
| `SueviteRuntime [--project P] [--scene S] [--width W --height H] [--frames N [--screenshot out.png] [--require-validation] [--fail-on-script-errors]] [--headless \| --offscreen] [--debug-view V] [--render-scale S] [--dynamic-resolution FPS] [--min-render-scale S] [--gpu G] [--no-vsync] [--stats] [--host PORT \| --connect ADDRESS[:PORT]]` | Plays the project's start scene; exported games are this binary renamed. `--headless` runs without a GPU or window (with `--host`, a dedicated server paced to the frame rate). `--frames` runs exit 1 (start/render failure), 3 (validation errors), 4 (screenshot), 5 (validation layer missing), 6 (dynamic resolution did not run), 7 (script errors, with `--fail-on-script-errors`) or 8 (a `--connect` client not connected at the end) |
| `suevite [--project P] [--scene S] [--no-save] [--gpu G] [--verbose] <command> [json] \| batch <file> \| serve \| mcp` | Automation CLI without a window; only `render.*` touches the GPU |
| `SueviteTests` | Unit tests |

## Building and testing

```bash
scripts/build.sh            # Debug build into build/
scripts/build.sh Release    # build-release/
scripts/test.sh             # build + ctest (unit tests, format check, ...)
./build/bin/SueviteTests    # run unit tests directly; add -tc="*name*" to filter
```

- Requirements: CMake ≥ 3.25, Ninja, a C++20 compiler, `glslc` (Vulkan SDK or shaderc), a Vulkan 1.3
  runtime (MoltenVK on macOS). All third-party code is fetched by CMake at pinned versions.
- Build configurations: `Debug` (asserts, validation), `Release` (optimized, asserts on),
  `Dist` (shipping: no asserts — defines `SV_DIST`).
- Warnings are errors (`SUEVITE_WARNINGS_AS_ERRORS=ON`). Do not disable warnings to make code compile.
- CI also runs ASan+UBSan (`-DSUEVITE_SANITIZE="address;undefined"`), clang-tidy (`scripts/clang_tidy.py`, three shards;
  checks in `.clang-tidy`), a coverage report (`scripts/coverage.sh`, on pushes to `main` and manual runs) and libFuzzer
  targets for every untrusted input (`scripts/fuzz.sh`, `Tests/Fuzz/`, `FUZZ_JOBS` targets at a time; nightly long
  runs). Parse untrusted JSON with `ParseJson` and read floats with `JsonToFloat` (`Suevite/Core/JsonUtils.h`). Tests carry ctest labels
  (`unit`, `integration`, `gpu`, `format`, `benchmark`) for `ctest -L/-LE`. Details: the suevite-build-test skill.
- CI compiles through ccache (sccache on Windows; Debug objects then embed debug information, `/Z7`) set by the
  `CMAKE_<LANG>_COMPILER_LAUNCHER` environment variables, and takes dependency sources from `SUEVITE_DEPS_SOURCE_DIR`
  (`cmake/DependencySources.cmake`): a directory that `scripts/ci-fetch-deps.sh` fills and stamps with the hash of
  `cmake/Dependencies.cmake`. A directory without that stamp (another tree's `build/_deps` included) is ignored; locally,
  one fetch into a shared directory lets worktrees reuse the sources. `scripts/ci-check-caches.sh` fails a CI job whose
  build tree does not use either cache. Every CI job that builds Suevite sets up its runner through
  `.github/actions/setup-suevite` (packages, Windows toolchain, dependency sources); see `Docs/CI.md`.
- **macOS + Homebrew:** Homebrew's validation layer manifest names its library without a path, so non-Dist
  builds point `VK_ADD_LAYER_PATH` at a copy with the absolute path (`Renderer/ValidationLayerManifest`; prefixes
  `$HOMEBREW_PREFIX`, `/opt/homebrew`, `/usr/local`); no
  `DYLD_FALLBACK_LIBRARY_PATH` is needed. Check the log for `validation enabled` when testing rendering changes.

## Code style (Hazel conventions)

Formatting is enforced by `.clang-format` (tabs, Allman braces for classes/functions/control flow,
namespace braces on the same line, namespace contents indented). Run `scripts/format.sh` before every
commit; the `CodeFormat` test fails on unformatted code. CI's `format` job checks with a pinned clang-format
(`CLANG_FORMAT_VERSION` in `.github/workflows/ci.yml`). Other major versions format some code differently, so
`scripts/format.sh` (which uses `CLANG_FORMAT`, else the clang-format on `PATH`) and the configure that registers
`CodeFormat` warn, saying how to install the pinned one, when theirs is another major. Bumping the pin reformats the
tree in the same change.

Naming:

| Kind | Style | Example |
|------|-------|---------|
| Classes, structs, enums, namespaces, functions, member functions | PascalCase | `class SceneRenderer`, `void OnUpdate()` |
| Source files | PascalCase, named after the main type | `SceneRenderer.h/.cpp` |
| Local variables and parameters | camelCase | `float deltaTime` |
| Private/protected member variables | `m_` + PascalCase | `m_FrameIndex` |
| Static variables (class or file scope) | `s_` + PascalCase | `s_Instance` |
| Public struct data members (plain data, specs, components) | PascalCase, no prefix | `TransformComponent::Translation` |
| Enum values (`enum class`) | PascalCase | `LogLevel::Warn` |
| Macros | `SV_` + UPPER_SNAKE | `SV_CORE_ASSERT` |
| Compile-time constants | PascalCase | `constexpr uint32_t MaxLights = 16;` |

Other rules:

- `#pragma once` in every header. Include order: own header first (in .cpp), then `Suevite/...`
  headers, then third-party, then standard library, separated by blank lines.
- Engine includes use the full path from `Suevite/Source`: `#include "Suevite/Core/Log.h"`.
- Text is UTF-8 everywhere (asset keys, JSON, Lua, command-line arguments through `Platform::GetProcessArguments`).
  Convert text to paths only with `FileSystem::PathFromUtf8` (or `Project::ResolvePath`'s text overload) and back with
  `PathToUtf8`/`PathToGenericUtf8` (none of them throws), and use `Platform::Utf8ToWide`/`WideToUtf8` for other wide
  Windows APIs. On Windows `std::filesystem::path(std::string)` reads the ANSI code page, `path::string()` throws for names
  outside it, and narrow C APIs (`fopen`, `LoadLibraryA`, miniaudio's narrow file and VFS entry points) cannot open such
  names: read through `FileSystem`, or pass `path.c_str()` to the wide variant. Text from a `std::error_code` or a Win32
  code comes from `Platform::GetErrorMessage` or `FileSystem::DescribeError` (`FormatMessageA` and MSVC's
  `std::error_code::message()` are ANSI; a Core test fails on a raw `.message()` call). A directory scan whose entries
  become text keys calls `FileSystem::SkipNonUtf8Entry` (a flat scan, `RecordNonUtf8Entry`) first and reports what it
  skipped: such a name cannot be an asset key, since on Windows an NTFS name with unpaired surrogates has no text that leads
  back to the file, and elsewhere a name that is not UTF-8 cannot pass through JSON. Skipping is not a failure: one odd name
  must not stop a scan, and folder exports still copy such files byte for byte. `FileSystem::DescribePath` text is for
  messages: it names no file.
- Ownership: `Scope<T>` (unique) / `Ref<T>` (shared) from `Suevite/Core/Base.h`; raw pointers are
  non-owning. GPU objects use nvrhi handles (`nvrhi::TextureHandle`, ...).
- No exceptions across module boundaries. Fallible operations return `bool`/`std::optional`/a result
  struct and log the reason with `SV_CORE_ERROR`. Third-party exceptions (vulkan.hpp, nlohmann::json,
  sol2) are caught at the boundary that calls them.
- Asserts (`SV_CORE_ASSERT`) are for programmer errors only and vanish in Dist. Anything that can
  happen with bad user data (missing files, malformed scenes, script errors) must be handled and
  reported, never asserted.
- Logging: `SV_CORE_*` inside the engine, `SV_*` in applications/game code. Every message also lands
  in `Log::GetHistory()` (editor console, automation API).
- Comments explain *why*, not *what*. Every public class has a short comment stating its responsibility.

## Rendering conventions

- All rendering goes through nvrhi. Never call Vulkan directly outside `Renderer/GraphicsDevice.cpp`
  and `Renderer/VulkanLoader.cpp`, and never include `<vulkan/vulkan.hpp>` directly — use
  `Suevite/Renderer/VulkanHeaders.h`.
- The device requires Vulkan 1.3 (dynamic rendering, synchronization2, timeline semaphores). Stay within
  features MoltenVK supports: no geometry shaders, no tessellation, no ray tracing.
- **Shader binding convention:** every `nvrhi::BindingLayoutDesc` sets
  `bindingOffsets = ZeroBindingOffsets` (`Suevite/Renderer/ShaderUtils.h`), so GLSL
  `layout(set = S, binding = N)` equals nvrhi slot `N` for every resource type. Within one binding
  layout every slot number must be unique across resource types (a texture and a sampler cannot both
  use slot 0). A mismatch renders black without any validation error.
- **Clip space is +Y up (D3D convention), depth 0..1.** nvrhi's Vulkan backend flips the viewport, so
  projection matrices must *not* be Y-flipped, fullscreen passes map `ndc.y = 1 - 2 * uv.y`, and texture
  UV (0,0) is the top-left texel. Shadow/SSAO lookups convert with `uv = (ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5)`.
  Meshes wind counter-clockwise (front faces). Use the renderer's debug views (`--debug-view` on the
  runtime, View > Debug View in the editor) when something looks wrong.
- Binding layouts set `registerSpace = N` with `registerSpaceIsDescriptorSet = true`, so GLSL `set = N`
  matches. Push constants occupy a constant-buffer register in nvrhi: use `PushConstantSlot` in layouts that
  also contain constant buffers.
- Shaders are GLSL 450 in `Suevite/Shaders`, compiled with `glslc --target-env=vulkan1.2 -Werror`, and
  looked up by file name: `CreateEmbeddedShader(device, "ImGui.vert", nvrhi::ShaderType::Vertex)`.
- The swapchain is UNORM: the final pass writes display-referred (tonemapped, sRGB-encoded) color.

## Testing rules

- Every feature ships with unit tests in `Tests/Source/<Module>Tests.cpp`. Tests must be headless and
  deterministic (fixed timesteps, no wall-clock dependence, no network).
- ctest runs tests side by side (every test one per core in `scripts/test.sh`, GPU tests included; headless tests one
  per core in CI, whose lavapipe GPU tests run two at a time), so a test writes only into a directory of its own: unit
  tests under `SueviteTest::TempDirectory`, scripts into a fresh temporary directory or the test's build subdirectory,
  with their own `SUEVITE_USER_DATA_DIR` (the test's `ENVIRONMENT` property, or set by the script) when the run saves
  user data. Copies of a test project leave out `Saved/`, where FeatureTest and SampleTetrisReplay record their replays.
  Servers take a free port (listen on port 0, or reserve one through it); a test that must run alone gets `RUN_SERIAL`,
  and a long one a `COST` so `ctest -j` starts it first. `SueviteTests` runs as several ctest entries split by test file
  (`SueviteTests_<Shard>`, listed in `Tests/CMakeLists.txt`; the entry `SueviteTests` runs every other file, and
  `SueviteTestShards` checks each test case runs once): rebalance (move test files between entries, or add a shard) when
  any entry clearly outlasts the rest.
- New engine behaviour that is reachable from Lua or the automation API must also be exercised by the
  feature test (`Tests/Data/FeatureTest`: scene `Assets/Scenes/FeatureTest.bscene`, driver
  `Assets/Scripts/FeatureTest.lua`, run by ctest through `suevite batch FeatureTest.batch.json`). Add a
  `Check(...)` for every new API function and put every new component in the scene.
- `PhysicsDeterminism` (`Tests/Data/Determinism`) pins the state hashes of a physics-heavy scene, which
  must match on every CI platform and configuration (Debug, Release, ASan; coverage on `main`). Deliberate changes to
  physics, the runtime UUID stream, scene serialization or the component registry legitimately move them: update the expected
  hashes (see its README). An unexplained change is a determinism bug.
- GPU tests (label `gpu`) are registered by `scripts/build.sh` unless `CI` is set (CI registers them
  explicitly in its lavapipe job): they render the feature scene and fail on any validation error — and
  also when the Khronos validation layer is not installed (`--require-validation`). Install the Vulkan
  SDK (or Homebrew `vulkan-validationlayers`). `FeatureTestRender` runs `--offscreen` (no window or display
  server needed); `FeatureTestRenderWindowed` covers the swapchain path on developer machines.
- `--offscreen` renders into device-owned images instead of a window; `--gpu <index|name>` picks the
  GPU (indices and names are logged as `GPU N:` at startup; a name must match exactly one device).
- Bug fixes come with a regression test.
- Rendering changes: run the editor or runtime with validation enabled and confirm zero validation
  errors (`GraphicsDevice::GetValidationErrorCount()`).

## Documentation

- `CHANGELOG.md`, `CONTRIBUTING.md` and `SECURITY.md` are for users and contributors; `Docs/Stability.md` states what may
  break before 1.0.
- Tutorial: `Docs/GettingStarted.md`, for people who never used Suevite. The `GettingStarted` ctest runs its `bash` blocks
  and puts its `lua` blocks into the starter game; the editor steps are checked by hand when that UI changes.
- CI: `Docs/CI.md` (the workflows and their shared setup action, caches, what CI does not check).
- Networking: `Docs/Networking.md` (sessions, the handshake and disconnect reasons, replication, authority, the transport).
- Shipping: `Docs/Shipping.md` (project identity, export and platform packages, signing, the release pipeline).
- Rendering: `Docs/Rendering.md` (clustered lighting, FSR 1 settings, diagnostics and GPU tests).
- Lua API: `Docs/ScriptingAPI.md` and the LuaLS definitions `Docs/suevite.d.lua` (update both with every binding change;
  the `LuaTypeDefinitions` test checks declared names and component fields and types; signatures are kept by hand).
- `Docs/AutomationCommands.md`, `Docs/Components.md` and the component section of `Docs/suevite.d.lua` are
  generated: run `python3 scripts/generate_docs.py` after changing commands or components (the `GeneratedDocs`
  ctest fails while they are stale).
- Skills in `.claude/skills/`: build/test, code review, make-game (AI workflow), add-component,
  debug-rendering.
- `ROADMAP.md`: scope, non-goals and the prioritized list of missing features and verification work; `ROADMAP-SESSIONS.md`
  groups it into session milestones. Remove an item when it ships. `Docs/MaturityAssessment.md` is a dated snapshot.

## Commit workflow

1. `scripts/format.sh` and `scripts/test.sh` — everything green.
2. Review the diff (use the code-review skill/agent): style compliance, error handling, tests present.
3. A change that users notice gets a line in `CHANGELOG.md`, under the next version; one that breaks their projects,
   scripts or tools goes under **Breaking** there (`Docs/Stability.md` says what may break when).
4. Commit on a branch with a descriptive message (imperative mood, `Module: summary` subject line), push it and open a
   pull request against `main` (https://github.com/ahmad-luqman/Suevite). `main` is protected: it takes no direct
   pushes, and a merge needs green CI. The repository was named `AIGameEngine` until 2026-12-23; GitHub redirects the
   old address for as long as no new repository takes that name.

## Dependencies

All third-party libraries are pinned in `cmake/Dependencies.cmake` to an exact tag or commit. To
upgrade one, change the pin, rebuild from a clean build directory, and run the full test suite. After adding or
upgrading one, configure and run `python3 scripts/generate_notices.py` (`--deps <dir>` when the sources are not in
`build/_deps`): it rewrites `THIRD_PARTY_NOTICES.txt` from them (a new dependency needs an entry in the script), which the
engine embeds and every export ships (`Project/ThirdPartyNotices`). The `ThirdPartyNotices` ctest fails while the file is
stale. It cannot see code that a dependency newly borrows, or that you copy into the engine: add those to the entry, or a
new one, by hand.
Never vendor modified third-party code into the repository.
