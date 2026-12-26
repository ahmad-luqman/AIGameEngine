#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "FailingDevice.h"
#include "GPUFixture.h"

#include <Suevite/Asset/AssetManager.h>
#include <Suevite/Core/Log.h>
#include <Suevite/Renderer/GraphicsDevice.h>
#include <Suevite/Renderer/SceneRenderer.h>
#include <Suevite/Scene/Components.h>
#include <Suevite/Scene/Entity.h>
#include <Suevite/Scene/Scene.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <vector>

using namespace Suevite;

namespace {

	constexpr glm::uvec2 Size(400, 226);
	constexpr float RoomSize = 6.0f;
	constexpr int Rooms = 5; // Per side.

	// Rooms divided by walls with doorways, with clutter, glass, lights (some shadowed) and a low sun, whose shadows reach
	// from one room into the next. One cube and one sphere cross at exactly
	// equal depth in a pixel, so batches must keep their order whatever is culled.
	void BuildRooms(Scene& scene)
	{
		std::mt19937 random(36);
		// Not std::uniform_real_distribution, whose results differ between standard libraries.
		const auto uniform = [&](float low, float high) { return low + (high - low) * static_cast<float>(random() % 65536) / 65535.0f; };
		const auto add = [&](const char* mesh, const glm::vec3& position, const glm::vec3& scale, const glm::vec4& color) {
			Entity entity = scene.CreateEntity(mesh);
			entity.AddComponent<MeshComponent>().Mesh = mesh;
			entity.GetTransform().Translation = position;
			entity.GetTransform().Scale = scale;
			entity.AddComponent<MaterialComponent>().AlbedoColor = color;
			return entity;
		};
		const float extent = RoomSize * Rooms;
		add("builtin://Cube", { extent / 2, -0.25f, extent / 2 }, { extent + 2, 0.5f, extent + 2 }, { 0.5f, 0.5f, 0.5f, 1.0f });
		for (int line = 0; line <= Rooms; line++)
			for (int room = 0; room < Rooms; room++)
				for (const bool alongX : { true, false })
				{
					// Two pieces with a doorway between them, open in most walls.
					const float door = (line * 7 + room * 3 + alongX) % 4 == 0 ? 0.0f : 1.2f;
					const float piece = (RoomSize - door) / 2 - 0.01f;
					for (const float side : { -1.0f, 1.0f })
					{
						const float along = (static_cast<float>(room) + 0.5f) * RoomSize + side * (door + piece) / 2;
						const float across = static_cast<float>(line) * RoomSize + (alongX ? 0.013f : 0.0f);
						const float height = 3.0f + 0.1f * static_cast<float>((line + room) % 3) + (alongX ? 0.03f : 0.0f) + 0.01f * side;
						add("builtin://Cube", { alongX ? along : across, height / 2 - 0.01f, alongX ? across : along },
							alongX ? glm::vec3(piece, height, 0.2f) : glm::vec3(0.23f, height, piece), { 0.7f, 0.6f, 0.5f, 1.0f });
					}
				}
		for (int i = 0; i < 260; i++)
		{
			Entity item = add(i % 3 == 0 ? "builtin://Sphere" : "builtin://Cube", { uniform(0.3f, extent - 0.3f), uniform(0.2f, 2.6f), uniform(0.3f, extent - 0.3f) },
							  glm::vec3(uniform(0.1f, 0.7f), uniform(0.1f, 0.7f), uniform(0.1f, 0.7f)), { uniform(0.2f, 1.0f), uniform(0.2f, 1.0f), uniform(0.2f, 1.0f), i % 9 == 0 ? 0.4f : 1.0f });
			item.GetTransform().SetRotationEuler({ uniform(0, 3), uniform(0, 3), uniform(0, 3) });
			item.GetComponent<MeshComponent>().CastShadows = i % 7 != 0;
		}
		for (int i = 0; i < Rooms * Rooms; i++)
		{
			const int row = i / Rooms;
			Entity light = scene.CreateEntity("Light");
			light.GetTransform().Translation = { (static_cast<float>(i % Rooms) + 0.5f) * RoomSize, 2.2f, (static_cast<float>(row) + 0.5f) * RoomSize };
			if (i % 3 == 0)
			{
				light.GetTransform().SetRotationEuler({ -glm::radians(80.0f), 0.0f, 0.0f });
				auto& spot = light.AddComponent<SpotLightComponent>();
				spot.Range = 4.0f;
				spot.Intensity = 8.0f;
				spot.CastShadows = true;
			}
			else
			{
				auto& point = light.AddComponent<PointLightComponent>();
				point.Radius = 3.5f;
				point.Intensity = 3.0f;
				// Few enough that every light in view gets its shadow maps with and without culling.
				point.CastShadows = i % 8 == 1;
			}
		}
		Entity sun = scene.CreateEntity("Sun");
		sun.GetTransform().SetRotationEuler({ -glm::radians(35.0f), glm::radians(25.0f), 0.0f });
		sun.AddComponent<DirectionalLightComponent>();
	}

	RenderCamera MakeCamera(const glm::vec3& position, float yaw, float pitch, bool orthographic)
	{
		RenderCamera camera;
		const glm::vec3 forward(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch));
		camera.View = glm::lookAt(position, position + forward, glm::vec3(0.0f, 1.0f, 0.0f));
		camera.Near = orthographic ? 0.0f : 0.1f;
		camera.Far = 100.0f;
		const float aspect = static_cast<float>(Size.x) / static_cast<float>(Size.y);
		camera.Projection = orthographic ? glm::ortho(-3.0f * aspect, 3.0f * aspect, -3.0f, 3.0f, camera.Near, camera.Far) : glm::perspective(glm::radians(65.0f), aspect, camera.Near, camera.Far);
		camera.Position = position;
		return camera;
	}

	std::vector<uint8_t> Capture(SceneRenderer& renderer, Scene& scene, const RenderCamera& camera)
	{
		renderer.Render(scene, camera, 1.0f / 60.0f);
		REQUIRE_FALSE(renderer.GetStatistics().Failed);
		std::vector<uint8_t> pixels;
		uint32_t width = 0, height = 0;
		REQUIRE(renderer.ReadOutputPixels(pixels, width, height));
		REQUIRE(pixels.size() == size_t{ Size.x } * Size.y * 4);
		return pixels;
	}

	size_t CountDifferences(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b)
	{
		size_t differences = 0;
		for (size_t i = 0; i < a.size(); i += 4)
			differences += !std::equal(a.begin() + static_cast<std::ptrdiff_t>(i), a.begin() + static_cast<std::ptrdiff_t>(i) + 4, b.begin() + static_cast<std::ptrdiff_t>(i));
		return differences;
	}

}

TEST_CASE("Occlusion culling draws less and changes no pixel")
{
	auto graphics = CreateTestGraphics();
	{
		Scene scene;
		BuildRooms(scene);
		Entity post = scene.CreateEntity("Post");
		SceneRenderer culled(graphics->GetDevice()), reference(graphics->GetDevice());
		for (SceneRenderer* renderer : { &culled, &reference })
		{
			REQUIRE(renderer->Initialize());
			renderer->SetViewportSize(Size.x, Size.y);
		}
		reference.SetOcclusionCulling(false);

		struct Mode
		{
			const char* Name;
			bool Orthographic;
			bool TAA;
			float RenderScale;
		};
		SceneRendererStatistics with, without;
		uint32_t lightsHidden = 0, shadowsHidden = 0;
		for (const Mode& mode : { Mode{ "perspective", false, false, 1.0f }, Mode{ "orthographic", true, false, 1.0f }, Mode{ "TAA", false, true, 1.0f }, Mode{ "scaled", false, false, 0.6f } })
		{
			if (mode.TAA)
				post.AddComponent<PostProcessComponent>().TAAEnabled = true;
			else if (post.HasComponent<PostProcessComponent>())
				post.RemoveComponent<PostProcessComponent>();
			culled.SetRenderScale(mode.RenderScale);
			reference.SetRenderScale(mode.RenderScale);
			for (int frame = 0; frame < 24; frame++)
			{
				INFO("mode: ", mode.Name);
				CAPTURE(frame);
				// A walk through the rooms: small steps for TAA's history, larger ones otherwise.
				const float step = static_cast<float>(frame) * (mode.TAA ? 0.02f : 1.0f);
				const glm::vec3 position(3.4f + std::fmod(step * 1.13f, 23.0f), mode.Orthographic ? 6.0f : 1.6f, 2.6f + std::fmod(step * 2.71f, 23.0f));
				const RenderCamera camera = MakeCamera(position, 2.4f + step * 0.83f, mode.Orthographic ? -0.3f : -0.05f, mode.Orthographic);
				const auto image = Capture(culled, scene, camera);
				const auto expected = Capture(reference, scene, camera);
				CHECK(CountDifferences(image, expected) == 0);
				CHECK(reference.GetStatistics().Occluders == 0);
				REQUIRE(reference.GetStatistics().LocalShadowsSkipped == 0);
				with.Instances += culled.GetStatistics().Instances;
				with.ShadowDrawCalls += culled.GetStatistics().ShadowDrawCalls;
				without.Instances += reference.GetStatistics().Instances;
				without.ShadowDrawCalls += reference.GetStatistics().ShadowDrawCalls;
				lightsHidden += culled.GetStatistics().LightsOccluded;
				shadowsHidden += culled.GetStatistics().ShadowCastersOccluded;
			}
		}
		// A comparison of two pictures means something only when culling did its work.
		CHECK(with.Instances * 2 < without.Instances);
		CHECK(with.ShadowDrawCalls < without.ShadowDrawCalls);
		CHECK(lightsHidden > 0);
		CHECK(shadowsHidden > 0);
	}
	graphics->WaitIdle();
	AssetManager::Clear();
	CHECK(graphics->GetValidationErrorCount() == 0);
}

TEST_CASE("The project setting turns occlusion culling off, and masked meshes and ones that cannot be uploaded hide nothing")
{
	auto graphics = CreateTestGraphics();
	{
		Scene scene;
		const auto add = [&](const char* mesh, const glm::vec3& position, float size) {
			Entity entity = scene.CreateEntity(mesh);
			entity.AddComponent<MeshComponent>().Mesh = mesh;
			entity.GetTransform().Translation = position;
			entity.GetTransform().Scale = glm::vec3(size);
			return entity;
		};
		Entity wallEntity = add("builtin://Cube", { 0.0f, 0.0f, -6.0f }, 4.0f);
		add("builtin://Sphere", { 0.0f, 0.0f, -12.0f }, 1.0f);
		const RenderCamera camera = MakeCamera(glm::vec3(0.0f), 0.0f, 0.0f, false);

		const auto device = nvrhi::RefCountPtr<Tests::FailingDevice>::Create(new Tests::FailingDevice(graphics->GetDevice()));
		SceneRenderer renderer(device);
		REQUIRE(renderer.Initialize());
		renderer.SetViewportSize(Size.x, Size.y);
		const auto wall = Capture(renderer, scene, camera);
		CHECK(renderer.GetStatistics().OccludedSubmeshes == 1);
		CHECK(renderer.GetStatistics().Instances == 1);

		// Preferences belong to a running scene.
		scene.OnRuntimeStart();
		std::string error;
		REQUIRE(scene.SetGraphicsSettings({ { "OcclusionCulling", false } }, error));
		CHECK(CountDifferences(Capture(renderer, scene, camera), wall) == 0);
		CHECK(renderer.GetStatistics().OccludedSubmeshes == 0);
		CHECK(renderer.GetStatistics().Instances == 2);
		REQUIRE(scene.SetGraphicsSettings({ { "OcclusionCulling", true } }, error));

		// A masked material may have holes anywhere: here it is nothing but one.
		const auto masked = CreateRef<MaterialData>();
		masked->Alpha = AlphaMode::Mask;
		masked->AlbedoColor.a = 0.1f;
		wallEntity.AddComponent<MaterialComponent>().Material = "Masked";
		renderer.SetMaterialResolver([&](const std::string& key) -> Ref<const MaterialData> { return key == "Masked" ? masked : nullptr; });
		CHECK(CountDifferences(Capture(renderer, scene, camera), wall) > 0);
		CHECK(renderer.GetStatistics().Occluders == 0);
		CHECK(renderer.GetStatistics().Instances == 2);
		// Nor does glass hide anything.
		wallEntity.GetComponent<MaterialComponent>() = {};
		wallEntity.GetComponent<MaterialComponent>().AlbedoColor.a = 0.3f;
		Capture(renderer, scene, camera);
		CHECK(renderer.GetStatistics().Occluders == 0);
		CHECK(renderer.GetStatistics().Instances == 2);
		wallEntity.RemoveComponent<MaterialComponent>();

		device->FailBuffer("builtin://Cube (vertices)");
		SceneRenderer failing(device);
		REQUIRE(failing.Initialize());
		failing.SetViewportSize(Size.x, Size.y);
		const auto sphere = Capture(failing, scene, camera);
		CHECK(device->GetFailureCount() == 1);
		CHECK(failing.GetStatistics().Occluders == 0);
		CHECK(failing.GetStatistics().Instances == 1);
		CHECK(CountDifferences(sphere, wall) > 0);
		failing.SetOcclusionCulling(false);
		CHECK(CountDifferences(Capture(failing, scene, camera), sphere) == 0);
		scene.OnRuntimeStop();
	}
	graphics->WaitIdle();
	AssetManager::Clear();
	CHECK(graphics->GetValidationErrorCount() == 0);
}

TEST_CASE("Gaps the GPU's vertex snapping opens between occluders show what is behind")
{
	auto graphics = CreateTestGraphics();
	{
		Scene scene;
		const auto add = [&](const glm::vec3& position, const glm::vec3& scale) {
			Entity entity = scene.CreateEntity("Cube");
			entity.AddComponent<MeshComponent>().Mesh = "builtin://Cube";
			entity.GetTransform().Translation = position;
			entity.GetTransform().Scale = scale;
			return entity;
		};
		// One unit is one pixel, the origin the top-left one.
		const glm::vec2 size(Size);
		RenderCamera camera;
		camera.View = glm::mat4(1.0f);
		camera.Near = 0.0f;
		camera.Far = 100.0f;
		camera.Projection = glm::ortho(0.0f, size.x, -size.y, 0.0f, camera.Near, camera.Far);
		Entity first = add({}, {}), second = add({}, {});
		Entity light = add({ size.x / 2, -size.y / 2, -50.0f }, { size.x / 2, size.y / 2, 1.0f });
		light.AddComponent<MaterialComponent>().EmissiveColor = { 1.0f, 1.0f, 1.0f };
		SceneRenderer culled(graphics->GetDevice()), reference(graphics->GetDevice());
		for (SceneRenderer* renderer : { &culled, &reference })
		{
			REQUIRE(renderer->Initialize());
			renderer->SetViewportSize(Size.x, Size.y);
		}
		reference.SetOcclusionCulling(false);

		uint32_t hidden = 0;
		for (const bool vertical : { true, false })
			for (int step = -10; step <= 10; step++)
			{
				CAPTURE(vertical);
				CAPTURE(step);
				// The first wall ends around the center of pixel 100, the second begins at the next pixel.
				const float end = 100.5f + static_cast<float>(step) / 1024.0f, start = 101.0f;
				const float extent = vertical ? size.x : size.y;
				const auto place = [&](Entity wall, float from, float to) {
					const float middle = (from + to) / 2;
					wall.GetTransform().Translation = vertical ? glm::vec3(middle, -size.y / 2, -10.0f) : glm::vec3(size.x / 2, -middle, -10.0f);
					wall.GetTransform().Scale = vertical ? glm::vec3(to - from, size.y, 1.0f) : glm::vec3(size.x, to - from, 1.0f);
				};
				place(first, 0.0f, end);
				place(second, start, extent);
				const auto image = Capture(culled, scene, camera);
				CHECK(CountDifferences(image, Capture(reference, scene, camera)) == 0);
				hidden += culled.GetStatistics().OccludedSubmeshes;
			}
		CHECK(hidden > 0);
	}
	graphics->WaitIdle();
	AssetManager::Clear();
	CHECK(graphics->GetValidationErrorCount() == 0);
}
