#include <doctest/doctest.h>

#include <Suevite/Core/FileSystem.h>
#include <Suevite/Core/Input.h>
#include <Suevite/Core/Log.h>
#include <Suevite/Core/Platform.h>
#include <Suevite/Core/MemoryTracker.h>
#include <Suevite/Physics/PhysicsWorld.h>
#include <Suevite/Project/Project.h>
#include <Suevite/Project/SaveData.h>
#include <Suevite/Scene/ComponentRegistry.h>
#include <Suevite/Scene/Entity.h>
#include <Suevite/Scene/Scene.h>
#include <Suevite/Scene/SceneSerializer.h>
#include <Suevite/Scripting/LuaJson.h>
#include <Suevite/Scripting/ScriptEngine.h>
#include <Suevite/Scripting/ScriptGlue.h>
#include <Suevite/UI/GameUI.h>

#include "TestUtils.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <tuple>
#include <vector>

#if !defined(_WIN32)
	#include <unistd.h>
#endif

using namespace Suevite;

namespace {

	using SueviteTest::Step;

	Entity AddScripted(Scene& scene, const std::string& name, const std::string& script, nlohmann::json properties = nlohmann::json::object())
	{
		Entity entity = scene.CreateEntity(name);
		auto& component = entity.AddComponent<ScriptComponent>();
		component.Script = script;
		component.Properties = std::move(properties);
		return entity;
	}

	nlohmann::json Field(Scene& scene, Entity entity, const std::string& name)
	{
		return scene.GetScriptEngine()->GetInstanceField(entity, name).value_or(nlohmann::json());
	}

	// For tests of the instruction limit, which stops a loop within moments.
	constexpr uint32_t TestInstructionLimit = 200000;
	constexpr const char* TestLimitMessage = "ran 200000 instructions without returning";

	struct LimitedProject : SueviteTest::TempProject
	{
		explicit LimitedProject(const std::string& name, uint32_t limit = TestInstructionLimit)
			: TempProject(name)
		{
			REQUIRE(IsValid());
			Project::GetActive()->GetConfig().ScriptInstructionLimit = limit;
		}
	};

	size_t CountErrorsContaining(Scene& scene, std::string_view text)
	{
		return static_cast<size_t>(std::ranges::count_if(scene.GetScriptEngine()->GetErrors(), [text](const std::string& error) { return error.find(text) != std::string::npos; }));
	}

	std::string Evaluate(Scene& scene, const std::string& code)
	{
		std::string result;
		CHECK_MESSAGE(scene.GetScriptEngine()->ExecuteString(code, result), result);
		return result;
	}

	bool AnyErrorContains(Scene& scene, std::string_view text)
	{
		return std::ranges::any_of(scene.GetScriptEngine()->GetErrors(), [text](const std::string& error) { return error.find(text) != std::string::npos; });
	}

}

TEST_SUITE("Scripting")
{
	TEST_CASE("ScriptEngine tracks its Lua heap and preserves warning controls and continuations")
	{
		SueviteTest::TempProject project("LuaWarningsAndMemory");
		const auto path = project.WriteFile("Assets/Warnings.lua", R"(
			warn("hidden-warning")
			warn("@on")
			warn("visible-", "warning")
			warn("", "@off")
			warn("still-enabled-warning")
			warn("@off")
			warn("disabled-warning")
			return {}
		)");
		const auto before = MemoryTracker::Get(MemoryCategory::Lua).Bytes;
		const auto since = Log::GetHistory().GetTotalCount();
		{
			Scene scene;
			AddScripted(scene, "Warnings", path);
			scene.OnRuntimeStart();
			CHECK(MemoryTracker::Get(MemoryCategory::Lua).Bytes > before);
			CHECK(SueviteTest::CountLogMessages(since, "visible-warning") == 1);
			CHECK(SueviteTest::CountLogMessages(since, "Lua warning: @off") == 1);
			CHECK(SueviteTest::CountLogMessages(since, "still-enabled-warning") == 1);
			CHECK(SueviteTest::CountLogMessages(since, "hidden-warning") == 0);
			CHECK(SueviteTest::CountLogMessages(since, "disabled-warning") == 0);
			scene.OnRuntimeStop();
		}
		CHECK(MemoryTracker::Get(MemoryCategory::Lua).Bytes == before);
	}

	TEST_CASE("Spawned script and compound contact callbacks repeat in the same order")
	{
		SueviteTest::TempProject project("RuntimeContactOrder");
		const std::string script = project.WriteFile("Assets/Scripts/Order.lua", R"(
			local Order = {}
			function Order:OnCreate() Trace = (Trace or "") .. "C" .. self.Entity.Name .. ";" end
			function Order:OnTriggerEnter(other)
				Trace = Trace .. "B" .. self.Entity.Name .. other.Name .. ";"
				Begins = (Begins or 0) + 1
			end
			function Order:OnTriggerExit(other)
				Trace = Trace .. "E" .. self.Entity.Name .. other.Name .. ";"
				Ends = (Ends or 0) + 1
			end
			return Order
		)");
		auto run = [&]() {
			Scene scene;
			scene.OnRuntimeStart();
			Entity zone = AddScripted(scene, "Zone", script);
			zone.AddComponent<RigidBodyComponent>().IsTrigger = true;
			zone.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };
			std::vector<Entity> boxes;
			for (int i = 0; i < 4; ++i)
			{
				Entity body = AddScripted(scene, "Body" + std::to_string(i), script);
				body.GetTransform().Translation.x = static_cast<float>(i * 2);
				auto& rigidBody = body.AddComponent<RigidBodyComponent>();
				rigidBody.Type = RigidBodyType::Kinematic;
				body.AddComponent<BoxColliderComponent>();
				body.AddComponent<SphereColliderComponent>().Radius = 0.2f;
				boxes.push_back(body);
			}
			scene.OnUpdate(Step);
			CHECK(SueviteTest::Eval(scene, "return Begins") == "8");
			// One compound child leaves while the other still touches: no entity-pair end yet.
			for (Entity body : boxes)
				body.GetTransform().Translation.y = 0.8f;
			scene.OnUpdate(Step);
			scene.OnUpdate(Step);
			CHECK(SueviteTest::Eval(scene, "return Ends or 0") == "0");
			// A rebuild releases every sub-shape once, then starts one new pair per entity.
			scene.GetPhysicsWorld()->RecreateBody(zone);
			CHECK(SueviteTest::Eval(scene, "return Ends") == "8");
			scene.OnUpdate(Step);
			CHECK(SueviteTest::Eval(scene, "return Begins") == "16");
			for (Entity body : boxes)
				body.GetTransform().Translation.y = 3.0f;
			scene.OnUpdate(Step);
			scene.OnUpdate(Step);
			CHECK(SueviteTest::Eval(scene, "return Ends") == "16");
			CHECK(scene.GetScriptEngine()->GetErrors().empty());
			const std::string trace = SueviteTest::Eval(scene, "return Trace");
			scene.OnRuntimeStop();
			return trace;
		};
		const std::string first = run();
		CHECK(first ==
			  "CBody3;CBody1;CBody2;CZone;CBody0;BBody3Zone;BZoneBody3;BBody1Zone;"
			  "BZoneBody1;BBody2Zone;BZoneBody2;BZoneBody0;BBody0Zone;EBody3Zone;EZoneBody3;EBody1Zone;"
			  "EZoneBody1;EBody2Zone;EZoneBody2;EZoneBody0;EBody0Zone;BBody3Zone;BZoneBody3;BBody1Zone;"
			  "BZoneBody1;BBody2Zone;BZoneBody2;BZoneBody0;BBody0Zone;EBody3Zone;EZoneBody3;EBody1Zone;"
			  "EZoneBody1;EBody2Zone;EZoneBody2;EZoneBody0;EBody0Zone;");
		CHECK(run() == first);
		CHECK(run() == first);
	}

	TEST_CASE("Rebuilding a body remains safe when its contact exit destroys its entity")
	{
		SueviteTest::TempProject project("RebuildExitDestroy");
		const std::string script = project.WriteFile("Assets/Scripts/DestroyOnExit.lua", R"(
			return { OnTriggerExit = function(self, other) self.Entity:Destroy() end }
		)");
		Scene scene;
		Entity zone = AddScripted(scene, "Zone", script);
		zone.AddComponent<RigidBodyComponent>().IsTrigger = true;
		zone.AddComponent<BoxColliderComponent>();
		Entity body = scene.CreateEntity("Body");
		body.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Kinematic;
		body.AddComponent<BoxColliderComponent>();
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		REQUIRE(scene.GetPhysicsWorld()->HasBody(zone));
		// Public C++ calls outside OnUpdate do not defer destruction during contact callbacks.
		scene.GetPhysicsWorld()->RecreateBody(zone);
		CHECK_FALSE(zone);
		CHECK(scene.GetPhysicsWorld()->GetBodyCount() == 1);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Time.SetScale slows and freezes game time, while scripts go on")
	{
		SueviteTest::TempProject project("TimeScale");
		const std::string script = project.WriteFile("Assets/Scripts/Clock.lua", R"(
			local Clock = { Updates = 0, Game = 0, Real = 0, Ticks = 0 }
			function Clock:OnCreate() Timer.Every(0.15, function() self.Ticks = self.Ticks + 1 end) end
			function Clock:OnUpdate(dt)
				self.Updates, self.Game, self.Real = self.Updates + 1, self.Game + dt, self.Real + Time.GetUnscaledDelta()
			end
			return Clock
		)");
		Scene scene;
		Entity clock = AddScripted(scene, "Clock", script);
		Entity ball = scene.CreateEntity("Ball");
		ball.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		ball.AddComponent<SphereColliderComponent>();
		const auto run = [&](int frames) {
			for (int i = 0; i < frames; i++)
				scene.OnUpdate(Step);
		};
		scene.OnRuntimeStart();
		run(30);
		const float falling = ball.GetComponent<TransformComponent>().Translation.y;
		CHECK(falling < -0.5f);
		CHECK(Field(scene, clock, "Ticks") == 3);

		// Frozen: nothing falls and no timer fires, but OnUpdate runs, with the real length at hand.
		Evaluate(scene, "Time.SetScale(0)");
		run(60);
		CHECK(ball.GetComponent<TransformComponent>().Translation.y == falling);
		CHECK(scene.GetTime() == doctest::Approx(0.5f));
		CHECK(Field(scene, clock, "Updates") == 90);
		CHECK(Field(scene, clock, "Ticks") == 3);
		CHECK(Field(scene, clock, "Game").get<float>() == doctest::Approx(0.5f));
		CHECK(Field(scene, clock, "Real").get<float>() == doctest::Approx(1.5f));

		// Half speed, and the fall goes on from where it was.
		Evaluate(scene, "Time.SetScale(0.5)");
		run(60);
		CHECK(scene.GetTime() == doctest::Approx(1.0f));
		CHECK(ball.GetComponent<TransformComponent>().Translation.y < falling - 1.0f);

		for (const char* bad : { "-0.1", "10.5", "0/0", "1/0" })
		{
			CAPTURE(bad);
			CHECK(Evaluate(scene, std::string("local ok, err = pcall(Time.SetScale, ") + bad + ") return tostring(ok) .. err").starts_with("falseTime.SetScale: the scale must be"));
			CHECK(scene.GetTimeScale() == 0.5f);
		}
		scene.OnRuntimeStop();

		// The scale belongs to the session.
		scene.OnRuntimeStart();
		CHECK(scene.GetTimeScale() == 1.0f);
		scene.OnRuntimeStop();
	}

	TEST_CASE("A time scale of 0 holds waits that count frames, and timers without a delay")
	{
		SueviteTest::TempProject project("TimeScaleTasks");
		const std::string script = project.WriteFile("Assets/Scripts/Waits.lua", R"(
			local Waits = { Bare = 0, Frames = 0, Zero = 0, Fired = 0 }
			function Waits:OnCreate()
				self:StartCoroutine(function() while true do coroutine.yield() self.Bare = self.Bare + 1 end end)
				self:StartCoroutine(function() while true do WaitFrames(2) self.Frames = self.Frames + 1 end end)
				self:StartCoroutine(function() while true do Wait(0) self.Zero = self.Zero + 1 end end)
			end
			return Waits
		)");
		Scene scene;
		Entity waits = AddScripted(scene, "Waits", script);
		const auto run = [&](int frames) {
			for (int i = 0; i < frames; i++)
				scene.OnUpdate(Step);
		};
		scene.OnRuntimeStart();
		run(10);
		const int bare = Field(scene, waits, "Bare"), counted = Field(scene, waits, "Frames"), zero = Field(scene, waits, "Zero");
		REQUIRE(bare > 5);
		REQUIRE(counted > 2);
		REQUIRE(zero > 5);

		Evaluate(scene, "Time.SetScale(0) local waits = Scene.FindEntityByName('Waits'):GetScript() Timer.After(0, function() waits.Fired = 1 end)");
		run(20);
		CHECK(Field(scene, waits, "Bare") == bare);
		CHECK(Field(scene, waits, "Frames") == counted);
		CHECK(Field(scene, waits, "Zero") == zero);
		CHECK(Field(scene, waits, "Fired") == 0);

		// They go on where they were: the pause counts as no frames at all.
		Evaluate(scene, "Time.SetScale(1)");
		run(4);
		CHECK(Field(scene, waits, "Bare") == bare + 4);
		CHECK(Field(scene, waits, "Frames") == counted + 2);
		CHECK(Field(scene, waits, "Zero") == zero + 4);
		CHECK(Field(scene, waits, "Fired") == 1);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("A time scale of 0 holds the physics steps that a long frame left over")
	{
		Scene scene;
		Entity ball = scene.CreateEntity("Ball");
		ball.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		ball.AddComponent<SphereColliderComponent>();
		scene.OnRuntimeStart();
		// Ten steps' worth of time in one frame, of which it may take eight: one is kept for the next frame.
		REQUIRE(scene.GetPhysicsSettings().MaxStepsPerFrame == 8);
		REQUIRE(scene.SetTimeScale(10.0f));
		scene.OnUpdate(Step);
		const uint64_t steps = scene.GetPhysicsWorld()->GetStepCount();
		const float height = ball.GetComponent<TransformComponent>().Translation.y;
		REQUIRE(steps == 8);

		REQUIRE(scene.SetTimeScale(0.0f));
		scene.OnUpdate(Step);
		CHECK(scene.GetPhysicsWorld()->GetStepCount() == steps);
		CHECK(ball.GetComponent<TransformComponent>().Translation.y == height);

		// Kept, not lost: the first frame after the pause takes it along with its own.
		REQUIRE(scene.SetTimeScale(1.0f));
		scene.OnUpdate(Step);
		CHECK(scene.GetPhysicsWorld()->GetStepCount() == steps + 2);
		scene.OnRuntimeStop();
	}

	TEST_CASE("A scene loaded by a paused game runs")
	{
		SueviteTest::TempProject project("TimeScaleLoad");
		Scene next("Next");
		next.CreateEntity("Arrived");
		std::string error;
		REQUIRE(SceneSerializer::SaveScene(next, Project::ResolvePath("Assets/Next.bscene"), error));
		Scene scene;
		scene.OnRuntimeStart();
		Evaluate(scene, "Time.SetScale(0) Scene.Load('Assets/Next.bscene')");
		scene.OnUpdate(Step);
		REQUIRE(scene.FindEntityByName("Arrived"));
		CHECK(scene.GetTimeScale() == 1.0f);
		const float before = scene.GetTime();
		scene.OnUpdate(Step);
		CHECK(scene.GetTime() > before);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Script lifecycle, properties and per-entity overrides")
	{
		SueviteTest::TempProject project("ScriptLifecycle");
		const std::string script = project.WriteFile("Assets/Scripts/Counter.lua", R"(
			local Counter = {}
			Counter.Properties = { Speed = 2.0, Label = "default", Offset = Vec3(1, 2, 3), Enabled = true }
			function Counter:OnCreate() self.Created = true; self.Updates = 0; self.Late = 0 end
			function Counter:OnUpdate(dt) self.Updates = self.Updates + 1; self.LastDelta = dt end
			function Counter:OnLateUpdate(dt) self.Late = self.Late + 1 end
			return Counter
		)");

		Scene scene;
		Entity a = AddScripted(scene, "A", script);
		Entity b = AddScripted(scene, "B", script, { { "Speed", 7.5 }, { "Label", "custom" }, { "Offset", { 4, 5, 6 } } });

		scene.OnRuntimeStart();
		REQUIRE(scene.GetScriptEngine());
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		CHECK(Field(scene, a, "Created") == true);
		CHECK(Field(scene, a, "Speed") == 2.0);
		CHECK(Field(scene, b, "Speed") == 7.5);
		CHECK(Field(scene, b, "Label") == "custom");
		CHECK(Field(scene, b, "Offset") == nlohmann::json({ 4.0, 5.0, 6.0 }));
		CHECK(Field(scene, a, "Offset") == nlohmann::json({ 1.0, 2.0, 3.0 }));

		for (int i = 0; i < 5; i++)
			scene.OnUpdate(Step);
		CHECK(Field(scene, a, "Updates") == 5);
		CHECK(Field(scene, b, "Late") == 5);
		CHECK(Field(scene, a, "LastDelta").get<double>() == doctest::Approx(Step));
		scene.OnRuntimeStop();
	}

	TEST_CASE("A script that never returns fails with an error wherever it runs, and the rest of the scene carries on")
	{
		LimitedProject project("EndlessLoops");

		const std::string healthy = project.WriteFile("Assets/Scripts/Healthy.lua", R"(
			local Healthy = {}
			function Healthy:OnCreate() self.Updates = 0 end
			function Healthy:OnUpdate(dt) self.Updates = self.Updates + 1 end
			return Healthy
		)");
		project.WriteFile("Assets/Scripts/EndlessModule.lua", "while true do end");
		const std::pair<const char*, std::string> cases[] = {
			{ "top level", "while true do end" },
			{ "OnCreate", "local S = {} function S:OnCreate() while true do end end return S" },
			{ "OnUpdate", "local S = {} function S:OnUpdate(dt) while true do end end return S" },
			{ "an allocating loop", "local S = {} function S:OnUpdate(dt) local t = {} while true do t[#t % 8 + 1] = {} end end return S" },
			{ "a timer", "local S = {} function S:OnCreate() Timer.After(0, function() while true do end end) end return S" },
			{ "an engine coroutine", "local S = {} function S:OnCreate() self:StartCoroutine(function() while true do end end) end return S" },
			{ "after a yield", "local S = {} function S:OnCreate() self:StartCoroutine(function() Wait(0) while true do end end) end return S" },
			{ "an event handler", "local S = {} function S:OnCreate() Events.On('go', function() while true do end end) end function S:OnUpdate(dt) Events.Emit('go') end return S" },
			{ "coroutine.wrap", "local S = {} function S:OnUpdate(dt) coroutine.wrap(function() while true do end end)() end return S" },
			{ "coroutine.resume in a loop", "local S = {} function S:OnUpdate(dt) local co = coroutine.create(function() while true do end end) while true do coroutine.resume(co) end end return S" },
			{ "pcall", "local S = {} function S:OnUpdate(dt) while true do pcall(function() while true do end end) end end return S" },
			{ "xpcall", "local S = {} function S:OnUpdate(dt) while true do xpcall(function() while true do end end, function(e) return e end) end end return S" },
			{ "require", "local S = {} function S:OnCreate() require('Assets.Scripts.EndlessModule') end return S" },
			{ "__index from a callback", "local S = {} function S:OnUpdate(dt) local t = setmetatable({}, { __index = function() while true do end end }) return t.x end return S" },
			{ "the class's __index, which finding a callback runs", "return setmetatable({}, { __index = function() while true do end end })" },
			{ "the Properties' __index, which reading them runs", "local S = setmetatable({}, { __index = function(t, k) if k == 'Properties' then while true do end end end }) return S" },
			{ "a swallowed stop in a tail call", "local S = {} function S:OnUpdate(dt) return pcall(function() while true do end end) end return S" },
			{ "a loop of emits, whose handlers each return", "local S = {} function S:OnCreate() Events.On('tick', function() end) end function S:OnUpdate(dt) while true do Events.Emit('tick') end end return S" },
			{ "a loop of coroutines that each return", "local S = {} function S:OnUpdate(dt) while true do self:StartCoroutine(function() end) end end return S" },
			{ "a stopped coroutine nobody looks at", "local S = {} function S:OnUpdate(dt) coroutine.resume(coroutine.create(function() while true do end end)) end return S" },
		};
		for (const auto& [name, source] : cases)
		{
			const std::string title = name;
			CAPTURE(title);
			const std::string script = project.WriteFile("Assets/Scripts/Endless.lua", source);
			Scene scene;
			AddScripted(scene, "Endless", script);
			Entity good = AddScripted(scene, "Healthy", healthy);
			scene.OnRuntimeStart();
			for (int i = 0; i < 3; i++)
				scene.OnUpdate(Step);
			CHECK(AnyErrorContains(scene, TestLimitMessage));
			CHECK(Field(scene, good, "Updates") == 3);
			scene.OnRuntimeStop();
		}
	}

	TEST_CASE("A call that ran out is reported once, at once, and not run again, even when the script swallowed the error")
	{
		LimitedProject project("SwallowedStops");
		const std::string spin = "function() while true do end end";
		const std::pair<const char*, std::string> cases[] = {
			{ "OnUpdate", "local S = {} function S:OnUpdate(dt) Calls = Calls + 1 return pcall(" + spin + ") end return S" },
			{ "OnUpdate and a coroutine", "local S = {} function S:OnUpdate(dt) Calls = Calls + 1 coroutine.resume(coroutine.create(" + spin + ")) end return S" },
			{ "OnLateUpdate", "local S = {} function S:OnLateUpdate(dt) Calls = Calls + 1 return pcall(" + spin + ") end return S" },
			{ "OnCreate", "local S = {} function S:OnCreate() Calls = Calls + 1 return pcall(" + spin + ") end function S:OnUpdate(dt) Calls = Calls + 1 end return S" },
			{ "a repeating timer at the top level", "Timer.Every(0.001, function() Calls = Calls + 1 return pcall(" + spin + ") end) return {}" },
			{ "a shared event handler", "Events.On('go', function() Calls = Calls + 1 return pcall(" + spin + ") end) local S = {} function S:OnUpdate(dt) Events.Emit('go') end return S" },
			{ "the class's __index", "Calls = Calls + 1 return setmetatable({}, { __index = function() return pcall(" + spin + ") end })" },
			{ "reading Properties", "Calls = Calls + 1 return setmetatable({}, { __index = function(t, k) if k == 'Properties' then return pcall(" + spin + ") end end })" },
			{ "an engine coroutine that yields", "local S = {} function S:OnCreate() self:StartCoroutine(function() WaitFrames(1) while true do Calls = Calls + 1 coroutine.resume(coroutine.create(" + spin + ")) WaitFrames(1) end end) end return S" },
		};
		for (const auto& [name, source] : cases)
		{
			const std::string title = name;
			CAPTURE(title);
			const std::string script = project.WriteFile("Assets/Scripts/Swallowing.lua", "Calls = Calls or 0 " + source);
			Scene scene;
			AddScripted(scene, "Swallowing", script);
			scene.OnRuntimeStart();
			scene.OnUpdate(Step);
			scene.OnUpdate(Step);
			// A handler fails with the emitter around it, which the same call stops.
			const size_t reports = title == "a shared event handler" ? 2 : 1;
			CHECK(CountErrorsContaining(scene, TestLimitMessage) == reports);
			// Nothing waits for the frame after, or for a console that comes between.
			CHECK(Evaluate(scene, "return 1 + 1") == "2");
			for (int i = 0; i < 3; i++)
				scene.OnUpdate(Step);
			CHECK(CountErrorsContaining(scene, TestLimitMessage) == reports);
			CHECK(Evaluate(scene, "return Calls") == "1");
			scene.OnRuntimeStop();
		}
	}

	TEST_CASE("Any other error in the same call does not hide a stop it swallowed")
	{
		LimitedProject project("StopAfterAnotherError");
		project.WriteFile("Assets/Scripts/Bad.lua", "local S = {} function S:OnCreate() error('unrelated') end return S");
		const std::string script = project.WriteFile("Assets/Scripts/Spawning.lua", R"(
			Calls = 0
			local S = {}
			function S:OnUpdate(dt)
				Calls = Calls + 1
				Scene.CreateEntity("Child"):AddComponent("Script", { Script = "Assets/Scripts/Bad.lua" })
				return pcall(function() while true do end end)
			end
			return S
		)");
		Scene scene;
		AddScripted(scene, "Spawning", script);
		scene.OnRuntimeStart();
		for (int i = 0; i < 4; i++)
			scene.OnUpdate(Step);
		CHECK(CountErrorsContaining(scene, TestLimitMessage) == 1);
		CHECK(CountErrorsContaining(scene, "unrelated") == 1);
		CHECK(Evaluate(scene, "return Calls") == "1");
		scene.OnRuntimeStop();
	}

	TEST_CASE("A stop that fails normally is reported once, on every path")
	{
		LimitedProject project("StopsReportedOnce");
		const std::pair<const char*, std::string> cases[] = {
			{ "top level", "while true do end" },
			{ "after a yield", "local S = {} function S:OnCreate() self:StartCoroutine(function() Wait(0) while true do end end) end return S" },
			{ "a timer", "local S = {} function S:OnCreate() Timer.After(0, function() while true do end end) end return S" },
			{ "OnDestroy", "local S = {} function S:OnDestroy() while true do end end return S" },
		};
		for (const auto& [name, source] : cases)
		{
			const std::string title = name;
			CAPTURE(title);
			const std::string script = project.WriteFile("Assets/Scripts/Once.lua", source);
			Scene scene;
			AddScripted(scene, "Once", script);
			scene.OnRuntimeStart();
			for (int i = 0; i < 3; i++)
				scene.OnUpdate(Step);
			scene.GetScriptEngine()->Stop();
			CHECK(CountErrorsContaining(scene, TestLimitMessage) == 1);
			CHECK_FALSE(AnyErrorContains(scene, "<destroyed>"));
			scene.OnRuntimeStop();
		}
	}

	TEST_CASE("What a spent call would have started waits for a frame of its own")
	{
		LimitedProject project("SpentCallSpawns");
		project.WriteFile("Assets/Scripts/Sibling.lua", R"(
			local Sibling = {}
			function Sibling:OnCreate() Ready = true end
			function Sibling:OnUpdate(dt) assert(Ready, 'OnUpdate before OnCreate'); Updates = (Updates or 0) + 1 end
			return Sibling
		)");
		project.WriteFile("Assets/Scripts/Endless.lua", "local S = {} function S:OnCreate() while true do end end return S");
		project.WriteFile("Assets/Prefabs/Pair.bprefab", R"({"Format": "SuevitePrefab", "Version": 4, "Entities": [
			{"ID": 1, "Name": "Root", "Parent": 0, "Components": {"Script": {"Script": "Assets/Scripts/Endless.lua"}}},
			{"ID": 2, "Name": "Child", "Parent": 1, "Components": {"Script": {"Script": "Assets/Scripts/Sibling.lua"}}}]})");
		const std::string spawner = project.WriteFile("Assets/Scripts/Spawner.lua", R"(
			local S = {}
			function S:OnUpdate(dt)
				if not Spawned then
					Spawned = true
					Scene.Instantiate("Assets/Prefabs/Pair.bprefab")
				end
			end
			return S
		)");
		// A class first loaded by a call with nothing left, in the instructions between its stop and the caller's next firing.
		const std::string spent = project.WriteFile("Assets/Scripts/Spent.lua", R"(
			local S = {}
			function S:OnUpdate(dt)
				if Added then return end
				Added = true
				coroutine.resume(coroutine.create(function() while true do end end))
				Scene.CreateEntity("Late"):AddComponent("Script", { Script = "Assets/Scripts/Sibling.lua" })
			end
			return S
		)");
		for (const std::string& script : { spawner, spent })
		{
			CAPTURE(script);
			Scene scene;
			AddScripted(scene, "Starter", script);
			scene.OnRuntimeStart();
			for (int i = 0; i < 4; i++)
				scene.OnUpdate(Step);
			CHECK(AnyErrorContains(scene, TestLimitMessage));
			CHECK_FALSE(AnyErrorContains(scene, "Sibling.lua"));
			CHECK(Evaluate(scene, "return Ready") == "true");
			CHECK(Evaluate(scene, "return Updates ~= nil") == "true");
			scene.OnRuntimeStop();
			// Globals are per session, and the class was not marked as failed.
		}
	}

	TEST_CASE("A limit landing on any instruction of a nested class load fails cleanly")
	{
		// Under 128 the hook fires at every instruction, so one of these lands inside the instance metatable factory.
		for (uint32_t limit = 1; limit < 128; limit++)
		{
			CAPTURE(limit);
			LimitedProject project("LimitSweep", limit);
			project.WriteFile("Assets/Scripts/Nested.lua", "local N = {} function N:OnUpdate(dt) end return N");
			const std::string script = project.WriteFile("Assets/Scripts/Loader.lua", R"(
				local S = {}
				function S:OnUpdate(dt) Scene.CreateEntity("N"):AddComponent("Script", { Script = "Assets/Scripts/Nested.lua" }) end
				return S
			)");
			Scene scene;
			AddScripted(scene, "Loader", script);
			scene.OnRuntimeStart();
			scene.OnUpdate(Step);
			scene.OnUpdate(Step);
			scene.OnRuntimeStop();
		}
	}

	TEST_CASE("A script's metatables on require's tables run no code during a hot reload")
	{
		LimitedProject project("ReloadWithMetatables");
		const std::string module = project.WriteFile("Assets/Scripts/Util.lua", "return { Value = 1 }");
		const std::string script = project.WriteFile("Assets/Scripts/User.lua", R"(
			local Util = require("Assets.Scripts.Util")
			package.path = nil
			setmetatable(package, { __index = function() while true do end end })
			setmetatable(package.loaded, { __newindex = function() error('boom') end, __index = function() while true do end end })
			local User = {}
			function User:OnCreate() self.Value = Util.Value end
			return User
		)");
		Scene scene;
		AddScripted(scene, "User", script);
		scene.OnRuntimeStart();
		project.WriteFile(module, "return = broken");
		// The module no longer loads, which writes the old one back; not a hang, and not an abort.
		scene.GetScriptEngine()->ReloadScripts({ module });
		scene.OnRuntimeStop();
	}

	TEST_CASE("The limit's error names the line the script had reached")
	{
		LimitedProject project("StopLocation");
		const std::string script = project.WriteFile("Assets/Scripts/Far.lua", "local S = {}\nlocal function Spin()\n\twhile true do end\nend\nfunction S:OnUpdate(dt)\n\tSpin()\nend\nreturn S\n");
		Scene scene;
		AddScripted(scene, "Far", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		CHECK(CountErrorsContaining(scene, "Far.lua:3: ran 200000") == 1);
		scene.OnRuntimeStop();
	}

	TEST_CASE("An event handler after the one that spent the budget neither runs nor takes the blame")
	{
		LimitedProject project("SpentBudgetInEmit");
		const std::string emitter = project.WriteFile("Assets/Scripts/Emitter.lua", R"(
			local Emitter = {}
			function Emitter:OnCreate() Events.On('go', function() while true do end end) end
			function Emitter:OnUpdate(dt) Events.Emit('go') end
			return Emitter
		)");
		const std::string innocent = project.WriteFile("Assets/Scripts/Innocent.lua", R"(
			local Innocent = {}
			function Innocent:OnCreate()
				self.Calls = 0
				Events.On('go', function() self.Calls = self.Calls + 1 end)
			end
			function Innocent:OnUpdate(dt) self.Updates = (self.Updates or 0) + 1 end
			return Innocent
		)");
		Scene scene;
		AddScripted(scene, "Emitter", emitter);
		Entity bystander = AddScripted(scene, "Innocent", innocent);
		scene.OnRuntimeStart();
		for (int i = 0; i < 3; i++)
			scene.OnUpdate(Step);
		CHECK(AnyErrorContains(scene, TestLimitMessage));
		CHECK_FALSE(AnyErrorContains(scene, "Innocent"));
		CHECK(Field(scene, bystander, "Calls") == 0);
		CHECK(Field(scene, bystander, "Updates") == 3);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Short coroutines are charged: a new thread's count cannot hide their work")
	{
		// The hook's period stops growing with the limit, so what a coroutine under a period hides stays small.
		LimitedProject project("ShortCoroutines", 1000000);
		const std::string script = project.WriteFile("Assets/Scripts/Short.lua", R"(
			Rounds = 0
			local S = {}
			function S:OnUpdate(dt)
				while true do
					Rounds = Rounds + 1
					coroutine.wrap(function() for i = 1, 1000 do end end)()
				end
			end
			return S
		)");
		Scene scene;
		AddScripted(scene, "Short", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		CHECK(AnyErrorContains(scene, "ran 1000000 instructions without returning"));
		std::string rounds;
		REQUIRE(scene.GetScriptEngine()->ExecuteString("return Rounds", rounds));
		// 1,000 instructions each, about three quarters of which count; the parent's own dozen alone would allow some 100,000 rounds.
		CHECK(std::stoi(rounds) < 3000);
		scene.OnRuntimeStop();
	}

	TEST_CASE("A call that grows the Lua heap without end stops before it takes the machine's memory")
	{
		LimitedProject project("HeapGrowth");
		const std::string growing = project.WriteFile("Assets/Scripts/Growing.lua", R"(
			Kept = {}
			local S = {}
			function S:OnUpdate(dt)
				while true do Kept[#Kept + 1] = string.rep('x', 1024 * 1024) end
			end
			return S
		)");
		const std::string churning = project.WriteFile("Assets/Scripts/Churning.lua", R"(
			Kept = {}
			local S = {}
			function S:OnUpdate(dt)
				for i = 1, 200 do local garbage = string.rep('x', 1024 * 1024) end
				Kept[#Kept + 1] = string.rep('x', 4 * 1024 * 1024)
			end
			return S
		)");
		{
			Scene scene;
			AddScripted(scene, "Growing", growing);
			scene.OnRuntimeStart();
			scene.OnUpdate(Step);
			CHECK(AnyErrorContains(scene, "kept 64 MiB more on the Lua heap without returning"));
			scene.OnRuntimeStop();
		}
		{
			// Twice the limit in garbage is no growth, and what is kept from call to call does not add up to a stop.
			Scene scene;
			AddScripted(scene, "Churning", churning);
			scene.OnRuntimeStart();
			for (int i = 0; i < 40; i++)
				scene.OnUpdate(Step);
			CHECK(scene.GetScriptEngine()->GetErrors().empty());
			CHECK(Evaluate(scene, "return #Kept") == "40");
			scene.OnRuntimeStop();
		}
	}

	TEST_CASE("A limit stops where it says, however small")
	{
		// Each turn of this loop runs four instructions or so, so the count stops it near a quarter of the limit.
		const std::string counting = "Turns = 0 local S = {} function S:OnUpdate(dt) while true do Turns = Turns + 1 end end return S";
		{
			LimitedProject project("LimitPrecision");
			const std::string script = project.WriteFile("Assets/Scripts/Counting.lua", counting);
			Scene scene;
			AddScripted(scene, "Counting", script);
			scene.OnRuntimeStart();
			scene.OnUpdate(Step);
			const int turns = std::stoi(Evaluate(scene, "return Turns"));
			CHECK(turns > 20000);
			CHECK(turns < 100000);
			scene.OnRuntimeStop();
		}
		// Under the hook's divisor the period must not reach 0, which Lua takes for no hook at all.
		for (const uint32_t limit : { 1u, 63u })
		{
			CAPTURE(limit);
			LimitedProject project("LimitTiny", limit);
			const std::string script = project.WriteFile("Assets/Scripts/Tiny.lua", "while true do end");
			std::string error;
			CHECK_FALSE(ScriptEngine::LoadScriptProperties(script, error));
			CHECK(error.find(fmt::format("ran {} instructions without returning", limit)) != std::string::npos);
		}
	}

	TEST_CASE("The instruction limit is per call: work spread over calls never reaches it")
	{
		LimitedProject project("InstructionBudget");
		const std::string script = project.WriteFile("Assets/Scripts/Busy.lua", R"(
			local Busy = {}
			local function Spin() for i = 1, 20000 do end end
			function Busy:OnCreate()
				self.Updates = 0
				self:StartCoroutine(function()
					while true do
						Spin()
						WaitFrames(1)
					end
				end)
			end
			function Busy:OnUpdate(dt)
				Spin()
				self.Updates = self.Updates + 1
			end
			return Busy
		)");
		Scene scene;
		Entity busy = AddScripted(scene, "Busy", script);
		scene.OnRuntimeStart();
		for (int i = 0; i < 40; i++)
			scene.OnUpdate(Step);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		CHECK(Field(scene, busy, "Updates") == 40);
		scene.OnRuntimeStop();
	}

	TEST_CASE("A stopped script leaves the next call a full budget, and 0 removes the limit")
	{
		LimitedProject project("InstructionLimitReset");
		const std::string endless = project.WriteFile("Assets/Scripts/Endless.lua", "local S = {} function S:OnUpdate(dt) while true do end end return S");
		{
			Scene scene;
			AddScripted(scene, "Endless", endless);
			scene.OnRuntimeStart();
			scene.OnUpdate(Step);
			CHECK(scene.GetScriptEngine()->GetErrors().size() == 1);
			// Just under the limit, right after the same state stopped at it: the hook went back to its period, and the count to 0.
			std::string result;
			CHECK(scene.GetScriptEngine()->ExecuteString("for i = 1, 190000 do end return 'finished'", result));
			CHECK(result == "finished");
			CHECK_FALSE(scene.GetScriptEngine()->ExecuteString("while true do end", result));
			CHECK(result.find(TestLimitMessage) != std::string::npos);
			CHECK(scene.GetScriptEngine()->ExecuteString("return 'still here'", result));
			CHECK(result == "still here");
			scene.OnRuntimeStop();
		}
		Project::GetActive()->GetConfig().ScriptInstructionLimit = 0;
		{
			Scene scene;
			scene.OnRuntimeStart();
			std::string result;
			CHECK(scene.GetScriptEngine()->ExecuteString("for i = 1, 1000000 do end return 'finished'", result));
			CHECK(result == "finished");
			scene.OnRuntimeStop();
		}
	}

	TEST_CASE("The console stops what it runs, and what it runs cannot break the console")
	{
		LimitedProject project("ConsoleStops");
		Scene scene;
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		std::string result;
		// A result whose __tostring never returns is a failure, not the text "?".
		CHECK_FALSE(engine.ExecuteString("return setmetatable({}, { __tostring = function() while true do end end })", result));
		CHECK(result.find(TestLimitMessage) != std::string::npos);
		CHECK_FALSE(engine.ExecuteString("return pcall(function() while true do end end)", result));
		CHECK(result.find(TestLimitMessage) != std::string::npos);
		// Another call's stop is not the console's.
		CHECK(engine.ExecuteString("return 1 + 1", result));
		// The console reads no global: this one, stopped inside a scope with nothing to catch it, would end the process.
		CHECK(engine.ExecuteString("tostring = nil; setmetatable(_G, { __index = function() while true do end end }); return 1", result));
		CHECK(result == "1");
		CHECK(engine.ExecuteString("return 2", result));
		CHECK(result == "2");
		scene.OnRuntimeStop();
	}

	TEST_CASE("C++ reads a script's tables under the limit, and survives what their metamethods raise")
	{
		LimitedProject project("TableReads");
		std::string error;
		const std::string endless = project.WriteFile("Assets/Scripts/EndlessClass.lua", "return setmetatable({}, { __index = function() while true do end end })");
		CHECK_FALSE(ScriptEngine::LoadScriptProperties(endless, error));
		CHECK(error.find(TestLimitMessage) != std::string::npos);

		error.clear();
		const std::string raising = project.WriteFile("Assets/Scripts/RaisingClass.lua", "return setmetatable({}, { __index = function() error('boom') end })");
		CHECK_FALSE(ScriptEngine::LoadScriptProperties(raising, error));
		CHECK(error.find("boom") != std::string::npos);

		// Reads inside the JSON conversion are raw, so a list's __index never runs.
		const std::string list = project.WriteFile("Assets/Scripts/List.lua", "return { Properties = { Items = setmetatable({ 1, 2 }, { __index = function() while true do end end }) } }");
		const auto properties = ScriptEngine::LoadScriptProperties(list, error);
		REQUIRE(properties);
		CHECK((*properties)["Items"] == nlohmann::json::array({ 1, 2 }));

		// A table held twice at every level is 2^31 values, none of which is a Lua instruction.
		error.clear();
		const std::string doubled = project.WriteFile("Assets/Scripts/Doubled.lua", "local t = {} for i = 1, 30 do t = { t, t } end return { Properties = { Data = t } }");
		CHECK_FALSE(ScriptEngine::LoadScriptProperties(doubled, error));
		CHECK(error.find("too many values") != std::string::npos);

		Scene scene;
		Entity entity = AddScripted(scene, "Raising", raising);
		Entity looping = AddScripted(scene, "Looping", project.WriteFile("Assets/Scripts/Fields.lua", R"(
			local Fields = {}
			setmetatable(Fields, { __index = function(t, k) if k == 'Spin' then while true do end end end })
			function Fields:OnUpdate(dt) end
			return Fields
		)"));
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		// Its Properties could not be read, so it has no instance to run on without them.
		CHECK(AnyErrorContains(scene, "boom"));
		CHECK_FALSE(scene.GetScriptEngine()->HasInstance(entity));
		CHECK_FALSE(scene.GetScriptEngine()->GetInstanceField(looping, "Spin"));
		scene.OnRuntimeStop();
	}

	TEST_CASE("Finding a script's properties stops a top level that never returns")
	{
		LimitedProject project("EndlessProperties");
		const std::string script = project.WriteFile("Assets/Scripts/Endless.lua", "while true do end");
		std::string error;
		CHECK_FALSE(ScriptEngine::LoadScriptProperties(script, error));
		CHECK(error.find(TestLimitMessage) != std::string::npos);
	}

	TEST_CASE("An xpcall handler that never returns cannot outlast the limit")
	{
		LimitedProject project("EndlessHandler");
		Scene scene;
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		std::string ignored;
		REQUIRE(engine.ExecuteString("Spin = function() while true do end end", ignored));
		for (const char* code : {
				 // The stop's own error, which would reach the handler with hooks off.
				 "xpcall(Spin, Spin)",
				 // An ordinary error, whose handler is what runs out.
				 "xpcall(error, Spin, 'boom')",
				 "coroutine.wrap(function() xpcall(Spin, Spin) end)()",
				 "xpcall(function() xpcall(Spin, Spin) end, Spin)",
			 })
		{
			CAPTURE(code);
			std::string result;
			CHECK_FALSE(engine.ExecuteString(code, result));
			CHECK(result.find(TestLimitMessage) != std::string::npos);
			CHECK(engine.ExecuteString("return 'still here'", result));
			CHECK(result == "still here");
		}
		scene.OnRuntimeStop();
	}

	TEST_CASE("xpcall behaves as Lua's own, with the limit and without")
	{
		for (const uint32_t limit : { DefaultScriptInstructionLimit, 0u })
		{
			CAPTURE(limit);
			LimitedProject project("ProtectedCall", limit);
			Scene scene;
			scene.OnRuntimeStart();
			std::string result;
			REQUIRE_MESSAGE(scene.GetScriptEngine()->ExecuteString(R"(
				local function pack(...) return select('#', ...), { ... } end
				local function handler(e) return 'handled ' .. tostring(e), 'dropped' end
				local n, r = pack(xpcall(function(...) return ... end, handler, 1, nil, 3, nil))
				assert(n == 5 and r[1] == true and r[2] == 1 and r[3] == nil and r[4] == 3)
				n, r = pack(xpcall(function() end, handler))
				assert(n == 1 and r[1] == true)
				n, r = pack(xpcall(error, handler, 'boom', 0))
				assert(n == 2 and r[1] == false and r[2] == 'handled boom')
				-- Error values keep their type, and the innermost handler takes the error.
				local value = {}
				n, r = pack(xpcall(error, function(e) return e end, value))
				assert(n == 2 and r[2] == value)
				n, r = pack(xpcall(function() return xpcall(error, handler, 'in', 0) end, function() return 'outer' end))
				assert(n == 3 and r[1] == true and r[2] == false and r[3] == 'handled in')
				-- Calling what is not a function is an error of the call; a handler that is none is one of xpcall.
				assert(select(2, xpcall(nil, handler)):find('^handled attempt to call a nil value'))
				assert(not pcall(xpcall, function() end) and not pcall(xpcall, function() end, 'text'))
				-- Yielding inside, then returning or failing.
				local thread = coroutine.create(function(...)
					local ok, sum = xpcall(function(a) return a + coroutine.yield('first') end, handler, ...)
					assert(ok and sum == 5)
					return xpcall(function() coroutine.yield('second') error('late', 0) end, handler)
				end)
				assert(select(2, coroutine.resume(thread, 2)) == 'first')
				assert(select(2, coroutine.resume(thread, 3)) == 'second')
				n, r = pack(coroutine.resume(thread))
				assert(n == 3 and r[1] == true and r[2] == false and r[3] == 'handled late')
				return 'same'
			)",
																   result),
							result);
			CHECK(result == "same");
			scene.OnRuntimeStop();
		}
	}

	TEST_CASE("Scripts cannot reach the debug library that would remove the instruction limit")
	{
		Scene scene;
		scene.OnRuntimeStart();
		std::string result;
		REQUIRE(scene.GetScriptEngine()->ExecuteString("return debug == nil and package.loaded.debug == nil", result));
		CHECK(result == "true");
		scene.OnRuntimeStop();
	}

	TEST_CASE("Scripts load no native code, no bytecode and nothing outside the project")
	{
		SueviteTest::TempProject project("ScriptSandbox");
		SueviteTest::TempDirectory outside("ScriptSandboxOutside");
		REQUIRE(FileSystem::WriteTextFile(outside.GetPath() / "Secret.lua", "secret words"));
		project.WriteFile("Assets/Scripts/Lib/Inside.lua", "return 'inside'");
		Scene scene;
		scene.OnRuntimeStart();
		const auto eval = [&](const std::string& code) { return SueviteTest::Eval(scene, code); };

		CHECK(eval("return package.loadlib == nil and package.searchpath == nil and #package.searchers == 2") == "true");
		CHECK(eval("package.cpath = '/?.so' local ok, message = pcall(require, 'Missing') return not ok and not message:find('%.so')") == "true");

		CHECK(eval("return load('return 6 * 7')()") == "42");
		CHECK(eval("return load('return x', 'chunk', 't', { x = 5 })()") == "5");
		CHECK(eval("return load('return x', 'chunk', nil, nil) ~= nil and not pcall(load('return x.y', 'chunk', 't', nil))") == "true");
		CHECK(eval("local parts = { 'return ', '9' } local i = 0 return load(function() i = i + 1 return parts[i] end)()") == "9");
		const std::string bytecode = eval("local chunk, message = load(string.dump(function() return 1 end)) return tostring(chunk) .. message");
		CHECK_MESSAGE(bytecode.find("attempt to load a binary chunk") != std::string::npos, bytecode);
		CHECK(eval("return load(string.dump(function() end), 'chunk', 'b') == nil and load('return 1', 'chunk', 'b') == nil") == "true");

		CHECK(eval("return require('Assets.Scripts.Lib.Inside')") == "inside");
		const std::string folder = FileSystem::PathToGenericUtf8(outside.GetPath());
		const std::string projectFolder = FileSystem::PathToGenericUtf8(project.GetDirectory());
		for (const std::string& path : { folder + "/?.lua", projectFolder + "/../" + FileSystem::PathToGenericUtf8(outside.GetPath().filename()) + "/?.lua" })
		{
			const std::string message = eval("package.path = '" + path + "' local ok, message = pcall(require, 'Secret') return tostring(ok) .. message");
			CHECK_MESSAGE(message.find("(outside the project)") != std::string::npos, message);
			CHECK_MESSAGE(message.find("near") == std::string::npos, message);
		}

		// Scripts and prefabs that components and bindings name.
		for (const std::string& path : { folder + "/Secret.lua", "../" + FileSystem::PathToGenericUtf8(outside.GetPath().filename()) + "/Secret.lua" })
		{
			CAPTURE(path);
			std::string error;
			CHECK_FALSE(ScriptEngine::LoadScriptProperties(path, error));
			CHECK_MESSAGE(error.find("outside the project") != std::string::npos, error);
			CHECK_FALSE(ScriptEngine::CheckSyntax(path, error));
			CHECK_MESSAGE(error.find("outside the project") != std::string::npos, error);
			const std::string message = eval("local ok, message = pcall(Scene.Instantiate, '" + path + "') return tostring(ok) .. message");
			CHECK_MESSAGE(message.find("outside the project") != std::string::npos, message);
			const uint64_t before = Log::GetHistory().GetTotalCount();
			eval("Scene.CreateEntity('Outsider'):AddComponent('Script', { Script = '" + path + "' }) return true");
			scene.OnUpdate(1.0f / 60.0f);
			CHECK(SueviteTest::CountLogMessages(before, "outside the project") >= 1);
			CHECK(SueviteTest::CountLogMessages(before, "syntax error") == 0);
		}
		// A relative template starts at the working directory and may lead into the project. There is none between drives.
		std::error_code relativeError;
		const std::filesystem::path relative = std::filesystem::relative(project.GetDirectory(), relativeError);
		if (!relative.empty())
		{
			project.WriteFile("Nearby.lua", "return 'nearby'");
			CHECK(eval("local old = package.path package.path = '" + FileSystem::PathToGenericUtf8(relative) + "/?.lua' local value = require('Nearby') package.path = old return value") == "nearby");
		}
		scene.OnRuntimeStop();

		// Script files and modules that are bytecode, too.
		std::string error;
		CHECK_FALSE(ScriptEngine::LoadScriptProperties(project.WriteFile("Assets/Scripts/Binary.lua", "\x1bLua"), error));
		CHECK_MESSAGE(error.find("binary chunk") != std::string::npos, error);
	}

	TEST_CASE("Project::IsInside knows the project's folder by any of its names")
	{
		SueviteTest::TempProject project("InsideCase");
		const std::filesystem::path& directory = project.GetDirectory();
		project.WriteFile("Assets/Scripts/Player.lua", "return {}");
		CHECK(Project::IsInside(directory / "Assets/Scripts/Player.lua"));
		CHECK(Project::IsInside(directory / "Assets/Missing.lua"));
		CHECK(Project::IsInside(directory / "Assets/../Project.bproject"));
		CHECK_FALSE(Project::IsInside(directory / "../Other.lua"));
		CHECK_FALSE(Project::IsInside(directory.parent_path()));
		std::filesystem::path longer = directory;
		longer += "More";
		CHECK_FALSE(Project::IsInside(longer / "Player.lua"));

		// Another case names the same folder on some disks, and another one on others.
		std::string name = FileSystem::PathToUtf8(directory.filename());
		std::ranges::transform(name, name.begin(), [](unsigned char character) { return static_cast<char>(std::toupper(character)); });
		const std::filesystem::path upper = directory.parent_path() / FileSystem::PathFromUtf8(name);
		REQUIRE(upper != directory);
		const bool ignoresCase = FileSystem::Exists(upper);
		CHECK(Project::IsInside(upper / "Assets/Scripts/Player.lua") == ignoresCase);
		CHECK(Project::IsInside(upper / "Assets/Missing.lua") == ignoresCase);
		CHECK_FALSE(Project::IsInside(upper / "../Other.lua"));

#if !defined(_WIN32)
		SueviteTest::TempDirectory elsewhere("InsideLink");
		std::filesystem::create_directory_symlink(directory, elsewhere.GetPath() / "Link");
		CHECK(Project::IsInside(elsewhere.GetPath() / "Link/Assets/Scripts/Player.lua"));
		CHECK_FALSE(Project::IsInside(elsewhere.GetPath() / "Player.lua"));
#endif
	}

	TEST_CASE("Scripts reach none of the data behind the bindings")
	{
		Scene scene;
		scene.OnRuntimeStart();
		const auto eval = [&](const std::string& code) { return SueviteTest::Eval(scene, code); };
		// Its userdata in globals are the storage that bindings point into, and the native exception handler, which stays.
		CHECK(eval("local found = 0 for key, value in pairs(_G) do if type(value) == 'userdata' and tostring(key):find('sol.', 1, true) == 1 then found = found + 1 end end return found") == "1");
		CHECK(eval("local open = '' for name, value in pairs({ vector = Vec3(1, 2, 3), Vec2 = Vec2, Vec3 = Vec3, Vec4 = Vec4, Quat = Quat, quat = Quat(), Entity = Entity, entity = Scene.CreateEntity('E'), timer = Timer.After(1, function() end) }) do if getmetatable(value) then open = open .. name .. ' ' end end return open") == "");
		// An index a type lacks reads its metatable: no native pointer is left there, and its destructor runs once, only on
		// its own values.
		const std::string values = "local values = { Vec3(1, 2, 3), Quat(), Vec3, Entity, Scene.CreateEntity('E'), Timer.After(1, function() end) } ";
		CHECK(eval(values + "local found = '' for i, value in ipairs(values) do for _, key in ipairs({ 'class_check', 'class_cast', '__sol.storage' }) do if type(value[key]) == 'userdata' then found = found .. i .. key end end end return found") == "");
		CHECK(eval(values + "local destroyers = {} for _, value in ipairs(values) do destroyers[#destroyers + 1] = value.__gc end for _, destroy in ipairs(destroyers) do for _, other in ipairs({ 1, {}, Vec4(), values[1], values[5], values[6] }) do destroy(other) destroy(other) destroy() end end collectgarbage() return #destroyers") == "4");
		CHECK(eval("local v = Vec3(1, 2, 3) v.__gc(v) return tostring(pcall(function() return v.x end)) .. tostring(pcall(function() return Vec3() + v end)) .. tostring(pcall(Scene.Destroy, v))") == "falsefalsefalse");
		CHECK(eval("setmetatable({}, Timer.After(1, function() end).__index) collectgarbage() return true") == "true");
		const std::string changed = eval("local ok, message = pcall(function() Vec3.class_check = Vec3(1, 2, 3) end) return tostring(ok) .. message");
		CHECK_MESSAGE(changed.find("types cannot be changed") != std::string::npos, changed);
		// The bindings keep working once everything unreachable is collected.
		CHECK(eval("collectgarbage() collectgarbage() return (Vec3(1, 2, 3) + Vec3(1, 1, 1)).z") == "4.0");
		CHECK(eval("local e = Scene.CreateEntity('Kept') e.Translation = Vec3(0, 5, 0) return e.Translation.y") == "5.0");
		CHECK(eval("local ok, message = pcall(Input.IsKeyDown, 'NoSuchKey') return message").find("unknown key") != std::string::npos);

		// Errors stay reported when a script takes sol2's handlers away or replaces them.
		for (const std::string replacement : { "nil", "function() return {} end" })
		{
			CAPTURE(replacement);
			CHECK(eval("for key, value in pairs(_G) do if tostring(key):find('sol.', 1, true) == 1 then _G[key] = " + replacement + " end end return true") == "true");
			const uint64_t before = Log::GetHistory().GetTotalCount();
			eval("Timer.After(0, function() error({}) end) return true");
			scene.OnUpdate(1.0f / 60.0f);
			CHECK(SueviteTest::CountLogMessages(before, "an error that is not text") == 1);
			CHECK(eval("error({})").find("not text") != std::string::npos);
			CHECK(eval("return tostring(pcall(Input.IsKeyDown, 'NoSuchKey'))") == "false");
		}
		scene.OnRuntimeStop();
	}

	TEST_CASE("Script errors are isolated to the failing instance")
	{
		SueviteTest::TempProject project("ScriptErrors");
		const std::string broken = project.WriteFile("Assets/Scripts/Broken.lua", R"(
			local Broken = {}
			function Broken:OnUpdate(dt) local x = nil; return x.field end
			return Broken
		)");
		const std::string healthy = project.WriteFile("Assets/Scripts/Healthy.lua", R"(
			local Healthy = {}
			function Healthy:OnCreate() self.Updates = 0 end
			function Healthy:OnUpdate(dt) self.Updates = self.Updates + 1 end
			return Healthy
		)");
		const std::string syntax = project.WriteFile("Assets/Scripts/Syntax.lua", "local = = 5");
		const std::string noTable = project.WriteFile("Assets/Scripts/NoTable.lua", "return 42");

		Scene scene;
		AddScripted(scene, "Broken", broken);
		Entity good = AddScripted(scene, "Healthy", healthy);
		AddScripted(scene, "Syntax", syntax);
		AddScripted(scene, "NoTable", noTable);
		AddScripted(scene, "Missing", "Assets/Scripts/DoesNotExist.lua");

		scene.OnRuntimeStart();
		for (int i = 0; i < 10; i++)
			scene.OnUpdate(Step);

		const auto& errors = scene.GetScriptEngine()->GetErrors();
		REQUIRE(errors.size() == 4);
		CHECK(errors[0].find("Syntax.lua") != std::string::npos);
		CHECK(errors[1].find("must return a table") != std::string::npos);
		CHECK(errors[2].find("DoesNotExist.lua") != std::string::npos);
		// The runtime error is reported once, with file and line, then the instance is disabled.
		CHECK(errors[3].find("Broken.lua:3") != std::string::npos);
		CHECK(Field(scene, good, "Updates") == 10);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Lua API: transforms, components, hierarchy, spawning and destruction")
	{
		SueviteTest::TempProject project("ScriptApi");
		project.WriteFile("Assets/Prefabs/Bullet.bprefab", R"({"Entities":[{"ID":1,"Name":"Bullet","Components":{"Mesh":{"Mesh":"builtin://Sphere"}}},
			{"ID":2,"Name":"Trail","Parent":1}]})");
		const std::string script = project.WriteFile("Assets/Scripts/Api.lua", R"(
			local Api = {}
			function Api:OnCreate()
				local e = self.Entity
				e.Translation = Vec3(1, 2, 3)
				e.Scale = Vec3(2, 2, 2)
				e.EulerAngles = Vec3(0, Math.Radians(90), 0)
				self.Forward = e:GetForward()

				e:AddComponent("PointLight", { Intensity = 5, Color = {1, 0, 0} })
				local light = e:GetComponent("PointLight")
				light.Radius = 20
				e:SetComponent("PointLight", light)
				self.HasLight = e:HasComponent("PointLight")

				local child = Scene.CreateEntity("Child")
				child:SetParent(e)
				self.ChildCount = #e:GetChildren()
				self.FoundChild = e:FindChild("Child") == child

				local bullet = Scene.Instantiate("Assets/Prefabs/Bullet.bprefab", Vec3(0, 10, 0))
				self.BulletName = bullet.Name
				self.BulletY = bullet.Translation.y
				self.BulletChildren = #bullet:GetChildren()
				self.Victim = Scene.FindEntityByName("Victim")

				local ok, err = pcall(function() e:AddComponent("NotAComponent") end)
				self.BadComponentError = (not ok) and string.find(err, "unknown component") ~= nil
				self.Random = Math.Random(5, 6)
			end
			function Api:OnUpdate(dt)
				if self.Victim and self.Victim:IsValid() then
					self.Victim:Destroy()
					-- Destruction is deferred until the end of the frame.
					self.StillValidThisFrame = self.Victim:IsValid()
				end
				self.EntityCount = Scene.GetEntityCount()
			end
			return Api
		)");

		Scene scene;
		Entity entity = AddScripted(scene, "Api", script);
		Entity victim = scene.CreateEntity("Victim");

		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		INFO("errors: " << (engine.GetErrors().empty() ? "" : engine.GetErrors().front()));
		REQUIRE(engine.GetErrors().empty());

		const auto& transform = entity.GetTransform();
		CHECK(transform.Translation == glm::vec3(1.0f, 2.0f, 3.0f));
		CHECK(transform.Scale == glm::vec3(2.0f));
		const nlohmann::json forward = Field(scene, entity, "Forward");
		CHECK(forward[0].get<double>() == doctest::Approx(-1.0).epsilon(1e-4));

		REQUIRE(entity.HasComponent<PointLightComponent>());
		CHECK(entity.GetComponent<PointLightComponent>().Intensity == 5.0f);
		CHECK(entity.GetComponent<PointLightComponent>().Radius == 20.0f);
		CHECK(entity.GetComponent<PointLightComponent>().Color == glm::vec3(1.0f, 0.0f, 0.0f));
		CHECK(Field(scene, entity, "ChildCount") == 1);
		CHECK(Field(scene, entity, "FoundChild") == true);
		CHECK(Field(scene, entity, "BulletName") == "Bullet");
		CHECK(Field(scene, entity, "BulletY") == 10.0);
		CHECK(Field(scene, entity, "BulletChildren") == 1);
		CHECK(Field(scene, entity, "BadComponentError") == true);
		const double random = Field(scene, entity, "Random").get<double>();
		CHECK((random >= 5.0 && random <= 6.0));

		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "StillValidThisFrame") == true);
		CHECK_FALSE(victim.IsValid());
		// Api, Child, Bullet, Trail (Victim destroyed during the first update, counted before flush).
		CHECK(Field(scene, entity, "EntityCount") == 5);
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "EntityCount") == 4);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Scripts receive collision and trigger callbacks")
	{
		SueviteTest::TempProject project("ScriptContacts");
		const std::string script = project.WriteFile("Assets/Scripts/Contacts.lua", R"(
			local Contacts = {}
			function Contacts:OnCreate() self.Hits = 0; self.Triggers = 0 end
			function Contacts:OnCollisionBegin(other) self.Hits = self.Hits + 1; self.LastHit = other.Name end
			function Contacts:OnTriggerEnter(other) self.Triggers = self.Triggers + 1 end
			return Contacts
		)");

		Scene scene;
		Entity ground = AddScripted(scene, "Ground", script);
		ground.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
		ground.AddComponent<RigidBodyComponent>();
		ground.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };

		Entity zone = AddScripted(scene, "Zone", script);
		zone.GetTransform().Translation = { 0.0f, 3.0f, 0.0f };
		zone.AddComponent<RigidBodyComponent>().IsTrigger = true;
		zone.AddComponent<BoxColliderComponent>();

		Entity ball = AddScripted(scene, "Ball", script);
		ball.GetTransform().Translation = { 0.0f, 6.0f, 0.0f };
		ball.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		ball.AddComponent<SphereColliderComponent>();

		scene.OnRuntimeStart();
		for (int i = 0; i < 180; i++)
			scene.OnUpdate(Step);

		CHECK(Field(scene, ground, "Hits") == 1);
		CHECK(Field(scene, ground, "LastHit") == "Ball");
		CHECK(Field(scene, ball, "Hits") == 1);
		CHECK(Field(scene, zone, "Triggers") == 1);
		CHECK(Field(scene, ball, "Triggers") == 1);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("OnCollisionBegin receives the contact point, normal and impulse")
	{
		SueviteTest::TempProject project("ScriptContactInfo");
		const std::string script = project.WriteFile("Assets/Scripts/Contact.lua", R"(
			local Contact = {}
			function Contact:OnCollisionBegin(other, contact)
				self.Point = contact.Point
				self.Normal = contact.Normal
				self.Impulse = contact.Impulse
				contact.Normal = Vec3(0, 0, 0) -- each side has its own table
			end
			return Contact
		)");

		// Contact pairs are ordered by UUID and the normal is flipped for the second entity, so run both
		// orders with fixed UUIDs rather than whichever order random UUIDs happen to give.
		UUID groundID = UUID(1);
		UUID ballID = UUID(2);
		SUBCASE("ground first") {}
		SUBCASE("ball first")
		{
			std::swap(groundID, ballID);
		}

		auto addScripted = [&](Scene& target, UUID id, const std::string& name) {
			Entity entity = target.CreateEntityWithUUID(id, name);
			entity.AddComponent<ScriptComponent>().Script = script;
			return entity;
		};

		Scene scene;
		Entity ground = addScripted(scene, groundID, "Ground");
		ground.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
		ground.AddComponent<RigidBodyComponent>();
		ground.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };

		// Mass 2 sphere dropped so its bottom falls 5 m: it lands at about sqrt(2 * 9.81 * 5) = 9.9 m/s.
		Entity ball = addScripted(scene, ballID, "Ball");
		ball.GetTransform().Translation = { 1.0f, 5.5f, 2.0f };
		auto& body = ball.AddComponent<RigidBodyComponent>();
		body.Type = RigidBodyType::Dynamic;
		body.Mass = 2.0f;
		body.LinearDamping = 0.0f;
		ball.AddComponent<SphereColliderComponent>();

		scene.OnRuntimeStart();
		for (int i = 0; i < 90; i++)
			scene.OnUpdate(Step);

		const nlohmann::json ballNormal = Field(scene, ball, "Normal");
		const nlohmann::json groundNormal = Field(scene, ground, "Normal");
		REQUIRE(ballNormal.is_array());
		REQUIRE(groundNormal.is_array());
		// Each side's normal points away from the other entity.
		CHECK(ballNormal[1].get<float>() == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(groundNormal[1].get<float>() == doctest::Approx(-1.0f).epsilon(0.01));
		const nlohmann::json point = Field(scene, ball, "Point");
		CHECK(point[0].get<float>() == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(std::abs(point[1].get<float>()) < 0.2f);
		CHECK(point[2].get<float>() == doctest::Approx(2.0f).epsilon(0.01));
		// Stopping 2 kg at 9.9 m/s without bounce takes about 19.8 N*s.
		CHECK(Field(scene, ball, "Impulse").get<float>() == doctest::Approx(19.8f).epsilon(0.1));
		CHECK(Field(scene, ground, "Impulse") == Field(scene, ball, "Impulse"));
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Trigger and end callbacks receive where the bodies met or parted")
	{
		SueviteTest::TempProject project("ScriptContactEnds");
		const std::string script = project.WriteFile("Assets/Scripts/Contact.lua", R"(
			local Contact = {}
			-- Keeps the first event of each kind; a destroyed body's contacts end without one.
			local function record(self, key, contact)
				if contact == nil then
					self.NilEvents = (self.NilEvents or 0) + 1
					return
				end
				if self[key .. "Normal"] then return end
				self[key .. "Point"] = contact.Point
				self[key .. "Normal"] = contact.Normal
				self[key .. "Impulse"] = contact.Impulse
			end
			function Contact:OnTriggerEnter(other, contact) record(self, "Enter", contact) end
			function Contact:OnTriggerExit(other, contact) record(self, "Exit", contact) end
			function Contact:OnCollisionEnd(other, contact) record(self, "End", contact) end
			return Contact
		)");

		// Pairs are ordered by UUID and the second entity gets the flipped normal: run both orders.
		std::array<UUID, 3> ids = { UUID(1), UUID(2), UUID(3) };
		SUBCASE("ground first") {}
		SUBCASE("ball first")
		{
			std::swap(ids[0], ids[2]);
		}
		auto addScripted = [&](Scene& target, UUID id, const std::string& name) {
			Entity entity = target.CreateEntityWithUUID(id, name);
			entity.AddComponent<ScriptComponent>().Script = script;
			return entity;
		};

		Scene scene;
		Entity ground = addScripted(scene, ids[0], "Ground");
		ground.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
		ground.AddComponent<RigidBodyComponent>();
		ground.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };
		// The ball falls through the zone (y 2.5 to 3.5), then bounces off the ground.
		Entity zone = addScripted(scene, ids[1], "Zone");
		zone.GetTransform().Translation = { 1.0f, 3.0f, 2.0f };
		zone.AddComponent<RigidBodyComponent>().IsTrigger = true;
		zone.AddComponent<BoxColliderComponent>();
		Entity ball = addScripted(scene, ids[2], "Ball");
		ball.GetTransform().Translation = { 1.0f, 6.0f, 2.0f };
		auto& body = ball.AddComponent<RigidBodyComponent>();
		body.Type = RigidBodyType::Dynamic;
		body.Restitution = 0.8f;
		ball.AddComponent<SphereColliderComponent>();
		Entity crate = scene.CreateEntity("Crate");
		crate.GetTransform().Translation = { 5.0f, 0.5f, 0.0f };
		crate.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		crate.AddComponent<BoxColliderComponent>();

		scene.OnRuntimeStart();
		for (int i = 0; i < 90; i++)
			scene.OnUpdate(Step);

		auto vec = [&](Entity entity, const std::string& field) {
			const nlohmann::json value = Field(scene, entity, field);
			REQUIRE_MESSAGE(value.is_array(), field);
			return glm::vec3(value[0].get<float>(), value[1].get<float>(), value[2].get<float>());
		};
		auto near = [](const glm::vec3& a, const glm::vec3& b, float tolerance) { return glm::all(glm::epsilonEqual(a, b, tolerance)); };
		// Entering from above at the zone's top face; each side's normal points away from the other.
		CHECK(near(vec(ball, "EnterPoint"), { 1.0f, 3.5f, 2.0f }, 0.2f));
		CHECK(near(vec(ball, "EnterNormal"), { 0.0f, 1.0f, 0.0f }, 0.01f));
		CHECK(near(vec(zone, "EnterNormal"), { 0.0f, -1.0f, 0.0f }, 0.01f));
		CHECK(Field(scene, ball, "EnterImpulse") == 0.0);
		// Leaving through the bottom face: the ball left downward, away from the zone.
		CHECK(near(vec(ball, "ExitPoint"), { 1.0f, 2.5f, 2.0f }, 0.2f));
		CHECK(near(vec(ball, "ExitNormal"), { 0.0f, -1.0f, 0.0f }, 0.01f));
		CHECK(near(vec(zone, "ExitNormal"), { 0.0f, 1.0f, 0.0f }, 0.01f));
		// Bouncing off the ground, just above where it hit.
		CHECK(near(vec(ball, "EndPoint"), { 1.0f, 0.0f, 2.0f }, 0.2f));
		CHECK(near(vec(ball, "EndNormal"), { 0.0f, 1.0f, 0.0f }, 0.01f));
		CHECK(near(vec(ground, "EndNormal"), { 0.0f, -1.0f, 0.0f }, 0.01f));
		CHECK(Field(scene, ground, "EndImpulse") == 0.0);
		CHECK(Field(scene, ground, "NilEvents").is_null());

		// A destroyed body is gone before its contacts end, so the ground hears of it without a contact.
		scene.DestroyEntity(crate);
		CHECK(Field(scene, ground, "NilEvents") == 1);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Collision ends against a triangle-mesh floor report the parting, in either UUID order")
	{
		SueviteTest::TempProject project("ScriptMeshEnds");
		const std::string script = project.WriteFile("Assets/Scripts/End.lua", R"(
			local End = {}
			function End:OnCollisionEnd(other, contact)
				if contact and not self.Normal then self.Normal = contact.Normal end
			end
			return End
		)");
		// The floor's mesh is the query shape when it has the lower UUID, the other shape otherwise.
		UUID floorID = UUID(1);
		UUID ballID = UUID(2);
		SUBCASE("floor first") {}
		SUBCASE("ball first")
		{
			std::swap(floorID, ballID);
		}
		Scene scene;
		Entity floor = scene.CreateEntityWithUUID(floorID, "Floor");
		floor.AddComponent<ScriptComponent>().Script = script;
		floor.GetTransform().Scale = { 20.0f, 1.0f, 20.0f };
		floor.AddComponent<RigidBodyComponent>();
		floor.AddComponent<MeshColliderComponent>().Mesh = "builtin://Plane";
		Entity ball = scene.CreateEntityWithUUID(ballID, "Ball");
		ball.AddComponent<ScriptComponent>().Script = script;
		ball.GetTransform().Translation = { 1.0f, 3.0f, 2.0f };
		auto& body = ball.AddComponent<RigidBodyComponent>();
		body.Type = RigidBodyType::Dynamic;
		body.Restitution = 0.8f;
		ball.AddComponent<SphereColliderComponent>();

		scene.OnRuntimeStart();
		for (int i = 0; i < 90; i++)
			scene.OnUpdate(Step);
		const nlohmann::json ballNormal = Field(scene, ball, "Normal");
		const nlohmann::json floorNormal = Field(scene, floor, "Normal");
		REQUIRE(ballNormal.is_array());
		REQUIRE(floorNormal.is_array());
		CHECK(ballNormal[1].get<float>() == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(floorNormal[1].get<float>() == doctest::Approx(-1.0f).epsilon(0.01));
		scene.OnRuntimeStop();
	}

	TEST_CASE("A rebuilt body ends its contacts without a contact on both sides, then begins them again")
	{
		SueviteTest::TempProject project("ScriptRebuildEnds");
		const std::string script = project.WriteFile("Assets/Scripts/Count.lua", R"(
			local Count = {}
			function Count:OnCreate() self.Begins = 0; self.NilEnds = 0 end
			function Count:OnCollisionBegin(other, contact) self.Begins = self.Begins + 1 end
			function Count:OnCollisionEnd(other, contact) if contact == nil then self.NilEnds = self.NilEnds + 1 end end
			return Count
		)");
		Scene scene;
		Entity ground = AddScripted(scene, "Ground", script);
		ground.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
		ground.AddComponent<RigidBodyComponent>();
		ground.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };
		Entity ball = AddScripted(scene, "Ball", script);
		ball.GetTransform().Translation = { 0.0f, 0.5f, 0.0f };
		ball.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		ball.AddComponent<SphereColliderComponent>();
		scene.OnRuntimeStart();
		for (int i = 0; i < 30; i++)
			scene.OnUpdate(Step);
		REQUIRE(Field(scene, ball, "Begins") == 1);

		// A structural change rebuilds the body: the old body is gone, so neither side gets a contact.
		ball.AddOrReplaceComponent<RigidBodyComponent>(RigidBodyComponent{ .Type = RigidBodyType::Dynamic, .FixedRotation = true });
		for (int i = 0; i < 30; i++)
			scene.OnUpdate(Step);
		CHECK(Field(scene, ball, "NilEnds") == 1);
		CHECK(Field(scene, ground, "NilEnds") == 1);
		CHECK(Field(scene, ball, "Begins") == 2);
		CHECK(Field(scene, ground, "Begins") == 2);
		scene.OnRuntimeStop();
	}

	TEST_CASE("A resting body with a mirrored, non-uniform scale under a turned, scaled parent stays in contact")
	{
		// No rebuild or teleport may sneak in from rounding in the decomposed scale or rotation.
		SueviteTest::TempProject project("ScriptRestingScale");
		const std::string script = project.WriteFile("Assets/Scripts/Rest.lua", R"(
			local Rest = {}
			function Rest:OnCreate() self.Begins = 0; self.Ends = 0 end
			function Rest:OnCollisionBegin(other) self.Begins = self.Begins + 1 end
			function Rest:OnCollisionEnd(other) self.Ends = self.Ends + 1 end
			return Rest
		)");
		Scene scene;
		Entity ground = AddScripted(scene, "Ground", script);
		ground.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
		ground.AddComponent<RigidBodyComponent>();
		ground.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };
		Entity parent = scene.CreateEntity("Parent");
		parent.GetTransform().Scale = glm::vec3(1.5f);
		parent.GetTransform().SetRotationEuler({ 0.0f, glm::radians(30.0f), 0.0f });
		Entity box = AddScripted(scene, "Box", script);
		box.GetTransform().Scale = { -0.7f, 1.3f, 0.9f };
		box.GetTransform().Translation = { 0.0f, 0.5f * 1.3f, 0.0f };
		box.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		box.AddComponent<BoxColliderComponent>();
		scene.SetParent(box, parent, false);

		scene.OnRuntimeStart();
		for (int i = 0; i < 1200; i++)
			scene.OnUpdate(Step);
		CHECK(Field(scene, ground, "Begins") == 1);
		CHECK(Field(scene, ground, "Ends") == 0);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Animating a trigger's or a body's scale keeps their overlaps and contacts")
	{
		// The zone and the ground pulse every frame; the ball rests on the ground inside the zone.
		SueviteTest::TempProject project("ScriptPulse");
		const std::string script = project.WriteFile("Assets/Scripts/Pulse.lua", R"(
			local Pulse = {}
			function Pulse:OnCreate() self.Begins = 0; self.Ends = 0; self.Enters = 0; self.Exits = 0; self.Frame = 0 end
			function Pulse:OnUpdate(dt)
				self.Frame = self.Frame + 1
				local s = 1 + 0.05 * (self.Frame % 10)
				if self.Entity.Name == "Zone" then self.Entity.Scale = Vec3(4 * s, 4 * s, 4 * s) end
				if self.Entity.Name == "Ground" then self.Entity.Scale = Vec3(s, 1, s) end
			end
			function Pulse:OnCollisionBegin(other) self.Begins = self.Begins + 1 end
			function Pulse:OnCollisionEnd(other) self.Ends = self.Ends + 1 end
			function Pulse:OnTriggerEnter(other) self.Enters = self.Enters + 1 end
			function Pulse:OnTriggerExit(other) self.Exits = self.Exits + 1 end
			return Pulse
		)");

		Scene scene;
		Entity ground = AddScripted(scene, "Ground", script);
		ground.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
		ground.AddComponent<RigidBodyComponent>();
		ground.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };
		Entity zone = AddScripted(scene, "Zone", script);
		zone.GetTransform().Translation = { 0.0f, 1.0f, 0.0f };
		zone.AddComponent<RigidBodyComponent>().IsTrigger = true;
		zone.AddComponent<BoxColliderComponent>();
		Entity ball = AddScripted(scene, "Ball", script);
		ball.GetTransform().Translation = { 0.0f, 0.5f, 0.0f };
		ball.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		ball.AddComponent<SphereColliderComponent>();

		scene.OnRuntimeStart();
		for (int i = 0; i < 120; i++)
			scene.OnUpdate(Step);
		CHECK(Field(scene, zone, "Enters") == 1);
		CHECK(Field(scene, zone, "Exits") == 0);
		CHECK(Field(scene, ground, "Begins") == 1);
		CHECK(Field(scene, ground, "Ends") == 0);
		CHECK(ball.GetTransform().Translation.y == doctest::Approx(0.5f).epsilon(0.02));
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Editing a mesh's render settings does not rebuild its MeshCollider")
	{
		// A rebuild would end and restart the box's contact with the floor (and re-pose joints) every frame.
		SueviteTest::TempProject project("ScriptMeshRebuild");
		const std::string script = project.WriteFile("Assets/Scripts/Floor.lua", R"(
			local Floor = {}
			function Floor:OnCreate() self.Hits = 0; self.Ends = 0 end
			function Floor:OnUpdate(dt)
				if self.Entity.Name == "Floor" then
					local mesh = self.Entity:GetComponent("Mesh")
					self.Entity:SetComponent("Mesh", { CastShadows = not mesh.CastShadows })
				end
			end
			function Floor:OnCollisionBegin(other) self.Hits = self.Hits + 1 end
			function Floor:OnCollisionEnd(other) self.Ends = self.Ends + 1 end
			return Floor
		)");

		Scene scene;
		Entity floor = AddScripted(scene, "Floor", script);
		floor.GetTransform().Scale = { 20.0f, 1.0f, 20.0f };
		floor.AddComponent<MeshComponent>().Mesh = "builtin://Plane";
		floor.AddComponent<RigidBodyComponent>();
		floor.AddComponent<MeshColliderComponent>();
		Entity box = AddScripted(scene, "Box", script);
		box.GetTransform().Translation = { 0.0f, 1.0f, 0.0f };
		box.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		box.AddComponent<BoxColliderComponent>();

		scene.OnRuntimeStart();
		for (int i = 0; i < 120; i++)
			scene.OnUpdate(Step);
		CHECK(Field(scene, box, "Hits") == 1);
		CHECK(Field(scene, box, "Ends") == 0);
		CHECK(box.GetTransform().Translation.y == doctest::Approx(0.5f).epsilon(0.02));
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Scripts drive joint motors and receive OnJointBreak")
	{
		SueviteTest::TempProject project("ScriptJoints");
		const std::string script = project.WriteFile("Assets/Scripts/Joints.lua", R"(
			local Joints = {}
			function Joints:OnCreate() self.Breaks = 0; self.BrokeWith = "" end
			function Joints:OnUpdate(dt)
				if self.Entity.Name == "Door" then
					self.Entity:SetComponent("Joint", { MotorMode = "Position", MotorTarget = 60 })
					self.Angle = self.Entity:GetJointPosition()
				end
			end
			function Joints:OnJointBreak(other)
				self.Breaks = self.Breaks + 1
				self.BrokeWith = other and other.Name or "world"
			end
			return Joints
		)");

		Scene scene;
		Entity frame = AddScripted(scene, "Frame", script);
		frame.AddComponent<RigidBodyComponent>();
		frame.AddComponent<BoxColliderComponent>();

		Entity door = AddScripted(scene, "Door", script);
		door.GetTransform().Translation = { 2.0f, 0.0f, 0.0f };
		door.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		door.GetComponent<RigidBodyComponent>().GravityFactor = 0.0f;
		door.AddComponent<BoxColliderComponent>();
		door.AddComponent<JointComponent>().ConnectedEntity = frame.GetUUID();

		// Hangs from the frame on a joint too weak for its weight.
		Entity lamp = AddScripted(scene, "Lamp", script);
		lamp.GetTransform().Translation = { -2.0f, 0.0f, 0.0f };
		lamp.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		lamp.AddComponent<SphereColliderComponent>();
		auto& chain = lamp.AddComponent<JointComponent>();
		chain.Type = JointType::Distance;
		chain.ConnectedEntity = frame.GetUUID();
		chain.BreakForce = 1.0f;

		scene.OnRuntimeStart();
		for (int i = 0; i < 180; i++)
			scene.OnUpdate(Step);

		CHECK(Field(scene, door, "Angle").get<double>() == doctest::Approx(60.0).epsilon(0.03));
		CHECK(Field(scene, lamp, "Breaks") == 1);
		CHECK(Field(scene, lamp, "BrokeWith") == "Frame");
		CHECK(Field(scene, frame, "Breaks") == 1);
		CHECK(Field(scene, frame, "BrokeWith") == "Lamp");
		CHECK(Field(scene, door, "Breaks") == 0);
		CHECK_FALSE(lamp.HasComponent<JointComponent>());
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("OnJointBreak reaches a joint entity, the body it moves and the connected entity")
	{
		SueviteTest::TempProject project("ScriptJointEntity");
		const std::string script = project.WriteFile("Assets/Scripts/Listener.lua", R"(
			local Listener = {}
			function Listener:OnCreate() self.Breaks = 0; self.BrokeWith = "" end
			function Listener:OnJointBreak(other)
				self.Breaks = self.Breaks + 1
				self.BrokeWith = other and other.Name or "world"
			end
			return Listener
		)");

		Scene scene;
		Entity hook = AddScripted(scene, "Hook", script);
		hook.GetTransform().Translation = { 0.0f, 2.0f, 0.0f };
		hook.AddComponent<RigidBodyComponent>();
		hook.AddComponent<BoxColliderComponent>();
		Entity lamp = AddScripted(scene, "Lamp", script);
		lamp.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		lamp.AddComponent<SphereColliderComponent>();
		// The lamp's joint lives on a child entity; it is too weak for the lamp's weight.
		Entity chain = AddScripted(scene, "Chain", script);
		scene.SetParent(chain, lamp);
		auto& joint = chain.AddComponent<JointComponent>();
		joint.Type = JointType::Point;
		joint.BodyEntity = lamp.GetUUID();
		joint.ConnectedEntity = hook.GetUUID();
		joint.BreakForce = 1.0f;

		scene.OnRuntimeStart();
		CHECK(scene.GetPhysicsWorld()->HasJoint(chain));
		for (int i = 0; i < 30; i++)
			scene.OnUpdate(Step);

		CHECK_FALSE(chain.HasComponent<JointComponent>());
		CHECK(Field(scene, lamp, "Breaks") == 1);
		CHECK(Field(scene, lamp, "BrokeWith") == "Hook");
		CHECK(Field(scene, hook, "Breaks") == 1);
		CHECK(Field(scene, hook, "BrokeWith") == "Lamp");
		CHECK(Field(scene, chain, "Breaks") == 1);
		CHECK(Field(scene, chain, "BrokeWith") == "Hook");
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("A joint entity that is also the connected body gets OnJointBreak once")
	{
		// Regression: the hook held a joint moving the lamp and connected to itself, and was notified twice
		// (the second time with itself as the other entity).
		SueviteTest::TempProject project("ScriptJointHolderConnected");
		const std::string script = project.WriteFile("Assets/Scripts/Listener.lua", R"(
			local Listener = {}
			function Listener:OnCreate() self.Breaks = 0; self.BrokeWith = "" end
			function Listener:OnJointBreak(other)
				self.Breaks = self.Breaks + 1
				self.BrokeWith = other and other.Name or "world"
			end
			return Listener
		)");

		Scene scene;
		Entity hook = AddScripted(scene, "Hook", script);
		hook.GetTransform().Translation = { 0.0f, 2.0f, 0.0f };
		hook.AddComponent<RigidBodyComponent>();
		hook.AddComponent<BoxColliderComponent>();
		Entity lamp = AddScripted(scene, "Lamp", script);
		lamp.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		lamp.AddComponent<SphereColliderComponent>();
		auto& joint = hook.AddComponent<JointComponent>();
		joint.Type = JointType::Point;
		joint.BodyEntity = lamp.GetUUID();
		joint.ConnectedEntity = hook.GetUUID();
		joint.BreakForce = 1.0f;

		scene.OnRuntimeStart();
		CHECK(scene.GetPhysicsWorld()->HasJoint(hook));
		for (int i = 0; i < 30; i++)
			scene.OnUpdate(Step);

		CHECK_FALSE(hook.HasComponent<JointComponent>());
		CHECK(Field(scene, hook, "Breaks") == 1);
		CHECK(Field(scene, hook, "BrokeWith") == "Lamp");
		CHECK(Field(scene, lamp, "Breaks") == 1);
		CHECK(Field(scene, lamp, "BrokeWith") == "Hook");
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("OnJointBreak may destroy the other entity during the same step")
	{
		SueviteTest::TempProject project("ScriptJointDestroy");
		const std::string script = project.WriteFile("Assets/Scripts/Breaker.lua", R"(
			local Breaker = {}
			function Breaker:OnCreate() self.Breaks = 0; self.Built = self.Entity:HasJoint() end
			function Breaker:OnJointBreak(other)
				self.Breaks = self.Breaks + 1
				-- Destroy the hook and take down the other weight's joint before its own break is handled.
				if other then other:Destroy() end
				for _, name in ipairs({ "Left", "Right" }) do
					local weight = Scene.FindEntityByName(name)
					if weight ~= self.Entity and weight:HasComponent("Joint") then weight:RemoveComponent("Joint") end
				end
			end
			return Breaker
		)");

		Scene scene;
		Entity hook = scene.CreateEntity("Hook");
		const UUID hookID = hook.GetUUID();
		hook.GetTransform().Translation = { 0.0f, 2.0f, 0.0f };
		hook.AddComponent<RigidBodyComponent>();
		hook.AddComponent<BoxColliderComponent>();
		// Two weights hang from the hook on weak joints that both break in the first step.
		auto hang = [&](const char* name, float x) {
			Entity weight = AddScripted(scene, name, script);
			weight.GetTransform().Translation = { x, 0.0f, 0.0f };
			weight.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
			weight.AddComponent<SphereColliderComponent>();
			auto& joint = weight.AddComponent<JointComponent>();
			joint.Type = JointType::Point;
			joint.ConnectedEntity = hook.GetUUID();
			joint.BreakForce = 1.0f;
			return weight;
		};
		Entity left = hang("Left", -1.0f);
		Entity right = hang("Right", 1.0f);

		scene.OnRuntimeStart();
		CHECK(Field(scene, left, "Built") == true);
		for (int i = 0; i < 30; i++)
			scene.OnUpdate(Step);

		CHECK_FALSE(scene.GetEntityByUUID(hookID));
		// Whichever breaks first removes the other joint before that one's break is handled.
		CHECK(Field(scene, left, "Breaks").get<int>() + Field(scene, right, "Breaks").get<int>() == 1);
		CHECK_FALSE(left.HasComponent<JointComponent>());
		CHECK_FALSE(right.HasComponent<JointComponent>());
		CHECK_FALSE(scene.GetPhysicsWorld()->HasJoint(right));
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Entity:IsSleeping reports sleeping bodies, awake ones and nil without a body")
	{
		SueviteTest::TempProject project("ScriptSleep");
		const std::string script = project.WriteFile("Assets/Scripts/Watcher.lua", R"(
			local Watcher = {}
			function Watcher:OnUpdate(dt)
				self.Resting = Scene.FindEntityByName("Resting"):IsSleeping()
				self.Awake = Scene.FindEntityByName("Awake"):IsSleeping()
				self.Floor = Scene.FindEntityByName("Floor"):IsSleeping()
				self.NoBody = self.Entity:IsSleeping() == nil
				if self.Resting and not self.Woken then
					-- A velocity wakes it.
					Scene.FindEntityByName("Resting"):SetLinearVelocity(Vec3(1, 0, 0))
					self.Woken = true
					self.AfterWake = Scene.FindEntityByName("Resting"):IsSleeping()
				end
			end
			return Watcher
		)");

		Scene scene;
		Entity floor = scene.CreateEntity("Floor");
		floor.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
		floor.AddComponent<RigidBodyComponent>();
		floor.AddComponent<BoxColliderComponent>().HalfExtents = { 100.0f, 0.5f, 100.0f };
		for (const auto& [name, allowSleeping, x] : { std::tuple{ "Resting", true, -2.0f }, std::tuple{ "Awake", false, 2.0f } })
		{
			Entity box = scene.CreateEntity(name);
			box.GetTransform().Translation = { x, 0.5f, 0.0f };
			auto& rigidBody = box.AddComponent<RigidBodyComponent>();
			rigidBody.Type = RigidBodyType::Dynamic;
			rigidBody.AllowSleeping = allowSleeping;
			box.AddComponent<BoxColliderComponent>();
		}
		Entity watcher = AddScripted(scene, "Watcher", script);

		scene.OnRuntimeStart();
		// Half a second at rest puts a body to sleep.
		for (int i = 0; i < 90; i++)
			scene.OnUpdate(Step);
		CHECK(Field(scene, watcher, "Woken") == true);
		CHECK(Field(scene, watcher, "AfterWake") == false);
		CHECK(Field(scene, watcher, "Awake") == false);
		CHECK(Field(scene, watcher, "Floor") == false);
		CHECK(Field(scene, watcher, "NoBody") == true);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Scripts read injected input, apply physics and request quit")
	{
		SueviteTest::TempProject project("ScriptInput");
		const std::string script = project.WriteFile("Assets/Scripts/Mover.lua", R"(
			local Mover = {}
			Mover.Properties = { Speed = 4.0 }
			function Mover:OnUpdate(dt)
				if Input.IsKeyDown("Right") then
					self.Entity:SetLinearVelocity(Vec3(self.Speed, 0, 0))
				end
				if Input.IsKeyPressed("Escape") then Game.Quit() end
				local hit = Physics.Raycast(self.Entity.WorldPosition, Vec3(0, -1, 0), 10, self.Entity)
				self.Grounded = hit ~= nil and hit.Entity.Name == "Floor"
			end
			return Mover
		)");

		Scene scene;
		Entity floor = scene.CreateEntity("Floor");
		floor.GetTransform().Translation = { 0.0f, -1.0f, 0.0f };
		floor.AddComponent<RigidBodyComponent>();
		floor.AddComponent<BoxColliderComponent>().HalfExtents = { 100.0f, 0.5f, 100.0f };

		Entity mover = AddScripted(scene, "Mover", script);
		auto& body = mover.AddComponent<RigidBodyComponent>();
		body.Type = RigidBodyType::Dynamic;
		body.GravityFactor = 0.0f;
		body.LinearDamping = 0.0f;
		mover.AddComponent<SphereColliderComponent>();

		Input::Reset();
		scene.OnRuntimeStart();
		Input::SetKeyState(KeyCode::Right, true);
		for (int i = 0; i < 60; i++)
		{
			scene.OnUpdate(Step);
			Input::EndFrame();
		}
		Input::SetKeyState(KeyCode::Right, false);
		CHECK(mover.GetTransform().Translation.x == doctest::Approx(4.0f).epsilon(0.05));
		CHECK(Field(scene, mover, "Grounded") == true);
		CHECK_FALSE(scene.IsQuitRequested());

		Input::SetKeyState(KeyCode::Escape, true);
		scene.OnUpdate(Step);
		CHECK(scene.IsQuitRequested());
		Input::Reset();
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Lua physics queries take layers, ignore and trigger options and return all hits")
	{
		SueviteTest::TempProject project("ScriptQueries");
		const std::string script = project.WriteFile("Assets/Scripts/Probe.lua", R"(
			local Probe = {}
			local function fails(pattern, ...)
				local ok, err = pcall(...)
				return not ok and string.find(tostring(err), pattern, 1, true) ~= nil
			end
			function Probe:OnCreate()
				local top, down = Vec3(0, 10, 0), Vec3(0, -1, 0)
				local hit = Physics.Raycast(top, down, 100)
				self.Closest = hit.Entity.Name
				self.IgnoreEntity = Physics.Raycast(top, down, 100, hit.Entity).Entity.Name
				self.IgnoreOption = Physics.Raycast(top, down, 100, { Ignore = hit.Entity }).Entity.Name
				self.DefaultLayer = Physics.Raycast(top, down, 100, { Layers = { "Default" } }).Entity.Name
				local all = Physics.Raycast(top, down, 100, { All = true, IncludeTriggers = true })
				self.AllCount = #all
				self.AllFirst = all[1].Entity.Name
				self.NoHits = #Physics.Raycast(top, Vec3(0, 1, 0), 100, { All = true })
				self.Miss = Physics.Raycast(top, Vec3(0, 1, 0), 100) == nil
				self.Sphere = Physics.SphereCast(top, 0.5, down, 100).Distance
				self.SphereAll = #Physics.SphereCast(top, 0.5, down, 100, { All = true })
				self.Box = Physics.BoxCast(top, Vec3(1, 0.1, 0.1), Quat.AngleAxis(math.rad(90), Vec3(0, 0, 1)), down, 100).Distance
				self.Overlap = #Physics.OverlapSphere(Vec3(0, 0, 0), 3)
				self.OverlapEnemy = Physics.OverlapBox(Vec3(0, 2, 0), Vec3(0.2, 0.2, 0.2), Quat.Identity(), { Layers = { "Enemy" } })[1].Name
				self.OverlapTrigger = #Physics.OverlapSphere(Vec3(0, 5, 0), 0.1, { IncludeTriggers = true })
				self.Layers = table.concat(Physics.GetLayers(), ",")
				self.BadLayer = fails("unknown physics layer 'Nope'", Physics.Raycast, top, down, 100, { Layers = { "Nope" } })
				self.BadOption = fails("unknown query option 'Layer'", Physics.Raycast, top, down, 100, { Layer = { "Enemy" } })
				self.BadType = fails("must be a boolean", Physics.Raycast, top, down, 100, { All = 1 })
				self.BadOptions = fails("must be an Entity or a table", Physics.Raycast, top, down, 100, 5)
				self.OverlapAll = fails("only applies to casts", Physics.OverlapSphere, top, 1, { All = true })
				self.EmptyLayers = fails("non-empty table", Physics.Raycast, top, down, 100, { Layers = {} })
				self.ArrayOptions = fails("named keys", Physics.Raycast, top, down, 100, { hit.Entity })
				self.ZeroDirection = fails("Raycast: direction must not be zero", Physics.Raycast, top, Vec3(0, 0, 0), 100)
				self.NegativeDistance = fails("SphereCast: maxDistance must be a positive number", Physics.SphereCast, top, 1, down, -1)
				self.ZeroRadius = fails("OverlapSphere: radius must be a positive number", Physics.OverlapSphere, top, 0)
				self.NanOrigin = fails("SphereCast: origin must be finite", Physics.SphereCast, Vec3(0 / 0, 0, 0), 1, down, 10)
				self.FlatBox = fails("BoxCast: halfExtents must be positive", Physics.BoxCast, top, Vec3(1, 0, 1), Quat.Identity(), down, 10)
				self.ZeroRotation = fails("OverlapBox: rotation must be a non-zero quaternion", Physics.OverlapBox, top, Vec3(1, 1, 1), Quat(0, 0, 0, 0))
			end
			return Probe
		)");

		PhysicsLayers layers;
		std::string error;
		REQUIRE(layers.Add("Enemy", error));
		Scene scene;
		scene.SetPhysicsLayers(layers);
		auto addBox = [&scene](const char* name, const glm::vec3& position, const glm::vec3& halfExtents) {
			Entity entity = scene.CreateEntity(name);
			entity.GetTransform().Translation = position;
			entity.AddComponent<RigidBodyComponent>();
			entity.AddComponent<BoxColliderComponent>().HalfExtents = halfExtents;
			return entity;
		};
		addBox("Floor", { 0.0f, -0.5f, 0.0f }, { 50.0f, 0.5f, 50.0f });
		addBox("Enemy", { 0.0f, 2.0f, 0.0f }, glm::vec3(0.5f)).GetComponent<RigidBodyComponent>().Layer = "Enemy";
		addBox("Zone", { 0.0f, 5.0f, 0.0f }, glm::vec3(0.5f)).GetComponent<RigidBodyComponent>().IsTrigger = true;
		Entity probe = AddScripted(scene, "Probe", script);

		scene.OnRuntimeStart();
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		CHECK(Field(scene, probe, "Closest") == "Enemy");
		CHECK(Field(scene, probe, "IgnoreEntity") == "Floor");
		CHECK(Field(scene, probe, "IgnoreOption") == "Floor");
		CHECK(Field(scene, probe, "DefaultLayer") == "Floor");
		CHECK(Field(scene, probe, "AllCount") == 3);
		CHECK(Field(scene, probe, "AllFirst") == "Zone");
		CHECK(Field(scene, probe, "NoHits") == 0);
		CHECK(Field(scene, probe, "Miss") == true);
		CHECK(Field(scene, probe, "Sphere").get<double>() == doctest::Approx(7.0).epsilon(0.01));
		CHECK(Field(scene, probe, "SphereAll") == 2);
		CHECK(Field(scene, probe, "Box").get<double>() == doctest::Approx(6.5).epsilon(0.01));
		CHECK(Field(scene, probe, "Overlap") == 2);
		CHECK(Field(scene, probe, "OverlapEnemy") == "Enemy");
		CHECK(Field(scene, probe, "OverlapTrigger") == 1);
		CHECK(Field(scene, probe, "Layers") == "Default,Enemy");
		CHECK(Field(scene, probe, "BadLayer") == true);
		CHECK(Field(scene, probe, "BadOption") == true);
		CHECK(Field(scene, probe, "BadType") == true);
		CHECK(Field(scene, probe, "BadOptions") == true);
		for (const char* check : { "OverlapAll", "EmptyLayers", "ArrayOptions", "ZeroDirection", "NegativeDistance", "ZeroRadius", "NanOrigin", "FlatBox", "ZeroRotation" })
		{
			INFO(check);
			CHECK(Field(scene, probe, check) == true);
		}
		scene.OnRuntimeStop();
	}

	TEST_CASE("Bodies on an ignored layer pair raise no collision or trigger events")
	{
		SueviteTest::TempProject project("IgnoredPairEvents");
		const std::string script = project.WriteFile("Assets/Scripts/Counter.lua", R"(
			local Counter = {}
			function Counter:OnCreate() self.Collisions = 0; self.Triggers = 0 end
			function Counter:OnCollisionBegin(other) self.Collisions = self.Collisions + 1 end
			function Counter:OnTriggerEnter(other) self.Triggers = self.Triggers + 1 end
			return Counter
		)");

		auto fallThrough = [&script](bool ignored) {
			PhysicsLayers layers;
			std::string error;
			REQUIRE(layers.Add("Ghost", error));
			if (ignored)
				layers.SetCollides(0, 1, false);
			Scene scene;
			scene.SetPhysicsLayers(layers);
			Entity zone = scene.CreateEntity("Zone");
			zone.GetTransform().Translation = { 0.0f, 2.0f, 0.0f };
			zone.AddComponent<RigidBodyComponent>().IsTrigger = true;
			zone.AddComponent<BoxColliderComponent>();
			Entity floor = scene.CreateEntity("Floor");
			floor.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
			floor.AddComponent<RigidBodyComponent>();
			floor.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };
			Entity ghost = AddScripted(scene, "Ghost", script);
			ghost.GetTransform().Translation = { 0.0f, 4.0f, 0.0f };
			auto& body = ghost.AddComponent<RigidBodyComponent>();
			body.Type = RigidBodyType::Dynamic;
			body.Layer = "Ghost";
			ghost.AddComponent<SphereColliderComponent>().Radius = 0.25f;

			scene.OnRuntimeStart();
			for (int i = 0; i < 90; i++)
				scene.OnUpdate(Step);
			const auto counts = std::make_pair(Field(scene, ghost, "Collisions").get<int>(), Field(scene, ghost, "Triggers").get<int>());
			CHECK(scene.GetScriptEngine()->GetErrors().empty());
			scene.OnRuntimeStop();
			return counts;
		};
		// The control run shows the same setup does produce both events when the layers collide.
		const auto colliding = fallThrough(false);
		CHECK(colliding.first >= 1);
		CHECK(colliding.second >= 1);
		CHECK(fallThrough(true) == std::make_pair(0, 0));
	}

	TEST_CASE("ExecuteString and property discovery")
	{
		SueviteTest::TempProject project("ScriptConsole");
		const std::string script = project.WriteFile("Assets/Scripts/Props.lua", R"(
			local Props = {}
			Props.Properties = { Health = 100, Name = "Orc", Velocity = Vec3(0, 1, 0), Alive = true }
			return Props
		)");

		std::string error;
		const auto properties = ScriptEngine::LoadScriptProperties(script, error);
		REQUIRE_MESSAGE(properties.has_value(), error);
		CHECK((*properties)["Health"] == 100);
		CHECK((*properties)["Name"] == "Orc");
		CHECK((*properties)["Velocity"] == nlohmann::json({ 0.0, 1.0, 0.0 }));
		CHECK((*properties)["Alive"] == true);

		Scene scene;
		scene.CreateEntity("One");
		scene.OnRuntimeStart();
		std::string result;
		REQUIRE(scene.GetScriptEngine()->ExecuteString("Scene.GetEntityCount() + 41", result));
		CHECK(result == "42");
		REQUIRE(scene.GetScriptEngine()->ExecuteString("local e = Scene.CreateEntity('Two')", result));
		CHECK(scene.GetEntityCount() == 2);
		CHECK_FALSE(scene.GetScriptEngine()->ExecuteString("error('boom')", result));
		CHECK(result.find("boom") != std::string::npos);
		CHECK_FALSE(scene.GetScriptEngine()->ExecuteString("dofile('x.lua')", result));
		scene.OnRuntimeStop();
	}

	// Regression (FuzzLuaJson): JsonToLua(null) returned a nil object without a Lua state, and LuaToJson
	// dereferenced that null state.
	TEST_CASE("JSON values round-trip through Lua, including null")
	{
		sol::state lua;
		const nlohmann::json values[] = { nullptr, true, 42, -7.5, "text", nlohmann::json::array({ 1, 2, 3 }), { { "a", { { "b", nullptr } } } } };
		for (const nlohmann::json& value : values)
		{
			const sol::object object = JsonToLua(lua, value);
			CHECK(object.lua_state() != nullptr);
			const nlohmann::json back = LuaToJson(object);
			if (value.is_object())
				CHECK(back["a"].is_object()); // Lua tables drop nil members, so {"b": null} becomes {}
			else
				CHECK(back == value);
		}
		CHECK(LuaToJson(sol::object()).is_null());
	}

	// Regression: Lua 5.4 seeds math.random from the clock, so two runs of the same game diverged.
	TEST_CASE("Lua math.random gives the same sequence in every play session")
	{
		auto sequence = []() {
			Scene scene;
			scene.OnRuntimeStart();
			std::string result;
			REQUIRE(scene.GetScriptEngine()->ExecuteString("local t = {} for i = 1, 8 do t[i] = math.random(1000) end return table.concat(t, ',') .. ';' .. Math.RandomInt(1, 1000)", result));
			scene.OnRuntimeStop();
			return result;
		};
		const std::string first = sequence();
		CHECK_FALSE(first.empty());
		CHECK(sequence() == first);
	}

	TEST_CASE("Lua's random numbers start from the project seed; math.randomseed() returns to it")
	{
		SueviteTest::TempProject project("LuaRandomSeed");
		REQUIRE(project.IsValid());
		auto draw = [](const char* code) {
			Scene scene;
			scene.OnRuntimeStart();
			std::string result;
			REQUIRE(scene.GetScriptEngine()->ExecuteString(code, result));
			scene.OnRuntimeStop();
			return result;
		};
		const char* sequence = "local t = {} for i = 1, 4 do t[i] = math.random(1000000) end return table.concat(t, ',')";
		const std::string defaultSeed = draw(sequence);
		Project::GetActive()->GetConfig().RandomSeed = 4242;
		const std::string otherSeed = draw(sequence);
		CHECK(otherSeed != defaultSeed);
		CHECK(draw(sequence) == otherSeed);
		// Reseeding without an argument starts the project's sequence again, not the engine default.
		CHECK(draw("math.random(10) math.random(10) math.randomseed() local t = {} for i = 1, 4 do t[i] = math.random(1000000) end return table.concat(t, ',')") == otherSeed);

		// The session keeps its seed when the project's changes mid-session (it applies from the next play).
		Scene scene;
		scene.OnRuntimeStart();
		Project::GetActive()->GetConfig().RandomSeed = 7;
		CHECK(scene.GetRandomSeed() == 4242u);
		std::string result;
		REQUIRE(scene.GetScriptEngine()->ExecuteString(std::string("math.randomseed() ") + sequence, result));
		CHECK(result == otherSeed);
		scene.OnRuntimeStop();
	}

	TEST_CASE("math.randomseed takes integers (or integral floats) and rejects anything else")
	{
		Scene scene;
		scene.OnRuntimeStart();
		ScriptEngine& lua = *scene.GetScriptEngine();
		std::string seeded;
		std::string result;
		REQUIRE(lua.ExecuteString("math.randomseed(12) return math.random(1000000)", seeded));
		REQUIRE(lua.ExecuteString("math.randomseed(12.0) return math.random(1000000)", result));
		CHECK(result == seeded);
		// Seeds are 32-bit: 2^32 + 12 seeds like 12.
		REQUIRE(lua.ExecuteString("math.randomseed(4294967308) return math.random(1000000)", result));
		CHECK(result == seeded);
		// Negative seeds wrap like any other 64-bit integer: -1 seeds like 2^32 - 1.
		std::string wrapped;
		REQUIRE(lua.ExecuteString("math.randomseed(-1) return math.random(1000000)", wrapped));
		REQUIRE(lua.ExecuteString("math.randomseed(4294967295) return math.random(1000000)", result));
		CHECK(result == wrapped);
		for (const char* call : { "math.randomseed(1.5)", "math.randomseed(math.huge)", "math.randomseed(-math.huge)", "math.randomseed(1e300)", "math.randomseed(0/0)", "math.randomseed(2^63)", "Math.Seed(2.5)" })
		{
			INFO(call);
			CHECK_FALSE(lua.ExecuteString(call, result));
			CHECK(result.find("no integer representation") != std::string::npos);
		}
		for (const char* call : { "math.randomseed('12')", "math.randomseed({})", "Math.Seed('x')" })
		{
			INFO(call);
			CHECK_FALSE(lua.ExecuteString(call, result));
			CHECK(result.find("number expected") != std::string::npos);
		}
		// The largest integral float below 2^63 is accepted; Math.Seed takes the same values.
		CHECK(lua.ExecuteString("math.randomseed(2^62)", result));
		REQUIRE(lua.ExecuteString("Math.Seed(12) return math.random(1000000)", result));
		CHECK(result == seeded);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Scripts added at runtime start on the next update; require loads project modules")
	{
		SueviteTest::TempProject project("ScriptRuntimeAdd");
		project.WriteFile("Assets/Scripts/Lib/Util.lua", "return { Double = function(x) return x * 2 end }");
		const std::string script = project.WriteFile("Assets/Scripts/Late.lua", R"(
			local Util = require("Assets.Scripts.Lib.Util")
			local Late = {}
			function Late:OnCreate() self.Value = Util.Double(21) end
			return Late
		)");

		Scene scene;
		scene.OnRuntimeStart();
		Entity entity = AddScripted(scene, "Late", script);
		CHECK_FALSE(scene.GetScriptEngine()->HasInstance(entity));
		scene.OnUpdate(Step);
		CHECK(scene.GetScriptEngine()->HasInstance(entity));
		CHECK(Field(scene, entity, "Value") == 42);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}
}

TEST_SUITE("Gameplay scripting")
{
	TEST_CASE("Timer.After and Timer.Every fire on game time, in creation order, and can be cancelled")
	{
		SueviteTest::TempProject project("ScriptTimers");
		const std::string script = project.WriteFile("Assets/Scripts/Timers.lua", R"(
			local T = {}
			local function record(name) return function() table.insert(Fired, name .. "@" .. Time.GetFrame()) end end
			function T:OnCreate()
				Fired = {}
				self.After = Timer.After(0.5, record("after"))
				self.Every = Timer.Every(0.25, record("every"), 3)
				self.Zero = Timer.After(0, record("zero"))
				local cancelled = Timer.After(0.1, record("cancelled"))
				CancelReturned = cancelled:Cancel()
				CancelAgain = cancelled:Cancel()
				self.SelfCancel = Timer.Every(0.1, function(handle)
					SelfCancelCount = (SelfCancelCount or 0) + 1
					if SelfCancelCount == 2 then handle:Cancel() end
				end)
			end
			function T:OnUpdate()
				-- Created during an update, a zero delay still waits for the next frame.
				if Time.GetFrame() == 2 then Timer.After(0, record("fromUpdate")) end
			end
			return T
		)");

		Scene scene;
		AddScripted(scene, "Timers", script);
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		std::string result;
		// Nothing fires before the first update, even with a zero delay.
		CHECK(SueviteTest::Eval(engine, "#Fired") == "0");
		CHECK(engine.ExecuteString("CancelReturned == true and CancelAgain == false", result));
		CHECK(result == "true");

		for (int i = 0; i < 60; i++)
			scene.OnUpdate(Step);
		CHECK(engine.GetErrors().empty());
		// Update N runs with Time.GetFrame() == N - 1. 0.5 s is update 30; Every fires at 15, 30 and 45 and the
		// earlier-created After runs first at 30.
		CHECK(SueviteTest::Eval(engine, "table.concat(Fired, ' ')") == "zero@0 fromUpdate@3 every@14 after@29 every@29 every@44");
		CHECK(SueviteTest::Eval(engine, "SelfCancelCount") == "2");
		CHECK(SueviteTest::Eval(engine, "local s = Scene.FindEntityByName('Timers'):GetScript() return tostring(s.After:IsActive()) .. tostring(s.Every:IsActive()) .. tostring(s.SelfCancel:IsActive())") == "falsefalsefalse");

		// Bad arguments are errors, not silently ignored timers.
		const std::pair<const char*, const char*> invalid[] = {
			{ "Timer.After(-1, function() end)", "seconds must be a finite number >= 0" },
			{ "Timer.After(0 / 0, function() end)", "seconds must be a finite number >= 0" },
			{ "Timer.After('1', function() end)", "seconds must be a finite number >= 0" },
			{ "Timer.Every(0, function() end)", "seconds must be a finite number > 0" },
			{ "Timer.After(1, 5)", "expected a function, got number" },
			{ "Timer.Every(1, function() end, 0)", "count must be an integer from 1" },
			{ "Timer.Every(1, function() end, 2.5)", "count must be an integer from 1" },
		};
		SueviteTest::CheckLuaErrors(engine, invalid);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Timers stop when the scene pauses; repeating timers skip periods missed in a long frame")
	{
		SueviteTest::TempProject project("ScriptTimerPause");
		Scene scene;
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		std::string result;
		REQUIRE(engine.ExecuteString("Ticks = {} Timer.Every(0.1, function() table.insert(Ticks, Time.GetFrame()) end)", result));
		scene.SetPaused(true);
		for (int i = 0; i < 30; i++)
			scene.OnUpdate(Step);
		CHECK(SueviteTest::Eval(engine, "#Ticks") == "0");
		scene.SetPaused(false);
		// One 0.35 s frame: fires once, and the next period is the next 0.1 s boundary (0.4 s).
		scene.OnUpdate(0.35f);
		scene.OnUpdate(0.04f);
		scene.OnUpdate(0.02f);
		CHECK(SueviteTest::Eval(engine, "table.concat(Ticks, ' ')") == "0 2");
		CHECK(engine.GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Coroutines wait for seconds and frames, start right away and can be stopped")
	{
		SueviteTest::TempProject project("ScriptCoroutines");
		project.WriteFile("Assets/Scripts/Base.lua", R"(
			local Base = {}
			function Base:Describe() return "base" end
			return Base
		)");
		const std::string script = project.WriteFile("Assets/Scripts/Coroutines.lua", R"(
			local Base = require("Assets.Scripts.Base")
			local C = setmetatable({}, { __index = Base })
			function C:OnCreate()
				Trace = {}
				Inherited = self:Describe()
				self.Main = self:StartCoroutine(function(a, b)
					table.insert(Trace, "start " .. a .. b .. "@" .. Time.GetFrame())
					WaitFrames(2)
					table.insert(Trace, "frames@" .. Time.GetFrame())
					Wait(0.5)
					table.insert(Trace, "seconds@" .. Time.GetFrame())
					coroutine.yield()
					table.insert(Trace, "yield@" .. Time.GetFrame())
				end, "x", "y")
				StartedImmediately = #Trace == 1
				DoneActive = self:StartCoroutine(function() end):IsActive()
				self.Loop = self:StartCoroutine(function()
					while true do
						LoopCount = (LoopCount or 0) + 1
						WaitFrames(1)
					end
				end)
				self.Other = self:StartCoroutine(function() while true do Wait(0) end end)
				self.Timer = Timer.Every(0.1, function() end)
				EarlyOk, EarlyError = pcall(function() self:StartCoroutine(function() error("early failure") end) end)
			end
			function C:OnUpdate()
				if Time.GetFrame() == 10 then
					StopReturned = self:StopCoroutine(self.Loop)
				end
				if Time.GetFrame() == 35 then
					self:StopAllCoroutines()
				end
			end
			return C
		)");

		Scene scene;
		AddScripted(scene, "Coroutines", script);
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		std::string result;
		CHECK(SueviteTest::Eval(engine, "tostring(StartedImmediately) .. tostring(DoneActive) .. Inherited") == "truefalsebase");
		REQUIRE(engine.ExecuteString("tostring(EarlyOk) .. ' ' .. EarlyError", result));
		CHECK(result.find("false") == 0);
		CHECK(result.find("early failure") != std::string::npos);

		for (int i = 0; i < 40; i++)
			scene.OnUpdate(Step);
		CHECK(engine.GetErrors().empty());
		REQUIRE(engine.ExecuteString("table.concat(Trace, ' ')", result));
		// WaitFrames(2) from OnCreate resumes on update 2, Wait(0.5) half a second later, a bare yield next frame.
		CHECK(result == "start xy@0 frames@1 seconds@31 yield@32");
		// OnCreate plus updates 1-10 (stopped in update 11's OnUpdate, before coroutines run).
		CHECK(SueviteTest::Eval(engine, "LoopCount") == "11");
		REQUIRE(engine.ExecuteString("local s = Scene.FindEntityByName('Coroutines'):GetScript() return tostring(StopReturned) .. tostring(s.Main:IsActive()) .. tostring(s.Other:IsActive()) .. tostring(s.Timer:IsActive())", result));
		// StopAllCoroutines ends the coroutines but leaves the instance's timers alone.
		CHECK(result == "truefalsefalsetrue");
		scene.OnRuntimeStop();
	}

	TEST_CASE("Wait and WaitFrames only suspend engine coroutines; coroutine errors disable the owner")
	{
		SueviteTest::TempProject project("ScriptCoroutineErrors");
		const std::string script = project.WriteFile("Assets/Scripts/Faulty.lua", R"(
			local F = {}
			function F:OnCreate()
				self.Updates = 0
				self.Ticks = 0
				Timer.Every(0.05, function() self.Ticks = self.Ticks + 1 end)
				self:StartCoroutine(function()
					WaitFrames(3)
					error("late failure")
				end)
			end
			function F:OnUpdate() self.Updates = self.Updates + 1 end
			return F
		)");
		const std::string probe = project.WriteFile("Assets/Scripts/Probe.lua", R"(
			local P = {}
			function P:OnCreate()
				NotAFunction = select(2, pcall(function() self:StartCoroutine(5) end))
				local start = self.StartCoroutine
				NotAnInstance = select(2, pcall(start, {}, function() end))
				self:StartCoroutine(function()
					WrappedOk, WrappedError = pcall(coroutine.wrap(function() Wait(1) end))
					BadSeconds = select(2, pcall(Wait, -1))
					BadFrames = select(2, pcall(WaitFrames, 0))
					FractionFrames = select(2, pcall(WaitFrames, 1.5))
					-- Last: the failing handler belongs to this instance and disables it.
					Events.On("Inside", function() Wait(1) end)
					Events.Emit("Inside")
					WaitFrames(1)
				end)
			end
			return P
		)");

		Scene scene;
		Entity faulty = AddScripted(scene, "Faulty", script);
		AddScripted(scene, "Probe", probe);
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		std::string result;

		CHECK_FALSE(engine.ExecuteString("Wait(1)", result));
		CHECK(result.find("Wait can only be called in a coroutine started with self:StartCoroutine") != std::string::npos);
		CHECK_FALSE(engine.ExecuteString("WaitFrames(1)", result));
		CHECK(result.find("WaitFrames can only be called in a coroutine") != std::string::npos);
		REQUIRE(engine.ExecuteString("tostring(WrappedOk) .. ' ' .. WrappedError", result));
		CHECK(result.find("false") == 0);
		CHECK(result.find("Wait can only be called in a coroutine") != std::string::npos);
		REQUIRE(engine.ExecuteString("BadSeconds .. ' | ' .. BadFrames .. ' | ' .. FractionFrames .. ' | ' .. NotAFunction .. ' | ' .. NotAnInstance", result));
		CHECK(result.find("seconds must be a finite number >= 0") != std::string::npos);
		CHECK(result.find("frames must be an integer >= 1") != std::string::npos);
		CHECK(result.find("StartCoroutine: expected a function, got number") != std::string::npos);
		CHECK(result.find("must be called on a script instance") != std::string::npos);
		// The event handler that tried to wait failed (it ran inside Emit, not as the coroutine itself). It was
		// the probe's own handler, so Emit raised an error in the coroutine, which StartCoroutine passed on to
		// OnCreate.
		REQUIRE(engine.GetErrors().size() == 2);
		CHECK(engine.GetErrors()[0].find("cannot suspend the coroutine here") != std::string::npos);
		CHECK(engine.GetErrors()[0].find("(in a handler of event 'Inside' of 'Probe'") != std::string::npos);
		CHECK(engine.GetErrors()[1].find("a handler of this instance failed") != std::string::npos);
		CHECK(engine.GetErrors()[1].find("(in a coroutine)") != std::string::npos);
		CHECK(engine.GetErrors()[1].find("(in OnCreate)") != std::string::npos);

		for (int i = 0; i < 10; i++)
			scene.OnUpdate(Step);
		REQUIRE(engine.GetErrors().size() == 3);
		CHECK(engine.GetErrors()[2].find("Faulty.lua:9: late failure") != std::string::npos);
		// With the coroutine's traceback and its owner.
		CHECK(engine.GetErrors()[2].find("stack traceback") != std::string::npos);
		CHECK(engine.GetErrors()[2].find("(in a coroutine of 'Faulty'") != std::string::npos);
		// The coroutine failed in update 3, after OnUpdate and the timer (created first): it disabled its
		// instance, so neither ran again.
		CHECK(Field(scene, faulty, "Updates") == 3);
		CHECK(Field(scene, faulty, "Ticks") == 1);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Timers, coroutines and event handlers end with the instance that owns them")
	{
		SueviteTest::TempProject project("ScriptOwnership");
		const std::string owner = project.WriteFile("Assets/Scripts/Owner.lua", R"(
			local O = {}
			function O:OnCreate()
				Counts = Counts or { Timer = 0, Coroutine = 0, Event = 0 }
				self.Timer = Timer.Every(0.05, function() Counts.Timer = Counts.Timer + 1 end)
				self.Coroutine = self:StartCoroutine(function() while true do Counts.Coroutine = Counts.Coroutine + 1 WaitFrames(1) end end)
				self.Handler = Events.On("Ping", function() Counts.Event = Counts.Event + 1 end)
			end
			function O:OnDestroy()
				LateTimer = select(2, pcall(Timer.After, 1, function() end))
				LateHandler = select(2, pcall(Events.On, "Ping", function() end))
				LateCoroutine = select(2, pcall(function() self:StartCoroutine(function() end) end))
				Handles = { self.Timer, self.Coroutine, self.Handler }
			end
			return O
		)");
		const std::string failing = project.WriteFile("Assets/Scripts/FailingUpdate.lua", R"(
			local F = {}
			function F:OnCreate()
				FailingTicks = 0
				Timer.Every(0.02, function() FailingTicks = FailingTicks + 1 end)
				FailingHandler = Events.On("Ping", function() FailingHeard = true end)
			end
			function F:OnUpdate() if Time.GetFrame() == 2 then error("update failure") end end
			return F
		)");
		const std::string faulty = project.WriteFile("Assets/Scripts/FaultyTimer.lua", R"(
			local F = {}
			function F:OnCreate()
				self.Updates = 0
				self.Handler = Events.On("Ping", function() FaultyHeard = (FaultyHeard or 0) + 1 end)
				Timer.After(0.05, function() error("timer failure") end)
			end
			function F:OnUpdate() self.Updates = self.Updates + 1 end
			return F
		)");

		Scene scene;
		Entity entity = AddScripted(scene, "Owner", owner);
		Entity broken = AddScripted(scene, "Faulty", faulty);
		AddScripted(scene, "Failing", failing);
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		std::string result;
		// Session-owned (console) tasks survive the instance.
		REQUIRE(engine.ExecuteString("SessionTicks = 0 Timer.Every(0.05, function() SessionTicks = SessionTicks + 1 end)", result));
		for (int i = 0; i < 6; i++)
			scene.OnUpdate(Step);
		REQUIRE(engine.ExecuteString("Events.Emit('Ping')", result));
		// In update 3 the failing instance raised an error in OnUpdate, then the faulty one in its timer: both
		// lost their handlers, and the failing one's timer (which ticked in update 2) never ran again.
		CHECK(result == "1");
		REQUIRE(engine.GetErrors().size() == 2);
		CHECK(engine.GetErrors()[0].find("FailingUpdate.lua:8: update failure") != std::string::npos);
		CHECK(engine.GetErrors()[1].find("FaultyTimer.lua:6: timer failure") != std::string::npos);
		CHECK(engine.GetErrors()[1].find("(in a timer of 'Faulty'") != std::string::npos);
		// Released right away, not just skipped: the handle reports it.
		CHECK(SueviteTest::Eval(engine, "FailingTicks .. tostring(FailingHeard) .. tostring(FailingHandler:IsActive())") == "1nilfalse");
		// The timer was due in update 3, after that update's OnUpdate.
		CHECK(Field(scene, broken, "Updates") == 3);

		scene.DestroyEntity(entity);
		REQUIRE(engine.ExecuteString("Counts.Timer .. ' ' .. Counts.Coroutine .. ' ' .. Counts.Event .. ' ' .. SessionTicks", result));
		const std::string before = result;
		REQUIRE(engine.ExecuteString("LateTimer .. ' | ' .. LateHandler .. ' | ' .. LateCoroutine", result));
		CHECK(result.find("Timer.After: the calling script instance is being destroyed or has failed") != std::string::npos);
		CHECK(result.find("Events.On: the calling script instance is being destroyed") != std::string::npos);
		CHECK(result.find("StartCoroutine: this instance is being destroyed or has failed") != std::string::npos);
		CHECK(SueviteTest::Eval(engine, "tostring(Handles[1]:IsActive()) .. tostring(Handles[2]:IsActive()) .. tostring(Handles[3]:IsActive())") == "falsefalsefalse");

		for (int i = 0; i < 12; i++)
			scene.OnUpdate(Step);
		CHECK(SueviteTest::Eval(engine, "Events.Emit('Ping')") == "0");
		REQUIRE(engine.ExecuteString("Counts.Timer .. ' ' .. Counts.Coroutine .. ' ' .. Counts.Event", result));
		CHECK(before.find(result) == 0);
		CHECK(SueviteTest::Eval(engine, "SessionTicks") == "6");

		// Play stopping ends the session's own tasks too.
		REQUIRE(engine.ExecuteString("SessionHandle = Timer.After(1, function() end) SessionEvent = Events.On('X', function() end)", result));
		engine.Stop();
		CHECK(SueviteTest::Eval(engine, "tostring(SessionHandle:IsActive()) .. tostring(SessionEvent:IsActive())") == "falsefalse");
		scene.OnRuntimeStop();
	}

	TEST_CASE("Events reach their handlers in subscription order with every argument")
	{
		SueviteTest::TempProject project("ScriptEvents");
		const std::string listener = project.WriteFile("Assets/Scripts/Listener.lua", R"(
			local L = {}
			function L:OnCreate()
				Events.On("Hit", function(...) table.insert(Received, "listener:" .. select("#", ...)) end)
				Events.On("Hit2", function() table.insert(Received2, "listener") end)
			end
			return L
		)");
		const std::string doomed = project.WriteFile("Assets/Scripts/Doomed.lua", R"(
			local D = {}
			function D:OnCreate()
				Events.On("Hit", function() table.insert(Received, "doomed") end)
				Events.On("Hit2", function() table.insert(Received2, "doomed") end)
			end
			return D
		)");

		const std::string killer = project.WriteFile("Assets/Scripts/Killer.lua", R"(
			local K = {}
			function K:OnUpdate()
				if Killed then return end
				Killed = true
				Received2 = {}
				Scene.FindEntityByName("Doomed"):Destroy()
				-- Destruction waits for the end of the update, but the doomed owner hears nothing more.
				KilledEmit = Events.Emit("Hit2")
			end
			return K
		)");

		Scene scene;
		AddScripted(scene, "Listener", listener);
		const UUID doomedID = AddScripted(scene, "Doomed", doomed).GetUUID();
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		std::string result;
		REQUIRE(engine.ExecuteString(R"(
			Received = Received or {}
			local a, c
			a = Events.On("Hit", function(x, y) table.insert(Received, "a" .. x .. y) end)
			Once = Events.Once("Hit", function(x) table.insert(Received, "once" .. x) end)
			Events.On("Hit", function()
				table.insert(Received, "b")
				Events.On("Hit", function() table.insert(Received, "late") end)
				a:Cancel()
				c:Cancel()
			end)
			c = Events.On("Hit", function() table.insert(Received, "c") end)
			First = Events.Emit("Hit", 1, 2)
			Second = Events.Emit("Hit", 3, 4)
		)",
									 result));
		REQUIRE(engine.ExecuteString("table.concat(Received, ' ') .. ' | ' .. First .. ' ' .. Second .. ' ' .. tostring(Once:IsActive())", result));
		// Handlers added during an emit wait for the next one; c, cancelled by b before its turn, never runs (a,
		// cancelled after its turn, ran once).
		CHECK(result == "listener:2 doomed a12 once1 b listener:2 doomed b late | 5 4 false");
		CHECK(engine.GetErrors().empty());

		// An owner about to be destroyed hears nothing; once it is gone, it has no handlers left.
		AddScripted(scene, "Killer", killer);
		scene.OnUpdate(Step);
		CHECK_FALSE(scene.GetEntityByUUID(doomedID));
		CHECK(SueviteTest::Eval(engine, "KilledEmit .. ' ' .. table.concat(Received2, ' ')") == "1 listener");
		CHECK(SueviteTest::Eval(engine, "Received = {} return Events.Emit('Hit', nil, 'x')") == "4");
		CHECK(SueviteTest::Eval(engine, "table.concat(Received, ' ')") == "listener:2 b late late");
		CHECK(SueviteTest::Eval(engine, "Events.Emit('Nobody')") == "0");

		// Emit works from inside a coroutine (the handler runs on the coroutine's thread).
		REQUIRE(engine.ExecuteString("Events.On('Co', function(v) CoValue = v end)", result));
		REQUIRE(engine.ExecuteString("Scene.FindEntityByName('Listener'):GetScript():StartCoroutine(function() Events.Emit('Co', 'from coroutine') end)", result));
		CHECK(SueviteTest::Eval(engine, "CoValue") == "from coroutine");

		// Endless recursion is stopped at MaxEmitDepth and reported once.
		REQUIRE(engine.ExecuteString("Events.On('Loop', function() Events.Emit('Loop') end)", result));
		REQUIRE(engine.ExecuteString("Events.Emit('Loop')", result));
		REQUIRE(engine.GetErrors().size() == 1);
		CHECK(engine.GetErrors()[0].find("nested more than 32 levels") != std::string::npos);
		// The depth unwound, and the failing session handler was unsubscribed.
		CHECK(SueviteTest::Eval(engine, "Events.On('After', function() end) return Events.Emit('After') .. ' ' .. Events.Emit('Loop')") == "1 0");

		const std::pair<const char*, const char*> invalid[] = {
			{ "Events.On('', function() end)", "Events.On: the event name must be a non-empty string" },
			{ "Events.On(5, function() end)", "Events.On: the event name must be a non-empty string" },
			{ "Events.Once('x', 'nope')", "Events.Once: expected a function, got string" },
			{ "Events.Emit()", "Events.Emit: the event name must be a non-empty string" },
		};
		SueviteTest::CheckLuaErrors(engine, invalid);
		scene.OnRuntimeStop();
	}

	TEST_CASE("An error in an event handler disables only its owner")
	{
		SueviteTest::TempProject project("ScriptEventErrors");
		const std::string faulty = project.WriteFile("Assets/Scripts/Faulty.lua", R"(
			local F = {}
			function F:OnCreate()
				self.Updates = 0
				Events.On("Go", function() error("handler failure") end)
				Events.On("Go", function() SecondHeard = true end)
				Events.On("Other", function() OtherHeard = true end)
			end
			function F:OnUpdate() self.Updates = self.Updates + 1 end
			return F
		)");
		const std::string selfEmitter = project.WriteFile("Assets/Scripts/SelfEmitter.lua", R"(
			local S = {}
			function S:OnCreate() Events.On("Mine", function() error("own failure") end) end
			function S:OnUpdate()
				if SelfEmitOk == nil then
					-- Emit raises: this instance's own handler failed and disabled it (pcall catches it here).
					SelfEmitOk, SelfEmitError = pcall(Events.Emit, "Mine")
					AfterEmit = true
				end
			end
			return S
		)");
		Scene scene;
		Entity entity = AddScripted(scene, "Faulty", faulty);
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		std::string result;
		REQUIRE(engine.ExecuteString("Events.On('Go', function() SessionHeard = true end)", result));
		REQUIRE(engine.ExecuteString("Events.Emit('Go')", result));
		// The failing handler and the session's ran; the faulty instance's second handler was removed when its
		// owner failed, and the error did not reach the emitter.
		CHECK(result == "2");
		REQUIRE(engine.GetErrors().size() == 1);
		CHECK(engine.GetErrors()[0].find("Faulty.lua:5: handler failure") != std::string::npos);
		CHECK(engine.GetErrors()[0].find("(in a handler of event 'Go' of 'Faulty'") != std::string::npos);
		CHECK(SueviteTest::Eval(engine, "tostring(SessionHeard) .. ' ' .. tostring(SecondHeard) .. ' ' .. Events.Emit('Other')") == "true nil 0");
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Updates") == 0);

		// A failing handler of the session is unsubscribed (it would fail on every emit).
		CHECK(SueviteTest::Eval(engine, "Events.On('Bad', function() error('session failure') end) return Events.Emit('Bad') .. ' ' .. Events.Emit('Bad')") == "1 0");
		REQUIRE(engine.GetErrors().size() == 2);
		CHECK(engine.GetErrors()[1].find("(in a handler of event 'Bad' of the play session)") != std::string::npos);

		// A handler that destroys the emitter (or another instance's failing handler) is no failure of the emitter.
		const std::string bullet = project.WriteFile("Assets/Scripts/Bullet.lua", R"(
			local B = {}
			function B:OnUpdate()
				if not BulletEmitted then
					BulletEmitted = true
					HitCount = Events.Emit("Hit", self.Entity)
					BulletContinued = true
				end
			end
			return B
		)");
		REQUIRE(SueviteTest::Eval(engine, "Events.On('Hit', function(bullet) bullet:Destroy() end) Events.On('Hit', function() error('another instance') end)") == "");
		const size_t errorsBefore = engine.GetErrors().size();
		AddScripted(scene, "Bullet", bullet);
		scene.OnUpdate(Step);
		CHECK(SueviteTest::Eval(engine, "HitCount .. ' ' .. tostring(BulletContinued)") == "2 true");
		CHECK_FALSE(scene.FindEntityByName("Bullet"));
		// Only the failing session handler's error.
		REQUIRE(engine.GetErrors().size() == errorsBefore + 1);
		CHECK(engine.GetErrors().back().find("another instance") != std::string::npos);

		// An instance whose own handler fails while it emits does not carry on as if nothing happened.
		AddScripted(scene, "SelfEmitter", selfEmitter);
		scene.OnUpdate(Step);
		CHECK(SueviteTest::Eval(engine, "tostring(SelfEmitOk) .. ' ' .. tostring(AfterEmit)") == "false true");
		CHECK(SueviteTest::Eval(engine, "SelfEmitError").find("a handler of this instance failed") != std::string::npos);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Storage keeps values across play sessions in the user data directory")
	{
		SueviteTest::TempProject project("ScriptStorage");
		std::string error;
		const auto savePath = SaveData::GetDefaultPath("ScriptStorage", error);
		REQUIRE_MESSAGE(savePath.has_value(), error);
		std::filesystem::remove_all(savePath->parent_path());

		std::string result;
		{
			Scene scene;
			scene.OnRuntimeStart();
			ScriptEngine& engine = *scene.GetScriptEngine();
			CHECK(SueviteTest::Eval(engine, "Storage.Get('Missing', 7) == 7 and Storage.Get('Missing') == nil and not Storage.Has('Missing')") == "true");
			REQUIRE(engine.ExecuteString(R"(
				Storage.Set("Score", 42)
				Storage.Set("Name", "Ada")
				Storage.Set("Position", Vec3(1, 2, 3))
				Storage.Set("Progress", { Level = 3, Flags = { true, false } })
				Storage.Set("Temporary", 1)
				Storage.Set("Temporary", nil)
				Storage.Set("Doomed", 1)
				DeleteReturned = tostring(Storage.Delete("Doomed")) .. tostring(Storage.Delete("Doomed"))
			)",
										 result));
			CHECK(SueviteTest::Eval(engine, "table.concat(Storage.GetKeys(), ',') .. ' ' .. DeleteReturned") == "Name,Position,Progress,Score truefalse");
			CHECK_FALSE(std::filesystem::exists(*savePath));
			CHECK(SueviteTest::Eval(engine, "local ok, err = Storage.Save() return tostring(ok) .. tostring(err)") == "truenil");
			CHECK(std::filesystem::exists(*savePath));

			const std::pair<const char*, const char*> invalid[] = {
				{ "Storage.Set('', 1)", "Storage.Set: the key must be a non-empty string" },
				{ "Storage.Get(5)", "Storage.Get: the key must be a non-empty string" },
				{ "Storage.Set('Fn', function() end)", "Storage.Set('Fn'):" },
				// What Save could not write back exactly is refused up front.
				{ "Storage.Set('N', 0 / 0)", "Storage.Set('N'): numbers must be finite" },
				{ "Storage.Set('N', math.huge)", "numbers must be finite" },
				{ "Storage.Set('N', { 1, { -math.huge } })", "numbers must be finite" },
				{ "Storage.Set('S', 'a\\255b')", "Storage.Set('S'): strings must be valid UTF-8 text" },
				{ "Storage.Set('T', { ['\\255'] = 1 })", "strings must be valid UTF-8 text" },
				{ "Storage.Set('\\255', 1)", "strings must be valid UTF-8 text" },
			};
			SueviteTest::CheckLuaErrors(engine, invalid);
			// Unsaved changes are dropped by Load (and when play stops).
			CHECK(SueviteTest::Eval(engine, "Storage.Set('Score', 1) Storage.Load() return Storage.Get('Score')") == "42");
			REQUIRE(engine.ExecuteString("Storage.Set('Unsaved', true)", result));
			CHECK(engine.GetErrors().empty());
			scene.OnRuntimeStop();
		}
		{
			Scene scene;
			scene.OnRuntimeStart();
			ScriptEngine& engine = *scene.GetScriptEngine();
			REQUIRE(engine.ExecuteString(R"(
				local p = Storage.Get("Position")
				local progress = Storage.Get("Progress")
				return Storage.Get("Score") .. Storage.Get("Name") .. p[1] .. p[2] .. p[3] .. progress.Level .. tostring(progress.Flags[2]) .. tostring(Storage.Has("Unsaved"))
			)",
										 result));
			CHECK(result == "42Ada1.02.03.03falsefalse");
			scene.OnRuntimeStop();
		}

		// A corrupt file is reported, kept aside, and the game continues with empty data.
		REQUIRE(FileSystem::WriteTextFile(*savePath, "not json"));
		{
			Scene scene;
			scene.OnRuntimeStart();
			ScriptEngine& engine = *scene.GetScriptEngine();
			CHECK(SueviteTest::Eval(engine, "Storage.Get('Score') == nil") == "true");
			REQUIRE(engine.GetErrors().size() == 1);
			CHECK(engine.GetErrors()[0].find("unreadable") != std::string::npos);
			CHECK(std::filesystem::exists(savePath->parent_path() / "SaveData.corrupt.json"));
			scene.OnRuntimeStop();
		}
		std::filesystem::remove_all(savePath->parent_path());
	}

	TEST_CASE("Storage needs an active project and gameplay functions need a running scene")
	{
		Scene scene;
		scene.OnRuntimeStart();
		std::string result;
		CHECK_FALSE(scene.GetScriptEngine()->ExecuteString("Storage.Get('Score')", result));
		CHECK(result.find("Storage needs an active project") != std::string::npos);
		scene.OnRuntimeStop();

		// Script files load without a scene (property discovery): calling these at load time is an error.
		SueviteTest::TempProject project("ScriptGameplayNoScene");
		const std::pair<const char*, const char*> scripts[] = {
			{ "Assets/Scripts/A.lua", "Timer.After(1, function() end) return {}" },
			{ "Assets/Scripts/B.lua", "Events.Emit('x') return {}" },
			{ "Assets/Scripts/C.lua", "Storage.Get('x') return {}" },
			{ "Assets/Scripts/D.lua", "Scene.Load('Assets/Scenes/A.bscene') return {}" },
		};
		for (const auto& [path, code] : scripts)
		{
			project.WriteFile(path, code);
			std::string error;
			CHECK_FALSE(ScriptEngine::LoadScriptProperties(path, error));
			CHECK_MESSAGE(error.find("only available while the scene is running") != std::string::npos, path, " -> ", error);
		}
	}

	TEST_CASE("Coroutines nest, stop themselves and take many arguments")
	{
		SueviteTest::TempProject project("ScriptCoroutineNesting");
		const std::string script = project.WriteFile("Assets/Scripts/Nesting.lua", R"(
			local N = {}
			function N:OnCreate()
				Trace = {}
				-- The inner coroutine's Wait must not leak into the outer one's schedule.
				self:StartCoroutine(function()
					self:StartCoroutine(function()
						Wait(0.2)
						table.insert(Trace, "inner@" .. Time.GetFrame())
					end)
					WaitFrames(1)
					table.insert(Trace, "outer@" .. Time.GetFrame())
				end)
				local args = {}
				for i = 1, 200 do args[i] = i end
				self:StartCoroutine(function(...) ArgCount, ArgLast = select("#", ...), select(200, ...) end, table.unpack(args))
			end
			return N
		)");
		const std::string stopper = project.WriteFile("Assets/Scripts/Stopper.lua", R"(
			local S = {}
			function S:OnCreate()
				self.Timer = Timer.Every(1, function() end)
				self:StartCoroutine(function()
					WaitFrames(1)
					self:StopAllCoroutines()
					Reached = true
					WaitFrames(1)
					After = true
				end)
				self.Handle = self:StartCoroutine(function()
					WaitFrames(1)
					self.Handle:Cancel()
					ReachedSelf = true
					WaitFrames(1)
					AfterSelf = true
				end)
				-- Stopped by the first coroutine's StopAllCoroutines before it ever resumes.
				self.Other = self:StartCoroutine(function() WaitFrames(5) OtherRan = true end)
				StopTimer = select(2, pcall(function() return self:StopCoroutine(self.Timer) end))
				-- A coroutine that already finished is simply not stopped.
				StopFinished = self:StopCoroutine(self:StartCoroutine(function() end))
			end
			return S
		)");

		Scene scene;
		AddScripted(scene, "Nesting", script);
		Entity stopperEntity = AddScripted(scene, "Stopper", stopper);
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		CHECK(SueviteTest::Eval(engine, "ArgCount .. ' ' .. ArgLast .. ' ' .. tostring(StopFinished)") == "200 200 false");
		CHECK(SueviteTest::Eval(engine, "StopTimer").find("StopCoroutine: the handle is a timer or another instance's coroutine") != std::string::npos);
		// Another instance's coroutine cannot be stopped through StopCoroutine either.
		CHECK(SueviteTest::Eval(engine, "local s = Scene.FindEntityByName('Stopper'):GetScript() return select(2, pcall(function() return Scene.FindEntityByName('Nesting'):GetScript():StopCoroutine(s.Other) end))").find("another instance's coroutine") != std::string::npos);

		for (int i = 0; i < 20; i++)
			scene.OnUpdate(Step);
		CHECK(engine.GetErrors().empty());
		// WaitFrames(1) from OnCreate resumes on update 1; the inner Wait(0.2) on update 12.
		CHECK(SueviteTest::Eval(engine, "table.concat(Trace, ' ')") == "outer@0 inner@11");
		// A coroutine that stops itself runs on until its next wait, then ends.
		CHECK(SueviteTest::Eval(engine, "tostring(Reached) .. ' ' .. tostring(After) .. ' ' .. tostring(OtherRan)") == "true nil nil");
		CHECK(Field(scene, stopperEntity, "Timer").is_null());
		CHECK(SueviteTest::Eval(engine, "local s = Scene.FindEntityByName('Stopper'):GetScript() return tostring(s.Timer:IsActive()) .. tostring(s.Handle:IsActive())") == "truefalse");
		scene.OnRuntimeStop();
	}

	// Regression: timers and handlers created inside a coroutine kept references bound to its thread, which
	// was freed once the coroutine ended (heap-use-after-free under ASan when the timer fired, the event was
	// emitted, or play stopped).
	TEST_CASE("Timers and event handlers created in a coroutine outlive it")
	{
		SueviteTest::TempProject project("ScriptCoroutineReferences");
		const std::string script = project.WriteFile("Assets/Scripts/Creator.lua", R"(
			local C = {}
			function C:OnCreate()
				self:StartCoroutine(function()
					-- Lets the test check that the finished coroutine's thread really is collected.
					Weak = setmetatable({}, { __mode = "v" })
					Weak[1] = coroutine.running()
					Timer.After(0.1, function() TimerFired = (TimerFired or 0) + 1 end)
					Events.On("Ping", function(value) PingHeard = value end)
					self.Repeating = Timer.Every(0.05, function() Ticks = (Ticks or 0) + 1 end)
				end)
			end
			return C
		)");

		Scene scene;
		AddScripted(scene, "Creator", script);
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		// The finished coroutine's thread is collected.
		CHECK(SueviteTest::Eval(engine, "collectgarbage('collect') return tostring(Weak[1])") == "nil");
		for (int i = 0; i < 10; i++)
			scene.OnUpdate(Step);
		CHECK(SueviteTest::Eval(engine, "collectgarbage('collect') return Events.Emit('Ping', 7)") == "1");
		CHECK(SueviteTest::Eval(engine, "TimerFired .. ' ' .. PingHeard .. ' ' .. Ticks") == "1 7 3");
		CHECK(engine.GetErrors().empty());
		// Stopping releases the references (with the main thread).
		scene.OnRuntimeStop();
	}

	TEST_CASE("Top-level script code belongs to the play session")
	{
		SueviteTest::TempProject project("ScriptTopLevelOwner");
		project.WriteFile("Assets/Scripts/Module.lua", R"(
			Timer.After(0.05, function() TopLevelFired = true end)
			return {}
		)");
		const std::string loader = project.WriteFile("Assets/Scripts/Loader.lua", R"(
			local L = {}
			function L:OnUpdate()
				local module = Scene.CreateEntity("Module")
				module:AddComponent("Script", { Script = "Assets/Scripts/Module.lua" })
				self.Entity:Destroy()
			end
			return L
		)");
		Scene scene;
		AddScripted(scene, "Loader", loader);
		scene.OnRuntimeStart();
		for (int i = 0; i < 6; i++)
			scene.OnUpdate(Step);
		// The loader that happened to load the class first is gone; the timer was the session's.
		CHECK_FALSE(scene.FindEntityByName("Loader"));
		CHECK(SueviteTest::Eval(scene, "tostring(TopLevelFired)") == "true");
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Storage reports what it could not do instead of losing data")
	{
		SueviteTest::TempProject project("ScriptStorageFailures");
		std::string error;
		const auto savePath = SaveData::GetDefaultPath("ScriptStorageFailures", error);
		REQUIRE_MESSAGE(savePath.has_value(), error);
		std::filesystem::remove_all(savePath->parent_path());

		// The first Storage call being Storage.Load returns the problem instead of reporting it.
		REQUIRE(FileSystem::WriteTextFile(*savePath, "not json"));
		{
			Scene scene;
			scene.OnRuntimeStart();
			ScriptEngine& engine = *scene.GetScriptEngine();
			const std::string loaded = SueviteTest::Eval(engine, "local ok, err = Storage.Load() return tostring(ok) .. ' ' .. err");
			CHECK(loaded.find("false") == 0);
			CHECK(loaded.find("unreadable") != std::string::npos);
			CHECK(engine.GetErrors().empty());
			// Moved aside, so saving afresh is safe.
			CHECK(SueviteTest::Eval(engine, "Storage.Set('Score', 3) return tostring(Storage.Save())") == "true");
			// A damaged file found mid-session: Load says so.
			REQUIRE(FileSystem::WriteTextFile(*savePath, "{ broken"));
			CHECK(SueviteTest::Eval(engine, "local ok, err = Storage.Load() return tostring(ok) .. ' ' .. tostring(err ~= nil)") == "false true");
			scene.OnRuntimeStop();
		}

		// A save that cannot be written returns false and the reason.
		std::filesystem::remove_all(savePath->parent_path());
		REQUIRE(FileSystem::WriteTextFile(savePath->parent_path(), "a file where the directory should be"));
		{
			Scene scene;
			scene.OnRuntimeStart();
			ScriptEngine& engine = *scene.GetScriptEngine();
			const std::string saved = SueviteTest::Eval(engine, "Storage.Set('Score', 1) local ok, err = Storage.Save() return tostring(ok) .. ' ' .. err");
			CHECK(saved.find("false") == 0);
			CHECK(saved.find("ScriptStorageFailures") != std::string::npos);
			scene.OnRuntimeStop();
		}
		std::filesystem::remove_all(savePath->parent_path());

		// Without a usable user data directory, Storage raises an error naming the variable.
		{
			SueviteTest::ScopedEnvVar relative(Platform::UserDataDirectoryVariable, "relative/dir");
			Scene scene;
			scene.OnRuntimeStart();
			CHECK(SueviteTest::Eval(scene, "Storage.Get('Score')").find("Storage: no user data directory: SUEVITE_USER_DATA_DIR is set to 'relative/dir'") != std::string::npos);
			scene.OnRuntimeStop();
		}
	}

	// Regression: a coroutine's wait request leaked into the coroutine that had started it, whose bare
	// coroutine.yield() then waited as long as the inner coroutine's Wait.
	TEST_CASE("A coroutine's bare yield waits one frame even after starting a coroutine that waits")
	{
		SueviteTest::TempProject project("ScriptCoroutineWaitLeak");
		const std::string script = project.WriteFile("Assets/Scripts/Outer.lua", R"(
			local O = {}
			function O:OnCreate()
				self:StartCoroutine(function()
					self:StartCoroutine(function() Wait(5) end)
					coroutine.yield()
					ResumedAt = Time.GetFrame()
				end)
			end
			return O
		)");
		Scene scene;
		AddScripted(scene, "Outer", script);
		scene.OnRuntimeStart();
		for (int i = 0; i < 3; i++)
			scene.OnUpdate(Step);
		CHECK(SueviteTest::Eval(scene, "tostring(ResumedAt)") == "0");
		scene.OnRuntimeStop();
	}

	TEST_CASE("Coroutine errors are reported safely, with their to-be-closed variables closed")
	{
		SueviteTest::TempProject project("ScriptCoroutineErrorObjects");
		const std::string script = project.WriteFile("Assets/Scripts/Thrower.lua", R"(
			local T = {}
			T.Properties = { Kind = "" }
			function T:OnCreate()
				self.Updates = 0
				self:StartCoroutine(function()
					local guard <close> = setmetatable({}, { __close = function(_, err) Closed = (Closed or 0) + 1 ClosedWith = tostring(err) end })
					WaitFrames(1)
					if self.Kind == "raising" then
						error(setmetatable({}, { __tostring = function() error("tostring itself fails") end }))
					elseif self.Kind == "custom" then
						error(setmetatable({}, { __tostring = function() return "custom error object" end }))
					elseif self.Kind == "registering" then
						-- Created while the error is turned into text: it belongs to this failing instance.
						error(setmetatable({}, { __tostring = function()
							LateTimer = Timer.After(0, function() LateFired = true end)
							return "registering error object"
						end }))
					elseif self.Kind == "closing" then
						local failing <close> = setmetatable({}, { __close = function() error("close failed") end })
						error("first failure")
					end
				end)
			end
			function T:OnUpdate() self.Updates = self.Updates + 1 end
			return T
		)");
		Scene scene;
		Entity raising = AddScripted(scene, "Raising", script, { { "Kind", "raising" } });
		AddScripted(scene, "Custom", script, { { "Kind", "custom" } });
		AddScripted(scene, "Closing", script, { { "Kind", "closing" } });
		AddScripted(scene, "Registering", script, { { "Kind", "registering" } });
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		for (int i = 0; i < 4; i++)
			scene.OnUpdate(Step);

		// Each failure is one script error that disables its own instance; the updates go on.
		REQUIRE(engine.GetErrors().size() == 4);
		CHECK(engine.GetErrors()[0].find("(error object is a table value whose __tostring failed)") != std::string::npos);
		CHECK(engine.GetErrors()[0].find("(in a coroutine of 'Raising'") != std::string::npos);
		CHECK(engine.GetErrors()[1].find("custom error object") != std::string::npos);
		CHECK(engine.GetErrors()[2].find("first failure") != std::string::npos);
		CHECK(engine.GetErrors()[2].find("closing its to-be-closed variables also failed") != std::string::npos);
		CHECK(engine.GetErrors()[2].find("close failed") != std::string::npos);
		// It failed in update 1 (after that OnUpdate) and never updated again.
		CHECK(Field(scene, raising, "Updates") == 1);
		// Every coroutine's guard was closed, the plain one with the error it failed with.
		CHECK(SueviteTest::Eval(engine, "Closed") == "4");
		CHECK(engine.GetErrors()[3].find("registering error object") != std::string::npos);
		// The timer the failing instance's __tostring created ended with it.
		CHECK(SueviteTest::Eval(engine, "tostring(LateTimer:IsActive()) .. ' ' .. tostring(LateFired)") == "false nil");
		scene.OnRuntimeStop();
	}

	TEST_CASE("Bindings called by finalizers while the Lua state closes do nothing")
	{
		SueviteTest::TempProject project("ScriptFinalizers");
		const std::string script = project.WriteFile("Assets/Scripts/Finalizer.lua", R"(
			local F = {}
			function F:OnCreate()
				local entity = self.Entity
				Keeper = setmetatable({}, { __gc = function()
					pcall(Timer.After, 1, function() end)
					pcall(Events.On, "x", function() end)
					pcall(Events.Emit, "x")
					pcall(Storage.Get, "k")
					pcall(function() return entity:GetScript() end)
					pcall(function() return self:StartCoroutine(function() end) end)
					pcall(function() return self:StopAllCoroutines() end)
				end })
			end
			return F
		)");
		Scene scene;
		AddScripted(scene, "Finalizer", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		// lua_close runs the finalizer after the engine let go of its host: no crash (the sanitizer jobs check).
		scene.OnRuntimeStop();
		CHECK_FALSE(scene.GetScriptEngine());
	}

	TEST_CASE("Storage.Save and Storage.Load report a missing save location instead of raising")
	{
		SueviteTest::TempProject project("ScriptStorageNowhere");
		SueviteTest::ScopedEnvVar relative(Platform::UserDataDirectoryVariable, "relative/dir");
		Scene scene;
		scene.OnRuntimeStart();
		const std::string saved = SueviteTest::Eval(scene, "local ok, err = Storage.Save() return tostring(ok) .. ' ' .. err");
		CHECK(saved.find("false Storage: no user data directory") == 0);
		const std::string loaded = SueviteTest::Eval(scene, "local ok, err = Storage.Load() return tostring(ok) .. ' ' .. err");
		CHECK(loaded.find("false Storage: no user data directory") == 0);
		// The others raise.
		CHECK(SueviteTest::Eval(scene, "Storage.Set('x', 1)").find("error: ") == 0);
		scene.OnRuntimeStop();
	}
}

namespace {

	// What Docs/suevite.d.lua declares, read line by line (see the conventions in its header).
	struct LuaDefinitions
	{
		// Class name -> field name -> the rest of the line (type, then an optional description).
		std::map<std::string, std::map<std::string, std::string>> Fields;
		// Class name -> members declared with function X.Y( or function X:Y(.
		std::map<std::string, std::set<std::string>> Functions;
		// Names declared as globals: X = {} and function X(.
		std::set<std::string> Tables;
		std::set<std::string> GlobalFunctions;

		std::set<std::string> Members(const std::string& name) const
		{
			std::set<std::string> members;
			if (auto it = Fields.find(name); it != Fields.end())
				for (const auto& [field, rest] : it->second)
					members.insert(field);
			if (auto it = Functions.find(name); it != Functions.end())
				members.insert(it->second.begin(), it->second.end());
			return members;
		}
	};

	LuaDefinitions ParseLuaDefinitions(const std::string& text)
	{
		static const std::regex s_Class(R"(^---@class (\w+))");
		static const std::regex s_Field(R"(^---@field (\w+)\?? (.*)$)");
		static const std::regex s_Table(R"(^(\w+) = \{\}$)");
		static const std::regex s_Member(R"(^function (\w+)[.:](\w+)\()");
		static const std::regex s_Function(R"(^function (\w+)\()");
		LuaDefinitions definitions;
		std::string currentClass;
		std::istringstream lines(text);
		std::string line;
		std::smatch match;
		while (std::getline(lines, line))
		{
			// Windows checkouts may convert the file to CRLF line endings.
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			if (std::regex_search(line, match, s_Class))
				currentClass = match[1];
			else if (std::regex_search(line, match, s_Field) && !currentClass.empty())
				definitions.Fields[currentClass][match[1]] = match[2];
			else if (!line.starts_with("---"))
				currentClass.clear();
			if (std::regex_search(line, match, s_Table))
				definitions.Tables.insert(match[1]);
			else if (std::regex_search(line, match, s_Member))
				definitions.Functions[match[1]].insert(match[2]);
			else if (std::regex_search(line, match, s_Function))
				definitions.GlobalFunctions.insert(match[1]);
		}
		return definitions;
	}

	// The LuaLS type of a component field, as scripts/generate_docs.py writes it.
	std::string LuaFieldType(const ComponentInfo& info, const std::string& field)
	{
		const ComponentFieldType& type = info.FieldTypes.at(field);
		const bool array = type.Count > 0;
		std::string scalar;
		switch (type.Kind)
		{
			case ComponentFieldKind::Number:
				scalar = "number";
				break;
			case ComponentFieldKind::Integer:
			case ComponentFieldKind::Entity:
				scalar = "integer";
				break;
			case ComponentFieldKind::Boolean:
				scalar = "boolean";
				break;
			case ComponentFieldKind::String:
				scalar = "string";
				break;
			case ComponentFieldKind::Object:
				scalar = "table";
				break;
			case ComponentFieldKind::List:
				return type.Element->Name + "[]";
			case ComponentFieldKind::Enum:
			{
				std::string options;
				for (const std::string& option : info.EnumOptions.at(field))
					options += (options.empty() ? "\"" : "|\"") + option + "\"";
				return array ? "(" + options + ")[]" : options;
			}
		}
		return scalar + (array ? "[]" : "");
	}

	std::string Difference(const std::set<std::string>& a, const std::set<std::string>& b)
	{
		std::string missing;
		for (const std::string& name : a)
		{
			if (!b.contains(name))
				missing += (missing.empty() ? "" : ", ") + name;
		}
		return missing;
	}

	// Every global the bindings add (Suevite's are PascalCase; Lua's own are lowercase) as "G name kind", every key
	// of a plain table as "T table key", and every member of a usertype's instances as "U type member".
	constexpr const char* IntrospectBindings = R"(
		local out = {}
		for name, value in pairs(_G) do
			if type(name) == "string" and name:match("^%u") and name ~= "Registry" then
				if type(value) == "function" then
					out[#out + 1] = "G " .. name .. " function"
				elseif type(value) == "table" and getmetatable(value) == nil then
					out[#out + 1] = "G " .. name .. " table"
					for key in pairs(value) do out[#out + 1] = "T " .. name .. " " .. tostring(key) end
				elseif type(value) == "table" then
					out[#out + 1] = "G " .. name .. " usertype"
					for key in pairs(Registry["sol." .. getmetatable(value).__type.name]) do
						if type(key) == "string" and not key:match("^__") and key ~= "class_cast" and key ~= "class_check" and key ~= "new" then
							out[#out + 1] = "U " .. name .. " " .. key
						end
					end
				else
					out[#out + 1] = "G " .. name .. " unknown"
				end
			end
		end
		return table.concat(out, "\n")
	)";

}

TEST_SUITE("Scripting")
{
	// Docs/suevite.d.lua is written by hand (signatures live only in the C++ bindings) except its component section;
	// this keeps both in sync with what the engine binds.
	TEST_CASE("Lua input actions read the project's actions; scripts rebind them for the session, through Scene.Load")
	{
		using SueviteTest::Eval;
		SueviteTest::ScopedGameInput restore;
		SueviteTest::TempProject project("ScriptInputActions");
		std::string error;
		const auto actions = InputActionMap::FromJson(
			{ { "Actions",
				{
					{ { "Name", "Jump" }, { "Bindings", { { { "Key", "Space" } } } } },
					{ { "Name", "MoveX" }, { "Type", "Axis" }, { "Bindings", { { { "Key", "D" } }, { { "Key", "A" }, { "Scale", -1 } } } } },
				} } },
			error);
		REQUIRE_MESSAGE(actions, error);
		Project::GetActive()->GetConfig().InputActions = *actions;
		Scene next("Next");
		REQUIRE(SceneSerializer::SaveScene(next, Project::ResolvePath("Assets/Scenes/Next.bscene"), error));

		Scene scene;
		CHECK_FALSE(scene.SetInputBindings("Jump", {}, error));
		CHECK(error.find("require Play mode") != std::string::npos);
		scene.OnRuntimeStart();
		CHECK(Eval(scene, "return Input.GetAction('Jump') == 0 and not Input.IsActionDown('Jump')") == "true");
		Input::SetKeyState(KeyCode::Space, true);
		Input::SetKeyState(KeyCode::A, true);
		CHECK(Eval(scene, "return Input.GetAction('Jump') == 1 and Input.IsActionDown('Jump') and Input.IsActionPressed('Jump')") == "true");
		CHECK(Eval(scene, "return Input.GetAction('MoveX') == -1 and Input.IsActionDown('MoveX')") == "true");
		Input::EndFrame();
		CHECK(Eval(scene, "return Input.IsActionPressed('Jump')") == "false");
		Input::SetKeyState(KeyCode::Space, false);
		CHECK(Eval(scene, "return Input.IsActionReleased('Jump')") == "true");
		CHECK(Eval(scene, "local a = Input.GetActions(); return #a == 2 and a[1].Name == 'Jump' and a[1].Type == 'Button' and a[2].Type == 'Axis' and a[2].Bindings[2].Scale == -1") == "true");
		CHECK(Eval(scene, "local b = Input.GetBindings('MoveX'); return #b == 2 and b[1].Key == 'D' and b[2].Key == 'A'") == "true");

		// Rebinding changes the session only: W jumps now, Space does not, and the project keeps its bindings.
		CHECK(Eval(scene, "Input.SetBindings('Jump', { { Key = 'w' }, { GamepadButton = 'A', Gamepad = 1 } }) return Input.GetBindings('Jump')[1].Key") == "W");
		Input::SetKeyState(KeyCode::Space, true);
		CHECK(Eval(scene, "return Input.IsActionDown('Jump')") == "false");
		Input::SetKeyState(KeyCode::W, true);
		CHECK(Eval(scene, "return Input.IsActionDown('Jump')") == "true");
		CHECK(Project::GetActive()->GetConfig().InputActions == *actions);
		const std::pair<const char*, const char*> bindingErrors[] = {
			{ "Input.SetBindings('Jump', { Key = 'Space' })", "Input.SetBindings('Jump'): expected a list of bindings, such as { { Key = 'Space' } }" },
			{ "Input.SetBindings('Jump', { { Key = 'Space', Scale = 0/0 } })", "Input.SetBindings('Jump'): binding Scale must be a number" },
			{ "Input.SetBindings('Jump', { function() end })", "Input.SetBindings('Jump'): cannot convert a Lua function to data" },
			{ "Input.GetAction('Dash')", "unknown input action 'Dash' (defined: Jump, MoveX)" },
			{ "Input.IsActionPressed('jump')", "unknown input action 'jump'" },
			{ "Input.SetBindings('Jump', { { Key = 'Nope' } })", "Input.SetBindings('Jump'): binding: unknown Key 'Nope'" },
			{ "Input.SetBindings('Jump', { { Key = 'A', Scale = 3 } })", "Scale must be a number in [-1, 1]" },
			{ "Input.SetBindings('Dash', {})", "unknown input action 'Dash'" },
			{ "Input.ResetBindings('Dash')", "unknown input action 'Dash'" },
		};
		SueviteTest::CheckLuaErrors(*scene.GetScriptEngine(), bindingErrors);
		// An empty table removes every binding; Scene.Load keeps the session's bindings.
		CHECK(Eval(scene, "Input.SetBindings('MoveX', {}) return #Input.GetBindings('MoveX')") == "0");
		CHECK(Eval(scene, "Scene.Load('Assets/Scenes/Next.bscene') return true") == "true");
		scene.OnUpdate(Step);
		REQUIRE(scene.GetName() == "Next");
		CHECK(scene.GetInputActions().Find("MoveX")->Bindings.empty());
		CHECK(Eval(scene, "return Input.IsActionDown('Jump')") == "true");
		// Reset puts back what play started with: one action, or all.
		CHECK(Eval(scene, "Input.ResetBindings('Jump') return Input.GetBindings('Jump')[1].Key") == "Space");
		CHECK(scene.GetInputActions().Find("MoveX")->Bindings.empty());
		CHECK(Eval(scene, "Input.ResetBindings() return #Input.GetBindings('MoveX')") == "2");
		CHECK(scene.GetInputActions() == *actions);

		CHECK(Eval(scene, "Input.SetBindings('Jump', {}) return true") == "true");
		scene.OnRuntimeStop();
		CHECK(scene.GetInputActions().IsEmpty());
		CHECK_FALSE(scene.ResetAllInputBindings(error));
		scene.OnRuntimeStart();
		CHECK(scene.GetInputActions() == *actions);
		scene.OnRuntimeStop();

		Project::GetActive()->GetConfig().InputActions = {};
		scene.OnRuntimeStart();
		CHECK(Eval(scene, "return Input.GetAction('Jump')").find("the project defines none") != std::string::npos);
		CHECK(Eval(scene, "return #Input.GetActions()") == "0");
		scene.OnRuntimeStop();
	}

	TEST_CASE("Lua reads the mouse in the host's game coordinates and only the input routed to the game")
	{
		using SueviteTest::Eval;
		SueviteTest::ScopedGameInput restore;
		Scene scene;
		scene.OnRuntimeStart();
		// The headless view: script coordinates are Input's.
		Input::SetMousePosition({ 320.0f, 240.0f });
		CHECK(Eval(scene, "return Input.GetMousePosition() == Vec2(320, 240) and Input.GetViewSize() == Vec2(1920, 1080)") == "true");

		// The editor's Game view: a 960x540 image at (100, 50) showing a 1920x1080 game.
		GameUI::SetHostState({ { 100.0f, 50.0f }, { 960.0f, 540.0f }, true, true, glm::vec2(1920.0f, 1080.0f) });
		Input::SetMousePosition({ 580.0f, 320.0f });
		Input::EndFrame();
		Input::SetMousePosition({ 581.0f, 322.0f });
		CHECK(Eval(scene, "return Input.GetMousePosition() == Vec2(962, 544)") == "true");
		CHECK(Eval(scene, "return Input.GetMouseDelta() == Vec2(2, 4)") == "true");
		CHECK(Eval(scene, "return Input.GetViewSize() == Vec2(1920, 1080)") == "true");

		// The keyboard and gamepads reach scripts only while the game has focus, the mouse only with the pointer.
		Input::SetKeyState(KeyCode::Space, true);
		Input::SetMouseButtonState(MouseCode::Left, true);
		Input::SetGamepadConnected(0, true);
		REQUIRE(Input::SetGamepadButtonState(0, GamepadButton::A, true));
		REQUIRE(Input::SetGamepadAxis(0, GamepadAxis::LeftX, 1.0f));
		CHECK(Eval(scene, "return Input.IsKeyDown('Space') and Input.IsMouseButtonDown('Left') and Input.IsGamepadButtonDown(0, 'A')") == "true");
		Input::EndFrame();
		GameUI::SetNavigationEnabled(false);
		CHECK(Eval(scene, "return Input.IsKeyDown('Space') or Input.IsGamepadButtonDown(0, 'A') or Input.GetGamepadAxis(0, 'LeftX') ~= 0") == "false");
		CHECK(Eval(scene, "return Input.IsKeyReleased('Space') and Input.IsGamepadButtonReleased(0, 'A') and Input.IsMouseButtonDown('Left')") == "true");
		CHECK(Eval(scene, "return Input.IsGamepadConnected(0)") == "true");
		GameUI::SetPointerEnabled(false);
		Input::SetMousePosition({ 600.0f, 322.0f });
		CHECK(Eval(scene, "return not Input.IsMouseButtonDown('Left') and Input.IsMouseButtonReleased('Left') and Input.GetMouseDelta() == Vec2(0, 0)") == "true");
		// The position is never withheld.
		CHECK(Eval(scene, "return Input.GetMousePosition() == Vec2(1000, 544)") == "true");
		CHECK(Eval(scene, "return Input.IsKeyPressed('Space') or Input.IsMouseButtonPressed('Left') or Input.IsGamepadButtonPressed(0, 'A')") == "false");
		scene.OnRuntimeStop();
	}

	TEST_CASE("Input.SetCursorMode stores the game's cursor; play starts and stops with Normal")
	{
		using SueviteTest::Eval;
		SueviteTest::ScopedGameInput restore;
		SueviteTest::TempProject project("ScriptCursorMode");
		Scene next("Next");
		std::string error;
		REQUIRE(SceneSerializer::SaveScene(next, Project::ResolvePath("Assets/Scenes/Next.bscene"), error));
		Input::SetCursorMode(CursorMode::Hidden);
		Scene scene;
		scene.OnRuntimeStart();
		CHECK(Input::GetCursorMode() == CursorMode::Normal);
		CHECK(Eval(scene, "return Input.GetCursorMode()") == "Normal");
		CHECK(Eval(scene, "Input.SetCursorMode('locked') return Input.GetCursorMode()") == "Locked");
		CHECK(Input::GetCursorMode() == CursorMode::Locked);
		// The cursor belongs to the play session, not to a scene: Scene.Load keeps it.
		CHECK(Eval(scene, "Scene.Load('Assets/Scenes/Next.bscene') return true") == "true");
		scene.OnUpdate(Step);
		REQUIRE(scene.GetName() == "Next");
		CHECK(Input::GetCursorMode() == CursorMode::Locked);
		std::string result;
		CHECK_FALSE(scene.GetScriptEngine()->ExecuteString("Input.SetCursorMode('Grabbed')", result));
		CHECK(result.find("unknown cursor mode 'Grabbed' (valid: Normal, Hidden, Locked)") != std::string::npos);
		CHECK(Input::GetCursorMode() == CursorMode::Locked);
		scene.OnRuntimeStop();
		CHECK(Input::GetCursorMode() == CursorMode::Normal);
	}

	TEST_CASE("LuaTypeDefinitions: Docs/suevite.d.lua declares exactly the bound Lua API and every component")
	{
		const std::optional<std::string> text = FileSystem::ReadTextFile(std::filesystem::path(SUEVITE_SOURCE_DIR) / "Docs" / "suevite.d.lua");
		REQUIRE(text);
		const LuaDefinitions definitions = ParseLuaDefinitions(*text);

		Scene scene;
		scene.OnRuntimeStart();
		// The definitions are Lua too: they must compile (editors would report a syntax error as broken types).
		REQUIRE(text->find("]=====]") == std::string::npos);
		CHECK(SueviteTest::Eval(scene, fmt::format("local _, problem = load([=====[{}]=====], 'suevite.d.lua') return tostring(problem)", *text)) == "nil");
		// The bindings alone: a session seals the types' metatables, which list their members.
		ScriptContext context;
		sol::state lua;
		lua.open_libraries(sol::lib::base, sol::lib::package, sol::lib::string, sol::lib::math, sol::lib::table, sol::lib::utf8, sol::lib::coroutine);
		RegisterScriptBindings(lua, context);
		// sol2 keeps the metatable of a type's values there, by the type's name.
		lua["Registry"] = lua.registry();
		const sol::protected_function_result result = lua.safe_script(IntrospectBindings, sol::script_pass_on_error);
		REQUIRE(result.valid());
		const std::string introspected = result.get<std::string>();

		std::map<std::string, std::string> globals;
		std::map<std::string, std::set<std::string>> bound;
		std::istringstream lines(introspected);
		std::string kind, owner, member;
		while (lines >> kind >> owner >> member)
		{
			if (kind == "G")
				globals[owner] = member;
			else
				bound[owner].insert(member);
		}
		REQUIRE(globals.size() > 15);

		std::set<std::string> boundTables, boundFunctions;
		for (const auto& [name, type] : globals)
		{
			INFO("global ", name);
			CHECK_MESSAGE(type != "unknown", "a global that is neither a function, a table nor a type");
			(type == "function" ? boundFunctions : boundTables).insert(name);
		}
		// Every name in `names` must be in `in`.
		const auto checkCovered = [](const std::set<std::string>& names, const std::set<std::string>& in, const char* what) {
			const std::string missing = Difference(names, in);
			CHECK_MESSAGE(missing.empty(), what, ": ", missing);
		};
		checkCovered(boundTables, definitions.Tables, "bound but not declared as X = {}");
		checkCovered(definitions.Tables, boundTables, "declared but not bound");
		checkCovered(boundFunctions, definitions.GlobalFunctions, "bound global functions not declared");
		std::set<std::string> declaredFunctions = definitions.GlobalFunctions;
		declaredFunctions.erase("print");
		checkCovered(declaredFunctions, boundFunctions, "declared global functions not bound");

		for (const std::string& name : boundTables)
		{
			INFO("global ", name);
			const std::set<std::string> declared = definitions.Members(name);
			checkCovered(bound[name], declared, "bound but not declared");
			checkCovered(declared, bound[name], "declared but not bound");
		}
		// Static functions of usertypes (Quat.Identity) are not enumerable on the type itself: they must resolve.
		for (const auto& [name, functions] : definitions.Functions)
		{
			if (const auto global = globals.find(name); global != globals.end() && global->second == "usertype")
				for (const std::string& function : functions)
				{
					const std::string check = fmt::format("return {}.{} ~= nil", name, function);
					CHECK_MESSAGE(SueviteTest::Eval(scene, check) == "true", name, ".", function, " is not bound");
				}
		}
		scene.OnRuntimeStop();

		for (const ComponentInfo& info : ComponentRegistry::GetAll())
		{
			INFO("component ", info.Name);
			const auto declared = definitions.Fields.find(info.Name + "Component");
			REQUIRE_MESSAGE(declared != definitions.Fields.end(), "no ---@class ", info.Name, "Component: run scripts/generate_docs.py");
			std::set<std::string> fields(info.Fields.begin(), info.Fields.end());
			std::set<std::string> declaredFields;
			for (const auto& [field, type] : declared->second)
			{
				declaredFields.insert(field);
				if (fields.contains(field))
					CHECK_MESSAGE(type == LuaFieldType(info, field), field, " is declared as ", type, ", expected ", LuaFieldType(info, field));
			}
			CHECK(declaredFields == fields);
		}
	}
}

TEST_SUITE("Scripting")
{
	TEST_CASE("Hot reload moves instances onto the new class and keeps their fields")
	{
		SueviteTest::TempProject project("ScriptHotReload");
		const std::string script = project.WriteFile("Assets/Scripts/Mover.lua", R"(
			local Mover = {}
			Mover.Properties = { Speed = 1.0 }
			function Mover:OnCreate() self.Count = 0; self.Creates = (self.Creates or 0) + 1 end
			function Mover:OnUpdate(dt) self.Count = self.Count + 1 end
			return Mover
		)");
		const std::string other = project.WriteFile("Assets/Scripts/Other.lua", R"(
			local Other = {}
			function Other:OnUpdate(dt) self.Ticks = (self.Ticks or 0) + 1 end
			return Other
		)");

		Scene scene;
		Entity a = AddScripted(scene, "A", script);
		Entity b = AddScripted(scene, "B", script, { { "Bonus", 7 } });
		Entity c = AddScripted(scene, "C", other);
		scene.OnRuntimeStart();
		for (int i = 0; i < 3; i++)
			scene.OnUpdate(Step);
		REQUIRE(Field(scene, a, "Count") == 3);

		// New behaviour, a new property (with B's override), and OnReload.
		project.WriteFile(script, R"(
			local Mover = {}
			Mover.Properties = { Speed = 1.0, Bonus = 2 }
			function Mover:OnCreate() self.Count = 0; self.Creates = (self.Creates or 0) + 1 end
			function Mover:OnUpdate(dt) self.Count = self.Count + 10 end
			function Mover:OnReload() self.Reloads = (self.Reloads or 0) + 1 end
			return Mover
		)");
		const ScriptReloadResult result = scene.GetScriptEngine()->ReloadScripts({ script, "Assets/Textures/Unrelated.png" });
		CHECK(result.Reloaded == std::vector<std::string>{ script });
		CHECK(result.Failed.empty());
		CHECK(result.Instances == 2);
		CHECK(Field(scene, a, "Count") == 3);
		CHECK(Field(scene, a, "Reloads") == 1);
		CHECK(Field(scene, a, "Creates") == 1);
		CHECK(Field(scene, a, "Bonus") == 2);
		CHECK(Field(scene, b, "Bonus") == 7);
		CHECK(Field(scene, c, "Reloads").is_null());
		scene.OnUpdate(Step);
		CHECK(Field(scene, a, "Count") == 13);
		CHECK(Field(scene, c, "Ticks") == 4);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());

		// A file no class uses changes nothing.
		CHECK(scene.GetScriptEngine()->ReloadScripts({ "Assets/Scripts/Unused.lua" }).Reloaded.empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("A hot reload that does not load keeps the previous version running")
	{
		SueviteTest::TempProject project("ScriptHotReloadError");
		const std::string script = project.WriteFile("Assets/Scripts/Counter.lua", R"(
			local Counter = {}
			function Counter:OnCreate() self.Count = 0 end
			function Counter:OnUpdate(dt) self.Count = self.Count + 1 end
			return Counter
		)");
		Scene scene;
		Entity entity = AddScripted(scene, "Counter", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);

		for (const char* broken : { "local = = 5", "error('top level fails')", "return 42" })
		{
			CAPTURE(broken);
			scene.GetScriptEngine()->ClearErrors();
			project.WriteFile(script, broken);
			const ScriptReloadResult result = scene.GetScriptEngine()->ReloadScripts({ script });
			CHECK(result.Reloaded.empty());
			REQUIRE(result.Failed.size() == 1);
			CHECK(result.Failed[0].Path == script);
			REQUIRE(scene.GetScriptEngine()->GetErrors().size() == 1);
			CHECK(scene.GetScriptEngine()->GetErrors()[0].find("previous version keeps running") != std::string::npos);
		}
		const nlohmann::json before = Field(scene, entity, "Count");
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Count") == before.get<int>() + 1);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Hot reload revives disabled instances and starts scripts that failed to load")
	{
		SueviteTest::TempProject project("ScriptHotReloadRevive");
		const std::string crashing = project.WriteFile("Assets/Scripts/Crashing.lua", R"(
			local Crashing = {}
			function Crashing:OnCreate() self.Count = 0 end
			function Crashing:OnUpdate(dt) local x = nil; return x.field end
			return Crashing
		)");
		const std::string syntax = project.WriteFile("Assets/Scripts/Syntax.lua", "local = = 5");
		Scene scene;
		Entity crash = AddScripted(scene, "Crashing", crashing);
		Entity late = AddScripted(scene, "Late", syntax);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		scene.OnUpdate(Step);
		CHECK(scene.GetScriptEngine()->GetErrors().size() == 2);
		CHECK_FALSE(scene.GetScriptEngine()->HasInstance(late));

		project.WriteFile(crashing, R"(
			local Crashing = {}
			function Crashing:OnCreate() self.Count = 0 end
			function Crashing:OnUpdate(dt) self.Count = self.Count + 1 end
			function Crashing:OnReload() self.Reloaded = true end
			return Crashing
		)");
		project.WriteFile(syntax, R"(
			local Late = {}
			function Late:OnCreate() self.Started = true end
			return Late
		)");
		const ScriptReloadResult result = scene.GetScriptEngine()->ReloadScripts({ crashing, syntax });
		CHECK(result.Reloaded == std::vector<std::string>{ crashing, syntax });
		CHECK(result.Instances == 2);
		CHECK(Field(scene, crash, "Reloaded") == true);
		CHECK(Field(scene, late, "Started") == true);
		scene.OnUpdate(Step);
		CHECK(Field(scene, crash, "Count") == 1);
		CHECK(scene.GetScriptEngine()->GetErrors().size() == 2);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Hot reload of a required module reloads the scripts")
	{
		SueviteTest::TempProject project("ScriptHotReloadModule");
		const std::string module = project.WriteFile("Assets/Scripts/Tuning.lua", "return { Step = 1 }");
		const std::string script = project.WriteFile("Assets/Scripts/User.lua", R"(
			local Tuning = require("Assets.Scripts.Tuning")
			local User = {}
			function User:OnCreate() self.Total = 0 end
			function User:OnUpdate(dt) self.Total = self.Total + Tuning.Step end
			return User
		)");
		Scene scene;
		Entity entity = AddScripted(scene, "User", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		REQUIRE(Field(scene, entity, "Total") == 1);

		project.WriteFile(module, "return { Step = 100 }");
		// The module is a changed file no instance runs directly: the classes that may require it load again.
		const ScriptReloadResult result = scene.GetScriptEngine()->ReloadScripts({ module });
		CHECK(result.Reloaded == std::vector<std::string>{ script });
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Total") == 101);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	// CJK names are outside Windows CI's ANSI code page: hot reload finds the module's file only by its UTF-8 name.
	TEST_CASE("Hot reload of a module named in CJK characters reloads the scripts that require it")
	{
		SueviteTest::TempProject project("ScriptHotReloadCJK-資産");
		// Broken at first: the class fails to load, and the failed require is what a fixed module must retry.
		const std::string module = project.WriteFile("Assets/Scripts/調整.lua", "return = broken");
		const std::string script = project.WriteFile("Assets/Scripts/利用者.lua", R"(
			local Tuning = require("Assets.Scripts.調整")
			local User = {}
			function User:OnCreate() self.Total = 0 end
			function User:OnUpdate(dt) self.Total = self.Total + Tuning.Step end
			return User
		)");
		Scene scene;
		Entity entity = AddScripted(scene, "User", script);
		scene.OnRuntimeStart();
		REQUIRE_FALSE(scene.GetScriptEngine()->GetErrors().empty());
		CHECK(Field(scene, entity, "Total").is_null());

		project.WriteFile(module, "return { Step = 1 }");
		CHECK(scene.GetScriptEngine()->ReloadScripts({ module }).Reloaded == std::vector<std::string>{ script });
		scene.OnUpdate(Step);
		REQUIRE(Field(scene, entity, "Total") == 1);
		project.WriteFile(module, "return { Step = 100 }");
		CHECK(scene.GetScriptEngine()->ReloadScripts({ module }).Reloaded == std::vector<std::string>{ script });
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Total") == 101);
		scene.OnRuntimeStop();
	}

	// Regression: on Windows a name that is not UTF-8 made the module lookup throw, and every later hot reload stopped
	// part way, keeping the old version of every changed module.
	TEST_CASE("A failed require of a name that is not UTF-8 leaves hot reload working")
	{
		SueviteTest::TempProject project("ScriptHotReloadInvalidName");
		const std::string module = project.WriteFile("Assets/Scripts/Tuning.lua", "return { Step = 1 }");
		const std::string script = project.WriteFile("Assets/Scripts/User.lua", R"(
			local Tuning = require("Assets.Scripts.Tuning")
			local ok, message = pcall(require, "Assets.Scripts.Caf\xE9")
			Missing = message
			local User = {}
			function User:OnCreate() self.Total = 0 end
			function User:OnUpdate(dt) self.Total = self.Total + Tuning.Step end
			return User
		)");
		Scene scene;
		Entity entity = AddScripted(scene, "User", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		REQUIRE(Field(scene, entity, "Total") == 1);
		const std::string missing = SueviteTest::Eval(scene, "Missing");
		CHECK_MESSAGE(missing.find("not found") != std::string::npos, missing);
		CHECK_MESSAGE(missing.find("no file '") != std::string::npos, missing);

		project.WriteFile(module, "return { Step = 100 }");
		CHECK(scene.GetScriptEngine()->ReloadScripts({ module }).Reloaded == std::vector<std::string>{ script });
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Total") == 101);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("require reports missing modules and load errors by UTF-8 file name, and skips folders named like modules")
	{
		SueviteTest::TempProject project("ScriptRequireDisk-資産");
		project.WriteFile("Assets/Scripts/壊れ.lua", "return {");
		// A folder named like the "?.lua" template is no module: the "?/init.lua" one is found next.
		std::error_code error;
		std::filesystem::create_directories(project.GetDirectory() / FileSystem::PathFromUtf8("Assets/Scripts/道具.lua"), error);
		REQUIRE_FALSE(error);
		project.WriteFile("Assets/Scripts/道具/init.lua", "return 'init'");
		Scene scene;
		scene.OnRuntimeStart();

		const std::string missing = SueviteTest::Eval(scene, "local ok, message = pcall(require, 'Assets.Scripts.無い') return message");
		CHECK_MESSAGE(missing.find("module 'Assets.Scripts.無い' not found") != std::string::npos, missing);
		CHECK_MESSAGE(missing.find("/Assets/Scripts/無い.lua'") != std::string::npos, missing);
		CHECK_MESSAGE(missing.find("/Assets/Scripts/無い/init.lua'") != std::string::npos, missing);
		CHECK_MESSAGE(missing.find("\n\t\n") == std::string::npos, missing);
		const std::string broken = SueviteTest::Eval(scene, "local ok, message = pcall(require, 'Assets.Scripts.壊れ') return message");
		CHECK_MESSAGE(broken.find("error loading module 'Assets.Scripts.壊れ' from file '") != std::string::npos, broken);
		CHECK_MESSAGE(broken.find("/Assets/Scripts/壊れ.lua'") != std::string::npos, broken);
		CHECK(SueviteTest::Eval(scene, "return require('Assets.Scripts.道具')") == "init");
		// A file where a template expects a folder names no module either (ENOTDIR, or Windows' own code for it).
		project.WriteFile("Assets/Scripts/Util", "not a folder");
		const std::string throughFile = SueviteTest::Eval(scene, "local ok, message = pcall(require, 'Assets.Scripts.Util.Helper') return message");
		CHECK_MESSAGE(throughFile.find("module 'Assets.Scripts.Util.Helper' not found") != std::string::npos, throughFile);
#if !defined(_WIN32)
		// A file that exists but cannot be read is a load error, not a missing module (root reads it anyway).
		if (geteuid() != 0)
		{
			const std::filesystem::path locked = project.GetDirectory() / FileSystem::PathFromUtf8(project.WriteFile("Assets/Scripts/鍵.lua", "return 1"));
			std::filesystem::permissions(locked, std::filesystem::perms::none, error);
			REQUIRE_FALSE(error);
			const std::string unreadable = SueviteTest::Eval(scene, "local ok, message = pcall(require, 'Assets.Scripts.鍵') return message");
			std::filesystem::permissions(locked, std::filesystem::perms::owner_all, error);
			CHECK_MESSAGE(unreadable.find("error loading module 'Assets.Scripts.鍵' from file '") != std::string::npos, unreadable);
		}
#endif
		scene.OnRuntimeStop();
	}

	TEST_CASE("require and hot reload report a package.path that is not text")
	{
		SueviteTest::TempProject project("ScriptPackagePathNotText");
		const std::string module = project.WriteFile("Assets/Scripts/Tuning.lua", "return { Step = 1 }");
		const std::string script = project.WriteFile("Assets/Scripts/User.lua", R"(
			local Tuning = require("Assets.Scripts.Tuning")
			local User = {}
			function User:OnCreate() self.Total = 0 end
			function User:OnUpdate(dt) self.Total = self.Total + Tuning.Step end
			return User
		)");
		Scene scene;
		Entity entity = AddScripted(scene, "User", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		REQUIRE(Field(scene, entity, "Total") == 1);
		const std::string message = SueviteTest::Eval(scene, "package.path = {} local ok, message = pcall(require, 'Assets.Scripts.Other') return message");
		CHECK_MESSAGE(message.find("'package.path' must be a string") != std::string::npos, message);

		// The search cannot run: every script loads again (require could not load a new module version anyway, so the cached
		// one stays), the scene keeps running, and the problem is reported once.
		project.WriteFile(module, "return { Step = 100 }");
		CHECK(scene.GetScriptEngine()->ReloadScripts({ module }).Reloaded == std::vector<std::string>{ script });
		scene.GetScriptEngine()->ReloadScripts({ script });
		const auto& errors = scene.GetScriptEngine()->GetErrors();
		CHECK(std::count_if(errors.begin(), errors.end(), [](const std::string& error) { return error.find("package.path to something other than text") != std::string::npos; }) == 1);
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Total") == 2);
		scene.OnRuntimeStop();
	}

#if !defined(_WIN32)
	// Regression: a candidate that could not be inspected made hot reload reload every class while keeping the changed
	// module's old version cached.
	TEST_CASE("A module search that cannot inspect a candidate still reloads changed modules, and says why")
	{
		if (geteuid() == 0)
			return; // root inspects any folder
		SueviteTest::TempProject project("ScriptHotReloadUninspectable");
		const std::string module = project.WriteFile("Assets/Scripts/Tuning.lua", "return { Step = 1 }");
		project.WriteFile("Assets/Scripts/Locked/Mod.lua", "return 1");
		const std::filesystem::path locked = project.GetDirectory() / "Assets/Scripts/Locked";
		const std::string script = project.WriteFile("Assets/Scripts/User.lua", R"(
			local Tuning = require("Assets.Scripts.Tuning")
			local ok, message = pcall(require, "Assets.Scripts.Locked.Mod")
			Locked = message
			local User = {}
			function User:OnCreate() self.Total = 0 end
			function User:OnUpdate(dt) self.Total = self.Total + Tuning.Step end
			return User
		)");
		std::error_code error;
		std::filesystem::permissions(locked, std::filesystem::perms::none, error);
		REQUIRE_FALSE(error);
		struct Unlock
		{
			std::filesystem::path Folder;
			~Unlock()
			{
				std::error_code ignored;
				std::filesystem::permissions(Folder, std::filesystem::perms::owner_all, ignored);
			}
		} unlock{ locked };
		Scene scene;
		Entity entity = AddScripted(scene, "User", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		REQUIRE(Field(scene, entity, "Total") == 1);
		const std::string message = SueviteTest::Eval(scene, "Locked");
		CHECK_MESSAGE(message.find("error loading module 'Assets.Scripts.Locked.Mod': cannot inspect '") != std::string::npos, message);

		project.WriteFile(module, "return { Step = 100 }");
		CHECK(scene.GetScriptEngine()->ReloadScripts({ module }).Reloaded == std::vector<std::string>{ script });
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Total") == 101);
		project.WriteFile(module, "return { Step = 1000 }");
		scene.GetScriptEngine()->ReloadScripts({ module });
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Total") == 1101);
		const auto& errors = scene.GetScriptEngine()->GetErrors();
		CHECK(std::count_if(errors.begin(), errors.end(), [](const std::string& text) { return text.find("changed modules cannot all be found (cannot inspect '") != std::string::npos; }) == 1);
		scene.OnRuntimeStop();
	}
#endif
}

TEST_SUITE("Scripting")
{
	TEST_CASE("Hot reload of a module required through another module reaches its users")
	{
		SueviteTest::TempProject project("ScriptHotReloadModuleChain");
		const std::string tuning = project.WriteFile("Assets/Scripts/Tuning.lua", "return { Step = 1 }");
		project.WriteFile("Assets/Scripts/Helpers.lua", R"(
			local Tuning = require("Assets.Scripts.Tuning")
			return { Step = function() return Tuning.Step end }
		)");
		const std::string script = project.WriteFile("Assets/Scripts/User.lua", R"(
			local Helpers = require("Assets.Scripts.Helpers")
			local User = {}
			function User:OnCreate() self.Total = 0 end
			function User:OnUpdate(dt) self.Total = self.Total + Helpers.Step() end
			return User
		)");
		Scene scene;
		Entity entity = AddScripted(scene, "User", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		REQUIRE(Field(scene, entity, "Total") == 1);
		project.WriteFile(tuning, "return { Step = 100 }");
		CHECK(scene.GetScriptEngine()->ReloadScripts({ tuning }).Reloaded == std::vector<std::string>{ script });
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Total") == 101);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Hot reload retries scripts whose required module failed, once the module is fixed")
	{
		SueviteTest::TempProject project("ScriptHotReloadBrokenModule");
		const std::string module = project.WriteFile("Assets/Scripts/Util.lua", "return = broken");
		const std::string script = project.WriteFile("Assets/Scripts/User.lua", R"(
			local Util = require("Assets.Scripts.Util")
			local User = {}
			function User:OnCreate() self.Value = Util.Value end
			return User
		)");
		Scene scene;
		Entity entity = AddScripted(scene, "User", script);
		scene.OnRuntimeStart();
		REQUIRE_FALSE(scene.GetScriptEngine()->HasInstance(entity));
		project.WriteFile(module, "return { Value = 7 }");
		// The module is not cached (its require failed) and no class runs it: the failed classes are tried again.
		const ScriptReloadResult result = scene.GetScriptEngine()->ReloadScripts({ module });
		CHECK(result.Reloaded == std::vector<std::string>{ script });
		CHECK(result.Instances == 1);
		CHECK(Field(scene, entity, "Value") == 7);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Hot reload of a script whose OnCreate failed runs OnCreate, not OnReload")
	{
		SueviteTest::TempProject project("ScriptHotReloadOnCreate");
		const std::string script = project.WriteFile("Assets/Scripts/Init.lua", "local I = {} function I:OnCreate() error('boom') end return I");
		Scene scene;
		Entity entity = AddScripted(scene, "Init", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		REQUIRE(scene.GetScriptEngine()->GetErrors().size() == 1);
		project.WriteFile(script, R"(
			local I = {}
			function I:OnCreate() self.Count = 0; self.Creates = (self.Creates or 0) + 1 end
			function I:OnUpdate(dt) self.Count = self.Count + 1 end
			function I:OnReload() self.Reloads = (self.Reloads or 0) + 1 end
			return I
		)");
		const ScriptReloadResult result = scene.GetScriptEngine()->ReloadScripts({ script });
		CHECK(result.Instances == 1);
		CHECK(result.InstanceErrors.empty());
		CHECK(Field(scene, entity, "Creates") == 1);
		CHECK(Field(scene, entity, "Reloads").is_null());
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Count") == 1);
		// A later reload of the now started instance is an OnReload.
		CHECK(scene.GetScriptEngine()->ReloadScripts({ script }).Instances == 1);
		CHECK(Field(scene, entity, "Reloads") == 1);
		CHECK(Field(scene, entity, "Creates") == 1);
		CHECK(scene.GetScriptEngine()->GetErrors().size() == 1);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Errors in OnReload disable the instance and are reported with the reload")
	{
		SueviteTest::TempProject project("ScriptHotReloadOnReloadError");
		const std::string script = project.WriteFile("Assets/Scripts/Bad.lua", "local B = {} function B:OnUpdate(dt) Updates = (Updates or 0) + 1 end return B");
		Scene scene;
		AddScripted(scene, "Bad", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		ScriptEngine& engine = *scene.GetScriptEngine();
		project.WriteFile(script, "local B = {} function B:OnUpdate(dt) Updates = (Updates or 0) + 1 end function B:OnReload() error('bad reload') end return B");
		ScriptReloadResult result = engine.ReloadScripts({ script });
		CHECK(result.Reloaded == std::vector<std::string>{ script });
		CHECK(result.Instances == 0);
		REQUIRE(result.InstanceErrors.size() == 1);
		CHECK(result.InstanceErrors[0].find("(in OnReload)") != std::string::npos);
		scene.OnUpdate(Step);
		CHECK(SueviteTest::Eval(scene, "Updates") == "1");
		// Fixed: it runs again.
		project.WriteFile(script, "local B = {} function B:OnUpdate(dt) Updates = (Updates or 0) + 1 end return B");
		result = engine.ReloadScripts({ script });
		CHECK(result.Instances == 1);
		scene.OnUpdate(Step);
		CHECK(SueviteTest::Eval(scene, "Updates") == "2");
		scene.OnRuntimeStop();
	}

	TEST_CASE("Hot reload skips instances an earlier OnReload destroyed")
	{
		SueviteTest::TempProject project("ScriptHotReloadDestroy");
		const std::string script = project.WriteFile("Assets/Scripts/Both.lua", "local B = {} return B");
		Scene scene;
		AddScripted(scene, "First", script);
		AddScripted(scene, "Second", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		project.WriteFile(script, R"(
			local B = {}
			Trail = Trail or ""
			function B:OnReload()
				Trail = Trail .. self.Entity.Name .. ";"
				if self.Entity.Name == "First" then Scene.FindEntityByName("Second"):Destroy() end
			end
			function B:OnDestroy() Trail = Trail .. "destroy:" .. self.Entity.Name .. ";" end
			return B
		)");
		const ScriptReloadResult result = scene.GetScriptEngine()->ReloadScripts({ script });
		CHECK(result.Instances == 1);
		CHECK(SueviteTest::Eval(scene, "Trail") == "First;destroy:Second;");
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnUpdate(Step);
		CHECK_FALSE(scene.FindEntityByName("Second"));
		scene.OnRuntimeStop();
	}

	TEST_CASE("Hot reload ends what the old top-level code started and keeps script metatables")
	{
		SueviteTest::TempProject project("ScriptHotReloadTopLevel");
		const std::string source = R"(
			Events.On("Ping", function() Pings = (Pings or 0) + 1 end)
			local State = {}
			State.__index = State
			function State:Kind() return "state" end
			local C = {}
			C.Properties = { Offset = Vec3(1, 2, 3), Count = 1 }
			function C:OnCreate() if self.Entity.Name == "Custom" then setmetatable(self, State) end end
			return C
		)";
		const std::string script = project.WriteFile("Assets/Scripts/Top.lua", source);
		Scene scene;
		Entity plain = AddScripted(scene, "Plain", script);
		Entity other = AddScripted(scene, "Other", script, { { "Extra", "not a number" } });
		Entity custom = AddScripted(scene, "Custom", script);
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		CHECK(SueviteTest::Eval(scene, "Events.Emit('Ping')") == "1");
		for (int i = 0; i < 3; i++)
		{
			project.WriteFile(script, std::string(source).replace(source.find("Count = 1"), 9, "Count = 1, Extra = 5, Spin = Vec3(0, 1, 0)"));
			const ScriptReloadResult result = engine.ReloadScripts({ script });
			REQUIRE(result.Reloaded.size() == 1);
			// The instance with a metatable of its own is left as it is, so it is not counted.
			CHECK(result.Instances == 2);
		}
		// One handler, not one per load.
		SueviteTest::Eval(scene, "Pings = 0; Events.Emit('Ping')");
		CHECK(SueviteTest::Eval(scene, "Pings") == "1");
		// A metatable the script set itself stays (and that instance gets no new fields); the class's is replaced.
		CHECK(SueviteTest::Eval(scene, "Scene.FindEntityByName('Custom'):GetScript():Kind()") == "state");
		CHECK(Field(scene, custom, "Spin").is_null());
		// Added properties: a vector of its own per instance, and the entity's override (applied as given, as at creation).
		SueviteTest::Eval(scene, "Scene.FindEntityByName('Plain'):GetScript().Spin.x = 9");
		CHECK(Field(scene, other, "Spin") == nlohmann::json({ 0.0, 1.0, 0.0 }));
		CHECK(Field(scene, plain, "Extra") == 5);
		CHECK(Field(scene, other, "Extra") == "not a number");
		scene.OnRuntimeStop();
	}

	TEST_CASE("Hot reload survives a script that replaced the package table")
	{
		SueviteTest::TempProject project("ScriptHotReloadPackage");
		const std::string script = project.WriteFile("Assets/Scripts/Odd.lua", "package = 5; local O = {} return O");
		Scene scene;
		AddScripted(scene, "Odd", script);
		scene.OnRuntimeStart();
		project.WriteFile(script, "local O = {} function O:OnReload() Reloaded = true end return O");
		CHECK(scene.GetScriptEngine()->ReloadScripts({ script, "Assets/Scripts/Other.lua" }).Reloaded.size() == 1);
		CHECK(SueviteTest::Eval(scene, "Reloaded") == "true");
		scene.OnRuntimeStop();
	}
}

TEST_SUITE("Scripting")
{
	TEST_CASE("Hot reload adds properties to an instance whose own metatable rejects writes")
	{
		SueviteTest::TempProject project("ScriptHotReloadStrict");
		// Its metatable chains to the class's, so the instance keeps working with the reloaded methods.
		const std::string strict = "local function Strict(self) local class = getmetatable(self) setmetatable(self, { __index = class.__index, __newindex = function(_, k) error('strict: ' .. k) end }) end ";
		const std::string script = project.WriteFile("Assets/Scripts/Strict.lua", strict + "local S = {} function S:OnCreate() Strict(self) end return S");
		Scene scene;
		Entity entity = AddScripted(scene, "Strict", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		project.WriteFile(script, strict + "local S = { Properties = { Added = 1 } } function S:OnCreate() Strict(self) end return S");
		// Not a crash: the property write is raw, and the instance (its own metatable) is left as it is.
		const ScriptReloadResult result = scene.GetScriptEngine()->ReloadScripts({ script });
		CHECK(result.Reloaded == std::vector<std::string>{ script });
		CHECK(result.Error.empty());
		CHECK(Field(scene, entity, "Added").is_null());
		scene.OnUpdate(Step);
		scene.OnRuntimeStop();
	}

	TEST_CASE("What a script's top level started fails alone, and a reload starts it afresh")
	{
		SueviteTest::TempProject project("ScriptTopLevelFailure");
		const std::string ticking = project.WriteFile("Assets/Scripts/Ticking.lua", "Fails = 0 Timer.Every(0.01, function() Fails = Fails + 1; error('tick fails') end) Timer.Every(0.01, function() Ticks = (Ticks or 0) + 1 end) local T = {} return T");
		const std::string handler = project.WriteFile("Assets/Scripts/Handler.lua", "Events.On('Boom', function() error('handler fails') end) Events.On('Calm', function() end) local H = {} return H");
		const std::string broken = project.WriteFile("Assets/Scripts/Broken.lua", "Events.On('Leak', function() end) error('load fails')");
		Scene scene;
		AddScripted(scene, "Ticking", ticking);
		AddScripted(scene, "Handler", handler);
		AddScripted(scene, "Broken", broken);
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		// What a script that failed to load started is gone.
		CHECK(SueviteTest::Eval(scene, "Events.Emit('Leak')") == "0");
		for (int i = 0; i < 3; i++)
			scene.OnUpdate(Step);
		// The failing timer ended alone; the other timer of the same top level runs on.
		CHECK(SueviteTest::Eval(scene, "Fails") == "1");
		CHECK(SueviteTest::Eval(scene, "Ticks") == "3");
		CHECK(SueviteTest::Eval(scene, "Events.Emit('Boom')") == "1");
		CHECK(SueviteTest::Eval(scene, "Events.Emit('Boom')") == "0");
		CHECK(SueviteTest::Eval(scene, "Events.Emit('Calm')") == "1");
		const auto mentions = [&](const std::string& text) { return std::count_if(engine.GetErrors().begin(), engine.GetErrors().end(), [&](const std::string& error) { return error.find(text) != std::string::npos; }); };
		CHECK(mentions("timer started by the top level of '" + ticking + "'") == 1);
		CHECK(mentions("event 'Boom' started by the top level of '" + handler + "'") == 1);
		// Reloaded three times: one timer runs, not one per load.
		project.WriteFile(ticking, "Fails = 0 Timer.Every(0.01, function() Fails = Fails + 1 end) local T = {} return T");
		for (int i = 0; i < 3; i++)
			REQUIRE(engine.ReloadScripts({ ticking }).Reloaded.size() == 1);
		for (int i = 0; i < 3; i++)
			scene.OnUpdate(Step);
		CHECK(SueviteTest::Eval(scene, "Fails") == "3");
		scene.OnRuntimeStop();
	}

	TEST_CASE("A module keeps what its top level started across reloads of the scripts that require it")
	{
		SueviteTest::TempProject project("ScriptHotReloadModuleOwner");
		project.WriteFile("Assets/Scripts/Bus.lua", "Loads = (Loads or 0) + 1 Events.On('Ping', function() Pings = (Pings or 0) + 1 end) return { State = {} }");
		const std::string helper = project.WriteFile("Assets/Scripts/Helper.lua", "return { Value = 1 }");
		const std::string user = project.WriteFile("Assets/Scripts/User.lua", "local Bus = require('Assets.Scripts.Bus') local Helper = require('Assets.Scripts.Helper') local U = {} function U:OnCreate() Bus.State.Seen = true end return U");
		Scene scene;
		AddScripted(scene, "User", user);
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		CHECK(SueviteTest::Eval(scene, "Events.Emit('Ping')") == "1");
		// The class that first required the module reloads: the module's handler stays (it runs once, cached).
		REQUIRE(engine.ReloadScripts({ user }).Reloaded.size() == 1);
		CHECK(SueviteTest::Eval(scene, "Events.Emit('Ping')") == "1");
		// An unrelated module changes: Bus is not loaded again, so its state and handler are kept.
		project.WriteFile(helper, "return { Value = 2 }");
		REQUIRE(engine.ReloadScripts({ helper }).Reloaded.size() == 1);
		CHECK(SueviteTest::Eval(scene, "Loads") == "1");
		CHECK(SueviteTest::Eval(scene, "tostring(require('Assets.Scripts.Bus').State.Seen)") == "true");
		CHECK(SueviteTest::Eval(scene, "Events.Emit('Ping')") == "1");
		// Bus itself changes: loaded again, its old handler ends and the new one takes over.
		project.WriteFile("Assets/Scripts/Bus.lua", "Loads = (Loads or 0) + 1 Events.On('Ping', function() Pings = (Pings or 0) + 1 end) return { State = {}, V = 2 }");
		REQUIRE(engine.ReloadScripts({ "Assets/Scripts/Bus.lua" }).Reloaded.size() == 1);
		CHECK(SueviteTest::Eval(scene, "Loads") == "2");
		CHECK(SueviteTest::Eval(scene, "Events.Emit('Ping')") == "1");
		CHECK(engine.GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("A running script whose reload a broken module failed is retried when the module is fixed")
	{
		SueviteTest::TempProject project("ScriptHotReloadStale");
		const std::string module = project.WriteFile("Assets/Scripts/Util.lua", "return { Value = 1 }");
		const std::string script = project.WriteFile("Assets/Scripts/Player.lua", "local Util = require('Assets.Scripts.Util') local P = {} function P:OnUpdate(dt) self.Value = Util.Value end return P");
		Scene scene;
		Entity entity = AddScripted(scene, "Player", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		REQUIRE(Field(scene, entity, "Value") == 1);
		ScriptEngine& engine = *scene.GetScriptEngine();
		// Broken after registering a handler: what its top level started before the error ends with the failed load.
		project.WriteFile(module, "Events.On('Leak', function() end) error('module fails')");
		ScriptReloadResult result = engine.ReloadScripts({ module });
		CHECK(SueviteTest::Eval(scene, "Events.Emit('Leak')") == "0");
		CHECK(result.Reloaded.empty());
		REQUIRE(result.Failed.size() == 1);
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Value") == 1);
		project.WriteFile(module, "return { Value = 2 }");
		result = engine.ReloadScripts({ module });
		CHECK(result.Reloaded == std::vector<std::string>{ script });
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Value") == 2);
		// An unrelated new file retries nothing.
		CHECK(engine.ReloadScripts({ "Assets/Scripts/Unused.lua" }).Reloaded.empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("A class that loads on retry but whose OnCreate fails is not counted")
	{
		SueviteTest::TempProject project("ScriptHotReloadRetryCreate");
		const std::string script = project.WriteFile("Assets/Scripts/Retry.lua", "local = broken");
		Scene scene;
		AddScripted(scene, "Retry", script);
		scene.OnRuntimeStart();
		project.WriteFile(script, "local R = {} function R:OnCreate() error('create fails') end return R");
		const ScriptReloadResult result = scene.GetScriptEngine()->ReloadScripts({ script });
		CHECK(result.Reloaded == std::vector<std::string>{ script });
		CHECK(result.Instances == 0);
		REQUIRE(result.InstanceErrors.size() == 1);
		CHECK(result.InstanceErrors[0].find("(in OnCreate)") != std::string::npos);
		scene.OnRuntimeStop();
	}
}

TEST_SUITE("Scripting")
{
	TEST_CASE("A module whose new version does not load keeps its previous version running")
	{
		SueviteTest::TempProject project("ScriptHotReloadModuleKept");
		const std::string bus = project.WriteFile("Assets/Scripts/Bus.lua", "Events.On('Ping', function() Pings = (Pings or 0) + 1 end) return { State = { Count = 1 } }");
		const std::string user = project.WriteFile("Assets/Scripts/User.lua", "local Bus = require('Assets.Scripts.Bus') local U = {} function U:OnUpdate(dt) self.Count = Bus.State.Count end return U");
		Scene scene;
		Entity entity = AddScripted(scene, "User", user);
		scene.OnRuntimeStart();
		ScriptEngine& engine = *scene.GetScriptEngine();
		scene.OnUpdate(Step);
		REQUIRE(Field(scene, entity, "Count") == 1);
		// Broken: the script keeps running with the old module, whose handler and cached table stay.
		project.WriteFile(bus, "Events.On('Ping', function() end) error('bus breaks')");
		const ScriptReloadResult broken = engine.ReloadScripts({ bus });
		CHECK(broken.Reloaded.empty());
		CHECK(broken.Failed.size() == 1);
		CHECK(SueviteTest::Eval(scene, "Events.Emit('Ping')") == "1");
		CHECK(SueviteTest::Eval(scene, "Pings") == "1");
		CHECK(SueviteTest::Eval(scene, "require('Assets.Scripts.Bus').State.Count") == "1");
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Count") == 1);
		// Fixed: the new version replaces it, and only its handler remains.
		project.WriteFile(bus, "Events.On('Ping', function() Pings = (Pings or 0) + 10 end) return { State = { Count = 2 } }");
		const ScriptReloadResult fixed = engine.ReloadScripts({ bus });
		CHECK(fixed.Reloaded == std::vector<std::string>{ user });
		SueviteTest::Eval(scene, "Pings = 0");
		CHECK(SueviteTest::Eval(scene, "Events.Emit('Ping')") == "1");
		CHECK(SueviteTest::Eval(scene, "Pings") == "10");
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Count") == 2);
		scene.OnRuntimeStop();
	}

	TEST_CASE("Hot reload finds changed modules after a script replaced the package table, and require returns every value")
	{
		SueviteTest::TempProject project("ScriptHotReloadPackageModules");
		const std::string tuning = project.WriteFile("Assets/Scripts/Tuning.lua", "return { Step = 1 }");
		const std::string script = project.WriteFile("Assets/Scripts/User.lua", R"(
			local Tuning, file = require("Assets.Scripts.Tuning")
			LoadedFrom = file
			package = nil
			local User = {}
			function User:OnCreate() self.Total = 0 end
			function User:OnUpdate(dt) self.Total = self.Total + Tuning.Step end
			return User
		)");
		Scene scene;
		Entity entity = AddScripted(scene, "User", script);
		scene.OnRuntimeStart();
		scene.OnUpdate(Step);
		REQUIRE(Field(scene, entity, "Total") == 1);
		// Lua 5.4's loader data (the file name, UTF-8) is passed through.
		const std::string loadedFrom = SueviteTest::Eval(scene, "LoadedFrom");
		std::error_code error;
		CHECK_MESSAGE(std::filesystem::equivalent(FileSystem::PathFromUtf8(loadedFrom), project.GetDirectory() / "Assets/Scripts/Tuning.lua", error), loadedFrom);
		project.WriteFile(tuning, "return { Step = 100 }");
		CHECK(scene.GetScriptEngine()->ReloadScripts({ tuning }).Reloaded == std::vector<std::string>{ script });
		scene.OnUpdate(Step);
		CHECK(Field(scene, entity, "Total") == 101);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}
}

TEST_SUITE("Scripting")
{
	TEST_CASE("Protected Lua callbacks restore clip stacks on return error timer and coroutine yield")
	{
		const std::vector<std::string> scripts = {
			"local L={} function L:OnUpdate() UI.PushClip(0,0,10,10); UI.Rect(0,0,20,20) end return L",
			"local L={} function L:OnUpdate() UI.PushClip(0,0,10,10); error('clip scope failure') end return L",
			"local L={} function L:OnCreate() Timer.After(0,function() UI.PushClip(0,0,10,10); UI.Rect(0,0,20,20) end) end return L",
			"local L={} function L:OnCreate() self:StartCoroutine(function() UI.PushClip(0,0,10,10); WaitFrames(1); UI.Rect(0,0,20,20) end) end return L",
			"local L={} function L:OnCreate() Events.On('ClipEvent',function() UI.PopClip() end) end function L:OnUpdate() UI.PushClip(0,0,10,10); Events.Emit('ClipEvent'); UI.Rect(0,0,20,20); UI.PopClip() end return L"
		};
		for (size_t index = 0; index < scripts.size(); ++index)
		{
			CAPTURE(index);
			SueviteTest::TempProject project("ScriptClipScope" + std::to_string(index));
			const auto leaky = project.WriteFile("Assets/Scripts/Leaky.lua", scripts[index]);
			const auto follower = project.WriteFile("Assets/Scripts/Follower.lua", "local F={} function F:OnUpdate() UI.Rect(200,200,20,20) end return F");
			Scene scene;
			AddScripted(scene, "Leaky", leaky);
			AddScripted(scene, "Follower", follower);
			const uint64_t cursor = Log::GetHistory().GetTotalCount();
			scene.OnRuntimeStart();
			for (int frame = 0; frame < 2; ++frame)
			{
				scene.OnUpdate(Step);
				CHECK_FALSE(GameUI::GetClip());
				std::vector<UIDrawCommand> commands;
				GameUI::AppendCommands(commands);
				bool found = false;
				for (const auto& command : commands)
				{
					if (command.Position == glm::vec2(200, 200))
					{
						found = true;
						CHECK_FALSE(command.Clip);
					}
					if (index == 4 && command.Position == glm::vec2(0))
					{
						REQUIRE(command.Clip);
						CHECK(command.Clip->Size == glm::vec2(10));
					}
				}
				CHECK(found);
			}
			uint64_t next = 0;
			const auto messages = Log::GetHistory().GetMessagesSince(cursor, next);
			CHECK(std::count_if(messages.begin(), messages.end(), [](const auto& entry) { return entry.Text.find("restored the caller's clip stack") != std::string::npos && entry.Text.find("Leaky.lua") != std::string::npos; }) == 1);
			scene.OnRuntimeStop();
		}
	}
}

TEST_SUITE("Scripting")
{
	TEST_CASE("clip leak warnings distinguish callbacks and reset after script reload")
	{
		SueviteTest::TempProject project("ClipWarningReload");
		const auto path = project.WriteFile("Assets/Scripts/ClipWarnings.lua", "local S={} function S:OnUpdate() UI.PushClip(0,0,10,10) end function S:OnLateUpdate() UI.PushClip(1,1,10,10) end return S");
		Scene scene;
		AddScripted(scene, "Leaky callbacks", path);
		scene.OnRuntimeStart();
		const uint64_t before = Log::GetHistory().GetTotalCount();
		scene.OnUpdate(Step);
		scene.OnUpdate(Step);
		uint64_t next = 0;
		auto messages = Log::GetHistory().GetMessagesSince(before, next);
		const auto count = [](const auto& entries, const std::string& callback) {
			return std::count_if(entries.begin(), entries.end(), [&](const auto& entry) { return entry.Text.find("ClipWarnings.lua") != std::string::npos && entry.Text.find(callback + " (entity") != std::string::npos && entry.Text.find("restored the caller's clip stack") != std::string::npos; });
		};
		CHECK(count(messages, "OnUpdate") == 1);
		CHECK(count(messages, "OnLateUpdate") == 1);
		scene.GetScriptEngine()->ReloadScripts({ path });
		scene.OnUpdate(Step);
		messages = Log::GetHistory().GetMessagesSince(next, next);
		CHECK(count(messages, "OnUpdate") == 1);
		CHECK(count(messages, "OnLateUpdate") == 1);
		CHECK_FALSE(GameUI::GetClip());
		scene.OnRuntimeStop();
	}

	TEST_CASE("clip leak diagnostic capacity reports suppression once and reset permits warnings again")
	{
		GameUI::BeginFrame();
		ScriptContext context;
		const uint64_t before = Log::GetHistory().GetTotalCount();
		for (size_t i = 0; i < ScriptContext::MaxClipLeakWarnings + 3; ++i)
		{
			const std::string callback = "capacity callback " + std::to_string(i);
			ScriptOwnerScope scope(context, UUID(1234), callback.c_str());
			REQUIRE(GameUI::PushClip({ { 0, 0 }, { 10, 10 } }));
		}
		uint64_t next = 0;
		auto messages = Log::GetHistory().GetMessagesSince(before, next);
		CHECK(std::count_if(messages.begin(), messages.end(), [](const auto& entry) { return entry.Text.find("capacity callback") != std::string::npos && entry.Text.find("restored the caller's clip stack") != std::string::npos; }) == ScriptContext::MaxClipLeakWarnings);
		CHECK(std::count_if(messages.begin(), messages.end(), [](const auto& entry) { return entry.Text.find("clip leak diagnostic limit") != std::string::npos; }) == 1);
		context.ResetClipLeakWarnings();
		{
			ScriptOwnerScope scope(context, UUID(1234), "capacity callback 0");
			REQUIRE(GameUI::PushClip({ { 0, 0 }, { 10, 10 } }));
		}
		messages = Log::GetHistory().GetMessagesSince(next, next);
		CHECK(std::count_if(messages.begin(), messages.end(), [](const auto& entry) { return entry.Text.find("capacity callback 0") != std::string::npos; }) == 1);
		CHECK_FALSE(GameUI::GetClip());
	}

	TEST_CASE("console execution restores caller clips on return and errors")
	{
		Scene scene;
		scene.OnRuntimeStart();
		GameUI::BeginFrame();
		REQUIRE(GameUI::PushClip({ { 20, 30 }, { 100, 80 } }));
		const auto initial = GameUI::GetClip();
		std::string result;
		const uint64_t before = Log::GetHistory().GetTotalCount();
		CHECK(scene.GetScriptEngine()->ExecuteString("UI.PushClip(0,0,5,5); return 42", result));
		CHECK(result == "42");
		CHECK(GameUI::GetClip() == initial);
		CHECK_FALSE(scene.GetScriptEngine()->ExecuteString("UI.PushClip(0,0,5,5); error('console clip failure')", result));
		CHECK(result.find("console clip failure") != std::string::npos);
		CHECK(GameUI::GetClip() == initial);
		CHECK(scene.GetScriptEngine()->ExecuteString("UI.PopClip(); return true", result));
		CHECK(GameUI::GetClip() == initial);
		uint64_t next = 0;
		const auto messages = Log::GetHistory().GetMessagesSince(before, next);
		CHECK(std::count_if(messages.begin(), messages.end(), [](const auto& entry) { return entry.Text.find("console (entity 0)") != std::string::npos && entry.Text.find("restored the caller's clip stack") != std::string::npos; }) == 1);
		REQUIRE(GameUI::PopClip());
		scene.OnRuntimeStop();
	}
}
