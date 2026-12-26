# Suevite Lua Scripting API

Gameplay code is written in Lua 5.4. A script is attached to an entity with a `Script` component
(`{"Script": "Assets/Scripts/Player.lua"}`). The feature test (`Tests/Data/FeatureTest/Assets/Scripts/FeatureTest.lua`)
calls every function on this page (checking its effect wherever it can be observed headlessly) and is the
best executable reference.

**Editor support.** [`suevite.d.lua`](suevite.d.lua) declares the whole API (and every component's fields) for
[lua-language-server](https://luals.github.io/): completion, hover docs and type checks in VS Code, Neovim and other
editors. The repository's `.luarc.json` loads it; in a game project add the file to `workspace.library` and annotate a
script class with `---@class Player: SueviteScript` (new scripts from the editor's content browser start that way). The
`LuaTypeDefinitions` unit test fails when a binding is added without a declaration, and `scripts/generate_docs.py`
regenerates the component section.

## Script structure

A script file returns a *class* table. Every entity using the script gets its own instance (`self`).

```lua
local Player = {}

-- Defaults for per-entity properties. Overrides live in the Script component's "Properties" and are
-- editable in the inspector. Supported: numbers, booleans, strings, Vec2/Vec3/Vec4.
Player.Properties = { Speed = 5.0, JumpImpulse = 6.0, Name = "Hero" }

function Player:OnCreate() end                 -- see "Creation order" below
function Player:OnUpdate(dt) end               -- every frame, before physics
function Player:OnLateUpdate(dt) end           -- every frame, after physics
function Player:OnDestroy() end                -- entity destroyed, component removed, or play stopped
function Player:OnCollisionBegin(other, contact) end  -- other: Entity; contact: see below
function Player:OnCollisionEnd(other, contact) end
function Player:OnTriggerEnter(other, contact) end  -- either body is a trigger (RigidBody.IsTrigger)
function Player:OnTriggerExit(other, contact) end
function Player:OnJointBreak(other) end        -- joint exceeded BreakForce/BreakTorque; other is the far body, nil for the world
function Player:OnAnimationEvent(name, clip, layer) end  -- the entity's Animator crossed an Events marker (layer: nil for the base playback; see Skeletal animation)
function Player:OnGamepadConnected(index) end  -- a gamepad is connected (see "Input"); likewise OnGamepadDisconnected
function Player:OnReload() end                 -- the script was hot reloaded (see "Hot reload")

return Player
```

- `self.Entity` is the entity the instance belongs to; property values are fields (`self.Speed`).
  Instances also have the engine methods `self:StartCoroutine`, `self:StopCoroutine` and
  `self:StopAllCoroutines` (see "Timers and coroutines"); a class can still define its own method of the
  same name, and class inheritance through metatables keeps working.
- **Creation order:** when play starts, when a prefab is instantiated, and when a scene is loaded
  (`Scene.Load`), every new instance is created
  (with its properties) before any `OnCreate` runs, so `OnCreate` can use `GetScript()` on the others.
  A script added later on its own (`AddComponent("Script", ...)`) starts immediately. An entity destroyed
  before its `OnCreate` ran gets neither `OnCreate` nor `OnDestroy`.
- A runtime error disables only the failing instance and is reported (file:line) in the log and in
  `play.step`'s `scriptErrors`.
- `contact` in `OnCollisionBegin` is a table describing where and how hard the bodies first touched:
  `Point` (Vec3, world space, midway between the surfaces), `Normal` (Vec3, unit, pointing away from
  `other`: a body landing on the ground gets `(0, 1, 0)`) and `Impulse` (number, N·s: the estimated impulse
  that stops the bodies closing in, bounce included; 0 when they touched without closing in). When several parts of the two
  bodies touch in the same step, the strongest is reported. Use it for impact sounds, damage or "landed" checks.
- `OnTriggerEnter` gets the same table for where the bodies started to overlap (`Impulse` is 0: triggers
  push nothing). `OnCollisionEnd` and `OnTriggerExit` get where the bodies parted: `Point` midway between
  their closest points right after they separated and `Normal` pointing away from `other` (the way this
  entity left), `Impulse` 0. Their `contact` is nil when either body is gone (destroyed, or rebuilt after a
  change that cannot apply in place; see Property animation for what can) or they are already far apart (e.g. one was teleported away).
- Friction and restitution of a contact are combined from both bodies by `RigidBody.FrictionCombine` and
  `RestitutionCombine`: `Default`, `GeometricMean`, `Average`, `Min`, `Multiply` or `Max`. When the bodies
  differ, the mode later in that list wins (so `Default` defers to the other body); when both are
  `Default`, friction uses the geometric mean and restitution the larger value. `Friction` below 0 is
  treated as 0 and `Restitution` is clamped to 0..1 (with a warning). A collider with `OverrideMaterial`
  set (every collider type has it) touches with its own `Friction` and `Restitution` instead of the
  body's, combined by the body's modes: one body can have an icy runner and a grippy seat. Characters
  ignore collider materials.
- Destroying entities from any callback is safe: destruction is deferred until the current update ends.
- `require("Assets.Scripts.Lib.Util")` loads project modules; module names may use any UTF-8 characters on every
  platform. Only files inside the project load, whatever `package.path` says.
- Scripts are kept inside the game: `io`, `os`, `debug`, `dofile`, `loadfile`, `package.loadlib` and
  `package.searchpath` are not available, native modules do not load, and `load`, `require` and script files take Lua
  source only, never bytecode. Scripts and prefabs outside the project do not load. Do not change the engine's types
  (`Vec3`, `Entity` and so on): assigning to them is an error, and `getmetatable` returns `false` for them. Other assets may be named by a path
  outside the project while you develop; `project.validate` reports them.

### Hot reload

A script saved while the game runs (Play; not while simulating) is loaded again without stopping play: in the editor
as soon as the file settles on disk (View > Reload Changed Files Automatically, on by default), through automation
with `asset.write` or `asset.refresh` (which also reloads models and textures changed on disk).

- Every instance of the script moves onto the new class and **keeps its fields** (`self.Health`, counters,
  references to other entities). `Properties` the new version adds are set from the defaults or the component's
  overrides; a default that changed does not reach instances that already have the field. Then each started instance
  gets `OnReload()` (not `OnCreate`); one that had not started, or whose `OnCreate` raised an error, gets `OnCreate`.
  An instance whose metatable the script replaced itself (`setmetatable(self, ...)`) is left as it is.
- A changed module (`require`) is loaded again together with the modules that required it, and every script loads
  again so they pick up the new version; other modules keep their state. A module whose new version does not load
  keeps its previous one (cached, and what its top level started keeps running). Saving a module whose `require`
  failed retries the scripts that failed because of it. Replacing the global `package` table does not hide modules
  from hot reload. When changed modules cannot all be identified (a `package.path` that is not text, a folder that
  cannot be read), the problem is reported once and every script loads again; a module whose file could not be checked
  loads again too, and the others keep their cached versions.
- A version that does not load (a syntax error, an error in its top-level code, no class table) is reported and a
  script that was running **keeps its previous version**; fix it (or the module that broke it) and save again. An
  instance that a runtime error disabled runs again after a successful reload of its script, and entities whose
  script failed to load get their instances (with `OnCreate`) then.
- The script's top-level code runs again. Timers and event handlers it started (`Events.On` at the top level) end
  with the old version, so they never pile up; those a module's top level started belong to the module and end only
  when the module itself is loaded again. A failing top-level timer or handler ends alone.
- Not carried over: module-level `local` variables start afresh, and functions instances already handed to timers,
  coroutines or event handlers keep running the old code until they are created again (`OnReload` can restart them).
  A disabled instance's timers and handlers were cancelled when it failed.
- Deleting a script leaves its running version in place until play stops.

### Scripts that never return

In the editor and the CLI, a script stuck in a loop fails with an error instead of hanging its host. One call into Lua (a
callback, a timer, a handler, one resume of a coroutine, a file's top level) may run the project's `ScriptInstructionLimit` VM
instructions, by default 2 billion, some seconds of tight Lua in Release (longer in Debug, or where the loop allocates). Past
that, or once the call has kept as many more bytes on the Lua heap (64 MiB at least), it raises an ordinary script error naming
the line it reached.

- A call that ran out has failed, even if it caught the error: `pcall` does not outlast the limit, an instance is disabled,
  and a timer, handler or coroutine ends.
- What a call nests shares its budget, so the call that ran out takes the blame. Event handlers left do not run, and scripts
  it would still have started wait for the next frame, and a budget of their own.
- Each stopped instance pays the budget once, so an endless loop in a script that 100 entities use stops the game for 100 limits.
- Instructions count rather than seconds, so the outcome is the same on every machine, and time spent in bindings does not count.
- Set the limit with `project.set scriptInstructionLimit`, from the next play (reading a script's properties uses it at once). 0
  removes it and its overhead, which depends on the script: about 5% for one moving 2,000 entities through bindings, and up to
  2.7 times for tight arithmetic, so profile with it off.
- `SueviteRuntime`, and so every exported game, never applies the limit, and can hang. That is deliberate. The limit's hook
  slows every script of a finished game to catch a mistake that playing in the editor or testing with the CLI already
  catches. A watchdog that installs the hook only once a frame overruns would have to do so from another thread, could not
  see every coroutine, and would mistake a slow computer for a stuck script. Players can close a window that stopped
  responding.

Also not limited: time inside a C function (a slow `string.find` pattern), and how much one allocates; `__gc` finalizers; and, as
Lua keeps hooks off after this error until a `pcall` restores them, the `__close` of a coroutine it ended. For the same reason
the message handler of an `xpcall` does not run for this error: `xpcall` returns it as it is. Coroutines that end within 256 instructions charge nothing themselves, so a loop of them runs
longer than the limit says, though only the loop's own count from ending.

## Math types

| Type | Construction | Members / operators |
|------|--------------|---------------------|
| `Vec2` | `Vec2()`, `Vec2(s)`, `Vec2(x, y)` | `x y`, `+ - * /` (vector or scalar), unary `-`, `==`, `Length()`, `Normalized()`, `Dot(v)` |
| `Vec3` | `Vec3()`, `Vec3(s)`, `Vec3(x, y, z)` | `x y z`, operators as Vec2, `Length() Normalized() Dot(v) Cross(v) Distance(v) Lerp(v, t)` |
| `Vec4` | `Vec4()`, `Vec4(s)`, `Vec4(x, y, z, w)` | `x y z w`, `+ - *`, `==` (colors are Vec4 RGBA) |
| `Quat` | `Quat()` (identity), `Quat(w, x, y, z)` | `w x y z`, `q * q`, `q * Vec3` (rotate), `ToEuler() Normalized() Inverse()` |

`Quat.Identity()`, `Quat.FromEuler(Vec3 radians)`, `Quat.AngleAxis(radians, axis)`,
`Quat.LookRotation(forward [, up])`, `Quat.Slerp(a, b, t)`.

`Math.Pi`, `Math.Radians(deg)`, `Math.Degrees(rad)`, `Math.Clamp(v, min, max)`, `Math.Lerp(a, b, t)`,
`Math.Sign(v)`, `Math.Seed(n)`, `Math.Random()` (in [0, 1)), `Math.Random(min, max)`, `Math.RandomInt(min, max)`.
Random numbers are deterministic: each play session starts from the project's `RandomSeed`
(`project.set randomSeed`, applied from the next play; `project.info` shows it, by default 9067031) and
produces the same sequence on every platform. Lua's `math.random`/`math.randomseed` use the same generator
(standard Lua seeds them from the clock), so replays and automated tests reproduce exactly.
`math.randomseed(n)` and `Math.Seed(n)` take an integer or an integral float (seeds are 32-bit: negative
integers and integers of 2^32 and up use their low 32 bits); `math.randomseed()` (or `nil`) returns to the
seed the session started with. Replays store that seed, and `replay.run` refuses to run with a different one.

Physics is deterministic across platforms too: the same scene and inputs reach the same state (and
`scene.hash`) on Windows, Linux and macOS, in Debug and Release (`Tests/Data/Determinism` checks it on
every CI run). That holds as long as nothing feeding the state goes through the platform's math library,
whose trigonometric and exponential functions can differ in the last bit between platforms:
- Lua's `math.sin`/`cos`/`tan`/`asin`/`acos`/`atan`/`exp`/`log` and `^`;
- Euler angles in either direction: `e.EulerAngles`, `Quat.FromEuler`, `Quat.ToEuler`,
  `SetComponent("Transform", { Rotation = ... })`, and scene files whose rotations are not all zero;
- `Quat.AngleAxis`, `Quat.Slerp`, `GetJointRotation()`, and six-DOF `Position` motors on rotation axes
  (their target is an Euler orientation).

`Math.Radians` and `Math.Degrees` are plain multiplications, and physics-produced motion is portable.
Entities created during Play or Simulate (including prefab instances and duplicates) use a dedicated
UUID stream seeded from the session's `RandomSeed`. The same starting scene, seed and creation sequence
produce the same IDs, making UUID-ordered joint removal, ignored-pair activation, contact callbacks and
pending script creation reproducible. Lua and particle random draws do not consume this stream.
`Scene.Load` continues it; a new session resets it. Zero, live IDs and non-generated IDs reserved during
the session (authored, explicitly assigned, loaded, or present at session start) are skipped. Reservations
constrain the generator only and are released on stop. Generated IDs are not retained after destruction,
so an extremely unlikely repeated random value could reuse a retired generated ID without growing memory
for every spawn. Entities loaded from a scene keep their saved IDs; prefab instances receive new ones
from the stream. Explicitly loaded IDs can reuse retired IDs. Edit-mode creation still uses random IDs.

## Entity

Entity handles store an ID and stay safe to hold: using a destroyed entity raises an error
(`entity N no longer exists`); check with `e:IsValid()`.

| Member | Description |
|--------|-------------|
| `e.ID` (read-only), `e.Name` | Unique 64-bit ID, display name |
| `e:IsValid()` | Entity still exists |
| `e.Translation`, `e.Rotation` (Quat), `e.EulerAngles` (Vec3 radians), `e.Scale` | Local transform (relative to parent) |
| `e.WorldPosition` | World-space position (get/set) |
| `e:GetForward()`, `e:GetRight()`, `e:GetUp()` | World-space axes (forward is -Z) |
| `e:LookAt(target [, up])` | Rotate to face a world position |
| `e:HasComponent(name)` | e.g. `"RigidBody"` |
| `e:AddComponent(name [, table])` | Add with optional field values |
| `e:GetComponent(name)` | Snapshot table of all fields (nil if missing) |
| `e:SetComponent(name, table)` | Set the given fields (others unchanged); invalid fields raise errors |
| `e:RemoveComponent(name)` | Remove (Tag/Transform cannot be removed) |
| `e:GetParent()`, `e:SetParent(parent or nil)`, `e:GetChildren()`, `e:FindChild(name)` | Hierarchy (SetParent keeps the world transform) |
| `e:AddForce(v)`, `e:AddImpulse(v)`, `e:AddTorque(v)` | Physics (dynamic bodies) |
| `e:SetLinearVelocity(v)`, `e:GetLinearVelocity()`, `e:SetAngularVelocity(v)`, `e:GetAngularVelocity()` | Physics velocities (`GetLinearVelocity` also reports how fast a character moved in the last step) |
| `e:IsSleeping()` | Whether the body is asleep (see `RigidBody.AllowSleeping` below); false for static bodies, nil for entities without a body |
| `e:Move(velocity)` | Walk a CharacterController with this velocity (m/s) until the next call; an upward part jumps from the ground (see Character controllers). Errors without a CharacterController |
| `e:IsGrounded()` | The character stands on ground no steeper than its `SlopeLimit` (false without a character) |
| `e:GetGroundNormal()` | Normal of the ground the character touches (walkable or too steep); nil in the air or without a character |
| `e:GetJointPosition()` | Hinge angle (degrees) or slider offset (meters) of the Joint this entity holds, from its rest pose; nil otherwise |
| `e:GetJointRotation()` | Rotation (Euler degrees, like `Rotation`) of a cone or six-DOF Joint this entity holds, in the joint frame from its rest pose; nil otherwise |
| `e:ActivateRagdoll([impulse])`, `e:RecoverRagdoll(clip, seconds)`, `e:IsRagdollActive()`, `e:SetRagdollMotorStrength(strength, [seconds])`, `e:GetRagdollMotorStrength()`, `e:IsRagdollBalanced()` | Passive or powered skeleton physics, active balance and get-up recovery; see Ragdolls |
| `e:HasJoint()` | Whether the Joint this entity holds is a live constraint (false before both bodies exist, when it is invalid, and after it broke) |
| `e:PlayAudio()`, `e:StopAudio()`, `e:IsAudioPlaying()` | The entity's AudioSource |
| `e:GetAudioDopplerPitch()` | The Doppler pitch factor of the AudioSource from the last update (the shift its next mix applies): 1 = unshifted, also while it is not playing or for a non-spatial source |
| `e:GetAudioOcclusion()` | How occluded the AudioSource is now: 0 to its `Occlusion`; 0 while it is not playing |
| `e:PlayParticles()`, `e:StopParticles([clear])`, `e:EmitParticles(count)` | The entity's ParticleEmitter (see Particles; `clear` is a boolean). Errors without a ParticleEmitter |
| `e:IsEmittingParticles()`, `e:GetParticleCount()` | Whether the ParticleEmitter is playing, and its live particles (false/0 without one) |
| `e:ControlPropertyAnimation(action, [time])`, `e:GetPropertyAnimationStatus()` | Property timeline controls and status; see Property animation |
| `e:PlayAnimation([clip])`, `e:CrossFadeAnimation(clip, seconds)`, `e:BlendAnimations(first, second, weight)` | Animator playback and transitions; see Skeletal animation |
| `e:PauseAnimation([paused])`, `e:StopAnimation()`, `e:SetAnimationTime(seconds)` | Animator pause, stop and seek |
| `e:GetAnimationClips()`, `e:GetAnimationTime()`, `e:GetAnimationDuration()`, `e:IsAnimationPlaying()` | Animator queries |
| `e:PlayBlendSpace(space, x, [y], [fadeSeconds])`, `e:SetBlendSpaceParameter(x, [y])`, `e:GetBlendSpaceWeights()` | Animator blend spaces; see Blend spaces |
| `e:GetBoneTransform(joint)` | World position (Vec3), rotation (Quat) and scale (Vec3) of a joint of the Animator's current pose, or nil; see Bones |
| `e:PlayAnimationLayer(layer, [clip])`, `e:SetAnimationLayerWeight(layer, weight, [seconds])`, `e:GetAnimationLayerWeight(layer)`, `e:GetAnimationLayerState(layer)`, `e:SetAnimationLayerParameter(layer, name, value)`, `e:SetAnimationLayerTrigger(layer, name)` | Animator layers; see Animation layers |
| `e:SetIKTarget(chain, position, [rotation])`, `e:SetIKTarget(chain, entity, [matchRotation])`, `e:ClearIKTarget(chain)`, `e:SetIKWeight(chain, weight, [seconds])`, `e:GetIKWeight(chain)`, `e:IsIKFootLocked(chain)` | InverseKinematics chains; see Inverse kinematics |
| `e:SetMorphWeight(target, weight, [seconds])`, `e:GetMorphWeight(target)`, `e:ClearMorphWeight([target])`, `e:GetMorphTargets()` | Animator morph targets (blend shapes); see Morph targets |
| `e:ResetSpringBones()` | Puts the SpringBone chains back on the animated pose, at rest, on the next update; see Spring bones |
| `e:GetScript()` | The entity's script instance (call its functions, read its fields) |
| `e:Destroy()` | Destroy at the end of the frame (with children) |

Material overrides support `Clearcoat`, `ClearcoatRoughness`, `Transmission` (all 0..1),
`ClearcoatMap`, `ClearcoatRoughnessMap`, `ClearcoatNormalMap`, `TransmissionMap`, and shared UV0
`UVOffset` / `UVScale` / `UVRotation` (radians). These are ordinary `GetComponent` / `SetComponent`
fields. Transmission reveals the existing background through the transparent pass while retaining
reflection; refraction and volume absorption are not modeled. See [AssetPipeline.md](AssetPipeline.md).

`Material` names a material asset instead: a `.bmaterial` file or a model's imported material
(`e:SetComponent("Material", { Material = "Assets/Materials/Brick.bmaterial" })`, or
`"Assets/Models/Ship.glb#material/0"`). It replaces the inline fields while set (they remain the fallback while the
asset has not loaded or when it cannot); `""` returns to the inline fields. Other paths are rejected. See
[AssetPipeline.md](AssetPipeline.md#material-assets).

Component names and fields are listed by `suevite component.types` (and in Docs/Components.md).
Vectors in component tables are arrays (`{1, 2, 3}`); rotations are Euler degrees.

## Scene

`Scene.CreateEntity([name])`, `Scene.FindEntityByName(name)`, `Scene.FindEntitiesByName(name)`,
`Scene.GetEntityByID(id)`, `Scene.GetEntitiesWith(componentName)`, `Scene.Destroy(entity)`,
`Scene.Instantiate(prefabPath [, position [, parent]])` (scripts in the prefab start immediately),
`Scene.GetPrimaryCamera()`, `Scene.GetEntityCount()`, `Scene.GetName()`, `Scene.GetPath()` (the scene file
it was loaded from or last saved to: project-relative inside the project, otherwise absolute; nil for a
scene never loaded from or saved to a file).

An instance's root carries the `Prefab` component. `Prefab.Members` maps the prefab's entity IDs (decimal string
keys) to the instance's entities (integer values, negative for UUIDs of 2^63 and above; `SetComponent` accepts them
back). `Baseline`
belongs to edit-time prefab merging (the `prefab.*` automation commands and the editor), so instances created during
Play have an empty one: existing instances in a running game never merge prefab edits, while instances created later
read the file as it is then. Prefab files need unique nonzero entity IDs and a single root listed first.

A prefab may hold instances of other prefabs, and a variant inherits one (`prefab.variant`). Spawning reads each file
they name, so a spawn costs what the whole tree costs. The instance is flat: the root's `Members` lists every entity,
and a nested instance's root carries a `Prefab` component with `Prefab` alone, which says what it is an instance of.
What reading finds (see `prefab.info`) is logged once per prefab in each scene, not raised. A variant's root starts where
its base's does unless `position` is given.

### Switching scenes

`Scene.Load(path)` replaces the playing scene with the scene file `path` (a project-relative `.bscene`
inside the project; absolute paths and `..` escapes are rejected) at the **end of the current frame**:

1. Every entity that is not persistent is destroyed (its `OnDestroy` runs). Entities that `OnDestroy`
   spawns are destroyed too; if they keep spawning more, the survivors are kept after 8 passes and a
   script error names them.
2. The file's settings (renderer, physics) replace the old ones; settings the file leaves out take their
   defaults (the debug view, a viewing aid, stays).
3. The file's entities start as on play start: physics bodies exist first, `PlayOnStart` audio and
   particles start, and every new script instance exists before any `OnCreate` runs. A script that fails
   to load is reported; the others still start.

The file is read and checked right away, so a missing or invalid file raises an error from `Scene.Load`
and nothing changes. Calling it again in the same frame replaces the earlier request; calling it while a
load is applied (from `OnDestroy` or the new scene's `OnCreate`, e.g. a splash screen moving on) loads at
the end of the next frame. Elapsed time (`Time.GetElapsed`) and the frame count keep running, and the Lua
state is the same: globals, `Storage`, everything owned by persistent entities, and the play session's own
timers and handlers (from console or top-level script code) carry over. Loading the current scene's file again restarts it.

About a second after a load of another scene, the models, textures, materials and animation files that only earlier scenes
used leave memory. What stays is what a component in the scene names and what was asked for since the load, such as an
image a script draws with `UI.Image`. Restarting the same scene releases nothing. A released asset loads again when it is
next needed, so a prefab that scripts spawn in every level may appear a moment late the first time; to keep its assets
loaded, name them in the components of a persistent entity, such as a copy placed where no camera looks.

`Scene.DontDestroyOnLoad(entity)` keeps a **root** entity and its whole tree (anything else is an error)
through every load for the rest of the play session; its instance keeps its fields, timers, coroutines and
event handlers. If it is later parented under an entity that is not persistent, a load first moves it back
to the root (keeping its place in the world). An entity of the loaded file whose ID is already present
(typically the same manager placed in every level, so each level also plays on its own) is skipped
together with its children in the file, so there is only ever one. Stopping play (or the editor's Stop
button) returns to the scene play started from.

```lua
function GameManager:OnCreate()
	Scene.DontDestroyOnLoad(self.Entity)
	Events.On("LevelComplete", function(next) Scene.Load(next) end)
end
```

## Timers and coroutines

```lua
function Bomb:OnCreate()
	self.Fuse = Timer.After(3, function() self:Explode() end)         -- once, after 3 s
	Timer.Every(0.5, function(timer) self:Blink() end, 6)             -- every 0.5 s, 6 times
	self:StartCoroutine(function(height)
		self.Entity.Translation = Vec3(0, height, 0)
		Wait(1.5)                                                     -- seconds
		WaitFrames(2)                                                 -- frames
		Log.Info("landed")
	end, 10)
end
function Bomb:Defuse() self.Fuse:Cancel() end
```

- `Timer.After(seconds, fn)` (`seconds` >= 0) calls `fn(handle)` once; `Timer.Every(seconds, fn [, count])`
  calls it every `seconds` (> 0), `count` times or until cancelled. Both return a `TaskHandle`.
- `self:StartCoroutine(fn, ...)` runs `fn(...)` as a coroutine **right away, up to its first wait**, and
  returns a `TaskHandle`. An error before that first wait is raised from `StartCoroutine`. Inside it,
  `Wait(seconds)` (>= 0) and `WaitFrames(n)` (an integer >= 1) suspend it, and a plain `coroutine.yield()`
  waits one frame. They only work in a coroutine started this way (not in one made with `coroutine.create`
  or `coroutine.wrap`, and not in a function the engine calls from C, such as an event handler). A
  coroutine may start others.
- `handle:Cancel()` stops a timer or coroutine (returns whether it was still active); `handle:IsActive()`.
  `self:StopCoroutine(handle)` stops one of this instance's coroutines and returns whether it was still
  active (an error for an active timer or another instance's active coroutine, which `handle:Cancel()`
  stops); `self:StopAllCoroutines()` stops the instance's
  coroutines but not its timers. A coroutine that stops itself ends at its next wait. To-be-closed
  variables of a stopped coroutine are not closed (those of a coroutine that fails are).
- Time is game time: nothing runs while the scene is paused. Due timers and coroutines run once per frame
  after every `OnUpdate` (before physics), in the order they were created, and always at the earliest on
  the next frame (a 0 s delay waits one frame). A repeating timer fires at most once per frame; periods
  missed in one long frame are skipped.
- **Ownership:** a timer or event handler belongs to the instance whose callback is running when it is
  created (any of its callbacks, timers, coroutines or handlers). Calling another instance's method does
  not change that: a timer created in `other:Arm()` called from your `OnUpdate` is yours. A coroutine
  belongs to the instance it was started on. Whatever an instance owns ends when that instance is
  destroyed (or its Script removed) and when it fails: an error in a timer, coroutine or handler is
  reported like any script error (naming the owner) and disables its instance. Creating one from
  `OnDestroy` (it could never run) raises an error. Timers and handlers created by console code
  (`lua.exec`, the editor console) or by a script file's top-level code belong to the play session; a
  failing one is cancelled. Play stopping ends them all.

## Events

```lua
self.OnHit = Events.On("PlayerHit", function(damage, source) self.Health = self.Health - damage end)
Events.Once("LevelLoaded", function(name) Log.Info("entered " .. name) end)
Events.Emit("PlayerHit", 10, self.Entity)   -- returns how many handlers were called
self.OnHit:Cancel()
```

- `Events.On(name, fn)` / `Events.Once(name, fn)` subscribe (a `Once` handler ends before its first call)
  and return an `EventHandle` with `Cancel()` and `IsActive()`. Names are non-empty strings; any values
  can be passed (they are not copied).
- `Events.Emit(name, ...)` is synchronous: the handlers subscribed when it starts run in subscription
  order before it returns, and it returns how many were called. Handlers subscribed during an emit wait
  for the next one; handlers cancelled before their turn are skipped, as are handlers of an instance that
  is being destroyed or has failed. An error in a handler is reported and disables the handler's instance
  without reaching the emitter, unless a handler of the emitting instance itself failed: then `Emit`
  raises an error too, so the disabled instance's callback stops there (a handler that only destroys the
  emitter is fine). Emits nested more than 32 levels deep (a handler that
  keeps re-emitting) raise an error.
- Handlers follow the ownership rules of timers above and are all cleared when play stops.

## Save data

`Storage` is a key-value store that persists between play sessions and game launches:

```lua
local best = Storage.Get("BestScore", 0)
if score > best then
	Storage.Set("BestScore", score)
	local ok, err = Storage.Save()
	if not ok then Log.Warn("could not save: " .. err) end
end
```

- `Storage.Get(key [, default])`, `Storage.Set(key, value)` (`nil` deletes), `Storage.Has(key)`,
  `Storage.Delete(key)` (returns whether it existed), `Storage.Clear()`, `Storage.GetKeys()` (sorted).
  Keys are non-empty strings. Values are numbers, strings, booleans and tables of them, stored as JSON:
  `Vec2/3/4` come back as arrays (`{x, y, z}`), a `Quat` as Euler degrees, an `Entity` as its numeric ID.
  Tables must be sequences (1..n) or have only string keys. `Get` returns a copy: changing a returned
  table changes nothing until it is `Set` again. `Set` raises an error for what could not be saved
  exactly: functions, NaN or infinite numbers, and strings (or keys) that are not valid UTF-8 text.
- Changes are kept in memory until `Storage.Save()`, which writes them atomically; `Storage.Load()`
  re-reads the file, dropping unsaved changes. Both return `true`, or `false` and the reason (also
  logged), including when there is nowhere to save (no user data directory); the other functions raise an
  error then. Unsaved changes are lost when play stops.
- The file is `SaveData.json` in a per-game directory named after the project (characters that are not
  safe in a file name become `_`, and then a short hash of the name is appended): `%APPDATA%\<Project>`
  (Windows), `~/Library/Application Support/<Project>` (macOS), `$XDG_DATA_HOME/<Project>` or
  `~/.local/share/<Project>` (Linux). The environment variable `SUEVITE_USER_DATA_DIR` replaces the
  platform directory (tests and tools use it; set to a relative path, `Storage` raises an error rather than
  falling back). Scripts never choose a path, so the file-system sandbox stays intact. The editor's play
  mode and the exported game share the file.
- The player's data is never destroyed:
  - a file that is damaged (hand-edited, truncated, larger than 16 MB) is moved to
    `SaveData.corrupt.json` (then `SaveData.corrupt.2.json`, ...) and the game continues with empty data
    (if it cannot be moved, it is left alone and `Storage.Save()` refuses to overwrite it);
  - a file written by a newer version of the game, or one that cannot be read (locked, no permission), is
    left alone, and `Storage.Save()` refuses to overwrite it until a `Storage.Load()` succeeds.

  The first `Storage` call loads the file; a problem with that load is reported as a script error, unless
  that call is `Storage.Load()`, which returns it instead.

## Input

Key names: `A`-`Z`, `D0`-`D9`, `Space`, `Enter`, `Escape`, `Tab`, `Backspace`, `Left`, `Right`, `Up`,
`Down`, `LeftShift`, `LeftControl`, `LeftAlt`, `F1`-`F12`, `KP0`-`KP9`, ... (case-insensitive).
Mouse buttons: `Left`, `Right`, `Middle`, `Button3`-`Button7`.

`Input.IsKeyDown(key)`, `Input.IsKeyPressed(key)` (this frame only), `Input.IsKeyReleased(key)`,
`Input.IsMouseButtonDown/Pressed/Released(button)`, `Input.GetMousePosition()`, `Input.GetMouseDelta()`,
`Input.GetMouseScroll()` (all Vec2).

**Coordinates.** The mouse position is in the game view: 0,0 is its top-left corner and `Input.GetViewSize()`
(Vec2) its bottom-right. In the runtime that is the window (window units, which differ from pixels on high-DPI
displays); in the editor's Game view it is the game resolution, whatever size the view is drawn at, so a script
reads the same coordinates in both. The delta is in the same units. Headless runs use a 1920x1080 view.

**What the game receives.** Scripts (and the game UI's widgets) see only the input the host gives the game. The runtime and headless runs give it everything. The editor gives it the keyboard and gamepads while
the Game view has focus, and the mouse buttons, movement and scroll while the Game view has focus and the mouse is
over its image (or the game has locked the cursor). The mouse position, gamepad connections and names (and
`OnGamepadConnected`/`OnGamepadDisconnected`) are always reported. Losing that input reads like letting go of
everything held (`IsKeyReleased` is true on that frame); a key or button held when it comes back stays up for the
game until it is let go, and the click that focuses the Game view is not the game's. This applies to automation
too: in the editor, injected keys and gamepads reach scripts only while the Game view has focus
(`editor.game_view {"focus": true}`), and injected mouse buttons, movement and scroll also need the real mouse
cursor over the Game view's image, as a real keyboard and mouse would.

**Cursor.** `Input.SetCursorMode(mode)` asks for `"Normal"` (visible), `"Hidden"` (hidden over the game, free to
leave) or `"Locked"` (hidden and held in the window: only the delta means anything, as first-person cameras want;
the platform's raw mouse motion is used where available). `Input.GetCursorMode()` returns the mode asked for. Play
starts and stops with `"Normal"` (`Scene.Load` keeps it). In the editor the mode applies while the game runs and the
Game view has focus (`"Hidden"` hides the cursor only over the Game view's image); Escape gives the cursor back to
the editor until the Game view is clicked again, and neither that Escape nor that click reaches the game (a hidden
cursor keeps Escape for the game). While the game asks for a locked cursor, the mouse position is meaningless and UI
widgets get no pointer, in every host. Headless runs change no cursor.

### Input actions

Actions name what the player does (`"Jump"`, `"MoveX"`) rather than which control does it, so controls can be
rebound without changing scripts. The project declares them in `Input.binput`, next to `Project.bproject` (edit it
in Project Settings > Input Actions, or with `project.set inputActions`; it is exported with the game):

```json
{
	"Format": "SueviteInput",
	"Version": 1,
	"Actions": [
		{ "Name": "Jump", "Type": "Button", "Bindings": [{ "Key": "Space" }, { "GamepadButton": "A" }] },
		{ "Name": "Fire", "Bindings": [{ "MouseButton": "Left" }, { "GamepadAxis": "RightTrigger" }] },
		{ "Name": "MoveX", "Type": "Axis", "Bindings": [{ "Key": "D" }, { "Key": "A", "Scale": -1 },
			{ "GamepadAxis": "LeftX", "DeadZone": 0.25 }, { "GamepadButton": "DPadRight", "Gamepad": 1 }] }
	]
}
```

- A binding names one control: `Key`, `MouseButton`, `GamepadButton` or `GamepadAxis`. Keys and buttons read 1
  while held. A gamepad axis reads its value past its `DeadZone` (0 to 0.95, default 0.2), rescaled so a stick
  pushed all the way still reads 1. `Scale` (-1 to 1, default 1) multiplies the value: `-1` makes a key the negative
  half of an axis, or a stick pushed up (-Y) press a button. `Gamepad` (0-15) reads one gamepad (local
  multiplayer); without it, every gamepad counts: for a `Button`, the one pushing it hardest; for an `Axis`, the
  stick pushed furthest either way. Control names are
  case-insensitive, like key names in scripts; `Type` is exactly `"Button"` or `"Axis"`, like component enums.
- A `Button` action (the default type) is as strong as its strongest binding, from 0 to 1 (a trigger gives
  values in between). An `Axis` action adds its bindings and clamps the sum to -1..1, so A and D held together
  cancel and a key plus the stick never pass full.
- An action is down from a strength (an axis from a magnitude) of 0.5. Pressed and released compare this frame
  with the previous one, both read through the current bindings (rebinding is not a press or a release).
- Actions read only what the game receives (see above).
- `project.validate` warns about actions without bindings and bindings that can never act (`Scale` 0, or a key or
  button with a negative `Scale` on a `Button` action).

`Input.GetAction(name)` — the value (a number); `Input.IsActionDown/Pressed/Released(name)` — booleans. An unknown
name is an error that lists the defined actions (names are case-sensitive).

Rebinding lasts for the play session (it survives `Scene.Load`) and never changes the project's file; save the
player's choices with `Storage` and apply them in `OnCreate`:

- `Input.GetActions()` — every action: `{ Name, Type, Bindings }` tables
- `Input.GetBindings(name)` — the action's bindings, as tables like the file's (`{ Key = "Space" }`)
- `Input.SetBindings(name, bindings)` — replaces them (at most 16; `{}` removes every binding); a bad binding is an
  error and changes nothing
- `Input.ResetBindings([name])` — puts back the bindings play started with, for one action or all

```lua
function Player:OnUpdate(dt)
    local move = Input.GetAction("MoveX")
    self.Entity.Translation = self.Entity.Translation + Vec3(move * self.Speed * dt, 0, 0)
    if Input.IsActionPressed("Jump") then self:Jump() end
end
```

### Gamepads

Gamepads use the standard (Xbox-style) layout; GLFW's mapping database maps PlayStation, Switch and most other
controllers onto it. Up to 16 are tracked, by index 0..15 (an integer; anything else is an error).
Buttons: `A` (bottom face button), `B`, `X`, `Y`, `LeftBumper`, `RightBumper`, `Back`, `Start`, `Guide`,
`LeftThumb`, `RightThumb`, `DPadUp`, `DPadRight`, `DPadDown`, `DPadLeft`. Axes: `LeftX`, `LeftY`, `RightX`,
`RightY` (-1..1, +Y is down, like the canvas), `LeftTrigger`, `RightTrigger` (0..1). Names are
case-insensitive; an unknown one is an error. Sticks are reported raw: apply your own dead zone (input actions apply
one). Like the keyboard, gamepads reach the game only while it has focus (see above). While the window
does not have focus, gamepads read as released; a button or stick held through a focus loss (or pressed while
unfocused) stays released until it is let go. Controllers missing from GLFW's built-in mapping database are
ignored, with a warning naming them; mappings in SDL's format in the `SDL_GAMECONTROLLERCONFIG` environment
variable are added at startup.

- `Input.GetGamepads()` — the indices of the connected gamepads (array)
- `Input.IsGamepadConnected(index)`, `Input.GetGamepadName(index)` (nil when not connected)
- `Input.IsGamepadButtonDown/Pressed/Released(index, button)`, `Input.GetGamepadAxis(index, axis)` — a
  gamepad that is not connected reads as buttons up and centered axes (`IsGamepadButtonReleased` still reports
  the buttons held when it disconnected, on that frame)

Every script instance gets `OnGamepadConnected(index)` and `OnGamepadDisconnected(index)` before `OnUpdate`, on
the first frame the scene updates after the change: gamepads already connected when play starts are announced on
the first frame, changes while the game is paused when it resumes, and a gamepad replaced at its index (unplugged
and another plugged in) as a disconnect and a connect. An instance created later (a spawned entity, a new scene)
gets `OnGamepadConnected` for every connected gamepad right after its `OnCreate`. Headless runs have no devices: the
automation command `input.gamepad` injects one (tests and replays use it; a replay sees only the gamepads it
injects).

## Physics

`Physics.GetGravity()`, `Physics.SetGravity(v)` (a non-finite `v` is an error), and `Physics.GetLayers()` (the layer
names the running world uses, in order: the project's, read when play started).

### Layers and continuous collision

Each rigid body is on one named layer (`RigidBody.Layer`, default `"Default"`; a character uses
`CharacterController.Layer`). The project defines up to
32 layers and which pairs of layers collide (`project.set` with `physicsLayers`, stored in
`Project.bproject`). The matrix is read when play starts. A layer name the project does not define falls
back to `Default` with a warning; `project.set` and `scene.info` list such bodies and characters as
`unknownPhysicsLayers`. Scenes saved before named layers (numeric `Layer`, `CollisionMask`) load when no
body's mask excluded a layer: those bodies become `Default`. Other masks are a load error, since they need
named layers. From Lua, `SetComponent("RigidBody", { Layer = 1 })` is likewise read as `Default`.

Colliders are sized by the entity's world scale. Changing the scale during play (`e.Scale`, or a parent's)
resizes the body's shape at the next physics step. Its velocity and contacts carry on, so animating the
scale of a trigger or a body does not repeat its enter/begin callbacks; its joints are rebuilt from the
current poses, with their anchors at the new scale. Characters are resized the same way. An entity whose
scale was zero gets its body once the scale is valid again.

Set `RigidBody.Continuous = true` on fast dynamic bodies (projectiles) so they cannot pass through thin
geometry between steps. It costs more per step and has no effect on static, kinematic or trigger bodies.

A body that has barely moved for about half a second falls asleep (`e:IsSleeping()`): it stops being simulated
until something touches, pushes or moves it (a force, an impulse, a non-zero velocity, setting its transform or a
changed joint target wakes it). That saves work in piles of resting objects, but it can also freeze a ball that
slowly turns around on a slope. Set `RigidBody.AllowSleeping = false` on bodies that must never stall (marbles,
rolling balls); dynamic bodies resting on or jointed to such a dynamic body stay awake with it. It has no effect
on static or trigger bodies (triggers never sleep), and setting it there logs a warning.

### Queries

Casts sweep a ray, sphere or box from `origin` along `direction` (any length) for up to `maxDistance`:

| Function | Returns |
|----------|---------|
| `Physics.Raycast(origin, direction, maxDistance [, options])` | closest hit or nil |
| `Physics.SphereCast(origin, radius, direction, maxDistance [, options])` | closest hit or nil |
| `Physics.BoxCast(origin, halfExtents, rotation, direction, maxDistance [, options])` | closest hit or nil |
| `Physics.OverlapSphere(center, radius [, options])` | array of entities |
| `Physics.OverlapBox(center, halfExtents, rotation [, options])` | array of entities |

A hit is `{ Entity, Point, Normal, Distance }`. A cast that starts inside a body hits it at distance 0,
whichever way it moves. Invalid arguments (a zero or non-finite direction, a non-finite position, a
non-positive distance, radius or half extent, a zero rotation) are script errors. `options` is an entity
to ignore, or a table:

- `Ignore`: an entity to skip (for example the caster).
- `Layers`: a non-empty list of layer names to test against (default: all). An unknown name is an
  error.
- `IncludeTriggers`: also hit triggers (default false).
- `All` (casts only): return an array of every hit entity, closest first, one hit per entity (default
  false).

Overlaps always list every entity they touch, each once. Unknown or misspelled options are errors.

```lua
-- Ground check that skips the player and only sees level geometry.
local ground = Physics.SphereCast(self.Entity.WorldPosition, 0.4, Vec3(0, -1, 0), 0.2,
	{ Ignore = self.Entity, Layers = { "Default", "Level" } })
-- Push every debris body within 5 m of an explosion.
for _, entity in ipairs(Physics.OverlapSphere(center, 5, { Layers = { "Debris" } })) do
	entity:AddImpulse((entity.WorldPosition - center):Normalized() * 10)
end
```

### Joints

A `Joint` component connects a rigid body to `ConnectedEntity`'s body, or to the world when it is 0. The
body it moves is `BodyEntity`'s, or the entity's own when `BodyEntity` is 0. `Type` is `Fixed`, `Point`
(ball and socket), `Hinge`, `Slider`, `Distance`, `Cone` or `SixDOF`. `Anchor` and `Axis` (hinge axis,
slider direction, cone axis or six-DOF twist axis) are in the body's local space; `Axis` turns with the
body but ignores its scale. `ConnectedAnchor` (distance joints) is in the connected entity's local space,
or a world position when the joint connects to the world. The pose the bodies have when the joint is built
is its rest pose: hinge angles, slider offsets and six-DOF limits are measured from it.

Limits (with `UseLimits`) depend on the type:

| Type | Limits |
|------|--------|
| `Hinge` | Angles in degrees, `-180 <= LimitMin <= 0 <= LimitMax <= 180` |
| `Slider` | Offsets in meters, `LimitMin <= 0 <= LimitMax` |
| `Distance` | Lengths in meters, `0 <= LimitMin <= LimitMax`; without limits it keeps its starting length |
| `Cone` | `LimitMax` is the cone's half angle in degrees (0..180); `LimitMin` stays 0. Without limits it swings freely |
| `SixDOF` | `LinearLimitMin/Max` (meters) and `AngularLimitMin/Max` (degrees) per axis of the joint frame (see below) |
| `Fixed`, `Point` | None |

Other values are clamped with a warning. `LimitSpringFrequency` (Hz, 0 = rigid) softens hinge, slider,
distance and six-DOF translation limits into a spring, damped by `LimitSpringDamping` (1 = critical, lower
values bounce). A spring on a distance joint without limits pulls it back to its starting length: a
bungee cord.

**Six-DOF joints** (ragdolls) build a frame at the anchor: X is `Axis` (twist), Y is `SecondaryAxis`
(made perpendicular to `Axis`) and Z is X × Y. With `UseLimits`, each axis's range must contain 0, and
min == max locks it; X rotation (twist) lies within ±180 and the Y and Z rotations form a symmetric swing
cone whose half angles are `AngularLimitMax.y`/`.z`. A swing minimum of 0 means -max, so a one-sided
swing range is not possible (other minimums are mirrored with a warning). Jolt treats an angle limit within
0.5° of 0 as locked and one within 0.5° of 180 as free. `FreeLinearAxes` (`{ x, y, z }` booleans) frees
translation axes outright, with or without `UseLimits` (their linear limits are then ignored). Without
`UseLimits`, translation is locked and rotation free. A limit spring softens only limited translation axes;
locked and free axes and rotation limits stay rigid (Jolt has no soft rotation limits).

**Manually authored motor rigs.** These Joint motors are independent of the `Ragdoll` component, whose own motors (`MotorStrength`) track the animated pose. Six-DOF joints have a motor per axis of the joint frame: `LinearMotorMode` and
`AngularMotorMode` are `{ x, y, z }` lists of `"Off"`, `"Velocity"` or `"Position"`, and each axis reads
its component of `LinearMotorTarget` (m/s, or meters from the rest pose) or `AngularMotorTarget` (degrees/s
around the axis; a velocity axis turns with the joint's own body, so it drifts from the connected body's
frame as the joint bends). The `Position` rotation axes together drive toward one target orientation, given as Euler
angles in degrees relative to the rest pose (the same form `GetJointRotation()` returns, so a recorded pose
plays back as is); position targets beyond the limits are clamped to them. A motor on a locked axis does
nothing and warns. `MotorMaxForce` caps the translation motors' force (N) and `MotorMaxTorque` the rotation
motors' torque (N·m); a `MotorMaxTorque` of 0 (the default) or below uses `MotorMaxForce` for both, as joints
saved before it existed did (a negative one also warns). A `Position` motor pulls with a
spring of `MotorSpringFrequency` Hz (default 2, must be above 0; higher is stiffer, up to that cap) and
`MotorSpringDamping` (1 = critically damped), which also apply to hinge and slider motors. The cone joint
has no motor; use a six-DOF joint with swing limits instead.

```lua
-- A door that swings open on a motor (hinge on the door's left edge, around Y).
door:AddComponent("Joint", { Type = "Hinge", ConnectedEntity = frame, Anchor = { -0.5, 0, 0 },
    UseLimits = true, LimitMin = 0, LimitMax = 100 })
door:SetComponent("Joint", { MotorMode = "Position", MotorTarget = 90 })  -- cheap: updates the live joint

-- A shoulder: twist limited to ±30 degrees, a 70/40 degree swing cone.
arm:AddComponent("Joint", { Type = "SixDOF", ConnectedEntity = torso, Anchor = { 0, 0.5, 0 },
    Axis = { 0, -1, 0 }, SecondaryAxis = { 1, 0, 0 }, UseLimits = true,
    AngularLimitMin = { -30, -70, -40 }, AngularLimitMax = { 30, 70, 40 } })

-- Powered: every frame, pull the shoulder toward the animated pose (Euler degrees from the rest pose).
arm:SetComponent("Joint", { AngularMotorMode = { "Position", "Position", "Position" },
    AngularMotorTarget = pose, MotorSpringFrequency = 8, MotorMaxTorque = 200 })  -- cheap: in place
```

**Several joints on one body.** An entity holds one `Joint`. To give a body more (a ladder rung held by
two ropes), put each joint on its own entity, usually a child of the body, and set `BodyEntity` to the
body. The joint entity needs no body or transform of its own:

```lua
-- The rung's ends at x = -1 and 1 hang 2 m below world points (the rung is at (0, 2, 0)).
for _, x in ipairs({ -1, 1 }) do
    local rope = Scene.CreateEntity("Rope")
    rope:SetParent(rung)
    rope:AddComponent("Joint", { Type = "Distance", BodyEntity = rung, Anchor = { x, 0, 0 },
        ConnectedAnchor = { x, 4, 0 } })
end
```

- `BodyEntity` and `ConnectedEntity` accept an entity or its ID and read back as the ID.
- Fields a joint does not use (for its `Type`, or without `UseLimits`) are ignored, with one warning
  naming them when they are set away from their defaults; the editor shows only the fields a joint uses
  (plus any such ignored ones, marked). Free cone and six-DOF joints (without `UseLimits` or, for six-DOF,
  a rotation motor) and point and distance joints hold no torque, so `BreakTorque` does not apply to them.
- Setting limits, limit springs, motor fields, break thresholds or `EnableCollision` updates the joint in
  place (per-axis motors and `FreeLinearAxes` included), so it is fine to do every frame. Changing `Type`, an entity, an anchor, an axis or `UseLimits`
  rebuilds it from the current poses.
- Motors (`MotorMode` `Velocity` or `Position`, `MotorTarget` in degrees(/s) or meters(/s),
  `MotorMaxForce` for sliders, `MotorMaxTorque` for hinges, which falls back to `MotorMaxForce` while it is 0 or below)
  work on hinges and sliders; six-DOF joints use the per-axis motors above. Hinge position
  targets are clamped to [-180, 180].
- `HasJoint()`, `GetJointPosition()` and `GetJointRotation()` are called on the entity that holds the
  `Joint`. `GetJointPosition()` is the body's position relative to the connected one: the hinge angle
  around `Axis` (right-handed, wrapping at ±180) or the slider offset along `Axis`; nil for other types.
  `GetJointRotation()` is the body's rotation relative to the connected one for cone and six-DOF joints,
  in the joint frame (X = `Axis`; Y = `SecondaryAxis` for six-DOF, an arbitrary perpendicular for a cone)
  as Euler degrees; nil for other types.
- A joint whose force or torque exceeds `BreakForce`/`BreakTorque` (0 = unbreakable) is removed with its
  component. Each body gets `OnJointBreak(other)` with the body on the other side (nil for the world), and
  a separate joint entity that is neither body gets it once too (with the connected entity). The force and
  torque include limit and motor effort, so a motor stalled against an obstacle can break its joint. Each
  break is logged with the measured force and torque, which helps tune thresholds.
- Destroying a body removes the constraint without calling `OnJointBreak`. When the `Joint` is held by
  another entity that survives (not the body or one of its children), `HasJoint()` turns false while the
  component stays, and the joint is rebuilt if a body with that ID appears again.
- A joint whose body (or connected body) does not exist yet is built as soon as it does. Warnings about
  a joint are logged once per distinct problem, not on every update.
- Jointed bodies do not collide with each other unless `EnableCollision` is set. Changing that (or which
  bodies a joint connects) applies at once, even to bodies resting against each other.
- Joints inside a prefab or a duplicated hierarchy connect the new copies, and joint entities move the
  copied body.

### Character controllers

A `CharacterController` with a collider (a `CapsuleCollider` fits most characters; the editor's
Create > Character adds both; a `MeshCollider` uses its convex hull) makes the entity a game character instead of a rigid body: it slides along
walls, walks up slopes up to `SlopeLimit` degrees and steps up to `StepHeight` meters, rides moving
platforms, and pushes dynamic bodies with at most `MaxStrength` newtons. A `RigidBody` on the same entity
is ignored. Other bodies, queries and triggers see the character as a kinematic body on its `Layer`,
shaped like its colliders at 90% size (so that walking up to something does not shove it): a ray that
grazes the outer edge of the collider, or a thin trigger at floor level, can miss it.

```lua
function Player:OnUpdate(dt)
    local input = Vec3(0, 0, 0)
    if Input.IsKeyDown("D") then input.x = input.x + 1 end
    if Input.IsKeyDown("A") then input.x = input.x - 1 end
    local velocity = input * self.Speed
    -- Held, not pressed: Move is used at the next physics step, and on a fast frame the next frame's
    -- Move can replace it before any step runs.
    if Input.IsKeyDown("Space") then
        velocity.y = self.JumpSpeed
    end
    self.Entity:Move(velocity)
end
```

- `Move(velocity)` holds until the next call, so call it every frame. With gravity (scene gravity times
  `GravityFactor`), its upward part only counts on walkable ground, where it jumps, again on every landing
  while it is held, and within `JumpGrace` seconds (default 0, at most 10, counted in physics steps) after leaving it
  without jumping, where it jumps once (coyote time: a jump pressed just after running off a ledge still works; it
  replaces the vertical speed, so it does not add a rising platform's). A character that has not stood yet gets no
  grace, and a rebuilt one keeps its time off the ground. Otherwise in the air gravity drives the vertical speed and
  `Move` steers sideways. A ceiling
  stops a jump at once. With `GravityFactor = 0` the velocity applies in full (flying, ladders). A
  velocity that is not finite is a script error.
- `AddForce`, `AddImpulse`, `AddTorque`, `SetLinearVelocity` and `SetAngularVelocity` do nothing on a
  character (one warning); knock it back through `Move`. `GetLinearVelocity()` returns how fast it actually
  moved over the last step.
- Standing still on a walkable slope does not slide; ground steeper than `SlopeLimit` does not count as
  standing (`IsGrounded()` is false), and the character slides down it. `StepHeight` also keeps the
  character on the ground when walking down stairs and slopes; 0 turns both off. A capsule's round bottom
  rolls over low edges even without `StepHeight`.
- Moving the entity's transform teleports the character; its rotation follows the entity's rotation. Spring bones
  restart by themselves only after a long teleport (see Spring bones), so call `ResetSpringBones()` after a short one.
- Characters collide with each other's full shapes (on layers that collide) and a moving character pushes
  another with its velocity, whatever its `MaxStrength` (that only limits how hard it pushes dynamic
  bodies).
- The character enters triggers like any body (`OnTriggerEnter`/`OnTriggerExit`). Dynamic bodies that run
  into it raise collision callbacks (kinematic ones, such as other characters, do not); the character walking into something does not (it stops just short of it),
  so use a trigger or a query to detect what it touches.
- Changing `SlopeLimit`, `StepHeight`, `MaxStrength`, `Mass`, `GravityFactor` or `JumpGrace` applies in place, and so
  does a new size or offset of its colliders; a new `Layer`, or a collider added, removed or of another mesh, rebuilds the
  character, which keeps its velocity and ground. Out-of-range values are
  clamped with one warning; `SlopeLimit` is at least 1 degree.

## Particles

A `ParticleEmitter` component emits camera-facing billboards while the scene plays (and while the editor
simulates). Particles are simulated on the CPU and drawn unlit by default, sorted with transparent meshes; their
colors are linear HDR, so values above 1 stay bright after exposure and tonemapping (and contribute to bloom when the active PostProcess component enables it).
Use `Blend = "Additive"` for sparks and fire, `"Alpha"` for smoke. `Texture` is a project-relative image
(its alpha is coverage); without one particles are soft discs.

- Each emission cycle lasts `Duration` seconds: it starts with `BurstCount` particles and emits `Rate` per
  second. `Looping` emitters start a new cycle (and burst) at its end; the others stop emitting.
  `PlayOnStart` emitters play from the start, the others wait for `e:PlayParticles()`.
- `e:PlayParticles()` starts a new cycle unless the emitter is playing. `e:StopParticles()` stops emitting
  and lets live particles finish; `e:StopParticles(true)` also removes them.
- `e:EmitParticles(count)` emits up to `count` (0..10000) particles at once, playing or not, and returns
  how many fit under `MaxParticles`. They use the emitter's shape, speeds, lifetimes, colors and sizes, and
  are first drawn where they were born, like burst and rate particles.
- Shapes are in the emitter's local space: `Point` and `Sphere` (radius `ShapeRadius`) emit in every
  direction, `Box` (half-extents `BoxExtents`) along local +Y, `Cone` (base radius `ShapeRadius`, half-angle
  `ConeAngle` degrees) within that angle of +Y. Speed (m/s) is picked between `SpeedMin` and `SpeedMax`
  along that direction (negative speeds emit the other way), plus `Velocity` (m/s along the emitter's
  rotated axes).
  The shape scales with the emitter; speeds do not. `GravityScale` scales the scene gravity; `Drag` is a
  rate (1/s): speed decays by about e^-Drag per second.
- `SimulationSpace = "World"` leaves particles where they were emitted when the emitter moves; `"Local"`
  carries (and turns) them along.
- Color and size go from `StartColor`/`StartSize` to `EndColor`/`EndSize` over each particle's life (picked
  between `LifetimeMin` and `LifetimeMax` seconds). Min/max pairs may be in either order.
- `StartSizeMin/Max` are birth size multipliers (0..1e4); `StartColorMin/Max` are per-channel birth tint multipliers (0..1). Each is sampled once and retained for the particle's life. Defaults are 1.
- `RotationMin/Max` and `AngularVelocityMin/Max` choose birth angle and angular speed in degrees and degrees/s (C++ radians, bounded to +/-1e4 radians).
- `SizeCurve` and `ColorCurve` are lists of up to 16 `{ Time, Value }` keys. Times are strictly increasing in [0,1], values are nonnegative sizes or HDR colors (alpha 0..1). Nonempty curves replace the corresponding Start/End interpolation, interpolate linearly, and clamp outside the first/last key. Birth multipliers still apply.
- `SoftDistance` (world units, 0 disables) fades opacity where billboards meet opaque depth. `Lit` enables two-sided diffuse ambient, directional, point and spot lighting, without particle shadows or specular highlights.
- `Preview` enables an isolated edit-mode particle preview in the editor. Toggle it off/on to restart a nonlooping effect. Preview starts independently of `PlayOnStart`. Curve list Add/Duplicate inserts a key into a free time interval; Move swaps values while retaining times. Preview never runs scripts, physics or audio and never writes live particles to the scene.
- Limits: `Duration` and lifetimes 0.001..1e5 s, `MaxParticles` 1..10000, `BurstCount` 0..10000, `Rate`
  0..1e6 per second, `ConeAngle` 0..180, opacity 0..1; speeds, `Velocity` and `GravityScale` between -1e4
  and 1e4; `Drag`, sizes, `ShapeRadius`, `BoxExtents` and color channels 0..1e4. Scene and prefab files,
  `SetComponent` and `component.set` reject values outside them, naming the field and value.

Emitters are deterministic: each one draws from its own random stream, seeded from the session's seed
(the project's `RandomSeed`) and the order emitters appear in (scene emitters by entity ID, then the ones
added during play), so the same session plays the same particles on the same platform (shape sampling uses
`sin`/`cos`/`cbrt`, which differ slightly between C libraries), and particles never change what `Math.Random`
returns. Particles are runtime state only: they are not saved and not part of `scene.hash`.

```lua
function Explosion:OnCreate()
    self.Entity:EmitParticles(200)          -- one-off burst; does not start the emitter (Rate/BurstCount do not apply)
end

function Torch:OnUpdate(dt)
    if Input.IsKeyPressed("F") then
        if self.Entity:IsEmittingParticles() then self.Entity:StopParticles() else self.Entity:PlayParticles() end
    end
end
```

## Local light shadows

`PointLight` and `SpotLight` accept `CastShadows` (default `false`) and `ShadowSoftness`
(default `1`) through `GetComponent`/`SetComponent`, scene files, `component.set`, and the
inspector. Softness must be finite and within 0–4; other values are rejected. It is the PCF
radius in shadow texels (unlike directional light softness, which is an angular size).
Zero retains hardware comparison filtering. `ShadowsEnabled` in the scene's `Renderer`
settings (scene files / `scene.settings`) disables all shadows. `Mesh.CastShadows` controls
local and directional casters. Opaque and alpha-masked meshes cast; alpha-blended meshes do not.

Mesh components accept `LODDistance` (0–1000000 world units, default 0): imported static meshes use reduced
index ranges beyond that camera distance, doubling thresholds for subsequent levels. Physics retains
full detail. See [AssetPipeline.md](AssetPipeline.md) for UUID persistence and import behavior.

Local shadows use a 4096² depth atlas with 64 fixed 512² tiles, allocated on first use; until
then a 1×1 fallback is bound. Each frame, point range spheres and spheres bounding spot cones
are tested against the camera frustum. Visible influences are ranked by conservative projected
size, capped at full-screen width and height, then UUID and light type. In particular, lights
containing the camera tie at full-screen importance even if their ranges differ. A spot consumes
one tile; a point consumes six overlapping cube faces, allocated as a whole. Zero-intensity
lights get no tiles. Lights that do not fit remain lit without shadows. The existing 256-entry
light buffer limit applies before atlas allocation: past it, the lights that matter least to the view are left out
(Rendering.md, Clustered forward lighting). `render.stats` reports `localShadowMaps`,
`localShadowsSkipped`, `localShadowAtlasSize`, `lightsSkipped` (in view but past the limit), `lightsCulled` (out of view, only
counted past the limit) and `lightsOccluded` (behind walls; these never count towards the limit); the editor also displays the counts. Atlas and light-buffer overflow each warn once per overflow episode.

Radius/range must be finite and nonnegative. Shadows use a near plane of
`min(0.05, range * 0.01)`; ranges below `0.001` do not allocate shadows. In the scene's `Renderer`
settings, `ShadowBias` (0–0.05) is a depth offset for directional shadows and a range-relative
world offset for local shadows, so tuning it affects both. `ShadowNormalBias` (0–1 world units)
offsets local receivers along their vertex normal, scaled by `(1 − N·L)` to emphasize grazing
angles. Invalid bias settings are rejected. A zero-scale spot has no valid direction and is
skipped; non-finite spot directions also warn once until the transforms recover.

## Networking

Multiplayer is client-server: one peer hosts (a listen server, or `SueviteRuntime --headless --host`) and the others join
it. The host decides the shared state and sends it to every client (`Docs/Networking.md`). Scripts run on every peer, so
a script asks the `Network` table which peer it is on and what it may decide.

```lua
-- A game manager on a non-networked entity: it starts the session and hears who comes and goes.
function Manager:OnCreate()
    Network.On("PeerConnected", function(peer) self:SpawnPlayerFor(peer) end)
    Network.On("PeerDisconnected", function(peer, reason) Log.Info("client " .. peer .. " left: " .. reason) end)
    Network.On("Chat", function(sender, text) self:Show(sender, text) end)
    if self.Hosting then Network.Host(7777) else Network.Connect(self.Address, 7777) end
end

-- A player character: Networked { Owner = <its client>, Authority = "Predicted" }.
local Player = {}
Player.Rpcs = { Fire = "Owner" }          -- the methods other peers may call, and who may call them

function Player:OnUpdate(dt)
    if Network.IsOwner(self.Entity) then     -- the peer whose input moves it
        local walk = Vec3(Input.GetAction("MoveX"), 0, Input.GetAction("MoveZ"))   -- the project's input actions
        self.Entity:Move(walk * 5)
        if Input.IsKeyPressed("Space") then
            local forward = self.Entity:GetForward()
            if Network.IsHost() then                 -- a listen server's own player
                self:Fire(0, { forward.x, forward.y, forward.z }, Network.GetViewTime())
            else
                Network.Rpc(self.Entity, "Fire", "Server", forward, Network.GetViewTime())
            end
        end
    end
end

function Player:Fire(sender, direction, time)   -- runs on the host; sender is the client's peer ID
    local origin = self.Entity.Translation + Vec3(0, 1.5, 0)
    local hit = Network.Raycast(origin, Vec3(direction[1], direction[2], direction[3]), 100, time, { Ignore = self.Entity })
    if hit then Network.Send("Clients", "Hit", hit.Entity.ID, hit.Point) end
end
```

**Sessions.** `Network.Host(port)` listens (0 picks a free port), and `Network.Connect(address, port)` joins a host; the
port defaults to the project's `Network.Port`. Both return `true`, or `false` and the reason: the port or address cannot be
used, a session is active, or a session change or scene load already waits for the end of the frame (one change a frame).
The session starts at the end of the frame, and `Network.Disconnect()` ends one at the end of the frame (peers are told).
From such a call until then, `Network.*` acts as if there were no session. A client whose session ended may connect again:
it rejoins as a new peer. A game started by the runtime uses UDP, and so does the editor's Play; under the `suevite` CLI,
scripts' sessions run on the automation session's in-process network, so a test can add clients with `net.connect`.

**Queries.** Without a session every entity is the peer's own and the role is `nil`.

| Function | Returns |
|----------|---------|
| `Network.IsActive()` | whether a session is attached (a client whose connection ended still has one, `Disconnected`) |
| `Network.GetRole()` | `"Host"`, `"Client"` or `nil` |
| `Network.IsHost()`, `Network.IsClient()` | the role as booleans |
| `Network.GetState()` | `"Connecting"`, `"Connected"`, `"Disconnected"` or `nil` (a host is always `Connected`) |
| `Network.GetDisconnectReason()` | why a client's connection ended (`"ClientQuit"`, `"ServerShutdown"`, `"Timeout"`, `"ServerFull"`, ...), or `nil` |
| `Network.GetPeerId()` | 0 on the host; a client's ID once accepted (0 before); `nil` without a session |
| `Network.GetPeers()` | a host's connected clients, in join order; a client's `{ 0 }` once connected |
| `Network.GetPort()` | the port a host listens on, or `nil` |
| `Network.GetRoundTripTime(peer?)` | seconds to a peer (a client's host by default; 0 while unmeasured), or `nil` for a peer it has no connection to |
| `Network.GetTime()` | the session clock: a host's seconds since it started hosting, a client's estimate of the host's; without a session the scene's time |
| `Network.GetViewTime()` | the host time a client shows the entities it does not decide at (`GetTime` minus `Network.InterpolationDelay`); a host's `GetTime` |
| `Network.HasAuthority(entity)` | whether this peer decides its replicated fields (the host, unless a connected client owns it with `Owner` authority) |
| `Network.IsOwner(entity)` | whether its `Networked.Owner` names this peer (on the host: Owner 0, or a client not connected). Move what you own from input |
| `Network.IsPredicted(entity)` | whether this client predicts it: a character controller it owns with `Predicted` authority |

**Messages.** `Network.Send(target, name, ...)` sends a named message, reliably (it arrives once, in order with the
session's other reliable messages); `Network.SendUnreliable` may lose it, and suits state the next message repeats. The
target is `"Server"` (from a client), `"Clients"` (from the host: every client) or a client's peer ID (from the host). A
client reaches the other clients through the host: the host's handler passes it on. `Network.On(name, fn)` subscribes a
handler, called as `fn(sender, ...)` with the sender's peer ID (0 for the host) and the values sent, and returns a
`NetworkHandle` with `Cancel()` and `IsActive()`; handlers belong to the instance that subscribed, as `Events.On`'s do. A
message no handler listens for is logged once per name (a misspelled name, most likely). The values are data, as `Storage`
keeps them: nil, booleans, numbers, strings and tables; vectors arrive as arrays (`{x, y, z}`) and entities as their IDs
(`Scene.GetEntityByID`). At most 32 values and 32 KiB per message, and a name of 1 to 64 bytes. Sends return `true`, or
`false` and the reasons when it did not reach every target: no session, no such client (or a peer ID the role cannot send
to), a message over 32 KiB, text that is not UTF-8, values nested too deeply, the project's `Network.MaxMessagesPerSecond`
spent this second, or the connection's bandwidth (`Network.MaxBytesPerSecond`) spent. With `"Clients"` the clients that
did not fail still received it, and with none connected nothing is sent and the result is `true`. A target string the role
cannot use, an empty, over-long or built-in name, a value Lua cannot convert or more than 32 values raise errors. A host
hands a client's messages to its scripts at most `MaxMessagesPerSecond` a second (more wait their turn), hands over what a
client sent before it left (up to a message that does not decode), and disconnects a client that keeps sending faster.

**RPCs.** `Network.Rpc(entity, method, target, ...)` (and `Network.RpcUnreliable`) calls `method` on the entity's script
on the target peers, as `self:method(sender, ...)`, with the targets of `Send` plus `"Owner"` (from the host: the client that
owns the entity). The script must list the method in its class's `Rpcs` table, with who may call it: `"Host"` (only the
host, on clients), `"Owner"` (the host, or the client that owns the entity), or `"Any"` (any peer). Calls a script does not
declare, or a peer may not make, are dropped and logged once. An RPC that reaches a client before the entity's spawn waits
for it (up to 2 seconds), and the reliable messages that came after it wait behind it, so a client's scripts see them in
order; one for an entity the client just saw despawned, or whose spawn it refused, is dropped at once.

**Connection events.** `Network.On` also delivers `"Connected"` (on a client, with its peer ID), `"Disconnected"` (on a
client, with the reason), `"PeerConnected"` and `"PeerDisconnected"` (on the host, with the client's peer ID, and the reason
for a disconnect). Messages cannot use these names. Events and messages run before `OnUpdate`. A client replaces its own
copies of networked entities with the host's when it is accepted, so subscribe to `"Connected"` from a script on an entity
that is not networked.

**Lag compensation.** `Network.Raycast(origin, direction, maxDistance, time, options)` is `Physics.Raycast` (closest hit,
the same options except `All`, which is an error) on the host as the networked bodies that move stood at `time`: pass the
`Network.GetViewTime()` of the client that acted (in its RPC), so a shot hits what that client saw. The host records a
second of history at its ticks; older times are clamped to it, entities it had not recorded then (created later) are not
hit, and everything else (level geometry, bodies that are not networked) is where it is now. On a client or without a
session it is a plain raycast.

**Prediction.** A character controller whose `Networked.Authority` is `"Predicted"` and whose `Owner` is a client moves on
that client at once from its own `Move` calls (only `IsOwner` should call `Move`), and the host moves it from the inputs the
client sends, no faster than its own fixed steps and no faster than `Networked.MaxInputSpeed` (the length of the fastest
velocity a step may ask for, vertical included, such as `sqrt(run^2 + jump^2)`, so a modified client cannot run or jump
faster; the owner sends and replays its inputs with the same limit, from its spawn, as the field is not replicated
afterwards). Each snapshot corrects the client from the host's state
and replays the inputs the host has not seen. The host's own `Move` calls on such a character do nothing while its owner is
connected; if the owner falls silent for a quarter of a second, the host steps the character without inputs, so it does not
hang in the air. An entity the host cannot move (no character controller built there) is still predicted by its owner,
which is never corrected; the host ignores its inputs (logged). Other peers' characters, and remote dynamic bodies, follow the host instead of simulating.

The `Networked` component is replicated like any other: `Owner` (a peer ID: 0 is the host, clients are 1, 2, ... in the
order they join), `Authority` (`"Server"`, `"Owner"` or `"Predicted"`), `Priority` (above 0, at most 100) and
`MaxInputSpeed` (m/s, above 0, at most 1000, the default); after the spawn only `Owner` and `Authority` are sent when they
change. A host's script
hands an entity to a client with `e:SetComponent("Networked", { Owner = 2, Authority = "Owner" })`. `Scene.Load` fails
while a session runs.

## Screen UI

Game UI is drawn over the scene on a canvas 1080 units tall, with the origin at the top-left, +Y down and
the width following the window's aspect ratio (`UI.GetSize()`). It comes in two forms, drawn in this order:

1. **UI components** on entities, laid out from the scene hierarchy every frame. Use them for HUDs and menus
   that can be authored without code (the editor draws them in every mode and, outside play mode, outlines
   their rects: View > UI Bounds).
2. **Immediate-mode `UI.*` calls**, drawn on top. Submit them every frame (usually from `OnUpdate`); they
   last until the next update, so a paused game keeps showing them.

Colors are display colors with opacity, 0..1 (not HDR). Debug views (`--debug-view`) show no game UI.

### UI components

| Component | Fields |
|-----------|--------|
| `UIRect` | `Visible`, `ClipChildren`, `Rotation` (degrees, ±360000), `Scale` (Vec2, each axis 0.001..1000), `AnchorMin`, `AnchorMax`, `Pivot`, `Position`, `Size` (Vec2s) |
| `UIImage` | `Texture`, `Color` (tint), `Slice` (Vec4 left, top, right, bottom, in texels), `SliceScale`, `UVMin`, `UVMax` (Vec2s, 0..1), `SpriteColumns`, `SpriteRows` (integers, 1..4096), `SpriteFrame` (zero-based, less than columns × rows) |
| `UIText` | `Text`, `Font` (.ttf path, empty = built-in), `FontSize`, `Color`, `HorizontalAlign` (`Left`/`Center`/`Right`), `VerticalAlign` (`Top`/`Middle`/`Bottom`), `Wrap`, `Shadow` |
| `UIButton` | `Interactable`, tints (below), `Target`, `OnClick` |
| `UISlider` | `Interactable`, `Value`, `Min`, `Max`, `Step`, `TrackColor`, `FillColor`, `HandleColor`, `HandleWidth`, `Vertical`, tints, `Target`, `OnValueChanged` |
| `UICheckbox` | `Interactable`, `Checked`, `BoxColor`, `CheckColor`, tints, `Target`, `OnValueChanged` |
| `UITextInput` | `Interactable`, `ReadOnly`, `Text`, `Placeholder`, `MaxLength`, tints, `Target`, `OnValueChanged` |
| `UIDropdown` | `Interactable`, `Options` (newline-separated labels), `Selected` (zero-based), tints, `Target`, `OnValueChanged` |
| `UIScrollView` | `Interactable`, `ContentSize`, `Offset` (Vec2s), `ScrollSpeed` |
| `UIPanel` | `BlockInput` |
| `UINavigation` | `Up`, `Down`, `Left`, `Right` (entity references; 0 uses spatial navigation) |
| `UIFocusRing` | `Color`, `Thickness` |

`UIRect` places a rectangle relative to its parent's rect: that of the nearest ancestor with UI components,
or the whole canvas. Descendants are clipped when an ancestor enables `ClipChildren` or has a
`UIScrollView`; otherwise they may extend outside the parent. Anchors are parent fractions (`0,0` top-left,
`1,1` bottom-right).

- **Equal anchors** pin the rect to that spot: `Size` is its size, and its `Pivot` (a fraction of the rect)
  sits on the anchor, moved by `Position`.
- **Different anchors** stretch the rect with its parent: `Size` is added to the anchors' span, so
  `Size = Vec2(-40, -40)` with anchors `0,0`/`1,1` (and the default centered `Pivot` and zero `Position`)
  insets it by 20 units on every side.
- `Visible = false` hides the entity and everything below it.

`UIImage` fills the rect with `Color`, or with `Texture` tinted by `Color`. An image that cannot be read is
logged once and draws the plain `Color` (the inspector and `ui.layout` show the error). A non-zero `Slice`
makes it a nine-slice panel: the corners keep their size (`Slice` texels times `SliceScale` canvas units,
shrinking proportionally when opposite borders would overlap, in the rect or in the texture), the edges
stretch along one axis and the center along both. `UIText` draws inside the rect, each line aligned on its
own, breaking lines at the rect's width when `Wrap` is on (between words; a word wider than the rect is
split across lines). Without a `UIRect`, an image or text fills its parent's rect.

Draw order follows the hierarchy: a parent before its children, later siblings over earlier ones. Change
components with `SetComponent` like any other. Values are checked, and a bad one is an error naming the
field: anchors and pivots in 0..1 with `AnchorMax >= AnchorMin`, `Position` and `Size` within ±1000000,
colors in 0..1, `Slice` 0..10000, `SliceScale` 0.001..100, `FontSize` 4..512; for sliders `Min < Max`
(within ±1000000), `Min <= Value <= Max`, `Step` and `HandleWidth` 0..1000000.

```lua
local label = Scene.FindEntityByName("ScoreLabel")
label:SetComponent("UIText", { Text = "SCORE " .. self.Score })
Scene.FindEntityByName("PauseMenu"):SetComponent("UIRect", { Visible = paused })
```

- `UI.GetRect(entity)` — the entity's laid-out rect as `Vec4(x, y, width, height)` in canvas units, or nil
  when it has no UI components, it or an ancestor is hidden, or its composed transform is unusable.
  Clipping alone does not remove the rect. Laid out for the last rendered viewport
  (1920×1080 when headless), like `UI.GetSize()`.

### Widgets

`UIButton`, `UISlider`, `UICheckbox`, `UITextInput` and `UIDropdown` make an entity's rect interactive while the scene plays (in the editor
and while simulating they only draw). Give the entity a `UIRect` as usual; the rect is the area that takes
input.

- **`UIButton`** draws nothing itself: it tints the entity's `UIImage` (its background) by state, and the
  entity's `UIText` is its label. Without a `UIImage` it is an invisible click area.
- **`UISlider`** (horizontal by default) draws its track (`TrackColor`, the whole rect), a fill from the left edge to the
  value (`FillColor`) and a handle (`HandleColor`, `HandleWidth` units wide, as tall as the rect, tinted by
  state) that stays inside the rect. `Value` lies in `Min..Max`; a positive `Step` snaps it to
  `Min + k * Step` (and `Max`), 0 is continuous. With `Vertical = true`, values increase upwards,
  `HandleWidth` is the handle height, and Up/Down step the focused slider.
- **`UICheckbox`** draws a box (`BoxColor`, tinted by state) as tall as the rect at its left edge and, when
  `Checked`, a mark inside it (`CheckColor`); the entity's `UIText` is laid out in the rest of the rect, as the
  label. Clicking anywhere in the rect toggles it.
- **`UITextInput`** draws a single-line editor with a placeholder while empty. Clicking it focuses it;
  typed Unicode inserts at the cursor, Left/Right, Home/End move it, and Backspace/Delete remove whole
  Unicode code points. `MaxLength` counts code points (1–4096); text and placeholders must be valid
  single-line UTF-8. `ReadOnly` permits focus and cursor movement while preserving the text. A `UIText`
  on the entity supplies its font, size and text color; the editor supplies the text.
- **`UIDropdown`** draws the selected label and opens a popup on click or accept. `Options` contains up
  to 128 labels separated by newlines (at most 16384 bytes). `Selected` is zero-based; an empty option
  string has no choices and keeps `Selected = 0`. Choose a row with the pointer, or use Up/Down and
  accept; Escape or clicking outside dismisses the popup. Highlighting a row leaves `Selected` unchanged
  until the choice is accepted. Popup rows inherit ancestor clips, so allow enough viewport space
  for pointer selection. A `UIText` supplies the font styling.
- **`UIScrollView`** clips descendants to its viewport and places them in `ContentSize` (at least the
  viewport size). Children move opposite `Offset`, clamped to the content extent. Wheel input adjusts
  the offset by `ScrollSpeed` canvas units; Shift swaps the scroll axes. Nested views route the wheel
  to the nearest enabled scroll ancestor under the pointer. Keyboard/gamepad navigation reveals offscreen
  descendants through enabled scroll views. `Interactable = false` disables that view's user scrolling.
- **`UIPanel`** with `BlockInput = true` consumes pointer input over its rect, including when it has no
  image. Children can still receive input. `UI.IsPointerOverWidget()` reports blocking panels too.
- **`UINavigation`** sets explicit directional focus targets. A direction set to 0 uses the nearest
  widget in that direction. A missing, hidden, disabled, collapsed or non-control explicit target leaves focus in
  place. Fully clipped targets are skipped unless enabled scroll ancestors can reveal them. Navigation
  scrolls a focused descendant into view from the innermost viewport outward. The directions used to
  edit a control take precedence: Left/Right for text carets and horizontal sliders, Up/Down for vertical
  sliders.
- **`UIFocusRing`** draws an inset border of `Thickness` canvas units around the focused control after
  keyboard/gamepad input. A pointer press hides the ring; typing in a text input shows it again.
  Script-set focus inherits the current input modality; scrolling into view occurs on navigation input.

Tints multiply one part of the widget by state (the button's `UIImage`, the slider's handle, the checkbox's
box): `NormalTint`, `HighlightTint` (hovered by the mouse, or focused by keyboard/gamepad navigation),
`PressedTint` (held with the mouse over it — a dragged slider stays pressed — or by the accept key) and
`DisabledTint` (`Interactable = false`: no input, no focus). An entity with several interactive controls
acts as the first of button, slider, checkbox, text input, dropdown (`ui.layout` reports it). Without a control it acts as a scroll view, then a blocking panel;
scroll views and panels do not count as conflicting controls.

**Callbacks.** A user interaction calls a method on the script of the `Target` entity (0, the default, means
the widget's own entity), named by `OnClick` (buttons) or `OnValueChanged` (sliders: the new number;
checkboxes: the new boolean; text inputs: the new UTF-8 string; dropdowns: the new zero-based index); an empty name calls nothing. The widget entity is the first argument, so one
menu script can handle every button:

```lua
-- On the menu entity; each button's Target is the menu, its OnClick names the method.
function Menu:StartGame(button) Scene.Load("Assets/Scenes/Level1.bscene") end
function Menu:OnValueChanged(widget, value)
    if widget.Name == "Volume" then self.Volume = value end
end
```

Callbacks run at the start of the frame, before `OnUpdate`, in the order the interactions happened; the
widget's `Value`, `Checked`, `Text` or `Selected` is already updated. Setting values with `SetComponent`
(or in the scene file) calls nothing. A callback that cannot run — the target entity does not exist, has no running script, or its script
has no such method — is a script error, reported once per widget, method and kind of problem (`ui.layout` lists
the targets that are missing or have no Script). A widget or target that an earlier callback destroyed this
frame (a menu closing itself) is skipped. Names must be Lua identifiers (or
empty); `Target` is remapped when the widget is duplicated or instantiated with its target, like joints.

**Input.** Widgets and blocking `UIPanel`s take pointer input. A plain `UIImage` over a button does not
block it; add a blocking panel for a modal backdrop. The topmost widget under the mouse is hovered
(immediate-mode widgets are over components, later ones over earlier ones; a disabled widget still covers the ones below). Pressing
the left mouse button on a widget holds it; releasing over it clicks a button or toggles a checkbox (losing the
window's focus while holding does not), and a held slider follows the mouse as it moves, even off its rect. Any
left click in the game view drops keyboard/gamepad focus, except text inputs and dropdowns take focus
when clicked. Keyboard and gamepads move the focus:

| Input | Effect |
|-------|--------|
| Arrows, D-pad, left stick (pushed past half way, along its dominant axis) | Focus the nearest widget in that direction (from widget centers; sideways distance counts double). The first press with nothing focused focuses the first widget. Held, it repeats after 0.4 s, every 0.1 s. |
| Left/Right on a horizontal slider; Up/Down on a vertical slider | Move it to the next stop (`Min + k * Step`, and `Max`; a twentieth of the range when continuous); the other axis navigates |
| Tab / Shift+Tab | Next / previous widget in draw order, wrapping |
| Enter, keypad Enter, Space, gamepad `A` | Activate the focused control on the press; dropdowns open or accept the highlighted choice |

Hidden, disabled, destroyed and clipped-out-of-reach controls lose focus; enabled scroll ancestors may
retain an offscreen control that navigation can reveal. Everything loses focus when the scene changes
(`Scene.Load`). The keys that act on a focused widget still reach `Input`: a game that reads the arrows, Space or
the D-pad itself while widgets are visible turns navigation off (`UI.SetNavigationEnabled(false)`), or checks
`UI.GetFocus() == nil`. In the editor, the game view takes the mouse while it is hovered and the keyboard and
gamepads while it has focus.

- `UI.GetFocus()` — the focused widget: its entity, an immediate-mode widget's id (string), or nil
- `UI.SetFocus(widget)` — focus an entity with a button, slider, checkbox, text input or dropdown control
  (an error for entities without one, including panels/scroll views alone), or an immediate-mode widget id;
  nil clears the focus. An immediate-mode id may be set before its widget is first drawn (e.g. in
  `OnCreate`, for a menu that opens with a button focused); a focus that is not an interactable, reachable
  control a frame later is dropped with a warning. An error outside play.
- `UI.SetNavigationEnabled(enabled)`, `UI.IsNavigationEnabled()` — whether the keyboard and gamepads move the
  focus and activate widgets (on by default; turning it off drops the focus, though `UI.SetFocus` can still set
  one). The game's setting: it survives `Scene.Load`, and the editor also pauses navigation while its game view
  does not have focus. Pointer-focused text inputs still accept typing and cursor keys while the host
  routes keyboard input, even when the game disables navigation. `UI.SetNavigationEnabled` is an error
  outside play; `UI.IsNavigationEnabled` is then false.
- `UI.IsPointerOverWidget()` — whether the mouse is over an interactable control, scroll view or blocking
  panel (so a click belongs to the UI)

### Immediate mode

- `UI.GetSize()` — canvas size (Vec2)
- `UI.Text(text, x, y [, size = 32 [, color = Vec4(1) [, align = "Left"|"Center"|"Right"]]])` or
  `UI.Text(text, x, y, options)` — options: `Size`, `Color`, `Align`, `Anchor`, `Pivot`, `Font`,
  `Shadow` (default true), `Width` (wraps lines at this width)
- `UI.Rect(x, y, width, height [, color = Vec4(0, 0, 0, 0.5) | options])` — options: `Color`, `Anchor`, `Pivot`
- `UI.Image(texture, x, y, width, height [, tint = Vec4(1) | options])` — options: `Tint`, `Anchor`,
  `Pivot`, `Slice`, `SliceScale` (as in `UIImage`)

`Anchor` is a preset name (`TopLeft`, `Top`, `TopRight`, `Left`, `Center`, `Right`, `BottomLeft`,
`Bottom`, `BottomRight`) or a Vec2 of canvas fractions; `x, y` are then offsets from that point, so a HUD
keeps its place at any aspect ratio. `Pivot` (a fraction of the element) defaults to the anchor, so an
element anchored to a corner grows away from it. For text, `Align` sets the pivot's x. Unknown options,
unknown preset names, values of the wrong type and values outside the ranges the UI components accept (see
above; `x, y` within ±1000000, `width, height` up to 1000000, `Width` above 0 and up to 1000000) are
errors; a negative width or height draws nothing (a health bar at negative health). A frame takes at most 65536
`UI.*` commands; one more is an error (usually a loop that never ends).

```lua
UI.Text("Lives: " .. self.Lives, -24, 24, { Anchor = "TopRight", Size = 40, Font = "Assets/Fonts/Title.ttf" })
UI.Image("Assets/Textures/Panel.png", 0, -40, 480, 120, { Anchor = "Bottom", Slice = Vec4(12, 12, 12, 12) })
```

Immediate-mode widgets are drawn and take input like the widget components (with built-in default colors and the
components' default tints; a slider's label is drawn centered on it), and return what the user did:

- `UI.Button(label, x, y, width, height [, options])` — true on the frame the button is clicked
- `UI.Checkbox(label, checked, x, y, width, height [, options])` — the new checked state (options add
  `CheckColor`)
- `UI.Slider(label, value, min, max, x, y, width, height [, options])` — the new value (options add `Step`,
  `FillColor`, `HandleColor`, `HandleWidth`, `Vertical`); `min < max`, and `value` must lie between them

Options for all three: `Id`, `Anchor`, `Pivot`, `Interactable` (default true), `Color` (background, box or
track), `TextColor`, `Size` (label font size; default 60% of the height, at most 32), `Font`. A widget is
identified across frames by its `Id`, which defaults to the label: two widgets with the same id in one frame are
an error (give one an `Id`; a slider without a visible label needs one). A label that changes (`"Volume 40%"`)
needs a stable `Id`, or the widget loses its hover, hold and focus whenever the text changes. A widget drawn
disabled ignores input that arrived while it was enabled. The width and height must be
positive. A widget takes input from the frame after it is first drawn, so draw it every frame; it lasts while it
is drawn. A frame takes at most 4096 immediate-mode widgets.

```lua
function Menu:OnUpdate(dt)
    if UI.Button("Play", 0, -60, 320, 64, { Anchor = "Center" }) then Scene.Load("Assets/Scenes/Level1.bscene") end
    self.Music = UI.Checkbox("Music", self.Music, 0, 20, 320, 40, { Anchor = "Center" })
    self.Volume = UI.Slider("Volume", self.Volume, 0, 1, 0, 80, 320, 32, { Anchor = "Center", Step = 0.1 })
end
```

### Clipping, transforms and sprite sheets

`UI.MeasureText(text [, size | { Size=32, Font="", Width=0 }])` returns a Vec2 in canvas units, using
UI.Text's newline and word wrapping rules. Width zero disables wrapping. Empty text measures zero.
Measurement is available in headless sessions.

`UI.PushClip(x, y, width, height)` intersects a canvas rectangle with the current clip;
`UI.PopClip()` restores the previous clip. Drawing and immediate widget hit testing obey this stack.
Clips reset each frame; popping an empty stack is an error. At most 256 clips may nest.
Each protected script callback (including timers, events and coroutine resumes) restores its caller's
clip stack on return, error or yield. Balance pushes and pops within that callback; an imbalance
logs a warning naming the script, once per instance and callback until hot reload.

A UIRect's `ClipChildren` clips descendants to its transformed axis-aligned bounds. Nested clips
intersect. `Rotation` is clockwise about the pivot, in degrees in component JSON and Lua (radians in
C++), within ±360000 degrees. Each `Scale` axis is 0.001..1000. Rotation and scale apply to descendants.
`UI.GetRect` returns the untransformed layout box; rendering and pointer hit testing apply the hierarchy's
transforms. Scroll views clip descendants automatically. UI.Rect, UI.Image and UI.Text options also accept
`Rotation` (degrees) and `Scale`, applied about their `Pivot`.

UIImage and UI.Image options support `UVMin` and `UVMax` (each coordinate 0..1; reversed axes flip the
image), plus integer `SpriteColumns` and `SpriteRows` (1..4096), and zero-based `SpriteFrame` less than
their product. Cells run left to right, then top to bottom within the UV rectangle. Nine-slice borders
are measured within the selected cell.

UI hierarchy transforms have a finite numeric envelope: canvas coordinates and matrix terms remain
within ±1e9, and inverse linear terms within ±1e12. A transform beyond that envelope, or a singular
transform, skips its subtree with a warning. Ordinary tiny transforms retain inverse hit testing.

### Fonts

`Font` takes a TrueType file in the project (`.ttf`, or `.otf` with TrueType outlines). Each file is loaded
once and drawn at any size. A font that cannot be read, or is not a TrueType font (CFF outlines,
collections, fonts without a Unicode character map), logs an error once and falls back to the built-in
font until the file changes (a font that loaded is kept). Every font is checked before it is used; glyphs
whose data could crash the font rasterizer draw blank, with a warning (also shown by the inspector and
`ui.layout`). Fonts are files up to 32 MB.

## Audio

An `AudioSource` component plays a project-relative clip (WAV, FLAC, MP3, Ogg Vorbis or Opus, told apart by content rather than name; `project.validate` reports others) while the scene plays: from
the start with `PlayOnStart`, or when a script calls `e:PlayAudio()` (which restarts it from the beginning).
Every field except the effects (`Doppler`, `LowPass`, `ReverbSend`, `HighPass`, `Echo`, `Distortion`, `Occlusion`) and `Priority` is read when the clip is loaded; changes
apply on the next `e:PlayAudio()`, which stops the current sound first even when the new one cannot play. The
effects apply while the sound plays: set them with `SetComponent` at any time. `PlayOnStart` sources (on play start, and those a
`Scene.Load` adds) are loaded before the scripts' `OnCreate`, where they already report
`e:IsAudioPlaying()`, and start sounding right after it: bus volumes set there apply from the first sample,
and `e:StopAudio()` there keeps a source silent. `e:PlayAudio()` and `e:StopAudio()` raise an error on an
entity without an `AudioSource`; `e:PlayAudio()` returns false (with the reason in the log) when the source
cannot play.

| Field | Meaning |
|-------|---------|
| `Volume` | Linear gain: a finite number >= 0 (0 = silent, 1 = unchanged, above 1 amplifies) |
| `Pitch` | Playback speed, a finite number > 0 (2 = twice as fast and an octave higher) |
| `Spatial` | Positioned at the entity, panned by direction and faded with distance from the listener (the first active `AudioListener`, or the primary camera) |
| `MinDistance`, `MaxDistance` | Full volume up to `MinDistance` (> 0), then `MinDistance / distance`, no quieter beyond `MaxDistance` (>= `MinDistance`; equal distances turn fading off) |
| `Bus` | `"Master"`, `"Music"`, `"SFX"` (default) or `"UI"` (see Mixer buses) |
| `Stream` | Decode the clip a second at a time while it plays instead of loading it whole: for music and long ambience |
| `Doppler` | Strength of the Doppler shift, 0 to 2: 0 (default) = off, 1 = physical. Spatial sources only (see Effects) |
| `LowPass` | Low-pass cutoff in Hz, 10 to 20000, muffling the sound (behind a wall, under water); 0 (default) = off. The cutoff used is at most 0.45 times the output's sample rate |
| `ReverbSend` | Share of the sound fed to its bus's reverb, 0 (default) to 1; the dry sound is unchanged |
| `Occlusion` | How much a solid body between the source and the listener lowers and muffles the sound: 0 (default) = off, 1 = fully. Spatial sources only (see Effects) |
| `Priority` | An integer, default 0: which sounds keep playing when there are too many, higher first (see Voices) |

Clips that are not streamed are decoded when they load and shared while any sound uses them. Positions
that are not finite, or beyond a billion units on an axis, never reach a sound: `e:PlayAudio()` and
`Audio.PlayOneShot` refuse them (logged), and a playing source or the listener keeps its last position. Invalid values
are rejected with an error by `SetComponent`, scene files and the automation API.

**Voices.** At most `MaxVoices` sounds are mixed at once (a project setting, 64 by default: `project.set maxVoices` or
Project Settings). Every frame the sounds with the highest `Priority` win, then the loudest at the listener, by volume,
bus, distance and occlusion.

- A source that loses goes silent but keeps its place: `e:IsAudioPlaying()` stays true, its clip runs on by the clock, and
  it fades back in where it would be once there is room.
- A one-shot that loses ends, or never starts. `Audio.PlayOneShot` still returns true.
- `Audio.GetStats()` returns `Playing`, `Silenced`, `Dropped` (one-shots, since play started), `MaxVoices` and
  `LimiterReduction`, as does the `audio.stats` command. Give music and dialogue a `Priority` so that a crowded fight never
  silences them.

**Limiter.** Sounds that add up past full scale are turned down together, just before the peak, instead of distorting. It
works after `Master`, is always on, leaves a mix within full scale unchanged and delays the output by 2 ms.
`LimiterReduction` says by how many dB it turns the mix down now; if that is often more than a few, lower your volumes.

**Mixer buses.** Every sound plays through a bus: `Music`, `SFX` or `UI`, which all feed `Master` (a source
can also play on `Master` directly). A sound's level is its own volume times its bus's volume times
`Master`'s. Bus volumes belong to the play session: each starts at 1 when play starts, keeps its value
through `Scene.Load` and is forgotten when play stops, so apply saved settings in `OnCreate`:

```lua
function Menu:OnCreate()
	Audio.SetBusVolume("Music", Storage.Get("MusicVolume", 0.8))
end

function Menu:OnMusicVolumeChanged(slider, value) -- a UISlider's OnValueChanged
	Audio.SetBusVolume("Music", value)
	Storage.Set("MusicVolume", value)
end
```

- `Audio.PlayOneShot(clip [, position [, volume [, bus [, options]]]])` — fire and forget, on `bus` (default `"SFX"`);
  3D when a position is given (pass `nil` to skip it). Returns false when the clip cannot be loaded or
  audio is unavailable. One-shots are never streamed. `options` accepts numeric `LowPass`, `ReverbSend`, `HighPass`, `Echo`, `Distortion`, `Occlusion` and `Priority` values with the same ranges as AudioSource. Unknown/non-numeric, non-finite, or numbers outside float range raise an error; invalid ranges return false with a log. Effects are fixed for that one-shot, and echo voices retain a bounded three-second tail.
- `Audio.SetBusVolume(bus, volume)`, `Audio.GetBusVolume(bus)` — `bus` is `"Master"`, `"Music"`, `"SFX"` or
  `"UI"`; `volume` is a linear gain like `Volume`. `SetBusVolume` returns true, or false (logged) if the bus
  could not be created.
- An unknown bus name or a volume that is negative or not finite raises an error, as does any `Audio.*`
  call outside play ("audio is not running").

`AudioReverbZone` defines a spherical room at its entity's world position (`Radius` 0.001..1e6 world units, independent of transform scale). `BlendDistance` (0..Radius) fades inward from its boundary. Containing enabled zones blend in increasing `Priority` order (descending UUID on ties), so higher priorities and lower UUIDs fade over the room beneath them. Their `RoomSize`, `Damping`, `Width` (0..1) blend over the baseline from `Audio.SetReverb`, which is restored outside all zones. Partial `SetReverb` patches always read this baseline; `Audio.GetReverb` reports the effective room after zone blending. Zones change room settings, not source send levels.

`HighPass` removes low frequencies (6 dB/octave, 0 disables, otherwise 10..20000 Hz capped below output Nyquist). `Echo` (0..1) mixes a 250 ms delay with 0.35 feedback. `Distortion` (0..1) blends soft clipping with the dry signal. Parameters glide over about 10 ms; the order is high-pass, distortion, echo, low-pass, reverb send. Finished entity sources suspend the continuous stage after their tail (0.1 s for filters/distortion, 3 s for echo); replay starts a fresh chain.

**Effects.** A source's effects follow its component while it plays, so scripts can drive them every frame:

- *Low-pass* (`LowPass`): a 12 dB-per-octave filter that glides to a new cutoff (most of the way within about
  10 ms, settled within about 100 ms), so it can follow a value that changes every frame without clicks.
- *Occlusion* (`Occlusion`): one ray a frame from the listener to the source. While it hits a solid body, the sound fades
  within some tenths of a second towards half its level and a 500 Hz low-pass (both scaled by `Occlusion`; the lower of
  this and `LowPass` applies), and back when the way is clear. Triggers, characters, the source's and the listener's own
  parents and children, and anything within 0.1 units of the source do not count. It is one ray, so sound does not bend
  around corners. See `Samples/FirstPerson`.
- *Reverb* (`ReverbSend`): each bus gets one reverb the first time one of its sources sends to it. Its
  output returns into that bus, so the bus volume scales the reverb too; turning a send down lets the tail
  ring out. One room setting applies to every bus's reverb; it belongs to the play session like the bus
  volumes (defaults when play starts, kept through `Scene.Load`):
  - `Audio.SetReverb({ RoomSize = 0.85, Damping = 0.1, Width = 1 })` patches the given settings (each 0
    to 1: larger rooms ring longer, damping dulls the tail, width spreads it in stereo). Unknown or
    non-string keys, non-numbers and values outside 0..1 raise an error, and nothing changes.
  - `Audio.GetReverb()` returns the effective zone-blended settings as a table. Partial `SetReverb` calls patch the session baseline, without reading zone-blended values from `GetReverb`.
  The reverb handles mono and stereo output at 22.05 to 176.4 kHz: on other devices (surround) the sends
  are dropped (logged once per bus) and the sounds play dry.
- *Doppler* (`Doppler`): pitch rises while a source and the listener approach each other and falls as
  they part. Velocities come from physics where possible: the entity's own dynamic or kinematic body or
  character, else its closest ancestor's (a camera on a character moves with it; only the linear velocity
  counts), else its change in world position over the frame (also for a static body a script moves).
  Speeds are capped at 100 units per second so a teleport does not read as a sonic boom, and placing an
  entity in `OnCreate` is not a movement.
  `e:GetAudioDopplerPitch()` reports the shift the last update set up. One-shots are never shifted.

```lua
-- Occlusion: muffle the generator when a wall is between it and the player's camera. OnLateUpdate runs after
-- physics, so the ray sees where the player ended up this frame.
function Game:OnLateUpdate(dt)
	local from = self.Camera.WorldPosition
	local to = self.Generator.WorldPosition
	local hit = Physics.Raycast(from, to - from, from:Distance(to), self.Player)
	local blocked = hit ~= nil and hit.Entity ~= self.Generator
	self.Generator:SetComponent("AudioSource", { LowPass = blocked and 600 or 0 })
end
```

## Smooth motion at any frame rate

Physics moves bodies and characters in fixed steps (60 a second by default), and frames rarely fall on them: some frames
show two steps, some none, and a moving character shakes against a camera that glides. `InterpolatePhysics` (`project.set
{"interpolatePhysics": true}` or Project Settings) shows them between their last two steps instead, up to one step late. It is
off by default and applies from the next play.

- `OnUpdate` always sees the simulated poses. `OnLateUpdate`, animation events, attachments, IK, spring bones, particles and
  sounds see the shown ones, and so does the camera: **follow an interpolated entity from `OnLateUpdate`**, never from `OnUpdate`.
- Move and place such entities from `OnUpdate`. What `OnLateUpdate` writes is kept, but it starts from a pose up to a step old.
- Setting a position shows at once, without a glide. Queries (`Physics.*`), saves, snapshots and the network use the simulated
  poses.
- Dynamic bodies interpolate position and rotation, characters only their position: a rotation a script sets shows in the same
  frame. Kinematic bodies are shown where scripts put them, and active ragdolls at their last step.

## Debug drawing, time, logging, game

- `Debug.DrawLine(from, to [, color])`, `Debug.DrawArrow(from, to [, color])`,
  `Debug.DrawBox(center, halfExtents [, color])`, `Debug.DrawSphere(center, radius [, color])` — drawn
  this frame only
- `Time.GetDelta()`, `Time.GetElapsed()`, `Time.GetFrame()`
- `Time.SetScale(scale)`, `Time.GetScale()` — how fast game time runs, from the next frame on: 1 is normal, 0.3 slow
  motion, 0 a pause (at most 10). Physics, animation, particles, timers, coroutines and the `dt` of `OnUpdate` and
  `OnLateUpdate` follow it; while it is 0 no timer or coroutine runs, `WaitFrames` and bare yields included, so animate a
  pause menu in `OnUpdate`. Scripts still run while it is 0, with a `dt` of 0, so do not divide by it, and skip reading the
  player's input there. Widgets, input and sound do not follow it: a pause menu works, and music plays on.
  `Time.GetUnscaledDelta()` is the frame's real length, for what moves in such a menu. The scale goes back to 1 when play
  starts and in every scene that `Scene.Load` loads. During a network session `SetScale` is an error, and starting one
  sets it to 1.

```lua
function PauseMenu:OnUpdate()
	if Input.IsKeyPressed("Escape") then
		local paused = Time.GetScale() > 0
		Time.SetScale(paused and 0 or 1)
		self.Panel:SetComponent("UIRect", { Visible = paused })
	end
end
```

- `Log.Trace/Info/Warn/Error(...)`, `print(...)` (to the engine log / editor console)
- Lua `warn(...)` sends enabled warnings to the same log. `warn("@on")` enables them and
  `warn("@off")` disables them (the Lua default); fragments in a multi-argument warning are joined.
- `Game.Quit()` — ends the game (the runtime exits, the editor leaves play mode)
- `Game.GetInfo()` — `{Name, Version, Company}` from the project settings (`project.set name/version/company`),
  for title screens and credits
- `Game.IsHeadless()` — `true` when the game renders nothing and has no window, so nobody plays at this machine: the
  runtime's `--headless` (a dedicated server or a headless client) and the `suevite` CLI; `false` whenever it renders:
  the editor, a windowed runtime and an `--offscreen` one (no window, but it renders, as the GPU tests do). With
  `Network.IsHost()` it tells a dedicated server, where a game usually spawns no player for the host

## Property animation

`PropertyAnimation` stores timelines for fields of components on the entity holding it, or on another entity of the
scene: numbers (scalars and 2–4 lane vectors), integers, booleans, strings, enums and asset references. The Property
Animation editor panel lists every field it can animate from `ComponentRegistry`. Capture Key records the current
serialized value at the normalized timeline cursor, from the entity its Target names;
Sample/scrubbing applies the timeline to the current scene and supports editor Undo. The inspector exposes the same
Duration, Speed, Looping, PlayOnStart, Tracks, Stepped and Keys fields. Key Value is a four-lane vector: scalars use X
and vector fields use the first N lanes; integer keys hold a whole number in X (0 to 16777216, which a float lane holds
exactly; a larger value is not captured), boolean keys 0 or 1 in X, string and enum keys use `Text` (at most 1024
bytes; an enum key must be one of the field's values) and asset keys use `Asset` (at most 1024 bytes; empty clears the
field). Integer, boolean, string, enum and asset tracks always step, whatever
their `Stepped` says (Capture Key creates them Stepped). Quaternion rotation fields are identified by registry
metadata (`quaternionRotations` in `component.types`): keys hold Euler degrees, but sampling uses shortest-arc
quaternion slerp, including rotations beyond 90° and across ±180°. Use intermediate keys for turns exceeding
180°. Stepped rotation tracks hold the preceding orientation. Scalar angles remain ordinary numeric tracks.
Quaternion keys hold the registry's Euler serialization, whose angles always rebuild the orientation; at gimbal lock (yaw
±90°) it writes one canonical form (roll 0, yaw exact, pitch on a 0.0001° grid, 180 rather than -180), so a saved rotation
reads back and saves as the same text.

`Target` is the entity a track animates; 0, the default, is the entity holding the timeline. `component.set` and
`animation.key {target}` also take an entity name there. Prefab and scene copies follow it like any entity reference: a
copied tree animates its own members, and a member deleted from its prefab leaves the track failing, as it does in a new
instance, until the prefab or the track is repaired. A sample fails, naming the track, when the entity or its component is
not there; the inspector and `scene.info` warn about such tracks, and `project.validate` reports a keyed track whose
`Target` is not in its scene, as an error in a scene and a warning in a prefab file. Tracks are one value to prefab merges:
when one of an instance's aims outside the prefab, `prefab.apply` leaves `Tracks` as the prefab has it, or if the prefab has
no `PropertyAnimation` yet leaves that track out, and says so. Components are patched in order of target ID, then name.

```lua
-- A switch dims every lamp it names, and shows it on its own panel.
local tracks = {
    { Component = "PointLight", Field = "Intensity", Target = Scene.FindEntityByName("Lamp").ID,
      Keys = { { Time = 0, Value = { 8, 0, 0, 0 } }, { Time = 1, Value = { 0, 0, 0, 0 } } } },
    -- A texture flipbook: asset keys step, and starting the timeline loads their textures.
    { Component = "Material", Field = "AlbedoMap",
      Keys = { { Time = 0, Asset = "Assets/Textures/Off.png" }, { Time = 0.5, Asset = "Assets/Textures/On.png" } } },
}
self.Entity:AddComponent("PropertyAnimation", { Duration = 2, Looping = false, Tracks = tracks })
```

Asset keys persist as UUID references, move with `asset.move` and are checked by `project.validate`, like any asset
field. Starting a timeline (its first update, or `Control`) requests the textures, models and materials its keys name, so
in a renderer that streams a flipbook's textures load ahead of their keys rather than on first use; other assets load when
their component reads them. A track that swaps a `MeshCollider`'s borrowed `Mesh` rebuilds that body; `Script` and `Prefab`
components cannot be animated.

`Field` is a top-level field (`Translation`) or a path into list elements: `List[selector].Field`, nested as deep as
the lists go (`Layers[Upper].Weight`, `Chains[Hair].Colliders[0].Name`). A selector of only digits is an index; any
other selector picks the element whose unique name field (the `Name` of layers, chains and blend spaces) matches it, so
`Layers[Upper]` keeps following the layer when layers are reordered (the panel picks elements by name when the name
is usable: nonempty, not only digits, without `]` and used once; otherwise by index). A sample fails, naming the track,
when the element is not there. Tracks into the same list compose, and each list is patched once per sample, with the
component's own validation and update signals (a nested Animator layer weight, for instance, applies at once, as when a
script sets it). Tracks that reach the same field through different spellings (`Layers[0].Weight` and
`Layers[Upper].Weight`) follow the same-field rule below, and Capture Key finds the existing track by the field it
reaches, whichever way its path is written.

Empty tracks do nothing; targets must exist when sampling (the inspector and `scene.info` warn about tracks whose
entity, component or list element is not there). Entity, object and list fields, the names that identify list elements,
and multi-value booleans and enums are excluded. A key's `Text` must be empty on fields other than strings and enums, and
its `Asset` on fields other than asset references, so a string key on a boolean track is an error rather than `false`.

Physics configuration can be animated too, field by field: the fields a body, character, joint or ragdoll takes in place
(`liveFields` in `component.types`), so playing a track keeps contacts and joints. A changed value wakes a dynamic or
kinematic body, and a changed surface or collider on a static or kinematic body also wakes what rests on it; a held key
changes nothing. A resting crate whose `Friction` or
`BoxCollider.HalfExtents` animates raises no `OnCollisionEnd` while it stays touching, and a floor that turns to ice sets
what sleeps on it sliding. The rest (`RigidBody.Type`, `IsTrigger`, `FixedRotation` and `Layer`, a joint's `Type`, `UseLimits`,
bodies, anchors and axes, `CharacterController.Layer`, a mesh collider's `Mesh`, `MeshIndex` and `Convex`, a ragdoll's
`Enabled` and structure) would rebuild the object or start or end the ragdoll, so a track on them is refused with the reason. The same in-place path serves `SetComponent`: writing a live field
from a script keeps contacts too, and writing the values a component already has does nothing, not even waking the body.
A `Ragdoll.MotorStrength` track that changes the value ends a fade `SetRagdollMotorStrength` started, like any write of a
new value. Animate Transform on
a kinematic rigid body to move a physics platform or door.

Keys use strictly increasing normalized Time in [0,1], with a maximum of 256 keys per track and 64
tracks per timeline. Tracks reaching the same field of the same entity use the last nonempty one. Key capture edits that winning track,
falling back to the last matching empty track only when all matches are empty. Sampling holds the first/last value outside the keys'
interval. Linear interpolation is the default; Stepped holds the left key until the next key's time.
Changed samples use the component's existing validator and update signals. Patches matching serialized values are skipped; quaternion orientation comparisons allow float roundoff. Fields of the same component
are applied together; when a component rejects its patch, components patched earlier, in order of target ID then name, may already have changed.
No missing target component is implicitly added.

Playback runs after script OnUpdate and before skeletal animation and physics in Play/Simulate.
Consequently a dynamic body, skeletal root motion, IK or a later script can override the sampled transform.
Clocks belong to the running scene, respect scene pause/stepping, and never serialize. PropertyAnimation patches
restart the clock according to PlayOnStart. Duration is seconds in (0,86400], Speed is [0,1000].
Nonlooping playback holds its final sample and stops; looping playback wraps to zero at Duration.
A failed sample logs once and suspends that timeline until its component is edited or a successful
Play/Stop/Seek repairs it. Failure also stops the clock: a successful Seek repair stays stopped, Stop repairs at zero and stays stopped, and Play repairs and restarts. Other entities' timelines continue.

`e:ControlPropertyAnimation(action, [time])` returns true on success and raises on invalid input or
sampling failure. Actions are `Play` (restart and sample zero), `Pause`, `Resume`, `Stop` (sample zero
and stop), and `Seek` (sample normalized time in [0,1] without changing play/pause). Time defaults to
zero. Pause/Resume reject suspended timelines with an error explaining the repair actions.
`e:GetPropertyAnimationStatus()` returns `{time, playing, failed, error}` without creating a clock;
`time` is normalized and `error` retains the last failure until a successful repair or component edit.
The entity needs a PropertyAnimation and a running Play/Simulate scene. Automation clients use
`animation.control` (also supports `Status`, returning normalized time, playing, failed and error),
`animation.key` and `animation.sample`. The latter samples without changing the runtime clock.

### Animation graph authoring

The Animation Graph panel opens `.banimgraph` files by Content Browser double-click or
`editor.animation_graph`. Its state diagram marks the initial state; clicking a state edits its clip
or blend-space source, loop and root-motion flags and blend axes. Parameters and ordered transitions
are edited below, including typed conditions, fade durations and optional exit times. Higher Priority
and Lower Priority change transition array order. Renames update references; deleting a state deletes
its edges, and deleting a parameter deletes dependent edges rather than broadening their conditions.
Names commit when text editing finishes, so intermediate empty or colliding names can be typed; a refused
rename keeps the refused text pending, reports an error and leaves the committed graph unchanged. Correct the text or press Escape to cancel; Save remains blocked. `editor.animation_graph` reports externalChange and error
alongside dirty/valid state.
Undo Graph/Redo Graph first cancel pending name text; otherwise they navigate the draft history. Save validates through `AnimationGraph::FromJson` and
`asset.write`; Revert reloads the file. Opening
another graph with unsaved edits fails until Save/Revert. Clean drafts follow file reloads; dirty drafts
report conflicts, with Save explicitly replacing the disk version. Project changes discard the old draft.
Applying a graph to the selection sets Animator.StateMachine; Play previews the saved graph.

## Skeletal animation

An `Animator` component draws a whole glTF model under one entity. `Mesh` is the asset path;
`Clip` selects the initial clip (empty selects the first; it may also name a blend space, see Blend spaces); `PlayOnStart` and `Looping` default to true;
`Speed` defaults to 1 and accepts 0..100; `CastShadows` defaults to true. Importing a model with skins
or animation creates this component on the imported root. Static imports retain their entity hierarchy.
The inspector, component commands and generic Lua component access share these fields.

```lua
local actor = Scene.CreateEntity("Fox")
actor:AddComponent("Animator", { Mesh = "Assets/Models/Fox.glb", Clip = "Walk" })
actor:CrossFadeAnimation("Run", 0.25)
```

Alternatively, use a persistent two-clip blend. Starting it replaces any crossfade; later updates to
the same pair preserve both clocks:

```lua
actor:BlendAnimations("Walk", "Run", 0.7)
```

| Function | Behavior |
|---|---|
| `e:GetAnimationClips()` | Array of selectable clip names. Unnamed clips use `AnimationN`; duplicates receive numeric suffixes. |
| `e:PlayAnimation([clip])` | Restarts the selected clip at 0, clears blending, returns success. Omitted/nil/empty selects the first clip; other argument types raise an error. |
| `e:CrossFadeAnimation(clip, seconds)` | Starts the target at 0 and fades from the current pose. When leaving a single clip, outgoing and target clocks advance. Interrupted fades, blends, and stopped poses fade from a fixed snapshot of the visible pose. Zero duration acts as Play. Returns success. |
| `e:BlendAnimations(first, second, weight)` | Persistent local-TRS blend, weight 0..1 toward the second clip. New pairs start at 0; changing only weight preserves both clocks. Returns success. |
| `e:PauseAnimation([paused])` | Freezes/resumes active clocks and transitions. False does not restart a stopped animator; use PlayAnimation. Defaults to true; only boolean or nil accepted. |
| `e:StopAnimation()` | Stops, disables an active state machine, clears blending, resets time, and displays the authored rest pose. |
| `e:SetAnimationTime(seconds)` | Seeks to nonnegative finite seconds, clamped to each active clip's duration, without changing pause state or fade progress. Returns success. |
| `e:GetAnimationTime()` | Target/current clip time in seconds (the second clip for a persistent blend). |
| `e:GetAnimationDuration()` | Target/current clip duration, or 0 if none. |
| `e:IsAnimationPlaying()` | Whether playback is advancing; speed 0 still counts as playing; false while a blend space cannot play. |

All functions require a running scene and an Animator on the entity. A missing asset yields empty
clips, zero times, false queries/operations. Unknown clips or invalid numeric parameters return false
without changing existing playback. Failures are logged with the operation and clip name or invalid value. Non-looping clips hold their final pose; looping clocks wrap by
clip duration, including large timesteps. Enabling Looping after a clip finishes does not restart it;
call PlayAnimation. Play, CrossFade, Blend and PlayBlendSpace unpause playback. Empty clip names select the first
clip in Play, CrossFade and Blend. Crossfade duration is scene time, independent of Speed.
`Speed` and `Looping` updates apply immediately; changing `Mesh` or the configured `Clip`, asset reload,
or removing/re-adding Animator resets playback according to `PlayOnStart`. With PlayOnStart false,
the selected clip is held at time 0 until played. Edit mode shows the authored rest pose, unless `Preview` is on.

**Edit-mode preview.** With the Animator's `Preview` on, the editor plays it in the scene view while editing (regardless
of `PlayOnStart`): its clip or state machine (a state machine at its parameters' defaults, so its blend-space states
sample at those values; a `Clip` naming a blend space plays it at (0, 0)), layers (clips and graphs), inverse kinematics
(script-free targets: `FollowTarget` chains follow `Target`; foot locks work, and `Ground` chains stand on the scene's static
bodies, as they will in Play, without a physics world) and spring bones (they swing as the entity is moved in the editor and stay outside the component's colliders
and, with `CollidePhysics`, the scene's static bodies; bodies that move wait for Play). The preview never changes the scene: root motion plays in place (the entity stays where
it was authored), events are not delivered, and ragdolls and bone attachments wait for Play. Component edits
apply at the next frame; turning `Preview` off returns the rest pose, and Play starts every Animator afresh.

`LODDistance` (default 0, disabled) and `LODInterval` (1–60 updates, default 1) opt into
pose LOD beyond that world-space distance from the primary scene camera. Without a primary camera,
poses evaluate every update. Distant rigs retain their last sampled pose between evaluations;
clocks, transitions, events, layer clocks and root motion still advance every update. IK and spring
solvers continue at full rate on that pose; attachments follow the displayed joints. Returning near
the camera or a zero-time update evaluates immediately. Explicit Play, Seek and blend operations
still update the pose immediately. Crowd pose jobs join before physics and late animation passes;
asset resolution, graph control and event collection remain on the main thread.

Playback also runs in Simulate, respects scene pause/step, and advances after `OnUpdate` and before physics;
attachments update after `OnLateUpdate`.
State belongs to the play scene and is not serialized or included in `scene.hash`; copies start fresh.
Persistent entities retain playback across `Scene.Load`. Clips authored on other skeletons play through
`ClipLibraries` (see Clip libraries and retargeting). Animated node motion
is relative to the entity; physics uses the entity's colliders, not
deformed triangles.

### Hiding parts of a model

Character files often carry every weapon and helmet at once. `Animator.HiddenNodes` lists the nodes that are not drawn and
cast no shadow, each with the nodes below it:

```lua
-- Sheathe the sword: the shield and the body stay.
knight:SetComponent("Animator", { HiddenNodes = { { Node = "1H_Sword" }, { Node = "2H_Sword" } } })
```

The list is replaced as a whole, applies at once and does not restart the clip. Joints keep animating, so bone attachments and
colliders on a hidden part stay. A skinned mesh hides by its own node, not by the joints that bend it. A name the model does not
have hides nothing and is an animation warning (`scene.info`).

### Clip libraries and retargeting

`Animator.ClipLibraries` lists models whose clips the Animator also plays, such as a shared library of Mixamo clips
downloaded without skins, retargeted onto the Animator's own skeleton:

```lua
-- Each library's clip renamed "Run" and "Jump" before export (see below).
hero:SetComponent("Animator", { ClipLibraries = { { Mesh = "Assets/Animations/Mixamo/Run.glb" }, { Mesh = "Assets/Animations/Mixamo/Jump.glb" } } })
hero:CrossFadeAnimation("Run", 0.2)
```

Library clips keep their glTF animation names (not their file names) and join the model's clips everywhere a clip is
named: `Clip`, `PlayAnimation` and the other playback functions, blend space samples, layers, events and state machine
states. The model's own clips come first, then each library's in order; a library clip whose name is already taken is
hidden (the inspector and `scene.info` say which). Mixamo downloads name every take `mixamo.com`, so rename each clip
before export (in Blender, the action name) or only the first library's plays.

Joints pair up by the library entry's `Joints` (`{ Mesh = "...", Joints = { { Source = "mixamorig:Spine2", Target =
"spine_05" } } }`; each source and each target appears once, and an entry that names a missing joint, lacks one of its two names
or reuses a paired joint is warned about), then by equal names ignoring `namespace:` and
`Armature|` prefixes (so `mixamorig:Hips` matches `Hips`), then as the same humanoid bone across Mixamo, Unreal,
Unity, Blender (Rigify deform bones, numbered spine included), VRM and 3ds Max biped naming (hips, spine, chest, upper
chest, neck, head, and per side shoulder, upper and lower arm, hand, upper and lower leg, foot, toes). Every node takes
part, not only skin joints; a paired joint given as a glTF matrix cannot be animated and is warned about. Unpaired
joints keep their rest pose.

Pairs shared by many Animators (every character rigged one way, every library downloaded from one source) go in a
`.bjointmap` file named by the entry's `JointMap`:

```json
{ "Joints": [ { "Source": "mixamorig:Spine2", "Target": "spine_05" }, { "Source": "mixamorig:LeftArm", "Target": "upperarm_l", "Offset": [ 0, 0, 40 ] } ] }
```

The Joint Map window edits these files: double-click one in the Content Browser, or New Joint Map... in its context menu. It
lists the pairs with combo boxes over the joints of a library model and an Animator's model (those of an Animator that uses
the map, else the selection's), says what those models make of the unsaved pairs (joints mapped, humanoid bones unmatched,
warnings), and List Automatic Matches adds what name and humanoid matching find to the unsaved draft as pairs, saying what it
left out (a joint another pair already names, the 256-pair limit, a name two nodes share). `editor.joint_map` opens it
for agents, and `animator.match_joints` reads the same matching from two models and a saved map with no Animator.

Every entry names both joints, and each source and each target appears once (`asset.write` and `project.validate` reject
other files). The file's pairs follow the entry's own `Joints`: an inline pair overrides every file pair that names one
of its joints (a map pair is dropped when a complete inline entry has the same `Source` or the same `Target`; entries
still missing a name drop nothing). Joint maps are saved by identity and follow `asset.move` like other asset references; a map that cannot
load makes its library add no clips (rather than pairing by name alone and posing joints wrongly), and an edited map
retargets the library again on the next update.

Each paired joint turns in model space by its source joint's turn away from the source rest pose, so skeletons whose
joints have different axes and rest orientations still pose alike. Skeletons authored in different rest styles (an
A-pose library on a T-pose character) need a reference pose: `ReferenceClip` names a clip of the library whose pose at
`ReferenceTime` seconds stands like the model's rest pose, and `ModelReferenceClip` a clip of the model (its own clips,
not other libraries') whose pose at `ModelReferenceTime` stands like the library's rest pose. Either replaces its
skeleton's rest orientations as the pose joints turn from; positions keep the rest pose, so limb lengths and the root's
scale do not change. A single-frame clip of the matching pose is enough (`{ Mesh = "...", ReferenceClip = "TPose" }`).
A library with no such frame turns joints by hand instead: a pair's `Offset` (in `Joints` or the `.bjointmap`) is how that
source joint turns so the library stands like the model at rest, in degrees about the library model's fixed axes (X, then Y,
then Z), which do not depend on how the rig's joints are oriented. On a model facing +Z with its left arm on +X, lifting an A-pose arm 40
degrees to a T-pose is one pair (`{ Source = "mixamorig:LeftArm", Target = "upperarm_l", Offset = Vec3(0, 0, 40) }`; the right
arm takes -40): joints below turn along, and an offset
further down applies after its parents', in the same axes. Offsets add to `ReferenceClip`'s pose when both are set. They apply
only through a pair that took effect (joints matched automatically have none, so list the ones that need one), and an inline
pair that overrides a map pair replaces its offset too. `animator.retarget` shows a pair's `offset` when it has one.
A joint the clip leaves alone that a reference corrects still plays corrected when the clip is the base, but a layer
playing the clip leaves that joint to the poses below, as for any joint the clip does not animate.
A reference clip that is not there makes the library add no clips; a time past the clip's end takes its last pose, with
a warning; a nonzero time without its clip is also warned about (the rest pose is used). Paired joints keep the target's rest translation, so limbs keep their length. The hips (or
the topmost paired node) also move by their source joint's displacement scaled by the ratio of the skeletons' leg lengths
(hips height above the lowest paired joint), so root motion matches the character's stride; a warning says when the hips
have nothing paired below them and move unscaled. Morph weight tracks keep their keys and move to target nodes of the
same name (ignoring namespace prefixes), matched by target name (a track that matches nothing is warned about). Joint tracks are resampled at the
source's key times (plus a 30 Hz grid when any track is cubic) and interpolate linearly (stepped when every source track
steps; in a mixed clip, stepped channels are also sampled just before each key, so they still jump instead of blending).

Clips are retargeted when an Animator first needs them (again after the model or a library reloads) and shared by
Animators with the same model and libraries. A clip past the decoded animation budget, one that moves no paired joint or
fails to bake, and an Animator's retargeted clips past 256 MiB are left out with a warning, and a later library may then
supply the name. A library that cannot load, has no clips, pairs no joint, has no finite rest (or reference) pose, names a
joint map that cannot load or a reference clip that is not there is logged as an error and adds no clips. Clip-not-found
errors name the model and how many clip libraries were searched.
`animator.retarget` (automation) lists each library's joint map and reference poses, its joint pairs and how they matched, the model's humanoid bones left
unpaired, the root's scale, the clips it adds or hides, and its warnings, resolved as playback resolves them but without
baking: a listed clip can still be left out when it fails to bake or passes the 256 MiB budget, which the log reports.

### Animation events

`Animator.Events` lists named markers on clip timelines: `{ Clip = "Walk", Time = 0.4, Name = "Footstep" }`
(`Clip` empty marks every clip; `Name` must not be empty; `Time` is seconds, finite and nonnegative). When
playback crosses a marker the entity's scripts receive `OnAnimationEvent(name, clip, layer)`, and automation
clients subscribed to `animation` events get `{name, clip, layer, entity, frame}`. `layer` is nil (null) for the base
playback; a layer with `Events` on fires these markers for what it plays, as described below.

- A marker fires when the clock moves over it: each update covers `[previous time, new time)`, so a marker at
  0 fires on the first update after `PlayAnimation`, and one at the seek target fires after `SetAnimationTime`
  (except at the end of a non-looping clip, which has nothing left to play). Seeks, stops and pauses skip what
  lies between; speed 0 fires nothing.
- A looping clip fires its tail (its end included) and then restarts at 0 on every wrap, so one long update
  fires every marker of every loop it covers, in order. A non-looping clip fires its end once.
- During a crossfade from a single playing clip both clips fire until the fade ends (the `clip` argument tells
  them apart); fades that start from a fixed pose (out of a blend, a blend space or an interrupted fade) fire only
  the target. With `BlendAnimations` each clip fires while its weight is above 0. In a blend space only the heaviest sample's clip
  fires, because its clips run in step and would repeat each marker; when the parameter makes another sample the
  heaviest, a marker near that moment can be skipped or repeated once.
- At most 64 events per Animator and frame are delivered, and 64 more from its layers together; the rest are dropped with a warning (for
  the base once per animation started, for a layer once until `PlayAnimationLayer`, naming the layer). A marker past the end of the playing clip does not fire for it (an empty-`Clip` marker still
  fires for longer clips); markers naming a missing or zero-length clip never fire. The inspector and `scene.info`
  warn about markers that can never fire.
- Events are delivered after `OnLateUpdate` and after this frame's pose and attachments are computed, before
  particles; a callback may change animation or remove the Animator safely. Within one update an Animator's
  events come clip by clip in the order playback crossed them (the current clip's before the outgoing clip's; for
  `BlendAnimations(first, second)`, `second`'s first). Simulate reports
  them to automation only (no scripts run there).

### Blend spaces

`Animator.BlendSpaces` places clips on parameter axes, e.g. a 1D locomotion space over speed:

```lua
actor:SetComponent("Animator", { MatchVelocity = true, BlendSpaces = { {
	Name = "Locomotion", Type = "1D", Samples = {
		{ Clip = "Survey", X = 0 },             -- Speed 0: stands still
		{ Clip = "Walk", X = 1.5, Speed = 1.5 }, -- m/s the clip moves at playback speed 1
		{ Clip = "Run", X = 5, Speed = 5 } } } } })
actor:PlayBlendSpace("Locomotion", 0, nil, 0.2)
function Player:OnUpdate(dt) self.Entity:SetBlendSpaceParameter(self.Speed) end
```

- 1D spaces interpolate between the two samples around `X` and clamp outside them; 2D spaces (`Type = "2D"`,
  e.g. strafing over X/Y velocity) use gradient band interpolation: a sample's weight is 1 at its position and
  falls to 0 at every other sample. Weights always sum to 1; samples at the same position share its weight. An
  empty sample `Clip` selects the first clip, and samples whose clip is missing get no weight (their share goes to
  the other weighted samples). Blend space names must be unique (the inspector's Add and Duplicate pick a fresh one).
- All clips run in step: one cycle lasts the weighted sum of their durations and each clip is sampled at the
  same fraction of its own length, so feet stay in phase. `SetBlendSpaceParameter` keeps that phase.
- `PlayBlendSpace` fades from the visible pose over `fadeSeconds` (default 0). While the same space is playing it
  only moves the parameter (the fade is ignored); a paused or finished one restarts. `PlayAnimation`,
  `CrossFadeAnimation`, `BlendAnimations` and `StopAnimation` leave the space; `PauseAnimation`,
  `GetAnimationTime`, `GetAnimationDuration` and `SetAnimationTime` act on its blended cycle.
  `GetBlendSpaceWeights()` returns `{ [clip] = weight }` (clips without weight at the parameter listed with 0; empty
  when no space runs or it cannot play). `SetBlendSpaceParameter(x)` without `y` keeps a 2D space's current Y.
- A space cannot play when it is missing or has no samples, or when no sample weighted at the parameter has a clip
  (e.g. after edits during play, or a parameter that sits on a sample whose clip is missing). Playback then holds
  its pose, `IsAnimationPlaying()`, `SetBlendSpaceParameter` and `SetAnimationTime` return false and the problem is
  logged when it appears or changes; it resumes as soon as the space can play.
- `Animator.Clip` may name a blend space: `PlayOnStart` then starts it at parameter (0, 0). A clip of the same
  name wins (the inspector warns). A blend space of that name added during play still starts, unless the Animator
  played something else first.
- **MatchVelocity:** with it on, the whole space plays at one rate that blends the plain `Speed` (for the weight
  of samples with `Speed` 0: standing, or unknown) with `Speed` x the entity's measured horizontal speed / the
  moving samples' weighted `Speed` (for the moving samples' weight), clamped to 0..100. A character moving faster
  than its run clip strides faster instead of sliding, and the rate eases in from idle. The speed is measured from
  the entity's world position (any mover: physics, characters, Lua), ignoring vertical motion and any horizontal
  move faster than 100 units/s between updates (teleports), and smoothed over about 0.1 s. A space of only moving
  samples freezes while the entity stands still.

### Bones

`e:GetBoneTransform(joint)` returns the world position, rotation and scale of the first node named `joint` in
the Animator's current pose (any glTF node, not only skin joints), or nil when there is none or the Animator's model
cannot animate (logged when the problem appears or changes, per joint). Animation advances between `OnUpdate` and physics, so `OnUpdate` sees the previous
frame's pose. `OnLateUpdate` sees this frame's sampled animation with the previous late overlays (IK, spring bones
and ragdoll physics); those overlays refresh afterward. `OnAnimationEvent` sees the final pose for this frame. Like the other Animator functions it raises an error on an
entity without an Animator.

A `BoneAttachment` component keeps an entity on a joint of another entity's Animator while the scene plays or
simulates (weapon in hand, hat on head): `{ Target = <entity ID, 0 = the parent>, Joint = "b_Head_05",
Translation, Rotation, Scale }` (the offset in the joint's space; `Rotation` in Euler degrees, as in component
data). Its world transform is set after physics and `OnLateUpdate`, also for children of other entities, and
attachments to attached entities update in dependency order within the frame. Edit mode keeps the authored
transform. Physics reads transforms before attachments update, so a Kinematic body on an attachment follows one physics
step later (its body is moved with a velocity, so it pushes what it hits); a Dynamic body is also moved by
physics (the inspector warns). Missing targets, joints or Animators, a Target inside the entity's own hierarchy
below it, attachment cycles and a zero scale or non-finite value above the entity (or in its resulting transform) are
logged once and leave the entity where it is.

### Animation layers

`Animator.Layers` plays clips or state machines on top of the base playback (a clip, blend, blend space or state
machine), in list order:

```lua
actor:SetComponent("Animator", { Layers = {
    { Name = "Wave", Clip = "Wave", Mask = { { Joint = "RightUpperArm" } } },
    { Name = "Breathe", Clip = "Breathe", Blend = "Additive", Weight = 0.5 },
    { Name = "Upper", StateMachine = "Assets/Animations/UpperBody.banimgraph", MaskAsset = "Assets/Masks/UpperBody.banimmask" },
} })
actor:SetAnimationLayerWeight("Wave", 0, 0.3) -- fade the wave out over 0.3 s
actor:SetAnimationParameter("Aiming", true)  -- reaches every graph declaring "Aiming", the layer's too (OwnParameters layers aside)
```

| Field | Meaning |
|---|---|
| `Name` | Unique; scripts address the layer by it |
| `Clip` | The clip the layer plays; empty plays nothing until `PlayAnimationLayer` names one |
| `StateMachine` | A `.banimgraph` the layer runs on its own instead of `Clip` (an upper-body graph); see below |
| `Blend` | `"Override"` moves the pose below toward the clip by the weight; `"Additive"` adds the clip's difference from its reference pose |
| `Weight` | 0..1, the starting weight; a changed value applies at once (and ends a fade) |
| `Speed`, `Looping` | The layer's own clock: `Speed` 0..100 (not scaled by `Animator.Speed`); `Looping` (clip layers only: a `StateMachine`'s states loop as each says) false holds the last frame |
| `ReferenceClip`, `ReferenceTime` | Additive only: the pose the clip is a difference from, `ReferenceClip` (empty: the layer's own clip; required with a `StateMachine`) at `ReferenceTime` seconds (clamped to the clip) |
| `Mask` | `{ Joint, Weight }` entries (each joint at most once): each joint and its subtree take `Weight` (0..1) unless a deeper entry names one of its descendants; joints under no entry take 0; entries without a `Joint` are ignored. Empty (or only entries without a `Joint`): the whole model at 1 |
| `MaskAsset` | A `.banimmask` file shared between Animators; when set, its entries replace `Mask`. One that cannot load hides the layer (logged once) |
| `OwnParameters` | `StateMachine` layers: `SetAnimationParameter` and `SetAnimationTrigger` pass this layer by, so its graph keeps its own values of names it shares with the others; `SetAnimationLayerParameter` and `SetAnimationLayerTrigger` reach it |
| `Events` | The Animator's `Events` also fire for this layer's clips, with its name as the third argument of `OnAnimationEvent`. Off by default, since a marker without a `Clip` would otherwise fire once more for each layer |

A mask file holds the same entries as `Mask`: `{ "Joints": [ { "Joint": "Spine", "Weight": 1 }, { "Joint": "LeftHand",
"Weight": 0.5 } ] }` (at most 64 entries, unique joints, `Weight` 0..1, default 1). Author it with `asset.write`, which
validates it, as `project.validate` does; edits apply to every layer naming it once the file reloads.

The Animation Mask window edits these files: double-click one in the Content Browser, or New Animation Mask... in its context
menu. It shows the skeleton of a preview model (the first Animator's that uses the mask, else the selection's) with each
joint's weight as layers read it: tick a joint to list it at a weight of its own, and the joints below follow. Entries the
model does not have are listed apart, with a button to remove them. `editor.animation_mask` opens it for agents.

**State machine layers.** A layer with a `StateMachine` plays its own instance of the graph: states (clips or the
Animator's blend spaces), transitions with exit times, conditions and crossfades, at the layer's `Speed`, under its
mask and weight. Its parameters and triggers share the Animator's names: `SetAnimationParameter`/`SetAnimationTrigger`
reach every graph that declares the name (the base's and each layer's), and succeed when one takes the value (an
Animator without its own `StateMachine` can drive layer graphs alone); each graph that declares the name but cannot take
the value (a wrong type, a stopped base graph) logs that once, and each graph consumes its own triggers. With
`OwnParameters` a layer stays out of that: two layers running one graph can hold different values, and only
`SetAnimationLayerParameter`/`SetAnimationLayerTrigger` reach it (they work on any graph layer, for a value only that layer
should take). A layer graph has no root motion. With `Events` on, a layer fires the Animator's `Events` as the base does
(a crossfade from a single playing clip fires both clips until the fade ends, a blend space its heaviest sample) for the part of
each update its weight is above 0; a clip layer fires them too. Layers fire before the base, in `Layers` order, and share 64
events per frame of their own, so a busy layer cannot crowd out the base's markers. An Override layer moves every channel a clip of any of its graph's states (and
their blend spaces' samples) animates, so a state that leaves such a channel alone holds it at the model's rest pose; an
Additive graph layer adds each state's difference from its `ReferenceClip` pose, so give the states and the reference the
same channels. `PlayAnimationLayer(layer)` restarts a running graph at its initial state, keeping its parameter values (latched
triggers are dropped); `PlayAnimationLayer(layer, clip)` plays the clip instead until `PlayAnimationLayer(layer)`, which
then starts the graph from its defaults (values set while the clip played do not reach it). A graph that cannot load, or
whose initial state cannot play yet, shows nothing (and `PlayAnimationLayer` returns false).

A layer changes only the channels (translation, rotation, scale, and morph weights of the mesh nodes it masks) its clip
animates, on joints its mask weights.
Additive deltas are taken in each joint's parent space: translation offsets, scale ratios, and rotation deltas
(the clip's rotation times the inverse of the reference's) applied on the parent's side of the pose's rotation. While
root motion applies (the Animator's `RootMotion` and, with a state machine, the current state's or, during a fade, the
outgoing state's), the root-motion joint (`RootJoint`) and every node above it are left out of every layer: root motion
owns them, and a layer moving them would move the character again after its displacement (a layer whose clip animates
them is warned about once). Layer clips never fire animation events.

Layers advance unless the Animator is paused (`PauseAnimation`): also while the base is stopped, finished, or a blend
space cannot play. Their weight fades pause with them. `StopAnimation`, `PlayAnimation` and crossfades do not affect
them. Layer state belongs to the playback and resets with it (changes to `Mesh`, `Clip` or `StateMachine`, asset
reload).

| Function | Behavior |
|---|---|
| `e:PlayAnimationLayer(layer, [clip])` | Restarts the layer at 0, on `clip` when given (until the configured `Clip` changes), otherwise on its configured `Clip` (or its `StateMachine`'s initial state). False, changing nothing, for an unknown layer, an unknown or empty clip name, or when the layer would show nothing (no clip, a missing reference clip, mask asset or graph, a graph whose initial state cannot play) |
| `e:SetAnimationLayerWeight(layer, weight, [seconds])` | Fades the weight (0..1) linearly over `seconds` (default 0: at once). False for an unknown layer or an invalid weight or time |
| `e:GetAnimationLayerWeight(layer)` | The current weight, or nil for an unknown layer |
| `e:SetAnimationLayerParameter(layer, name, value)` | Sets a number or boolean parameter of this layer's graph alone, `OwnParameters` or not. False for an unknown layer, a layer running no graph, a name its graph does not declare, a wrong type or a value that is not finite (each logged once); a value of another Lua type raises an error |
| `e:SetAnimationLayerTrigger(layer, name)` | Latches a trigger of this layer's graph alone; false as for `SetAnimationLayerParameter` |
| `e:GetAnimationLayerState(layer)` | The current state of a `StateMachine` layer's graph; `""` for a clip layer, while a script clip plays instead, and while the layer shows no graph (one that cannot load or has no playable initial state, an unloadable mask, an Additive layer whose reference clip is missing); nil for an unknown layer |

A failing call is logged once per entity, function and layer, whatever values it passes, until the same call
succeeds; so a script repeating one every frame logs it once. A non-string clip or non-number seconds raise errors. Problems with a layer's configuration (missing clips, reference
clips or mask joints) are logged once when they appear. The inspector and `scene.info` warn about them too.

### Inverse kinematics

An `InverseKinematics` component on an Animator's entity bends the animated pose toward targets every frame the scene
plays or simulates, after physics and `OnLateUpdate` and before attachments and drawing (so attachments follow solved
hands). Edit mode shows the authored rest pose, unless the Animator's `Preview` is on (see Edit-mode preview). IK weight
fades keep running while the Animator is paused.

```lua
actor:AddComponent("InverseKinematics", {
    Pelvis = "Hips",
    Chains = {
        { Name = "LeftFoot", Joint = "LeftFoot", Ground = true },
        { Name = "RightFoot", Joint = "RightFoot", Ground = true },
        { Name = "Head", Type = "LookAt", Joint = "Head", ChainLength = 3, MaxAngle = 70 },
        { Name = "RightHand", Joint = "RightHand", Weight = 0 },
        { Name = "Tail", Type = "Fabrik", Joint = "TailTip", ChainLength = 6, FollowTarget = true },
    },
    Target = Scene.FindEntityByName("Bone").ID, -- what FollowTarget chains reach for
})
actor:SetIKTarget("Head", Scene.FindEntityByName("Camera")) -- follow an entity
actor:SetIKTarget("RightHand", lever.WorldPosition, lever.Rotation) -- lever has no parent here
actor:SetIKWeight("RightHand", 1, 0.25)
```

| Chain field | Meaning |
|---|---|
| `Name` | Unique; scripts address the chain by it |
| `Type` | `"TwoBone"`: `Joint` is the end of a three-joint chain (foot, hand): its parent bends and its grandparent turns so it reaches the target (and `Joint` turns to a target rotation or the ground). `"LookAt"`: `Joint` and `ChainLength - 1` ancestors turn so `Joint`'s `Axis` points at the target. `"Fabrik"`: `Joint`'s `ChainLength` ancestors bend (FABRIK) so `Joint` reaches the target (tails, tentacles, three-bone legs), and `Joint` turns to a target rotation or the ground |
| `Joint` | The end joint (TwoBone, Fabrik) or the aiming joint (LookAt) |
| `ChainLength` | 1..16. LookAt: joints that share the turn, the outermost first, each an equal part of what remains. Fabrik: the ancestors of `Joint` that bend (the chain's bones) |
| `Axis` | LookAt: the aiming direction in `Joint`'s local space (default +Z) |
| `MaxAngle` | LookAt: the largest turn (degrees, 0..180) away from the animated aim; targets beyond it are followed up to it |
| `Pole` | TwoBone: the direction (in the entity's space) the middle joint bends toward; zero keeps the animated bend (a straight chain then bends toward +Z). Fabrik: only the side a straight chain starts bending toward |
| `Ground` | TwoBone, Fabrik (rejected on LookAt): foot placement while no other target is set |
| `FollowTarget` | Reach for (aim at) the component's `Target` entity's position while no script target is set |
| `FootLock` | TwoBone, Fabrik (rejected on LookAt): hold the joint where it was planted (see Foot locking) |
| `SwingAngle`, `TwistMin`, `TwistMax` | Fabrik: what each joint the chain turns may do, in degrees from its rest rotation (see Joint limits). 180, -180 and 180 leave it free |
| `JointLimits` | Fabrik: what replaces the three above for single joints, `{ Joint = "Elbow", SwingAngle = 120, TwistMin = -10, TwistMax = 10 }` (at most 16). An entry replaces all three: what it leaves out is free, not inherited from the chain |
| `Weight` | 0..1, the starting weight; a changed value applies at once |

| Component field | Meaning |
|---|---|
| `Target` | The entity `FollowTarget` chains follow (its world position, every frame); 0 for none. A destroyed one idles them (logged once) |
| `LockSpeed`, `LockHeight`, `LockDistance` | Foot locking thresholds in meters (and meters per second), 0..100; see Foot locking |

Targets apply in this order: a script target, then `Target` for `FollowTarget` chains, then the ground for `Ground`
chains. A TwoBone chain reaches targets within its reach (between the difference and the sum of its bone lengths) and stretches
(or folds) toward others. Without a target rotation the end joint keeps its animated local rotation, so it turns with
the lower bone. Rotations blend from the animated pose by the chain's weight, and chains solve in list order (a hand
after a spine look-at reaches from the turned spine). Every frame solves from the animated pose (layers included),
never from the last solution. Parent joints are treated as rigid: under a non-uniformly scaled parent the result is
approximate. A Fabrik chain starts from the animated pose (so it keeps the animated bend, and a straight chain bends
toward `Pole`, else +Z), iterates up to 32 times until its end is within 0.01% of the chain's length of the target,
and, without limits, stretches straight toward targets beyond its reach.

**Joint limits.** `SwingAngle`, `TwistMin` and `TwistMax` bound what a Fabrik chain does to every joint it turns, and a
`JointLimits` entry replaces them for one joint. They are measured from the joint's rest rotation in the model, not from the
animation: `SwingAngle` is how far its bone (the direction of its child) may swing away from where the rest pose points it, and
`TwistMin`..`TwistMax` how far it may turn about the bone. `SwingAngle = 0` keeps the bone on its rest direction, and a twist
range need not contain 0. At full weight a solved chain stays inside its limits: it bends the joints that still can, stops as
close as it gets when they put a target out of reach, and turns an animated pose outside them back inside, even at its target.
A target they allow is nearly always reached, though it can fall short: under about 2% of the chain's length for targets inside
the limits, about 7% right at their edge, as measured. A lower weight blends the limited rotations with the animated ones, which
may lie outside, and a later chain on the same joints is not held by them. While a chain has no target or no weight the
animation plays untouched.
The end joint is not limited: its target rotation stays exact. A joint whose child lies on it has no bone and stays free, and
a `JointLimits` entry for a joint the chain does not turn is warned about, as are limits that hold every joint at rest and
limits on other chain types. Scripts can compare `GetBoneTransform` with the target to see how close a chain came (see Bones:
outside `OnAnimationEvent` it reads the previous frame's solve).

**Foot locking.** A `FootLock` chain whose joint follows its animation (or the ground: no script or `FollowTarget`
target) locks once its target (the animated joint, or its ground point) moves slower than `LockSpeed` (default 0.5 m/s)
in the world, as a planted foot stands still while the character moves over it, and holds the joint's position across the
entity's up axis: the animation cannot slide it, while its height still follows the animation and the ground (so a foot
that locks in the air still comes down). Once locked it stays locked, whatever its speed, until the animation lifts the
joint `LockHeight` (default 0.05 m) above its height when it locked, the character leaves the ground, or (at once, without
easing) the target gets `LockDistance` (default 0.3 m) away across the up axis (a teleport, or a stride the lock cannot
follow). Locking and releasing ease with `Smoothing`. A script target, turning `FootLock` off, a zero chain weight, and frames the entity's IK
does not run (a ragdoll of the whole body, active or recovering, an Animator that cannot play, a zero scale, an unresolvable chain) release the lock at
once, without easing. `IsIKFootLocked` reports the lock (footstep sounds).

**Foot placement.** For each `Ground` chain a ray is cast down the entity's up axis under the animated joint, from
`RayHeight` above the plane through the entity's origin to `RayDepth` below it (meters, defaults 0.5; their sum must be
positive when any chain is a Ground chain). The animation is taken as authored on that plane, so a foot keeps its animated height above the ground it
lands on: steps lift it, holes lower it. `Pelvis` (when set) is lowered, never raised, by the largest downward offset
(each scaled by its chain's weight) so the lower foot can reach, and each foot turns from the entity's up axis to the
ground normal. Foot offsets and normals ease with the time constant `Smoothing` (seconds, default 0.1; exponential, so
about 63% of a change after `Smoothing` seconds; 0 snaps), and the pelvis follows the eased offsets. The entity's own
bodies (its colliders and its descendants', and a CharacterController on an ancestor with that controller's
descendants) are not ground; other ancestors, such as a platform the character is parented to, are. A character at a
scale of exactly zero (e.g. growing in when spawned) is left as animated. Surfaces facing away from the up axis and triggers
are not ground either. While that CharacterController is not grounded, feet ease back to the animation over `Smoothing`
(so legs do not pop at takeoff), and jumps keep their pose. Without physics hits the feet keep the animation.

| Function | Behavior |
|---|---|
| `e:SetIKTarget(chain, position, [rotation])` | A world position target, with an optional world `Quat` for a TwoBone chain's end joint (a rotation for a LookAt chain, a non-finite position or a zero rotation returns false). Replaces ground placement until cleared |
| `e:SetIKTarget(chain, entity, [matchRotation])` | Follows the entity's world position every frame (and, for a TwoBone chain, its rotation with `matchRotation`). An entity destroyed before the call raises an error; one destroyed later idles the chain (logged once) |
| `e:ClearIKTarget(chain)` | Removes the target: the chain idles, or a Ground chain places its foot again (snapping to the ground) |
| `e:SetIKWeight(chain, weight, [seconds])` | Fades the weight (0..1) linearly over `seconds` (default 0) |
| `e:GetIKWeight(chain)` | The current weight, or nil for an unknown chain |
| `e:IsIKFootLocked(chain)` | Whether a `FootLock` chain holds its joint (false for other chains), or nil for an unknown chain |

The functions raise errors on an entity without an InverseKinematics component and for wrongly typed arguments. An
unknown chain or an invalid value returns false, logged once per entity, function and chain, whatever values it passes,
until the same call succeeds. Chains whose joints are missing, lack enough ancestors or have fixed glTF matrices, a
missing `Pelvis`, and an InverseKinematics whose Animator cannot animate are logged once and skipped; the inspector and
`scene.info` show the same problems and warn about settings that do nothing, such as an InverseKinematics without an
Animator, `Pole` on a LookAt chain, `ChainLength` on a TwoBone chain, `MaxAngle` 0, a `Pelvis` without Ground chains or
not above a ground leg, two chains driving the same joint, `FollowTarget` without a `Target` (or a `Target` no chain
follows, or that is gone), `FootLock` with `LockSpeed` 0 or on a `FollowTarget` chain, and, for layers, a `StateMachine`
or mask that cannot load, its states' missing clips and blend spaces, and `Clip`, `Looping` or `Mask` made unused by a
`StateMachine` or `MaskAsset`. Targets and weights are gameplay state: they survive
playback resets (changes to `Mesh`, `Clip` or `StateMachine`, asset reload) and end with the component.

### Morph targets

glTF morph targets (blend shapes: facial expressions, corrective shapes) import with their names (`extras.targetNames`,
as Blender writes them; unnamed targets are `Target0`, `Target1`, ...) and default weights (`mesh.weights`, overridden
per node by `node.weights`). A MeshComponent draws its mesh's default weights. An Animator's clips animate the weights
through glTF `weights` channels, and fades, blends, blend spaces, graph states and layers mix them like joint channels
(a layer's mask applies to a mesh node's weights by the node's mask weight; additive layers add the difference from the
reference). Scripts set weights by target name:

```lua
face:SetMorphWeight("Smile", 1, 0.2)   -- fade to 1 over 0.2 s, holding it over the clips
print(face:GetMorphWeight("Blink"))    -- the weight shown now
face:ClearMorphWeight("Smile")         -- back to the animated weight at once
for _, name in ipairs(face:GetMorphTargets()) do print(name) end
```

| Function | Description |
|----------|-------------|
| `e:SetMorphWeight(target, weight, [seconds])` | Holds every mesh node's target of that name (a head and its teeth can share `Smile`) at `weight` (0..1), fading linearly over `seconds` (default 0) from the weight shown |
| `e:GetMorphWeight(target)` | The weight shown (of the first mesh node with the target), or nil for an unknown target |
| `e:ClearMorphWeight([target])` | Returns the target (with nil, every target) to its animated weight; false when no script weight was set |
| `e:GetMorphTargets()` | The model's unique target names, in node index (glTF) order, each mesh's in declaration order |

The functions raise errors on an entity without an Animator and for wrongly typed arguments. An unknown target (for
`SetMorphWeight`, `GetMorphWeight` and `ClearMorphWeight`, where `""` is a target name; only nil clears every target)
returns false or nil and is logged when it differs from the last unknown target that function reported for the entity
(so a call repeated every frame logs once), until that function finds a target again; an invalid value is logged once
per target. A new script weight starts its fade from the weight shown (clamped to 0..1, from the first mesh node with
the target). Script weights survive playback resets (changes to `Mesh`, `Clip` or `StateMachine`, asset reload, a
model that briefly fails to load); a model without the target warns once and the weight waits, still changeable and
clearable by name, until a model with it returns. They fade while the Animator is paused or stopped. Non-finite weights
(an overshooting cubic curve) show as 0 with a warning naming the first such target and the clip.

Position and normal deltas blend in the vertex shader before skinning; tangents are re-orthogonalized against the
morphed normal (TANGENT deltas are not imported), and a target without NORMAL deltas takes the change in the generated
normals of its fully morphed shape. A draw blends its 32 strongest nonzero weights (a warning names the entity and mesh
node once until a frame is back within the limit; `render.stats.morphWeightsDropped` counts the rest). A mesh with more than 256
targets, or whose deltas (targets times vertices) would take the model past 4,194,304, is imported without its morph
targets, with a warning. Models with morph targets import with an Animator on their root, so node weights, clips and
scripts drive them; a MeshComponent draws its mesh's default weights.

### Spring bones

A `SpringBone` component on an Animator's entity adds secondary motion to hair, capes, tails and ears every frame the
scene plays or simulates (and in the editor's Animator preview), right after inverse kinematics (so chains hang from the
solved pose) and before attachments. Each chain's joints follow simulated points that lag behind the character's motion,
sag under gravity and wind, stay outside colliders (and, optionally, physics bodies) within an optional angle limit, and
spring back toward the animated shape.

```lua
hero:AddComponent("SpringBone", {
    Chains = {
        { Name = "Hair", Joint = "Hair1", Stiffness = 30, Damping = 3 },
        { Name = "Cape", Joint = "Cape1", ChainLength = 3, Stiffness = 15, Radius = 0.04 },
    },
    Colliders = {
        { Joint = "Head", Offset = { 0, 0.1, 0 }, Radius = 0.12 },
        { Joint = "LeftUpperLeg", Offset = { 0, -0.2, 0 }, Radius = 0.08, HalfHeight = 0.2 },
    },
})
local springs = hero:GetComponent("SpringBone")
springs.Wind = { 3, 0, 0 } -- a gust
hero:SetComponent("SpringBone", springs)
```

| Chain field | Meaning |
|---|---|
| `Name` | Unique per component; the simulation state follows the name when chains are added, removed or reordered |
| `Joint` | The first joint that swings; its parent follows the animation |
| `ChainLength` | How many joints swing (0..16), `Joint` first, each the first child of the one before; 0 (default) follows first children down to the last joint that still has a child, at most 16 joints. Every swinging joint aims at its child, so the last one needs a child: the tip, often an end joint without geometry |
| `Stiffness` | Pull (1/s², 0..10000, default 40) of each point back toward where the animated shape puts it, measured from the swung points before it; 0 hangs freely |
| `Damping` | Velocity decay (1/s, 0..1000, default 4): higher settles sooner. It acts on world-space velocity, like air drag, so moving chains trail behind |
| `GravityFactor` | Scales the physics gravity (-100..100, default 1) |
| `Radius` | Radius (0..100, default 0.02) of each point against the colliders and, with `CollidePhysics`, physics bodies (at least 1 mm in world space there), in the entity's units: it scales with the entity |
| `Weight` | 0..1 blend from the animated pose (0) to the simulation (1); the simulation keeps running at 0 |
| `MaxAngle` | Degrees (0..180, default 180 = free): how far each bone may swing away from where the animated shape, turned with the swung bones before it, points it, for stiff appendages (a tail that bends at most 20° per joint). 0 keeps the animated shape. Colliders and physics bodies win over the limit |
| `Colliders` | The component's colliders this chain stays outside, by `Name` (`{ { Name = "Head" } }`); empty (default), or only entries without a `Name` (the inspector's unnamed additions): every collider. Several colliders may share a name, which then names all of them |
| `CollidePhysics` | Also stay outside physics bodies (default false): see below |
| `Layer` | With `CollidePhysics`, the physics layer the chain counts as: it meets bodies on the layers the collision matrix lets this one collide with. Empty (default): every layer |
| `Continuous` | Also check the way each point moved, not only where it ended, so a fast point stops at colliders and bodies too thin to catch it (default false): see below |

`Colliders` are spheres or capsules attached to joints (`Joint`; empty: the entity itself), optionally named (`Name`, for
chains' `Colliders` lists), at `Offset` in the joint's space, with `Radius` (default 0.1) and `HalfHeight` (0: a sphere; otherwise a capsule along the joint's local Y axis,
`HalfHeight` to each side of `Offset`), both in the joint's space (they scale with it, by its average axis scale) or
the entity's. They keep the points of every chain of the component outside them as far as a point can stay outside at
its bone length (overlapping colliders may leave it slightly inside). They follow the pose before
any chain swings, so a collider on a swinging joint stays where the animation puts it. A chain whose `Colliders` list
names colliders collides only with those (so hair can rest on the head while a cape brushes the legs); a name that
matches no collider is warned about, as are unnamed entries in a list and, when a chain lists colliders, unnamed
colliders (no list can pick them). `Wind` is a world-space acceleration (m/s²) added to every point.

With `CollidePhysics`, a chain's points also stay outside physics bodies (a cape against walls, hair on the ground; while
the scene plays or simulates, and against static bodies in the editor's preview): every body whose bounds come within the chain's reach of its first joint, at most the nearest
32 (a warning is logged once per chain when more are near), except triggers, the entity's own bodies and its descendants', and the
character controller it belongs to (on it or an ancestor) and that controller's descendants. Each point is pushed out
of the body it penetrates most deeply along the shortest way out, then back to its bone length, as for colliders; mesh
triangles push from their front faces only, and dynamic bodies are not pushed back. The bodies are read once per frame,
where physics left them. Each substep, the angle limit applies first, then the colliders, then the bodies. A chain's
`Layer` (like a body's, a name the project does not define counts as Default, warned about) filters them through the
project's collision matrix, so hair can ignore props the body itself walks into. In the editor's preview, which has no
physics world, the chain collides with the same components' shapes for the scene's static bodies only: dynamic and kinematic
bodies move once the game runs. Their shapes are rebuilt when their colliders, scale, layer or mesh change; a moved body
rebuilds nothing.

A fast point can cross what is thinner than one substep's move: at 120 substeps a second a point moving 12 m/s crosses
10 cm between checks. `Continuous` sweeps each point's move after the steps above, against the colliders and the bodies:
it stops at the first thing it meets and slides along it with the rest of the move, so what starts on one side stays on it.
A point starting inside something leaves freely. A point an obstacle holds more than half a bone length past its bone
lets go (it comes through): that happens when the chain's head went past the obstacle, and a point left behind would only
stretch the bone across it. The sweep costs up to three rounds of queries per point and substep, so it stays off unless a
chain is fast and its obstacles thin.

Points simulate in world space in equal substeps of at most 1/120 s, so a moving or turning character swings its
chains, and every bone keeps its animated length (scaled with the entity). A frame longer than 1/15 s (a hitch)
simulates only its last 1/15 s; the points move along with the chain's first joint (translated, not turned) for the
rest, so a hitch does not whip them. A chain starts on the animated pose; it restarts there when its joints, its
`ChainLength` or the model change, after a frame its entity could not be solved (an Animator that cannot play, a
non-finite pose, a zero-scale or non-invertible transform), when its points go non-finite, and when its first joint
moves faster than 100 m/s (a teleport or respawn: about 1.7 m in one 60 Hz frame). `e:ResetSpringBones()` restarts every chain on the next update, for shorter teleports and cuts; it
raises an error without a SpringBone component.

Problems are logged once. These skip the chain (or the component) until fixed: chain joints that are missing, have no
child, are fewer than `ChainLength` in a line or have fixed glTF matrices; points or a swung pose that go non-finite (the
chain restarts); a non-finite animated pose or a non-invertible entity transform; and a SpringBone whose Animator cannot
animate. These ignore only the faulty part: an unknown collider joint, or a collider whose `Offset`, `Radius` or
`HalfHeight` is not finite and nonnegative (that collider); a non-finite physics gravity or `Wind`, or the two
overflowing together (treated as zero); out-of-range chain settings written from C++ (clamped). These are logged and
change nothing: chain `Colliders` names that match no collider (the chain collides with the ones that match, so with
none when none does), and, once per chain, more physics bodies near a chain than it reads (it collides with the nearest
32). A chain the animation scales to nothing (hiding it) has nothing to swing,
quietly. The inspector and `scene.info` show the authoring problems too and warn when two chains turn the same joint
(the later one wins), when a chain joint has several children (the first is followed), when a `ChainLength` 0 chain
goes on past 16 joints and when a chain's bones have zero length in the model's rest pose, when `Continuous` has nothing to
sweep against and when a chain's `Layer` collides with no layer (also logged while it plays). The simulated points are gameplay state: they survive playback resets and end with the component.

## Graphics settings

`Graphics.GetSettings()` returns a copy of the current Play-session preferences. `Graphics.SetSettings(patch)`
atomically updates any subset, rejecting unknown fields, invalid types, nonfinite numbers and bad ranges:

| Key | Values/default |
|---|---|
| `VSync` | Boolean; project default true |
| `RenderScale` | 0.25–2; default 1 |
| `ShadowQuality` | `"Off"`, `"Low"`, `"High"`; default `"High"` |
| `SSAOQuality` | `"Off"`, `"Low"`, `"High"`; default `"High"` |
| `GpuMemoryBudget` | Integer, 0–1,048,576 MiB; default 0, which follows the driver: how much GPU memory meshes and textures may take before unused ones are evicted ([Rendering](Rendering.md#gpu-memory)) |
| `OcclusionCulling` | Boolean; default true: whether meshes, lights and shadow casters hidden behind others are left out, which does not change the picture ([Rendering](Rendering.md#occlusion-culling)) |
| `DynamicResolution` | Boolean; default false |
| `TargetFrameRate` | 10–1,000,000; default 60 (project defaults are limited to 1000; larger values in all Play sessions, including editor Play, support diagnostic runs) |
| `MinRenderScale` | 0.25–2; default 0.5 |

Settings start from the project (plus runtime command-line overrides), apply on the next rendered frame,
survive `Scene.Load`, and reset on restarting Play. They do not modify saved project or scene data. Use
`Storage` explicitly if player preferences should persist. Headless scripts can use the same API.

```lua
local preferences = Graphics.GetSettings()
Graphics.SetSettings({ VSync = false, RenderScale = 0.75, SSAOQuality = "Low" })
-- PostProcess is authored scene data, available through the shared component API:
local post = Scene.FindEntityByName("PostProcessing")
post:SetComponent("PostProcess", { BloomEnabled = true, TAAEnabled = true, AutoExposure = true })
```

The highest-priority enabled PostProcess component wins (lowest UUID breaks ties). Its settings include
`Exposure`, `Tonemapper`, SSAO radius/intensity/bias, auto-exposure limits/compensation/adaptation, and bloom
threshold/intensity/scatter. `TAAEnabled` enables temporal anti-aliasing and takes precedence over `FXAAEnabled`. See [Components](Components.md) for the field list and [Rendering](Rendering.md)
for ordering, quality levels, legacy fallback and exposure lifecycle.

Explicit runtime CLI graphics flags remain host overrides above Lua preferences; `Graphics.GetSettings()`
reports the stored session preferences. Unspecified settings remain script-controlled.

### Animation state machines and root motion

`Animator.StateMachine` references a project-relative `.banimgraph` JSON asset. Author it with
`asset.write` (validates graphs before replacing the file), inspect it with `asset.read`, and apply disk
changes with `asset.refresh`. Reloading resets each Animator to the initial state and parameter defaults.
An invalid graph stops playback and reports the load error; it never falls back to direct playback. With
`PlayOnStart = false`, the initial state is paused at time zero until `PauseAnimation(false)` or a direct
playback call. States use their own `Looping` flag; `Animator.Looping` is ignored by graph playback.
`SetAnimationTime` resets the elapsed state phase to `min(seconds, duration) / duration` after clamping
the seek time (phase 0 for a zero-duration cycle).
Clear `StateMachine` to use direct playback. Direct `PlayAnimation`, `CrossFadeAnimation`,
`BlendAnimations` and `PlayBlendSpace` calls take control from the graph until its configuration or asset
reloads.

- `e:SetAnimationParameter(name, value)` sets a declared `Float` (number) or `Bool` (boolean) on the state machine and
  on every StateMachine layer graph that declares the name (`OwnParameters` layers aside); returns true when any of them takes it, false when none does
  (a wrong declared type, unknown parameter, non-finite value, or inactive machine). Nil and values other than numbers
  or booleans raise an argument error.
- `e:SetAnimationTrigger(name)` latches a `Trigger` (on every graph that declares it, `OwnParameters` layers aside) until a successful transition
  using it consumes it; returns true on success, false for an unknown/wrong-type parameter or inactive machine.
  Pausing preserves parameters and triggers; stopping disables the state machine (its setters fail and log, though a
  StateMachine layer declaring the name still takes the value, so the call can return true; GetAnimationState returns
  empty) and holds the rest pose until direct playback, `SetAnimationTime`,
  or a graph reload. Seeking leaves the stopped graph inactive.
- `e:GetAnimationState()` returns the current state name, or `""` with no active graph.

A graph has `InitialState`, `Parameters`, `States` and `Transitions`. Parameters have `Name`, `Type`
(`Float`, `Bool`, `Trigger`) and an optional `Default` (0 / false; triggers must default false). States
have a unique `Name`, exactly one of `Clip` (empty selects the first clip) or `BlendSpace` (an Animator
blend-space name), optional Float parameter names `ParameterX`/`ParameterY`, `Looping` (true), and
`RootMotion` (false). Graphs are limited to 64 parameters, 128 states, 512 transitions and 64 conditions
per transition. Unknown fields, duplicate names and broken references are rejected.

Transitions have `From` (empty/omitted = any state), `To`, `Duration` (crossfade seconds, default 0.15,
0..60), optional `ExitTime` (normalized elapsed state time, 0..1), and `Conditions` (all must match).
Conditions have `Parameter`, `Operator` (`Greater`, `Less`, `Equal`, `NotEqual`; default `Equal`) and
`Value`. Float conditions require a numeric value. Bool conditions default to `Equal true`; trigger
conditions must test `Equal true`. Array order sets priority. At most one transition starts per update;
explicit self-transitions are rejected; any-state edges skip their own target. Exit times are checked at
update boundaries against time already played, including completed loops, so a large timestep cannot skip
the exit. Finished non-looping states still check transitions; paused states do not. Zero-length states
ignore ExitTime. A missing clip or unplayable blend space is reported and retried without consuming
triggers. A partially resolved space can play its valid weighted samples, reporting the missing ones.
The Animation Graph editor described under Property animation authors these files through `asset.write`.

```json
{
  "InitialState": "Idle",
  "Parameters": [{ "Name": "Attack", "Type": "Trigger" }],
  "States": [
    { "Name": "Idle", "Clip": "Idle" },
    { "Name": "Attack", "Clip": "Attack", "Looping": false, "RootMotion": true }
  ],
  "Transitions": [
    { "From": "Idle", "To": "Attack", "Conditions": [{ "Parameter": "Attack" }] },
    { "From": "Attack", "To": "Idle", "ExitTime": 1 }
  ]
}
```

Enable `Animator.RootMotion` and name the extraction node in `Animator.RootJoint`. With a graph, only
states with `RootMotion: true` drive movement; direct playback uses the Animator flag alone. Horizontal
translation and yaw are extracted across loop boundaries, including multiple wraps, and removed from the
displayed pose relative to the model's rest pose. Vertical motion, pitch and roll stay in the animation.
Yaw uses the rotation's twist around model Y, including roots whose +Z points vertically. A 180° swing,
or one very close to it, has an undefined or imprecise twist. An undefined rest reference disables
extraction for that root; an undefined first/last clip frame disables extraction for that clip.
An undefined sampled frame skips extraction over that interval. Extraction also validates that the
hierarchy correction is representable before moving the entity; zero-scale helper nodes are supported.
In each case the authored motion stays in the pose and the diagnostic identifies the root/clip; unsupported sources do not override character
movement. Crossfades blend motion from
opted-in sources (interrupted blends freeze their outgoing pose). A fade out of a root-motion blend space
retains its extraction clock and sample weights so movement decays throughout the fade, while the
outgoing visible pose uses a frozen snapshot. Seeking never moves the entity. `MatchVelocity` is bypassed
while the current state drives root motion.

Animation runs after script updates and before physics. Root motion overrides a character's requested
velocity tangent to its up axis for that update, retaining `Move`'s request along that axis and normal
gravity/collision handling. While a fade blends a root-motion state with one without root motion (either way), root
motion owns only its side of the blend: `Move`'s horizontal request fills in the rest, so a jump from a root-motion run
into an airborne state keeps its speed through the fade. Character yaw writes the entity transform directly; translation goes through
collision resolution. If the character collider could not be built, queued translation is dropped with
an error while yaw still applies. Pausing, stopping, finishing or leaving root-motion states restores
gameplay input.
Physics still uses fixed steps; displacement on frames below one step is queued until the next step.
Without a character, root motion updates the world transform, respecting its rotation, scale and parent.
Bone attachments update after physics and `OnLateUpdate`. Playback and parameters changed in
`OnLateUpdate` advance on the following update; direct play, blend and seek calls resample the visible
pose immediately.

## Ragdolls

Add `Ragdoll` to an entity with an `Animator` whose model has a skin. `Enabled = true` starts physics on its shown pose
at the next physics update: passive, or powered by motors that track the animation (a motor strength above 0: `MotorStrength`, or faded by `SetRagdollMotorStrength`). The
inspector and `component.set` use the same validated fields as Lua:

```lua
local character = Scene.FindEntityByName("Enemy")
character:AddComponent("Ragdoll", {
    Mass = 70, RadiusRatio = 0.15, RecoveryTime = 0.5,
    Bones = { { Joint = "Head", Radius = 0.12, Length = 0.3, SwingAngle = 30, TwistMin = -20, TwistMax = 20 } }
})
character:ActivateRagdoll(Vec3(0, 0, 120))
-- Later, after gameplay chooses a suitable get-up clip:
character:RecoverRagdoll("GetUp", 0.5)
```

- `ActivateRagdoll([impulse]) -> boolean` constructs immediately, inherits the entity's rigid-body/controller
  linear velocity and rigid-body angular velocity (including each part's tangential motion), and applies a total world-space impulse in N*s, divided equally among the parts that can move. Repeated activation
  adds the impulse to the existing parts. Missing/unloadable rigs, invalid settings and non-finite impulses return
  false with a diagnostic; the original controller/body is retained on construction failure. A missing Ragdoll component
  and a wrongly typed Lua impulse raise an error (a missing Animator returns false). Finite impulses that would overflow physics are also rejected.
- `IsRagdollActive() -> boolean` stays true even when the bodies sleep. It is false during recovery.
- `SetRagdollMotorStrength(strength, [seconds]) -> boolean` fades the motor strength (0..1) linearly over `seconds`
  (default 0: at once); false for an invalid strength or time (logged once). `GetRagdollMotorStrength() -> number`
  returns the current strength. Both raise errors without a Ragdoll component.
- `RecoverRagdoll(clip, seconds) -> boolean` removes the bodies and blends the frozen physical pose back to animation
  over 0..60 seconds. Empty `clip` keeps the current playback. A missing clip, invalid duration or inactive ragdoll
  returns false; a rejected request leaves the ragdoll active. The entity moves horizontally with its fallen root (a
  `KinematicRoot` entity stays where it is); gameplay sets its height when the ground level changes. Zero seconds returns to animation immediately.
  A missing Ragdoll component raises an error. Activation and recovery require Play/Simulate.

`RootJoint` selects a skin joint and its skin descendants; empty uses every skin joint. The selection must have a
single free root and at most 128 bodies (a selected subtree is not anchored to its animated parent, unless `KinematicRoot` makes it so). Non-skin spacer nodes are retained in the visual hierarchy; their nearest skin
ancestors connect the physical parts. Each body extends toward the first non-coincident descendant in topological
order; leaves continue the incoming bone at half length. Isolated/coincident bones use a 0.1-unit length. Capsules
include their hemispheres; a capsule with no cylinder becomes a sphere. `Bones` overrides selected joints by unique
name. Zero size derives it from the rest skeleton, and zero mass uses `Mass / body count`; explicit per-bone masses
can change the resulting total. Jolt stabilization redistributes extreme parent/child mass ratios and increases
inertia while preserving total mass. Generated length expands to fit the radius. Swing and twist limits are in degrees
relative to rest, with twist around the outgoing bone axis. `MotorStrength` (0..1, default 1) scales the motor of the
joint above that bone (see Powered ragdolls). Intersecting rest parts and parent/child parts do not
collide; other parts can collide. `Layer` must name an existing physics layer.

The entity and joint transforms require constant positive uniform scale without shear; matrix-authored skin joints
are rejected. Entity teleports move the whole ragdoll, rotating its velocities. Component/model or world-scale changes
rebuild it from the current physical root/orientations, retaining matching joints' world motion and resizing bone
offsets for the new skeleton. Recovery edits preserve the frozen pose and remaining blend time; a model reload
remaps it by joint name. Incompatible/unloadable recovery models end the blend with a diagnostic. Removing the
component/Animator or destroying the entity removes its bodies immediately. Settings written directly from C++
receive the same checks as JSON. Warnings for failed automatic activation are deduplicated. Structural failures
wait for a component edit or
model reload (including unknown layers); asset-availability, animated-pose, generated-size, stabilization and capacity
failures can retry. Unsupported live world transforms or physical poses that cannot be expressed by the animated
hierarchy disable the rig with a diagnostic, as does invalid physical output.

Unless `KinematicRoot` (below), active physics replaces the entity's controller/body until recovery, and root motion, IK
and springs yield to the physical pose during simulation and recovery. The authored components remain, and animation
clocks and events continue.
Attachments and skinning follow that pose, including animation re-evaluation in callbacks. Play and Simulate both
support ragdolls. Runtime handles and frozen poses stay outside saves and scene copies; `scene.hash` includes the
physical joints and recovery weight.

**Powered ragdolls.** While a ragdoll with a motor strength above 0 is active, every joint's motor (each scaled by its bone's `MotorStrength`) turns it toward the
Animator's current layered pose (before IK, springs and the physical pose), as a stunned body that still falls: a hit
reaction or stumble activates it with an impulse, lets the motors pull the limbs back toward the animation, then
recovers. The root body has no motor. Each joint is a spring of `MotorFrequency` (Hz, 0.1..30, default 8) and
`MotorDamping` (ratio 0..10, default 1) whose torque is capped at `MotorTorque * strength` (N·m, `MotorTorque`
0..1,000,000, default 500): low strength makes weak, floppy limbs, and 0 turns the motors off. `MotorStrength` (0..1,
default 0) is the starting strength; a changed value applies at once and ends a `SetRagdollMotorStrength` fade. The
strength is gameplay state: it survives activation, recovery and rebuilds, keeps fading while the ragdoll is inactive,
and ends with the component. Motor settings apply live and never rebuild the rig; a powered rig stays awake. A ragdoll
that is never powered never touches its motors, so it simulates exactly as a passive one. Values written from C++ past
validation are clamped and logged once.

```lua
function Enemy:OnHit(direction)
    self.Entity:ActivateRagdoll(direction * 80)
    self.Entity:SetRagdollMotorStrength(0.2)                                       -- stunned
    Timer.After(0.3, function() self.Entity:SetRagdollMotorStrength(1, 0.6) end)  -- regaining control
    Timer.After(1.2, function() self.Entity:RecoverRagdoll("Idle", 0.4) end)
end
```

`MotorStrength` on a `Bones` entry (0..1, default 1) scales that joint's torque, live and without a rebuild: a limp arm
at 0 while the rest of the body holds its pose. It multiplies the rig's strength, and a joint at 0 has its motor off. The
rig's root has no joint above it, so `MotorStrength` on its entry does nothing (warned about); the entry's size and mass
still apply. Adding or removing a `Bones` entry
changes the list, which is structural and rebuilds.

**Partial ragdolls.** With `KinematicRoot`, the `RootJoint` body follows the animation instead of falling, and only what
hangs from it is physical: an upper body reacting to hits while the legs keep walking.

```lua
character:AddComponent("Ragdoll", { RootJoint = "Chest", KinematicRoot = true, MotorStrength = 0.6 })
character:ActivateRagdoll(hit * 40)
Timer.After(0.8, function() character:RecoverRagdoll("", 0.3) end)
```

The rig joins the entity instead of replacing it: its rigid body or character controller stays, with root motion and
gameplay movement, and `Move` and `IsGrounded` go on working. The root is moved once per physics step to where the entity
and the animation put it (a frame with several steps divides the animated move among them), and the rest follows through
the joints, lagging behind as it should. A jump faster than 30 m/s or a turn of more than 90° in one step (after that
division), from the entity or from the animation, carries the whole rig along as it hung, because following it would fling
the limbs. The drawn limbs
hang from the animated root, which stays the animation's. Limbs never collide with the entity's own body or inner character
(nor with a character controller on an ancestor), and that character ignores them, but they do collide with each other and
the world, and a total impulse goes to the parts that can move. A rigid body on an ancestor is an ordinary obstacle, as it
is for spring chains and IK rays.

IK and spring chains run as usual outside the rig. On the rig's joints below its root the rig wins and a spring chain
restarts when it lets go (the inspector warns); chains on nodes below the rig (not skin joints, or they would be part of it)
hang from the physical joints. `RecoverRagdoll` leaves the entity where it is. With no motor strength, the limbs hang limp
from the animated root. The rig needs a skin joint below `RootJoint`: a root with nothing to simulate is rejected (and warned about in the
inspector). A root the animation shears holds still and catches up when it can follow again; a limb that shears only turns
the motors off. Contacts
of the entity's own body are unaffected by the rig coming or going, and the other way around.

**Active balance.** `BalanceStrength` (0..1, default 0: off) keeps a powered rig on its feet. While the motors run and a
part below the rig's center of mass rests on something:

- The rig is turned back toward the animation's uprightness about its center of mass, as one rigid body, so no joint
  has to carry the correction. This is a spring of `BalanceFrequency` (Hz, 0.1..30, default 3) and `BalanceDamping`
  (ratio 0..10, default 1) on the tilt of the root body: the animation's own lean is kept, and spinning about the
  vertical is left to the feet.
- A rig that sinks below the animated pose's height (the parts' mass-weighted height above the lowest part) is pushed back
  up by the same spring, at most at twice gravity's acceleration, because motors alone cannot carry a body. It pushes only
  up, never down.
- What that lift takes off the feet it also takes from their grip, so the friction that weight would have given
  is applied as a brake on the rig's horizontal motion relative to what it stands on. A push moves the rig and it stops; it
  does not skate away, and a moving floor carries it.

"Rests on something" means a surface that faces up, within 60° of vertical as it is now: a wall brushing a falling leg holds
nothing up, and ground that tilts past that stops being ground.
Past `BalanceMaxTilt` degrees (0..180, default 60) of tilt from the animation's uprightness the rig has lost its balance
and falls, until something rights it; at 0 it would need to be exactly upright, which it never quite is. The strength is scaled by the motor strength, so fading the motors out with `SetRagdollMotorStrength` drops the rig:
stumble with a low strength and let it recover, or fade to 0 for a knockdown. `IsRagdollBalanced() -> boolean` reports whether
balance held the rig up in the last physics step: false when it is off, without gravity (logged), with nothing underneath
(in the air, on triggers, against a wall, hanging by an arm) and past the tilt. A `KinematicRoot` rig cannot fall, so it never
balances. Balance settings apply live and never rebuild, and a `BalanceStrength` of 0 applies no forces. The balance has no
stepping: a rig pushed far stands where its feet slid to.

`ActivateRagdoll` writes `Ragdoll.Enabled = true`; recovery writes it back to false. A stale component table with
`Enabled = false` therefore starts recovery when passed to `SetComponent`. The original rigid body or character
returns at the aligned entity transform on the next physics update (a `KinematicRoot` entity never lost them). `AddImpulse` and the rigid-body velocity calls
continue to address ordinary bodies; use repeated `ActivateRagdoll(impulse)` to impulse a live ragdoll. Contact-end
callbacks can cancel an activation by recovering, removing the rig or destroying the actor; that activation returns
false without overriding the callback's final state. Stopping Play/Simulate tears down contacts without gameplay
exit events, consistently with ordinary bodies. Component removal cleans up bodies immediately and queues its
contact-exit callbacks for the next physics dispatch, after component destruction has finished.
