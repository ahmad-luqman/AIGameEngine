#include <doctest/doctest.h>

#include <Suevite/Asset/AssetManager.h>
#include <Suevite/Core/FileSystem.h>
#include <Suevite/Renderer/LightSelection.h>
#include <Suevite/Renderer/OcclusionBuffer.h>
#include <Suevite/Renderer/RenderMath.h>
#include <Suevite/Renderer/SceneMeshes.h>
#include <Suevite/Scene/Components.h>
#include <Suevite/Scene/Entity.h>
#include <Suevite/Scene/Scene.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <optional>
#include <random>
#include <vector>

using namespace Suevite;

namespace {

	// The camera stands at the origin and looks along -Z.
	const glm::uvec2 Size(320, 180);
	const glm::mat4 Perspective = glm::perspective(glm::radians(60.0f), 320.0f / 180.0f, 0.1f, 100.0f);
	const glm::mat4 Orthographic = glm::ortho(-8.0f, 8.0f, -4.5f, 4.5f, 0.0f, 100.0f);

	struct Geometry
	{
		std::vector<Vertex> Vertices;
		std::vector<uint32_t> Indices;
		Occluder Draw(const glm::mat4& model = glm::mat4(1.0f), bool doubleSided = false) const { return { Vertices, Indices, model, doubleSided }; }
	};

	// An upright rectangle facing the camera.
	Geometry Quad(float left, float right, float bottom, float top, float z)
	{
		Geometry quad;
		for (const glm::vec3& position : { glm::vec3(left, bottom, z), glm::vec3(right, bottom, z), glm::vec3(right, top, z), glm::vec3(left, top, z) })
			quad.Vertices.push_back({ position });
		quad.Indices = { 0, 1, 2, 0, 2, 3 };
		return quad;
	}

	// The unit cube, its faces wound outward.
	Geometry Cube()
	{
		Geometry cube;
		for (int i = 0; i < 8; i++)
			cube.Vertices.push_back({ glm::vec3((i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f) });
		cube.Indices = { 0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5 };
		return cube;
	}

	AABB Box(const glm::vec3& center, float halfSize = 0.5f)
	{
		return { center - halfSize, center + halfSize };
	}

	OcclusionBuffer Draw(const std::vector<Occluder>& occluders, const glm::mat4& viewProjection = Perspective, glm::uvec2 size = Size)
	{
		OcclusionBuffer buffer;
		buffer.Begin(viewProjection, size);
		buffer.Rasterize(occluders);
		return buffer;
	}

	SubmeshVisibility VisibilityOf(const SceneMeshes& meshes, Entity entity)
	{
		for (const SceneMesh& mesh : meshes.GetMeshes())
			if (mesh.Owner == entity)
				return meshes.GetSubmeshes()[mesh.FirstSubmesh];
		FAIL("the entity's mesh was not gathered");
		return {};
	}

}

TEST_SUITE("Occlusion")
{
	TEST_CASE("A wall hides what is behind it and nothing else")
	{
		const Geometry wall = Quad(-3.0f, 3.0f, -3.0f, 3.0f, -5.0f);
		for (const glm::mat4& projection : { Perspective, Orthographic })
		{
			const OcclusionBuffer buffer = Draw({ wall.Draw() }, projection);
			CHECK(buffer.IsHidden(Box({ 0.0f, 0.0f, -10.0f })));
			CHECK(buffer.IsHidden(Box({ 1.0f, -1.0f, -6.0f })));
			CHECK_FALSE(buffer.IsHidden(Box({ 0.0f, 0.0f, -3.0f })));
			// Through the wall, and flush with its surface.
			CHECK_FALSE(buffer.IsHidden(Box({ 0.0f, 0.0f, -5.0f })));
			CHECK_FALSE(buffer.IsHidden(Box({ 0.0f, 0.0f, -5.5f })));
			// Past its edge, wholly or in part.
			CHECK_FALSE(buffer.IsHidden(Box({ 6.0f, 0.0f, -10.0f })));
			CHECK_FALSE(buffer.IsHidden(Box({ projection == Perspective ? 6.0f : 3.0f, 0.0f, -10.0f })));
			// Nothing off the screen can be seen; what surrounds the camera always can.
			CHECK(buffer.IsHidden(Box({ 90.0f, 0.0f, -20.0f })));
			CHECK_FALSE(buffer.IsHidden(Box({ 0.0f, 0.0f, 0.0f }, 50.0f)));
		}
	}

	TEST_CASE("An empty buffer and unusable bounds hide nothing in view")
	{
		OcclusionBuffer unused;
		CHECK_FALSE(unused.IsHidden(Box({ 0.0f, 0.0f, -5.0f })));
		const OcclusionBuffer empty = Draw({});
		CHECK_FALSE(empty.IsHidden(Box({ 0.0f, 0.0f, -5.0f })));

		const OcclusionBuffer buffer = Draw({ Quad(-50.0f, 50.0f, -50.0f, 50.0f, -1.0f).Draw() });
		REQUIRE(buffer.IsHidden(Box({ 0.0f, 0.0f, -5.0f })));
		CHECK_FALSE(buffer.IsHidden(AABB{}));
		constexpr float NaN = std::numeric_limits<float>::quiet_NaN();
		constexpr float Infinity = std::numeric_limits<float>::infinity();
		CHECK_FALSE(buffer.IsHidden(AABB{ glm::vec3(NaN), glm::vec3(NaN) }));
		CHECK_FALSE(buffer.IsHidden(AABB{ glm::vec3(-1.0f, -1.0f, -Infinity), glm::vec3(1.0f, 1.0f, -5.0f) }));
		CHECK(buffer.GetScreenShare(buffer.Project(AABB{})) == 1.0f);
		CHECK(buffer.GetScreenShare(buffer.Project(Box({ 90.0f, 0.0f, -20.0f }))) == 0.0f);

		// An occluder with positions that are no numbers draws nothing.
		Geometry broken = Quad(-50.0f, 50.0f, -50.0f, 50.0f, -1.0f);
		for (Vertex& vertex : broken.Vertices)
			vertex.Position.x = NaN;
		CHECK_FALSE(Draw({ broken.Draw() }).IsHidden(Box({ 0.0f, 0.0f, -5.0f })));
	}

	TEST_CASE("Only faces the GPU draws hide anything")
	{
		const Geometry wall = Quad(-50.0f, 50.0f, -50.0f, 50.0f, 0.0f);
		const AABB behind = Box({ 0.0f, 0.0f, -10.0f });
		const glm::mat4 front = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -5.0f));
		const glm::mat4 back = front * glm::rotate(glm::mat4(1.0f), glm::pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
		const glm::mat4 mirrored = front * glm::scale(glm::mat4(1.0f), glm::vec3(-1.0f, 1.0f, 1.0f));
		CHECK(Draw({ wall.Draw(front) }).IsHidden(behind));
		CHECK_FALSE(Draw({ wall.Draw(back) }).IsHidden(behind));
		CHECK_FALSE(Draw({ wall.Draw(mirrored) }).IsHidden(behind));
		CHECK(Draw({ wall.Draw(back, true) }).IsHidden(behind));
		CHECK(Draw({ wall.Draw(mirrored, true) }).IsHidden(behind));
	}

	TEST_CASE("Walls that touch hide like one, and a gap one pixel wide shows what is behind")
	{
		// Orthographic with a pixel per unit, so that positions are pixels.
		const glm::mat4 pixels = glm::ortho(0.0f, 320.0f, 0.0f, 180.0f, 0.0f, 100.0f);
		const AABB behind{ { 20.0f, 20.0f, -50.0f }, { 300.0f, 160.0f, -40.0f } };
		// The seam runs through a tile, past pixel centers.
		for (const float seam : { 100.0f, 101.3f, 102.45f, 104.0f })
		{
			CAPTURE(seam);
			const Geometry left = Quad(0.0f, seam, 0.0f, 180.0f, -10.0f);
			CHECK(Draw({ left.Draw(), Quad(seam, 320.0f, 0.0f, 180.0f, -10.0f).Draw() }, pixels).IsHidden(behind));
			CHECK_FALSE(Draw({ left.Draw(), Quad(seam + 1.0f, 320.0f, 0.0f, 180.0f, -10.0f).Draw() }, pixels).IsHidden(behind));
		}
		// The GPU rounds vertices to 1/256 of a pixel, so a wall ending this close past a center may not cover it.
		for (const float end : { 102.501f, 102.504f })
		{
			CAPTURE(end);
			CHECK_FALSE(Draw({ Quad(0.0f, end, 0.0f, 180.0f, -10.0f).Draw(), Quad(103.0f, 320.0f, 0.0f, 180.0f, -10.0f).Draw() }, pixels).IsHidden(behind));
			CHECK_FALSE(Draw({ Quad(0.0f, 320.0f, 0.0f, end, -10.0f).Draw(), Quad(0.0f, 320.0f, 103.0f, 180.0f, -10.0f).Draw() }, pixels).IsHidden(behind));
			// Inside one mesh the same edge has no gap, also where its vertices repeat.
			Geometry joined = Quad(0.0f, end, 0.0f, 180.0f, -10.0f);
			const Geometry right = Quad(end, 320.0f, 0.0f, 180.0f, -10.0f);
			joined.Vertices.insert(joined.Vertices.end(), right.Vertices.begin(), right.Vertices.end());
			for (const uint32_t index : right.Indices)
				joined.Indices.push_back(index + 4);
			CHECK(Draw({ joined.Draw() }, pixels).IsHidden(behind));
		}
		// The same for a horizontal one.
		const Geometry low = Quad(0.0f, 320.0f, 0.0f, 90.0f, -10.0f);
		CHECK(Draw({ low.Draw(), Quad(0.0f, 320.0f, 90.0f, 180.0f, -20.0f).Draw() }, pixels).IsHidden(behind));
		CHECK_FALSE(Draw({ low.Draw(), Quad(0.0f, 320.0f, 91.0f, 180.0f, -20.0f).Draw() }, pixels).IsHidden(behind));
	}

	TEST_CASE("A corner on the outline covers no pixel for certain, whichever triangle it lies in")
	{
		const glm::mat4 pixels = glm::ortho(0.0f, 320.0f, -180.0f, 0.0f, 0.0f, 100.0f);
		// Three triangles hang from a corner in the middle of a level top edge, just above and beside the center of pixel (100, 90).
		// The outer two have an edge on the outline; the pixel lies in the middle one, which has none.
		Geometry fan;
		for (const glm::vec2& position : { glm::vec2(100.503f, 90.497f), glm::vec2(20.0f, 90.497f), glm::vec2(30.0f, 170.0f), glm::vec2(170.0f, 170.0f), glm::vec2(180.0f, 90.497f) })
			fan.Vertices.push_back({ glm::vec3(position.x, -position.y, -10.0f) });
		fan.Indices = { 0, 1, 2, 0, 2, 3, 0, 3, 4 };
		const OcclusionBuffer buffer = Draw({ fan.Draw() }, pixels);
		const auto pixel = [](float x, float y) { return AABB{ { x + 0.2f, -y - 0.8f, -50.0f }, { x + 0.8f, -y - 0.2f, -40.0f } }; };
		CHECK_FALSE(buffer.IsHidden(pixel(100.0f, 90.0f)));
		CHECK(buffer.IsHidden(pixel(100.0f, 91.0f)));
		CHECK(buffer.IsHidden(pixel(100.0f, 120.0f)));
		CHECK_FALSE(buffer.IsHidden(pixel(100.0f, 89.0f)));
	}

	TEST_CASE("Across a slanted wall each tile keeps its farthest depth")
	{
		const glm::mat4 pixels = glm::ortho(0.0f, 320.0f, 0.0f, 180.0f, 0.0f, 100.0f);
		// The wall is a quarter of a unit deeper with every pixel in this direction, 50 deep in the middle.
		for (const glm::vec2 slope : { glm::vec2(0.25f, 0.0f), glm::vec2(-0.25f, 0.0f), glm::vec2(0.0f, 0.25f), glm::vec2(0.0f, -0.25f) })
		{
			CAPTURE(slope.x);
			CAPTURE(slope.y);
			const auto wallZ = [&](const glm::vec2& pixel) { return -50.0f - glm::dot(slope, pixel - glm::vec2(160.0f, 90.0f)); };
			Geometry wall = Quad(0.0f, 320.0f, 0.0f, 180.0f, 0.0f);
			for (Vertex& vertex : wall.Vertices)
				vertex.Position.z = wallZ(glm::vec2(vertex.Position));
			const OcclusionBuffer buffer = Draw({ wall.Draw() }, pixels);
			uint32_t lost = 0;
			for (uint32_t offset = 0; offset < 16; offset++)
			{
				const glm::vec2 low(150.0f + static_cast<float>(offset), 80.0f + static_cast<float>(offset));
				const float nearest = std::max(wallZ(low), wallZ(low + 1.0f));
				lost += buffer.IsHidden(AABB{ { low, nearest + 0.01f }, { low + 1.0f, nearest + 0.02f } });
				CHECK(buffer.IsHidden(AABB{ { low, nearest - 4.0f }, { low + 1.0f, nearest - 3.0f } }));
			}
			CHECK(lost == 0);
		}
	}

	TEST_CASE("Floors and walls that pass the camera are clipped, not lost")
	{
		// A floor from behind the camera to far ahead.
		Geometry floor;
		for (const glm::vec3& position : { glm::vec3(-50.0f, -1.0f, 50.0f), glm::vec3(50.0f, -1.0f, 50.0f), glm::vec3(50.0f, -1.0f, -90.0f), glm::vec3(-50.0f, -1.0f, -90.0f) })
			floor.Vertices.push_back({ position });
		floor.Indices = { 0, 1, 2, 0, 2, 3 };
		const OcclusionBuffer buffer = Draw({ floor.Draw() });
		CHECK(buffer.IsHidden(AABB{ { -1.0f, -5.0f, -12.0f }, { 1.0f, -3.5f, -10.0f } }));
		CHECK_FALSE(buffer.IsHidden(AABB{ { -1.0f, -0.5f, -12.0f }, { 1.0f, 0.5f, -10.0f } }));
	}

	TEST_CASE("Screens that are no multiple of a tile hide up to their last pixel")
	{
		for (const glm::uvec2 size : { glm::uvec2(1, 1), glm::uvec2(7, 3), glm::uvec2(8, 8), glm::uvec2(33, 17), glm::uvec2(1366, 768) })
		{
			CAPTURE(size.x);
			const glm::mat4 pixels = glm::ortho(0.0f, static_cast<float>(size.x), 0.0f, static_cast<float>(size.y), 0.0f, 100.0f);
			const AABB everything{ { 0.0f, 0.0f, -50.0f }, { glm::vec2(size), -40.0f } };
			const auto wall = [&](float right) { return Quad(0.0f, right, 0.0f, static_cast<float>(size.y), -10.0f); };
			CHECK(Draw({ wall(static_cast<float>(size.x)).Draw() }, pixels, size).IsHidden(everything));
			CHECK_FALSE(Draw({ wall(static_cast<float>(size.x) - 1.0f).Draw() }, pixels, size).IsHidden(everything));
		}
	}

	// The reference knows nothing of tiles or triangles: it casts a ray through every pixel's center and intersects the
	// boxes themselves.
	TEST_CASE("Nothing a pixel shows is ever hidden, and most of what none shows is")
	{
		std::mt19937 random(36);
		const auto uniform = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(random); };
		struct OrientedBox
		{
			glm::mat4 Model;
			glm::dmat4 Inverse;
		};
		// Where a ray enters the unit cube of `inverse`, as a fraction of the way from start to end; infinity when it misses.
		// A ray starting inside sees the far side's back faces, which are not drawn: a miss.
		const auto enter = [](const glm::dmat4& inverse, const glm::dvec3& start, const glm::dvec3& end) {
			const glm::dvec3 origin(inverse * glm::dvec4(start, 1.0));
			const glm::dvec3 direction = glm::dvec3(inverse * glm::dvec4(end, 1.0)) - origin;
			const glm::dvec3 a = (-0.5 - origin) / direction;
			const glm::dvec3 b = (0.5 - origin) / direction;
			const glm::dvec3 low = glm::min(a, b), high = glm::max(a, b);
			const double entry = std::max({ low.x, low.y, low.z });
			const double exit = std::min({ high.x, high.y, high.z });
			return entry <= exit && entry >= 0.0 && entry <= 1.0 ? entry : std::numeric_limits<double>::infinity();
		};
		const Geometry cube = Cube();
		constexpr glm::uvec2 Pixels(83, 45);
		uint32_t wrong = 0, hidden = 0, found = 0, seen = 0;
		for (int round = 0; round < 60; round++)
		{
			const glm::mat4 projection = round % 4 == 3 ? glm::ortho(-9.0f, 9.0f, -5.0f, 5.0f, 0.0f, 60.0f) : glm::perspective(glm::radians(70.0f), 83.0f / 45.0f, 0.1f, 60.0f);
			const glm::mat4 view = glm::lookAt(glm::vec3(uniform(-3, 3), uniform(-3, 3), 5.0f), glm::vec3(uniform(-3, 3), uniform(-3, 3), -10.0f), glm::vec3(0.0f, 1.0f, 0.0f));
			const glm::mat4 viewProjection = projection * view;
			std::vector<OrientedBox> occluders;
			std::vector<Occluder> draws;
			for (int i = 0; i < 12; i++)
			{
				const glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(uniform(-9, 9), uniform(-6, 6), uniform(-14, 5))) *
										glm::rotate(glm::mat4(1.0f), uniform(-3, 3), glm::normalize(glm::vec3(uniform(-1, 1), uniform(-1, 1), uniform(-1, 1)) + 0.01f)) *
										glm::scale(glm::mat4(1.0f), glm::vec3(uniform(0.5f, 9.0f), uniform(0.5f, 9.0f), uniform(0.2f, 2.0f)));
				occluders.push_back({ model, glm::inverse(glm::dmat4(model)) });
				draws.push_back(cube.Draw(model));
			}
			const OcclusionBuffer buffer = Draw(draws, viewProjection, Pixels);

			const glm::dmat4 unproject = glm::inverse(glm::dmat4(viewProjection));
			struct Ray
			{
				glm::dvec3 Start, End;
				double Nearest;
			};
			std::vector<Ray> rays;
			for (uint32_t y = 0; y < Pixels.y; y++)
				for (uint32_t x = 0; x < Pixels.x; x++)
				{
					const glm::dvec2 ndc((x + 0.5) / Pixels.x * 2.0 - 1.0, 1.0 - (y + 0.5) / Pixels.y * 2.0);
					const glm::dvec4 start = unproject * glm::dvec4(ndc, 0.0, 1.0), end = unproject * glm::dvec4(ndc, 1.0, 1.0);
					Ray ray{ glm::dvec3(start) / start.w, glm::dvec3(end) / end.w, std::numeric_limits<double>::infinity() };
					for (const OrientedBox& occluder : occluders)
						ray.Nearest = std::min(ray.Nearest, enter(occluder.Inverse, ray.Start, ray.End));
					rays.push_back(ray);
				}
			for (int i = 0; i < 60; i++)
			{
				const glm::vec3 center(uniform(-15, 15), uniform(-9, 9), uniform(-40, 2));
				const float halfSize = uniform(0.05f, 1.0f);
				const AABB box = Box(center, halfSize);
				const glm::dmat4 inverse = glm::inverse(glm::dmat4(glm::scale(glm::translate(glm::mat4(1.0f), center), glm::vec3(2.0f * halfSize))));
				const bool visible = std::ranges::any_of(rays, [&](const Ray& ray) { return enter(inverse, ray.Start, ray.End) < ray.Nearest; });
				if (visible)
				{
					seen++;
					wrong += buffer.IsHidden(box);
				}
				else if (Frustum(viewProjection).Intersects(box))
				{
					hidden++;
					found += buffer.IsHidden(box);
				}
			}
		}
		CAPTURE(hidden);
		CAPTURE(found);
		CHECK(seen > 500);
		CHECK(hidden > 500);
		CHECK(wrong == 0);
		// Depth is coarse on a screen of so few tiles; larger ones find more.
		CHECK(static_cast<double>(found) > 0.7 * hidden);
	}

	TEST_CASE("Shadowed bounds reach from the caster to the end of the receivers")
	{
		const AABB receivers{ { -10.0f, 0.0f, -10.0f }, { 10.0f, 4.0f, 10.0f } };
		const glm::vec3 down(0.0f, -1.0f, 0.0f);
		// Straight down onto the floor, whether the caster stands among the receivers or above them.
		AABB shadowed = GetShadowedBounds({ { 1.0f, 2.0f, 1.0f }, { 2.0f, 3.0f, 2.0f } }, down, receivers);
		CHECK(shadowed.Min == glm::vec3(1.0f, 0.0f, 1.0f));
		CHECK(shadowed.Max == glm::vec3(2.0f, 3.0f, 2.0f));
		shadowed = GetShadowedBounds({ { 1.0f, 20.0f, 1.0f }, { 2.0f, 30.0f, 2.0f } }, down, receivers);
		CHECK(shadowed.Min == glm::vec3(1.0f, 0.0f, 1.0f));
		CHECK(shadowed.Max == glm::vec3(2.0f, 4.0f, 2.0f));
		// Below everything, beside everything, and with nothing to shadow.
		CHECK_FALSE(GetShadowedBounds({ { 1.0f, -3.0f, 1.0f }, { 2.0f, -2.0f, 2.0f } }, down, receivers).IsValid());
		CHECK_FALSE(GetShadowedBounds({ { 11.0f, 2.0f, 1.0f }, { 12.0f, 3.0f, 2.0f } }, down, receivers).IsValid());
		CHECK_FALSE(GetShadowedBounds({ { 1.0f, 2.0f, 1.0f }, { 2.0f, 3.0f, 2.0f } }, down, {}).IsValid());
		CHECK_FALSE(GetShadowedBounds({}, down, receivers).IsValid());

		// Every point on a shadow ray that lies among the receivers is inside.
		std::mt19937 random(7);
		const auto uniform = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(random); };
		int inside = 0, missed = 0;
		for (int i = 0; i < 100000; i++)
		{
			const glm::vec3 direction = glm::normalize(glm::vec3(uniform(-1, 1), uniform(-1, 1), uniform(-1, 1)) + 0.001f);
			const glm::vec3 low(uniform(-20, 20), uniform(-10, 20), uniform(-20, 20));
			const AABB caster{ low, low + glm::vec3(uniform(0, 5), uniform(0, 5), uniform(0, 5)) };
			const glm::vec3 point = glm::mix(caster.Min, caster.Max, glm::vec3(uniform(0, 1), uniform(0, 1), uniform(0, 1))) + direction * uniform(0, 40);
			if (!receivers.Intersects({ point, point }))
				continue;
			inside++;
			const AABB bounds = GetShadowedBounds(caster, direction, receivers);
			missed += !bounds.IsValid() || glm::any(glm::lessThan(point, bounds.Min - 1e-4f)) || glm::any(glm::greaterThan(point, bounds.Max + 1e-4f));
		}
		CHECK(inside > 1000);
		CHECK(missed == 0);
	}

	TEST_CASE("Light bounds hold a point light's sphere and a spot light's cone")
	{
		GpuLightData light{};
		light.Position = { 1.0f, 2.0f, 3.0f, 4.0f };
		light.Color.w = static_cast<float>(GpuLightType::Point);
		CHECK(GetLightBounds(light).Center == glm::vec3(1.0f, 2.0f, 3.0f));
		CHECK(GetLightBounds(light).Radius == 4.0f);
		light.Color.w = static_cast<float>(GpuLightType::Spot);
		light.Direction = { 0.0f, -1.0f, 0.0f, std::cos(glm::radians(20.0f)) };
		const LightBounds spot = GetLightBounds(light);
		CHECK(spot.Radius < 2.5f);
		CHECK(glm::distance(spot.Center, glm::vec3(light.Position)) <= spot.Radius + 1e-4f);
		CHECK(glm::distance(spot.Center, glm::vec3(1.0f, -2.0f, 3.0f)) <= spot.Radius + 1e-4f);
	}

	TEST_CASE("Meshes behind an opaque one are not visible, and only opaque ones hide")
	{
		Scene scene;
		const auto cube = [&](const char* name, const glm::vec3& position, const glm::vec3& scale) {
			Entity entity = scene.CreateEntity(name);
			entity.AddComponent<MeshComponent>().Mesh = "builtin://Cube";
			entity.GetTransform().Translation = position;
			entity.GetTransform().Scale = scale;
			return entity;
		};
		const Entity wall = cube("Wall", { 0.0f, 0.0f, -5.0f }, { 8.0f, 8.0f, 0.5f });
		const Entity behind = cube("Behind", { 0.0f, 0.0f, -10.0f }, glm::vec3(1.0f));
		const Entity beside = cube("Beside", { 7.5f, 0.0f, -10.0f }, glm::vec3(1.0f));
		const Entity outside = cube("Outside", { 0.0f, 0.0f, 10.0f }, glm::vec3(1.0f));
		Entity missing = cube("Missing", { 0.0f, 0.0f, -3.0f }, glm::vec3(1.0f));
		missing.GetComponent<MeshComponent>().MeshIndex = 99;

		SceneMeshes meshes;
		OcclusionBuffer buffer;
		OcclusionStatistics statistics;
		const auto test = [&](std::optional<bool> opaque) {
			meshes.Gather(scene, false, nullptr);
			REQUIRE(meshes.TestFrustum(Frustum(Perspective)));
			buffer.Begin(Perspective, Size);
			REQUIRE(meshes.TestOcclusion(buffer, glm::vec3(0.0f), [&](const SceneMesh&, const Submesh&) { return opaque; }, statistics));
		};
		test(false);
		CHECK(meshes.GetMeshes().size() == 4);
		CHECK(meshes.GetSources().size() == 1);
		CHECK(VisibilityOf(meshes, wall).Visible);
		CHECK(VisibilityOf(meshes, beside).Visible);
		CHECK(VisibilityOf(meshes, behind).InView);
		CHECK_FALSE(VisibilityOf(meshes, behind).Visible);
		CHECK_FALSE(VisibilityOf(meshes, outside).InView);
		CHECK_FALSE(VisibilityOf(meshes, outside).Visible);
		CHECK(statistics.Occluded == 1);
		CHECK(statistics.Occluders == 3);
		CHECK(statistics.Triangles == 36);
		CHECK(meshes.GetVisibleBounds().Min.z == doctest::Approx(-10.5f));
		CHECK(meshes.GetVisibleBounds().Max.x == doctest::Approx(8.0f));

		// Glass and foliage hide nothing.
		test(std::nullopt);
		CHECK(statistics.Occluders == 0);
		CHECK(statistics.Occluded == 0);
		CHECK(VisibilityOf(meshes, behind).Visible);
	}

	TEST_CASE("Animated and morphed meshes, whose vertices the GPU moves, hide nothing")
	{
		Scene scene;
		const std::filesystem::path fixtures = std::filesystem::path(SUEVITE_TEST_DATA_DIR) / "Animation";
		scene.CreateEntity("Rig").AddComponent<AnimatorComponent>().Mesh = FileSystem::PathToGenericUtf8(fixtures / "TwoJoint.gltf");
		scene.CreateEntity("Morph").AddComponent<MeshComponent>().Mesh = FileSystem::PathToGenericUtf8(fixtures / "Morph.gltf");
		Entity cube = scene.CreateEntity("Cube");
		cube.AddComponent<MeshComponent>().Mesh = "builtin://Cube";
		for (const char* name : { "Rig", "Morph", "Cube" })
			scene.FindEntityByName(name).GetTransform().Translation = { 0.0f, 0.0f, -4.0f };

		SceneMeshes meshes;
		OcclusionBuffer buffer;
		OcclusionStatistics statistics;
		meshes.Gather(scene, false, nullptr);
		REQUIRE(meshes.TestFrustum(Frustum(Perspective)));
		buffer.Begin(Perspective, Size);
		std::vector<Entity> asked;
		REQUIRE(meshes.TestOcclusion(
			buffer, glm::vec3(0.0f), [&](const SceneMesh& mesh, const Submesh&) { asked.push_back(mesh.Owner); return std::optional(false); }, statistics));
		// Both are large enough to be asked otherwise.
		uint32_t skinned = 0, morphed = 0;
		for (const SceneMesh& mesh : meshes.GetMeshes())
		{
			const SubmeshVisibility& visibility = meshes.GetSubmeshes()[mesh.FirstSubmesh];
			if (!visibility.InView || buffer.GetScreenShare(visibility.Screen) < SceneMeshes::MinOccluderShare)
				continue;
			skinned += mesh.Palette != SceneMesh::NoPalette;
			morphed += !mesh.MorphWeights.empty();
		}
		CHECK(skinned > 0);
		CHECK(morphed > 0);
		CHECK(asked == std::vector<Entity>{ cube });
		AssetManager::Clear();
	}

	TEST_CASE("Occluders stay within the triangle budget, the largest on the screen first")
	{
		Scene scene;
		const auto add = [&](const char* mesh, const glm::vec3& position, const glm::vec3& scale) {
			Entity entity = scene.CreateEntity(mesh);
			entity.AddComponent<MeshComponent>().Mesh = mesh;
			entity.GetTransform().Translation = position;
			entity.GetTransform().Scale = scale;
			return entity;
		};
		const Ref<MeshSource> sphere = AssetManager::GetMesh("builtin://Sphere");
		REQUIRE(sphere);
		const uint32_t sphereTriangles = sphere->Submeshes[0].IndexCount / 3;
		const uint32_t spheres = SceneMeshes::MaxOccluderTriangles / sphereTriangles + 20;
		for (uint32_t i = 0; i < spheres; i++)
			add("builtin://Sphere", { static_cast<float>(i % 20) * 0.5f - 5.0f, static_cast<float>(i / 20 % 10) * 0.5f - 2.5f, -10.0f }, glm::vec3(1.2f));
		// Last in the scene, but it hides the most.
		add("builtin://Cube", { 0.0f, 0.0f, -20.0f }, { 60.0f, 40.0f, 0.5f });
		const Entity behind = add("builtin://Cube", { 0.0f, 0.0f, -30.0f }, glm::vec3(1.0f));
		// Too small to be worth drawing.
		const Entity tiny = add("builtin://Cube", { 0.0f, 0.0f, -5.0f }, glm::vec3(0.02f));

		SceneMeshes meshes;
		OcclusionBuffer buffer;
		OcclusionStatistics statistics;
		uint32_t smallQueried = 0;
		meshes.Gather(scene, false, nullptr);
		REQUIRE(meshes.TestFrustum(Frustum(Perspective)));
		buffer.Begin(Perspective, Size);
		REQUIRE(meshes.TestOcclusion(
			buffer, glm::vec3(0.0f), [&](const SceneMesh& mesh, const Submesh&) { smallQueried += mesh.Model[0][0] < 0.1f; return std::optional(false); }, statistics));
		CHECK(statistics.Triangles <= SceneMeshes::MaxOccluderTriangles);
		CHECK(statistics.Triangles > SceneMeshes::MaxOccluderTriangles - sphereTriangles);
		CHECK(statistics.Occluders < spheres);
		CHECK_FALSE(VisibilityOf(meshes, behind).Visible);
		CHECK(VisibilityOf(meshes, tiny).Visible);
		CHECK(smallQueried == 0);
	}
}
