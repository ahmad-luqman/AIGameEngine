#include "BenchmarkScene.h"
#include "WorldScene.h"

#include "Suevite/Asset/AssetManager.h"
#include "Suevite/Core/JobSystem.h"
#include "Suevite/Core/Log.h"
#include "Suevite/Core/Timer.h"
#include "Suevite/Project/Project.h"
#include "Suevite/Renderer/GraphicsDevice.h"
#include "Suevite/Renderer/RenderUtils.h"
#include "Suevite/Renderer/VulkanLoader.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string_view>

using namespace Suevite;

namespace {
	// Unwind runtime state and cached assets before releasing the device, including on a failed run.
	// Members destroy in reverse declaration order, so Graphics must remain first.
	struct BenchmarkSession
	{
		Scope<GraphicsDevice> Graphics;
		Scope<SceneRenderer> Renderer;
		nvrhi::CommandListHandle CommandList;
		Scene World;

		~BenchmarkSession()
		{
			World.OnRuntimeStop();
			JobSystem::Get().WaitIdle();
			if (Graphics)
				Graphics->WaitIdle();
			AssetManager::Clear();
			Project::SetActive(nullptr);
		}
	};

	// What a run needs to know about a scene. Checks return a problem, or nothing when the workload is whole.
	struct Workload
	{
		std::string_view Name;
		uint32_t Width;
		uint32_t Height;
		uint32_t WarmupFrames;
		uint32_t SampleFrames;
		// With a GPU: how many of the last warmup frames are drawn, and how many frames are measured.
		uint32_t RenderWarmupFrames;
		uint32_t RenderSampleFrames;
		float FixedStep;
		// Makes the workload's project active; null for none.
		std::string (*OpenProject)();
		void (*Build)(Scene&);
		std::string (*CheckStarted)(Scene&);
		std::string (*CheckMeasured)(Scene&, nlohmann::json& report);
		std::string (*CheckRendered)(const SceneRendererStatistics&);
		// After the measured frames, without a GPU; null for none.
		std::string (*Finish)(Scene&, nlohmann::json& report);
	};

	std::string CheckCrowdStarted(Scene& scene)
	{
		using namespace SueviteBenchmark;
		if (!CountWorkload(scene).IsComplete())
			return "benchmark component/body workload failed to initialize";
		if (const auto playing = CountPlayingAnimators(scene); playing != Animators)
			return fmt::format("playing animators: expected {}, got {}", Animators, playing);
		return {};
	}

	std::string CheckCrowdMeasured(Scene& scene, nlohmann::json& report)
	{
		const auto counts = SueviteBenchmark::CountWorkload(scene);
		report.update({ { "entities", counts.Entities }, { "meshes", counts.Meshes }, { "animators", counts.Animators }, { "lights", counts.Lights }, { "physicsBodies", counts.Bodies } });
		return counts.IsComplete() ? std::string() : "benchmark component/body workload changed during the run";
	}

	std::string CheckWorldStarted(Scene& scene)
	{
		const auto counts = SueviteBenchmark::World::CountWorkload(scene);
		return counts.HasEveryComponent() ? std::string() : "world workload failed to initialize: " + counts.Describe();
	}

	std::string CheckWorldMeasured(Scene& scene, nlohmann::json& report)
	{
		const auto counts = SueviteBenchmark::World::CountWorkload(scene);
		report.update({ { "entities", counts.Entities }, { "meshes", counts.Meshes }, { "animators", counts.Animators }, { "lights", counts.Lights }, { "physicsBodies", counts.Bodies }, { "awakeBodies", counts.AwakeBodies } });
		if (!counts.HasEveryComponent())
			return "world workload changed during the run: " + counts.Describe();
		return counts.HasSettled() ? std::string() : "world bodies did not settle: " + counts.Describe();
	}

	std::string DestroyDebris(Scene& scene, nlohmann::json& report)
	{
		using namespace SueviteBenchmark;
		Timer spawning;
		const std::vector<Entity> debris = World::SpawnDebris(scene);
		// The bodies are built by the next step.
		scene.OnUpdate(World::FixedStep);
		report["debrisSpawnMs"] = spawning.ElapsedMillis();
		if (scene.GetPhysicsWorld()->GetBodyCount() != World::Bodies + World::Debris)
			return fmt::format("debris bodies: expected {}, got {}", World::Bodies + World::Debris, scene.GetPhysicsWorld()->GetBodyCount());
		Timer destroying;
		for (const Entity entity : debris)
			scene.DestroyEntity(entity);
		report["debrisDestroyMs"] = destroying.ElapsedMillis();
		report["debris"] = World::Debris;
		if (!World::CountWorkload(scene).HasEveryComponent())
			return "destroying the debris left something behind or took part of the world: " + World::CountWorkload(scene).Describe();
		return {};
	}

	constexpr Workload Workloads[] = {
		{ "crowd", SueviteBenchmark::Width, SueviteBenchmark::Height, SueviteBenchmark::WarmupFrames, SueviteBenchmark::SampleFrames, SueviteBenchmark::WarmupFrames, SueviteBenchmark::SampleFrames, SueviteBenchmark::FixedStep,
		  nullptr, SueviteBenchmark::BuildScene, CheckCrowdStarted, CheckCrowdMeasured, SueviteBenchmark::ValidateRenderedWorkload, nullptr },
		{ "world", SueviteBenchmark::World::Width, SueviteBenchmark::World::Height, SueviteBenchmark::World::WarmupFrames, SueviteBenchmark::World::SampleFrames, SueviteBenchmark::World::RenderWarmupFrames, SueviteBenchmark::World::RenderSampleFrames, SueviteBenchmark::World::FixedStep,
		  SueviteBenchmark::World::OpenProject, SueviteBenchmark::World::BuildScene, CheckWorldStarted, CheckWorldMeasured, SueviteBenchmark::World::ValidateRenderedWorkload, DestroyDebris },
	};

	bool RunBenchmark(const Workload& workload, bool gpu, const std::string& path, nlohmann::json& report, std::string& error)
	{
		using namespace SueviteBenchmark;
		auto fail = [&](const std::string& reason) {
			error = reason;
			SV_CORE_ERROR("Benchmark: {}", reason);
			return false;
		};
		BenchmarkSession session;
		auto& graphics = session.Graphics;
		auto& renderer = session.Renderer;
		auto& commandList = session.CommandList;
		auto& scene = session.World;
		if (gpu)
		{
			if (!VulkanLoader::Load())
				return fail("Vulkan loader initialization failed");
			graphics = GraphicsDevice::CreateOffscreen(workload.Width, workload.Height, { .ApplicationName = "SueviteBenchmark", .EnableValidation = true, .VSync = false });
			if (!graphics)
				return fail("offscreen graphics device creation failed");
			if (!graphics->IsValidationActive())
				return fail("Vulkan validation is required but inactive");
			if (!graphics->SupportsTimerQueries())
				return fail("GPU timer queries are required but unavailable");
			renderer = CreateScope<SceneRenderer>(graphics->GetDevice(), SceneRendererSpecification{ .GpuTimers = true, .Memory = &graphics->GetMemory() });
			if (!renderer->Initialize())
				return fail("scene renderer initialization failed");
			renderer->SetViewportSize(workload.Width, workload.Height);
			commandList = graphics->GetDevice()->createCommandList();
			if (!commandList)
				return fail("blit command list creation failed");
		}
		if (const std::string problem = workload.OpenProject ? workload.OpenProject() : std::string(); !problem.empty())
			return fail(problem);
		workload.Build(scene);
		scene.OnViewportResize(workload.Width, workload.Height);
		scene.OnRuntimeStart();
		const auto camera = GetPrimaryRenderCamera(scene, workload.Width, workload.Height);
		if (!camera)
			return fail("benchmark primary camera is unavailable");
		if (const std::string problem = workload.CheckStarted(scene); !problem.empty())
			return fail(problem);
		report["samplesMs"] = nlohmann::json::array();
		// Where a frame's time goes. Recording is the renderer's own CPU work: unlike the whole frame it does not depend on
		// how fast the GPU (or a software one) draws.
		report["updateMs"] = nlohmann::json::array();
		if (gpu)
			report["renderMs"] = nlohmann::json::array();
		const uint32_t sampleFrames = gpu ? workload.RenderSampleFrames : workload.SampleFrames;
		for (uint32_t frame = 0; frame < workload.WarmupFrames + sampleFrames; ++frame)
		{
			const bool measured = frame >= workload.WarmupFrames;
			Timer timer;
			scene.OnUpdate(workload.FixedStep);
			if (measured)
				report["updateMs"].push_back(timer.ElapsedMillis());
			if (gpu && frame + workload.RenderWarmupFrames >= workload.WarmupFrames)
			{
				if (!graphics->BeginFrame())
					return fail(fmt::format("offscreen BeginFrame failed at frame {}", frame));
				const Timer rendering;
				renderer->Render(scene, *camera, workload.FixedStep);
				if (measured)
					report["renderMs"].push_back(rendering.ElapsedMillis());
				if (renderer->GetStatistics().Failed)
					return fail(fmt::format("scene rendering failed at frame {}", frame));
				commandList->open();
				renderer->Blit(commandList, graphics->GetCurrentFramebuffer());
				commandList->close();
				graphics->GetDevice()->executeCommandList(commandList);
				graphics->Present();
				// Complete-frame latency, including the GPU, rather than how fast the CPU can queue work.
				graphics->WaitIdle();
			}
			if (measured)
				report["samplesMs"].push_back(timer.ElapsedMillis());
		}
		const std::string problem = workload.CheckMeasured(scene, report);
		report.update({ { "workers", JobSystem::Get().GetWorkerCount() }, { "adapter", graphics ? graphics->GetAdapterName() : "headless" } });
		if (!problem.empty())
			return fail(problem);
		if (gpu)
		{
			report["renderStats"] = GetRenderStats(*renderer);
			if (const auto errors = graphics->GetValidationErrorCount())
				return fail(fmt::format("{} GPU validation errors", errors));
			const auto timing = CollectGpuStatistics(&renderer->GetGpuProfiler());
			if (!timing || !HasValidGpuTiming(*timing))
				return fail(fmt::format("GPU timing unavailable, stale or invalid: {}; disabled reason: {}", FormatGpuStatistics(timing), renderer->GetGpuProfiler().GetDisabledReason()));
			if (const auto missing = workload.CheckRendered(renderer->GetStatistics()); !missing.empty())
				return fail(missing);
			std::string screenshotError;
			if (!SaveScreenshot(*renderer, path + ".png", screenshotError))
				return fail("screenshot failed: " + screenshotError);
		}
		else if (workload.Finish)
		{
			if (const std::string unfinished = workload.Finish(scene, report); !unfinished.empty())
				return fail(unfinished);
		}
		return true;
	}
}

int main(int argc, char** argv)
{
	Log::Init();
	Log::SetConsoleLevel(LogLevel::Warn);
	const std::string_view name = argc == 4 ? argv[3] : "crowd";
	const auto workload = std::ranges::find(Workloads, name, &Workload::Name);
	if (argc < 3 || argc > 4 || (std::string_view(argv[1]) != "cpu" && std::string_view(argv[1]) != "gpu") || workload == std::end(Workloads))
	{
		SV_CORE_ERROR("Usage: SueviteBenchmark cpu|gpu report.json [crowd|world]");
		return 1;
	}
	nlohmann::json report = {
		{ "version", 1 }, { "buildType", SUEVITE_BENCHMARK_BUILD_TYPE }, { "compiler", SUEVITE_BENCHMARK_COMPILER }, { "workload", workload->Name }, { "mode", argv[1] }, { "warmupFrames", workload->WarmupFrames }, { "fixedStep", workload->FixedStep }
	};
	std::string error;
	bool passed = false;
	try
	{
		passed = RunBenchmark(*workload, std::string_view(argv[1]) == "gpu", argv[2], report, error);
	}
	catch (const std::exception& exception)
	{
		error = std::string("unhandled exception: ") + exception.what();
		SV_CORE_ERROR("Benchmark: {}", error);
	}
	if (const auto errors = Log::GetHistory().GetErrorCount(); passed && errors)
	{
		error = fmt::format("{} engine errors were logged; successful report refused", errors);
		SV_CORE_ERROR("Benchmark: {}", error);
		passed = false;
	}
	report["passed"] = passed;
	if (!passed)
		report["failure"] = error;
	std::ofstream output(argv[2]);
	try
	{
		// Adapter names and platform error strings need not be valid UTF-8.
		output << report.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
	}
	catch (const std::exception& exception)
	{
		SV_CORE_ERROR("Benchmark: report serialization failed: {}", exception.what());
		passed = false;
		nlohmann::json failure = { { "passed", false }, { "failure", std::string("report serialization failed: ") + exception.what() } };
		output << failure.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
	}
	output.close();
	if (!output)
	{
		SV_CORE_ERROR("Benchmark: cannot write report to '{}'", argv[2]);
		return 1;
	}
	return passed ? 0 : 1;
}
