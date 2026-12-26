#pragma once

#include "Suevite/Animation/AnimationSystem.h"
#include "Suevite/Asset/AssetManager.h"
#include "Suevite/Core/Log.h"
#include "Suevite/Physics/PhysicsWorld.h"
#include "Suevite/Project/Project.h"
#include "Suevite/Renderer/RenderUtils.h"
#include "Suevite/Scene/Entity.h"
#include "Suevite/Scene/Scene.h"

#include <array>
#include <cmath>
#include <iterator>
#include <string>
#include <vector>

// The "world" workload: a dungeon of rooms built from Emberfall's models, sized and shaped like a real level rather than
// like a stress test of one path. Most of it stands still, hierarchies are nested, most bodies sleep, and the camera
// stands inside, where walls hide most of what its frustum holds.
namespace SueviteBenchmark::World {

	inline constexpr uint32_t RoomsPerSide = 16;
	inline constexpr uint32_t Rooms = RoomsPerSide * RoomsPerSide;
	inline constexpr float RoomSize = 8.0f;

	// Per room: a root, three groups, then these meshes.
	inline constexpr uint32_t GroupsPerRoom = 3;
	inline constexpr uint32_t FloorsPerRoom = 4;
	inline constexpr uint32_t WallsPerRoom = 4;
	inline constexpr uint32_t PillarsPerRoom = 4;
	inline constexpr uint32_t FurniturePerRoom = 8;
	inline constexpr uint32_t ClutterPerFurniture = 5;
	inline constexpr uint32_t CratesPerRoom = 8;
	inline constexpr uint32_t SceneryPerRoom = FloorsPerRoom + WallsPerRoom + PillarsPerRoom + FurniturePerRoom * (1 + ClutterPerFurniture);

	// Every fourth room has a swinging sign: a root moved by a property animation with chains and lanterns under it.
	inline constexpr uint32_t MoverStride = 4;
	inline constexpr uint32_t Movers = Rooms / MoverStride;
	inline constexpr uint32_t MeshesPerMover = 8;

	inline constexpr uint32_t Animators = Rooms / 2;
	// Past the 256 lights the renderer keeps, sun included.
	inline constexpr uint32_t PointLights = Rooms + Rooms / 4;
	inline constexpr uint32_t DynamicBodies = Rooms * CratesPerRoom;
	inline constexpr uint32_t StaticBodies = Rooms * (FloorsPerRoom + WallsPerRoom + PillarsPerRoom);
	inline constexpr uint32_t Bodies = DynamicBodies + StaticBodies;
	// One crate per room may never sleep, so its contacts are solved every step.
	inline constexpr uint32_t AwakeBodies = Rooms;
	inline constexpr uint32_t Meshes = Rooms * (SceneryPerRoom + CratesPerRoom) + Movers * MeshesPerMover;
	inline constexpr uint32_t Entities = Rooms * (1 + GroupsPerRoom) + Meshes + Movers + Animators + PointLights + 2;
	inline constexpr uint32_t MaterialVariants = 64;

	inline constexpr uint32_t Width = 1920, Height = 1080;
	inline constexpr float FixedStep = 1.0f / 60.0f;
	// Long enough for the crates to settle and fall asleep (Jolt waits half a second).
	inline constexpr uint32_t WarmupFrames = 120;
	inline constexpr uint32_t SampleFrames = 180;
	// Drawing starts late in the warmup and fewer frames are measured: a software GPU needs seconds for each.
	inline constexpr uint32_t RenderWarmupFrames = 10;
	inline constexpr uint32_t RenderSampleFrames = 40;
	// Bodies spawned and destroyed after the measured frames.
	inline constexpr uint32_t Debris = 10000;

	inline const std::string ModelDirectory = "Assets/Models/";

	inline constexpr const char* FloorModels[] = { "floor_tile_large", "floor_dirt_large", "floor_wood_large_dark", "floor_tile_large_rocks", "floor_dirt_large_rocky" };
	inline constexpr const char* WallModels[] = { "wall", "wall_arched", "wall_broken", "wall_cracked", "wall_gated", "wall_shelves", "wall_window_closed", "wall_archedwindow_gated", "wall_pillar", "wall_half" };
	inline constexpr const char* PillarModels[] = { "pillar", "pillar_decorated", "column", "barrier_column" };
	inline constexpr const char* FurnitureModels[] = { "table_long", "table_long_broken", "table_medium_broken", "shelves", "bed_floor", "trunk_large_A", "box_large", "barrel_large", "keg", "crates_stacked", "rubble_large", "stairs_narrow" };
	inline constexpr const char* ClutterModels[] = { "bottle_A_brown", "candle_lit", "candle_triple", "coin_stack_small", "plate_stack", "key", "keyring_hanging", "stool", "chair", "box_small", "barrel_small", "sword_shield", "sword_shield_broken", "torch_lit", "barrel_small_stack", "rubble_half" };
	inline constexpr const char* SignModels[] = { "banner_red", "banner_shield_red", "banner_thin_red", "banner_patternA_red", "torch_mounted", "shelf_small_candles" };
	struct Rig
	{
		const char* Model;
		const char* Clip;
	};
	inline constexpr Rig Rigs[] = { { "Knight", "Idle" }, { "Skeleton_Mage", "Walking_D_Skeletons" }, { "Skeleton_Minion", "Walking_D_Skeletons" }, { "Skeleton_Rogue", "Running_A" }, { "Skeleton_Warrior", "Walking_D_Skeletons" } };

	inline constexpr uint32_t DistinctMeshes = static_cast<uint32_t>(std::size(FloorModels) + std::size(WallModels) + std::size(PillarModels) + std::size(FurnitureModels) + std::size(ClutterModels) + std::size(SignModels)) + 1; // the crates' cube

	struct WorkloadCounts
	{
		size_t Entities = 0;
		uint32_t Meshes = 0;
		uint32_t Animators = 0;
		uint32_t Lights = 0;
		uint32_t Bodies = 0;
		// Dynamic bodies that are awake: the rest must have settled, or the workload measures a pile that never rests.
		uint32_t AwakeBodies = 0;
		uint32_t PlayingAnimators = 0;

		std::string Describe() const
		{
			return fmt::format("{} entities, {} meshes, {} animators ({} playing), {} lights, {} bodies ({} awake)", Entities, Meshes, Animators, PlayingAnimators, Lights, Bodies, AwakeBodies);
		}
		bool HasEveryComponent() const
		{
			return Entities == World::Entities && Meshes == World::Meshes && Animators == World::Animators && PlayingAnimators == World::Animators && Lights == World::PointLights && Bodies == World::Bodies;
		}
		// A restless crate can keep a neighbour it drifted against awake.
		bool HasSettled() const { return AwakeBodies >= World::AwakeBodies && AwakeBodies <= World::AwakeBodies + Rooms / 8; }
	};

	inline WorkloadCounts CountWorkload(Suevite::Scene& scene)
	{
		using namespace Suevite;
		WorkloadCounts counts;
		counts.Entities = scene.GetEntityCount();
		const PhysicsWorld* physics = scene.GetPhysicsWorld();
		counts.Bodies = physics ? physics->GetBodyCount() : 0;
		AnimationSystem* animation = scene.GetAnimationSystem();
		counts.Meshes = static_cast<uint32_t>(scene.GetRegistry().view<MeshComponent>().size());
		counts.Lights = static_cast<uint32_t>(scene.GetRegistry().view<PointLightComponent>().size());
		for (const entt::entity handle : scene.GetAllEntitiesWith<AnimatorComponent>())
		{
			++counts.Animators;
			if (animation && animation->IsPlaying({ handle, &scene }))
				++counts.PlayingAnimators;
		}
		for (const entt::entity handle : scene.GetAllEntitiesWith<RigidBodyComponent>())
			if (const Entity entity(handle, &scene); physics && entity.GetComponent<RigidBodyComponent>().Type == RigidBodyType::Dynamic && !physics->IsBodySleeping(entity))
				++counts.AwakeBodies;
		return counts;
	}

	// Culling happens in floats, so an exact count could differ by an object at the edge between compilers. Too little work
	// must still fail rather than look fast: what the frustum holds is either drawn or was found hidden behind the walls.
	inline constexpr uint32_t MinInView = 15000;
	inline constexpr uint32_t MinInstances = 100;
	inline constexpr uint32_t MinOccluded = 14000;
	inline std::string ValidateRenderedWorkload(const Suevite::SceneRendererStatistics& stats)
	{
		if (stats.Instances < MinInstances || stats.Instances + stats.OccludedSubmeshes < MinInView)
			return fmt::format("mesh instances: expected at least {}, and {} with the hidden ones, got {} and {}", MinInstances, MinInView, stats.Instances, stats.Instances + stats.OccludedSubmeshes);
		if (stats.OccludedSubmeshes < MinOccluded)
			return fmt::format("submeshes hidden by walls: expected at least {}, got {}", MinOccluded, stats.OccludedSubmeshes);
		if (stats.Triangles < uint64_t{ MinInstances } * 100)
			return fmt::format("color triangles: expected at least {}, got {}", uint64_t{ MinInstances } * 100, stats.Triangles);
		if (stats.SkinMatrices == 0)
			return "no animated character was drawn";
		if (stats.Lights == 0 || stats.Lights + stats.LightsOccluded + stats.LightsSkipped + stats.LightsCulled != PointLights + 1)
			return fmt::format("lights: expected {} drawn or left out, got {} and {}", PointLights + 1, stats.Lights, stats.LightsOccluded + stats.LightsSkipped + stats.LightsCulled);
		return {};
	}

	// Opens Emberfall for its assets only: with default settings, so tuning the game does not move the benchmark.
	inline std::string OpenProject()
	{
		std::string error;
		const Suevite::Ref<Suevite::Project> project = Suevite::Project::Load(SUEVITE_SOURCE_DIR "/Samples/Emberfall", error);
		if (!project)
			return "the world workload cannot open Samples/Emberfall: " + error;
		project->GetConfig() = {};
		Suevite::Project::SetActive(project);
		return {};
	}

	inline void BuildScene(Suevite::Scene& scene)
	{
		using namespace Suevite;
		uint64_t id = 1;
		auto create = [&](Entity parent, const char* name, const glm::vec3& translation, float degrees = 0.0f, float scale = 1.0f) {
			Entity entity = scene.CreateEntityWithUUID(UUID(id++), name);
			if (parent)
				scene.SetParent(entity, parent, false);
			entity.GetTransform().Translation = translation;
			entity.GetTransform().SetRotationEuler(glm::radians(glm::vec3(0.0f, degrees, 0.0f)));
			entity.GetTransform().Scale = glm::vec3(scale);
			return entity;
		};
		uint32_t dressed = 0;
		auto dress = [&](Entity entity, const char* model) {
			auto& mesh = entity.AddComponent<MeshComponent>();
			mesh.Mesh = ModelDirectory + "Dungeon/" + model + ".glb";
			// A quarter of the scenery replaces its model's material, as tinted variants in a level do.
			if (++dressed % 4 != 0)
				return;
			const uint32_t variant = dressed / 4 % MaterialVariants;
			const uint32_t shade = variant / 8;
			auto& material = entity.AddComponent<MaterialComponent>();
			material.AlbedoColor = { 0.4f + 0.08f * static_cast<float>(variant % 8), 0.4f + 0.08f * static_cast<float>(shade), 0.6f, 1.0f };
			material.Roughness = 0.3f + 0.01f * static_cast<float>(variant);
			material.AlbedoMap = "Assets/Textures/Dungeon.png";
		};
		auto makeStatic = [&](Entity entity, const glm::vec3& halfExtents, const glm::vec3& offset) {
			entity.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
			auto& box = entity.AddComponent<BoxColliderComponent>();
			box.HalfExtents = halfExtents;
			box.Offset = offset;
		};

		for (uint32_t index = 0; index < Rooms; index++)
		{
			const uint32_t row = index / RoomsPerSide;
			const glm::vec3 center(static_cast<float>(index % RoomsPerSide) * RoomSize, 0.0f, static_cast<float>(row) * RoomSize);
			// Quarter turns, so world transforms are no plain sums of translations.
			Entity room = create({}, "Room", center, static_cast<float>(index % 4) * 90.0f);
			Entity shell = create(room, "Shell", glm::vec3(0.0f));
			Entity furniture = create(room, "Furniture", glm::vec3(0.0f));
			Entity crates = create(room, "Crates", glm::vec3(0.0f));

			for (uint32_t i = 0; i < FloorsPerRoom; i++)
			{
				Entity floor = create(shell, "Floor", { i % 2 == 0 ? -2.0f : 2.0f, 0.0f, i / 2 == 0 ? -2.0f : 2.0f });
				dress(floor, FloorModels[(index + i) % std::size(FloorModels)]);
				makeStatic(floor, { 2.0f, 0.5f, 2.0f }, { 0.0f, -0.5f, 0.0f });
			}
			// Two walls, each of two pieces; the neighbouring rooms' walls close the other sides.
			for (uint32_t i = 0; i < WallsPerRoom; i++)
			{
				const float along = i % 2 == 0 ? -2.0f : 2.0f;
				Entity wall = i < 2 ? create(shell, "Wall", { along, 0.0f, -4.0f }) : create(shell, "Wall", { -4.0f, 0.0f, along }, 90.0f);
				dress(wall, WallModels[(index * 3 + i) % std::size(WallModels)]);
				makeStatic(wall, { 2.0f, 2.0f, 0.5f }, { 0.0f, 2.0f, 0.0f });
			}
			for (uint32_t i = 0; i < PillarsPerRoom; i++)
			{
				Entity pillar = create(shell, "Pillar", { i % 2 == 0 ? -3.0f : 3.0f, 0.0f, i / 2 == 0 ? -3.0f : 3.0f });
				dress(pillar, PillarModels[(index + i) % std::size(PillarModels)]);
				makeStatic(pillar, { 0.4f, 2.0f, 0.4f }, { 0.0f, 2.0f, 0.0f });
			}
			for (uint32_t i = 0; i < FurniturePerRoom; i++)
			{
				const float angle = static_cast<float>(i) * 45.0f;
				const glm::vec3 place(2.4f * std::cos(glm::radians(angle)), 0.0f, 2.4f * std::sin(glm::radians(angle)));
				Entity piece = create(furniture, "Furniture piece", place, angle, 0.6f);
				dress(piece, FurnitureModels[(index * 5 + i) % std::size(FurnitureModels)]);
				for (uint32_t item = 0; item < ClutterPerFurniture; item++)
				{
					Entity clutter = create(piece, "Clutter", { static_cast<float>(item) * 0.4f - 0.8f, 1.0f, 0.0f }, static_cast<float>(item) * 70.0f, 0.5f);
					dress(clutter, ClutterModels[(index + i * 3 + item) % std::size(ClutterModels)]);
				}
			}
			for (uint32_t i = 0; i < CratesPerRoom; i++)
			{
				// A row on the floor with a small gap to fall, so all of them settle and all but the first sleep.
				Entity crate = create(crates, "Crate", { static_cast<float>(i) * 0.5f - 1.75f, 0.22f, 0.5f });
				crate.GetTransform().Scale = glm::vec3(0.4f);
				crate.AddComponent<MeshComponent>().Mesh = "builtin://Cube";
				crate.AddComponent<MaterialComponent>().Roughness = 0.8f;
				auto& body = crate.AddComponent<RigidBodyComponent>();
				body.Type = RigidBodyType::Dynamic;
				body.AllowSleeping = i != 0;
				crate.AddComponent<BoxColliderComponent>();
			}
			if (index % MoverStride == 0)
			{
				Entity sign = create({}, "Swinging sign", center + glm::vec3(0.0f, 3.0f, 0.0f));
				auto& animation = sign.AddComponent<PropertyAnimationComponent>();
				animation.Duration = 2.0f;
				PropertyAnimationTrack track;
				track.Component = "Transform";
				track.Field = "Translation";
				track.Keys = { { .Time = 0.0f, .Value = glm::vec4(center.x - 0.5f, 3.0f, center.z, 0.0f) }, { .Time = 0.5f, .Value = glm::vec4(center.x + 0.5f, 3.0f, center.z, 0.0f) }, { .Time = 1.0f, .Value = glm::vec4(center.x - 0.5f, 3.0f, center.z, 0.0f) } };
				animation.Tracks.push_back(std::move(track));
				Entity link = sign;
				// Two chains of four, each link the child of the one above.
				for (uint32_t i = 0; i < MeshesPerMover; i++)
				{
					link = create(i % 4 == 0 ? sign : link, "Sign part", { i == 4 ? 0.8f : 0.1f, i % 4 == 0 ? 0.0f : -0.2f, 0.0f }, 10.0f, 0.9f);
					dress(link, SignModels[(index + i) % std::size(SignModels)]);
				}
			}
			if (index % 2 == 0)
			{
				const Rig& rig = Rigs[index / 2 % std::size(Rigs)];
				Entity character = create({}, "Character", center + glm::vec3(0.0f, 0.0f, 1.5f), static_cast<float>(index) * 37.0f);
				auto& animator = character.AddComponent<AnimatorComponent>();
				animator.Mesh = ModelDirectory + "Characters/" + rig.Model + ".glb";
				animator.Clip = rig.Clip;
			}
			for (uint32_t i = 0; i < (index % 4 == 1 ? 2u : 1u); i++)
			{
				auto& light = create(room, "Torch light", { i == 0 ? -2.0f : 2.0f, 2.5f, 0.0f }).AddComponent<PointLightComponent>();
				light.Radius = 6.0f;
				light.Intensity = 6.0f;
				light.Color = { 1.0f, 0.7f, 0.4f };
				// Shadowed torches in a tenth of the rooms, as a level's key lights are.
				light.CastShadows = i == 0 && index % 10 == 0;
			}
		}
		Entity sun = create({}, "Sun", glm::vec3(0.0f));
		sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-55.0f, 20.0f, 0.0f)));
		sun.AddComponent<DirectionalLightComponent>();
		// Eye height in a corner room, looking across the whole dungeon.
		Entity camera = create({}, "Camera", { 1.0f, 1.7f, 1.0f }, -135.0f);
		camera.AddComponent<CameraComponent>();
	}

	// Spawns crates lying on a slab, as a cleared wave or a collapsed wall leaves behind, and returns them with the slab for
	// one mass destruction. Every crate touches the slab, so ending contacts is part of the cost.
	inline std::vector<Suevite::Entity> SpawnDebris(Suevite::Scene& scene)
	{
		using namespace Suevite;
		std::vector<Entity> debris;
		debris.reserve(Debris);
		// Away from the dungeon. The crates start slightly inside the slab: they touch it from the first step.
		const glm::vec3 center(0.0f, 100.0f, 500.0f);
		Entity slab = scene.CreateEntity("Debris slab");
		slab.GetTransform().Translation = center;
		slab.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
		slab.AddComponent<BoxColliderComponent>().HalfExtents = { 110.0f, 0.5f, 110.0f };
		debris.push_back(slab);
		for (uint32_t i = 1; i < Debris; i++)
		{
			const uint32_t row = i / 100;
			Entity entity = scene.CreateEntity("Debris");
			entity.GetTransform().Translation = center + glm::vec3(static_cast<float>(i % 100) * 2.0f - 99.0f, 0.99f, static_cast<float>(row) * 2.0f - 99.0f);
			entity.AddComponent<MeshComponent>().Mesh = "builtin://Cube";
			entity.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
			entity.AddComponent<BoxColliderComponent>();
			debris.push_back(entity);
		}
		return debris;
	}

}
