#pragma once

#include "Suevite/Core/UUID.h"
#include "Suevite/Renderer/LightClusters.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace Suevite {

	// A sphere around the volume a spot light reaches (a spherical sector), tighter than its range sphere. `direction` is
	// unit length; `outerAngle` is the cone's half-angle in radians, below 90 degrees.
	struct LightBounds
	{
		glm::vec3 Center = glm::vec3(0.0f);
		float Radius = 0.0f;
	};
	LightBounds ComputeSpotLightBounds(const glm::vec3& position, const glm::vec3& direction, float range, float outerAngle);

	// A sphere around everything a point or spot light reaches.
	LightBounds GetLightBounds(const GpuLightData& light);

	// A point or spot light as the shader would receive it.
	struct LightCandidate
	{
		GpuLightData Light;
		// Of the light's entity; with the type, it decides between equally important lights.
		UUID ID = 0;
	};

	struct LightSelection
	{
		// Indices of the lights to draw, ascending: what is kept stays in the caller's order.
		std::vector<uint32_t> Selected;
		// Left out because they light nothing in view (out of the frustum, or without intensity or range).
		uint32_t Culled = 0;
		// Left out although they light something in view: the least important ones past the budget.
		uint32_t Skipped = 0;
	};

	// How much light a point or spot light puts on the screen, relative to other lights in the same view: its falloff summed
	// over a surface through it, by its brightest color channel, by how large that surface appears at its distance. 0 when it
	// lights nothing.
	double ComputeLightImportance(const GpuLightData& light, const glm::mat4& view, const glm::mat4& projection);

	// Chooses the lights a view draws. Within the budget it keeps all of them, seen or not, so a scene that never exceeds the
	// budget renders the same as if this did not exist. It keeps no state between frames: which lights are drawn depends only
	// on the view and the lights.
	LightSelection SelectLights(std::span<const LightCandidate> candidates, const glm::mat4& view, const glm::mat4& projection, size_t budget);

}
