#include <doctest/doctest.h>

#include <Suevite/Asset/AssetManager.h>
#include <Suevite/Asset/MeshSource.h>
#include <Suevite/Renderer/DebugDraw.h>
#include <Suevite/Renderer/RenderMath.h>
#include <Suevite/Scene/SceneCamera.h>

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <limits>

using namespace Suevite;

TEST_SUITE("RenderMath")
{
	TEST_CASE("Render size scales each side, rounds, clamps the scale and never reaches zero")
	{
		CHECK(ComputeRenderSize(1280, 720, 1.0f) == glm::uvec2(1280, 720));
		CHECK(ComputeRenderSize(1280, 720, 0.5f) == glm::uvec2(640, 360));
		CHECK(ComputeRenderSize(1281, 721, 0.5f) == glm::uvec2(641, 361));
		CHECK(ComputeRenderSize(1280, 720, 2.0f) == glm::uvec2(2560, 1440));
		// Out-of-range scales clamp; non-finite ones mean full resolution.
		CHECK(ComputeRenderSize(1000, 1000, 0.01f) == glm::uvec2(250, 250));
		CHECK(ComputeRenderSize(1000, 1000, 10.0f) == glm::uvec2(2000, 2000));
		CHECK(ComputeRenderSize(1000, 1000, std::numeric_limits<float>::quiet_NaN()) == glm::uvec2(1000, 1000));
		CHECK(ComputeRenderSize(1000, 1000, std::numeric_limits<float>::infinity()) == glm::uvec2(1000, 1000));
		CHECK(ComputeRenderSize(1, 1, MinRenderScale) == glm::uvec2(1, 1));
		// Supersampling stops at the largest supported target, keeping the aspect ratio.
		CHECK(ComputeRenderSize(16384, 8192, 2.0f) == glm::uvec2(16384, 8192));
		CHECK(ComputeRenderSize(12000, 6000, 2.0f) == glm::uvec2(16384, 8192));
		CHECK(ComputeRenderSize(8192, 4096, 2.0f) == glm::uvec2(16384, 8192));
	}

	TEST_CASE("Cascade splits are increasing, finite and end at the shadow distance")
	{
		const auto perspective = ComputeCascadeSplits<4>(0.1f, 60.0f, 0.85f, false);
		for (size_t i = 0; i < 4; i++)
		{
			CHECK(std::isfinite(perspective[i]));
			if (i > 0)
				CHECK(perspective[i] > perspective[i - 1]);
		}
		CHECK(perspective[3] == doctest::Approx(60.0f));
		// The logarithmic part concentrates resolution near the camera.
		CHECK(perspective[0] < 60.0f / 4.0f);

		// Orthographic cameras commonly have a negative near plane: the log scheme would produce NaN.
		const auto orthographic = ComputeCascadeSplits<4>(-100.0f, 60.0f, 0.85f, true);
		for (float split : orthographic)
			CHECK(std::isfinite(split));
		CHECK(orthographic[3] == doctest::Approx(60.0f));
		const auto zeroNear = ComputeCascadeSplits<4>(0.0f, 50.0f, 1.0f, false);
		for (float split : zeroNear)
			CHECK(std::isfinite(split));
	}

	TEST_CASE("Frustum culling with a 0..1 depth projection")
	{
		const glm::mat4 view = glm::lookAt(glm::vec3(0.0f, 0.0f, 10.0f), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		const glm::mat4 projection = glm::perspective(glm::radians(60.0f), 1.0f, 0.1f, 100.0f);
		const Frustum frustum(projection * view);
		const auto box = [](glm::vec3 center) { return AABB{ center - glm::vec3(0.5f), center + glm::vec3(0.5f) }; };
		CHECK(frustum.Intersects(box({ 0.0f, 0.0f, 0.0f })));
		CHECK_FALSE(frustum.Intersects(box({ 0.0f, 0.0f, 20.0f })));   // behind the camera
		CHECK_FALSE(frustum.Intersects(box({ 0.0f, 0.0f, -200.0f }))); // beyond the far plane
		CHECK_FALSE(frustum.Intersects(box({ 50.0f, 0.0f, 0.0f })));   // off to the side
		CHECK_FALSE(frustum.Intersects(AABB{}));
		CHECK(IsOrthographic(glm::ortho(-1.0f, 1.0f, -1.0f, 1.0f, -10.0f, 10.0f)));
		CHECK_FALSE(IsOrthographic(projection));

		SceneCamera camera;
		CHECK_FALSE(IsOrthographic(camera.GetProjection()));
		// +Y up clip space: a point above the camera's view axis projects to positive NDC y.
		const glm::vec4 clip = camera.GetProjection() * glm::vec4(0.0f, 1.0f, -5.0f, 1.0f);
		CHECK(clip.y / clip.w > 0.0f);
	}

	TEST_CASE("No box outside a frustum's bounds intersects the frustum")
	{
		std::mt19937 random(34);
		std::uniform_real_distribution<float> position(-30.0f, 30.0f);
		std::uniform_real_distribution<float> size(0.01f, 6.0f);
		int skipped = 0;
		int missed = 0;
		for (int i = 0; i < 20000; i++)
		{
			const glm::vec3 eye(position(random), position(random), position(random));
			const glm::vec3 direction = glm::normalize(glm::vec3(position(random), position(random), position(random)) + 0.001f);
			const glm::vec3 up = std::abs(direction.y) > 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
			const glm::mat4 viewProjection = glm::perspective(glm::radians(90.0f), 1.0f, 0.05f, 10.0f) * glm::lookAt(eye, eye + direction, up);
			const glm::vec3 low(position(random), position(random), position(random));
			const AABB box{ low, low + glm::vec3(size(random), size(random), size(random)) };
			if (GetFrustumBounds(viewProjection).Intersects(box))
				continue;
			skipped++;
			// The plane test alone keeps some boxes beyond a frustum's corners; what counts is that no point inside is lost.
			for (int corner = 0; corner < 8; corner++)
			{
				const glm::vec4 clip = viewProjection * glm::vec4((corner & 1) ? box.Max.x : box.Min.x, (corner & 2) ? box.Max.y : box.Min.y, (corner & 4) ? box.Max.z : box.Min.z, 1.0f);
				missed += clip.w > 0.0f && std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w && clip.z >= 0.0f && clip.z <= clip.w;
			}
		}
		CHECK(skipped > 5000);
		CHECK(missed == 0);
		CHECK_FALSE(AABB().Intersects(AABB{ glm::vec3(-1.0f), glm::vec3(1.0f) }));
	}

	TEST_CASE("Generated tangents follow the glTF handedness convention")
	{
		// Plane: N = +Y, U along +X, V along +Z (image down). glTF bitangent must point to image-up (-Z).
		Ref<MeshSource> plane = Primitives::CreatePlane();
		for (const Vertex& vertex : plane->Vertices)
		{
			const glm::vec3 bitangent = glm::cross(vertex.Normal, glm::vec3(vertex.Tangent)) * vertex.Tangent.w;
			CHECK(vertex.Tangent.x == doctest::Approx(1.0f));
			CHECK(bitangent.z == doctest::Approx(-1.0f));
		}
	}

	TEST_CASE("Debug lines accumulate per frame and are capped")
	{
		DebugDraw::Clear();
		DebugDraw::Line({ 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 1, 1 });
		DebugDraw::Box(AABB{ glm::vec3(-1.0f), glm::vec3(1.0f) }, { 1, 0, 0, 1 });
		DebugDraw::Sphere({ 0, 0, 0 }, 1.0f, { 0, 1, 0, 1 }, 8);
		DebugDraw::Arrow({ 0, 0, 0 }, { 0, 2, 0 }, { 0, 0, 1, 1 });
		CHECK(DebugDraw::GetLineCount() == 1 + 12 + 3 * 8 + 5);
		CHECK(DebugDraw::TakeLines().size() == 2 * (1 + 12 + 3 * 8 + 5));
		CHECK(DebugDraw::GetLineCount() == 0);
	}

	TEST_CASE("Embedded image keys with out-of-range indices are rejected without throwing")
	{
		AssetManager::Clear();
		CHECK_FALSE(AssetManager::GetTexture("Assets/x.glb#image/99999999999999999999"));
		CHECK(AssetManager::GetError("Assets/x.glb#image/99999999999999999999").find("invalid embedded image key") != std::string::npos);
		CHECK_FALSE(AssetManager::GetTexture("Assets/x.glb#image/-1"));
		AssetManager::Clear();
	}
}

TEST_CASE("Spatial upscaling gate follows the current render area on either axis")
{
	CHECK(NeedsSpatialUpscale({ 64, 31 }, { 64, 64 }));
	CHECK(NeedsSpatialUpscale({ 31, 64 }, { 64, 64 }));
	CHECK(NeedsSpatialUpscale({ 1, 1 }, { 64, 64 }));
	CHECK_FALSE(NeedsSpatialUpscale({ 64, 64 }, { 64, 64 }));
	CHECK_FALSE(NeedsSpatialUpscale({ 65, 31 }, { 64, 64 }));
	CHECK_FALSE(NeedsSpatialUpscale({ 31, 65 }, { 64, 64 }));
	CHECK_FALSE(NeedsSpatialUpscale({ 0, 1 }, { 64, 64 }));
}

TEST_CASE("FSR input allocation caps a supersampled ceiling at output size")
{
	CHECK(ComputeFsr1TargetSize({ 7680, 4320 }, { 3840, 2160 }) == glm::uvec2(3840, 2160));
	CHECK(ComputeFsr1TargetSize({ 1920, 1080 }, { 3840, 2160 }) == glm::uvec2(1920, 1080));
	CHECK(ComputeFsr1TargetSize({ 3840, 2160 }, { 3840, 2160 }) == glm::uvec2(3840, 2160));
	CHECK(ComputeFsr1TargetSize({ 1, 128 }, { 1, 64 }) == glm::uvec2(1, 64));
}
