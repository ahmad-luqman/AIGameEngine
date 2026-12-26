#pragma once

#include "Suevite/Asset/MeshSource.h"
#include "Suevite/Renderer/OcclusionBuffer.h"
#include "Suevite/Renderer/RenderMath.h"
#include "Suevite/Scene/Entity.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace Suevite {

	class Scene;

	// One mesh of an entity as this frame draws it: a MeshComponent's, or one node of an Animator's model.
	struct SceneMesh
	{
		static constexpr uint32_t NoPalette = UINT32_MAX;

		Entity Owner;
		uint32_t Source = 0; // SceneMeshes::GetSources
		uint32_t MeshIndex = 0;
		glm::mat4 Model = glm::mat4(1.0f);
		bool CastShadows = true;
		float LODDistance = 0.0f;
		uint32_t Palette = NoPalette; // SceneMeshes::GetPalettes
		// The weights shown, one per target of the mesh.
		std::span<const float> MorphWeights;
		// The node's index (an Animator's) or the mesh's (a MeshComponent's, whose Node is null).
		uint32_t MorphKey = 0;
		const MeshNode* Node = nullptr;
		// Its submeshes' entries in SceneMeshes::GetSubmeshes, in MeshData::Submeshes order.
		uint32_t FirstSubmesh = 0;
	};

	struct SubmeshVisibility
	{
		AABB WorldBounds;
		ScreenBounds Screen;  // Set by TestOcclusion for what is in view.
		bool InView = false;  // In the frustum.
		bool Visible = false; // In the frustum, and not hidden behind occluders.
	};

	// The triangles a submesh draws at its distance from the camera: full detail or one of its LODs.
	struct MeshRange
	{
		uint32_t BaseIndex = 0;
		uint32_t IndexCount = 0;
	};
	MeshRange SelectMeshRange(const Submesh& submesh, const AABB& worldBounds, const glm::vec3& cameraPosition, float lodDistance);

	struct OcclusionStatistics
	{
		uint32_t Occluders = 0;
		uint32_t Triangles = 0; // Drawn into the occlusion buffer, back faces included.
		uint32_t Occluded = 0;  // Submeshes in the frustum but hidden.
	};

	// Collects the meshes a scene draws and finds out which of their submeshes a camera can see, without a GPU. Entries are
	// valid until the scene changes or the next Gather.
	class SceneMeshes
	{
	public:
		// Triangles drawn into the occlusion buffer at most. Twice as many hide no more in the world benchmark,
		// and half as many leave a tenth of it uncovered.
		static constexpr uint32_t MaxOccluderTriangles = 16384;
		// The share of the screen an occluder's bounds cover at least: smaller ones hide too little to pay for themselves.
		static constexpr float MinOccluderShare = 0.003f;

		// `placeholder` stands in for models still loading when `async` is set; otherwise loads block.
		void Gather(Scene& scene, bool async, const Ref<MeshSource>& placeholder);

		// Computes world bounds and InView (and Visible, equal to it until TestOcclusion). False when a job failed.
		bool TestFrustum(const Frustum& frustum);

		// Whether every pixel of a mesh's material is opaque, so that it can hide things; then whether it is double-sided.
		using OpaqueQuery = std::function<std::optional<bool>(const SceneMesh& mesh, const Submesh& submesh)>;
		// Draws the largest opaque meshes in view into the buffer, which the caller has begun for this view, and clears Visible
		// for what they hide. Skinned and morphed meshes hide nothing. False when a job failed.
		bool TestOcclusion(OcclusionBuffer& buffer, const glm::vec3& cameraPosition, const OpaqueQuery& queryOpaque, OcclusionStatistics& statistics);

		const std::vector<Ref<MeshSource>>& GetSources() const { return m_Sources; }
		const std::vector<Ref<const std::vector<glm::mat4>>>& GetPalettes() const { return m_Palettes; }
		const std::vector<SceneMesh>& GetMeshes() const { return m_Meshes; }
		const std::vector<SubmeshVisibility>& GetSubmeshes() const { return m_Submeshes; }
		// Bounds of every visible submesh.
		AABB GetVisibleBounds() const;

		// Calls function(begin, end) for ranges of GetMeshes on the job system. False when a job failed.
		bool ForEachRange(const std::function<void(uint32_t, uint32_t)>& function) const;

	private:
		void Add(SceneMesh mesh);
		// Where the submeshes of the meshes before `endMesh` end.
		uint32_t GetSubmeshEnd(uint32_t endMesh) const;

		std::vector<Ref<MeshSource>> m_Sources;
		std::vector<Ref<const std::vector<glm::mat4>>> m_Palettes;
		std::vector<SceneMesh> m_Meshes;
		std::vector<SubmeshVisibility> m_Submeshes;
	};

}
