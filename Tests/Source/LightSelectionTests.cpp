#include <doctest/doctest.h>

#include <Suevite/Renderer/LightSelection.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace Suevite;

namespace {

	// The camera stands at the origin and looks along -Z.
	const glm::mat4 View(1.0f);
	const glm::mat4 Perspective = glm::perspective(glm::radians(60.0f), 1.5f, 0.1f, 100.0f);

	LightCandidate PointLight(uint64_t id, const glm::vec3& position, float range = 5.0f, float intensity = 1.0f)
	{
		return { { glm::vec4(position, range), glm::vec4(glm::vec3(intensity), static_cast<float>(GpuLightType::Point)), glm::vec4(0.0f), glm::vec4(0.0f) }, id };
	}

	LightCandidate SpotLight(uint64_t id, const glm::vec3& position, const glm::vec3& direction, float outerDegrees, float range = 5.0f, float intensity = 1.0f)
	{
		return { { glm::vec4(position, range), glm::vec4(glm::vec3(intensity), static_cast<float>(GpuLightType::Spot)), glm::vec4(direction, std::cos(glm::radians(outerDegrees))), glm::vec4(0.0f) }, id };
	}

	double Importance(const LightCandidate& candidate, const glm::mat4& projection = Perspective)
	{
		return ComputeLightImportance(candidate.Light, View, projection);
	}

}

TEST_SUITE("LightSelection")
{
	TEST_CASE("Within the budget every light stays, in order, seen or not")
	{
		const std::vector<LightCandidate> lights{ PointLight(3, { 0, 0, 50 }), PointLight(2, { 0, 0, -5 }), PointLight(1, { 0, 0, -5 }, 5, 0) };
		const auto selection = SelectLights(lights, View, Perspective, 3);
		CHECK(selection.Selected == std::vector<uint32_t>{ 0, 1, 2 });
		CHECK(selection.Culled == 0);
		CHECK(selection.Skipped == 0);
		CHECK(SelectLights({}, View, Perspective, 0).Selected.empty());
	}

	TEST_CASE("Past the budget lights that reach nothing in view go first and are not reported as skipped")
	{
		std::vector<LightCandidate> lights;
		// Bright, but behind the camera and out of reach; then without light, without range and with a broken position.
		lights.push_back(PointLight(1, { 0, 0, 50 }, 5, 1000));
		lights.push_back(PointLight(2, { 0, 0, -5 }, 5, 0));
		lights.push_back(PointLight(3, { 0, 0, -5 }, 0, 1000));
		lights.push_back(PointLight(4, { std::numeric_limits<float>::quiet_NaN(), 0, -5 }, 5, 1000));
		lights.push_back(PointLight(5, { 0, 0, -90 }, 5, 0.01f));
		lights.push_back(PointLight(6, { 0, 0, -90 }, 5, 0.01f));
		const auto selection = SelectLights(lights, View, Perspective, 2);
		CHECK(selection.Selected == std::vector<uint32_t>{ 4, 5 });
		CHECK(selection.Culled == 4);
		CHECK(selection.Skipped == 0);
	}

	TEST_CASE("A light out of the frustum that still reaches into it counts as in view")
	{
		// Behind the camera and beside the frustum, each reaching what the camera sees or falling just short of it.
		const std::vector<LightCandidate> lights{ PointLight(1, { 0, 0, 3 }, 3.5f), PointLight(2, { 0, 0, 3 }, 2.5f), PointLight(3, { 30, 0, -10 }, 25), PointLight(4, { 30, 0, -10 }, 5) };
		const auto selection = SelectLights(lights, View, Perspective, 3);
		CHECK(selection.Selected == std::vector<uint32_t>{ 0, 2 });
		CHECK(selection.Culled == 2);
	}

	TEST_CASE("A spot light counts as in view by its cone, not its range")
	{
		// At the camera, a narrow cone pointing ahead and the same one pointing away.
		const std::vector<LightCandidate> lights{ SpotLight(1, { 0, 0, 1 }, { 0, 0, -1 }, 20, 10), SpotLight(2, { 0, 0, 1 }, { 0, 0, 1 }, 20, 10) };
		const auto selection = SelectLights(lights, View, Perspective, 1);
		CHECK(selection.Selected == std::vector<uint32_t>{ 0 });
		CHECK(selection.Culled == 1);
		CHECK(selection.Skipped == 0);
	}

	TEST_CASE("Importance grows with intensity, range, cone and screen size")
	{
		const LightCandidate base = PointLight(1, { 0, 0, -20 });
		CHECK(Importance(base) > 0.0);
		CHECK(Importance(PointLight(1, { 0, 0, -20 }, 5, 2)) == doctest::Approx(2.0 * Importance(base)));
		CHECK(Importance(PointLight(1, { 0, 0, -20 }, 10)) > Importance(base));
		CHECK(Importance(PointLight(1, { 0, 0, -10 })) > Importance(base));
		CHECK(Importance(PointLight(1, { 0, 0, 0 })) > Importance(PointLight(1, { 0, 0, -1 })));
		CHECK(std::isfinite(Importance(PointLight(1, { 0, 0, 0 }))));
		CHECK(Importance(SpotLight(1, { 0, 0, -20 }, { 0, -1, 0 }, 30)) < Importance(SpotLight(1, { 0, 0, -20 }, { 0, -1, 0 }, 60)));
		CHECK(Importance(SpotLight(1, { 0, 0, -20 }, { 0, -1, 0 }, 60)) < Importance(base));
		// A zoomed-in camera shows the same light larger.
		CHECK(Importance(base, glm::perspective(glm::radians(20.0f), 1.5f, 0.1f, 100.0f)) > Importance(base));
		// A light darkens with a negative intensity: as visible as one that brightens.
		CHECK(Importance(PointLight(1, { 0, 0, -20 }, 5, -1)) == doctest::Approx(Importance(base)));
		// The brightest channel decides, so a saturated color is not worth less than white.
		LightCandidate red = base;
		red.Light.Color = glm::vec4(1, 0, 0, static_cast<float>(GpuLightType::Point));
		CHECK(Importance(red) == Importance(base));
	}

	TEST_CASE("Distance does not matter to an orthographic camera")
	{
		const glm::mat4 projection = glm::ortho(-10.0f, 10.0f, -10.0f, 10.0f, 0.1f, 100.0f);
		CHECK(Importance(PointLight(1, { 0, 0, -10 }), projection) == Importance(PointLight(1, { 0, 0, -80 }), projection));
		CHECK(Importance(PointLight(1, { 0, 0, -10 }), projection) > 0.0);
	}

	TEST_CASE("The most important lights in view are kept, in the caller's order")
	{
		std::vector<LightCandidate> lights;
		lights.reserve(40);
		for (uint32_t i = 0; i < 40; i++) // From far to near: the old rule, first come first served, kept the farthest.
			lights.push_back(PointLight(i + 1, { 0, 0, -90.0f + 2.0f * static_cast<float>(i) }));
		const auto selection = SelectLights(lights, View, Perspective, 10);
		REQUIRE(selection.Selected.size() == 10);
		for (uint32_t i = 0; i < 10; i++)
			CHECK(selection.Selected[i] == 30 + i);
		CHECK(selection.Skipped == 30);
		CHECK(selection.Culled == 0);
		CHECK(SelectLights(lights, View, Perspective, 0).Skipped == 40);
	}

	TEST_CASE("Equally important lights are chosen by ID, whatever order they come in")
	{
		std::vector<LightCandidate> lights;
		lights.reserve(5);
		for (const uint64_t id : { 7, 3, 9, 1, 5 })
			lights.push_back(PointLight(id, { 0, 0, -10 }));
		const auto chosen = [&] {
			std::vector<uint64_t> ids;
			for (const uint32_t index : SelectLights(lights, View, Perspective, 3).Selected)
				ids.push_back(lights[index].ID);
			std::ranges::sort(ids);
			return ids;
		};
		const std::vector<uint64_t> expected{ 1, 3, 5 };
		CHECK(chosen() == expected);
		std::ranges::reverse(lights);
		CHECK(chosen() == expected);
	}

	TEST_CASE("A spot light's bounds hold its whole cone")
	{
		const glm::vec3 position(3, -2, 5);
		const glm::vec3 direction = glm::normalize(glm::vec3(1, -2, 0.5f));
		const glm::vec3 side = glm::normalize(glm::cross(direction, glm::vec3(0, 1, 0)));
		for (const float degrees : { 1.0f, 30.0f, 45.0f, 46.0f, 70.0f, 89.0f })
		{
			CAPTURE(degrees);
			const float outer = glm::radians(degrees);
			const LightBounds bounds = ComputeSpotLightBounds(position, direction, 10, outer);
			CHECK(bounds.Radius <= 10.0f);
			CHECK(glm::distance(bounds.Center, position) <= bounds.Radius + 1e-4f);
			for (const float share : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
			{
				const float angle = outer * share;
				const glm::vec3 rim = position + (direction * std::cos(angle) + side * std::sin(angle)) * 10.0f;
				CHECK(glm::distance(bounds.Center, rim) <= bounds.Radius + 1e-3f);
			}
		}
	}
}
