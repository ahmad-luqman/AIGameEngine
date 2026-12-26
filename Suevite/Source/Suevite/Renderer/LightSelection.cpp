#include "Suevite/Renderer/LightSelection.h"

#include "Suevite/Renderer/RenderMath.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <tuple>

namespace Suevite {

	LightBounds ComputeSpotLightBounds(const glm::vec3& position, const glm::vec3& direction, float range, float outerAngle)
	{
		// Up to 45 degrees the sphere touches the apex and rim. Wider cones are bounded by the rim's sphere, which already
		// contains the apex; the narrow formula would grow without limit there.
		if (outerAngle <= glm::quarter_pi<float>())
		{
			const float radius = range / (2.0f * std::cos(outerAngle));
			return { position + direction * radius, radius };
		}
		return { position + direction * (range * std::cos(outerAngle)), range * std::sin(outerAngle) };
	}

	namespace {

		bool IsSpot(const GpuLightData& light)
		{
			return static_cast<GpuLightType>(light.Color.w) == GpuLightType::Spot;
		}

		bool IsInView(const GpuLightData& light, const Frustum& frustum)
		{
			const LightBounds bounds = GetLightBounds(light);
			// The same slack as the cluster test: rounding must not drop a light that reaches the edge of the picture.
			const float tolerance = 1e-4f * std::max(1.0f, glm::length(bounds.Center) + bounds.Radius);
			return std::ranges::all_of(frustum.Planes, [&](const glm::vec4& plane) {
				return glm::dot(plane, glm::vec4(bounds.Center, 1.0f)) >= -bounds.Radius - tolerance;
			});
		}

	}

	LightBounds GetLightBounds(const GpuLightData& light)
	{
		const LightBounds sphere{ glm::vec3(light.Position), light.Position.w };
		if (!IsSpot(light))
			return sphere;
		return ComputeSpotLightBounds(sphere.Center, glm::vec3(light.Direction), sphere.Radius, std::acos(std::clamp(light.Direction.w, 0.0f, 1.0f)));
	}

	double ComputeLightImportance(const GpuLightData& light, const glm::mat4& view, const glm::mat4& projection)
	{
		const double intensity = std::max({ std::abs(light.Color.r), std::abs(light.Color.g), std::abs(light.Color.b) });
		const double range = std::max(light.Position.w, 0.0f);
		// The shader's falloff, 1 / (d^2 + 1), over a disc of the light's range is pi * ln(1 + range^2). The window that takes it
		// to zero at the range is left out: it changes the sum by about the same factor for every light.
		double importance = intensity * std::log1p(range * range);
		// A cone lights its share of a hemisphere.
		if (IsSpot(light))
			importance *= 1.0 - std::clamp(static_cast<double>(light.Direction.w), 0.0, 1.0);
		importance *= std::abs(static_cast<double>(projection[0][0]) * projection[1][1]);
		if (!IsOrthographic(projection))
		{
			// The distance, not the depth: a light beside or behind the camera still lights what is in front of it. The 1 is the
			// falloff's own, and keeps a light at the camera finite.
			const glm::dvec3 position(view * glm::vec4(glm::vec3(light.Position), 1.0f));
			importance /= glm::dot(position, position) + 1.0;
		}
		return std::isfinite(importance) ? importance : 0.0;
	}

	LightSelection SelectLights(std::span<const LightCandidate> candidates, const glm::mat4& view, const glm::mat4& projection, size_t budget)
	{
		LightSelection selection;
		if (candidates.size() <= budget)
		{
			selection.Selected.resize(candidates.size());
			std::iota(selection.Selected.begin(), selection.Selected.end(), 0u);
			return selection;
		}

		struct Ranked
		{
			double Importance;
			uint32_t Index;
		};
		const Frustum frustum(projection * view);
		std::vector<Ranked> ranked;
		ranked.reserve(candidates.size());
		for (uint32_t i = 0; i < candidates.size(); i++)
		{
			const GpuLightData& light = candidates[i].Light;
			const double importance = ComputeLightImportance(light, view, projection);
			if (importance > 0.0 && IsInView(light, frustum))
				ranked.push_back({ importance, i });
			else
				selection.Culled++;
		}
		if (ranked.size() > budget)
		{
			selection.Skipped = static_cast<uint32_t>(ranked.size() - budget);
			// One entity may carry both types, so the UUID alone does not order every pair.
			const auto rank = [&](const Ranked& entry) {
				const LightCandidate& candidate = candidates[entry.Index];
				return std::make_tuple(-entry.Importance, static_cast<uint64_t>(candidate.ID), candidate.Light.Color.w);
			};
			std::ranges::nth_element(ranked, ranked.begin() + static_cast<std::ptrdiff_t>(budget), {}, rank);
			ranked.resize(budget);
		}
		selection.Selected.reserve(ranked.size());
		for (const Ranked& entry : ranked)
			selection.Selected.push_back(entry.Index);
		std::ranges::sort(selection.Selected);
		return selection;
	}

}
