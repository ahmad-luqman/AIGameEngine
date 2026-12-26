-- Feature test driver: exercises every component and the entire Lua scripting API.
--
-- Run headless by ctest (see Tests/Data/FeatureTest/FeatureTest.batch.json). The batch presses Space and the
-- left mouse button for the first frame, releases them and moves the mouse, plays ~3 seconds (failing on any
-- script error), then calls FeatureTest.Report(), which raises an error listing every failed check.

FeatureTest = { Checks = 0, Failures = {}, Phase = "create", Quit = false }
FeatureTestEvents = FeatureTestEvents or {}

local Checks = require("Assets.Scripts.Lib.Checks").New(FeatureTest, "FeatureTest")
local Check, Expect, ExpectError = Checks.Check, Checks.Expect, Checks.ExpectError

local function Near(a, b, epsilon)
	return math.abs(a - b) <= (epsilon or 1e-4)
end

local function NearVec(a, b, epsilon)
	return Near(a.x, b.x, epsilon) and Near(a.y, b.y, epsilon) and Near(a.z, b.z, epsilon)
end

function FeatureTest.Report()
	if #FeatureTest.Failures > 0 then
		error(string.format("%d of %d checks failed: %s", #FeatureTest.Failures, FeatureTest.Checks, table.concat(FeatureTest.Failures, "; ")))
	end
	if FeatureTest.Phase ~= "done" then
		error("feature test did not finish (phase: " .. FeatureTest.Phase .. ")")
	end
	return string.format("PASS: %d checks", FeatureTest.Checks)
end

local Driver = {}
Driver.Properties = { Duration = 3.0, Note = "default", Offset = Vec3(0, 0, 0), Verbose = false }

-- ---------------------------------------------------------------------------------------------
-- Static API checks (OnCreate)
-- ---------------------------------------------------------------------------------------------

local function TestMath()
	local a, b = Vec3(1, 2, 3), Vec3(4, 5, 6)
	Check("Vec3 add", (a + b) == Vec3(5, 7, 9))
	Check("Vec3 sub", (b - a) == Vec3(3, 3, 3))
	Check("Vec3 scale", (a * 2) == Vec3(2, 4, 6) and (2 * a) == Vec3(2, 4, 6))
	Check("Vec3 mul/div", (a * b) == Vec3(4, 10, 18) and (b / 2).x == 2)
	Check("Vec3 unary minus", (-a) == Vec3(-1, -2, -3))
	Check("Vec3 dot/cross", a:Dot(b) == 32 and Vec3(1, 0, 0):Cross(Vec3(0, 1, 0)) == Vec3(0, 0, 1))
	Check("Vec3 length/normalized", Near(Vec3(3, 4, 0):Length(), 5) and Near(Vec3(0, 0, 9):Normalized().z, 1))
	Check("Vec3 distance/lerp", Near(a:Distance(b), math.sqrt(27)) and a:Lerp(b, 0.5) == Vec3(2.5, 3.5, 4.5))
	local v = Vec3(1)
	v.y = 7
	Check("Vec3 fields", v.x == 1 and v.y == 7 and string.find(tostring(v), "Vec3") ~= nil)
	Check("Vec2", (Vec2(1, 2) + Vec2(3, 4)) == Vec2(4, 6) and Near(Vec2(3, 4):Length(), 5) and Vec2(1, 0):Dot(Vec2(0, 1)) == 0)
	Check("Vec4", (Vec4(1, 2, 3, 4) * 2) == Vec4(2, 4, 6, 8) and Vec4(1).w == 1)

	local q = Quat.AngleAxis(Math.Radians(90), Vec3(0, 1, 0))
	Check("Quat rotate", NearVec(q * Vec3(1, 0, 0), Vec3(0, 0, -1)))
	Check("Quat identity/inverse", NearVec((q * q:Inverse()) * Vec3(1, 2, 3), Vec3(1, 2, 3)) and Quat.Identity() == Quat(1, 0, 0, 0))
	Check("Quat euler", NearVec(Quat.FromEuler(Vec3(0, Math.Radians(90), 0)):ToEuler(), Vec3(0, Math.Radians(90), 0), 1e-3))
	Check("Quat slerp/normalized", Near(Quat.Slerp(Quat.Identity(), q, 0.5):Normalized().w, math.cos(Math.Radians(22.5)), 1e-4))
	Check("Quat look rotation", NearVec(Quat.LookRotation(Vec3(1, 0, 0)) * Vec3(0, 0, -1), Vec3(1, 0, 0), 1e-4))

	Check("Math constants", Near(Math.Pi, math.pi, 1e-6) and Near(Math.Degrees(Math.Radians(45)), 45))
	Check("Math clamp/lerp/sign", Math.Clamp(5, 0, 1) == 1 and Math.Lerp(0, 10, 0.25) == 2.5 and Math.Sign(-3) == -1)
	Math.Seed(42)
	local first = Math.Random()
	Math.Seed(42)
	Check("Math.Random is seedable", Math.Random() == first)
	local r = Math.RandomInt(3, 5)
	Check("Math.RandomInt range", r >= 3 and r <= 5)
	local f = Math.Random(-2, -1)
	Check("Math.Random(min, max) range", f >= -2 and f <= -1)
	-- Lua's math.random shares the engine generator, so it is deterministic too (Lua seeds it from the clock).
	math.randomseed(7)
	local a, b, c = math.random(), math.random(10), math.random(-3, 3)
	math.randomseed(7)
	Check("math.random is deterministic", math.random() == a and math.random(10) == b and math.random(-3, 3) == c)
	Check("math.random ranges", a >= 0 and a < 1 and b >= 1 and b <= 10 and c >= -3 and c <= 3 and math.type(b) == "integer")
	Check("math.random empty interval errors", not pcall(math.random, -1))
end

local function TestEntities(self)
	local e = self.Entity
	Check("Entity identity", e:IsValid() and e.Name == "FeatureTestDriver" and e.ID > 0 and string.find(tostring(e), "FeatureTestDriver") ~= nil)
	Check("Entity equality", e == Scene.GetEntityByID(e.ID))

	-- Properties (defaults and per-entity overrides from the scene).
	Check("Script property override (number)", self.Duration == 4.5)
	Check("Script property override (string)", self.Note == "from scene")
	Check("Script property override (vector)", self.Offset == Vec3(1, 2, 3))
	Check("Script property default (bool)", self.Verbose == false)

	-- Transform access.
	local probe = Scene.CreateEntity("TransformProbe")
	probe.Translation = Vec3(1, 2, 3)
	probe.Scale = Vec3(2, 2, 2)
	probe.EulerAngles = Vec3(0, Math.Radians(90), 0)
	Check("Translation/Scale", probe.Translation == Vec3(1, 2, 3) and probe.Scale == Vec3(2, 2, 2))
	Check("EulerAngles/Rotation", NearVec(probe.EulerAngles, Vec3(0, Math.Radians(90), 0), 1e-3) and Near(probe.Rotation.w, math.cos(Math.Radians(45)), 1e-4))
	Check("Direction vectors", NearVec(probe:GetForward(), Vec3(-1, 0, 0), 1e-4) and NearVec(probe:GetRight(), Vec3(0, 0, -1), 1e-4) and NearVec(probe:GetUp(), Vec3(0, 1, 0), 1e-4))
	probe.Rotation = Quat.Identity()
	probe:LookAt(Vec3(1, 2, -10))
	Check("LookAt", NearVec(probe:GetForward(), Vec3(0, 0, -1), 1e-4))
	probe.WorldPosition = Vec3(5, 5, 5)
	Check("WorldPosition", probe.WorldPosition == Vec3(5, 5, 5))
	probe.Name = "Renamed"
	Check("Rename", probe.Name == "Renamed" and Scene.FindEntityByName("Renamed") == probe)

	-- Hierarchy.
	local child = Scene.CreateEntity("Child")
	child:SetParent(probe)
	child.Translation = Vec3(0, 1, 0)
	Check("SetParent/GetParent", child:GetParent() == probe and #probe:GetChildren() == 1 and probe:FindChild("Child") == child)
	Check("World position through hierarchy", NearVec(child.WorldPosition, Vec3(5, 7, 5), 1e-3))
	ExpectError("Parent cycle rejected", function() probe:SetParent(child) end, "descendant")
	child:SetParent(nil)
	Check("Unparent", child:GetParent() == nil)

	-- Scene queries.
	Check("FindEntityByName", Scene.FindEntityByName("Ground") ~= nil and Scene.FindEntityByName("Nobody") == nil)
	Check("FindEntitiesByName", #Scene.FindEntitiesByName("Pillar") == 2)
	Check("GetEntitiesWith", #Scene.GetEntitiesWith("SpotLight") == 1 and #Scene.GetEntitiesWith("Script") >= 3)
	Check("GetPrimaryCamera", Scene.GetPrimaryCamera() ~= nil and Scene.GetPrimaryCamera().Name == "MainCamera")
	Check("GetEntityCount", Scene.GetEntityCount() > 15)
	ExpectError("GetEntitiesWith unknown component", function() Scene.GetEntitiesWith("Nope") end, "unknown component")

	-- Components: generic access through the component registry.
	Expect("AddComponent with data", function() probe:AddComponent("PointLight", { Intensity = 7, Color = { 1, 0, 0 } }) end)
	local light = probe:GetComponent("PointLight")
	Check("GetComponent", light ~= nil and light.Intensity == 7 and light.Color[1] == 1)
	light.Radius = 3
	probe:SetComponent("PointLight", light)
	Check("SetComponent", probe:GetComponent("PointLight").Radius == 3)
	for _, kind in ipairs({ "PointLight", "SpotLight" }) do
		local lamp = Scene.GetEntitiesWith(kind)[1]
		local original = lamp:GetComponent(kind)
		lamp:SetComponent(kind, { CastShadows = true, ShadowSoftness = 2.5 })
		local shadow = lamp:GetComponent(kind)
		Check(kind .. " shadow controls", shadow.CastShadows and shadow.ShadowSoftness == 2.5)
		lamp:SetComponent(kind, { CastShadows = false, ShadowSoftness = 0 })
		shadow = lamp:GetComponent(kind)
		Check(kind .. " shadow disable", not shadow.CastShadows and shadow.ShadowSoftness == 0)
		Check(kind .. " negative softness rejected", not pcall(function() lamp:SetComponent(kind, { ShadowSoftness = -1 }) end))
		Check(kind .. " numeric shadow flag rejected", not pcall(function() lamp:SetComponent(kind, { CastShadows = 1 }) end))
		lamp:SetComponent(kind, original)
	end
	Check("HasComponent", probe:HasComponent("PointLight") and not probe:HasComponent("SpotLight"))
	probe:RemoveComponent("PointLight")
	Check("RemoveComponent", not probe:HasComponent("PointLight") and probe:GetComponent("PointLight") == nil)
	ExpectError("Unknown component", function() probe:AddComponent("Teleporter") end, "unknown component")
	ExpectError("Invalid field", function() probe:AddComponent("RigidBody", { Mas = 1 }) end, "Mas")
	ExpectError("Core component removal", function() probe:RemoveComponent("Transform") end, "cannot be removed")
	ExpectError("SetComponent on missing component", function() probe:SetComponent("Camera", {}) end, "no Camera")

	-- Every component type round-trips through Lua.
	for _, name in ipairs({ "Camera", "Mesh", "Animator", "PropertyAnimation", "Material", "DirectionalLight", "PointLight", "SpotLight", "SkyLight", "PostProcess", "RigidBody",
		"BoxCollider", "SphereCollider", "CapsuleCollider", "MeshCollider", "Joint", "CharacterController", "AudioSource", "AudioListener", "AudioReverbZone", "ParticleEmitter", "UIRect", "UIImage", "UIText", "UIButton", "UISlider", "UICheckbox", "UITextInput", "UIDropdown", "UIScrollView", "UIPanel", "UINavigation", "UIFocusRing", "Prefab", "BoneAttachment", "InverseKinematics", "SpringBone", "Ragdoll", "Networked" }) do
		local holder = Scene.CreateEntity("Holder" .. name)
		Expect("AddComponent " .. name, function() holder:AddComponent(name) end)
		local data = holder:GetComponent(name)
		Expect("SetComponent round trip " .. name, function() holder:SetComponent(name, data) end)
		holder:Destroy()
	end

	-- Networked marks network-replicated entities; without a session it is plain data.
	local networkedProbe = Scene.FindEntityByName("NetworkedProbe")
	local networked = networkedProbe and networkedProbe:GetComponent("Networked")
	Check("Networked fields", networked ~= nil and networked.Owner == 2 and networked.Authority == "Owner" and Near(networked.Priority, 3, 1e-6) and networked.MaxInputSpeed == 1000)
	ExpectError("Networked MaxInputSpeed range", function() networkedProbe:SetComponent("Networked", { MaxInputSpeed = 0 }) end, "MaxInputSpeed")
	ExpectError("Networked Priority range", function() networkedProbe:SetComponent("Networked", { Priority = 0 }) end, "Priority")
	ExpectError("Networked Authority names", function() networkedProbe:SetComponent("Networked", { Authority = "Client" }) end, "Authority")

	local coated = Scene.CreateEntity("MaterialExtensionsProbe")
	coated:AddComponent("Material", { Clearcoat = 0.8, ClearcoatRoughness = 0.2, Transmission = 0.6,
		UVOffset = { 0.1, 0.2 }, UVScale = { 2, 3 }, UVRotation = 0.5,
		ClearcoatMap = "Assets/Textures/Checker.png", ClearcoatRoughnessMap = "Assets/Textures/Checker.png",
		ClearcoatNormalMap = "Assets/Textures/Checker.png", TransmissionMap = "Assets/Textures/Checker.png" })
	local coat = coated:GetComponent("Material")
	Check("Material Clearcoat", Near(coat.Clearcoat,0.8,1e-6))
	Check("Material ClearcoatRoughness", Near(coat.ClearcoatRoughness,0.2,1e-6))
	Check("Material Transmission", Near(coat.Transmission,0.6,1e-6))
	Check("Material UVRotation", coat.UVRotation==0.5)
	Check("Material UVScale", coat.UVScale[1]==2)
	Check("Material UVOffset", Near(coat.UVOffset[2],0.2,1e-6))
	Check("Material extension map", coat.TransmissionMap=="Assets/Textures/Checker.png")
	local persisted = Scene.FindEntityByName("MaterialExtensionData"):GetComponent("Material")
	Check("Persisted material extensions", Near(persisted.Clearcoat,0.8,1e-6) and persisted.UVRotation==0.5)

	-- Material assets: a .bmaterial file or a model's imported material replaces the inline values.
	coated:SetComponent("Material", { Material = "Assets/Materials/Checker.bmaterial" })
	Check("Material asset reference", coated:GetComponent("Material").Material == "Assets/Materials/Checker.bmaterial")
	coated:SetComponent("Material", { Material = "Assets/Models/TexturedCube.glb#material/0" })
	Check("Imported material reference", coated:GetComponent("Material").Material == "Assets/Models/TexturedCube.glb#material/0")
	ExpectError("Material asset type", function() coated:SetComponent("Material", { Material = "Assets/Textures/Checker.png" }) end, "must be a .bmaterial file or <.gltf/.glb model>#material/<n>")
	local pillarMaterials = {}
	for _, pillar in ipairs(Scene.FindEntitiesByName("Pillar")) do
		pillarMaterials[pillar:GetComponent("Material").Material] = true
	end
	Check("Persisted material assets", pillarMaterials["Assets/Materials/Checker.bmaterial"] and pillarMaterials["Assets/Models/TexturedCube.glb#material/0"])
	ExpectError("Material transmission range", function() coated:SetComponent("Material", { Transmission = 2 }) end, "Transmission 2 must be in [0, 1]")
	ExpectError("Material emissive intensity range", function() coated:SetComponent("Material", { EmissiveIntensity = -1 }) end, "EmissiveIntensity -1 must be finite and nonnegative")
	coated:Destroy()

	local rig = Scene.FindEntityByName("AnimationRig")
	Check("GetAnimationClips", #rig:GetAnimationClips() == 3)
	Check("GetAnimationDuration", rig:GetAnimationDuration() == 2)
	Check("IsAnimationPlaying", rig:IsAnimationPlaying())
	rig:PauseAnimation()
	Check("PauseAnimation", not rig:IsAnimationPlaying())
	Check("SetAnimationTime", rig:SetAnimationTime(1))
	Check("GetAnimationTime", rig:GetAnimationTime() == 1)
	rig:StopAnimation()
	Check("StopAnimation", not rig:IsAnimationPlaying() and rig:GetAnimationTime() == 0)
	Check("PlayAnimation", rig:PlayAnimation("Bend"))
	ExpectError("Animation clip numeric type", function() rig:PlayAnimation(5) end, "clip must be a string or nil")
	ExpectError("Animation clip boolean type", function() rig:PlayAnimation(true) end, "clip must be a string or nil")
	Check("CrossFadeAnimation", rig:CrossFadeAnimation("Step", .5))
	Check("BlendAnimations", rig:BlendAnimations("Bend", "Cubic", .5))
	Check("Animation missing clip", not rig:PlayAnimation("Missing"))
	Check("Animation bad time", not rig:SetAnimationTime(-1))
	ExpectError("Animation pause type", function() rig:PauseAnimation(1) end, "paused must be")
	ExpectError("Animation speed validation", function() rig:SetComponent("Animator", { Speed = -1 }) end, "Speed must be")
	ExpectError("Animation event validation", function() rig:SetComponent("Animator", { Events = { { Name = "" } } }) end, "Events[0].Name must not be empty")
	ExpectError("Animation LOD interval validation", function() rig:SetComponent("Animator", { LODInterval = 0 }) end, "LODInterval must be")
	rig:SetComponent("Animator", { LODDistance = 40, LODInterval = 3 })
	Check("Animator LOD fields", rig:GetComponent("Animator").LODDistance == 40 and rig:GetComponent("Animator").LODInterval == 3)
	rig:SetComponent("Animator", { LODDistance = 0, LODInterval = 1 })
	Check("Animator lists", #rig:GetComponent("Animator").Events == 1 and rig:GetComponent("Animator").BlendSpaces[1].Samples[2].Clip == "Cubic")
	Check("PlayBlendSpace", rig:PlayBlendSpace("Locomotion", 0.25))
	local weights = rig:GetBlendSpaceWeights()
	Check("GetBlendSpaceWeights", Near(weights.Step, 0.75, 1e-5) and Near(weights.Cubic, 0.25, 1e-5))
	Check("SetBlendSpaceParameter", rig:SetBlendSpaceParameter(1) and Near(rig:GetBlendSpaceWeights().Cubic, 1, 1e-5))
	Check("PlayBlendSpace missing space", not rig:PlayBlendSpace("Missing", 0))
	ExpectError("PlayBlendSpace parameter type", function() rig:PlayBlendSpace("Locomotion", 0, "up") end, "must be a number or nil")
	local tip, tipRotation, tipScale = rig:GetBoneTransform("Tip")
	Check("GetBoneTransform", tip ~= nil and Near(tip.x, 1000, 3) and tipRotation ~= nil and tipScale ~= nil)
	Check("GetBoneTransform missing joint", rig:GetBoneTransform("Missing") == nil)

	local stateRig = Scene.FindEntityByName("StateMachineRig")
	Check("GetAnimationState", stateRig:GetAnimationState() == "Idle")
	Check("SetAnimationParameter float", stateRig:SetAnimationParameter("Speed", 1))
	Check("SetAnimationParameter bool", stateRig:SetAnimationParameter("Grounded", true))
	Check("SetAnimationTrigger", stateRig:SetAnimationTrigger("Move"))
	Check("Animation parameter type mismatch", not stateRig:SetAnimationParameter("Speed", true))
	ExpectError("Animation parameter nil", function() stateRig:SetAnimationParameter("Speed", nil) end, "must be a number or boolean")
	ExpectError("Animation parameter string", function() stateRig:SetAnimationParameter("Speed", "fast") end, "must be a number or boolean")
	ExpectError("Animation parameter table", function() stateRig:SetAnimationParameter("Speed", {}) end, "must be a number or boolean")

	-- Layers and inverse kinematics.
	local ikRig = Scene.FindEntityByName("IKRig")
	Check("GetAnimationLayerWeight", ikRig:GetAnimationLayerWeight("Wave") == 1 and ikRig:GetAnimationLayerWeight("Missing") == nil)
	Check("SetAnimationLayerWeight", ikRig:SetAnimationLayerWeight("Breathe", 0.5) and ikRig:GetAnimationLayerWeight("Breathe") == 0.5)
	Check("SetAnimationLayerWeight fade", ikRig:SetAnimationLayerWeight("Breathe", 1, 0.25) and ikRig:GetAnimationLayerWeight("Breathe") == 0.5)
	Check("PlayAnimationLayer", ikRig:PlayAnimationLayer("Wave") and ikRig:PlayAnimationLayer("Wave", "Wave"))
	Check("PlayAnimationLayer missing", not ikRig:PlayAnimationLayer("Missing") and not ikRig:PlayAnimationLayer("Wave", "Missing"))
	ExpectError("PlayAnimationLayer clip type", function() ikRig:PlayAnimationLayer("Wave", 1) end, "clip must be a string or nil")
	ExpectError("Animation layer validation", function() ikRig:SetComponent("Animator", { Layers = { { Name = "A" }, { Name = "A" } } }) end, "is already used by Layers[0]")
	Check("Animator layer lists", ikRig:GetComponent("Animator").Layers[1].Mask[1].Joint == "RightUpperArm" and ikRig:GetComponent("Animator").Layers[2].Blend == "Additive")
	-- An upper-body graph layer with a shared mask asset; parameters reach it through the Animator.
	Check("GetAnimationLayerState", ikRig:GetAnimationLayerState("Upper") == "Rest" and ikRig:GetAnimationLayerState("Wave") == "" and ikRig:GetAnimationLayerState("Missing") == nil)
	Check("Layer graph parameter", ikRig:SetAnimationParameter("Waving", true))
	Check("Layer graph and mask asset fields", ikRig:GetComponent("Animator").Layers[3].MaskAsset == "Assets/Animations/UpperBody.banimmask" and ikRig:GetComponent("Animator").Preview == true)
	-- Layers that keep their own parameters: SetAnimationParameter above reached Upper and passed Own by.
	Check("OwnParameters layer field", ikRig:GetComponent("Animator").Layers[4].OwnParameters and not ikRig:GetComponent("Animator").Layers[3].OwnParameters)
	Check("SetAnimationLayerParameter", ikRig:SetAnimationLayerParameter("Own", "Waving", true) and not ikRig:SetAnimationLayerParameter("Own", "Missing", 1) and not ikRig:SetAnimationLayerParameter("Wave", "Waving", true) and not ikRig:SetAnimationLayerParameter("Nowhere", "Waving", true))
	ExpectError("SetAnimationLayerParameter value", function() ikRig:SetAnimationLayerParameter("Own", "Waving") end, "must be a number or boolean")
	ExpectError("SetAnimationLayerParameter without Animator", function() Scene.FindEntityByName("IKFloor"):SetAnimationLayerParameter("Own", "Waving", true) end, "needs the Animator component")
	Check("SetAnimationLayerTrigger", ikRig:SetAnimationLayerTrigger("Own", "Flourish") and not ikRig:SetAnimationLayerTrigger("Own", "Waving") and not ikRig:SetAnimationLayerTrigger("Nowhere", "Flourish"))
	ExpectError("SetAnimationLayerTrigger without Animator", function() Scene.FindEntityByName("IKFloor"):SetAnimationLayerTrigger("Own", "Flourish") end, "needs the Animator component")
	Check("SetIKTarget", ikRig:SetIKTarget("Head", Vec3(1003, 1.7, 23)))
	Check("SetIKTarget entity", ikRig:SetIKTarget("LeftArm", Scene.FindEntityByName("IKHandle")))
	Check("SetIKTarget rotation", ikRig:SetIKTarget("RightFoot", Vec3(1000, 0, 20), Quat.Identity()) and ikRig:ClearIKTarget("RightFoot"))
	Check("ClearIKTarget", ikRig:ClearIKTarget("LeftFoot"))
	Check("SetIKWeight", ikRig:SetIKWeight("Head", 0.5) and ikRig:GetIKWeight("Head") == 0.5 and ikRig:SetIKWeight("Head", 1))
	Check("GetIKWeight", ikRig:GetIKWeight("LeftArm") == 1 and ikRig:GetIKWeight("Missing") == nil)
	Check("SetIKTarget missing", not ikRig:SetIKTarget("Missing", Vec3(0, 0, 0)))
	ExpectError("SetIKTarget type", function() ikRig:SetIKTarget("Head", "up") end, "must be a Vec3 or an Entity")
	ExpectError("SetIKTarget without component", function() rig:SetIKTarget("Head", Vec3(0, 0, 0)) end, "needs the InverseKinematics component")
	ExpectError("IK chain validation", function() ikRig:SetComponent("InverseKinematics", { Chains = { { ChainLength = 0 } } }) end, "ChainLength 0 must be between 1 and 16")
	Check("InverseKinematics lists", ikRig:GetComponent("InverseKinematics").Chains[3].Type == "LookAt")
	Check("Fabrik and follow-target chains", ikRig:GetComponent("InverseKinematics").Chains[5].Type == "Fabrik" and ikRig:GetComponent("InverseKinematics").Chains[5].FollowTarget and ikRig:GetComponent("InverseKinematics").Target == Scene.FindEntityByName("IKHandle").ID)
	local limited = ikRig:GetComponent("InverseKinematics").Chains[5]
	Check("Fabrik joint limits", limited.SwingAngle == 150 and limited.TwistMin == -60 and limited.TwistMax == 60 and limited.JointLimits[1].Joint == "RightForeArm" and limited.JointLimits[1].SwingAngle == 120 and limited.JointLimits[1].TwistMax == 10)
	ExpectError("IK joint limit validation", function() ikRig:SetComponent("InverseKinematics", { Chains = { { Type = "Fabrik", TwistMin = 20, TwistMax = 10 } } }) end, "must not exceed TwistMax")
	Check("IsIKFootLocked", ikRig:IsIKFootLocked("LeftFoot") ~= nil and ikRig:IsIKFootLocked("Head") == false and ikRig:IsIKFootLocked("Missing") == nil)

	-- Spring bones.
	local springRig = Scene.FindEntityByName("SpringRig")
	Expect("ResetSpringBones", function() springRig:ResetSpringBones() end)
	ExpectError("ResetSpringBones without component", function() rig:ResetSpringBones() end, "needs the SpringBone component")
	ExpectError("Spring chain validation", function() springRig:SetComponent("SpringBone", { Chains = { { Name = "A", Stiffness = -1 } } }) end, "Stiffness -1 must be between 0 and 10000")
	Check("SpringBone lists", springRig:GetComponent("SpringBone").Chains[1].Joint == "RightUpperArm" and springRig:GetComponent("SpringBone").Colliders[1].Joint == "Chest")
	local springs = springRig:GetComponent("SpringBone")
	Check("SpringBone follow-up fields", springs.Chains[2].MaxAngle == 30 and springs.Chains[2].CollidePhysics and springs.Chains[1].Colliders[1].Name == "Chest" and springs.Colliders[1].Name == "Chest")
	Check("SpringBone layers and sweeps", springs.Chains[2].Layer == "Debris" and springs.Chains[2].Continuous and springs.Chains[1].Layer == "" and not springs.Chains[1].Continuous)
	ExpectError("Spring MaxAngle validation", function() springRig:SetComponent("SpringBone", { Chains = { { Name = "A", MaxAngle = 181 } } }) end, "MaxAngle 181 must be between 0 and 180")

	-- Passive skeleton physics and get-up recovery.
	local ragdoll = Scene.FindEntityByName("RagdollRig")
	Check("IsRagdollActive initially", not ragdoll:IsRagdollActive())
	Check("ActivateRagdoll", ragdoll:ActivateRagdoll(Vec3(1, 0, 0)) and ragdoll:IsRagdollActive())
	Check("ActivateRagdoll repeated", ragdoll:ActivateRagdoll())
	Check("RecoverRagdoll", ragdoll:RecoverRagdoll("Bend", 0.1) and not ragdoll:IsRagdollActive())
	Check("Ragdoll lists", ragdoll:GetComponent("Ragdoll").Bones[1].SwingAngle == 35)
	Check("GetRagdollMotorStrength", ragdoll:GetRagdollMotorStrength() == 0.5 and ragdoll:GetComponent("Ragdoll").MotorTorque == 200)
	Check("Ragdoll bone motor strength", ragdoll:GetComponent("Ragdoll").Bones[1].MotorStrength == 0.75)
	local balance = ragdoll:GetComponent("Ragdoll")
	Check("Ragdoll balance settings", balance.BalanceStrength == 0.5 and balance.BalanceFrequency == 4 and Near(balance.BalanceDamping, 0.9, 1e-6) and balance.BalanceMaxTilt == 40)
	Check("IsRagdollBalanced", not ragdoll:IsRagdollBalanced())
	ExpectError("Ragdoll balance validation", function() ragdoll:SetComponent("Ragdoll", { BalanceMaxTilt = 200 }) end, "BalanceMaxTilt must be finite")
	-- A partial rig keeps its character and walks on while its limb hangs.
	local partial = Scene.FindEntityByName("PartialRagdollRig")
	Check("Ragdoll KinematicRoot", partial:GetComponent("Ragdoll").KinematicRoot and partial:ActivateRagdoll(Vec3(5, 0, 0)) and partial:IsRagdollActive())
	partial:Move(Vec3(1, 0, 0))
	Check("Partial ragdoll recovers in place", partial:RecoverRagdoll("", 0.1) and partial.Translation.x == 1000)
	Check("SetRagdollMotorStrength", ragdoll:SetRagdollMotorStrength(1, 0.5) and not ragdoll:SetRagdollMotorStrength(2))
	ExpectError("Ragdoll motor strength type", function() ragdoll:SetRagdollMotorStrength(1, "soon") end, "seconds")
	ExpectError("Ragdoll motor validation", function() ragdoll:SetComponent("Ragdoll", { MotorFrequency = 0 }) end, "MotorFrequency must be finite")
	ExpectError("Ragdoll impulse type", function() ragdoll:ActivateRagdoll("bad") end, "impulse must be a Vec3")
	ExpectError("Ragdoll component required", function() rig:ActivateRagdoll() end, "needs the Ragdoll component")

	-- Morph targets and retargeted clip libraries.
	local face = Scene.FindEntityByName("MorphFace")
	local morphTargets = face:GetMorphTargets()
	Check("GetMorphTargets", #morphTargets == 2 and morphTargets[1] == "Smile" and morphTargets[2] == "Blink")
	Check("SetMorphWeight", face:SetMorphWeight("Smile", 1) and face:GetMorphWeight("Smile") == 1)
	Check("SetMorphWeight fade", face:SetMorphWeight("Blink", 0, 0.5) and not face:SetMorphWeight("Missing", 1) and not face:SetMorphWeight("Blink", 2))
	Check("GetMorphWeight", face:GetMorphWeight("Smile") == 1 and face:GetMorphWeight("Missing") == nil)
	Check("ClearMorphWeight", face:ClearMorphWeight("Smile") and face:ClearMorphWeight() and not face:ClearMorphWeight() and not face:ClearMorphWeight(""))
	ExpectError("SetMorphWeight without Animator", function() Scene.FindEntityByName("MorphStatic"):SetMorphWeight("Smile", 1) end, "needs the Animator component")
	ExpectError("ClearMorphWeight target type", function() face:ClearMorphWeight(1) end, "target must be a string or nil")
	ExpectError("SetMorphWeight seconds type", function() face:SetMorphWeight("Smile", 1, "soon") end, "SetMorphWeight: seconds must be a number or nil")
	local hero = Scene.FindEntityByName("RetargetHero")
	local heroClips = hero:GetAnimationClips()
	Check("Animator ClipLibraries", #heroClips == 4 and heroClips[1] == "Idle" and heroClips[2] == "Wave" and hero:PlayAnimation("Walk") and hero:GetAnimationDuration() == 1)
	local library = hero:GetComponent("Animator").ClipLibraries[1]
	Check("Animator clip library lists", library.Mesh == "Assets/Models/MixamoRig.gltf" and library.Joints[1].Target == "spine_02" and library.Joints[1].Offset[2] == 5)
	Check("Animator clip library joint map and reference pose", library.JointMap == "Assets/Animations/Humanoid.bjointmap" and library.ReferenceClip == "Idle" and library.ReferenceTime == 0 and library.ModelReferenceClip == "")
	hero:SetComponent("Animator", { HiddenNodes = { { Node = "ForearmMarker" } } })
	Check("Animator HiddenNodes", hero:GetComponent("Animator").HiddenNodes[1].Node == "ForearmMarker" and hero:GetAnimationDuration() == 1)
	ExpectError("Animator HiddenNodes duplicates", function() hero:SetComponent("Animator", { HiddenNodes = { { Node = "head" }, { Node = "head" } } }) end, "is already used by HiddenNodes[0]")
	hero:SetComponent("Animator", { HiddenNodes = {} })
	ExpectError("Clip library joint map type", function() hero:SetComponent("Animator", { ClipLibraries = { { Mesh = library.Mesh, JointMap = "Assets/Animations/UpperBody.banimmask" } } }) end, "must be a .bjointmap file")
	ExpectError("Clip library joint validation", function() hero:SetComponent("Animator", { ClipLibraries = { { Mesh = library.Mesh, Joints = { { Target = "pelvis" }, { Target = "pelvis" } } } } }) end, "is already used by Joints[0]")

	-- Other scripts.
	local spinner = Scene.FindEntityByName("Turntable"):GetScript()
	Check("GetScript", spinner ~= nil and spinner.Label == "turntable" and spinner.Speed == 2.0)
	Check("GetScript on entity without script", Scene.FindEntityByName("Ground"):GetScript() == nil)

	-- Destruction and stale handles.
	local doomed = Scene.CreateEntity("Doomed")
	Scene.Destroy(doomed)
	self.Doomed = doomed
	child:Destroy()
	probe:Destroy()
end

local function TestSystems(self)
	-- Logging (also print).
	Log.Trace("FeatureTest trace")
	Log.Info("FeatureTest info", 1, true, Vec3(1, 2, 3))
	Log.Warn("FeatureTest warn (expected)")
	print("FeatureTest print")

	-- Debug drawing.
	Expect("Debug drawing", function()
		Debug.DrawLine(Vec3(0, 0, 0), Vec3(1, 1, 1))
		Debug.DrawLine(Vec3(0, 0, 0), Vec3(1, 0, 0), Vec4(1, 0, 0, 1))
		Debug.DrawArrow(Vec3(0, 0, 0), Vec3(0, 2, 0))
		Debug.DrawBox(Vec3(0, 1, 0), Vec3(0.5, 0.5, 0.5), Vec4(0, 1, 0, 1))
		Debug.DrawSphere(Vec3(0, 1, 0), 0.5)
	end)

	-- Screen-space UI.
	local canvas = UI.GetSize()
	Check("UI.GetSize", canvas.y == 1080 and canvas.x > 0)
	Expect("UI drawing", function()
		UI.Rect(10, 10, 200, 60)
		UI.Rect(10, 10, 200, 60, Vec4(0, 0, 0, 0.5))
		UI.Text("Feature test", 20, 20)
		UI.Text("Centered", canvas.x * 0.5, 100, 48, Vec4(1, 1, 0, 1), "Center")
		UI.Text("Right", canvas.x - 20, 100, 24, Vec4(1, 1, 1, 1), "Right")
	end)
	ExpectError("UI.Text invalid alignment", function() UI.Text("x", 0, 0, 20, Vec4(1), "Middle") end, "align")
	Expect("UI options and images", function()
		UI.Text("Anchored", -20, -20, { Size = 24, Anchor = "BottomRight", Font = "Assets/Fonts/Karla-Regular.ttf", Shadow = false })
		UI.Text("Wrapped paragraph of text", 0, 200, { Anchor = "Top", Align = "Center", Width = 300 })
		UI.Rect(0, 0, 100, 20, { Color = Vec4(1, 1, 1, 0.5), Anchor = Vec2(0.5, 0.5), Pivot = Vec2(0.5, 0.5) })
		UI.Image("Assets/Textures/UIPanel.png", 20, 20, 64, 64)
		UI.Image("Assets/Textures/UIPanel.png", 20, 20, 200, 80, { Slice = Vec4(10, 10, 10, 10), SliceScale = 2, Tint = Vec4(1, 1, 1, 0.8), Anchor = "TopLeft" })
	end)
	Check("UI.Image sprite and transform options", pcall(function()
		UI.Image("Assets/Textures/UIPanel.png", 20, 20, 100, 100, { UVMin = Vec2(0), UVMax = Vec2(1), SpriteColumns = 2, SpriteRows = 2, SpriteFrame = 3, Rotation = 25, Scale = Vec2(1.1, 0.9) })
	end))
	ExpectError("UI unknown option", function() UI.Rect(0, 0, 1, 1, { Colour = Vec4(1) }) end, "unknown option 'Colour'")
	ExpectError("UI unknown anchor", function() UI.Text("x", 0, 0, { Anchor = "Middle" }) end, "unknown Anchor 'Middle'")
	ExpectError("UI.Image without a texture", function() UI.Image("", 0, 0, 1, 1) end, "texture path is empty")
	ExpectError("UI non-finite position", function() UI.Rect(0 / 0, 0, 1, 1) end, "x must be between")
	ExpectError("UI out-of-range font size", function() UI.Text("x", 0, 0, 1000) end, "size must be between 4 and 512")

	-- UI components: laid out from the parent's rect (the HUD is inset by 24 units from the canvas edges).
	local function RectIs(rect, x, y, w, h)
		return rect ~= nil and Near(rect.x, x) and Near(rect.y, y) and Near(rect.z, w) and Near(rect.w, h)
	end
	local hud = Scene.FindEntityByName("HUD")
	local panel = Scene.FindEntityByName("ScorePanel")
	local label = Scene.FindEntityByName("ScoreLabel")
	local banner = Scene.FindEntityByName("Banner")
	Check("UI.GetRect stretched", RectIs(UI.GetRect(hud), 24, 24, canvas.x - 48, canvas.y - 48))
	Check("UI.GetRect anchored to a corner", RectIs(UI.GetRect(panel), canvas.x - 24 - 360, 24, 360, 120))
	Check("UI.GetRect nested and inset", RectIs(UI.GetRect(label), canvas.x - 24 - 340, 36, 320, 96))
	Check("UI.GetRect bottom bar", RectIs(UI.GetRect(banner), 24, canvas.y - 24 - 64, canvas.x - 48, 64))
	Check("UI.GetRect without a UIRect fills the parent", RectIs(UI.GetRect(Scene.FindEntityByName("BannerText")), 24, canvas.y - 88, canvas.x - 48, 64))
	Check("UI.GetRect hidden", UI.GetRect(Scene.FindEntityByName("HiddenMenu")) == nil)
	Check("UI.GetRect without UI components", UI.GetRect(Scene.FindEntityByName("Sun")) == nil)
	local text = label:GetComponent("UIText")
	Check("UIText fields", text.Text == "SCORE 1250" and text.Font == "Assets/Fonts/Karla-Regular.ttf" and text.HorizontalAlign == "Right" and text.VerticalAlign == "Middle")
	local image = panel:GetComponent("UIImage")
	Check("UIImage fields", image.Texture == "Assets/Textures/UIPanel.png" and image.Slice[1] == 10 and image.SliceScale == 2)
	local rect = panel:GetComponent("UIRect")
	rect.Position = Vec2(-10, 30)
	panel:SetComponent("UIRect", rect)
	Check("UIRect SetComponent moves the rect", RectIs(UI.GetRect(panel), canvas.x - 24 - 370, 54, 360, 120))
	Check("UIRect moves its children", RectIs(UI.GetRect(label), canvas.x - 24 - 350, 66, 320, 96))
	rect.Position = Vec2(0, 0)
	panel:SetComponent("UIRect", rect)
	ExpectError("UIRect anchors out of range", function() panel:SetComponent("UIRect", { AnchorMin = Vec2(-1, 0) }) end, "AnchorMin.x must be between 0 and 1")
	ExpectError("UIRect anchors crossed", function() panel:SetComponent("UIRect", { AnchorMin = Vec2(1, 1), AnchorMax = Vec2(0, 1) }) end, "AnchorMax.x must not be less than AnchorMin.x")
	ExpectError("UIText font size", function() label:SetComponent("UIText", { FontSize = 1000 }) end, "FontSize must be between 4 and 512")
	ExpectError("UIText alignment", function() label:SetComponent("UIText", { HorizontalAlign = "Middle" }) end, "HorizontalAlign")
	ExpectError("UIImage slice scale", function() panel:SetComponent("UIImage", { SliceScale = 0 }) end, "SliceScale must be between")
	Check("Rejected UI patches change nothing", RectIs(UI.GetRect(panel), canvas.x - 24 - 360, 24, 360, 120)
		and label:GetComponent("UIText").FontSize == 52 and label:GetComponent("UIText").HorizontalAlign == "Right" and panel:GetComponent("UIImage").SliceScale == 2)

	local measured = UI.MeasureText("Measure", { Size = 24, Font = "Assets/Fonts/Karla-Regular.ttf" })
	Check("UI.MeasureText", measured.x > 0 and measured.y > 0)
	local wrapped = UI.MeasureText("Measure words", { Size = 24, Width = 30 })
	Check("UI.MeasureText wrapping", wrapped.y > measured.y)
	UI.PushClip(0, 0, 100, 100)
	Check("UI.PushClip", pcall(function() UI.Rect(0, 0, 200, 200) end))
	Check("UI.PopClip", pcall(function() UI.PopClip() end))
	-- UI follow-ups are hidden probes so this headless check also runs against the GPU fixture.
	local followups = Scene.FindEntityByName("UIFollowups")
	local followRect = followups:GetComponent("UIRect")
	Check("UIRect clipping and transforms", followRect.ClipChildren and Near(followRect.Rotation, 15) and Near(followRect.Scale[1], 1.2))
	Check("UIScrollView fields", followups:GetComponent("UIScrollView").ContentSize[2] == 600)
	Check("UIPanel blocks input", followups:GetComponent("UIPanel").BlockInput)
	Check("UINavigation defaults", followups:GetComponent("UINavigation").Right == 0)
	Check("UIFocusRing fields", followups:GetComponent("UIFocusRing").Thickness == 2)
	Check("UITextInput fields", Scene.FindEntityByName("TextInputProbe"):GetComponent("UITextInput").Text == "Hello")
	Check("UIDropdown fields", Scene.FindEntityByName("DropdownProbe"):GetComponent("UIDropdown").Selected == 1)
	local sprite = Scene.FindEntityByName("SpriteProbe")
	Check("UIImage sprite sheets", sprite:GetComponent("UIImage").SpriteFrame == 3 and sprite:GetComponent("UIImage").SpriteRows == 2)
	Check("UISlider vertical", sprite:GetComponent("UISlider").Vertical)
	ExpectError("UI sprite frame outside sheet", function() sprite:SetComponent("UIImage", { SpriteFrame = 4 }) end, "SpriteFrame")
	ExpectError("UI scale must be invertible", function() followups:SetComponent("UIRect", { Scale = Vec2(0, 1) }) end, "Scale")

	-- Time.
	Check("Time at start", Time.GetFrame() == 0 and Near(Time.GetElapsed(), 0))
	Time.SetScale(0.5)
	Check("Time.SetScale", Near(Time.GetScale(), 0.5))
	Time.SetScale(1)
	ExpectError("Time.SetScale range", function() Time.SetScale(-1) end, "Time.SetScale: the scale must be a number from 0 to 10")

	-- Physics settings.
	local gravity = Physics.GetGravity()
	Check("Physics.GetGravity (scene setting)", NearVec(gravity, Vec3(0, -9.81, 0), 1e-3))
	Physics.SetGravity(Vec3(0, -20, 0))
	Check("Physics.SetGravity", NearVec(Physics.GetGravity(), Vec3(0, -20, 0)))
	ExpectError("Physics.SetGravity non-finite", function() Physics.SetGravity(Vec3(0, 0 / 0, 0)) end, "must be finite")
	Physics.SetGravity(gravity)

	local effectsProbe = Scene.FindEntityByName("EffectsProbe")
	local effects = effectsProbe:GetComponent("ParticleEmitter")
	Check("Particle polish fields", effects.Lit and effects.SoftDistance == 0.5 and #effects.SizeCurve == 3 and #effects.ColorCurve == 2 and Near(effects.RotationMin, 15) and effects.StartSizeMin == 0.5 and effects.Preview)
	Check("Particle polish emit", effectsProbe:EmitParticles(4) == 4)
	Check("Reverb zone component", effectsProbe:GetComponent("AudioReverbZone").Radius == 2)
	Check("One-shot effect options", Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, 0.2, "SFX", { LowPass = 1000, ReverbSend = 0.2, HighPass = 100, Echo = 0.25, Distortion = 0.1 }))
	ExpectError("One-shot unknown option", function() Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, 1, "SFX", {Bogus=1}) end, "unknown effect option")
	ExpectError("One-shot nonnumeric option", function() Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, 1, "SFX", {Echo="x"}) end, "named numeric effect values")
	ExpectError("One-shot huge option", function() Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, 1, "SFX", {Echo=1e300}) end, "finite float values")
	ExpectError("One-shot infinite option", function() Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, 1, "SFX", {Echo=math.huge}) end, "finite float values")
	ExpectError("One-shot NaN option", function() Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, 1, "SFX", {Echo=0/0}) end, "finite float values")
	Check("One-shot range refused", not Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, 1, "SFX", {Echo=2}))
	local sourceEffects = Scene.FindEntityByName("Speaker"):GetComponent("AudioSource")
	sourceEffects.HighPass = 100; sourceEffects.Echo = 0.2; sourceEffects.Distortion = 0.1
	Scene.FindEntityByName("Speaker"):SetComponent("AudioSource", sourceEffects)
	Check("Live audio effect fields", Near(Scene.FindEntityByName("Speaker"):GetComponent("AudioSource").Echo, 0.2))
	-- Audio.
	local speaker = Scene.FindEntityByName("Speaker")
	Check("AudioSource PlayOnStart", speaker:IsAudioPlaying())
	speaker:StopAudio()
	Check("StopAudio", not speaker:IsAudioPlaying())
	Check("PlayAudio", speaker:PlayAudio() and speaker:IsAudioPlaying())
	Check("Audio.PlayOneShot", Audio.PlayOneShot("Assets/Audio/Beep.wav", Vec3(0, 1, 0), 0.5) and Audio.PlayOneShot("Assets/Audio/Beep.wav"))
	Check("Audio.PlayOneShot missing clip", not Audio.PlayOneShot("Assets/Audio/Missing.wav"))
	local music = Scene.FindEntityByName("Music")
	local musicSource = music:GetComponent("AudioSource")
	Check("AudioSource Bus and Stream", musicSource.Bus == "Music" and musicSource.Stream == true and speaker:GetComponent("AudioSource").Bus == "SFX")
	Check("Streamed music plays", music:IsAudioPlaying())
	Check("Audio.GetBusVolume", Audio.GetBusVolume("Master") == 1 and Audio.GetBusVolume("Music") == 1)
	Check("Audio.SetBusVolume", Audio.SetBusVolume("SFX", 0.25) == true and Near(Audio.GetBusVolume("SFX"), 0.25) and Audio.GetBusVolume("UI") == 1)
	Audio.SetBusVolume("SFX", 1)
	Check("Audio.PlayOneShot on a bus", Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, 0.5, "UI"))
	ExpectError("Audio bus name", function() Audio.SetBusVolume("Voice", 1) end, "Audio.SetBusVolume: unknown audio bus 'Voice' (valid: Master, Music, SFX, UI)")
	ExpectError("Audio.GetBusVolume bus name", function() Audio.GetBusVolume("music") end, "Audio.GetBusVolume: unknown audio bus 'music'")
	ExpectError("Audio.PlayOneShot bus name", function() Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, 1, "Voice") end, "Audio.PlayOneShot: unknown audio bus")
	ExpectError("Audio bus volume range", function() Audio.SetBusVolume("Music", -1) end, "Audio.SetBusVolume: volume must be a finite number >= 0")
	ExpectError("Audio bus volume finite", function() Audio.SetBusVolume("Music", 0 / 0) end, "volume must be a finite number >= 0")
	ExpectError("Audio.PlayOneShot volume", function() Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, -1) end, "Audio.PlayOneShot: volume must be a finite number >= 0 (got -1)")
	ExpectError("Audio.PlayOneShot position finite", function() Audio.PlayOneShot("Assets/Audio/Beep.wav", Vec3(0 / 0, 0, 0)) end, "Audio.PlayOneShot: position must be finite")
	ExpectError("Audio.PlayOneShot volume finite", function() Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, 0 / 0) end, "Audio.PlayOneShot: volume must be a finite number >= 0")
	ExpectError("PlayAudio needs an AudioSource", function() Scene.FindEntityByName("HUD"):PlayAudio() end, "PlayAudio needs the AudioSource component on 'HUD'")
	ExpectError("StopAudio needs an AudioSource", function() Scene.FindEntityByName("HUD"):StopAudio() end, "StopAudio needs the AudioSource component")
	ExpectError("AudioSource volume range", function() music:SetComponent("AudioSource", { Volume = -1 }) end, "Volume must be a finite number >= 0 (got -1)")
	ExpectError("AudioSource pitch range", function() music:SetComponent("AudioSource", { Pitch = 0 }) end, "Pitch must be a finite number > 0")
	ExpectError("AudioSource bus name", function() music:SetComponent("AudioSource", { Bus = "Voice" }) end, "invalid value 'Voice'")
	Check("Rejected AudioSource patches change nothing", Near(music:GetComponent("AudioSource").Volume, 0.2) and music:GetComponent("AudioSource").Pitch == 1 and music:GetComponent("AudioSource").Bus == "Music")
	-- Audio effects: live fields, the session reverb and the Doppler pitch.
	local speakerSource = speaker:GetComponent("AudioSource")
	Check("AudioSource effect fields", speakerSource.Doppler == 1 and speakerSource.LowPass == 2000 and Near(speakerSource.ReverbSend, 0.3))
	Check("Entity:GetAudioDopplerPitch (resting source)", speaker:GetAudioDopplerPitch() == 1 and Scene.FindEntityByName("HUD"):GetAudioDopplerPitch() == 1)
	speaker:SetComponent("AudioSource", { LowPass = 0, ReverbSend = 0.5 })
	Check("AudioSource effect fields change while playing", speaker:IsAudioPlaying() and speaker:GetComponent("AudioSource").LowPass == 0)
	local reverb = Audio.GetReverb()
	Check("Audio.GetReverb defaults", Near(reverb.RoomSize, 0.5) and Near(reverb.Damping, 0.25) and reverb.Width == 1)
	Audio.SetReverb({ RoomSize = 0.9 })
	reverb = Audio.GetReverb()
	Check("Audio.SetReverb patches", Near(reverb.RoomSize, 0.9) and Near(reverb.Damping, 0.25) and reverb.Width == 1)
	Audio.SetReverb({ RoomSize = 0.5, Damping = 0.25, Width = 1 })
	ExpectError("Audio.SetReverb range", function() Audio.SetReverb({ RoomSize = 2 }) end, "Audio.SetReverb: RoomSize must be a number from 0 to 1 (got 2)")
	ExpectError("Audio.SetReverb unknown setting", function() Audio.SetReverb({ Wet = 1 }) end, "Audio.SetReverb: unknown setting 'Wet' (valid: RoomSize, Damping, Width)")
	ExpectError("Audio.SetReverb number", function() Audio.SetReverb({ Damping = "soft" }) end, "Audio.SetReverb: Damping must be a number")
	ExpectError("Audio.SetReverb is all or nothing", function() Audio.SetReverb({ RoomSize = 0.9, Damping = 5 }) end, "Audio.SetReverb: Damping must be a number from 0 to 1 (got 5)")
	ExpectError("Audio.SetReverb named keys", function() Audio.SetReverb({ 0.5 }) end, "Audio.SetReverb: settings must use named keys (RoomSize, Damping, Width), not a number key")
	ExpectError("Audio.SetReverb table", function() Audio.SetReverb(0.5) end, "expected table, received number")
	ExpectError("Audio.SetReverb argument", function() Audio.SetReverb() end, "expected table, received no value")
	Check("Rejected reverb settings change nothing", Audio.GetReverb().RoomSize == 0.5 and Near(Audio.GetReverb().Damping, 0.25))
	ExpectError("AudioSource Doppler range", function() speaker:SetComponent("AudioSource", { Doppler = 3 }) end, "Doppler must be a number from 0 to 2 (got 3)")
	ExpectError("AudioSource LowPass range", function() speaker:SetComponent("AudioSource", { LowPass = 5 }) end, "LowPass must be 0 (off) or a cutoff from 10 to 20000 Hz (got 5)")
	Check("Entity:GetAudioOcclusion (off)", speaker:GetAudioOcclusion() == 0 and Scene.FindEntityByName("HUD"):GetAudioOcclusion() == 0)
	speaker:SetComponent("AudioSource", { Priority = 3, Occlusion = 0.5 })
	Check("AudioSource Priority and Occlusion", speaker:GetComponent("AudioSource").Priority == 3 and Near(speaker:GetComponent("AudioSource").Occlusion, 0.5))
	ExpectError("AudioSource Occlusion range", function() speaker:SetComponent("AudioSource", { Occlusion = 2 }) end, "Occlusion must be a number from 0 to 1 (got 2)")
	Check("One-shot Priority and Occlusion", Audio.PlayOneShot("Assets/Audio/Beep.wav", Vec3(0, 1, 0), 0.1, "SFX", { Priority = 2, Occlusion = 1 }))
	Check("One-shot Occlusion range refused", not Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, 1, "SFX", { Occlusion = 1.5 }))
	ExpectError("One-shot Priority integer", function() Audio.PlayOneShot("Assets/Audio/Beep.wav", nil, 1, "SFX", { Priority = 1.5 }) end, "Priority must be an integer between 0 and 4294967295 (got 1.5)")
	local stats = Audio.GetStats()
	Check("Audio.GetStats", stats.Playing >= 2 and stats.Silenced == 0 and stats.Dropped == 0 and stats.MaxVoices == 64 and stats.LimiterReduction >= 0)
	ExpectError("AudioSource ReverbSend range", function() speaker:SetComponent("AudioSource", { ReverbSend = -0.1 }) end, "ReverbSend must be a number from 0 to 1")

	-- Particles. Sparks and Smoke play from the start; Confetti only emits what scripts ask for.
	local sparks = Scene.FindEntityByName("Sparks")
	Check("ParticleEmitter PlayOnStart", sparks:IsEmittingParticles() and sparks:GetParticleCount() == 0)
	local confetti = Scene.FindEntityByName("Confetti")
	Check("ParticleEmitter without PlayOnStart", not confetti:IsEmittingParticles())
	Check("EmitParticles", confetti:EmitParticles(30) == 30 and confetti:GetParticleCount() == 30)
	confetti:PlayParticles()
	Check("PlayParticles", confetti:IsEmittingParticles())
	confetti:StopParticles()
	Check("StopParticles keeps live particles", not confetti:IsEmittingParticles() and confetti:GetParticleCount() == 30)
	local smoke = Scene.FindEntityByName("Smoke")
	smoke:EmitParticles(5)
	smoke:StopParticles(true)
	Check("StopParticles(true) clears", smoke:GetParticleCount() == 0 and not smoke:IsEmittingParticles())
	smoke:PlayParticles()
	Check("ParticleEmitter fields", sparks:GetComponent("ParticleEmitter").Shape == "Cone" and sparks:GetComponent("ParticleEmitter").Blend == "Additive")
	local crate = Scene.FindEntityByName("Crate")
	ExpectError("EmitParticles without a ParticleEmitter", function() crate:EmitParticles(1) end, "needs the ParticleEmitter component")
	ExpectError("PlayParticles without a ParticleEmitter", function() crate:PlayParticles() end, "needs the ParticleEmitter component")
	ExpectError("StopParticles without a ParticleEmitter", function() crate:StopParticles() end, "needs the ParticleEmitter component")
	Check("Particle queries without a ParticleEmitter", not crate:IsEmittingParticles() and crate:GetParticleCount() == 0)
	ExpectError("EmitParticles with a negative count", function() confetti:EmitParticles(-1) end, "between 0 and")
	ExpectError("StopParticles with a non-boolean clear", function() confetti:StopParticles(1) end, "clear must be")
	ExpectError("math.randomseed with a fraction", function() math.randomseed(1.5) end, "no integer representation")
	ExpectError("ParticleEmitter validation", function() confetti:SetComponent("ParticleEmitter", { LifetimeMin = 0 }) end, "LifetimeMin must be between")

	-- Input names are validated.
	ExpectError("Unknown key name", function() Input.IsKeyDown("Hyperspace") end, "unknown key")
	ExpectError("Unknown mouse button", function() Input.IsMouseButtonDown("Thumb") end, "unknown mouse button")

	-- Input actions come from the project's Input.binput; rebinding lasts for the session.
	local actions = Input.GetActions()
	Check("Input.GetActions", #actions == 3 and actions[1].Name == "Jump" and actions[3].Type == "Axis" and actions[3].Bindings[2].Scale == -1)
	Check("Input.GetBindings", Input.GetBindings("Fire")[1].MouseButton == "Left" and Input.GetBindings("MoveX")[3].DeadZone == 0.25)
	-- The batch holds Space and the left mouse button before play starts.
	Check("Input.GetAction", Input.GetAction("MoveX") == 0 and Input.GetAction("Jump") == 1)
	Check("Input.IsActionDown", Input.IsActionDown("Jump") and Input.IsActionDown("Fire") and not Input.IsActionDown("MoveX") and not Input.IsActionReleased("Fire"))
	Input.SetBindings("Jump", { { Key = "J" } })
	Check("Input.SetBindings", #Input.GetBindings("Jump") == 1 and Input.GetBindings("Jump")[1].Key == "J")
	Input.ResetBindings("Jump")
	Check("Input.ResetBindings", Input.GetBindings("Jump")[1].Key == "Space" and Input.GetBindings("Jump")[2].GamepadButton == "A")
	Input.SetBindings("MoveX", {})
	Input.ResetBindings()
	Check("Input.ResetBindings all", #Input.GetBindings("MoveX") == 3)
	ExpectError("Unknown input action", function() Input.GetAction("Dash") end, "unknown input action 'Dash' (defined: Jump, Fire, MoveX)")
	ExpectError("Invalid input binding", function() Input.SetBindings("Jump", { { Key = "Space", Gamepad = 0 } }) end, "Gamepad applies to GamepadButton and GamepadAxis bindings only")
	Check("Input.GetViewSize", Input.GetViewSize() == Vec2(1920, 1080))
	-- The cursor mode is only stored headless; put it back so a windowed GPU run never keeps the cursor.
	Input.SetCursorMode("Locked")
	Check("Input.SetCursorMode", Input.GetCursorMode() == "Locked")
	Input.SetCursorMode("Normal")
	Check("Input.GetCursorMode", Input.GetCursorMode() == "Normal")
	ExpectError("Unknown cursor mode", function() Input.SetCursorMode("Grabbed") end, "unknown cursor mode")

	-- Sandbox: no file access from scripts.
	Check("Sandbox: dofile removed", dofile == nil and loadfile == nil and io == nil and os == nil)
	Check("Sandbox: no native code or bytecode", package.loadlib == nil and #package.searchers == 2 and load(string.dump(function() end)) == nil)
	Check("load runs source", load("return 1 + 2")() == 3)
	local util = require("Assets.Scripts.Lib.FeatureUtil")
	Check("require project module", util.Triple(3) == 9)
	-- package.path is UTF-8: a module name outside every single-byte Windows code page loads on every platform.
	Check("require module named in CJK characters", require("Assets.Scripts.Lib.道具").Name == "道具")
end

-- Timers, coroutines, events and scene information. Scene switching and Storage are exercised by the
-- SceneSwitchA/B scenes (SceneSwitchManager.lua), which the batch plays after this scene.
local function TestGameplay(self)
	local g = { Fired = {}, Every = 0, Trace = {} }
	self.Gameplay = g
	self.AfterTimer = Timer.After(0.25, function(handle)
		table.insert(g.Fired, "after@" .. Time.GetFrame())
		g.AfterHandle = handle
	end)
	self.EveryTimer = Timer.Every(0.1, function() g.Every = g.Every + 1 end, 3)
	local cancelled = Timer.After(0.05, function() table.insert(g.Fired, "cancelled") end)
	Check("TaskHandle:Cancel", cancelled:Cancel() and not cancelled:IsActive() and not cancelled:Cancel())
	Check("TaskHandle:IsActive", self.AfterTimer:IsActive() and self.EveryTimer:IsActive())
	ExpectError("Timer.After rejects negative delays", function() Timer.After(-1, function() end) end, "finite number >= 0")
	ExpectError("Timer.Every needs a positive interval", function() Timer.Every(0, function() end) end, "> 0")
	ExpectError("Timer.After needs a function", function() Timer.After(1, "nope") end, "expected a function")

	-- Coroutines run right away, up to their first wait.
	self.Routine = self:StartCoroutine(function(label)
		table.insert(g.Trace, label .. "@" .. Time.GetFrame())
		WaitFrames(2)
		table.insert(g.Trace, "frames@" .. Time.GetFrame())
		Wait(0.2)
		table.insert(g.Trace, "seconds@" .. Time.GetFrame())
		coroutine.yield()
		table.insert(g.Trace, "yield@" .. Time.GetFrame())
	end, "start")
	Check("StartCoroutine runs to the first wait", #g.Trace == 1 and self.Routine:IsActive())
	local looping = self:StartCoroutine(function() while true do Wait(1) end end)
	Check("StopCoroutine", self:StopCoroutine(looping) and not looping:IsActive())
	Check("StopCoroutine of a finished coroutine", self:StopCoroutine(self:StartCoroutine(function() end)) == false)
	ExpectError("StopCoroutine only stops coroutines", function() self:StopCoroutine(self.AfterTimer) end, "is a timer")
	ExpectError("Wait outside a coroutine", function() Wait(1) end, "can only be called in a coroutine")
	ExpectError("WaitFrames needs a whole number", function() WaitFrames(0) end, "integer >= 1")

	-- Events are synchronous; Once handlers end after their first call.
	local heard = {}
	local handle = Events.On("FeatureTest.Ping", function(a, b) table.insert(heard, a .. b) end)
	local once = Events.Once("FeatureTest.Ping", function() table.insert(heard, "once") end)
	Check("Events.Emit", Events.Emit("FeatureTest.Ping", "x", 1) == 2 and Events.Emit("FeatureTest.Ping", "y", 2) == 1 and table.concat(heard, ",") == "x1,once,y2")
	Check("EventHandle", not once:IsActive() and handle:Cancel() and not handle:IsActive() and Events.Emit("FeatureTest.Ping", "z", 3) == 0)
	Events.On("FeatureTest.Later", function(value) g.Later = value end)
	Timer.After(0.1, function() Events.Emit("FeatureTest.Later", 42) end)
	ExpectError("Events.On needs a name", function() Events.On("", function() end) end, "non-empty string")

	Check("Scene.GetName", Scene.GetName() == "FeatureTest")
	Check("Scene.GetPath", Scene.GetPath() == "Assets/Scenes/FeatureTest.bscene")
	ExpectError("Scene.Load missing file", function() Scene.Load("Assets/Scenes/Missing.bscene") end, "cannot read")
	ExpectError("Scene.Load outside the project", function() Scene.Load("../Other.bscene") end, "inside the project")
	ExpectError("DontDestroyOnLoad needs a root", function() Scene.DontDestroyOnLoad(Scene.FindEntityByName("TexturedCube")) end, "not a root entity")
end

-- Widgets: the scene's menu (PlayButton, VolumeSlider, MusicCheckbox call this driver), immediate-mode widgets,
-- focus and gamepads. The batch clicks and navigates them after the run; FeatureTest.CheckWidgets() checks what
-- happened.
local function TestWidgets(self)
	self.WidgetLog = {}
	local function RectIs(rect, x, y, w, h)
		return rect ~= nil and Near(rect.x, x) and Near(rect.y, y) and Near(rect.z, w) and Near(rect.w, h)
	end
	local play = Scene.FindEntityByName("PlayButton")
	local volume = Scene.FindEntityByName("VolumeSlider")
	local music = Scene.FindEntityByName("MusicCheckbox")
	-- The panel sits at the HUD's left middle: (24, 410), 360 x 260.
	Check("Widget rects", RectIs(UI.GetRect(play), 44, 430, 320, 64) and RectIs(UI.GetRect(volume), 44, 514, 320, 32) and RectIs(UI.GetRect(music), 44, 566, 320, 40))
	local button = play:GetComponent("UIButton")
	Check("UIButton fields", button.Interactable and button.OnClick == "OnPlayClicked" and button.Target == self.Entity.ID and button.NormalTint[1] < 1)
	local slider = volume:GetComponent("UISlider")
	Check("UISlider fields", Near(slider.Value, 0.5) and slider.Min == 0 and slider.Max == 1 and Near(slider.Step, 0.1) and slider.HandleWidth == 20 and slider.OnValueChanged == "OnSettingChanged")
	local checkbox = music:GetComponent("UICheckbox")
	Check("UICheckbox fields", checkbox.Checked == false and checkbox.OnValueChanged == "OnSettingChanged" and #checkbox.CheckColor == 4)
	ExpectError("UISlider empty range", function() volume:SetComponent("UISlider", { Min = 1 }) end, "Max must be greater than Min")
	ExpectError("UISlider value out of range", function() volume:SetComponent("UISlider", { Value = 2 }) end, "Value must be between 0 and 1")
	ExpectError("UIButton callback name", function() play:SetComponent("UIButton", { OnClick = "Start Game" }) end, "OnClick must be the name of a script method")
	Check("Rejected widget patches change nothing", Near(volume:GetComponent("UISlider").Value, 0.5) and play:GetComponent("UIButton").OnClick == "OnPlayClicked")

	-- Immediate-mode widgets: nothing happened to them yet.
	Check("UI.Button", UI.Button("Probe button", 20, 20, 100, 40) == false)
	Check("UI.Checkbox", UI.Checkbox("Probe checkbox", true, 20, 80, 200, 40, { CheckColor = Vec4(1, 0, 0, 1) }) == true)
	Check("UI.Slider vertical", UI.Slider("Vertical probe", 0.5, 0, 1, 300, 140, 30, 200, { Vertical = true }) == 0.5)
	Check("UI.Slider", UI.Slider("", 0.25, 0, 1, 20, 140, 200, 30, { Id = "Probe slider", Step = 0.25, HandleWidth = 10 }) == 0.25)
	ExpectError("UI.Button duplicate id", function() UI.Button("Probe button", 0, 0, 10, 10) end, "already uses the id 'Probe button'")
	ExpectError("UI.Slider empty range", function() UI.Slider("x", 0, 1, 1, 0, 0, 10, 10) end, "max must be greater than min")
	ExpectError("UI.Checkbox unknown option", function() UI.Checkbox("y", false, 0, 0, 10, 10, { Step = 1 }) end, "unknown option 'Step'")
	Check("UI.GetFocus", UI.GetFocus() == nil)
	UI.SetFocus(play)
	Check("UI.SetFocus entity", UI.GetFocus() == play)
	UI.SetFocus("Probe button")
	Check("UI.SetFocus id", UI.GetFocus() == "Probe button")
	UI.SetFocus(nil)
	ExpectError("UI.SetFocus non-widget", function() UI.SetFocus(Scene.FindEntityByName("HUD")) end, "has no UIButton, UISlider, UICheckbox, UITextInput or UIDropdown")
	Check("UI.IsPointerOverWidget", UI.IsPointerOverWidget() == false)
	UI.SetNavigationEnabled(false)
	Check("UI.SetNavigationEnabled", UI.IsNavigationEnabled() == false)
	UI.SetNavigationEnabled(true)
	Check("UI.IsNavigationEnabled", UI.IsNavigationEnabled() == true)

	-- Gamepads: only types here. The batch runs headless (no device polling) and injects one later; the GPU tests run
	-- this scene in the runtime, where a developer's own gamepad may be connected.
	Check("Input.GetGamepads", type(Input.GetGamepads()) == "table")
	Check("Input.IsGamepadConnected", type(Input.IsGamepadConnected(0)) == "boolean")
	Check("Input.GetGamepadAxis", type(Input.GetGamepadAxis(0, "LeftX")) == "number")
	Check("Input.IsGamepadButtonDown", type(Input.IsGamepadButtonDown(0, "A")) == "boolean" and type(Input.IsGamepadButtonPressed(0, "Start")) == "boolean" and type(Input.IsGamepadButtonReleased(0, "B")) == "boolean")
	Check("Input.GetGamepadName", Input.GetGamepadName(15) == nil or type(Input.GetGamepadName(15)) == "string")
	ExpectError("Gamepad index range", function() Input.IsGamepadConnected(16) end, "integer from 0 to 15")
	ExpectError("Gamepad button name", function() Input.IsGamepadButtonDown(0, "Turbo") end, "unknown gamepad button")
	ExpectError("Gamepad axis name", function() Input.GetGamepadAxis(0, "Wheel") end, "unknown gamepad axis")
end

-- The batch enables these probes only after the original widget checks have finished.
function Driver:OnUIFieldChanged(widget, value)
	self.UIFieldEvent = widget.Name .. "=" .. value
end

function Driver:OnUIChoiceChanged(widget, value)
	self.UIChoiceEvent = widget.Name .. "=" .. value
end

function FeatureTest.BeginUIFollowups()
	local driver = Scene.FindEntityByName("FeatureTestDriver")
	local field = Scene.FindEntityByName("TextInputProbe")
	field:SetComponent("UIRect", { Visible = true, AnchorMin = Vec2(0), AnchorMax = Vec2(0), Pivot = Vec2(0), Position = Vec2(800, 300) })
	field:SetComponent("UITextInput", { Target = driver.ID, OnValueChanged = "OnUIFieldChanged" })
	local dropdown = Scene.FindEntityByName("DropdownProbe")
	dropdown:SetComponent("UIDropdown", { Target = driver.ID, OnValueChanged = "OnUIChoiceChanged" })
	dropdown:SetComponent("UIRect", { Visible = true, AnchorMin = Vec2(0), AnchorMax = Vec2(0), Pivot = Vec2(0), Position = Vec2(800, 400) })
	field:AddComponent("UINavigation", { Down = dropdown.ID })
	UI.SetFocus(field)
	local scroll = Scene.FindEntityByName("UIFollowups")
	scroll:SetComponent("UIRect", { Visible = true, AnchorMin = Vec2(0), AnchorMax = Vec2(0), Pivot = Vec2(0), Position = Vec2(800, 500), Size = Vec2(200, 100), Rotation = 0, Scale = Vec2(1) })
end

function FeatureTest.CheckUIFollowups()
	local driver = Scene.FindEntityByName("FeatureTestDriver"):GetScript()
	Check("UITextInput string callback", driver.UIFieldEvent == "TextInputProbe=Helloé")
	Check("UIDropdown numeric callback", driver.UIChoiceEvent == "DropdownProbe=0.0" or driver.UIChoiceEvent == "DropdownProbe=0")
	Check("UITextInput Unicode editing", Scene.FindEntityByName("TextInputProbe"):GetComponent("UITextInput").Text == "Helloé")
	Check("UIScrollView wheel input", Scene.FindEntityByName("UIFollowups"):GetComponent("UIScrollView").Offset[2] == 32)
	Check("UINavigation explicit target", UI.GetFocus() == Scene.FindEntityByName("DropdownProbe"))
	Check("UIDropdown navigation selection", Scene.FindEntityByName("DropdownProbe"):GetComponent("UIDropdown").Selected == 0)
	Scene.FindEntityByName("DropdownProbe"):SetComponent("UIRect", { Visible = false })
	Scene.FindEntityByName("TextInputProbe"):SetComponent("UIRect", { Visible = false })
	UI.SetFocus(Scene.FindEntityByName("ScrolledButtonProbe"))
end

function FeatureTest.CheckUIScrollKeyboard()
	local scroll = Scene.FindEntityByName("UIFollowups")
	local button = Scene.FindEntityByName("ScrolledButtonProbe")
	Check("UIScrollView keyboard reveal", UI.GetFocus() == button and Near(scroll:GetComponent("UIScrollView").Offset[2], 390))
	Check("UIScrollView visible focused rect", Near(UI.GetRect(button).y, 560))
	scroll:SetComponent("UIRect", { Visible = false })
	UI.SetFocus(nil)
end

-- Called by the batch after it clicked PLAY (a click does not focus), pressed Down twice (the first shows the focus
-- on PLAY, the second moves it to the slider), pushed the slider right and the stick down to the checkbox with an
-- injected gamepad, toggled it with A, clicked the immediate-mode button and disconnected the gamepad.
function FeatureTest.CheckWidgets()
	local driver = Scene.FindEntityByName("FeatureTestDriver"):GetScript()
	Check("Widget callbacks", table.concat(driver.WidgetLog, ",") == "PlayButton,VolumeSlider=0.6,MusicCheckbox=true")
	Check("Widget values", Near(Scene.FindEntityByName("VolumeSlider"):GetComponent("UISlider").Value, 0.6) and Scene.FindEntityByName("MusicCheckbox"):GetComponent("UICheckbox").Checked)
	Check("Volume slider drives the Music bus", Near(Audio.GetBusVolume("Music"), 0.6))
	Check("A click drops the focus", UI.GetFocus() == nil)
	Check("Immediate-mode button clicked", FeatureTest.ImmediateClicks == 1)
	Check("Gamepad connected callback", FeatureTestEvents.GamepadConnected == 0 and FeatureTestEvents.GamepadName == "Injected Gamepad" and FeatureTestEvents.GamepadCount == 1)
	Check("Gamepad disconnected callback", FeatureTestEvents.GamepadDisconnected == 0 and not Input.IsGamepadConnected(0))
	return FeatureTest.Report()
end

-- ---------------------------------------------------------------------------------------------
-- Lifecycle
-- ---------------------------------------------------------------------------------------------

local function TestGraphics()
	local original = Graphics.GetSettings()
	Check("Graphics.GetSettings", type(original.VSync) == "boolean" and original.RenderScale > 0)
	Graphics.SetSettings({ VSync = false, RenderScale = 0.5, ShadowQuality = "Low", SSAOQuality = "Off" })
	local changed = Graphics.GetSettings()
	Check("Graphics.SetSettings", not changed.VSync and changed.RenderScale == 0.5 and changed.ShadowQuality == "Low" and changed.SSAOQuality == "Off")
	Graphics.SetSettings({ GpuMemoryBudget = 512 })
	Check("Graphics GpuMemoryBudget", original.GpuMemoryBudget == 0 and Graphics.GetSettings().GpuMemoryBudget == 512)
	Graphics.SetSettings({ OcclusionCulling = false })
	Check("Graphics OcclusionCulling", original.OcclusionCulling == true and Graphics.GetSettings().OcclusionCulling == false)
	ExpectError("Graphics invalid memory budget", function() Graphics.SetSettings({ GpuMemoryBudget = -1 }) end, "GpuMemoryBudget")
	ExpectError("Graphics invalid quality", function() Graphics.SetSettings({ShadowQuality="Ultra"}) end, "ShadowQuality")
	Graphics.SetSettings(original)
	local entity = Scene.FindEntityByName("PostProcessing")
	local before = entity:GetComponent("PostProcess")
	entity:SetComponent("PostProcess", { BloomEnabled=true, FXAAEnabled=true, TAAEnabled=true, AutoExposure=true, MinExposure=0.25, MaxExposure=4 })
	local post = entity:GetComponent("PostProcess")
	Check("PostProcess settings", post.BloomEnabled and post.FXAAEnabled and post.TAAEnabled and post.AutoExposure and post.MinExposure==0.25 and post.MaxExposure==4)
	ExpectError("PostProcess invalid exposure", function() entity:SetComponent("PostProcess", {MinExposure=8,MaxExposure=1}) end, "MinExposure")
	entity:SetComponent("PostProcess", before)
end

function Driver:OnCreate()
	local probe = Scene.FindEntityByName("PropertyProbe")
	Check("Property timeline registry", #probe:GetComponent("PropertyAnimation").Tracks == 2 and probe:GetComponent("PropertyAnimation").Tracks[2].Keys[2].Text == "PropertyProbeLate")
	Check("Property Play", probe:ControlPropertyAnimation("Play"))
	Check("Property Seek", probe:ControlPropertyAnimation("Seek", 0.5) and Near(probe:GetComponent("Transform").Translation[1], 4))
	Check("Property stepped string track", probe.Name == "PropertyProbe" and probe:ControlPropertyAnimation("Seek", 0.75) and probe.Name == "PropertyProbeLate" and probe:ControlPropertyAnimation("Seek", 0.5))
	local flipbook = Scene.FindEntityByName("PropertyFlipbook")
	local lamp = Scene.FindEntityByName("PropertyLamp")
	Check("Property track target", flipbook:GetComponent("PropertyAnimation").Tracks[1].Target == lamp.ID and flipbook:ControlPropertyAnimation("Seek", 0.5) and Near(lamp:GetComponent("PointLight").Intensity, 1))
	Check("Property asset track", flipbook:GetComponent("Material").AlbedoMap == "Assets/Textures/FlatNormal.png" and flipbook:GetComponent("PropertyAnimation").Tracks[2].Keys[2].Asset == "Assets/Textures/FlatNormal.png")
	Check("Property physics track", Near(flipbook:GetComponent("RigidBody").Friction, 0.375))
	Check("Property tracks rewind", flipbook:ControlPropertyAnimation("Stop") and Near(lamp:GetComponent("PointLight").Intensity, 0) and flipbook:GetComponent("Material").AlbedoMap == "Assets/Textures/Checker.png")
	ExpectError("Property rebuild field refused", function() flipbook:SetComponent("PropertyAnimation", { Tracks = { { Component = "RigidBody", Field = "Type" } } }) end, "rebuilds the physics object")
	local locked = Quat.FromEuler(Vec3(Math.Radians(30), Math.Radians(90), Math.Radians(10))):ToEuler()
	Check("Euler at gimbal lock", Near(locked.x, Math.Radians(20), 1e-3) and Near(locked.y, Math.Radians(90), 1e-5) and locked.z == 0)
	-- Just off the lock pitch and roll are each noise; what matters is that together they are still this rotation.
	local nearLock = Quat.FromEuler(Vec3(Math.Radians(30), Math.Radians(89.9999), Math.Radians(10)))
	local again = Quat.FromEuler(nearLock:ToEuler())
	Check("Euler near gimbal lock", math.abs(nearLock.w * again.w + nearLock.x * again.x + nearLock.y * again.y + nearLock.z * again.z) > 0.999999)
	local layered = Scene.FindEntityByName("IKRig")
	Check("Property nested track", layered:ControlPropertyAnimation("Seek", 1) and Near(layered:GetComponent("Animator").Layers[3].Weight, 0.25))
	local seeked = layered:GetComponent("Animator")
	Check("Property integer, boolean and enum tracks", seeked.LODInterval == 3 and seeked.CastShadows == false and seeked.Layers[2].Blend == "Override")
	Check("Property nested track rewind", layered:ControlPropertyAnimation("Stop") and Near(layered:GetComponent("Animator").Layers[3].Weight, 0.5))
	local rewound = layered:GetComponent("Animator")
	Check("Property discrete tracks rewind", rewound.LODInterval == 1 and rewound.CastShadows == true and rewound.Layers[2].Blend == "Additive")
	Check("Property Pause", probe:ControlPropertyAnimation("Pause"))
	Check("Property Resume", probe:ControlPropertyAnimation("Resume"))
	Check("Property Stop", probe:ControlPropertyAnimation("Stop") and Near(probe:GetComponent("Transform").Translation[1], 0) and probe.Name == "PropertyProbe")
	local status = probe:GetPropertyAnimationStatus()
	Check("Property status query", not status.playing and not status.failed and status.time == 0 and status.error == "")
	ExpectError("Property bad action", function() probe:ControlPropertyAnimation("Bad") end, "action must be")
	ExpectError("Property bad seek", function() probe:ControlPropertyAnimation("Seek", 2) end, "time must be")
	self.Frame = 0
	self.Late = 0
	TestGraphics()
	TestMath()
	TestEntities(self)
	TestSystems(self)
	TestGameplay(self)
	TestWidgets(self)
	FeatureTest.Phase = "running"
end

function Driver:OnUpdate(dt)
	self.Frame = self.Frame + 1
	local frame = self.Frame
	Check("Time.GetDelta", Near(Time.GetDelta(), dt))
	Check("Time.GetUnscaledDelta", Near(Time.GetUnscaledDelta(), dt))

	-- Immediate-mode UI every frame (the GPU goldens show it): an anchored nine-slice panel with TTF text.
	UI.Image("Assets/Textures/UIPanel.png", 24, -112, 300, 96, { Anchor = "BottomLeft", Pivot = Vec2(0, 1), Slice = Vec4(10, 10, 10, 10), SliceScale = 2 })
	UI.Text("LIVES 3", 174, -160, { Anchor = "BottomLeft", Pivot = Vec2(0.5, 0.5), Size = 44, Font = "Assets/Fonts/Karla-Regular.ttf", Color = Vec4(0.6, 0.9, 1, 1) })

	-- The batch turns these on after the run (the GPU goldens do not show them).
	if FeatureTest.ShowImmediateWidgets then
		if UI.Button("Immediate button", 20, 700, 240, 60) then
			FeatureTest.ImmediateClicks = (FeatureTest.ImmediateClicks or 0) + 1
		end
	end

	if frame == 1 then
		-- The batch holds Space and the left mouse button from the first frame.
		Check("Input.IsKeyPressed", Input.IsKeyPressed("Space"))
		Check("Input.IsKeyDown", Input.IsKeyDown("Space") and not Input.IsKeyDown("A"))
		Check("Input.IsMouseButtonPressed", Input.IsMouseButtonPressed("Left") and Input.IsMouseButtonDown("Left"))
		Check("Input.GetMousePosition", Input.GetMousePosition() == Vec2(320, 240))
		Check("Input.GetMouseScroll", Input.GetMouseScroll() == Vec2(0, 0))
		Check("No release on the press frame", not Input.IsKeyReleased("Space") and not Input.IsMouseButtonReleased("Left"))
		Check("Input.IsActionPressed", Input.IsActionPressed("Jump") and Input.GetAction("Jump") == 1 and Input.IsActionDown("Fire"))

		-- Character controller: the hero walks towards a step, jumps on frame 25 and walks again from frame 100.
		local hero = Scene.FindEntityByName("Hero")
		local controller = hero:GetComponent("CharacterController")
		Check("CharacterController fields", controller.SlopeLimit == 40 and Near(controller.StepHeight, 0.35, 1e-6) and Near(controller.JumpGrace, 0.1, 1e-6) and controller.Layer == "Default")
		ExpectError("Move without a CharacterController", function() Scene.FindEntityByName("Crate"):Move(Vec3(1, 0, 0)) end, "needs the CharacterController component")
		Check("IsGrounded without a character", not Scene.FindEntityByName("Crate"):IsGrounded() and Scene.FindEntityByName("Crate"):GetGroundNormal() == nil)
		ExpectError("Move with a non-finite velocity", function() hero:Move(Vec3(0 / 0, 0, 0)) end, "must be finite")
		hero:Move(Vec3(2, 0, 0))
		-- Two more characters (no meshes, so the renders are unchanged): from frame 2, once physics has built
		-- them, one walks into the other and pushes it.
		for i, name in ipairs({ "Walker", "Standee" }) do
			local character = Scene.CreateEntity(name)
			character.Translation = Vec3(-16.5 + 1.5 * i, 1, -18)
			character:AddComponent("CapsuleCollider", {})
			character:AddComponent("CharacterController", {})
		end
		-- 200 m/s covers 3.3 m per step; only the continuous sweep stops it at the 5 cm wall.
		Scene.FindEntityByName("Bullet"):SetLinearVelocity(Vec3(200, 0, 0))
		Check("Destroyed entity is gone", not self.Doomed:IsValid())
		ExpectError("Stale entity access", function() return self.Doomed.Name end, "no longer exists")

		-- An emitter added during play: one burst, then its particles expire (checked on frame 30).
		local puff = Scene.CreateEntity("Puff")
		puff:AddComponent("ParticleEmitter", { BurstCount = 10, Rate = 0, Looping = false, Duration = 0.1, LifetimeMin = 0.2, LifetimeMax = 0.2 })
		self.Puff = puff
		Check("Emitter added during play plays", puff:IsEmittingParticles() and puff:GetParticleCount() == 0)
		-- PlayOnStart = false holds for emitters added during play too (they wait for PlayParticles).
		local trigger = Scene.CreateEntity("Trigger")
		trigger:AddComponent("ParticleEmitter", { PlayOnStart = false, BurstCount = 10 })
		Check("Emitter added during play without PlayOnStart waits", not trigger:IsEmittingParticles())
		trigger:Destroy()

		-- Spawning a prefab.
		local projectile = Scene.Instantiate("Assets/Prefabs/Projectile.bprefab", Vec3(-4, 3, 0))
		Check("Scene.Instantiate", projectile ~= nil and projectile.Name == "Projectile" and projectile:HasComponent("Prefab"))
		Check("Prefab children", projectile:FindChild("Trail") ~= nil)
		local prefab = projectile:GetComponent("Prefab")
		-- Play instances track their entities but keep no baseline: play copies never merge prefab edits.
		local trailID = projectile:FindChild("Trail").ID
		local tracksTrail = false
		for _, id in pairs(prefab.Members) do
			tracksTrail = tracksTrail or id == trailID
		end
		Check("Prefab instance metadata", tracksTrail and next(prefab.Baseline) == nil)
		-- IDs come back to Lua as signed integers; the component accepts them again.
		Expect("Prefab component round trip", function() projectile:SetComponent("Prefab", prefab) end)
		Check("Prefab script started immediately", FeatureTestEvents.ProjectilesCreated == 1)
		projectile:SetLinearVelocity(Vec3(0, -5, 0))
		Check("Prefab script properties", projectile:GetScript().Lifetime == 1.0)
		ExpectError("Instantiate missing prefab", function() Scene.Instantiate("Assets/Prefabs/Missing.bprefab") end, "Missing.bprefab")

		-- A prefab holding two instances of another, and one inheriting it: overrides on top of what they read.
		local pair = Scene.Instantiate("Assets/Prefabs/LampPair.bprefab", Vec3(0, 0, 0))
		local left, right = pair:FindChild("Left"), pair:FindChild("Right")
		Check("Nested prefab instances", left ~= nil and right ~= nil and left:GetComponent("Prefab").Prefab == "Assets/Prefabs/Lamp.bprefab")
		Check("Nested prefab overrides", left:GetComponent("PointLight").Intensity == 1 and right:GetComponent("PointLight").Intensity == 2 and right:GetComponent("PointLight").Radius == 3)
		pair:Destroy()
		local variant = Scene.Instantiate("Assets/Prefabs/LampVariant.bprefab", Vec3(0, 0, 0))
		Check("Prefab variant", variant.Name == "BrightLamp" and variant:GetComponent("PointLight").Intensity == 9 and variant:GetComponent("PointLight").Radius == 3 and variant:GetComponent("Prefab").Prefab == "Assets/Prefabs/LampVariant.bprefab")
		variant:Destroy()

		-- Physics API on the crate (gravity disabled in the scene).
		local crate = Scene.FindEntityByName("Crate")
		crate:SetLinearVelocity(Vec3(1, 0, 0))
		Check("Get/SetLinearVelocity", NearVec(crate:GetLinearVelocity(), Vec3(1, 0, 0), 1e-3))
		crate:SetAngularVelocity(Vec3(0, 1, 0))
		Check("Get/SetAngularVelocity", NearVec(crate:GetAngularVelocity(), Vec3(0, 1, 0), 1e-3))
		crate:AddImpulse(Vec3(0, 0, 2))
		Check("AddImpulse", Near(crate:GetLinearVelocity().z, 1.0, 1e-3)) -- mass 2
		crate:AddForce(Vec3(0, 0, 60))
		crate:AddTorque(Vec3(0, 6, 0))
		self.CrateStart = crate.Translation

		-- Runtime-created physics entity.
		local dynamic = Scene.CreateEntity("RuntimeBox")
		dynamic.Translation = Vec3(6, 4, 0)
		dynamic:AddComponent("RigidBody", { Type = "Dynamic" })
		-- Its collider's own material: grippier than the body's 0.5 and a little bouncy.
		dynamic:AddComponent("BoxCollider", { HalfExtents = { 0.25, 0.25, 0.25 }, OverrideMaterial = true, Friction = 0.8, Restitution = 0.25 })
		dynamic:AddComponent("Mesh", { Mesh = "builtin://Cube", LODDistance = 25 })
		Check("Mesh LOD distance roundtrip", dynamic:GetComponent("Mesh").LODDistance == 25)
		local runtimeCollider = dynamic:GetComponent("BoxCollider")
		Check("Collider material override", runtimeCollider.OverrideMaterial and Near(runtimeCollider.Friction, 0.8, 1e-6) and runtimeCollider.Restitution == 0.25)
		self.RuntimeBox = dynamic

		-- Joints: the gate door is hinged to its post; a motor set through SetComponent swings it open.
		local door = Scene.FindEntityByName("GateDoor")
		local post = Scene.FindEntityByName("GatePost")
		Check("Joint ConnectedEntity is the entity ID", door:GetComponent("Joint").ConnectedEntity == post.ID)
		Check("GetJointPosition", Near(door:GetJointPosition(), 0, 0.5))
		Check("GetJointPosition without a joint", Scene.FindEntityByName("Crate"):GetJointPosition() == nil)
		Check("HasJoint", door:HasJoint() and not Scene.FindEntityByName("Crate"):HasJoint())
		door:SetComponent("Joint", { MotorMode = "Velocity", MotorTarget = 90 })
		local holder = Scene.CreateEntity("JointHolder")
		holder:AddComponent("Joint", { ConnectedEntity = post })
		Check("Joint ConnectedEntity accepts an entity", holder:GetComponent("Joint").ConnectedEntity == post.ID)
		holder:Destroy()

		-- Joint entities: the rung hangs from two rope entities; a third is added at runtime.
		local rung = Scene.FindEntityByName("Rung")
		local ropeLeft = Scene.FindEntityByName("RungRopeLeft")
		Check("Joint BodyEntity is the entity ID", ropeLeft:GetComponent("Joint").BodyEntity == rung.ID)
		Check("HasJoint on a joint entity", ropeLeft:HasJoint() and Scene.FindEntityByName("RungRopeRight"):HasJoint() and not rung:HasJoint())
		local extraRope = Scene.CreateEntity("RungRopeMiddle")
		extraRope:AddComponent("Joint", { Type = "Distance", BodyEntity = rung, ConnectedAnchor = { -18, 4, 0 } })
		Check("Joint BodyEntity accepts an entity", extraRope:GetComponent("Joint").BodyEntity == rung.ID)
		self.ExtraRope = extraRope

		-- Soft limits, cone and six-DOF joints, each knocked sideways and tracked every frame.
		local slider = Scene.FindEntityByName("SoftSlider")
		Check("Joint LimitSpring fields", slider:GetComponent("Joint").LimitSpringFrequency == 2 and Near(slider:GetComponent("Joint").LimitSpringDamping, 0.1, 1e-6))
		slider:SetLinearVelocity(Vec3(4, 0, 0))
		local arm = Scene.FindEntityByName("RagdollArm")
		local armJoint = arm:GetComponent("Joint")
		Check("Joint six-DOF fields", armJoint.Type == "SixDOF" and armJoint.AngularLimitMax[2] == 45 and armJoint.SecondaryAxis[1] == 1)
		Scene.FindEntityByName("ConeLamp"):SetLinearVelocity(Vec3(0, 0, 4))
		arm:SetLinearVelocity(Vec3(0, 0, 4))
		self.SoftPeak = 0
		self.ConeTilt = 0
		self.ArmTilt = 0

		-- Powered ragdoll: a six-DOF limb driven to a target orientation, and a sled whose free axis gets a
		-- velocity motor through SetComponent.
		local limb = Scene.FindEntityByName("PoweredLimb")
		local limbJoint = limb:GetComponent("Joint")
		Check("Joint six-DOF motor fields", limbJoint.AngularMotorMode[3] == "Position" and limbJoint.AngularMotorTarget[3] == 40 and limbJoint.MotorSpringFrequency == 4)
		Check("GetJointRotation", NearVec(limb:GetJointRotation(), Vec3(0, 0, 0), 0.5))
		-- Its own torque cap, still ample to reach the target (checked later).
		limb:SetComponent("Joint", { MotorMaxTorque = 500 })
		Check("Joint MotorMaxTorque", limb:GetComponent("Joint").MotorMaxTorque == 500 and limb:GetComponent("Joint").MotorMaxForce == limbJoint.MotorMaxForce)
		Check("GetJointRotation without a cone or six-DOF joint", door:GetJointRotation() == nil and Scene.FindEntityByName("Crate"):GetJointRotation() == nil)
		local sled = Scene.FindEntityByName("PoweredSled")
		sled:SetComponent("Joint", { LinearMotorMode = { "Velocity", "Off", "Off" }, LinearMotorTarget = { 1, 0, 0 } })
		local sledJoint = sled:GetComponent("Joint")
		Check("Joint FreeLinearAxes and LinearMotorMode", sledJoint.FreeLinearAxes[1] == true and sledJoint.FreeLinearAxes[2] == false and sledJoint.LinearMotorMode[1] == "Velocity")

		-- Runtime-added script.
		local scripted = Scene.CreateEntity("RuntimeScripted")
		scripted:AddComponent("Script", { Script = "Assets/Scripts/Spinner.lua", Properties = { Label = "runtime" } })
		Check("AddComponent Script starts the script", scripted:GetScript() ~= nil and scripted:GetScript().Label == "runtime")
	end

	-- How far each knocked joint gets (degrees from hanging straight down for the cone and the arm).
	if self.SoftPeak then
		local function tilt(name)
			local up = Scene.FindEntityByName(name):GetUp()
			return math.deg(math.acos(math.max(-1, math.min(1, up.y))))
		end
		self.SoftPeak = math.max(self.SoftPeak, Scene.FindEntityByName("SoftSlider").Translation.x + 22)
		self.ConeTilt = math.max(self.ConeTilt, tilt("ConeLamp"))
		self.ArmTilt = math.max(self.ArmTilt, tilt("RagdollArm"))
	end

	if frame == 2 then
		Check("Burst of an emitter added during play", self.Puff:GetParticleCount() == 10)
		Scene.FindEntityByName("Walker"):Move(Vec3(2, 0, 0))
		-- The batch released Space and the mouse button and moved the mouse by (10, 10) before this frame.
		Check("Input.IsKeyReleased", Input.IsKeyReleased("Space") and not Input.IsKeyDown("Space"))
		Check("Input.IsMouseButtonReleased", Input.IsMouseButtonReleased("Left") and not Input.IsMouseButtonDown("Left"))
		Check("Input.GetMouseDelta", Input.GetMouseDelta() == Vec2(10, 10) and Input.GetMousePosition() == Vec2(330, 250))
		Check("Input.IsActionReleased", Input.IsActionReleased("Jump") and Input.IsActionReleased("Fire") and not Input.IsActionDown("Jump"))

		-- One physics step applied the force (60 N * 1/60 s / 2 kg = +0.5 m/s) and torque.
		local crate = Scene.FindEntityByName("Crate")
		Check("AddForce", Near(crate:GetLinearVelocity().z, 1.5, 0.02))
		Check("AddTorque", crate:GetAngularVelocity().y > 1.1)
	end

	if frame == 25 then
		local hero = Scene.FindEntityByName("Hero")
		Check("Character IsGrounded", hero:IsGrounded())
		Check("Character GetGroundNormal", hero:GetGroundNormal() ~= nil and NearVec(hero:GetGroundNormal(), Vec3(0, 1, 0), 1e-3))
		Check("Character Move walks", hero.Translation.x > 8.6 and Near(hero:GetLinearVelocity().x, 2, 0.05))
		hero:Move(Vec3(0, 5, 0))
		self.HeroJumpStart = hero.Translation.y
	end

	if frame == 34 then
		local hero = Scene.FindEntityByName("Hero")
		Check("Character Move up jumps", not hero:IsGrounded() and hero:GetGroundNormal() == nil and hero.Translation.y > self.HeroJumpStart + 0.2 and hero:GetLinearVelocity().y > 0)
		-- A held upward Move would jump again on landing.
		hero:Move(Vec3(0, 0, 0))
	end

	if frame == 100 then
		local hero = Scene.FindEntityByName("Hero")
		Check("Character lands", hero:IsGrounded() and Near(hero.Translation.y, self.HeroJumpStart, 0.02))
		hero:Move(Vec3(2, 0, 0))
	end

	if frame == 30 then
		local tip, tipRotation = Scene.FindEntityByName("AnimationRig"):GetBoneTransform("Tip")
		local stateRig = Scene.FindEntityByName("StateMachineRig")
		Check("State machine transition", stateRig:GetAnimationState() == "Walk")
		local rootPosition = stateRig:GetBoneTransform("RootJoint")
		Check("Root motion moves entity and strips pose", stateRig.WorldPosition.x > 1000 and Near(rootPosition.x, stateRig.WorldPosition.x, 1e-3))
		Check("BoneAttachment follows its joint", NearVec(Scene.FindEntityByName("RigHat").WorldPosition, tip + tipRotation * Vec3(0, 0.2, 0), 1e-3))
		Check("OnAnimationEvent", (FeatureTestEvents["AnimationEvent:Footstep"] or 0) >= 1)
		Check("OnAnimationEvent layer", (FeatureTestEvents["AnimationLayerEvent:Wave"] or 0) >= 1 and FeatureTestEvents["AnimationLayerEvent:Upper"] == nil)
		local ikRig = Scene.FindEntityByName("IKRig")
		-- The right foot stands on the 0.2 m step, its ankle 0.05 m above it; the left one stays on the floor.
		Check("Foot placement", Near(ikRig:GetBoneTransform("RightFoot").y, 0.25, 0.01) and Near(ikRig:GetBoneTransform("LeftFoot").y, 0.05, 0.01))
		Check("Two-bone IK follows an entity", NearVec(ikRig:GetBoneTransform("LeftHand"), Scene.FindEntityByName("IKHandle").WorldPosition, 1e-3))
		local head, headRotation = ikRig:GetBoneTransform("Head")
		Check("Look-at IK", NearVec(headRotation * Vec3(0, 0, 1), (Vec3(1003, 1.7, 23) - head):Normalized(), 1e-3))
		-- The masked Wave layer raises the right arm (its rest pose points it sideways) and leaves the left one.
		local rightRise = ikRig:GetBoneTransform("RightHand").y - ikRig:GetBoneTransform("RightUpperArm").y
		Check("Override layer", rightRise > 0.15 and rightRise < 0.6 and Near(ikRig:GetBoneTransform("LeftUpperArm").y, ikRig:GetBoneTransform("RightUpperArm").y, 0.25))
		-- The loose right arm swung down from its sideways rest pose, keeping its bone lengths, and its elbow stays outside
		-- the chest's collider, which sits where the elbow would hang.
		local springRig = Scene.FindEntityByName("SpringRig")
		local shoulder, hand = springRig:GetBoneTransform("RightUpperArm"), springRig:GetBoneTransform("RightHand")
		local elbow = springRig:GetBoneTransform("RightForeArm")
		local chest, chestRotation = springRig:GetBoneTransform("Chest")
		-- The collider's Offset on SpringRig (ID 918) in FeatureTest.bscene.
		local collider = chest + chestRotation * Vec3(-0.3026, -0.1319, 0)
		Check("Spring bones swing", hand.y < shoulder.y - 0.3 and Near((elbow - shoulder):Length(), 0.3, 1e-3) and Near((hand - elbow):Length(), 0.3, 1e-3)
			and NearVec(collider, shoulder + Vec3(0, -0.3, 0), 0.01) and (elbow - collider):Length() > 0.115)
		-- The left arm rests 20 degrees up; MaxAngle stops its upper arm 30 degrees below that, and its hand rests on the
		-- SpringShelf body (top at y = 1.5) instead of hanging further.
		local leftShoulder, leftElbow, leftHand = springRig:GetBoneTransform("LeftUpperArm"), springRig:GetBoneTransform("LeftForeArm"), springRig:GetBoneTransform("LeftHand")
		local upperDrop = math.deg(math.asin((leftShoulder.y - leftElbow.y) / 0.3))
		Check("Spring MaxAngle", Near(upperDrop, 10, 0.5) and Near((leftHand - leftElbow):Length(), 0.3, 1e-3))
		Check("Spring CollidePhysics", leftHand.y > 1.515 and leftHand.y < 1.53 and leftHand.x > 1000.5)
		-- The character stayed through the rig's life: it still walks.
		Check("Partial ragdoll keeps its character", Scene.FindEntityByName("PartialRagdollRig").Translation.x > 1000.1)
		local hit = Physics.Raycast(Vec3(0, 10, 8), Vec3(0, -1, 0), 50)
		Check("Physics.Raycast hit", hit ~= nil and hit.Entity.Name == "Ground" and Near(hit.Point.y, 0, 0.05) and NearVec(hit.Normal, Vec3(0, 1, 0), 1e-3) and Near(hit.Distance, 10, 0.05))
		Check("Physics.Raycast miss", Physics.Raycast(Vec3(0, 10, 8), Vec3(0, 1, 0), 50) == nil)
		Check("Physics.Raycast ignore", Physics.Raycast(Vec3(0, 10, 8), Vec3(0, -1, 0), 50, Scene.FindEntityByName("Ground")) == nil)
		Check("Kinematic/dynamic motion", Scene.FindEntityByName("Crate").Translation.x > self.CrateStart.x)
		Check("Runtime physics body falls", self.RuntimeBox.Translation.y < 4)
		Check("Hinge motor opens the gate", Scene.FindEntityByName("GateDoor"):GetJointPosition() > 20)
		Check("Joint breaks and calls OnJointBreak", FeatureTestEvents["JointBreak:WeakLink"] == 1 and FeatureTestEvents["JointBrokeWith:WeakLink"] == "world")
		Check("Broken joint component is removed", not Scene.FindEntityByName("WeakLink"):HasComponent("Joint"))
		Check("HasJoint after a break", not Scene.FindEntityByName("WeakLink"):HasJoint())
		Check("Joint entity breaks and calls OnJointBreak", FeatureTestEvents["JointBreak:LanternChain"] == 1 and FeatureTestEvents["JointBrokeWith:LanternChain"] == "world"
			and not Scene.FindEntityByName("LanternChain"):HasComponent("Joint") and Scene.FindEntityByName("Lantern").Translation.y < 1.5)
		local rung = Scene.FindEntityByName("Rung")
		Check("Two joint entities hold one body", self.ExtraRope:HasJoint() and Near(rung.Translation.y, 2, 0.05) and Near(rung:GetRight().y, 0, 0.02))
		Check("Soft limit overshoots", self.SoftPeak > 0.6)
		-- A free lamp would swing to about 80 degrees; the solver lets the light lamp overshoot 20 slightly.
		Check("Cone joint limits the swing", self.ConeTilt > 10 and self.ConeTilt < 27)
		Check("Six-DOF joint limits the swing", self.ArmTilt > 20 and self.ArmTilt < 50)
		Check("Six-DOF motor drives the limb", Near(Scene.FindEntityByName("PoweredLimb"):GetJointRotation().z, 40, 4))
		-- 1 m/s for about 0.48 s of play since the motor was set.
		Check("Six-DOF motor drives a free axis", Near(Scene.FindEntityByName("PoweredSled").Translation.x, -36.52, 0.05))
		Check("Continuous body stops at a thin wall", Scene.FindEntityByName("Bullet").Translation.x < 15)
		Check("RigidBody Layer and Continuous fields", Scene.FindEntityByName("GhostBox"):GetComponent("RigidBody").Layer == "Ghost" and Scene.FindEntityByName("Bullet"):GetComponent("RigidBody").Continuous)
		Check("RigidBody AllowSleeping field", Scene.FindEntityByName("Bullet"):GetComponent("RigidBody").AllowSleeping == false and Scene.FindEntityByName("GhostBox"):GetComponent("RigidBody").AllowSleeping == true)
		-- The bullet (AllowSleeping false) never sleeps, a static body never counts as asleep and an entity without a body
		-- has no answer. ScriptingTests and PhysicsTests check bodies that do fall asleep; the Marble Run sample checks that
		-- never-sleeping marbles stay awake at rest.
		Check("Entity:IsSleeping", Scene.FindEntityByName("Bullet"):IsSleeping() == false and Scene.FindEntityByName("Ground"):IsSleeping() == false and self.Entity:IsSleeping() == nil)
		Check("Physics.GetLayers", table.concat(Physics.GetLayers(), ",") == "Default,Ghost,Debris")

		-- 29 particle updates (scripts run before particles each frame): the 20-particle burst and 40/s for
		-- 29/60 s, none old enough to expire.
		local sparkCount = Scene.FindEntityByName("Sparks"):GetParticleCount()
		Check("Particles emit at their rate", sparkCount >= 38 and sparkCount <= 39)
		Check("Particles live their lifetime", Scene.FindEntityByName("Confetti"):GetParticleCount() == 30)
		Check("Particles expire; a one-shot emitter stops", self.Puff:GetParticleCount() == 0 and not self.Puff:IsEmittingParticles())
		self.Puff:Destroy()
	end

	if frame == 150 then
		local events = FeatureTestEvents
		Check("Trigger enter", (events.TriggerEnter or 0) >= 1)
		Check("Trigger exit", (events.TriggerExit or 0) >= 1)
		-- Where bodies started overlapping a trigger, and where trigger overlaps and collisions ended.
		local function zeroImpulseContact(contact)
			return contact ~= nil and Near(contact.Normal:Length(), 1, 0.01) and contact.Impulse == 0
		end
		Check("OnTriggerEnter contact", zeroImpulseContact(events.TriggerEnterContact))
		Check("OnTriggerExit contact", zeroImpulseContact(events.TriggerExitContact))
		Check("Collision begin", (events.CollisionBegin or 0) >= 1)
		Check("Ball rests on ground", Near(Scene.FindEntityByName("Ball").Translation.y, 0.5, 0.05))
		-- The ball (2 kg) lands at about 11 m/s; its normal points up, away from the ground.
		local contact = events["Contact:Ball"]
		Check("OnCollisionBegin contact", contact and Near(contact.Normal.y, 1, 0.01) and Near(contact.Point.y, 0, 0.2) and contact.Impulse > 10)
		local ballBody = Scene.FindEntityByName("Ball"):GetComponent("RigidBody")
		Check("RigidBody combine modes", ballBody.FrictionCombine == "Average" and ballBody.RestitutionCombine == "Min")
		Check("Characters push each other", Scene.FindEntityByName("Standee").Translation.x > -12 and Near(Scene.FindEntityByName("Standee").Translation.x - Scene.FindEntityByName("Walker").Translation.x, 1, 0.1))
		local hero = Scene.FindEntityByName("Hero")
		Check("Character climbs a step", hero.Translation.x > 10 and Near(hero.Translation.y, self.HeroJumpStart + 0.3, 0.03) and hero:IsGrounded())

		-- Layers: Ghost ignores Default (the ground), Debris collides with it.
		local debris = Scene.FindEntityByName("DebrisBox")
		Check("Ignored layer pair passes through", Scene.FindEntityByName("GhostBox").Translation.y < -5)
		Check("Colliding layer pair rests", Near(debris.Translation.y, 0.5, 0.05))
		-- Mesh colliders (no MeshComponent, so the golden renders are unchanged): a static glTF mesh (exact
		-- triangles) and a dynamic cylinder (convex hull) resting on it.
		Check("Dynamic MeshCollider rests on a static one", Near(Scene.FindEntityByName("MeshRock").Translation.y, 2.5, 0.05))
		local meshHit = Physics.Raycast(Vec3(17.8, 10, -10.8), Vec3(0, -1, 0), 50)
		Check("Raycast hits a MeshCollider", meshHit ~= nil and meshHit.Entity.Name == "MeshBlock" and Near(meshHit.Point.y, 2, 0.01))
		local top, down = Vec3(16, 10, 12), Vec3(0, -1, 0)
		Check("Raycast Layers option", Physics.Raycast(top, down, 50, { Layers = { "Default" } }).Entity.Name == "Ground")
		local all = Physics.Raycast(top, down, 50, { All = true })
		Check("Raycast All", #all == 2 and all[1].Entity == debris and all[2].Entity.Name == "Ground")
		Check("Raycast Ignore option", Physics.Raycast(top, down, 50, { Ignore = debris }).Entity.Name == "Ground")
		local sphere = Physics.SphereCast(top, 0.25, down, 50)
		Check("Physics.SphereCast", sphere ~= nil and sphere.Entity == debris and Near(sphere.Distance, 8.75, 0.06) and NearVec(sphere.Normal, Vec3(0, 1, 0), 0.05))
		Check("SphereCast All", #Physics.SphereCast(top, 0.25, down, 50, { All = true }) == 2)
		local box = Physics.BoxCast(top, Vec3(1, 0.1, 0.1), Quat.AngleAxis(math.rad(90), Vec3(0, 0, 1)), down, 50)
		Check("Physics.BoxCast", box ~= nil and box.Entity == debris and Near(box.Distance, 8.0, 0.06))
		local overlap = Physics.OverlapSphere(debris.Translation, 0.1)
		Check("Physics.OverlapSphere", #overlap == 1 and overlap[1] == debris)
		Check("Physics.OverlapBox Layers", #Physics.OverlapBox(Vec3(16, 0, 12), Vec3(1, 1, 1), Quat.Identity(), { Layers = { "Debris" } }) == 1)
		Check("Overlap IncludeTriggers", #Physics.OverlapSphere(Vec3(3, 3, 0), 0.1) == 0 and Physics.OverlapSphere(Vec3(3, 3, 0), 0.1, { IncludeTriggers = true })[1].Name == "Zone")
		ExpectError("Query with an unknown layer", function() return Physics.Raycast(top, down, 50, { Layers = { "Nope" } }) end, "unknown physics layer 'Nope'")
		ExpectError("Query with no layers", function() return Physics.Raycast(top, down, 50, { Layers = {} }) end, "non-empty")
		ExpectError("All on an overlap", function() return Physics.OverlapSphere(top, 1, { All = true }) end, "only applies to casts")
		ExpectError("Cast with a zero direction", function() return Physics.SphereCast(top, 1, Vec3(0, 0, 0), 10) end, "direction must not be zero")
		Check("Cast starting inside a body, moving out", Physics.SphereCast(debris.Translation, 0.1, Vec3(0, 1, 0), 5).Entity == debris)
		Check("Projectile destroyed itself", events.ProjectilesDestroyed == 1)
		Check("Projectile hit something", (events.ProjectileHits or 0) >= 1)
		Check("Spinner turned", Scene.FindEntityByName("Turntable"):GetScript().Turns > 0.5)
		Check("Late update runs", Scene.FindEntityByName("Turntable"):GetScript().LateUpdates == frame - 1)
		Check("Driver late update runs", self.Late == frame - 1)
		Check("Time advances", Time.GetFrame() == frame - 1 and Time.GetElapsed() > 2.0)
		Check("Audio clip finished", not Scene.FindEntityByName("Speaker"):IsAudioPlaying())
		-- Launch the resting ball off the ground to end the contact.
		Scene.FindEntityByName("Ball"):SetLinearVelocity(Vec3(0, 6, 0))
	end

	if frame == 40 then
		-- Game time: 0.25 s is update 15 (Time.GetFrame() 14); the coroutine's Wait(0.2) started on update 2.
		local g = self.Gameplay
		Check("Timer.After fired once", table.concat(g.Fired, ",") == "after@14" and g.AfterHandle == self.AfterTimer and not self.AfterTimer:IsActive())
		Check("Timer.Every count", g.Every == 3 and not self.EveryTimer:IsActive())
		Check("Coroutine waits", table.concat(g.Trace, " ") == "start@0 frames@1 seconds@13 yield@14" and not self.Routine:IsActive())
		Check("Events from a timer", g.Later == 42)
		local spinning = self:StartCoroutine(function() while true do WaitFrames(1) end end)
		local timer = Timer.After(10, function() end)
		self:StopAllCoroutines()
		Check("StopAllCoroutines keeps timers", not spinning:IsActive() and timer:IsActive() and timer:Cancel())
	end

	if frame == 160 then
		Check("Collision end", (FeatureTestEvents.CollisionEnd or 0) >= 1)
		-- It left the ground upward, just above where it rested.
		local parted = FeatureTestEvents.CollisionEndContact
		Check("OnCollisionEnd contact", parted ~= nil and math.abs(parted.Normal.y) > 0.99 and parted.Impulse == 0 and Near(parted.Point.y, 0, 0.3))
		local info = Game.GetInfo()
		Check("Game.GetInfo", info.Name == "FeatureTest" and info.Version == "1.2.3" and info.Company == "Suevite Tests")
		-- The value depends on the host (FeatureTest.batch.json checks that the CLI is headless).
		Check("Game.IsHeadless", type(Game.IsHeadless()) == "boolean")
		Expect("Game.Quit", function() Game.Quit() end)
		FeatureTest.Quit = true
		FeatureTest.Phase = "done"
	end
end

function Driver:OnPlayClicked(button)
	table.insert(self.WidgetLog, button.Name)
end

function Driver:OnSettingChanged(widget, value)
	local text = type(value) == "number" and string.format("%.1f", value) or tostring(value)
	table.insert(self.WidgetLog, widget.Name .. "=" .. text)
	-- The settings-menu pattern: a slider drives a mixer bus.
	if widget.Name == "VolumeSlider" then
		Audio.SetBusVolume("Music", value)
	end
end

function Driver:OnGamepadConnected(index)
	FeatureTestEvents.GamepadConnected = index
	FeatureTestEvents.GamepadName = Input.GetGamepadName(index)
	FeatureTestEvents.GamepadCount = #Input.GetGamepads()
end

function Driver:OnGamepadDisconnected(index)
	FeatureTestEvents.GamepadDisconnected = index
end

function Driver:OnLateUpdate(dt)
	self.Late = self.Late + 1
end

function Driver:OnDestroy()
	FeatureTestEvents.DriverDestroyed = true
end

-- Invoked after the visual/gameplay checks. Bodies at x=1000 cannot touch the feature scene;
-- zero gravity keeps the parents inside the trigger. They have no rendering components.
function FeatureTest.BeginRuntimeSpawnCheck()
	FeatureTest.RuntimeCreates = 0
	FeatureTest.RuntimeContacts = 0
	local zone = Scene.CreateEntity("RuntimeSpawnZone")
	zone.Translation = Vec3(1000, 0, 0)
	zone:AddComponent("RigidBody", { IsTrigger = true })
	zone:AddComponent("BoxCollider", { HalfExtents = Vec3(10, 1, 10) })
	for i = 1, 3 do
		local body = Scene.CreateEntity("RuntimeSpawn" .. i)
		body.Translation = Vec3(1000 + i * 2, 0, 0)
		body:AddComponent("RigidBody", { Type = "Dynamic", GravityFactor = 0 })
		body:AddComponent("BoxCollider")
		body:AddComponent("SphereCollider")
		body:AddComponent("Script", { Script = "Assets/Scripts/RuntimeSpawnContact.lua" })
	end
end

function FeatureTest.CheckRuntimeSpawns()
	Check("Runtime scripts all create", FeatureTest.RuntimeCreates == 3)
	Check("Spawned compound contacts coalesce", FeatureTest.RuntimeContacts == 3)
	for i = 1, 3 do
		local body = Scene.FindEntityByName("RuntimeSpawn" .. i)
		local child = Scene.FindEntityByName("RuntimeSpawn" .. i .. "Child")
		Check("Contact-driven spawn exists", child ~= nil and body ~= nil)
		if child and body then
			Check("Spawned joint is live", child:HasJoint())
			Check("Spawned fixed joint holds its offset", math.abs((child.Translation - body.Translation).y - 2) < 0.05)
		end
	end
end

return Driver
