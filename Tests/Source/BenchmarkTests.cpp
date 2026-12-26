#include "../Benchmarks/BenchmarkScene.h"
#include "../Benchmarks/WorldScene.h"

#include "Suevite/Animation/AnimationSystem.h"
#include "Suevite/Physics/PhysicsWorld.h"

#include <doctest/doctest.h>

#include <limits>
#include <set>
#include <string>

using namespace Suevite;

TEST_CASE("The diagnostics benchmark keeps its fixed workload throughout warmup and measurement")
{
	Scene scene;
	SueviteBenchmark::BuildScene(scene);
	CHECK(scene.GetEntityCount() == SueviteBenchmark::Entities);
	scene.OnRuntimeStart();
	REQUIRE(scene.GetPhysicsWorld());
	CHECK(scene.GetPhysicsWorld()->GetBodyCount() == SueviteBenchmark::Bodies);
	CHECK(SueviteBenchmark::CountWorkload(scene).IsComplete());
	for (uint32_t frame = 0; frame < SueviteBenchmark::WarmupFrames + SueviteBenchmark::SampleFrames; ++frame)
		scene.OnUpdate(SueviteBenchmark::FixedStep);
	CHECK(scene.GetEntityCount() == SueviteBenchmark::Entities);
	CHECK(scene.GetPhysicsWorld()->GetBodyCount() == SueviteBenchmark::Bodies);
	CHECK(SueviteBenchmark::CountWorkload(scene).IsComplete());
	CHECK(SueviteBenchmark::CountPlayingAnimators(scene) == SueviteBenchmark::Animators);

	// Retaining entities while dropping a component must fail the same guard the timing executable uses.
	auto light = scene.GetEntityByUUID(UUID(SueviteBenchmark::FirstLightId));
	REQUIRE(light.HasComponent<PointLightComponent>());
	light.RemoveComponent<PointLightComponent>();
	CHECK_FALSE(SueviteBenchmark::CountWorkload(scene).IsComplete());
	CHECK(SueviteBenchmark::CountWorkload(scene).Lights == SueviteBenchmark::Lights - 1);
	scene.OnRuntimeStop();
}

TEST_CASE("The benchmark rejects a reduced rendered workload even when mannequins mask missing cubes")
{
	using namespace SueviteBenchmark;
	SceneRendererStatistics full;
	full.DrawCalls = 2;
	full.Instances = Meshes + Animators;
	full.Triangles = static_cast<uint64_t>(Meshes) * CubeTriangles + static_cast<uint64_t>(Animators) * MannequinTriangles;
	full.SkinMatrices = Animators * MannequinJoints;
	full.Lights = Lights + 1;
	CHECK(ValidateRenderedWorkload(full).empty());
	auto missingCubes = full;
	missingCubes.Instances = Animators;
	missingCubes.Triangles = static_cast<uint64_t>(Animators) * MannequinTriangles;
	CHECK_FALSE(ValidateRenderedWorkload(missingCubes).empty());
	for (auto member : { &SceneRendererStatistics::Instances, &SceneRendererStatistics::DrawCalls, &SceneRendererStatistics::SkinMatrices, &SceneRendererStatistics::Lights })
	{
		auto reduced = full;
		--(reduced.*member);
		CHECK_FALSE(ValidateRenderedWorkload(reduced).empty());
		reduced = full;
		++(reduced.*member);
		CHECK_FALSE(ValidateRenderedWorkload(reduced).empty());
	}
	auto reduced = full;
	--reduced.Triangles;
	CHECK_FALSE(ValidateRenderedWorkload(reduced).empty());
	reduced = full;
	++reduced.Triangles;
	CHECK_FALSE(ValidateRenderedWorkload(reduced).empty());
}

TEST_CASE("The benchmark rejects stale, pending, disabled and invalid GPU measurements")
{
	GpuStatistics statistics{ .DisabledReason = std::nullopt };
	statistics.Timings.SampleCount = 30;
	statistics.Timings.FrameMilliseconds = 2.0f;
	CHECK(SueviteBenchmark::HasValidGpuTiming(statistics));
	statistics.ConsecutiveDrops = 1;
	CHECK_FALSE(SueviteBenchmark::HasValidGpuTiming(statistics));
	statistics.ConsecutiveDrops = GpuProfiler::DropWarningThreshold;
	CHECK_FALSE(SueviteBenchmark::HasValidGpuTiming(statistics));
	statistics.ConsecutiveDrops = 0;
	for (float invalid : { 0.0f, -1.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() })
	{
		statistics.Timings.FrameMilliseconds = invalid;
		CHECK_FALSE(SueviteBenchmark::HasValidGpuTiming(statistics));
	}
	statistics.Timings.FrameMilliseconds = 2.0f;
	statistics.Timings.SampleCount = 0;
	CHECK_FALSE(SueviteBenchmark::HasValidGpuTiming(statistics));
	statistics.Timings.SampleCount = 30;
	statistics.DisabledReason = "query creation failed";
	CHECK_FALSE(SueviteBenchmark::HasValidGpuTiming(statistics));
}

TEST_CASE("The world benchmark builds its whole dungeon, and its guard notices a missing part")
{
	namespace World = SueviteBenchmark::World;
	REQUIRE(World::OpenProject().empty());
	{
		Scene scene;
		World::BuildScene(scene);
		scene.OnRuntimeStart();
		CHECK_MESSAGE(World::CountWorkload(scene).HasEveryComponent(), World::CountWorkload(scene).Describe());
		// Nothing has settled yet, so a run that skipped its warmup would be refused.
		CHECK_FALSE(World::CountWorkload(scene).HasSettled());

		std::set<std::string> meshes;
		for (const entt::entity handle : scene.GetAllEntitiesWith<MeshComponent>())
			meshes.insert(Entity(handle, &scene).GetComponent<MeshComponent>().Mesh);
		CHECK(meshes.size() == World::DistinctMeshes);

		// The signs move, and what hangs from them moves with them.
		Entity sign = scene.FindEntityByName("Swinging sign");
		REQUIRE(sign);
		Entity part = scene.FindEntityByName("Sign part");
		REQUIRE(part);
		const glm::vec3 before(scene.GetWorldTransform(part)[3]);
		for (int frame = 0; frame < 5; frame++)
			scene.OnUpdate(World::FixedStep);
		CHECK(glm::distance(before, glm::vec3(scene.GetWorldTransform(part)[3])) > 0.01f);

		scene.FindEntityByName("Torch light").RemoveComponent<PointLightComponent>();
		CHECK_FALSE(World::CountWorkload(scene).HasEveryComponent());
		scene.OnRuntimeStop();
	}
	Project::SetActive(nullptr);
	AssetManager::Clear();
}

TEST_CASE("The world benchmark rejects a frame that drew too little")
{
	namespace World = SueviteBenchmark::World;
	SceneRendererStatistics full;
	full.Instances = World::MinInView - World::MinOccluded;
	full.OccludedSubmeshes = World::MinOccluded;
	full.Triangles = uint64_t{ World::MinInstances } * 100;
	full.SkinMatrices = 1;
	full.Lights = 40;
	full.LightsOccluded = World::PointLights + 1 - 40;
	CHECK(World::ValidateRenderedWorkload(full).empty());
	for (auto member : { &SceneRendererStatistics::Instances, &SceneRendererStatistics::OccludedSubmeshes, &SceneRendererStatistics::SkinMatrices, &SceneRendererStatistics::Lights, &SceneRendererStatistics::LightsOccluded })
	{
		auto reduced = full;
		--(reduced.*member);
		CHECK_FALSE(World::ValidateRenderedWorkload(reduced).empty());
	}
	// Hidden meshes make up for ones not drawn, but something must be drawn, and something hidden.
	auto unseen = full;
	unseen.Instances = World::MinInstances - 1;
	unseen.OccludedSubmeshes = World::MinInView;
	CHECK_FALSE(World::ValidateRenderedWorkload(unseen).empty());
	auto unculled = full;
	unculled.Instances = World::MinInView;
	unculled.OccludedSubmeshes = 0;
	CHECK_FALSE(World::ValidateRenderedWorkload(unculled).empty());
	--full.Triangles;
	CHECK_FALSE(World::ValidateRenderedWorkload(full).empty());
}
