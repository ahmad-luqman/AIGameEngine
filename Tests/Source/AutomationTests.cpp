#include <doctest/doctest.h>

#include <Suevite/Asset/AssetManager.h>
#include <Suevite/Asset/ImageUtils.h>
#include <Suevite/Core/JobSystem.h>

#include <Suevite/Automation/AutomationSession.h>
#include <Suevite/Automation/CommandRegistry.h>
#include <Suevite/Automation/McpServer.h>
#include <Suevite/Automation/AutomationConnection.h>
#include <Suevite/Automation/EditorPreferences.h>
#include <Suevite/Core/JsonUtils.h>
#include <Suevite/Core/FileSystem.h>
#include <Suevite/Core/Input.h>
#include <Suevite/Core/Log.h>
#include <Suevite/Core/Platform.h>
#include <Suevite/Project/Project.h>
#include <Suevite/Renderer/GpuMemory.h>
#include <Suevite/Project/ProjectTemplates.h>
#include <Suevite/Scene/Entity.h>
#include <Suevite/Scene/Scene.h>
#include <Suevite/UI/GameUI.h>

#include "AutomationTestUtils.h"
#include "TestUtils.h"

#include <spdlog/fmt/fmt.h>

#include <limits>

using namespace Suevite;
using json = nlohmann::json;

namespace {

	using SueviteTest::Run;
	using SueviteTest::RunError;
	using SueviteTest::SendLine;

}

TEST_SUITE("Automation")
{
	TEST_CASE("Scene info reports Animator authoring warnings without requiring Play")
	{
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "scene.new", { { "name", "AnimationWarnings" }, { "empty", true } });
		Run(registry, session, "entity.create", { { "name", "EmptyRig" } });
		Run(registry, session, "component.set", { { "entity", "EmptyRig" }, { "component", "Animator" }, { "data", json::object() } });
		const auto warnings = Run(registry, session, "scene.info")["animationWarnings"];
		REQUIRE(warnings.size() == 1);
		CHECK(warnings[0]["name"] == "EmptyRig");
		CHECK(warnings[0]["message"] == "Animator Mesh is empty");
	}
	TEST_CASE("Scene info and the log can fail a batch on warnings")
	{
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "scene.new", { { "name", "Clean" }, { "empty", true } });
		CHECK(Run(registry, session, "scene.info", { { "assertNoAnimationWarnings", true } })["animationWarnings"].empty());
		Run(registry, session, "entity.create", { { "name", "EmptyRig" } });
		Run(registry, session, "component.set", { { "entity", "EmptyRig" }, { "component", "Animator" }, { "data", json::object() } });
		CHECK(RunError(registry, session, "scene.info", { { "assertNoAnimationWarnings", true } }) == "1 animation warning(s): EmptyRig: Animator Mesh is empty");
		CHECK(Run(registry, session, "scene.info", { { "assertNoAnimationWarnings", false } })["animationWarnings"].size() == 1);

		const auto cursor = Run(registry, session, "log.get")["next"];
		SV_CORE_INFO("an info line");
		CHECK(Run(registry, session, "log.get", { { "since", cursor }, { "assertNoWarnings", true } })["messages"].size() == 1);
		SV_CORE_WARN("a warning line");
		// errorsOnly filters what is returned, not what the assertion looks at.
		const std::string error = RunError(registry, session, "log.get", { { "since", cursor }, { "errorsOnly", true }, { "assertNoWarnings", true } });
		CHECK(error.starts_with("1 warning(s) or worse logged: [warn] a warning line (next "));
		// Many warnings: the first 20 are named.
		const auto many = Run(registry, session, "log.get")["next"];
		for (int i = 0; i < 25; i++)
			SV_CORE_WARN("warning {}", i);
		const std::string listed = RunError(registry, session, "log.get", { { "since", many }, { "assertNoWarnings", true } });
		CHECK(listed.starts_with("25 warning(s) or worse logged: [warn] warning 0; "));
		CHECK(listed.find("[warn] warning 19; and 5 more (next ") != std::string::npos);
		// Messages the history no longer holds cannot be checked.
		const auto old = Run(registry, session, "log.get")["next"];
		for (int i = 0; i < 2100; i++)
			SV_CORE_INFO("filler {}", i);
		CHECK(RunError(registry, session, "log.get", { { "since", old }, { "assertNoWarnings", true } }).starts_with("52 message(s) since "));
	}
	TEST_CASE("Protocol: unknown commands, malformed requests, batches")
	{
		CommandRegistry registry;
		AutomationSession session;
		CHECK(RunError(registry, session, "does.not.exist").find("unknown command") != std::string::npos);
		const json bad = registry.HandleRequest(session, json::array({ 42, { { "command", "help" } } }));
		REQUIRE(bad.is_array());
		CHECK(bad[0]["ok"] == false);
		CHECK(bad[1]["ok"] == true);
		CHECK(Run(registry, session, "help")["commands"].size() == registry.GetCommands().size());
		CHECK(Run(registry, session, "component.types")["components"].size() > 10);
		CHECK(RunError(registry, session, "entity.create", { { "name", 5 } }).find("must be a string") != std::string::npos);
	}

	// Regression: nested batches recursed once per nesting level, so deep input could overflow the stack.
	TEST_CASE("Nested batches are rejected without recursion")
	{
		CommandRegistry registry;
		AutomationSession session;
		// Built by moving (copying a json value is itself recursive); parsed requests are depth-limited by
		// ParseJson, but HandleRequest must not depend on that.
		json deep = json::array();
		deep.push_back({ { "command", "help" } });
		for (int i = 0; i < 100000; i++)
		{
			json wrapper = json::array();
			wrapper.push_back(std::move(deep));
			deep = std::move(wrapper);
		}
		json batch = json::array();
		batch.push_back(std::move(deep));
		batch.push_back({ { "command", "scene.hash" } });
		const json responses = registry.HandleRequest(session, batch);
		REQUIRE(responses.size() == 2);
		CHECK(responses[0]["ok"] == false);
		CHECK(responses[0]["error"] == "batches cannot be nested");
		CHECK(responses[1]["ok"] == true);
	}

	TEST_CASE("The render scale is a validated project setting that survives save and load")
	{
		SueviteTest::TempProject temp("RenderScaleProject");
		REQUIRE(temp.IsValid());
		CommandRegistry registry;
		AutomationSession session;
		CHECK(Run(registry, session, "project.info")["renderScale"] == 1.0);
		Run(registry, session, "project.set", { { "renderScale", 0.75 } });
		CHECK(Run(registry, session, "project.info")["renderScale"] == 0.75);
		for (const json& bad : { json(0.1), json(2.5), json("half"), json(-1) })
		{
			INFO(bad.dump());
			CHECK(RunError(registry, session, "project.set", { { "renderScale", bad } }).find("renderScale") != std::string::npos);
		}
		CHECK(Run(registry, session, "project.info")["renderScale"] == 0.75);

		std::string error;
		const Ref<Project> loaded = Project::Load(temp.GetDirectory(), error);
		REQUIRE(loaded);
		CHECK(loaded->GetConfig().Graphics.RenderScale == 0.75f);

		// Older project files have no RenderScale: full resolution.
		temp.WriteFile(Project::FileName, R"({"Name": "Old"})");
		REQUIRE(Project::Load(temp.GetDirectory(), error));
		CHECK(Project::Load(temp.GetDirectory(), error)->GetConfig().Graphics.RenderScale == 1.0f);
		for (const char* bad : { R"({"RenderScale": 0})", R"({"RenderScale": 3})", R"({"RenderScale": "1"})", R"({"RenderScale": 1e300})" })
		{
			INFO(bad);
			temp.WriteFile(Project::FileName, bad);
			CHECK_FALSE(Project::Load(temp.GetDirectory(), error));
			CHECK(error.find("RenderScale") != std::string::npos);
		}
	}

	TEST_CASE("The script instruction limit is a validated project setting")
	{
		SueviteTest::TempProject temp("InstructionLimitProject");
		REQUIRE(temp.IsValid());
		CommandRegistry registry;
		AutomationSession session;
		CHECK(Run(registry, session, "project.info")["scriptInstructionLimit"] == DefaultScriptInstructionLimit);
		Run(registry, session, "project.set", { { "scriptInstructionLimit", 5000 } });
		CHECK(Run(registry, session, "project.info")["scriptInstructionLimit"] == 5000);
		CHECK(Project::GetActiveScriptInstructionLimit() == 5000);
		CHECK(ScriptEngine::GetInstructionLimit() == 5000);
		Run(registry, session, "project.set", { { "scriptInstructionLimit", 0 } });
		CHECK(Project::GetActiveScriptInstructionLimit() == 0);
		for (const json& bad : { json(-1), json(4294967296), json(1.5), json("7") })
			CHECK(RunError(registry, session, "project.set", { { "scriptInstructionLimit", bad } }).find("scriptInstructionLimit") != std::string::npos);
	}

	TEST_CASE("The random seed is a validated project setting that survives save and load")
	{
		SueviteTest::TempProject temp("RandomSeedProject");
		REQUIRE(temp.IsValid());
		CommandRegistry registry;
		AutomationSession session;
		CHECK(Run(registry, session, "project.info")["randomSeed"] == Random::DefaultSeed);
		CHECK(Project::GetActiveRandomSeed() == Random::DefaultSeed);
		Run(registry, session, "project.set", { { "randomSeed", 4294967295u } });
		CHECK(Run(registry, session, "project.info")["randomSeed"] == 4294967295u);
		CHECK(Project::GetActiveRandomSeed() == 4294967295u);
		for (const json& bad : { json(-1), json(4294967296), json(1.5), json("7") })
		{
			INFO(bad.dump());
			CHECK(RunError(registry, session, "project.set", { { "randomSeed", bad } }).find("randomSeed") != std::string::npos);
		}
		Run(registry, session, "project.set", { { "randomSeed", 7 } });

		std::string error;
		const Ref<Project> loaded = Project::Load(temp.GetDirectory(), error);
		REQUIRE(loaded);
		CHECK(loaded->GetConfig().RandomSeed == 7u);

		// Older project files have no seed: the default, so their games play as before.
		temp.WriteFile(Project::FileName, R"({"Name": "Old"})");
		REQUIRE(Project::Load(temp.GetDirectory(), error));
		CHECK(Project::Load(temp.GetDirectory(), error)->GetConfig().RandomSeed == Random::DefaultSeed);
		temp.WriteFile(Project::FileName, R"({"RandomSeed": 0})");
		REQUIRE(Project::Load(temp.GetDirectory(), error));
		CHECK(Project::Load(temp.GetDirectory(), error)->GetConfig().RandomSeed == 0u);
		temp.WriteFile(Project::FileName, R"({"RandomSeed": 4294967295})");
		REQUIRE(Project::Load(temp.GetDirectory(), error));
		CHECK(Project::Load(temp.GetDirectory(), error)->GetConfig().RandomSeed == 4294967295u);
		for (const char* bad : { R"({"RandomSeed": -1})", R"({"RandomSeed": 4294967296})", R"({"RandomSeed": 18446744073709551615})", R"({"RandomSeed": 2.5})", R"({"RandomSeed": "1"})" })
		{
			INFO(bad);
			temp.WriteFile(Project::FileName, bad);
			CHECK_FALSE(Project::Load(temp.GetDirectory(), error));
			CHECK(error.find("RandomSeed") != std::string::npos);
		}
		Project::SetActive(nullptr);
		CHECK(Project::GetActiveRandomSeed() == Random::DefaultSeed);
	}

	TEST_CASE("Dynamic resolution settings are validated project settings that survive save and load")
	{
		SueviteTest::TempProject temp("DynamicResolutionProject");
		REQUIRE(temp.IsValid());
		CommandRegistry registry;
		AutomationSession session;
		json info = Run(registry, session, "project.info");
		CHECK(info["dynamicResolution"] == false);
		CHECK(info["targetFrameRate"] == 60.0);
		CHECK(info["minRenderScale"] == 0.5);

		CHECK_FALSE(Run(registry, session, "project.set", { { "dynamicResolution", true }, { "targetFrameRate", 120 }, { "minRenderScale", 0.75 } }).contains("warnings"));
		info = Run(registry, session, "project.info");
		CHECK(info["dynamicResolution"] == true);
		CHECK(info["targetFrameRate"] == 120.0);
		CHECK(info["minRenderScale"] == 0.75);

		// A bad value anywhere leaves every setting untouched.
		const std::vector<std::pair<const char*, json>> bad = { { "dynamicResolution", json(1) }, { "targetFrameRate", json(5) }, { "targetFrameRate", json(2000) }, { "targetFrameRate", json("60") }, { "minRenderScale", json(0.1) }, { "minRenderScale", json(3) } };
		for (const auto& [name, value] : bad)
		{
			INFO(name << " = " << value.dump());
			CHECK(RunError(registry, session, "project.set", { { "renderScale", 0.5 }, { name, value } }).find(name) != std::string::npos);
		}
		info = Run(registry, session, "project.info");
		CHECK(info["renderScale"] == 1.0);
		CHECK(info["dynamicResolution"] == true);

		std::string error;
		const Ref<Project> loaded = Project::Load(temp.GetDirectory(), error);
		REQUIRE(loaded);
		const DynamicResolutionSettings expected{ true, 120.0f, 0.75f };
		CHECK(loaded->GetConfig().Graphics.DynamicResolution == expected);

		// Valid but useless: a minimum at or above the render scale leaves nothing to adjust, which headless
		// hosts (no renderer to warn) learn from the result.
		const json warned = Run(registry, session, "project.set", { { "renderScale", 0.75 } });
		REQUIRE(warned.contains("warnings"));
		CHECK(warned["warnings"][0].get<std::string>().find("nothing to adjust") != std::string::npos);
		CHECK_FALSE(Run(registry, session, "project.set", { { "renderScale", 1.0 } }).contains("warnings"));

		// Older project files have none of the keys: off, 60 frames per second, half resolution at worst.
		temp.WriteFile(Project::FileName, R"({"Name": "Old"})");
		const Ref<Project> old = Project::Load(temp.GetDirectory(), error);
		REQUIRE(old);
		CHECK(old->GetConfig().Graphics.DynamicResolution == DynamicResolutionSettings{});
		CHECK(old->GetConfig().Graphics.VSync);
		CHECK(old->GetConfig().Graphics.ShadowQuality == GraphicsQuality::High);
		CHECK(old->GetConfig().Graphics.SSAOQuality == GraphicsQuality::High);
		for (const char* file : { R"({"DynamicResolution": 1})", R"({"DynamicResolution": {"Enabled": true}})", R"({"TargetFrameRate": 0})", R"({"TargetFrameRate": 1e300})", R"({"TargetFrameRate": "60"})", R"({"MinRenderScale": 0.2})", R"({"MinRenderScale": null})" })
		{
			INFO(file);
			temp.WriteFile(Project::FileName, file);
			CHECK_FALSE(Project::Load(temp.GetDirectory(), error));
			CHECK(error.find("invalid project file") != std::string::npos);
			// The message names the key.
			CHECK((error.find("DynamicResolution") != std::string::npos || error.find("TargetFrameRate") != std::string::npos || error.find("MinRenderScale") != std::string::npos));
		}
		// The range bounds themselves are valid.
		for (const char* file : { R"({"TargetFrameRate": 10, "MinRenderScale": 0.25})", R"({"TargetFrameRate": 1000, "MinRenderScale": 2})" })
		{
			INFO(file);
			temp.WriteFile(Project::FileName, file);
			CHECK(Project::Load(temp.GetDirectory(), error));
		}
	}

	TEST_CASE("asset.preload reports async progress and joins mesh and texture dependencies")
	{
		SueviteTest::TempProject project("PreloadCommands");
		CommandRegistry registry;
		AutomationSession session;
		AssetManager::Clear();
		const auto pending = Run(registry, session, "asset.preload", { { "paths", { "builtin://Cube" } } });
		CHECK(pending[0]["status"] == "pending");
		JobSystem::Get().WaitIdle();
		CHECK(Run(registry, session, "asset.preload", { { "paths", { "builtin://Cube" } } })[0]["status"] == "ready");
		std::filesystem::copy_file(std::filesystem::path(SUEVITE_TEST_DATA_DIR) / "FeatureTest/Assets/Models/TexturedCube.glb", project.GetDirectory() / "Assets/model.glb");
		const auto embedded = Run(registry, session, "asset.preload", { { "paths", { "Assets/model.glb", "Assets/model.glb#image/0", "builtin://Sphere", "builtin://Plane" } }, { "wait", true } });
		REQUIRE(embedded.size() == 4);
		for (const auto& item : embedded)
			CHECK(item["status"] == "ready");
		Run(registry, session, "asset.preload", { { "paths", { "Assets/poll-missing.png" } } });
		JobSystem::Get().WaitIdle();
		CHECK(Run(registry, session, "asset.preload", { { "paths", { "Assets/poll-missing.png" } } })[0]["status"] == "failed");
		const auto ready = Run(registry, session, "asset.preload", { { "paths", { "builtin://Cube", "Assets/missing.png" } }, { "wait", true } });
		CHECK(ready[0]["status"] == "ready");
		CHECK(ready[1]["status"] == "failed");
		CHECK_FALSE(ready[1]["error"].get<std::string>().empty());
		const auto memory = Run(registry, session, "memory.stats");
		CHECK(memory["assets"]["bytes"].get<uint64_t>() > 0);
		CHECK(memory["assets"]["peakBytes"] >= memory["assets"]["bytes"]);
		CHECK(memory.contains("lua"));
		CHECK(memory.contains("gpuBuffers"));
		CHECK(memory.contains("gpuTextures"));
		CHECK(memory["gpuMemory"].is_null()); // No GPU in use here.
		AssetManager::Clear();
		CHECK(RunError(registry, session, "asset.preload", { { "paths", { "builtin://Cube", "Assets/unsupported.lua" } } }).find("unsupported") != std::string::npos);
		CHECK(AssetManager::GetLoadedKeys().empty());
		CHECK(RunError(registry, session, "asset.preload", { { "paths", { "../outside.png" } } }).find("project") != std::string::npos);
		CHECK(RunError(registry, session, "asset.preload", { { "paths", "bad" } }).find("array") != std::string::npos);
		CHECK(Run(registry, session, "asset.preload", { { "paths", json::array() } }).empty());
	}

	TEST_CASE("render.stats reports the host's renderer statistics and needs a host that renders")
	{
		CommandRegistry registry;
		AutomationSession session;
		CHECK(RunError(registry, session, "render.stats").find("host that renders") != std::string::npos);
		CHECK(RunError(registry, session, "render.stats").find("'cli'") != std::string::npos);

		session.RenderStats = [](json& stats, std::string&) {
			stats = { { "drawCalls", 3 } };
			return true;
		};
		CHECK(Run(registry, session, "render.stats")["drawCalls"] == 3);
		CHECK(Run(registry, session, "render.stats")["memory"].contains("assets"));
		GpuMemoryStatistics gpu;
		gpu.SharedResources = 3;
		gpu.LimitBytes = 1 << 20;
		session.GpuMemoryStats = [&] { return ToJson(gpu); };
		CHECK(Run(registry, session, "memory.stats")["gpuMemory"]["sharedResources"] == 3);
		CHECK(Run(registry, session, "memory.stats")["gpuMemory"]["driver"].is_null());
		gpu.Driver = GpuMemoryBudget{ 5, 7 };
		const json memory = Run(registry, session, "render.stats")["memory"]["gpuMemory"];
		CHECK(memory["limitBytes"] == 1 << 20);
		CHECK(memory["driver"] == json{ { "usageBytes", 5 }, { "budgetBytes", 7 } });
		CHECK(RunError(registry, session, "render.stats", { { "frames", 1 } }).find("frames") != std::string::npos);
		session.RenderStats = [](json&, std::string& error) {
			error = "renderer gone";
			return false;
		};
		CHECK(RunError(registry, session, "render.stats") == "renderer gone");
	}

	TEST_CASE("Build, save, reopen and export a project through commands")
	{
		SueviteTest::TempProject temp("AutomationProject");
		Project::SetActive(nullptr);
		const auto directory = temp.GetDirectory() / "Game";
		CommandRegistry registry;
		AutomationSession session;

		Run(registry, session, "project.create", { { "path", directory.string() }, { "name", "Demo" } });
		Run(registry, session, "scene.new", { { "name", "Main" } });
		CHECK(Run(registry, session, "entity.list")["entities"].size() == 3);

		const json player = Run(registry, session, "entity.create", { { "name", "Player" }, { "components", { { "Mesh", { { "Mesh", "builtin://Capsule" } } }, { "Transform", { { "Translation", { 0, 1, 0 } } } } } } });
		CHECK(player["components"].size() == 3);
		const json gun = Run(registry, session, "entity.create", { { "name", "Gun" }, { "parent", "Player" } });
		CHECK(gun["parent"] == player["id"]);

		Run(registry, session, "component.set", { { "entity", "Player" }, { "component", "RigidBody" }, { "data", { { "Type", "Dynamic" }, { "Mass", 70 } } } });
		CHECK(Run(registry, session, "component.get", { { "entity", player["id"] }, { "component", "RigidBody" } })["Mass"] == 70.0);
		CHECK(RunError(registry, session, "component.set", { { "entity", "Player" }, { "component", "RigidBody" }, { "data", { { "Mas", 1 } } } }).find("unknown field") != std::string::npos);
		CHECK(RunError(registry, session, "component.remove", { { "entity", "Player" }, { "component", "Transform" } }).find("cannot be removed") != std::string::npos);

		// Entity reference fields accept names as well as IDs; files keep the ID.
		const json joint = Run(registry, session, "component.set", { { "entity", "Gun" }, { "component", "Joint" }, { "data", { { "ConnectedEntity", "Player" } } } });
		CHECK(joint["ConnectedEntity"] == player["id"]);
		const json door = Run(registry, session, "entity.create", { { "name", "Door" }, { "components", { { "Joint", { { "Type", "Hinge" }, { "ConnectedEntity", "Player" } } } } } });
		CHECK(Run(registry, session, "component.get", { { "entity", door["id"] }, { "component", "Joint" } })["ConnectedEntity"] == player["id"]);
		CHECK(RunError(registry, session, "component.set", { { "entity", "Gun" }, { "component", "Joint" }, { "data", { { "ConnectedEntity", "Nobody" } } } }).find("no entity named") != std::string::npos);
		// A joint entity names the body it moves the same way.
		const json rope = Run(registry, session, "entity.create", { { "name", "Rope" }, { "parent", "Player" }, { "components", { { "Joint", { { "BodyEntity", "Player" }, { "ConnectedEntity", "Gun" } } } } } });
		const json ropeJoint = Run(registry, session, "component.get", { { "entity", rope["id"] }, { "component", "Joint" } });
		CHECK(ropeJoint["BodyEntity"] == player["id"]);
		CHECK(ropeJoint["ConnectedEntity"] == gun["id"]);
		CHECK(RunError(registry, session, "component.set", { { "entity", "Rope" }, { "component", "Joint" }, { "data", { { "BodyEntity", "Nobody" } } } }).find("no entity named") != std::string::npos);
		Run(registry, session, "entity.destroy", { { "entity", "Rope" } });
		const size_t entityCount = Run(registry, session, "entity.list")["entities"].size();
		CHECK(RunError(registry, session, "entity.create", { { "name", "Orphan" }, { "components", { { "Joint", { { "ConnectedEntity", "Nobody" } } } } } }).find("no entity named") != std::string::npos);
		CHECK(Run(registry, session, "entity.list")["entities"].size() == entityCount);
		// Numeric IDs are checked too; 0 means "none" (the world for joints).
		CHECK(RunError(registry, session, "component.set", { { "entity", "Gun" }, { "component", "Joint" }, { "data", { { "ConnectedEntity", 123456789 } } } }).find("no entity with ID") != std::string::npos);
		CHECK(Run(registry, session, "component.set", { { "entity", "Gun" }, { "component", "Joint" }, { "data", { { "ConnectedEntity", 0 } } } })["ConnectedEntity"] == 0);
		// A name in the components of entity.create never resolves to the entity being created.
		CHECK(RunError(registry, session, "entity.create", { { "name", "Self" }, { "components", { { "Joint", { { "ConnectedEntity", "Self" } } } } } }).find("no entity named 'Self'") != std::string::npos);
		Run(registry, session, "entity.destroy", { { "entity", "Door" } });
		CHECK(RunError(registry, session, "entity.get", { { "entity", "Nobody" } }).find("no entity named") != std::string::npos);
		CHECK(RunError(registry, session, "entity.set_parent", { { "entity", "Player" }, { "parent", "Gun" } }).find("descendants") != std::string::npos);

		Run(registry, session, "entity.duplicate", { { "entity", "Gun" }, { "name", "Gun2" } });
		Run(registry, session, "entity.rename", { { "entity", "Gun2" }, { "name", "Sword" } });
		Run(registry, session, "entity.set_parent", { { "entity", "Sword" }, { "parent", "Player" }, { "keepWorld", false } });
		Run(registry, session, "prefab.create", { { "entity", "Player" }, { "path", "Assets/Prefabs/Player.bprefab" } });
		const json clone = Run(registry, session, "prefab.instantiate", { { "path", "Assets/Prefabs/Player.bprefab" }, { "position", { 5, 0, 0 } } });
		CHECK(Run(registry, session, "entity.transform", { { "entity", clone["id"] } })["world"]["Translation"][0] == 5.0);
		Run(registry, session, "scene.settings", { { "Renderer", { { "Exposure", 1.5 } } }, { "Physics", { { "Gravity", { 0, -20, 0 } } } } });
		CHECK(RunError(registry, session, "scene.settings", { { "Renderer", { { "Exposur", 1 } } } }).find("Exposur") != std::string::npos);

		CHECK(Run(registry, session, "scene.get")["Renderer"]["FSR1Enabled"] == false);
		for (float sharpness : { 0.0f, 0.2f, 2.0f })
		{
			Run(registry, session, "scene.settings", { { "Renderer", { { "FSR1Enabled", true }, { "FSR1Sharpness", sharpness } } } });
			CHECK(Run(registry, session, "scene.get")["Renderer"]["FSR1Sharpness"] == sharpness);
		}
		for (const json& value : { json(-0.01), json(2.01), json("sharp"), json(true), json(1e100) })
		{
			CHECK(RunError(registry, session, "scene.settings", { { "Renderer", { { "FSR1Enabled", false }, { "FSR1Sharpness", value } } } }).find("FSR1Sharpness") != std::string::npos);
			CHECK(Run(registry, session, "scene.get")["Renderer"]["FSR1Enabled"] == true);
			CHECK(Run(registry, session, "scene.get")["Renderer"]["FSR1Sharpness"] == 2.0f);
		}
		CHECK(RunError(registry, session, "scene.settings", { { "Renderer", { { "FSR1Enabled", 1 } } } }).find("FSR1Enabled") != std::string::npos);

		CHECK(Run(registry, session, "scene.info")["dirty"] == true);
		CHECK(RunError(registry, session, "scene.save").find("never been saved") != std::string::npos);
		CHECK(RunError(registry, session, "scene.save", { { "path", "../escape.bscene" } }).find("inside the project") != std::string::npos);
		Run(registry, session, "scene.save", { { "path", "Assets/Scenes/Main.bscene" } });
		Run(registry, session, "project.set", { { "startScene", "Assets/Scenes/Main.bscene" } });
		const json layers = json::parse(R"({"Names": ["Default", "Player", "Pickup"], "IgnoredPairs": [["Player", "Pickup"]]})");
		Run(registry, session, "project.set", { { "physicsLayers", layers } });
		CHECK(Run(registry, session, "project.info")["physicsLayers"] == layers);
		CHECK(RunError(registry, session, "project.set", { { "name", "Renamed" }, { "physicsLayers", { { "Names", { "Player" } } } } }).find("Default") != std::string::npos);
		CHECK(Run(registry, session, "project.info")["name"] == "Demo");
		// Every parameter is validated before any is applied.
		CHECK(RunError(registry, session, "project.set", { { "name", "Renamed" }, { "windowWidth", 1 } }).find("windowWidth") != std::string::npos);
		CHECK(Run(registry, session, "project.info")["name"] == "Demo");
		// Removing a layer that a body uses is reported right away, by project.set and scene.info.
		Run(registry, session, "component.set", { { "entity", player["id"] }, { "component", "RigidBody" }, { "data", { { "Layer", "Pickup" } } } });
		CHECK(Run(registry, session, "scene.info")["unknownPhysicsLayers"].empty());
		const json stranded = Run(registry, session, "project.set", { { "physicsLayers", { { "Names", { "Default", "Player" } } } } })["unknownPhysicsLayers"];
		REQUIRE(stranded.size() == 1);
		CHECK(stranded[0]["name"] == "Player");
		CHECK(stranded[0]["layer"] == "Pickup");
		CHECK(stranded[0]["entity"] == player["id"]);
		CHECK(Run(registry, session, "scene.info")["unknownPhysicsLayers"] == stranded);
		// A character controller replaces the RigidBody, so only the controller's layer counts.
		Run(registry, session, "component.set", { { "entity", player["id"] }, { "component", "CharacterController" }, { "data", { { "Layer", "Player" } } } });
		CHECK(Run(registry, session, "scene.info")["unknownPhysicsLayers"].empty());
		Run(registry, session, "component.remove", { { "entity", player["id"] }, { "component", "CharacterController" } });
		CHECK(Run(registry, session, "scene.info")["unknownPhysicsLayers"] == stranded);
		CHECK(Run(registry, session, "project.set", { { "physicsLayers", layers } })["unknownPhysicsLayers"].empty());

		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/Hello.lua" }, { "content", "return { Properties = { Speed = 3 } }" } });
		CHECK(Run(registry, session, "script.check", { { "path", "Assets/Scripts/Hello.lua" } })["properties"]["Speed"] == 3);
		CHECK(Run(registry, session, "asset.read", { { "path", "Assets/Scripts/Hello.lua" } })["content"].get<std::string>().find("Speed") != std::string::npos);
		CHECK(Run(registry, session, "asset.list", { { "extensions", { ".lua" } } })["assets"].size() == 1);

		// Reopen from disk.
		AutomationSession reopened;
		const json opened = Run(registry, reopened, "project.open", { { "path", directory.string() } });
		CHECK(opened["scene"] == "Assets/Scenes/Main.bscene");
		CHECK(Run(registry, reopened, "entity.list", { { "nameContains", "Player" } })["entities"].size() == 2);
		CHECK(Run(registry, reopened, "scene.get")["Renderer"]["Exposure"] == 1.5);
		CHECK(Run(registry, reopened, "scene.get")["Renderer"]["FSR1Enabled"] == true);
		CHECK(Run(registry, reopened, "scene.get")["Renderer"]["FSR1Sharpness"] == 2.0f);
		CHECK(Run(registry, reopened, "project.info")["physicsLayers"] == layers);

		CHECK(RunError(registry, reopened, "render.screenshot", { { "path", "x.png" } }).find("host that renders") != std::string::npos);
	}

	TEST_CASE("project.create starts from an empty, basic or starter template")
	{
		SueviteTest::TempProject temp("ProjectTemplates");
		Project::SetActive(nullptr);
		CommandRegistry registry;
		AutomationSession session;
		const auto create = [&](const char* name, const json& templateName) {
			return Run(registry, session, "project.create", { { "path", FileSystem::PathToUtf8(temp.GetDirectory() / name) }, { "name", name }, { "template", templateName } });
		};

		CHECK(create("Empty", nullptr)["scene"] == "");
		CHECK(session.GetScenePath().empty());
		CHECK(session.GetEditScene()->GetEntityCount() == 0);

		CHECK(create("Basic", "basic")["scene"] == "Assets/Scenes/Main.bscene");
		CHECK(session.GetScenePath() == "Assets/Scenes/Main.bscene");
		CHECK_FALSE(session.IsDirty());
		CHECK(Project::GetActive()->GetConfig().StartScene == "Assets/Scenes/Main.bscene");
		CHECK(Run(registry, session, "entity.list")["entities"].size() == 4);
		// The files are the session's own, not changes someone made.
		CHECK(Run(registry, session, "asset.refresh")["changes"].empty());
		// The ground's top is at height 0, and things land on it.
		Run(registry, session, "entity.create", { { "name", "Ball" }, { "components", { { "Transform", { { "Translation", { 0, 2, 0 } } } }, { "RigidBody", { { "Type", "Dynamic" } } }, { "SphereCollider", { { "Radius", 0.5 } } } } } });
		Run(registry, session, "play.start");
		Run(registry, session, "play.step", { { "frames", 180 } });
		Run(registry, session, "assert.component", { { "entity", "Ball" }, { "component", "Transform" }, { "fields", { { "Translation", { 0, 0.5, 0 } } } }, { "tolerance", 0.05 } });
		Run(registry, session, "play.stop");

		CHECK(create("My Game", "starter")["scene"] == "Assets/Scenes/Main.bscene");
		const Ref<Project>& starter = Project::GetActive();
		CHECK(starter->GetConfig().Name == "My Game");
		CHECK(starter->GetConfig().InputActions.ToJson()["Actions"].size() == 4);
		CHECK(session.GetEditScene()->FindEntityByName("Player"));
		for (const ProjectTemplates::File& file : ProjectTemplates::GetStarterFiles())
		{
			const auto written = FileSystem::ReadTextFile(starter->GetDirectory() / FileSystem::PathFromUtf8(file.Path));
			CHECK_MESSAGE(written, file.Path);
			CHECK_MESSAGE((file.Path == Project::FileName || written == file.Contents), file.Path);
			CHECK_MESSAGE(!file.Path.ends_with(".gitignore"), file.Path);
			CHECK_MESSAGE(file.Contents.find('\r') == std::string_view::npos, file.Path);
		}
		// Saved under the new name, not only in memory.
		std::string error;
		const Ref<Project> reloaded = Project::Load(starter->GetDirectory(), error);
		REQUIRE_MESSAGE(reloaded, error);
		CHECK(reloaded->GetConfig().Name == "My Game");
	}

	TEST_CASE("Project templates overwrite nothing")
	{
		SueviteTest::TempProject temp("ProjectTemplateConflicts");
		CommandRegistry registry;
		AutomationSession session;
		const auto parameters = [&](const std::string& folder, const std::string& name, const std::string& templateName) -> json {
			return { { "path", FileSystem::PathToUtf8(temp.GetDirectory() / folder) }, { "name", name }, { "template", templateName } };
		};
		for (const auto& [templateName, file] : { std::pair(std::string("starter"), "README.md"), std::pair(std::string("basic"), "Assets/Scenes/Main.bscene") })
		{
			CAPTURE(templateName);
			const std::filesystem::path directory = temp.GetDirectory() / templateName;
			temp.WriteFile(templateName + "/" + file, "my work");
			const json create = parameters(templateName, "Mine", templateName);
			CHECK(RunError(registry, session, "project.create", create).find("already exists (move it away") != std::string::npos);
			CHECK(FileSystem::ReadTextFile(directory / file) == "my work");
			CHECK_FALSE(FileSystem::Exists(directory / Project::FileName));
			CHECK_FALSE(FileSystem::Exists(directory / "Assets/Scripts"));

			// The same place through a folder that is only made on the way.
			json roundabout = create;
			roundabout["path"] = FileSystem::PathToUtf8(temp.GetDirectory() / "Missing" / ".." / templateName);
			CHECK(RunError(registry, session, "project.create", roundabout).find("already exists (move it away") != std::string::npos);
			CHECK(FileSystem::ReadTextFile(directory / file) == "my work");

			std::filesystem::remove(directory / file);
#if !defined(_WIN32)
			// A link to nothing (an unmounted disk) is someone's too.
			std::filesystem::create_directories((directory / file).parent_path());
			std::filesystem::create_symlink(temp.GetDirectory() / "Nowhere", directory / file);
			CHECK(RunError(registry, session, "project.create", create).find("already exists (move it away") != std::string::npos);
			CHECK(std::filesystem::is_symlink(directory / file));
			std::filesystem::remove(directory / file);

			// The project file as well: saving would replace the link, and the files beside it with it.
			temp.WriteFile(templateName + "/" + file, "my work");
			std::filesystem::create_symlink(temp.GetDirectory() / "Nowhere", directory / Project::FileName);
			for (const std::string& any : { templateName, std::string("empty") })
				CHECK(RunError(registry, session, "project.create", parameters(templateName, "Mine", any)).find("a project already exists") != std::string::npos);
			CHECK(std::filesystem::is_symlink(directory / Project::FileName));
			CHECK(FileSystem::ReadTextFile(directory / file) == "my work");
			std::filesystem::remove(directory / Project::FileName);
			std::filesystem::remove(directory / file);

			// Assets that is a link elsewhere: nothing in it can be indexed, so the game would not find its scripts.
			const std::filesystem::path elsewhere = temp.GetDirectory() / (templateName + "Elsewhere");
			std::filesystem::create_directories(elsewhere);
			std::filesystem::remove_all(directory / "Assets");
			std::filesystem::create_directory_symlink(elsewhere, directory / "Assets");
			CHECK(RunError(registry, session, "project.create", create).find("cannot be indexed") != std::string::npos);
			CHECK_FALSE(FileSystem::Exists(elsewhere / "Scenes/Main.bscene"));
			CHECK_FALSE(FileSystem::Exists(directory / Project::FileName));
			std::filesystem::remove(directory / "Assets");
#endif
			Run(registry, session, "project.create", create);
			CHECK(RunError(registry, session, "project.create", create).find("a project already exists") != std::string::npos);
		}

		const std::string longName(ProjectConfig::MaxTextLength + 1, 'x');
		CHECK(RunError(registry, session, "project.create", parameters("Long", longName, "starter")).find("Name must be at most") != std::string::npos);
		CHECK_FALSE(FileSystem::Exists(temp.GetDirectory() / "Long"));
		CHECK(RunError(registry, session, "project.create", parameters("Odd", "Odd", "huge")).find("template") != std::string::npos);
	}

	TEST_CASE("A template that cannot be completed leaves the open project alone and nothing behind")
	{
		SueviteTest::TempProject temp("ProjectTemplateFailures");
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "scene.new");
		Run(registry, session, "scene.save", { { "path", "Assets/Scenes/Open.bscene" } });
		Ref<Project> open; // a copy: the active project changes below
		open = Project::GetActive();
		// Files already there that stop the project once its own are written: a copy of another starter's scene, whose UUID
		// is the new one's too, and a start scene's sidecar that is none.
		for (const ProjectTemplates::File& file : ProjectTemplates::GetStarterFiles())
		{
			if (file.Path.starts_with("Assets/Scenes/"))
				temp.WriteFile("starter/Assets/Backup/" + std::string(file.Path.substr(file.Path.rfind('/') + 1)), std::string(file.Contents));
		}
		temp.WriteFile("basic/Assets/Scenes/Main.bscene.meta", "not a sidecar");
		for (const auto& [templateName, blocker, existing] : { std::tuple(std::string("starter"), "Assets/Backup", 2), std::tuple(std::string("basic"), "Assets/Scenes/Main.bscene.meta", 1) })
		{
			CAPTURE(templateName);
			const std::filesystem::path directory = temp.GetDirectory() / templateName;
			const json create = { { "path", FileSystem::PathToUtf8(directory) }, { "name", "Broken" }, { "template", templateName } };
			CHECK(RunError(registry, session, "project.create", create).find("Main.bscene") != std::string::npos);
			CHECK(Project::GetActive() == open);
			CHECK(session.GetScenePath() == "Assets/Scenes/Open.bscene");
			int files = 0;
			for (const auto& entry : std::filesystem::recursive_directory_iterator(directory))
				files += entry.is_regular_file() && entry.path().filename() != ".gitignore" ? 1 : 0;
			CHECK(files == existing);

			std::filesystem::remove_all(directory / blocker);
			CHECK(Run(registry, session, "project.create", create)["scene"] == ProjectTemplates::StartScene);
			Project::SetActive(open);
			Run(registry, session, "scene.open", { { "path", "Assets/Scenes/Open.bscene" } });
		}
	}

	TEST_CASE("A project whose start scene does not load opens without the previous project's scene")
	{
		SueviteTest::TempProject temp("ProjectOpenBrokenScene");
		CommandRegistry registry;
		AutomationSession session;
		const std::string other = FileSystem::PathToUtf8(temp.GetDirectory() / "Other");
		Run(registry, session, "project.create", { { "path", other }, { "template", "basic" } });
		Run(registry, session, "project.create", { { "path", FileSystem::PathToUtf8(temp.GetDirectory() / "First") }, { "template", "starter" } });
		temp.WriteFile("Other/Assets/Scenes/Main.bscene", "{");
		CHECK_FALSE(RunError(registry, session, "project.open", { { "path", other } }).empty());
		CHECK(session.GetScenePath().empty());
		CHECK(session.GetEditScene()->GetEntityCount() == 0);
	}

	TEST_CASE("scene.new adds a ground only when asked")
	{
		SueviteTest::TempProject temp("SceneNewGround");
		CommandRegistry registry;
		AutomationSession session;
		CHECK(Run(registry, session, "scene.new")["entities"] == 3);
		CHECK(session.GetEditScene()->FindEntityByName("Camera").HasComponent<CameraComponent>());
		CHECK(session.GetEditScene()->FindEntityByName("Sun").HasComponent<DirectionalLightComponent>());
		CHECK(session.GetEditScene()->FindEntityByName("Sky").HasComponent<SkyLightComponent>());
		CHECK(Run(registry, session, "scene.new", { { "ground", true } })["entities"] == 4);
		Entity ground = session.GetEditScene()->FindEntityByName("Ground");
		CHECK(ground.HasComponent<BoxColliderComponent>());
		CHECK(ground.GetComponent<MeshComponent>().Mesh == "builtin://Cube");
		CHECK(ground.GetTransform().Scale == glm::vec3(20.0f, 1.0f, 20.0f));
		CHECK(Run(registry, session, "scene.new", { { "empty", true } })["entities"] == 0);
		CHECK(RunError(registry, session, "scene.new", { { "empty", true }, { "ground", true } }).find("not both") != std::string::npos);
	}

	// CJK names have no representation in Windows CI's ANSI code page (1252), so each step below fails there when UTF-8
	// text reaches the file system as narrow text (std::filesystem::path(std::string), path::string(), fopen).
	TEST_CASE("A project and assets named in CJK characters work through commands, scenes, prefabs and require")
	{
		// Deactivated (and removed) on scope exit; the commands create and open the project inside it.
		SueviteTest::TempProject temp("Unicode-資産");
		Project::SetActive(nullptr);
		const std::filesystem::path directory = temp.GetDirectory() / FileSystem::PathFromUtf8("日本語");
		CommandRegistry registry;
		AutomationSession session;
		const json created = Run(registry, session, "project.create", { { "path", FileSystem::PathToUtf8(directory) }, { "name", "日本語" } });
		CHECK(std::filesystem::equivalent(FileSystem::PathFromUtf8(created["directory"].get<std::string>()), directory));

		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/道具.lua" }, { "content", "return { Value = 42 }" } });
		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/主役.lua" }, { "content", R"(
			local Tool = require('Assets.Scripts.道具')
			local Hero = {}
			function Hero:OnCreate() self.Entity.Translation = Vec3(Tool.Value, 0, 0) end
			return Hero
		)" } });
		CHECK(FileSystem::Exists(directory / FileSystem::PathFromUtf8("Assets/Scripts/道具.lua")));
		Run(registry, session, "entity.create", { { "name", "Hero" }, { "components", { { "Script", { { "Script", "Assets/Scripts/主役.lua" } } } } } });
		Run(registry, session, "prefab.create", { { "entity", "Hero" }, { "path", "Assets/Prefabs/箱.bprefab" } });
		Run(registry, session, "prefab.instantiate", { { "path", "Assets/Prefabs/箱.bprefab" } });
		Run(registry, session, "scene.save", { { "path", "Assets/Scenes/場面.bscene" } });
		CHECK(Run(registry, session, "scene.info")["path"] == "Assets/Scenes/場面.bscene");
		Run(registry, session, "project.set", { { "startScene", "Assets/Scenes/場面.bscene" } });

		// Reopened from disk: the start scene's key comes back as the same UTF-8 text.
		AutomationSession reopened;
		const json opened = Run(registry, reopened, "project.open", { { "path", FileSystem::PathToUtf8(directory) } });
		CHECK(opened["scene"] == "Assets/Scenes/場面.bscene");
		CHECK(Run(registry, reopened, "entity.list", { { "nameContains", "Hero" } })["entities"].size() == 2);

		Run(registry, reopened, "play.start");
		const auto hero = [&]() { return Run(registry, reopened, "lua.exec", { { "code", "return Scene.FindEntityByName('Hero').Translation.x" } })["result"]; };
		CHECK(hero() == "42.0");
		CHECK(Run(registry, reopened, "lua.exec", { { "code", "return require('Assets.Scripts.道具').Value" } })["result"] == "42");
		// Hot reload finds the changed module's file by its UTF-8 name, so require loads the new version.
		Run(registry, reopened, "asset.write", { { "path", "Assets/Scripts/道具.lua" }, { "content", "return { Value = 7 }" } });
		CHECK(Run(registry, reopened, "lua.exec", { { "code", "return require('Assets.Scripts.道具').Value" } })["result"] == "7");
		Run(registry, reopened, "lua.exec", { { "code", "Scene.Load('Assets/Scenes/場面.bscene')" } });
		const json step = Run(registry, reopened, "play.step");
		CHECK(step["scenePath"] == "Assets/Scenes/場面.bscene");
		CHECK(Run(registry, reopened, "lua.exec", { { "code", "return Scene.GetPath()" } })["result"] == "Assets/Scenes/場面.bscene");
		CHECK(hero() == "7.0");
		// Written outside the session, then refreshed by its UTF-8 path.
		REQUIRE(FileSystem::WriteTextFile(directory / FileSystem::PathFromUtf8("Assets/Scripts/道具.lua"), "return { Value = 9 }"));
		Run(registry, reopened, "asset.refresh", { { "paths", json::array({ "Assets/Scripts/道具.lua" }) } });
		CHECK(Run(registry, reopened, "lua.exec", { { "code", "return require('Assets.Scripts.道具').Value" } })["result"] == "9");
		Run(registry, reopened, "play.stop");
	}

	TEST_CASE("Scene.Load releases what the new scene does not use, after a second")
	{
		SueviteTest::TempProject temp("SceneLoadRelease");
		for (const char* name : { "Edit", "Shared", "Named", "OnlyB", "OnlyC" })
		{
			std::string error;
			REQUIRE_MESSAGE(WritePng(temp.GetDirectory() / "Assets" / (std::string(name) + ".png"), std::vector<uint8_t>(16, 255), 2, 2, error), error);
		}
		CommandRegistry registry;
		AutomationSession session;
		const auto writeScene = [&](const std::string& name, const std::vector<std::string>& textures) {
			Run(registry, session, "scene.new", { { "name", name }, { "empty", true } });
			for (const std::string& texture : textures)
			{
				const json entity = Run(registry, session, "entity.create", { { "name", texture } });
				Run(registry, session, "component.set", { { "entity", entity["id"] }, { "component", "UIImage" }, { "data", { { "Texture", "Assets/" + texture + ".png" } } } });
			}
			Run(registry, session, "scene.save", { { "path", "Assets/Scenes/" + name + ".bscene" } });
		};
		writeScene("B", { "OnlyB", "Shared" });
		writeScene("C", { "OnlyC", "Shared" });
		writeScene("A", { "Edit" });

		AssetManager::Clear();
		const auto keys = [] { return AssetManager::GetLoadedKeys(); };
		// Stands for a renderer, which asks for what the scene shows.
		const auto show = [](const std::vector<std::string>& names) {
			for (const std::string& name : names)
				REQUIRE(AssetManager::GetTexture("Assets/" + name + ".png"));
		};
		const auto load = [&](const std::string& name) { Run(registry, session, "lua.exec", { { "code", "Scene.Load('Assets/Scenes/" + name + ".bscene')" } }); };
		const auto step = [&](int frames) { Run(registry, session, "play.step", { { "frames", frames } }); };
		Run(registry, session, "play.start");
		show({ "Edit", "Named" });
		load("B");
		step(1);
		show({ "OnlyB", "Shared" });
		step(30);
		CHECK(keys().size() == 4); // Not yet.
		step(40);
		// The edit scene's texture stays for when play stops; the one no component names goes.
		CHECK(keys() == std::vector<std::string>{ "Assets/Edit.png", "Assets/OnlyB.png", "Assets/Shared.png" });

		// A restart releases nothing, however long it runs.
		show({ "Named" });
		load("B");
		step(80);
		CHECK(keys().size() == 4);

		// What a script asks for by name after the load stays.
		load("C");
		step(1);
		show({ "Named" });
		step(70);
		CHECK(keys() == std::vector<std::string>{ "Assets/Edit.png", "Assets/Named.png", "Assets/Shared.png" });

		// Passing through a scene quickly keeps nothing of it, or of the one before.
		load("B");
		step(1);
		show({ "OnlyB" });
		load("A");
		step(1);
		step(70);
		CHECK(keys() == std::vector<std::string>{ "Assets/Edit.png" });

		// An in-process network client that ended leaves an empty slot, and one still there keeps what it shows.
		Run(registry, session, "net.host");
		Run(registry, session, "net.connect");
		Run(registry, session, "net.connect");
		step(10);
		Run(registry, session, "net.disconnect", { { "client", 1 } });
		Run(registry, session, "net.disconnect");
		step(10);
		const Ref<Scene> client = session.GetNetworkClient(2);
		REQUIRE(client);
		client->CreateEntity("Image").AddComponent<UIImageComponent>().Texture = "Assets/Named.png";
		show({ "Named", "OnlyB" });
		load("C");
		step(80);
		CHECK(keys() == std::vector<std::string>{ "Assets/Edit.png", "Assets/Named.png" });
		Run(registry, session, "play.stop");
		Run(registry, session, "play.start");
		AssetManager::Clear();
		show({ "Edit" });

		// Stopping before the second is up releases nothing, then or in the next play.
		show({ "Named" });
		load("B");
		step(1);
		Run(registry, session, "play.stop");
		Run(registry, session, "play.start");
		step(80);
		CHECK(keys() == std::vector<std::string>{ "Assets/Edit.png", "Assets/Named.png" });
		Run(registry, session, "play.stop");
		AssetManager::Clear();
	}

	TEST_CASE("play.step reports a scene switched by Lua, and stopping returns to the edit scene")
	{
		SueviteTest::TempProject temp("AutomationSceneSwitch");
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "entity.create", { { "name", "InA" } });
		Run(registry, session, "scene.save", { { "path", "Assets/Scenes/A.bscene" } });
		Run(registry, session, "scene.new", { { "name", "B" }, { "empty", true } });
		Run(registry, session, "entity.create", { { "name", "InB" } });
		Run(registry, session, "scene.save", { { "path", "Assets/Scenes/B.bscene" } });
		Run(registry, session, "scene.open", { { "path", "Assets/Scenes/A.bscene" } });

		Run(registry, session, "play.start");
		Run(registry, session, "lua.exec", { { "code", "Scene.Load('Assets/Scenes/B.bscene')" } });
		const json step = Run(registry, session, "play.step");
		CHECK(step["scene"] == "B");
		CHECK(step["scenePath"] == "Assets/Scenes/B.bscene");
		CHECK(Run(registry, session, "lua.exec", { { "code", "tostring(Scene.FindEntityByName('InB') ~= nil)" } })["result"] == "true");

		// The edit scene is untouched: still A, and saving writes A's file.
		Run(registry, session, "play.stop");
		const json info = Run(registry, session, "scene.info");
		CHECK(info["path"] == "Assets/Scenes/A.bscene");
		CHECK(info["entities"] == 1);
		Run(registry, session, "scene.save");
		const auto saved = FileSystem::ReadTextFile(temp.GetDirectory() / "Assets/Scenes/A.bscene");
		REQUIRE(saved);
		CHECK(saved->find("InA") != std::string::npos);
		CHECK(saved->find("InB") == std::string::npos);
	}

	TEST_CASE("Play mode runs a copy of the scene, steps deterministically and accepts input")
	{
		SueviteTest::TempProject temp("AutomationPlay");
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/Jumper.lua" }, { "content", R"(
			local J = {}
			function J:OnUpdate(dt)
				if Input.IsKeyPressed("Space") then self.Entity.Translation = self.Entity.Translation + Vec3(0, 1, 0) end
			end
			return J
		)" } });
		Run(registry, session, "entity.create", { { "name", "Jumper" }, { "components", { { "Script", { { "Script", "Assets/Scripts/Jumper.lua" } } } } } });

		CHECK(RunError(registry, session, "play.step").find("not playing") != std::string::npos);
		Run(registry, session, "play.start");
		CHECK(RunError(registry, session, "input.gamepad", { { "connected", nullptr } }).find("must be true or false") != std::string::npos);
		CHECK_FALSE(Input::IsGamepadConnected(0));
		CHECK(RunError(registry, session, "play.start").find("already playing") != std::string::npos);
		Run(registry, session, "input.key", { { "key", "Space" }, { "down", true } });
		const json step = Run(registry, session, "play.step", { { "frames", 3 }, { "dt", 0.001 } });
		CHECK(step["frame"] == 3);
		CHECK(step["scriptErrors"].empty());
		// The playing scene, which Lua Scene.Load may have switched (an unsaved scene has no path).
		CHECK(step["scene"] == "Untitled");
		CHECK(step["scenePath"] == "");
		Run(registry, session, "input.key", { { "key", "Space" }, { "down", false } });
		// Pressed only on the first frame.
		CHECK(Run(registry, session, "entity.transform", { { "entity", "Jumper" } })["local"]["Translation"][1] == 1.0);
		CHECK(Run(registry, session, "lua.exec", { { "code", "Scene.FindEntityByName('Jumper').Translation.y" } })["result"] == "1.0");

		Run(registry, session, "play.stop");
		// The edit scene was never modified.
		CHECK(Run(registry, session, "entity.transform", { { "entity", "Jumper" } })["local"]["Translation"][1] == 0.0);
		CHECK(RunError(registry, session, "input.key", { { "key", "NotAKey" } }).find("unknown key") != std::string::npos);
		Input::Reset();
	}

	TEST_CASE("Unicode text and scroll automation validate input and replay into widgets")
	{
		SueviteTest::TempProject temp("AutomationUIText");
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/Focus.lua" }, { "content", "local F = {}; function F:OnCreate() UI.SetFocus(self.Entity) end; return F" } });
		Run(registry, session, "entity.create", { { "name", "Field" }, { "components", { { "Script", { { "Script", "Assets/Scripts/Focus.lua" } } }, { "UIRect", json::object() }, { "UITextInput", { { "OnValueChanged", "" } } } } } });
		Run(registry, session, "replay.record_start");
		Run(registry, session, "play.start");
		Run(registry, session, "input.text", { { "codepoint", 0xe9 } });
		CHECK(Input::GetTextInput() == "\xc3\xa9");
		CHECK(RunError(registry, session, "input.text", { { "codepoint", 0xd800 } }).find("scalar") != std::string::npos);
		CHECK_FALSE(RunError(registry, session, "input.text", { { "codepoint", 0x110000 } }).empty());
		CHECK_FALSE(RunError(registry, session, "input.text").empty());
		Run(registry, session, "input.mouse", { { "scroll", { 1, -2 } } });
		CHECK(Input::GetMouseScroll() == glm::vec2(1, -2));
		Run(registry, session, "play.step", { { "frames", 1 }, { "assertNoErrors", true } });
		CHECK(Run(registry, session, "ui.layout")["items"][0]["widget"]["text"] == "\xc3\xa9");
		CHECK(Input::GetTextInput().empty());
		CHECK(Input::GetMouseScroll() == glm::vec2(0));
		Run(registry, session, "replay.record_stop", { { "path", "Saved/Text.breplay" } });
		Run(registry, session, "play.stop");
		// The script restores focus at Play start, so replay must deliver the same Unicode input.
		Run(registry, session, "replay.run", { { "path", "Saved/Text.breplay" }, { "assertNoErrors", true } });
		CHECK(Run(registry, session, "ui.layout")["items"][0]["widget"]["text"] == "\xc3\xa9");
		Run(registry, session, "play.stop");
	}

	TEST_CASE("Text injection rejects controls and a full frame buffer")
	{
		CommandRegistry registry;
		AutomationSession session;
		Input::Reset();
		for (int codepoint : { 0, 9, 10, 31, 127 })
			CHECK(RunError(registry, session, "input.text", { { "codepoint", codepoint } }).find("use input.key") != std::string::npos);
		for (int i = 0; i < 16384; ++i)
			REQUIRE(Input::AddTextCodepoint('x'));
		CHECK(RunError(registry, session, "input.text", { { "codepoint", 'x' } }).find("buffer is full") != std::string::npos);
		Input::EndFrame();
		Run(registry, session, "input.text", { { "codepoint", 0x10ffff } });
		CHECK(Input::GetTextInput().size() == 4);
		CHECK_FALSE(RunError(registry, session, "input.mouse", { { "scroll", { 1 } } }).empty());
		Input::Reset();
	}

	TEST_CASE("UI layout diagnoses navigation targets and omitted transform subtrees")
	{
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "scene.new", { { "empty", true } });
		const auto create = [&](const char* name, const json& components = json::object(), const json& parent = nullptr) {
			json params = { { "name", name }, { "components", components } };
			if (!parent.is_null())
				params["parent"] = parent;
			return Run(registry, session, "entity.create", params)["id"];
		};
		const auto nonWidget = create("NonWidget");
		const auto disabled = create("Disabled", { { "UIRect", json::object() }, { "UIButton", { { "Interactable", false } } } });
		const auto hidden = create("Hidden", { { "UIRect", { { "Visible", false } } }, { "UIButton", json::object() } });
		const auto source = create("Source", { { "UIRect", json::object() }, { "UIButton", json::object() }, { "UINavigation", { { "Down", nonWidget }, { "Left", disabled }, { "Right", hidden } } } });
		session.GetScene()->GetEntityByUUID(UUID(source.get<uint64_t>())).GetComponent<UINavigationComponent>().Up = UUID(999999);
		std::string problems = Run(registry, session, "ui.layout")["problems"].dump();
		CHECK(problems.find("does not exist") != std::string::npos);
		CHECK(problems.find("not a focusable widget") != std::string::npos);
		CHECK(problems.find("is disabled") != std::string::npos);
		CHECK(problems.find("is hidden") != std::string::npos);
		const auto collapsed = create("Collapsed", { { "UIRect", { { "Size", { 0, 40 } } } }, { "UIButton", json::object() } });
		Run(registry, session, "component.set", { { "entity", source }, { "component", "UINavigation" }, { "data", { { "Right", collapsed } } } });
		CHECK(Run(registry, session, "ui.layout")["problems"].dump().find("zero-area rect") != std::string::npos);
		const auto clip = create("Clip", { { "UIRect", { { "ClipChildren", true }, { "Size", { 0, 0 } } } } });
		const auto clipped = create("Clipped", { { "UIRect", json::object() }, { "UIButton", json::object() } }, clip);
		Run(registry, session, "component.set", { { "entity", source }, { "component", "UINavigation" }, { "data", { { "Right", clipped } } } });
		CHECK(Run(registry, session, "ui.layout")["problems"].dump().find("fully clipped") != std::string::npos);
		json parent = nullptr;
		for (int i = 0; i < 5; ++i)
			parent = create("Huge", { { "UIRect", { { "Scale", { 1000, 1000 } } } } }, parent);
		const json layout = Run(registry, session, "ui.layout");
		CHECK(layout["problems"].dump().find("composed UI transform") != std::string::npos);
		CHECK(layout["items"][0]["transform"] == json({ { 1.0, 0.0, 0.0 }, { 0.0, 1.0, 0.0 }, { 0.0, 0.0, 1.0 } }));
		CHECK(layout["items"][0]["clip"].is_null());
	}

	TEST_CASE("UI layout preserves transform and clip values and accepts revealable navigation targets")
	{
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "scene.new", { { "empty", true } });
		const json viewport = Run(registry, session, "entity.create", { { "name", "Scroll viewport" }, { "components", { { "UIRect", { { "AnchorMin", { 0, 0 } }, { "AnchorMax", { 0, 0 } }, { "Pivot", { 0, 0 } }, { "Size", { 100, 100 } } } }, { "UIScrollView", { { "ContentSize", { 100, 500 } } } } } } })["id"];
		const json target = Run(registry, session, "entity.create", { { "name", "Offscreen choice" }, { "parent", viewport }, { "components", { { "UIRect", { { "AnchorMin", { 0, 0 } }, { "AnchorMax", { 0, 0 } }, { "Pivot", { 0, 0 } }, { "Position", { 0, 300 } }, { "Size", { 80, 40 } } } }, { "UIButton", { { "OnClick", "" } } } } } })["id"];
		const json source = Run(registry, session, "entity.create", { { "name", "Navigation source" }, { "components", { { "UIRect", { { "AnchorMin", { 0, 0 } }, { "AnchorMax", { 0, 0 } }, { "Pivot", { 0, 0 } }, { "Position", { 200, 100 } }, { "Size", { 100, 50 } }, { "Scale", { 2, 0.5 } } } }, { "UIButton", { { "OnClick", "" } } }, { "UINavigation", { { "Down", target } } } } } })["id"];
		const json layout = Run(registry, session, "ui.layout");
		CHECK(layout["problems"].empty());
		const auto targetItem = std::find_if(layout["items"].begin(), layout["items"].end(), [&](const auto& item) { return item["id"] == target; });
		REQUIRE(targetItem != layout["items"].end());
		CHECK((*targetItem)["rect"] == json({ 0, 300, 80, 40 }));
		CHECK((*targetItem)["clip"] == json({ 0, 0, 100, 100 }));
		CHECK((*targetItem)["transform"] == json({ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }));
		const auto sourceItem = std::find_if(layout["items"].begin(), layout["items"].end(), [&](const auto& item) { return item["id"] == source; });
		REQUIRE(sourceItem != layout["items"].end());
		CHECK((*sourceItem)["transform"] == json({ { 2, 0, 0 }, { 0, 0.5, 0 }, { -200, 50, 1 } }));
		CHECK((*sourceItem)["clip"].is_null());
	}

	TEST_CASE("State hash ignores entity UUIDs but tracks every state change")
	{
		CommandRegistry registry;
		AutomationSession session;
		const json a = Run(registry, session, "entity.create", { { "name", "A" } });
		Run(registry, session, "entity.create", { { "name", "B" }, { "parent", a["id"] } });
		const std::string hash = Run(registry, session, "scene.hash")["hash"];
		CHECK(hash.size() == 16);

		// The same hierarchy rebuilt in a fresh session gets new UUIDs but the same hash.
		AutomationSession other;
		const json otherA = Run(registry, other, "entity.create", { { "name", "A" } });
		Run(registry, other, "entity.create", { { "name", "B" }, { "parent", otherA["id"] } });
		CHECK(otherA["id"] != a["id"]);
		CHECK(Run(registry, other, "scene.hash")["hash"] == hash);

		Run(registry, other, "component.set", { { "entity", "B" }, { "component", "Transform" }, { "data", { { "Translation", { 0.0, 1e-6, 0.0 } } } } });
		CHECK(Run(registry, other, "scene.hash")["hash"] != hash);

		// Rotations count too (they are hashed as quaternions; the cross-platform PhysicsDeterminism test is
		// what pins that form).
		const std::string beforeTurn = Run(registry, other, "scene.hash")["hash"];
		Run(registry, other, "component.set", { { "entity", "B" }, { "component", "Transform" }, { "data", { { "Rotation", { 0.0, 0.001, 0.0 } } } } });
		CHECK(Run(registry, other, "scene.hash")["hash"] != beforeTurn);

		// expectHash passes on a match and fails naming both hashes; present but empty or null is an error, not a
		// check that silently passes.
		CHECK(Run(registry, session, "scene.hash", { { "expectHash", hash } })["hash"] == hash);
		CHECK(RunError(registry, session, "scene.hash", { { "expectHash", "0000000000000000" } }).find("state hash " + hash + " differs from the expected 0000000000000000") != std::string::npos);
		CHECK(RunError(registry, session, "scene.hash", { { "expectHash", "" } }).find("must be a non-empty string") != std::string::npos);
		CHECK(RunError(registry, session, "scene.hash", { { "expectHash", nullptr } }).find("must be a non-empty string") != std::string::npos);
		Run(registry, session, "play.start");
		const std::string stepped = Run(registry, session, "play.step", { { "frames", 2 }, { "hash", true } })["stateHash"];
		CHECK(Run(registry, session, "scene.hash", { { "expectHash", stepped } })["hash"] == stepped);
		// Nothing here moves, so a step keeps the hash; expectHash then passes and returns it.
		CHECK(Run(registry, session, "play.step", { { "expectHash", stepped } })["stateHash"] == stepped);
		CHECK(RunError(registry, session, "play.step", { { "expectHash", "0000000000000000" } }).find("differs from the expected") != std::string::npos);
		Run(registry, session, "play.stop");
	}

	TEST_CASE("Commands reject parameters they do not take")
	{
		CommandRegistry registry;
		AutomationSession session;
		// A misspelled check must fail instead of passing without checking anything.
		CHECK(RunError(registry, session, "scene.hash", { { "expecthash", "0000000000000000" } }) == "unknown parameter 'expecthash' for scene.hash (expected: client, expectHash)");
		CHECK(RunError(registry, session, "scene.new", { { "name", "A" }, { "size", 3 } }).find("unknown parameter 'size' for scene.new") != std::string::npos);
		CHECK(RunError(registry, session, "editor.nothing", {}).find("unknown command") != std::string::npos);
	}

	TEST_CASE("Batch requests with expectError succeed only on the expected failure")
	{
		CommandRegistry registry;
		AutomationSession session;
		const json responses = registry.HandleRequest(session, json::array({
																   { { "id", 1 }, { "command", "scene.hash" }, { "params", { { "expectHash", "0000000000000000" } } }, { "expectError", "differs from the expected" } },
																   { { "id", 2 }, { "command", "scene.hash" }, { "expectError", "anything" } },
																   { { "id", 3 }, { "command", "scene.hash" }, { "params", { { "expectHash", "" } } }, { "expectError", "something else" } },
																   { { "id", 4 }, { "command", "scene.hash" }, { "expectError", "" } },
															   }));
		REQUIRE(responses.size() == 4);
		CHECK(responses[0]["ok"] == true);
		CHECK(responses[0]["expectedError"].get<std::string>().find("differs from the expected 0000000000000000") != std::string::npos);
		CHECK(responses[1]["ok"] == false);
		CHECK(responses[1]["error"] == "expected an error containing 'anything', but the command succeeded");
		CHECK(responses[2]["ok"] == false);
		CHECK(responses[2]["error"].get<std::string>().find("got: parameter 'expectHash' must be a non-empty string") != std::string::npos);
		CHECK(responses[3]["ok"] == false);
		CHECK(responses[3]["id"] == 4);
	}

	TEST_CASE("Recorded input replays to the same state")
	{
		SueviteTest::TempProject temp("AutomationReplay");
		CommandRegistry registry;
		AutomationSession session;
		// Moves on key presses and spawns an entity (with a seeded runtime UUID) on every jump.
		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/Mover.lua" }, { "content", R"(
			local M = {}
			function M:OnUpdate(dt)
				if Input.IsKeyDown("Right") then self.Entity.Translation = self.Entity.Translation + Vec3(dt, 0, 0) end
				if Input.IsKeyPressed("Space") then Scene.CreateEntity("Spark").Translation = self.Entity.Translation + Vec3(0, Math.Random(), 0) end
			end
			return M
		)" } });
		Run(registry, session, "entity.create", { { "name", "Mover" }, { "components", { { "Script", { { "Script", "Assets/Scripts/Mover.lua" } } } } } });

		Run(registry, session, "replay.record_start");
		Run(registry, session, "play.start");
		Run(registry, session, "input.key", { { "key", "Right" }, { "down", true } });
		Run(registry, session, "play.step", { { "frames", 10 } });
		Run(registry, session, "input.key", { { "key", "Space" }, { "down", true } });
		Run(registry, session, "play.step", { { "frames", 1 } });
		Run(registry, session, "input.key", { { "key", "Space" }, { "down", false } });
		Run(registry, session, "input.key", { { "key", "Right" }, { "down", false } });
		const json live = Run(registry, session, "play.step", { { "frames", 5 }, { "hash", true } });
		const json saved = Run(registry, session, "replay.record_stop", { { "path", "Replays/Test.breplay" } });
		// The four keys, the view they were made in and where play started (the recording began before it).
		CHECK(saved["events"] == 6);
		CHECK(saved["frames"] == 16);

		const json first = Run(registry, session, "replay.run", { { "path", "Replays/Test.breplay" }, { "assertHash", true } });
		CHECK(first["stateHash"] == live["stateHash"]);
		CHECK(first["frame"] == 16);
		CHECK(Run(registry, session, "entity.list", { { "nameContains", "Spark" } })["entities"].size() == 1);
		const json second = Run(registry, session, "replay.run", { { "path", "Replays/Test.breplay" }, { "assertHash", true } });
		CHECK(second["stateHash"] == first["stateHash"]);

		// Stopping before the jump ends in a different state (the hash covers scene content, not the frame
		// counter: frames where nothing changes hash equally), and cannot be checked against the recorded hash.
		const json shorter = Run(registry, session, "replay.run", { { "path", "Replays/Test.breplay" }, { "frames", 5 } });
		CHECK(shorter["frame"] == 5);
		CHECK(shorter["stateHash"] != live["stateHash"]);
		CHECK(RunError(registry, session, "replay.run", { { "path", "Replays/Test.breplay" }, { "frames", 5 }, { "assertHash", true } }).find("full recorded length") != std::string::npos);

		// A seed set during a recording applies from the next play: the replay stores the one the run used.
		Run(registry, session, "play.stop"); // replay.run keeps playing
		Run(registry, session, "replay.record_start");
		Run(registry, session, "play.start");
		Run(registry, session, "project.set", { { "randomSeed", 55 } });
		Run(registry, session, "play.step", { { "frames", 2 } });
		Run(registry, session, "replay.record_stop", { { "path", "Replays/SeedChanged.breplay" } });
		CHECK(json::parse(*FileSystem::ReadTextFile(temp.GetDirectory() / "Replays/SeedChanged.breplay"))["RandomSeed"] == Random::DefaultSeed);
		Run(registry, session, "play.stop");
		// Also when play stopped before the recording did.
		Run(registry, session, "replay.record_start");
		Run(registry, session, "play.start");
		Run(registry, session, "play.step", { { "frames", 2 } });
		Run(registry, session, "play.stop");
		Run(registry, session, "replay.record_stop", { { "path", "Replays/StoppedFirst.breplay" } });
		CHECK(json::parse(*FileSystem::ReadTextFile(temp.GetDirectory() / "Replays/StoppedFirst.breplay"))["RandomSeed"] == 55);
		Run(registry, session, "project.set", { { "randomSeed", Random::DefaultSeed } });

		// Replays from before seeds were stored ran with the default seed.
		temp.WriteFile("Replays/Legacy.breplay", R"({ "Format": "SueviteReplay", "Version": 1, "Frames": 1, "Events": [] })");
		Run(registry, session, "replay.run", { { "path", "Replays/Legacy.breplay" } });
		Run(registry, session, "project.set", { { "randomSeed", 3 } });
		CHECK(RunError(registry, session, "replay.run", { { "path", "Replays/Legacy.breplay" } }).find("has no RandomSeed (it was recorded before seeds were stored, with the default seed " + std::to_string(Random::DefaultSeed)) != std::string::npos);
		Run(registry, session, "project.set", { { "randomSeed", Random::DefaultSeed } });

		// The replay stored the seed it ran with; another seed would replay different random numbers.
		CHECK(json::parse(*FileSystem::ReadTextFile(temp.GetDirectory() / "Replays/Test.breplay"))["RandomSeed"] == Random::DefaultSeed);
		Run(registry, session, "project.set", { { "randomSeed", 99 } });
		CHECK(RunError(registry, session, "replay.run", { { "path", "Replays/Test.breplay" } }).find("recorded with random seed") != std::string::npos);
		Run(registry, session, "project.set", { { "randomSeed", Random::DefaultSeed } });
		CHECK(Run(registry, session, "replay.run", { { "path", "Replays/Test.breplay" }, { "assertHash", true } })["stateHash"] == live["stateHash"]);
		temp.WriteFile("Replays/BadSeed.breplay", R"({ "Format": "SueviteReplay", "RandomSeed": -3, "Events": [] })");
		CHECK(RunError(registry, session, "replay.run", { { "path", "Replays/BadSeed.breplay" } }).find("invalid RandomSeed") != std::string::npos);

		temp.WriteFile("Replays/Bad.breplay", R"({ "Format": "Other" })");
		CHECK(RunError(registry, session, "replay.run", { { "path", "Replays/Bad.breplay" } }).find(R"(not a Suevite replay file ('Format' is "Other"))") != std::string::npos);
		temp.WriteFile("Replays/NoEvents.breplay", R"({ "Format": "SueviteReplay" })");
		const std::string noEvents = RunError(registry, session, "replay.run", { { "path", "Replays/NoEvents.breplay" } });
		CHECK(noEvents.find("not a Suevite replay file") != std::string::npos);
		CHECK(noEvents.find("(no Events)") != std::string::npos); // the marker is right; only the events are missing
		temp.WriteFile("Replays/NumberFormat.breplay", R"({ "Format": 5, "Events": [] })");
		CHECK(RunError(registry, session, "replay.run", { { "path", "Replays/NumberFormat.breplay" } }).find("('Format' is 5)") != std::string::npos);
		CHECK(RunError(registry, session, "replay.record_stop", { { "path", "Replays/X.breplay" } }).find("not recording") != std::string::npos);
		Run(registry, session, "play.stop");
		Input::Reset();
	}
}

#include <Suevite/Automation/AutomationServer.h>
#include <Suevite/Project/Exporter.h>

TEST_SUITE("Automation")
{
	TEST_CASE("Automation server answers newline-delimited requests on localhost")
	{
		Suevite::CommandRegistry registry;
		Suevite::AutomationSession session;
		Suevite::AutomationServer server;
		std::string error;
		REQUIRE_MESSAGE(server.Start(0, [&](const std::string& request) {
			const json parsed = json::parse(request, nullptr, false);
			return registry.HandleRequest(session, parsed).dump(); }, error), error);
		REQUIRE(server.GetPort() != 0);

		const json first = json::parse(SendLine(server.GetPort(), R"({"id":1,"command":"scene.info"})"));
		CHECK(first["ok"] == true);
		CHECK(first["id"] == 1);
		const json second = json::parse(SendLine(server.GetPort(), R"({"command":"nope"})"));
		CHECK(second["ok"] == false);

		Suevite::AutomationServer duplicate;
		CHECK_FALSE(duplicate.Start(server.GetPort(), [](const std::string&) { return std::string(); }, error));
		server.Stop();
		CHECK_FALSE(server.IsRunning());
	}

	TEST_CASE("MCP TCP notifications are silent and reconnects require initialization")
	{
		CommandRegistry registry;
		AutomationSession session;
		AutomationServer server;
		std::string error;
		REQUIRE(server.StartWithFactory(0, [&]() {
            auto connection = std::make_shared<AutomationConnection>();
            return AutomationServer::ClientHandler{ [&, connection](const std::string& request) { return connection->HandleRequest(registry, session, request); }, nullptr }; }, error));
		const json initialized = ParseJson(SendLine(server.GetPort(), R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"test","version":"1"}}})"));
		CHECK(initialized["result"]["protocolVersion"].get<std::string>() == std::string(McpServer::ProtocolVersion));
		const json reconnected = ParseJson(SendLine(server.GetPort(), R"({"jsonrpc":"2.0","method":"notifications/initialized"})"
																	  "\n"
																	  R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})"));
		CHECK(reconnected["id"] == 2);
		CHECK(reconnected["error"]["code"] == -32600);
		for (const std::string& blank : { std::string(), std::string("\r") })
		{
			// Follow with a ping so an old server that swallowed blank frames also finishes the test.
			const auto response = ParseJson(SendLine(server.GetPort(), std::string(R"({"jsonrpc":"2.0","method":"notifications/initialized"})") + "\n" + blank + "\n" + R"({"jsonrpc":"2.0","id":3,"method":"ping"})"));
			CHECK(response.contains("error"));
			if (response.contains("error"))
				CHECK(response["error"]["code"] == -32700);
		}
		server.Stop();
	}

	TEST_CASE("Exporter refuses unsafe or incomplete exports")
	{
		SueviteTest::TempProject temp("ExporterChecks");
		const Suevite::Ref<Suevite::Project>& project = Suevite::Project::GetActive();
		REQUIRE(project);

		Suevite::ExportResult result = Suevite::Exporter::Export(*project, temp.GetDirectory().parent_path() / "ExportOut");
		CHECK_FALSE(result.Success);
		CHECK(result.Error.find("StartScene") != std::string::npos);

		temp.WriteFile("Assets/Scenes/Main.bscene", R"({"Entities":[]})");
		project->GetConfig().StartScene = "Assets/Scenes/Main.bscene";
		result = Suevite::Exporter::Export(*project, temp.GetDirectory().parent_path() / "ExportOut", { .RuntimeExecutable = temp.GetDirectory() / "NoSuchRuntime" });
		CHECK(result.Error.find("runtime executable not found") != std::string::npos);

		temp.WriteFile("FakeRuntime", "binary");
		result = Suevite::Exporter::Export(*project, temp.GetDirectory() / "Inside", { .RuntimeExecutable = temp.GetDirectory() / "FakeRuntime" });
		CHECK(result.Error.find("outside the project") != std::string::npos);

		const auto occupied = temp.GetDirectory().parent_path() / "ExporterOccupied";
		std::filesystem::create_directories(occupied);
		Suevite::FileSystem::WriteTextFile(occupied / "precious.txt", "do not delete");
		result = Suevite::Exporter::Export(*project, occupied, { .RuntimeExecutable = temp.GetDirectory() / "FakeRuntime" });
		CHECK(result.Error.find("not empty") != std::string::npos);
		CHECK(Suevite::FileSystem::Exists(occupied / "precious.txt"));
		std::filesystem::remove_all(occupied);
	}
}

TEST_SUITE("Automation")
{
	TEST_CASE("ui.layout reports every visible UI rect in draw order for a viewport size")
	{
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "scene.new", { { "name", "UI" }, { "empty", true } });
		CHECK(Run(registry, session, "ui.layout")["items"].empty());

		const json bar = Run(registry, session, "entity.create", { { "name", "Bar" }, { "components", { { "UIRect", { { "AnchorMin", { 0, 1 } }, { "AnchorMax", { 1, 1 } }, { "Pivot", { 0.5, 1 } }, { "Size", { 0, 100 } } } }, { "UIImage", json::object() } } } });
		Run(registry, session, "entity.create", { { "name", "Label" }, { "parent", bar["id"] }, { "components", { { "UIText", { { "Text", "Hi" } } } } } });
		Run(registry, session, "entity.create", { { "name", "Hidden" }, { "components", { { "UIRect", { { "Visible", false } } } } } });

		json layout = Run(registry, session, "ui.layout");
		CHECK(layout["canvas"] == json({ 1920.0, 1080.0 }));
		REQUIRE(layout["items"].size() == 2);
		CHECK(layout["items"][0]["name"] == "Bar");
		CHECK(layout["items"][0]["id"] == bar["id"]);
		CHECK(layout["items"][0]["rect"] == json({ 0.0, 980.0, 1920.0, 100.0 }));
		CHECK(layout["items"][1]["name"] == "Label");
		CHECK(layout["items"][1]["rect"] == layout["items"][0]["rect"]);

		// A 4:3 viewport narrows the canvas; the stretched bar follows it.
		layout = Run(registry, session, "ui.layout", { { "width", 800 }, { "height", 600 } });
		CHECK(layout["canvas"] == json({ 1440.0, 1080.0 }));
		CHECK(layout["items"][0]["rect"] == json({ 0.0, 980.0, 1440.0, 100.0 }));

		CHECK(layout["problems"].empty());

		// While playing it lays out the play copy.
		Run(registry, session, "play.start");
		Run(registry, session, "component.set", { { "entity", "Bar" }, { "component", "UIRect" }, { "data", { { "Size", { 0, 50 } } } } });
		CHECK(Run(registry, session, "ui.layout")["items"][0]["rect"] == json({ 0.0, 1030.0, 1920.0, 50.0 }));
		Run(registry, session, "play.stop");
		CHECK(Run(registry, session, "ui.layout")["items"][0]["rect"] == json({ 0.0, 980.0, 1920.0, 100.0 }));

		CHECK(RunError(registry, session, "ui.layout", { { "width", 0 } }).find("'width' must be in") != std::string::npos);
		CHECK(RunError(registry, session, "ui.layout", { { "height", "tall" } }).find("must be an integer") != std::string::npos);
	}

	TEST_CASE("input.gamepad drives an injected gamepad, is recorded and replays")
	{
		SueviteTest::TempProject temp("AutomationGamepad");
		SueviteTest::ScopedGameInput restore;
		CommandRegistry registry;
		AutomationSession session;
		Input::ForgetInjectedGamepads();
		// Moves with the stick, and toggles a checkbox through gamepad navigation.
		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/Pad.lua" }, { "content", R"(
			local P = {}
			function P:OnUpdate(dt)
				self.Entity.Translation = self.Entity.Translation + Vec3(Input.GetGamepadAxis(1, "LeftX") * dt, 0, 0)
			end
			function P:OnGamepadConnected(index)
				self.Entity.Translation = self.Entity.Translation + Vec3(0, index, 0)
			end
			return P
		)" } });
		Run(registry, session, "entity.create", { { "name", "Pad" }, { "components", { { "Script", { { "Script", "Assets/Scripts/Pad.lua" } } } } } });
		Run(registry, session, "entity.create", { { "name", "Option" }, { "components", { { "UIRect", json::object() }, { "UICheckbox", { { "OnValueChanged", "" } } } } } });

		CHECK(RunError(registry, session, "input.gamepad", { { "index", 1 } }).find("give 'connected', 'button' or 'axis'") != std::string::npos);
		CHECK(RunError(registry, session, "input.gamepad", { { "index", 16 }, { "connected", true } }).find("'index' must be in") != std::string::npos);
		CHECK(RunError(registry, session, "input.gamepad", { { "index", 1 }, { "button", "A" } }).find("gamepad 1 is not connected") != std::string::npos);
		CHECK(RunError(registry, session, "input.gamepad", { { "connected", true }, { "button", "Turbo" } }).find("unknown gamepad button 'Turbo'") != std::string::npos);
		CHECK(RunError(registry, session, "input.gamepad", { { "connected", true }, { "axis", "LeftTrigger" }, { "value", -0.5 } }).find("'value' must be a number from 0 to 1") != std::string::npos);
		CHECK(RunError(registry, session, "input.gamepad", { { "connected", true }, { "axis", "LeftX" } }).find("'value' must be a number from -1 to 1") != std::string::npos);
		CHECK(RunError(registry, session, "input.gamepad", { { "connected", true }, { "axis", "Wheel" }, { "value", 0 } }).find("unknown gamepad axis") != std::string::npos);
		CHECK(RunError(registry, session, "input.gamepad", { { "connected", true }, { "button", "A" }, { "down", "yes" } }).find("'down' must be") != std::string::npos);
		CHECK(RunError(registry, session, "input.gamepad", { { "connected", false }, { "name", "Pad" } }).find("'name' names a gamepad being connected") != std::string::npos);
		CHECK(RunError(registry, session, "input.gamepad", { { "connected", true }, { "down", true } }).find("'down' goes with 'button'") != std::string::npos);
		CHECK(RunError(registry, session, "input.gamepad", { { "connected", true }, { "value", 1 } }).find("'value' goes with 'axis'") != std::string::npos);
		CHECK(RunError(registry, session, "input.gamepad", { { "connected", true }, { "name", std::string(300, 'x') } }).find("'name' must be at most 256") != std::string::npos);
		// A rejected request changes nothing, not even the connection it asked for.
		CHECK_FALSE(Input::IsGamepadConnected(0));
		// A physical gamepad is the device's: it cannot be driven or disconnected without taking it over.
		GamepadDeviceState device;
		Input::UpdateGamepadFromDevice(5, &device);
		CHECK(RunError(registry, session, "input.gamepad", { { "index", 5 }, { "button", "A" } }).find("gamepad 5 is a physical device; pass connected: true") != std::string::npos);
		CHECK(RunError(registry, session, "input.gamepad", { { "index", 5 }, { "connected", false } }).find("cannot be disconnected") != std::string::npos);
		// Taking it over: connected: true makes it injected, released.
		Run(registry, session, "input.gamepad", { { "index", 5 }, { "connected", true }, { "button", "A" } });
		CHECK(Input::GetGamepadSource(5) == GamepadSource::Injected);
		CHECK(Input::IsGamepadButtonDown(5, GamepadButton::A));
		Run(registry, session, "input.gamepad", { { "index", 5 }, { "connected", false } });

		Run(registry, session, "replay.record_start");
		Run(registry, session, "play.start");
		Run(registry, session, "input.gamepad", { { "index", 1 }, { "connected", true }, { "name", "Test Pad" }, { "axis", "LeftX" }, { "value", 1 } });
		CHECK(Input::GetGamepadName(1) == "Test Pad");
		Run(registry, session, "play.step", { { "frames", 30 } });
		Run(registry, session, "input.gamepad", { { "index", 1 }, { "axis", "LeftX" }, { "value", 0 } });
		Run(registry, session, "input.gamepad", { { "index", 1 }, { "button", "DPadDown" } });
		Run(registry, session, "play.step", { { "frames", 1 } });
		Run(registry, session, "input.gamepad", { { "index", 1 }, { "button", "DPadDown" }, { "down", false } });
		Run(registry, session, "input.gamepad", { { "index", 1 }, { "button", "A" } });
		Run(registry, session, "play.step", { { "frames", 1 } });
		Run(registry, session, "input.gamepad", { { "index", 1 }, { "button", "A" }, { "down", false } });
		const json live = Run(registry, session, "play.step", { { "frames", 2 }, { "hash", true } });

		// ui.layout describes the widget, its state and focus while playing.
		const json item = Run(registry, session, "ui.layout")["items"][0];
		CHECK(item["widget"]["kind"] == "UICheckbox");
		CHECK(item["widget"]["checked"] == true);
		CHECK(item["widget"]["focused"] == true);
		CHECK(item["widget"]["state"] == "Highlighted");
		CHECK(item["widget"]["interactable"] == true);
		CHECK(item["widget"]["target"] == 0);

		const json saved = Run(registry, session, "replay.record_stop", { { "path", "Replays/Pad.breplay" } });
		// Six gamepad events, the view and where play started.
		CHECK(saved["events"] == 8);
		// The replay starts without the injected gamepad (still connected here) and connects it on its frame.
		CHECK(Input::IsGamepadConnected(1));
		const json replayed = Run(registry, session, "replay.run", { { "path", "Replays/Pad.breplay" }, { "assertHash", true }, { "assertNoErrors", true } });
		CHECK(replayed["stateHash"] == live["stateHash"]);
		Run(registry, session, "play.stop");
		Input::SetGamepadConnected(1, false);
	}

	TEST_CASE("Recording starts with the injected gamepads; replays run with the headless view whatever the host")
	{
		SueviteTest::TempProject temp("AutomationReplayHost");
		CommandRegistry registry;
		AutomationSession session;
		Input::ForgetInjectedGamepads();
		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/Count.lua" }, { "content", R"(
			local C = {}
			function C:OnClick() self.Entity.Translation = self.Entity.Translation + Vec3(1, 0, 0) end
			function C:OnUpdate()
				local held = Input.IsGamepadButtonDown(2, "B") and 1 or 0
				local mouse = Input.GetMousePosition().x
				self.Entity.Translation = self.Entity.Translation + Vec3(0, Input.GetGamepadAxis(2, "RightX") + held + mouse, #Input.GetGamepads())
			end
			return C
		)" } });
		Run(registry, session, "entity.create", { { "name", "Button" }, { "components", { { "UIRect", { { "AnchorMin", { 0, 0 } }, { "AnchorMax", { 0, 0 } }, { "Pivot", { 0, 0 } }, { "Size", { 200, 100 } } } }, { "UIButton", json::object() }, { "Script", { { "Script", "Assets/Scripts/Count.lua" } } } } } });

		// A gamepad connected (and pushed) before recording starts is part of the recording.
		Run(registry, session, "play.start");
		Run(registry, session, "input.gamepad", { { "index", 2 }, { "connected", true }, { "name", "Early" }, { "axis", "RightX" }, { "value", 0.5 } });
		Run(registry, session, "input.gamepad", { { "index", 2 }, { "button", "B" } });
		// No mouse position yet when recording starts: the first recorded frame reads 0, and so must the replay's.
		Input::ResetMousePosition();
		CHECK(Run(registry, session, "replay.record_start")["physicalGamepads"].empty());
		Run(registry, session, "play.step", { { "frames", 1 } });
		Run(registry, session, "input.mouse", { { "position", { 50, 50 } }, { "button", "Left" }, { "down", true } });
		Run(registry, session, "play.step", { { "frames", 1 } });
		Run(registry, session, "input.mouse", { { "button", "Left" }, { "down", false } });
		const json live = Run(registry, session, "play.step", { { "frames", 3 }, { "hash", true } });
		Run(registry, session, "replay.record_stop", { { "path", "Replays/Host.breplay" } });
		CHECK(Run(registry, session, "lua.exec", { { "code", "return Scene.FindEntityByName('Button').Translation.x" } })["result"] == "1.0");

		// An editor-like host: the view offset and scaled, the mouse elsewhere, a physical gamepad connected. The
		// replay still clicks (headless view, from no mouse position) and sees only its own gamepad, restored with
		// what it held.
		const GameUI::HostState editor{ { 300.0f, 200.0f }, { 640.0f, 360.0f }, false, false };
		GameUI::SetHostState(editor);
		Input::SetMousePosition({ 900.0f, 900.0f });
		GamepadDeviceState device;
		Input::UpdateGamepadFromDevice(0, &device);
		const json replayed = Run(registry, session, "replay.run", { { "path", "Replays/Host.breplay" }, { "assertHash", true }, { "assertNoErrors", true } });
		CHECK(replayed["stateHash"] == live["stateHash"]);
		CHECK(Run(registry, session, "lua.exec", { { "code", "return Input.GetGamepadName(2)" } })["result"] == "Early");
		// Physical gamepads are back after the replay.
		CHECK(Input::IsDeviceGamepadsEnabled());
		Input::UpdateGamepadFromDevice(0, &device);
		CHECK(Input::IsGamepadConnected(0));
		Input::UpdateGamepadFromDevice(0, nullptr);
		const GameUI::HostState restored = GameUI::GetHostState();
		CHECK(restored.ViewportOrigin == editor.ViewportOrigin);
		CHECK(restored.ViewportSize == editor.ViewportSize);
		CHECK_FALSE(restored.PointerEnabled);
		CHECK_FALSE(restored.NavigationEnabled);
		// A replay that fails restores the host too, and names the event that failed.
		const json bad = { { "Format", "SueviteReplay" }, { "Version", 1 }, { "Frames", 2 }, { "RandomSeed", Project::GetActiveRandomSeed() }, { "Events", json::array({ { { "frame", 1 }, { "command", "input.gamepad" }, { "params", { { "button", "A" } } } } }) } };
		Run(registry, session, "asset.write", { { "path", "Replays/Bad.breplay" }, { "content", bad.dump() } });
		const std::string error = RunError(registry, session, "replay.run", { { "path", "Replays/Bad.breplay" } });
		INFO(error);
		CHECK(error.find("'Replays/Bad.breplay' event 0 (frame 1, input.gamepad): gamepad 0 is not connected") != std::string::npos);
		CHECK(GameUI::GetHostState().ViewportOrigin == editor.ViewportOrigin);
		CHECK(Input::IsDeviceGamepadsEnabled());
		GameUI::SetHostState({});
		// Stopping play forgets injected gamepads.
		Run(registry, session, "play.stop");
		CHECK_FALSE(Input::IsGamepadConnected(2));
	}

	TEST_CASE("input.actions reports the project's actions, and the session's with their state while playing")
	{
		SueviteTest::TempProject temp("AutomationInputActions");
		SueviteTest::ScopedGameInput restore;
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "project.set", { { "inputActions", { { "Actions", { { { "Name", "Jump" }, { "Bindings", { { { "Key", "Space" } } } } }, { { "Name", "MoveX" }, { "Type", "Axis" }, { "Bindings", { { { "Key", "D" } }, { { "Key", "A" }, { "Scale", -1 } } } } } } } } } });
		json result = Run(registry, session, "input.actions");
		CHECK(result["playing"] == false);
		REQUIRE(result["actions"].size() == 2);
		CHECK(result["actions"][0]["Name"] == "Jump");
		CHECK_FALSE(result["actions"][0].contains("Value"));

		Run(registry, session, "play.start");
		Run(registry, session, "input.key", { { "key", "Space" } });
		Run(registry, session, "input.key", { { "key", "A" } });
		result = Run(registry, session, "input.actions");
		CHECK(result["playing"] == true);
		CHECK(result["actions"][0]["Value"] == 1.0);
		CHECK(result["actions"][0]["Down"] == true);
		CHECK(result["actions"][0]["Pressed"] == true);
		CHECK(result["actions"][1]["Value"] == -1.0);
		Run(registry, session, "play.step", { { "frames", 1 } });
		CHECK(Run(registry, session, "input.actions")["actions"][0]["Pressed"] == false);
		// The session's bindings, as a script rebound them; the project keeps its own.
		Run(registry, session, "lua.exec", { { "code", "Input.SetBindings('Jump', { { Key = 'W' } })" } });
		result = Run(registry, session, "input.actions");
		CHECK(result["actions"][0]["Bindings"][0]["Key"] == "W");
		// Both frames are read through the current bindings, so a rebinding is not a release.
		CHECK(result["actions"][0]["Down"] == false);
		CHECK(result["actions"][0]["Released"] == false);
		Run(registry, session, "play.stop");
		CHECK(Run(registry, session, "input.actions")["actions"][0]["Bindings"][0]["Key"] == "Space");
		// A project rebinding through project.set applies from the next play.
		Run(registry, session, "project.set", { { "inputActions", { { "Actions", { { { "Name", "Fire" } } } } } } });
		Run(registry, session, "play.start");
		CHECK(Run(registry, session, "input.actions")["actions"][0]["Name"] == "Fire");
		Run(registry, session, "play.stop");
	}

	TEST_CASE("A replay records routing changes between recorded commands, so it gates input the same way")
	{
		SueviteTest::TempProject temp("AutomationReplayRouting");
		SueviteTest::ScopedGameInput restore;
		CommandRegistry registry;
		AutomationSession session;
		// Releases and holds of Space move the probe, so the state hash shows what the game saw.
		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/Keys.lua" }, { "content", R"(
			local K = {}
			function K:OnUpdate()
				local t = self.Entity.Translation
				if Input.IsKeyReleased('Space') then t = t + Vec3(1, 0, 0) end
				if Input.IsKeyDown('Space') then t = t + Vec3(0, 1, 0) end
				self.Entity.Translation = t
			end
			return K
		)" } });
		Run(registry, session, "entity.create", { { "name", "Probe" }, { "components", { { "Script", { { "Script", "Assets/Scripts/Keys.lua" } } } } } });
		Run(registry, session, "play.start");
		Run(registry, session, "replay.record_start");
		Run(registry, session, "input.key", { { "key", "Space" } });
		Run(registry, session, "play.step", { { "frames", 1 } });
		// The host takes the keyboard away and gives it back with no input command in between.
		GameUI::SetNavigationEnabled(false);
		Run(registry, session, "play.step", { { "frames", 1 } });
		GameUI::SetNavigationEnabled(true);
		const json live = Run(registry, session, "play.step", { { "frames", 2 }, { "hash", true } });
		CHECK(Run(registry, session, "lua.exec", { { "code", "local t = Scene.FindEntityByName('Probe').Translation; return t.x .. ',' .. t.y" } })["result"] == "1.0,1.0");
		const json events = Run(registry, session, "replay.record_stop", { { "path", "Replays/Routing.breplay" } });
		CHECK(events["events"] == 4);
		const json replayed = Run(registry, session, "replay.run", { { "path", "Replays/Routing.breplay" }, { "assertHash", true }, { "assertNoErrors", true } });
		CHECK(replayed["stateHash"] == live["stateHash"]);
		Run(registry, session, "play.stop");
	}

	TEST_CASE("Injected input reaches the game only through the host's routing, like a real keyboard")
	{
		SueviteTest::TempProject temp("AutomationInjectedRouting");
		SueviteTest::ScopedGameInput restore;
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "project.set", { { "inputActions", { { "Actions", { { { "Name", "Jump" }, { "Bindings", { { { "Key", "Space" } } } } } } } } } });
		// An editor-like host whose Game view does not have focus: input.key holds Space, the game does not see it.
		GameUI::SetHostState({ { 0.0f, 0.0f }, { 640.0f, 360.0f }, false, false });
		Run(registry, session, "play.start");
		Run(registry, session, "input.key", { { "key", "Space" } });
		CHECK(Run(registry, session, "input.actions")["actions"][0]["Down"] == false);
		// Focus comes back while Space is held: still not the game's until it is pressed again.
		GameUI::SetNavigationEnabled(true);
		CHECK(Run(registry, session, "input.actions")["actions"][0]["Down"] == false);
		Run(registry, session, "input.key", { { "key", "Space" }, { "down", false } });
		Run(registry, session, "input.key", { { "key", "Space" } });
		CHECK(Run(registry, session, "input.actions")["actions"][0]["Pressed"] == true);
		Run(registry, session, "play.stop");
	}

	TEST_CASE("Hosts give the game its view before OnCreate, except for replays")
	{
		SueviteTest::TempProject temp("AutomationBeforeRuntimeStart");
		SueviteTest::ScopedGameInput restore;
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/View.lua" }, { "content", R"(
			local V = {}
			function V:OnCreate() self.Entity.Translation = Vec3(Input.GetViewSize().x, Input.GetViewSize().y, 0) end
			return V
		)" } });
		Run(registry, session, "entity.create", { { "name", "Probe" }, { "components", { { "Script", { { "Script", "Assets/Scripts/View.lua" } } } } } });
		int calls = 0;
		session.BeforeRuntimeStart = [&calls]() {
			calls++;
			GameUI::SetResolution(glm::vec2(1280.0f, 720.0f));
		};
		const auto probe = [&]() { return Run(registry, session, "lua.exec", { { "code", "local t = Scene.FindEntityByName('Probe').Translation; return t.x .. ',' .. t.y" } })["result"]; };
		Run(registry, session, "play.start");
		CHECK(calls == 1);
		CHECK(probe() == "1280.0,720.0");
		Run(registry, session, "replay.record_start");
		Run(registry, session, "play.step", { { "frames", 1 } });
		Run(registry, session, "replay.record_stop", { { "path", "Replays/View.breplay" } });
		Run(registry, session, "play.stop");
		// Simulate does not run scripts: no hook. A replay runs the view it recorded, without the host's hook.
		std::string error;
		REQUIRE(session.StartPlay(error, true));
		session.StopPlay();
		Run(registry, session, "replay.run", { { "path", "Replays/View.breplay" } });
		CHECK(calls == 1);
		CHECK(probe() == "1280.0,720.0");
		CHECK(session.BeforeRuntimeStart);
		Run(registry, session, "play.stop");
	}

	TEST_CASE("A recording begun before play replays what came before play start before OnCreate")
	{
		SueviteTest::TempProject temp("AutomationReplayPlayStart");
		SueviteTest::ScopedGameInput restore;
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/Start.lua" }, { "content", R"(
			local S = {}
			function S:OnCreate() self.Entity.Translation = Vec3(Input.GetViewSize().x, Input.IsKeyDown('Space') and 1 or 0, 0) end
			function S:OnUpdate() if Input.IsKeyReleased('Space') then self.Entity.Translation = self.Entity.Translation + Vec3(0, 0, 1) end end
			return S
		)" } });
		Run(registry, session, "entity.create", { { "name", "Probe" }, { "components", { { "Script", { { "Script", "Assets/Scripts/Start.lua" } } } } } });
		// The editor shape: recording starts in Edit mode with the scene view's layout; play gives the game its own view.
		GameUI::SetHostState({ { 5.0f, 5.0f }, { 800.0f, 450.0f }, true, true });
		session.BeforeRuntimeStart = []() { GameUI::SetHostState({ { 300.0f, 100.0f }, { 640.0f, 360.0f }, true, true, glm::vec2(1280.0f, 720.0f) }); };
		Run(registry, session, "replay.record_start");
		Run(registry, session, "input.key", { { "key", "Space" } });
		Run(registry, session, "play.start");
		const auto probe = [&]() { return Run(registry, session, "lua.exec", { { "code", "local t = Scene.FindEntityByName('Probe').Translation; return t.x .. ',' .. t.y .. ',' .. t.z" } })["result"]; };
		CHECK(probe() == "1280.0,1.0,0.0");
		Run(registry, session, "play.step", { { "frames", 1 } });
		Run(registry, session, "input.key", { { "key", "Space" }, { "down", false } });
		const json live = Run(registry, session, "play.step", { { "frames", 1 }, { "hash", true } });
		CHECK(probe() == "1280.0,1.0,1.0");
		const json stopped = Run(registry, session, "replay.record_stop", { { "path", "Replays/Start.breplay" } });
		const json recording = ParseJson(*FileSystem::ReadTextFile(temp.GetDirectory() / "Replays/Start.breplay"));
		const auto marker = std::ranges::find_if(recording["Events"], [](const json& event) { return event["command"] == "playStart"; });
		REQUIRE(marker != recording["Events"].end());
		CHECK((*(marker - 1))["command"] == "view");
		CHECK((*(marker - 1))["params"]["resolution"] == json({ 1280.0, 720.0 }));
		Run(registry, session, "play.stop");

		GameUI::SetHostState({});
		const json replayed = Run(registry, session, "replay.run", { { "path", "Replays/Start.breplay" }, { "assertHash", true }, { "assertNoErrors", true } });
		CHECK(replayed["stateHash"] == live["stateHash"]);
		CHECK(probe() == "1280.0,1.0,1.0");
		Run(registry, session, "play.stop");
	}

	TEST_CASE("A replay with a malformed event is refused before it changes anything")
	{
		SueviteTest::TempProject temp("AutomationReplayMalformed");
		SueviteTest::ScopedGameInput restore;
		CommandRegistry registry;
		AutomationSession session;
		bool hookCalled = false;
		session.BeforeRuntimeStart = [&hookCalled]() { hookCalled = true; };
		const GameUI::HostState host{ { 3.0f, 4.0f }, { 500.0f, 300.0f }, false, true, glm::vec2(1000.0f, 600.0f) };
		GameUI::SetHostState(host);
		const auto replayWith = [&](const json& events) {
			const json replay = { { "Format", "SueviteReplay" }, { "Version", 1 }, { "Frames", 1 }, { "RandomSeed", Project::GetActiveRandomSeed() }, { "Events", events } };
			Run(registry, session, "asset.write", { { "path", "Replays/Bad.breplay" }, { "content", replay.dump() } });
			return RunError(registry, session, "replay.run", { { "path", "Replays/Bad.breplay" } });
		};
		CHECK(replayWith(json::array({ "input.key" })).find("event 0 is not {frame: integer, command: string, params: object}") != std::string::npos);
		CHECK(replayWith(json::array({ { { "frame", "one" }, { "command", "view" } } })).find("event 0 is not") != std::string::npos);
		CHECK(replayWith(json::array({ { { "frame", 0 }, { "command", 7 } } })).find("event 0 is not") != std::string::npos);
		CHECK(replayWith(json::array({ { { "frame", 0 }, { "command", "view" }, { "params", json::array() } } })).find("event 0 is not") != std::string::npos);
		// A bad view applied before play starts: refused, and the host keeps its view and hook.
		CHECK(replayWith(json::array({ { { "frame", 0 }, { "command", "view" }, { "params", { { "origin", { 0, 0 } }, { "size", { -1, 1 } } } } } })).find("event 0 (frame 0, view): 'size' must be") != std::string::npos);
		CHECK(GameUI::GetHostState() == host);
		CHECK(Input::IsDeviceGamepadsEnabled());
		REQUIRE(session.BeforeRuntimeStart);
		session.BeforeRuntimeStart();
		CHECK(hookCalled);
		CHECK_FALSE(session.IsPlaying());
	}

	TEST_CASE("project.set keeps the settings when saving them fails, and input.actions needs a project or Play")
	{
		SueviteTest::ScopedGameInput restore;
		{
			CommandRegistry registry;
			AutomationSession session;
			Project::SetActive(nullptr);
			CHECK(RunError(registry, session, "input.actions").find("no project") != std::string::npos);
		}
		SueviteTest::TempProject temp("AutomationProjectSetRollback");
		CommandRegistry registry;
		AutomationSession session;
		CHECK(RunError(registry, session, "project.set", { { "inputActions", nullptr } }).find("inputActions") != std::string::npos);
		// A directory where Input.binput should go: the file cannot be written, and nothing changes.
		std::filesystem::create_directories(temp.GetDirectory() / Project::InputFileName);
		CHECK(RunError(registry, session, "project.set", { { "name", "Renamed" }, { "inputActions", { { "Actions", { { { "Name", "Jump" } } } } } } }).find("cannot replace") != std::string::npos);
		CHECK(Project::GetActive()->GetConfig().Name == "AutomationProjectSetRollback");
		CHECK(Project::GetActive()->GetConfig().InputActions.IsEmpty());
		CHECK(Run(registry, session, "project.info")["name"] == "AutomationProjectSetRollback");
		std::filesystem::remove_all(temp.GetDirectory() / Project::InputFileName);
		// The project file cannot be written after Input.binput was: the actions file is put back too (here: removed,
		// as there was none), so the files match the settings shown.
		const std::filesystem::path projectFile = temp.GetDirectory() / Project::FileName;
		const std::string projectText = *FileSystem::ReadTextFile(projectFile);
		std::filesystem::remove(projectFile);
		std::filesystem::create_directories(projectFile);
		CHECK(RunError(registry, session, "project.set", { { "inputActions", { { "Actions", { { { "Name", "Jump" } } } } } } }).find("cannot replace") != std::string::npos);
		CHECK_FALSE(std::filesystem::exists(temp.GetDirectory() / Project::InputFileName));
		CHECK(Project::GetActive()->GetConfig().InputActions.IsEmpty());
		std::filesystem::remove_all(projectFile);
		temp.WriteFile(Project::FileName, projectText);
		Run(registry, session, "project.set", { { "inputActions", { { "Actions", { { { "Name", "Jump" } } } } } } });
		// Once saved, a failed project file write puts the previous actions file back exactly, hand edits included.
		const std::string handEdited = R"({"Actions": [{"Name": "Jump", "Bindings": [{"Key": "J"}]}]})";
		temp.WriteFile(Project::InputFileName, handEdited);
		std::filesystem::remove(projectFile);
		std::filesystem::create_directories(projectFile);
		CHECK(RunError(registry, session, "project.set", { { "inputActions", { { "Actions", { { { "Name", "Dash" } } } } } } }).find("cannot replace") != std::string::npos);
		CHECK(*FileSystem::ReadTextFile(temp.GetDirectory() / Project::InputFileName) == handEdited);
		CHECK(Project::GetActive()->GetConfig().InputActions.Find("Jump"));
		std::filesystem::remove_all(projectFile);
		temp.WriteFile(Project::FileName, projectText);
		// Simulate runs no scripts: input.actions reports the project's actions, not a session's.
		std::string error;
		REQUIRE(session.StartPlay(error, true));
		const json result = Run(registry, session, "input.actions");
		CHECK(result["playing"] == false);
		CHECK(result["actions"][0]["Name"] == "Jump");
		CHECK_FALSE(result["actions"][0].contains("Value"));
		session.StopPlay();
	}

	TEST_CASE("A replay records and restores the game resolution scripts see the mouse in")
	{
		SueviteTest::TempProject temp("AutomationReplayResolution");
		SueviteTest::ScopedGameInput restore;
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/Mouse.lua" }, { "content", R"(
			local M = {}
			function M:OnUpdate() if Input.IsMouseButtonPressed('Left') then self.Entity.Translation = Vec3(Input.GetMousePosition().x, Input.GetMousePosition().y, 0) end end
			return M
		)" } });
		Run(registry, session, "entity.create", { { "name", "Probe" }, { "components", { { "Script", { { "Script", "Assets/Scripts/Mouse.lua" } } } } } });
		// The editor's Game view: a 960 x 540 image at (100, 50) of a 1280 x 720 game. Window (580, 320) is game
		// (640, 360).
		GameUI::SetHostState({ { 100.0f, 50.0f }, { 960.0f, 540.0f }, true, true, glm::vec2(1280.0f, 720.0f) });
		Run(registry, session, "play.start");
		Run(registry, session, "replay.record_start");
		Run(registry, session, "input.mouse", { { "position", { 580, 320 } }, { "button", "Left" }, { "down", true } });
		Run(registry, session, "play.step", { { "frames", 1 } });
		Run(registry, session, "input.mouse", { { "button", "Left" }, { "down", false } });
		const json live = Run(registry, session, "play.step", { { "frames", 1 }, { "hash", true } });
		CHECK(Run(registry, session, "lua.exec", { { "code", "local t = Scene.FindEntityByName('Probe').Translation; return t.x .. ',' .. t.y" } })["result"] == "640.0,360.0");
		Run(registry, session, "replay.record_stop", { { "path", "Replays/Resolution.breplay" } });
		const json replay = ParseJson(*FileSystem::ReadTextFile(temp.GetDirectory() / "Replays/Resolution.breplay"));
		CHECK(replay["Events"][0]["command"] == "view");
		CHECK(replay["Events"][0]["params"]["resolution"] == json({ 1280.0, 720.0 }));
		// ui.layout reports what scripts see.
		CHECK(Run(registry, session, "ui.layout")["view"]["resolution"] == json({ 1280.0, 720.0 }));

		GameUI::SetHostState({});
		CHECK(Run(registry, session, "ui.layout")["view"]["resolution"] == json({ 1920.0, 1080.0 }));
		// Replayed in another host (no pointer, another view): the recorded view applies, then the host's comes back.
		const GameUI::HostState other{ { 7.0f, 9.0f }, { 320.0f, 200.0f }, false, true, glm::vec2(640.0f, 400.0f) };
		GameUI::SetHostState(other);
		const json replayed = Run(registry, session, "replay.run", { { "path", "Replays/Resolution.breplay" }, { "assertHash", true }, { "assertNoErrors", true } });
		CHECK(replayed["stateHash"] == live["stateHash"]);
		CHECK(GameUI::GetHostState() == other);
		CHECK_FALSE(Input::HasGamePointer());
		GameUI::SetHostState({});

		// A bad resolution is an error naming the event; a null one means the viewport size, like older replays.
		const auto viewReplay = [](const json& params) {
			return json{ { "Format", "SueviteReplay" }, { "Version", 1 }, { "Frames", 1 }, { "RandomSeed", Project::GetActiveRandomSeed() }, { "Events", json::array({ { { "frame", 0 }, { "command", "view" }, { "params", params } } }) } };
		};
		Run(registry, session, "asset.write", { { "path", "Replays/BadResolution.breplay" }, { "content", viewReplay({ { "origin", { 0, 0 } }, { "size", { 100, 100 } }, { "resolution", { 100, -1 } } }).dump() } });
		CHECK(RunError(registry, session, "replay.run", { { "path", "Replays/BadResolution.breplay" } }).find("'resolution' must be [width, height] with positive values") != std::string::npos);
		Run(registry, session, "asset.write", { { "path", "Replays/NullResolution.breplay" }, { "content", viewReplay({ { "origin", { 0, 0 } }, { "size", { 100, 100 } }, { "resolution", nullptr } }).dump() } });
		CHECK(Run(registry, session, "replay.run", { { "path", "Replays/NullResolution.breplay" } })["scriptErrors"].empty());
		Run(registry, session, "play.stop");
	}

	TEST_CASE("A replay maps mouse positions through the view it was recorded in")
	{
		SueviteTest::TempProject temp("AutomationReplayView");
		SueviteTest::ScopedGameInput restore;
		CommandRegistry registry;
		AutomationSession session;
		Input::ForgetInjectedGamepads();
		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/Count.lua" }, { "content", R"(
			local C = {}
			function C:OnClick() self.Entity.Translation = self.Entity.Translation + Vec3(1, 0, 0) end
			return C
		)" } });
		// A button at (1000, 500) - (1200, 600) on the canvas.
		Run(registry, session, "entity.create", { { "name", "Button" }, { "components", { { "UIRect", { { "AnchorMin", { 0, 0 } }, { "AnchorMax", { 0, 0 } }, { "Pivot", { 0, 0 } }, { "Position", { 1000, 500 } }, { "Size", { 200, 100 } } } }, { "UIButton", json::object() }, { "Script", { { "Script", "Assets/Scripts/Count.lua" } } } } } });

		// Recorded in an editor-like view: a 960 x 540 panel at (100, 50), half scale. Canvas (1100, 550) is window
		// (650, 325), which on the headless canvas is outside the button.
		GameUI::SetHostState({ { 100.0f, 50.0f }, { 960.0f, 540.0f }, true, true });
		Run(registry, session, "play.start");
		Run(registry, session, "replay.record_start");
		Run(registry, session, "input.mouse", { { "position", { 650, 325 } }, { "button", "Left" }, { "down", true } });
		Run(registry, session, "play.step", { { "frames", 1 } });
		Run(registry, session, "input.mouse", { { "button", "Left" }, { "down", false } });
		const json live = Run(registry, session, "play.step", { { "frames", 2 }, { "hash", true } });
		Run(registry, session, "replay.record_stop", { { "path", "Replays/View.breplay" } });
		CHECK(Run(registry, session, "lua.exec", { { "code", "return Scene.FindEntityByName('Button').Translation.x" } })["result"] == "1.0");

		// Replayed headless: the recorded view applies, the click lands, and the host's view comes back.
		GameUI::SetHostState({});
		const json replayed = Run(registry, session, "replay.run", { { "path", "Replays/View.breplay" }, { "assertHash", true }, { "assertNoErrors", true } });
		CHECK(replayed["stateHash"] == live["stateHash"]);
		CHECK(GameUI::GetHostState() == GameUI::HostState{});

		// A bad view event is an error naming the event.
		const json bad = { { "Format", "SueviteReplay" }, { "Version", 1 }, { "Frames", 1 }, { "RandomSeed", Project::GetActiveRandomSeed() }, { "Events", json::array({ { { "frame", 0 }, { "command", "view" }, { "params", { { "origin", { 0, 0 } }, { "size", { 0, 100 } } } } } }) } };
		Run(registry, session, "asset.write", { { "path", "Replays/BadView.breplay" }, { "content", bad.dump() } });
		CHECK(RunError(registry, session, "replay.run", { { "path", "Replays/BadView.breplay" } }).find("event 0 (frame 0, view): 'size' must be [width, height] with positive values") != std::string::npos);
		Run(registry, session, "play.stop");
	}

	TEST_CASE("ui.layout reports widgets with several widget components or a missing target")
	{
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "scene.new", { { "name", "UI" }, { "empty", true } });
		Run(registry, session, "entity.create", { { "name", "Both" }, { "components", { { "UIRect", json::object() }, { "UISlider", { { "Value", 0.25 } } }, { "UICheckbox", json::object() } } } });
		const json menu = Run(registry, session, "entity.create", { { "name", "Menu" } });
		Run(registry, session, "entity.create", { { "name", "Plain" } });
		Run(registry, session, "entity.create", { { "name", "Calls" }, { "components", { { "UIRect", json::object() }, { "UIButton", { { "Target", "Plain" }, { "OnClick", "Go" } } } } } });
		// Targets resolve by name in commands, like every entity reference.
		Run(registry, session, "entity.create", { { "name", "Lost" }, { "components", { { "UIRect", json::object() }, { "UIButton", { { "Target", "Menu" } } } } } });
		Run(registry, session, "entity.destroy", { { "entity", "Menu" } });
		const json layout = Run(registry, session, "ui.layout");
		REQUIRE(layout["items"].size() == 3);
		CHECK(layout["items"][0]["widget"]["kind"] == "UISlider");
		CHECK(layout["items"][0]["widget"]["value"] == 0.25);
		// Not playing: no state or focus.
		CHECK_FALSE(layout["items"][0]["widget"].contains("state"));
		CHECK(layout["items"][0]["widget"]["callback"] == "OnValueChanged");
		REQUIRE(layout["problems"].size() == 4);
		CHECK(layout["problems"][0]["problem"] == "several widget components: it acts as its UISlider only");
		// The default callback on the widget itself, which has no Script.
		CHECK(layout["problems"][1]["problem"] == "UISlider calls OnValueChanged on 'Both', which has no Script");
		CHECK(layout["problems"][2]["problem"] == "UIButton calls Go on 'Plain', which has no Script");
		CHECK(layout["problems"][3]["problem"] == "UIButton Target " + std::to_string(menu["id"].get<uint64_t>()) + " does not exist (its callback cannot run)");
		// The host's view: headless, mouse positions are canvas units.
		CHECK(layout["view"]["origin"] == json({ 0.0, 0.0 }));
		CHECK(layout["view"]["size"] == json({ 1920.0, 1080.0 }));
		CHECK(layout["view"]["pointerEnabled"] == true);
		CHECK(layout["view"]["navigationEnabled"] == true);
		// A callback name only C++ can write (the registry rejects it) calls nothing, and says so.
		Entity calls = session.GetScene()->FindEntityByName("Calls");
		REQUIRE(calls);
		calls.GetComponent<UIButtonComponent>().OnClick = "not a name";
		const json repaired = Run(registry, session, "ui.layout");
		CHECK(repaired["problems"][2]["problem"] == "UIButton callback 'not a name' is not a script method name (it calls nothing)");
	}

	TEST_CASE("ui.layout reports images and fonts that will not load")
	{
		SueviteTest::TempProject project("UILayoutProblems");
		project.WriteFile("Assets/Fonts/Bad.ttf", std::string(500, 'x'));
		// Images and fonts that load are no problem.
		const std::filesystem::path data = std::filesystem::path(SUEVITE_TEST_DATA_DIR) / "FeatureTest/Assets";
		std::filesystem::create_directories(project.GetDirectory() / "Assets/Textures");
		std::filesystem::copy_file(data / "Textures/UIPanel.png", project.GetDirectory() / "Assets/Textures/Panel.png");
		std::filesystem::copy_file(data / "Fonts/Karla-Regular.ttf", project.GetDirectory() / "Assets/Fonts/Karla.ttf");
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "scene.new", { { "name", "UI" }, { "empty", true } });
		Run(registry, session, "entity.create", { { "name", "Panel" }, { "components", { { "UIRect", json::object() }, { "UIImage", { { "Texture", "Assets/Textures/Missing.png" } } } } } });
		Run(registry, session, "entity.create", { { "name", "Label" }, { "components", { { "UIRect", json::object() }, { "UIText", { { "Font", "Assets/Fonts/Bad.ttf" } } } } } });
		Run(registry, session, "entity.create", { { "name", "Plain" }, { "components", { { "UIText", json::object() } } } });
		Run(registry, session, "entity.create", { { "name", "Good" }, { "components", { { "UIImage", { { "Texture", "Assets/Textures/Panel.png" } } }, { "UIText", { { "Font", "Assets/Fonts/Karla.ttf" } } } } } });
		// Each entity using a bad font is reported (the file is checked once).
		Run(registry, session, "entity.create", { { "name", "Label2" }, { "components", { { "UIText", { { "Font", "Assets/Fonts/Bad.ttf" } } } } } });

		const json problems = Run(registry, session, "ui.layout")["problems"];
		REQUIRE(problems.size() == 3);
		CHECK(problems[2]["name"] == "Label2");
		CHECK(problems[0]["name"] == "Panel");
		CHECK(problems[0]["problem"].get<std::string>().find("UIImage texture 'Assets/Textures/Missing.png'") != std::string::npos);
		CHECK(problems[1]["name"] == "Label");
		CHECK(problems[1]["problem"].get<std::string>().find("not a TrueType font") != std::string::npos);
	}
}

TEST_CASE("Log cursors and error filters retain their schema-to-handler contract")
{
	CommandRegistry registry;
	AutomationSession session;
	const auto cursor = Run(registry, session, "log.get")["next"];
	SV_CORE_WARN("Schema log warning");
	SV_CORE_ERROR("Schema log error");
	const auto result = Run(registry, session, "log.get", { { "since", cursor }, { "errorsOnly", true } });
	REQUIRE(result["messages"].size() == 1);
	CHECK(result["messages"][0]["text"] == "Schema log error");
	CHECK(result["next"] > cursor);
}

TEST_SUITE("Automation")
{
	TEST_CASE("asset.refresh and asset.write hot reload scripts while the game runs")
	{
		SueviteTest::TempProject temp("AutomationHotReload");
		CommandRegistry registry;
		AutomationSession session;
		CHECK(Run(registry, session, "asset.refresh")["changed"].empty());
		const std::string script = "Assets/Scripts/Mover.lua";
		const auto mover = [](int scale, const char* extra = "") {
			return fmt::format(R"(
				local Mover = {{}}
				function Mover:OnCreate() self.Steps = 0 end
				function Mover:OnUpdate(dt) self.Steps = self.Steps + 1; self.Entity.Translation = Vec3(self.Steps * {}, 0, 0) end
				{}
				return Mover
			)",
							   scale, extra);
		};
		const auto x = [&]() { return Run(registry, session, "entity.transform", { { "entity", "Mover" } })["local"]["Translation"][0].get<double>(); };
		Run(registry, session, "asset.write", { { "path", script }, { "content", mover(1) } });
		Run(registry, session, "entity.create", { { "name", "Mover" }, { "components", { { "Script", { { "Script", script } } } } } });
		Run(registry, session, "play.start");
		Run(registry, session, "play.step", { { "frames", 2 } });
		CHECK(x() == 2.0);

		// An edit made outside the session (an agent's own file tools, a text editor).
		temp.WriteFile(script, mover(10, "function Mover:OnReload() self.Reloaded = true end"));
		json refresh = Run(registry, session, "asset.refresh");
		CHECK(refresh["changed"] == json::array({ { { "path", script }, { "type", "Modified" } } }));
		CHECK(refresh["scripts"]["reloaded"] == json::array({ script }));
		CHECK(refresh["scripts"]["instances"] == 1);
		CHECK(refresh["scripts"]["failed"].empty());
		CHECK(Run(registry, session, "lua.exec", { { "code", "Scene.FindEntityByName('Mover'):GetScript().Reloaded" } })["result"] == "true");
		Run(registry, session, "play.step");
		// The instance kept its count.
		CHECK(x() == 30.0);
		CHECK(Run(registry, session, "asset.refresh")["changed"].empty());

		// asset.write reloads at once, and its own write is not reported later.
		const json written = Run(registry, session, "asset.write", { { "path", script }, { "content", mover(100) } });
		CHECK(written["scripts"]["reloaded"] == json::array({ script }));
		Run(registry, session, "play.step");
		CHECK(x() == 400.0);
		CHECK(Run(registry, session, "asset.refresh")["changed"].empty());

		// A script that does not load: the running version stays.
		const json broken = Run(registry, session, "asset.write", { { "path", script }, { "content", "local = = 1" } });
		REQUIRE(broken["scripts"]["failed"].size() == 1);
		CHECK(broken["scripts"]["failed"][0]["path"] == script);
		// The next step reports the failed reload with the frame's script errors.
		const json step = Run(registry, session, "play.step");
		REQUIRE(step["scriptErrors"].size() == 1);
		CHECK(step["scriptErrors"][0].get<std::string>().find("previous version keeps running") != std::string::npos);
		CHECK(x() == 500.0);
		// 'paths' reloads a file whether or not it changed.
		temp.WriteFile(script, mover(1000));
		const json forced = Run(registry, session, "asset.refresh", { { "paths", json::array({ script }) } });
		CHECK(forced["changed"] == json::array({ { { "path", script }, { "type", "Modified" } } }));
		CHECK(forced["scripts"]["reloaded"] == json::array({ script }));
		CHECK(Run(registry, session, "asset.refresh")["changed"].empty());
		Run(registry, session, "play.step");
		CHECK(x() == 6000.0);
		// A path spelled differently is the same file, reported and acknowledged under its normal key.
		temp.WriteFile(script, mover(1));
		const json dotted = Run(registry, session, "asset.refresh", { { "paths", json::array({ "Assets/Scripts/./Mover.lua" }) } });
		CHECK(dotted["changed"] == json::array({ { { "path", script }, { "type", "Modified" } } }));
		CHECK(dotted["scripts"]["reloaded"] == json::array({ script }));
		CHECK(Run(registry, session, "asset.refresh")["changed"].empty());
		Run(registry, session, "play.step");
		// A removed script keeps running until play stops; written again, it is hot reloaded.
		std::filesystem::remove(temp.GetDirectory() / script);
		const json removed = Run(registry, session, "asset.refresh");
		CHECK(removed["changed"] == json::array({ { { "path", script }, { "type", "Removed" } } }));
		CHECK(removed["scripts"]["hotReload"] == "none");
		const double before = x();
		Run(registry, session, "play.step");
		CHECK(x() == before + 1.0);
		temp.WriteFile(script, mover(3));
		const json added = Run(registry, session, "asset.refresh");
		CHECK(added["changed"][0]["type"] == "Added");
		CHECK(added["scripts"]["hotReload"] == "applied");
		CHECK(added["scripts"]["reloaded"] == json::array({ script }));
		// An OnReload error is reported with the reload (and disables the instance, as any callback error does).
		const json failing = Run(registry, session, "asset.write", { { "path", script }, { "content", mover(3, "function Mover:OnReload() error('no') end") } });
		CHECK(failing["scripts"]["instances"] == 0);
		REQUIRE(failing["scripts"]["instanceErrors"].size() == 1);
		CHECK(failing["scripts"]["instanceErrors"][0].get<std::string>().find("(in OnReload)") != std::string::npos);
		Run(registry, session, "play.stop");

		// Outside Play scripts are only reported; files the session writes are never reported.
		temp.WriteFile(script, mover(2));
		refresh = Run(registry, session, "asset.refresh");
		CHECK(refresh["changed"].size() == 1);
		CHECK(refresh["scripts"]["reloaded"].empty());
		CHECK(refresh["scripts"]["hotReload"] == "notPlaying");
		Run(registry, session, "scene.save", { { "path", "Assets/Scenes/Hot.bscene" } });
		Run(registry, session, "prefab.create", { { "entity", "Mover" }, { "path", "Assets/Prefabs/Mover.bprefab" } });
		CHECK(Run(registry, session, "asset.refresh")["changed"].empty());
		std::filesystem::remove(temp.GetDirectory() / "Assets/Prefabs/Mover.bprefab");
		CHECK(Run(registry, session, "asset.refresh")["changed"] == json::array({ { { "path", "Assets/Prefabs/Mover.bprefab" }, { "type", "Removed" } } }));

		// A replay recorded across a hot reload says it may not reproduce the run.
		Run(registry, session, "replay.record_start");
		Run(registry, session, "play.start");
		Run(registry, session, "asset.write", { { "path", script }, { "content", mover(4) } });
		const json replay = Run(registry, session, "replay.record_stop", { { "path", "Assets/Replays/Hot.breplay" } });
		REQUIRE(replay["warnings"].size() == 1);
		CHECK(replay["warnings"][0].get<std::string>().find("hot reloaded") != std::string::npos);
		Run(registry, session, "play.stop");
		// Its own file is acknowledged like the others.
		CHECK(Run(registry, session, "asset.refresh")["changed"].empty());
		Run(registry, session, "replay.record_start");
		CHECK_FALSE(Run(registry, session, "replay.record_stop", { { "path", "Assets/Replays/Plain.breplay" } }).contains("warnings"));

		CHECK(RunError(registry, session, "asset.refresh", { { "paths", "Assets/Scripts/Mover.lua" } }).find("array") != std::string::npos);
		CHECK(RunError(registry, session, "asset.refresh", { { "paths", json::array({ "../x.lua" }) } }).find("..") != std::string::npos);
		// A rejected request acknowledges nothing: an edit it named is still found by the next refresh.
		temp.WriteFile(script, mover(50));
		CHECK(RunError(registry, session, "asset.refresh", { { "paths", json::array({ script, "Assets/Scripts/Mvoer.lua" }) } }).find("does not exist") != std::string::npos);
		CHECK(RunError(registry, session, "asset.refresh", { { "paths", json::array({ script, "Assets/Scripts" }) } }).find("folder") != std::string::npos);
		CHECK(Run(registry, session, "asset.refresh")["changed"] == json::array({ { { "path", script }, { "type", "Modified" } } }));
		// A typo is not a removal, and a folder names no file.
		CHECK(RunError(registry, session, "asset.refresh", { { "paths", json::array({ "Assets/Scripts/Mvoer.lua" }) } }).find("does not exist") != std::string::npos);
		CHECK(RunError(registry, session, "asset.refresh", { { "paths", json::array({ "Assets/Scripts" }) } }).find("folder") != std::string::npos);
	}

	TEST_CASE("Asset reloads reach the host, and Simulate does not hot reload scripts")
	{
		SueviteTest::TempProject temp("AutomationReloadHook");
		CommandRegistry registry;
		AutomationSession session;
		std::vector<AssetReloadReport> reports;
		session.OnAssetsReloaded = [&](const AssetReloadReport& report) { reports.push_back(report); };
		// The first refresh takes the baseline; nothing changed, so the host hears nothing.
		Run(registry, session, "asset.refresh");
		CHECK(reports.empty());
		Run(registry, session, "asset.write", { { "path", "Assets/Scripts/Sim.lua" }, { "content", "local S = {} return S" } });
		REQUIRE(reports.size() == 1);
		CHECK(reports[0].Changed == std::vector<FileChange>{ { "Assets/Scripts/Sim.lua", FileChangeType::Added } });
		// Nothing changed: no call.
		Run(registry, session, "asset.refresh");
		CHECK(reports.size() == 1);
		temp.WriteFile("Assets/Textures/T.png", "x");
		Run(registry, session, "asset.refresh");
		REQUIRE(reports.size() == 2);
		CHECK(reports[1].Changed == std::vector<FileChange>{ { "Assets/Textures/T.png", FileChangeType::Added } });
		CHECK(reports[1].HotReload == ScriptHotReload::None);

		Run(registry, session, "entity.create", { { "name", "Sim" }, { "components", { { "Script", { { "Script", "Assets/Scripts/Sim.lua" } } } } } });
		std::string error;
		REQUIRE(session.StartPlay(error, true));
		const json simulated = Run(registry, session, "asset.write", { { "path", "Assets/Scripts/Sim.lua" }, { "content", "local S = {} return S -- v2" } });
		CHECK(simulated["scripts"]["hotReload"] == "simulating");
		CHECK(simulated["scripts"]["reloaded"].empty());
		session.StopPlay();
	}

	TEST_CASE("asset.refresh needs a project and follows the active one")
	{
		CommandRegistry registry;
		AutomationSession session;
		{
			SueviteTest::TempProject first("AutomationRefreshFirst");
			Run(registry, session, "project.open", { { "path", first.GetDirectory().string() } });
			first.WriteFile("Assets/a.txt", "a");
			CHECK(Run(registry, session, "asset.refresh")["changed"].size() == 1);
		}
		CHECK(RunError(registry, session, "asset.refresh").find("no project is open") != std::string::npos);
		SueviteTest::TempProject second("AutomationRefreshSecond");
		second.WriteFile("Assets/b.txt", "b");
		Run(registry, session, "project.open", { { "path", second.GetDirectory().string() } });
		// What the newly opened project held is the baseline.
		CHECK(Run(registry, session, "asset.refresh")["changed"].empty());
	}

	TEST_CASE("EditorPreferences keep valid values and round-trip through their file")
	{
		EditorPreferences preferences;
		CHECK(preferences.GetCameraSpeed() == 1.0f);
		CHECK(preferences.GetTheme() == EditorTheme::Dark);
		CHECK(preferences.GetAutoReload());
		CHECK(preferences.GetRecentProjects().empty());
		preferences.SetCameraSpeed(100.0f);
		CHECK(preferences.GetCameraSpeed() == EditorPreferences::MaxCameraSpeed);
		preferences.SetCameraSpeed(std::numeric_limits<float>::quiet_NaN());
		CHECK(preferences.GetCameraSpeed() == EditorPreferences::MaxCameraSpeed);
		preferences.SetCameraSpeed(0.0f);
		CHECK(preferences.GetCameraSpeed() == EditorPreferences::MinCameraSpeed);

		SueviteTest::TempDirectory directory("EditorPreferences");
		const std::filesystem::path& root = directory.GetPath();
		for (int i = 0; i < 12; i++)
			preferences.AddRecentProject(root / ("Project" + std::to_string(i)));
		REQUIRE(preferences.GetRecentProjects().size() == EditorPreferences::MaxRecentProjects);
		CHECK(std::filesystem::path(preferences.GetRecentProjects()[0]) == root / "Project11");
		// The same directory spelled differently moves to the front instead of adding an entry.
		preferences.AddRecentProject(root / "Project5" / "");
		preferences.AddRecentProject(root / "x" / ".." / "Project5");
		CHECK(preferences.GetRecentProjects().size() == EditorPreferences::MaxRecentProjects);
		CHECK(std::filesystem::path(preferences.GetRecentProjects()[0]) == root / "Project5");
		CHECK(std::filesystem::path(preferences.GetRecentProjects()[1]) == root / "Project11");

		std::string error;
		CHECK(preferences.Apply({ { "theme", "Light" }, { "cameraSpeed", 2.5 }, { "autoReload", false } }, error));
		CHECK(preferences.GetTheme() == EditorTheme::Light);
		CHECK(preferences.GetCameraSpeed() == 2.5f);
		CHECK_FALSE(preferences.GetAutoReload());
		// Nothing applies when one key is invalid.
		for (const json& patch : { json{ { "theme", "Neon" }, { "cameraSpeed", 3 } }, json{ { "cameraSpeed", 50 } }, json{ { "colour", "red" } }, json{ { "recentProjects", json::array({ 5 }) } }, json(5) })
		{
			CAPTURE(patch.dump());
			const EditorPreferences before = preferences;
			CHECK_FALSE(preferences.Apply(patch, error));
			CHECK_FALSE(error.empty());
			CHECK(preferences == before);
		}
		CHECK(preferences.Apply({ { "recentProjects", json::array({ (root / "B").string(), (root / "A").string(), (root / "B").string() }) } }, error));
		REQUIRE(preferences.GetRecentProjects().size() == 2);
		CHECK(std::filesystem::path(preferences.GetRecentProjects()[0]) == root / "B");

		// Bounds as documented, and the list capped when patched too.
		CHECK(preferences.Apply({ { "cameraSpeed", 0.1 } }, error));
		CHECK(preferences.GetCameraSpeed() == EditorPreferences::MinCameraSpeed);
		CHECK(preferences.Apply({ { "cameraSpeed", 10 } }, error));
		json many = json::array();
		for (int i = 0; i < 12; i++)
			many.push_back((root / ("P" + std::to_string(i))).string());
		CHECK(preferences.Apply({ { "recentProjects", many } }, error));
		REQUIRE(preferences.GetRecentProjects().size() == EditorPreferences::MaxRecentProjects);
		CHECK(std::filesystem::path(preferences.GetRecentProjects()[0]) == root / "P0");
		CHECK(EditorPreferences::ClampCameraSpeed(std::numeric_limits<float>::infinity(), 2.0f) == 2.0f);
		CHECK(preferences.Apply({ { "recentProjects", json::array({ (root / "B").string(), (root / "A").string(), (root / "B").string() }) }, { "cameraSpeed", 2.5 } }, error));

		REQUIRE(preferences.GetRecentProjects().size() == 2);
		CHECK(std::filesystem::path(preferences.GetRecentProjects()[0]) == root / "B");
		CHECK(std::filesystem::path(preferences.GetRecentProjects()[1]) == root / "A");

		const std::filesystem::path file = root / "Editor" / EditorPreferences::FileName;
		EditorPreferences::LoadStatus status = EditorPreferences::LoadStatus::Loaded;
		CHECK(EditorPreferences::Load(file, status, error) == EditorPreferences());
		CHECK(status == EditorPreferences::LoadStatus::Missing);
		CHECK(error.empty());
		REQUIRE(preferences.Save(file, error));
		CHECK(EditorPreferences::Load(file, status, error) == preferences);
		CHECK(status == EditorPreferences::LoadStatus::Loaded);
		CHECK(error.empty());
		// A path that exists but cannot be read as a file (here a folder) is not invalid: it is left alone.
		CHECK(EditorPreferences::Load(root, status, error) == EditorPreferences());
		CHECK(status == EditorPreferences::LoadStatus::Unreadable);
		CHECK_FALSE(error.empty());
		for (const char* text : { "{ not json", R"({"theme":"Neon"})", R"({"cameraSpeed":1,"extra":true})", "[1,2]" })
		{
			CAPTURE(text);
			REQUIRE(FileSystem::WriteTextFile(file, text));
			CHECK(EditorPreferences::Load(file, status, error) == EditorPreferences());
			CHECK(status == EditorPreferences::LoadStatus::Invalid);
			CHECK(error.find(EditorPreferences::FileName) != std::string::npos);
		}
		// A rejected file is set aside, not lost.
		const auto aside = EditorPreferences::SetAside(file, error);
		REQUIRE(aside);
		CHECK_FALSE(std::filesystem::exists(file));
		CHECK(FileSystem::ReadTextFile(*aside) == std::optional<std::string>("[1,2]"));
		CHECK_FALSE(EditorPreferences::SetAside(file, error));
		CHECK_FALSE(error.empty());
		// A later bad file replaces the older backup.
		REQUIRE(FileSystem::WriteTextFile(file, "{ second"));
		CHECK(EditorPreferences::SetAside(file, error) == aside);
		CHECK(FileSystem::ReadTextFile(*aside) == std::optional<std::string>("{ second"));

		SueviteTest::ScopedEnvVar userData(Platform::UserDataDirectoryVariable, (root / "UserData").string());
		const auto preferencesDirectory = EditorPreferences::GetDirectory(error);
		REQUIRE(preferencesDirectory);
		CHECK(*preferencesDirectory == root / "UserData" / "SueviteEditor");
		CHECK(EditorPreferences::ThemeFromName("Light") == EditorTheme::Light);
		CHECK_FALSE(EditorPreferences::ThemeFromName("light"));
	}
}

#if !defined(_WIN32)
TEST_SUITE("Automation")
{
	TEST_CASE("asset.refresh fails while Assets/ cannot be read, and reports nothing as removed")
	{
		SueviteTest::TempProject temp("AutomationUnreadable");
		temp.WriteFile("Assets/Textures/T.png", "x");
		CommandRegistry registry;
		AutomationSession session;
		Run(registry, session, "asset.refresh");
		const std::filesystem::path locked = temp.GetDirectory() / "Assets/Textures";
		std::filesystem::permissions(locked, std::filesystem::perms::none);
		std::error_code probe;
		std::filesystem::directory_iterator unreadable(locked, probe);
		// Running as root reads it anyway: nothing to test then.
		if (probe)
		{
			CHECK(RunError(registry, session, "asset.refresh").find("cannot read") != std::string::npos);
			std::filesystem::permissions(locked, std::filesystem::perms::owner_all);
			CHECK(Run(registry, session, "asset.refresh")["changed"].empty());
		}
		std::filesystem::permissions(locked, std::filesystem::perms::owner_all);
	}
}
#endif
