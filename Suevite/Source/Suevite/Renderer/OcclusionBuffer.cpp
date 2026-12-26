#include "Suevite/Renderer/OcclusionBuffer.h"

#include "Suevite/Core/JobSystem.h"
#include "Suevite/Core/Log.h"
#include "Suevite/Core/Profiler.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

namespace Suevite {

	namespace {

		constexpr float NoDepth = std::numeric_limits<float>::infinity();
		constexpr uint64_t FullMask = ~uint64_t{ 0 };
		// A box must be behind an occluder by this much depth. It covers how the GPU's and this buffer's roundings of the same
		// surface differ, so a box touching an occluder's surface is not lost.
		constexpr float DepthMargin = 1e-6f;
		// Likewise in pixels: the GPU snaps vertices to a fraction of a pixel (1/256 on most).
		constexpr float PixelMargin = 1.0f / 64.0f;
		// How far, in pixels, an edge may lie from where the GPU has it: it snaps vertices to 1/256 of a pixel (every desktop GPU;
		// Direct3D requires it), from positions in single precision.
		constexpr double EdgeMargin = 1.0 / 128.0;
		// Edges that rise less than this are level: no row's center lies between their ends.
		constexpr double LevelEdge = 1e-9;
		// The corners an edge of a Triangle joins.
		constexpr int EdgeCorners[3][2] = { { 0, 1 }, { 1, 2 }, { 0, 2 } };
		// Tile rows one job draws.
		constexpr uint32_t RowsPerJob = 4;

		// The first pixel whose center is at or past `position`, within [0, end].
		uint32_t FirstCenter(double position, uint32_t end)
		{
			return static_cast<uint32_t>(std::ceil(std::clamp(position - 0.5, 0.0, static_cast<double>(end))));
		}

		// Numbers equal keys alike, from 0 in order of appearance.
		template<typename Key, typename Hash>
		class Numbering
		{
		public:
			explicit Numbering(size_t capacity)
				: m_Slots(std::bit_ceil(capacity * 2 + 1), UINT32_MAX)
			{
				m_Keys.reserve(capacity);
			}

			uint32_t Get(const Key& key)
			{
				size_t slot = Hash()(key) & (m_Slots.size() - 1);
				while (m_Slots[slot] != UINT32_MAX && m_Keys[m_Slots[slot]] != key)
					slot = (slot + 1) & (m_Slots.size() - 1);
				if (m_Slots[slot] == UINT32_MAX)
				{
					m_Slots[slot] = static_cast<uint32_t>(m_Keys.size());
					m_Keys.push_back(key);
				}
				return m_Slots[slot];
			}
			size_t GetCount() const { return m_Keys.size(); }

		private:
			std::vector<uint32_t> m_Slots;
			std::vector<Key> m_Keys;
		};

		uint64_t Mix(uint64_t value)
		{
			value = (value ^ (value >> 32)) * 0x9E3779B97F4A7C15ull;
			return value ^ (value >> 29);
		}

		struct PointHash
		{
			// Adding zero makes the two zeros, which are equal, hash alike.
			size_t operator()(const glm::dvec3& point) const { return static_cast<size_t>(Mix(Mix(Mix(std::bit_cast<uint64_t>(point.x + 0.0)) ^ std::bit_cast<uint64_t>(point.y + 0.0)) ^ std::bit_cast<uint64_t>(point.z + 0.0))); }
		};
		struct EdgeHash
		{
			size_t operator()(uint64_t edge) const { return static_cast<size_t>(Mix(edge)); }
		};

	}

	void OcclusionBuffer::Begin(const glm::mat4& viewProjection, glm::uvec2 size)
	{
		m_ViewProjection = glm::dmat4(viewProjection);
		m_Size = size;
		m_Tiles = (size + TileSize - 1u) / TileSize;
		m_Buffer.assign(static_cast<size_t>(m_Tiles.x) * m_Tiles.y, { 0, NoDepth, NoDepth });
	}

	void OcclusionBuffer::Rasterize(std::span<const Occluder> occluders)
	{
		SV_PROFILE_SCOPE("Occluders");
		if (m_Buffer.empty() || occluders.empty())
			return;
		m_Triangles.resize(std::max(m_Triangles.size(), occluders.size()));
		const bool setUp = JobSystem::Get().ParallelFor(static_cast<uint32_t>(occluders.size()), 1, [&](uint32_t begin, uint32_t end) {
			for (uint32_t i = begin; i < end; i++)
			{
				m_Triangles[i].clear();
				SetUp(occluders[i], m_Triangles[i]);
			}
		});
		// Each job draws rows of its own, all triangles in the caller's order: the order decides how tight the depth gets.
		const auto drawRows = [&](uint32_t begin, uint32_t end) {
			for (size_t i = 0; i < occluders.size(); i++)
				for (const Triangle& triangle : m_Triangles[i])
				{
					const uint32_t first = std::max(triangle.FirstRow / TileSize, begin);
					const uint32_t last = std::min((triangle.EndRow - 1) / TileSize + 1, end);
					for (uint32_t row = first; row < last; row++)
						DrawRow(triangle, row);
				}
		};
		const bool drawn = setUp && JobSystem::Get().ParallelFor(m_Tiles.y, RowsPerJob, drawRows);
		if (!drawn)
		{
			// Whatever was drawn is still true, but which part it was depends on timing.
			SV_CORE_ERROR("OcclusionBuffer: drawing occluders failed; nothing is hidden in this frame");
			std::ranges::fill(m_Buffer, Tile{ 0, NoDepth, NoDepth });
		}
	}

	void OcclusionBuffer::SetUp(const Occluder& occluder, std::vector<Triangle>& triangles) const
	{
		const glm::dmat4 transform = m_ViewProjection * glm::dmat4(occluder.Model);
		std::vector<glm::dvec4> positions;
		positions.reserve(occluder.Vertices.size());
		for (const Vertex& vertex : occluder.Vertices)
			positions.push_back(transform * glm::dvec4(vertex.Position, 1.0));

		std::vector<glm::dvec3> depths;
		depths.reserve(occluder.Indices.size() / 3);
		for (size_t i = 0; i + 2 < occluder.Indices.size(); i += 3)
		{
			const glm::dvec4 corners[3] = { positions[occluder.Indices[i]], positions[occluder.Indices[i + 1]], positions[occluder.Indices[i + 2]] };
			// Off one side of the screen, which is most of what surrounds the camera.
			if ((corners[0].x < -corners[0].w && corners[1].x < -corners[1].w && corners[2].x < -corners[2].w) ||
				(corners[0].x > corners[0].w && corners[1].x > corners[1].w && corners[2].x > corners[2].w) ||
				(corners[0].y < -corners[0].w && corners[1].y < -corners[1].w && corners[2].y < -corners[2].w) ||
				(corners[0].y > corners[0].w && corners[1].y > corners[1].w && corners[2].y > corners[2].w))
				continue;
			// Clip against the near plane (z = 0), keeping the winding. A cut edge is always computed from its visible corner,
			// so both triangles on it get the same point.
			glm::dvec4 visible[4];
			uint32_t count = 0;
			for (int corner = 0; corner < 3; corner++)
			{
				const glm::dvec4& current = corners[corner];
				const glm::dvec4& next = corners[(corner + 1) % 3];
				if (current.z >= 0.0)
					visible[count++] = current;
				if ((current.z >= 0.0) != (next.z >= 0.0))
				{
					const glm::dvec4& inside = current.z >= 0.0 ? current : next;
					const glm::dvec4& outside = current.z >= 0.0 ? next : current;
					visible[count++] = inside + (outside - inside) * (inside.z / (inside.z - outside.z));
				}
			}
			for (uint32_t corner = 2; corner < count; corner++)
				AddTriangle({ visible[0], visible[corner - 1], visible[corner] }, occluder.DoubleSided, triangles, depths);
		}
		TrimOutline(triangles, depths);
		std::erase_if(triangles, [](const Triangle& triangle) { return triangle.FirstRow >= triangle.EndRow; });
	}

	void OcclusionBuffer::AddTriangle(const glm::dvec4 (&clip)[3], bool doubleSided, std::vector<Triangle>& triangles, std::vector<glm::dvec3>& depths) const
	{
		glm::dvec3 points[3];
		for (int i = 0; i < 3; i++)
		{
			// Also rejects NaN. A perspective w is the distance, positive past the near plane.
			if (!(clip[i].w > 0.0))
				return;
			const glm::dvec3 ndc = glm::dvec3(clip[i]) / clip[i].w;
			points[i] = { (ndc.x * 0.5 + 0.5) * m_Size.x, (0.5 - ndc.y * 0.5) * m_Size.y, ndc.z };
			if (!std::isfinite(points[i].x) || !std::isfinite(points[i].y) || !std::isfinite(points[i].z))
				return;
		}
		const glm::dvec3 first = points[1] - points[0];
		const glm::dvec3 second = points[2] - points[0];
		// Front faces wind counter-clockwise as seen, which is negative with y down.
		const double area = first.x * second.y - first.y * second.x;
		if (area == 0.0 || (area > 0.0 && !doubleSided))
			return;

		Triangle triangle;
		// Depth is linear on the screen.
		triangle.Slope = glm::dvec2(first.z * second.y - second.z * first.y, second.z * first.x - first.z * second.x) / area;
		triangle.Depth = points[0].z - triangle.Slope.x * points[0].x - triangle.Slope.y * points[0].y;
		triangle.MaxDepth = static_cast<float>(std::max({ points[0].z, points[1].z, points[2].z }));
		std::ranges::sort(points, [](const glm::dvec3& a, const glm::dvec3& b) { return std::pair(a.y, a.x) < std::pair(b.y, b.x); });
		for (int i = 0; i < 3; i++)
			triangle.Corners[i] = glm::dvec2(points[i]);
		const auto edgeSlope = [&](int from, int to) { return points[to].y > points[from].y ? (points[to].x - points[from].x) / (points[to].y - points[from].y) : 0.0; };
		triangle.EdgeSlopes[0] = edgeSlope(0, 1);
		triangle.EdgeSlopes[1] = edgeSlope(1, 2);
		triangle.EdgeSlopes[2] = edgeSlope(0, 2);
		// Of a triangle with a level edge at the top, the first corner is the left one.
		const glm::dvec2 along = triangle.Corners[2] - triangle.Corners[0], toMiddle = triangle.Corners[1] - triangle.Corners[0];
		triangle.LongEdgeLeft = toMiddle.x * along.y - toMiddle.y * along.x > 0.0;
		triangle.Top = points[0].y;
		triangle.Bottom = points[2].y;
		triangles.push_back(triangle);
		depths.emplace_back(points[0].z, points[1].z, points[2].z);
	}

	void OcclusionBuffer::TrimOutline(std::vector<Triangle>& triangles, const std::vector<glm::dvec3>& depths) const
	{
		// Corners and edges are the same when their positions are: meshes repeat vertices where normals or UVs differ, and equal
		// positions stay equal through the transform.
		Numbering<glm::dvec3, PointHash> points(triangles.size() * 3);
		Numbering<uint64_t, EdgeHash> edges(triangles.size() * 3);
		std::vector<glm::uvec3> corners(triangles.size());
		std::vector<glm::uvec3> sides(triangles.size());
		// Which sides of an edge have a triangle, one bit each. With both, whatever rounding takes from one the other gets.
		std::vector<uint8_t> edgeSides(triangles.size() * 3, 0);
		for (size_t i = 0; i < triangles.size(); i++)
		{
			const Triangle& triangle = triangles[i];
			for (int corner = 0; corner < 3; corner++)
				corners[i][corner] = points.Get(glm::dvec3(triangle.Corners[corner], depths[i][corner]));
			for (int edge = 0; edge < 3; edge++)
			{
				const uint64_t from = corners[i][EdgeCorners[edge][0]], to = corners[i][EdgeCorners[edge][1]];
				sides[i][edge] = edges.Get(std::min(from, to) << 32 | std::max(from, to));
				const bool left = triangle.LongEdgeLeft == (edge == 2);
				edgeSides[sides[i][edge]] |= left ? 1 : 2;
			}
		}
		std::vector<uint8_t> onOutline(points.GetCount(), 0);
		// How much deeper than here the surface around a corner may be where rounding gives a pixel to another triangle.
		std::vector<double> slack(points.GetCount(), 0.0);
		for (size_t i = 0; i < triangles.size(); i++)
		{
			const double range = std::max({ depths[i].x, depths[i].y, depths[i].z }) - std::min({ depths[i].x, depths[i].y, depths[i].z });
			const double change = std::min(range, (std::abs(triangles[i].Slope.x) + std::abs(triangles[i].Slope.y)) * 2.0 * EdgeMargin);
			for (int corner = 0; corner < 3; corner++)
				slack[corners[i][corner]] = std::max(slack[corners[i][corner]], change);
			for (int edge = 0; edge < 3; edge++)
				if (edgeSides[sides[i][edge]] != 3)
					onOutline[corners[i][EdgeCorners[edge][0]]] = onOutline[corners[i][EdgeCorners[edge][1]]] = 1;
		}

		// Tiles at the screen's edge are filled whole, as if the screen went on: no pixel there is ever asked about.
		const glm::uvec2 end = m_Tiles * TileSize;
		for (size_t i = 0; i < triangles.size(); i++)
		{
			Triangle& triangle = triangles[i];
			const double deeper = std::max({ slack[corners[i].x], slack[corners[i].y], slack[corners[i].z] });
			triangle.Depth += deeper;
			triangle.MaxDepth += static_cast<float>(deeper);
			for (int edge = 0; edge < 3; edge++)
			{
				if (edgeSides[sides[i][edge]] == 3)
					continue;
				const double top = triangle.Corners[EdgeCorners[edge][0]].y, bottom = triangle.Corners[EdgeCorners[edge][1]].y;
				if (bottom - top >= LevelEdge)
					triangle.Insets[edge] = EdgeMargin * (1.0 + std::abs(triangle.EdgeSlopes[edge]));
				else if (edge == 0)
					triangle.Top = bottom + EdgeMargin;
				else if (edge == 1)
					triangle.Bottom = top - EdgeMargin;
				else
					triangle.Bottom = triangle.Top; // Flat: covers nothing for certain.
			}
			for (int corner = 0; corner < 3; corner++)
			{
				if (!onOutline[corners[i][corner]])
					continue;
				const glm::dvec2 position = triangle.Corners[corner];
				if (position.x < 0.0 || position.y < 0.0 || position.x >= end.x || position.y >= end.y)
					continue;
				const glm::uvec2 pixel(position);
				if (std::abs(position.x - pixel.x - 0.5) <= EdgeMargin && std::abs(position.y - pixel.y - 0.5) <= EdgeMargin)
					triangle.Excluded[corner] = pixel;
			}
			triangle.FirstRow = FirstCenter(triangle.Top, end.y);
			triangle.EndRow = FirstCenter(triangle.Bottom, end.y);
		}
	}

	void OcclusionBuffer::DrawRow(const Triangle& triangle, uint32_t tileRow)
	{
		const uint32_t width = m_Tiles.x * TileSize;
		const uint32_t top = tileRow * TileSize;
		const glm::dvec2& low = triangle.Corners[0];
		const glm::dvec2& middle = triangle.Corners[1];
		// The pixels each of the eight rows covers, [begin, end).
		uint32_t begins[TileSize] = {};
		uint32_t ends[TileSize] = {};
		uint32_t left = width, right = 0;           // Covered by any row.
		uint32_t innerLeft = 0, innerRight = width; // Covered by every row.
		for (uint32_t row = 0; row < TileSize; row++)
		{
			const double y = top + row + 0.5;
			if (y >= triangle.Top && y < triangle.Bottom)
			{
				const double across = low.x + (y - low.y) * triangle.EdgeSlopes[2];
				const double beside = y < middle.y ? low.x + (y - low.y) * triangle.EdgeSlopes[0] : middle.x + (y - middle.y) * triangle.EdgeSlopes[1];
				double from = std::min(across, beside);
				double to = std::max(across, beside);
				for (int edge = 0; edge < 3; edge++)
				{
					if (triangle.Insets[edge] < 0.0)
						continue;
					// In every row, past the edge's ends too, where the rounding of a corner can still move it.
					const glm::dvec2& corner = triangle.Corners[EdgeCorners[edge][0]];
					const double x = corner.x + (y - corner.y) * triangle.EdgeSlopes[edge];
					if (triangle.LongEdgeLeft == (edge == 2))
						from = std::max(from, x + triangle.Insets[edge]);
					else
						to = std::min(to, x - triangle.Insets[edge]);
				}
				begins[row] = FirstCenter(from, width);
				ends[row] = FirstCenter(to, width);
				for (const glm::uvec2& pixel : triangle.Excluded)
					if (pixel.y == top + row && pixel.x >= begins[row] && pixel.x < ends[row])
					{
						// Rare enough to give up the shorter side with it.
						if (pixel.x - begins[row] < ends[row] - pixel.x)
							begins[row] = pixel.x + 1;
						else
							ends[row] = pixel.x;
					}
			}
			if (begins[row] < ends[row])
			{
				left = std::min(left, begins[row]);
				right = std::max(right, ends[row]);
			}
			innerLeft = std::max(innerLeft, begins[row]);
			innerRight = std::min(innerRight, ends[row]);
		}
		if (left >= right)
			return;

		Tile* tiles = &m_Buffer[static_cast<size_t>(tileRow) * m_Tiles.x];
		// The depth at the tile's corner where the plane is farthest.
		const double rowDepth = triangle.Depth + triangle.Slope.y * (triangle.Slope.y > 0.0 ? top + TileSize : top);
		const double farSide = triangle.Slope.x > 0.0 ? TileSize : 0.0;
		for (uint32_t column = left / TileSize; column <= (right - 1) / TileSize; column++)
		{
			const uint32_t start = column * TileSize;
			const float depth = std::min(triangle.MaxDepth, static_cast<float>(rowDepth + triangle.Slope.x * (start + farSide)));
			if (start >= innerLeft && start + TileSize <= innerRight)
			{
				Cover(tiles[column], FullMask, depth);
				continue;
			}
			uint64_t mask = 0;
			for (uint32_t row = 0; row < TileSize; row++)
			{
				const uint32_t begin = std::clamp(begins[row], start, start + TileSize) - start;
				const uint32_t end = std::clamp(ends[row], start, start + TileSize) - start;
				if (begin < end)
					mask |= static_cast<uint64_t>((1u << end) - (1u << begin)) << (row * TileSize);
			}
			if (mask != 0)
				Cover(tiles[column], mask, depth);
		}
	}

	void OcclusionBuffer::Cover(Tile& tile, uint64_t mask, float depth)
	{
		if (depth >= tile.Far)
			return;
		if (tile.Mask == 0 || ((tile.Mask & ~mask) == 0 && depth <= tile.MaskedFar))
		{
			// Nothing there yet, or all of it is behind.
			tile.Mask = mask;
			tile.MaskedFar = depth;
		}
		else if ((mask & ~tile.Mask) != 0)
		{
			tile.Mask |= mask;
			tile.MaskedFar = std::max(tile.MaskedFar, depth);
		}
		if (tile.Mask == FullMask)
		{
			tile.Far = std::min(tile.Far, tile.MaskedFar);
			tile.Mask = 0;
			tile.MaskedFar = NoDepth;
		}
	}

	ScreenBounds OcclusionBuffer::Project(const AABB& box) const
	{
		ScreenBounds bounds;
		if (!box.IsValid())
			return bounds;
		const glm::dvec3 extent = glm::dvec3(box.Max) - glm::dvec3(box.Min);
		const glm::dvec4 base = m_ViewProjection * glm::dvec4(box.Min, 1.0);
		const glm::dvec4 edges[3] = { m_ViewProjection[0] * extent.x, m_ViewProjection[1] * extent.y, m_ViewProjection[2] * extent.z };
		glm::dvec3 low(std::numeric_limits<double>::infinity());
		glm::dvec3 high(-std::numeric_limits<double>::infinity());
		for (int i = 0; i < 8; i++)
		{
			const glm::dvec4 corner = base + ((i & 1) ? edges[0] : glm::dvec4(0.0)) + ((i & 2) ? edges[1] : glm::dvec4(0.0)) + ((i & 4) ? edges[2] : glm::dvec4(0.0));
			// Written so that NaN fails too.
			if (!(corner.z >= 0.0 && corner.w > 0.0))
				return bounds;
			const glm::dvec3 ndc = glm::dvec3(corner) / corner.w;
			low = glm::min(low, ndc);
			high = glm::max(high, ndc);
		}
		bounds.Min = { static_cast<float>((low.x * 0.5 + 0.5) * m_Size.x), static_cast<float>((0.5 - high.y * 0.5) * m_Size.y) };
		bounds.Max = { static_cast<float>((high.x * 0.5 + 0.5) * m_Size.x), static_cast<float>((0.5 - low.y * 0.5) * m_Size.y) };
		bounds.Depth = static_cast<float>(low.z);
		bounds.IsBounded = std::isfinite(bounds.Min.x) && std::isfinite(bounds.Min.y) && std::isfinite(bounds.Max.x) && std::isfinite(bounds.Max.y) && std::isfinite(bounds.Depth);
		return bounds;
	}

	bool OcclusionBuffer::IsHidden(const ScreenBounds& bounds) const
	{
		if (!bounds.IsBounded || m_Buffer.empty())
			return false;
		const glm::vec2 low = bounds.Min - PixelMargin;
		const glm::vec2 high = bounds.Max + PixelMargin;
		if (high.x < 0.0f || high.y < 0.0f || low.x >= static_cast<float>(m_Size.x) || low.y >= static_cast<float>(m_Size.y))
			return true;
		const glm::uvec2 first(glm::max(low, glm::vec2(0.0f)));
		const glm::uvec2 last(glm::min(high, glm::vec2(m_Size) - 1.0f));
		const float depth = bounds.Depth - DepthMargin;
		for (uint32_t row = first.y / TileSize; row <= last.y / TileSize; row++)
		{
			const Tile* tiles = &m_Buffer[static_cast<size_t>(row) * m_Tiles.x];
			for (uint32_t column = first.x / TileSize; column <= last.x / TileSize; column++)
			{
				const Tile& tile = tiles[column];
				if (depth > tile.Far)
					continue;
				if (depth <= tile.MaskedFar)
					return false;
				// Only the part of the tile inside the rectangle has to be covered.
				const uint32_t x0 = std::max(first.x, column * TileSize) % TileSize;
				const uint32_t x1 = std::min(last.x, column * TileSize + TileSize - 1) % TileSize;
				const uint32_t y0 = std::max(first.y, row * TileSize) % TileSize;
				const uint32_t y1 = std::min(last.y, row * TileSize + TileSize - 1) % TileSize;
				const uint64_t line = (2u << x1) - (1u << x0);
				for (uint32_t y = y0; y <= y1; y++)
					if ((line << (y * TileSize)) & ~tile.Mask)
						return false;
			}
		}
		return true;
	}

	float OcclusionBuffer::GetScreenShare(const ScreenBounds& bounds) const
	{
		if (!bounds.IsBounded)
			return 1.0f;
		const glm::vec2 size = glm::max(glm::min(bounds.Max, glm::vec2(m_Size)) - glm::max(bounds.Min, glm::vec2(0.0f)), glm::vec2(0.0f));
		return size.x * size.y / (static_cast<float>(m_Size.x) * static_cast<float>(m_Size.y));
	}

}
