#include "Suevite/Renderer/RenderMath.h"

namespace Suevite {

	size_t SelectMorphWeights(std::span<const float> weights, size_t maxActive, std::vector<uint32_t>& outTargets)
	{
		outTargets.clear();
		for (uint32_t target = 0; target < weights.size(); target++)
			if (weights[target] != 0.0f && std::isfinite(weights[target]))
				outTargets.push_back(target);
		std::stable_sort(outTargets.begin(), outTargets.end(), [&](uint32_t a, uint32_t b) { return std::abs(weights[a]) > std::abs(weights[b]); });
		const size_t kept = std::min(outTargets.size(), maxActive);
		const size_t dropped = outTargets.size() - kept;
		outTargets.resize(kept);
		return dropped;
	}

	std::vector<float> DrawnMorphWeights(std::span<const float> weights)
	{
		std::vector<uint32_t> targets;
		SelectMorphWeights(weights, MaxActiveMorphWeights, targets);
		std::vector<float> drawn(weights.size(), 0.0f);
		for (uint32_t target : targets)
			drawn[target] = weights[target];
		return drawn;
	}

	Frustum::Frustum(const glm::mat4& m)
	{
		const glm::mat4 t = glm::transpose(m);
		Planes[0] = t[3] + t[0];
		Planes[1] = t[3] - t[0];
		Planes[2] = t[3] + t[1];
		Planes[3] = t[3] - t[1];
		Planes[4] = t[2]; // depth range 0..1
		Planes[5] = t[3] - t[2];
		for (glm::vec4& plane : Planes)
			plane /= glm::length(glm::vec3(plane));
	}

	AABB GetFrustumBounds(const glm::mat4& viewProjection)
	{
		const glm::mat4 inverse = glm::inverse(viewProjection);
		AABB bounds;
		for (int i = 0; i < 8; i++)
		{
			const glm::vec4 corner = inverse * glm::vec4((i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 1.0f : 0.0f, 1.0f);
			bounds.Expand(glm::vec3(corner) / corner.w);
		}
		const glm::vec3 margin = bounds.GetExtents() * 0.01f;
		bounds.Min -= margin;
		bounds.Max += margin;
		return bounds;
	}

	AABB GetShadowedBounds(const AABB& caster, const glm::vec3& direction, const AABB& receivers)
	{
		if (!caster.IsValid() || !receivers.IsValid())
			return {};
		float distance = std::numeric_limits<float>::max();
		for (int axis = 0; axis < 3; axis++)
		{
			if (direction[axis] > 0.0f)
				distance = std::min(distance, (receivers.Max[axis] - caster.Min[axis]) / direction[axis]);
			else if (direction[axis] < 0.0f)
				distance = std::min(distance, (receivers.Min[axis] - caster.Max[axis]) / direction[axis]);
		}
		if (distance < 0.0f)
			return {};
		const glm::vec3 sweep = direction * distance;
		AABB shadowed = caster;
		shadowed.Expand(AABB{ caster.Min + sweep, caster.Max + sweep });
		return { glm::max(shadowed.Min, receivers.Min), glm::min(shadowed.Max, receivers.Max) };
	}

	bool Frustum::Intersects(const AABB& box) const
	{
		if (!box.IsValid())
			return false;
		for (const glm::vec4& plane : Planes)
		{
			const glm::vec3 positive(plane.x >= 0.0f ? box.Max.x : box.Min.x, plane.y >= 0.0f ? box.Max.y : box.Min.y, plane.z >= 0.0f ? box.Max.z : box.Min.z);
			if (glm::dot(glm::vec3(plane), positive) + plane.w < 0.0f)
				return false;
		}
		return true;
	}

}
