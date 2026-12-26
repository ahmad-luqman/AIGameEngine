#pragma once

#include "Suevite/Asset/MeshSource.h"
#include "Suevite/Math/AABB.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace Suevite {

	// A mesh whose surface hides what is behind it: exactly the triangles the GPU draws, opaque in every texel.
	struct Occluder
	{
		std::span<const Vertex> Vertices;
		// Into Vertices, three per triangle.
		std::span<const uint32_t> Indices;
		glm::mat4 Model = glm::mat4(1.0f);
		// Single-sided meshes hide things with their front faces only, since only those are drawn.
		bool DoubleSided = false;
	};

	// Where a box lies on the screen, in pixels (top-left origin), and its nearest depth (0..1).
	struct ScreenBounds
	{
		glm::vec2 Min = glm::vec2(0.0f);
		glm::vec2 Max = glm::vec2(0.0f);
		float Depth = 0.0f;
		// False when the box reaches in front of the near plane or is not finite: it then has no such rectangle.
		bool IsBounded = false;
	};

	// A software depth buffer that answers which boxes cannot be seen (after "Masked Software Occlusion Culling",
	// Hasselgren et al. 2016). It samples coverage where the GPU does, at every pixel's center, so nothing is lost behind a gap
	// between occluders that the picture shows, however narrow. Where the GPU's rounding of vertices could decide, at the outline
	// of an occluder, a pixel counts as uncovered; edges inside a mesh have no gaps on the GPU and have none here. Depth is coarser: each tile of 8x8 pixels keeps only how
	// far the occluders in it reach, rounded away from the camera. What it hides is hidden; what it does not may be hidden all
	// the same. Results depend on the input alone, not on the number of threads.
	class OcclusionBuffer
	{
	public:
		static constexpr uint32_t TileSize = 8;

		// Empties the buffer for a view of `size` pixels. The matrix is the one the GPU draws with (depth 0..1, +Y up).
		void Begin(const glm::mat4& viewProjection, glm::uvec2 size);
		// Draws occluders, on the job system. Nearest first makes the coarse depth tightest.
		void Rasterize(std::span<const Occluder> occluders);

		ScreenBounds Project(const AABB& box) const;
		// Whether no pixel can show anything inside the bounds: occluders cover them, or they are off the screen.
		bool IsHidden(const ScreenBounds& bounds) const;
		bool IsHidden(const AABB& box) const { return IsHidden(Project(box)); }
		// The share of the screen the bounds cover, 0..1; 1 for unbounded ones, which surround the camera.
		float GetScreenShare(const ScreenBounds& bounds) const;

	private:
		// Every pixel of a tile has an occluder no farther than Far, and those in Mask one no farther than MaskedFar.
		struct Tile
		{
			uint64_t Mask = 0;
			float Far = 0.0f;
			float MaskedFar = 0.0f;
		};

		// A triangle on the screen, its corners sorted by y, then x: two triangles compute a shared edge from the same corners
		// in the same order, so no pixel between them is missed.
		struct Triangle
		{
			glm::dvec2 Corners[3];
			// Change of x per row along the edges from corner 0 to 1, 1 to 2 and 0 to 2; 0 for level ones, which no row crosses.
			double EdgeSlopes[3] = {};
			// Depth at the origin, its change per pixel, and its largest value.
			double Depth = 0.0;
			glm::dvec2 Slope = glm::dvec2(0.0);
			float MaxDepth = 0.0f;
			// By edge, as in EdgeSlopes: how far left or right of the edge a pixel must be to be covered for certain, for the
			// edges no other triangle continues; negative for the others.
			double Insets[3] = { -1.0, -1.0, -1.0 };
			// Whether the edge from corner 0 to 2 is the left one.
			bool LongEdgeLeft = false;
			// The row centers between which it covers anything, the last excluded.
			double Top = 0.0;
			double Bottom = 0.0;
			// Pixels at corners on the outline, which another triangle's rounding may uncover; UINT32_MAX for none.
			glm::uvec2 Excluded[3] = { glm::uvec2(UINT32_MAX), glm::uvec2(UINT32_MAX), glm::uvec2(UINT32_MAX) };
			// The pixel rows whose centers it can cover, the last excluded.
			uint32_t FirstRow = 0;
			uint32_t EndRow = 0;
		};

		void SetUp(const Occluder& occluder, std::vector<Triangle>& triangles) const;
		// `depths` takes the depths of the triangle's corners, in the order of Triangle::Corners.
		void AddTriangle(const glm::dvec4 (&clip)[3], bool doubleSided, std::vector<Triangle>& triangles, std::vector<glm::dvec3>& depths) const;
		// Finds the outline of an occluder's triangles and leaves out what rounding may uncover there.
		void TrimOutline(std::vector<Triangle>& triangles, const std::vector<glm::dvec3>& depths) const;
		void DrawRow(const Triangle& triangle, uint32_t tileRow);
		static void Cover(Tile& tile, uint64_t mask, float depth);

		glm::dmat4 m_ViewProjection = glm::dmat4(1.0);
		glm::uvec2 m_Size = glm::uvec2(0);
		glm::uvec2 m_Tiles = glm::uvec2(0);
		std::vector<Tile> m_Buffer;
		// Kept between frames for their memory; one list per occluder.
		std::vector<std::vector<Triangle>> m_Triangles;
	};

}
