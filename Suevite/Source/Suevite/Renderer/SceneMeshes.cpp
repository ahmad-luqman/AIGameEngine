#include "Suevite/Renderer/SceneMeshes.h"

#include "Suevite/Animation/AnimatedModel.h"
#include "Suevite/Animation/AnimationPose.h"
#include "Suevite/Asset/AssetManager.h"
#include "Suevite/Asset/MeshOptimizer.h"
#include "Suevite/Core/JobSystem.h"
#include "Suevite/Core/Profiler.h"
#include "Suevite/Scene/Components.h"
#include "Suevite/Scene/Scene.h"

#include <algorithm>
#include <functional>
#include <string>
#include <unordered_map>

namespace Suevite {

	MeshRange SelectMeshRange(const Submesh& submesh, const AABB& worldBounds, const glm::vec3& cameraPosition, float lodDistance)
	{
		if (lodDistance > 0)
			if (const auto level = MeshOptimizer::SelectLOD(submesh, glm::length(worldBounds.GetCenter() - cameraPosition), lodDistance); level > 0)
				return { submesh.LODs[level - 1].BaseIndex, submesh.LODs[level - 1].IndexCount };
		return { submesh.BaseIndex, submesh.IndexCount };
	}

	void SceneMeshes::Add(SceneMesh mesh)
	{
		const MeshSource& source = *m_Sources[mesh.Source];
		if (mesh.MeshIndex >= source.Meshes.size())
			return;
		mesh.FirstSubmesh = static_cast<uint32_t>(m_Submeshes.size());
		m_Submeshes.resize(m_Submeshes.size() + source.Meshes[mesh.MeshIndex].Submeshes.size());
		m_Meshes.push_back(mesh);
	}

	void SceneMeshes::Gather(Scene& scene, bool async, const Ref<MeshSource>& placeholder)
	{
		SV_PROFILE_SCOPE("Gather meshes");
		m_Sources.clear();
		m_Palettes.clear();
		m_Meshes.clear();
		m_Submeshes.clear();

		std::unordered_map<const MeshSource*, uint32_t> sourceIndices;
		const auto addSource = [&](const Ref<MeshSource>& source) {
			const auto [entry, first] = sourceIndices.try_emplace(source.get(), static_cast<uint32_t>(m_Sources.size()));
			if (first)
				m_Sources.push_back(source);
			return entry->second;
		};
		// Asset keys resolve once per frame, including the decision for the placeholder. Keeping this local lets a reload or a
		// completed streaming request take effect next frame.
		struct FrameSource
		{
			uint32_t Index = UINT32_MAX; // None: it failed to load, or is not to be shown yet.
			bool Placeholder = false;
		};
		std::unordered_map<std::string, FrameSource> frameSources;
		const auto statics = scene.GetAllEntitiesWith<MeshComponent>();
		m_Meshes.reserve(statics.size());
		m_Submeshes.reserve(statics.size());
		for (const entt::entity handle : statics)
		{
			Entity entity(handle, &scene);
			const auto& component = entity.GetComponent<MeshComponent>();
			const auto [entry, first] = frameSources.try_emplace(component.Mesh);
			if (first)
			{
				Ref<MeshSource> source = async ? AssetManager::RequestMesh(component.Mesh) : AssetManager::GetMesh(component.Mesh);
				entry->second.Placeholder = !source && async && AssetManager::IsLoading(component.Mesh);
				if (entry->second.Placeholder)
					source = placeholder;
				if (source)
					entry->second.Index = addSource(source);
			}
			if (entry->second.Index == UINT32_MAX)
				continue;
			SceneMesh mesh;
			mesh.Owner = entity;
			mesh.Source = entry->second.Index;
			mesh.MeshIndex = entry->second.Placeholder ? 0 : component.MeshIndex;
			mesh.Model = scene.GetWorldTransform(entity);
			mesh.CastShadows = component.CastShadows;
			mesh.LODDistance = component.LODDistance;
			mesh.MorphKey = mesh.MeshIndex;
			// Static meshes draw their mesh's default weights.
			if (const MeshSource& source = *m_Sources[mesh.Source]; mesh.MeshIndex < source.Meshes.size())
				mesh.MorphWeights = source.Meshes[mesh.MeshIndex].MorphWeights;
			Add(mesh);
		}
		for (const entt::entity handle : scene.GetAllEntitiesWith<AnimatorComponent>())
		{
			Entity entity(handle, &scene);
			const auto& component = entity.GetComponent<AnimatorComponent>();
			std::unordered_map<int32_t, uint32_t> skins;
			ForEachAnimatedMesh(entity, [&](const Ref<MeshSource>& source, const MeshNode& node, const glm::mat4& model, const std::vector<glm::mat4>& palette, std::span<const float> morphWeights) {
				SceneMesh mesh;
				mesh.Owner = entity;
				mesh.Source = addSource(source);
				mesh.MeshIndex = static_cast<uint32_t>(node.MeshIndex);
				mesh.Model = model;
				mesh.CastShadows = component.CastShadows;
				if (!palette.empty())
				{
					// The palette lives as long as this visit; nodes of a skin share one.
					const auto [skin, first] = skins.try_emplace(node.SkinIndex, static_cast<uint32_t>(m_Palettes.size()));
					if (first)
						m_Palettes.push_back(CreateRef<const std::vector<glm::mat4>>(palette));
					mesh.Palette = skin->second;
				}
				mesh.MorphWeights = morphWeights;
				mesh.MorphKey = static_cast<uint32_t>(&node - source->Nodes.data());
				mesh.Node = &node;
				Add(mesh);
			});
		}
	}

	bool SceneMeshes::ForEachRange(const std::function<void(uint32_t, uint32_t)>& function) const
	{
		return JobSystem::Get().ParallelFor(static_cast<uint32_t>(m_Meshes.size()), 256, function);
	}

	uint32_t SceneMeshes::GetSubmeshEnd(uint32_t endMesh) const
	{
		return endMesh < m_Meshes.size() ? m_Meshes[endMesh].FirstSubmesh : static_cast<uint32_t>(m_Submeshes.size());
	}

	bool SceneMeshes::TestFrustum(const Frustum& frustum)
	{
		SV_PROFILE_SCOPE("Frustum culling");
		return ForEachRange([&](uint32_t begin, uint32_t end) {
			for (uint32_t i = begin; i < end; i++)
			{
				const SceneMesh& mesh = m_Meshes[i];
				const MeshSource& source = *m_Sources[mesh.Source];
				SubmeshVisibility* visibility = &m_Submeshes[mesh.FirstSubmesh];
				for (const uint32_t index : source.Meshes[mesh.MeshIndex].Submeshes)
				{
					const Submesh& submesh = source.Submeshes[index];
					const bool skinned = mesh.Palette != SceneMesh::NoPalette;
					AABB bounds = skinned ? CachedSkinBounds(source, submesh, *m_Palettes[mesh.Palette], mesh.MorphWeights) : submesh.Bounds;
					if (const AABB morph = skinned ? AABB() : MorphDisplacementBounds(submesh, mesh.MorphWeights); morph.IsValid() && bounds.IsValid())
					{
						bounds.Min += morph.Min;
						bounds.Max += morph.Max;
					}
					visibility->WorldBounds = bounds.Transformed(mesh.Model);
					visibility->InView = visibility->Visible = frustum.Intersects(visibility->WorldBounds);
					visibility++;
				}
			}
		});
	}

	bool SceneMeshes::TestOcclusion(OcclusionBuffer& buffer, const glm::vec3& cameraPosition, const OpaqueQuery& queryOpaque, OcclusionStatistics& statistics)
	{
		SV_PROFILE_SCOPE("Occlusion culling");
		statistics = {};
		if (!ForEachRange([&](uint32_t begin, uint32_t end) {
				const uint32_t last = GetSubmeshEnd(end);
				for (uint32_t submesh = m_Meshes[begin].FirstSubmesh; submesh < last; submesh++)
					if (m_Submeshes[submesh].InView)
						m_Submeshes[submesh].Screen = buffer.Project(m_Submeshes[submesh].WorldBounds);
			}))
			return false;

		struct Candidate
		{
			float Share;
			uint32_t Mesh;
			uint32_t Submesh; // Within the mesh.
		};
		std::vector<Candidate> candidates;
		for (uint32_t i = 0; i < m_Meshes.size(); i++)
		{
			const SceneMesh& mesh = m_Meshes[i];
			const auto& submeshes = m_Sources[mesh.Source]->Meshes[mesh.MeshIndex].Submeshes;
			for (uint32_t slot = 0; slot < submeshes.size(); slot++)
			{
				const SubmeshVisibility& visibility = m_Submeshes[mesh.FirstSubmesh + slot];
				if (!visibility.InView || mesh.Palette != SceneMesh::NoPalette || m_Sources[mesh.Source]->Submeshes[submeshes[slot]].MorphTargetCount > 0)
					continue;
				if (const float share = buffer.GetScreenShare(visibility.Screen); share >= MinOccluderShare)
					candidates.push_back({ share, i, slot });
			}
		}
		// The largest first, in scene order among equals.
		std::ranges::stable_sort(candidates, std::ranges::greater(), &Candidate::Share);

		struct Chosen
		{
			float Depth;
			Occluder Draw;
		};
		std::vector<Chosen> chosen;
		for (const Candidate& candidate : candidates)
		{
			const SceneMesh& mesh = m_Meshes[candidate.Mesh];
			const MeshSource& source = *m_Sources[mesh.Source];
			const Submesh& submesh = source.Submeshes[source.Meshes[mesh.MeshIndex].Submeshes[candidate.Submesh]];
			const SubmeshVisibility& visibility = m_Submeshes[mesh.FirstSubmesh + candidate.Submesh];
			const MeshRange range = SelectMeshRange(submesh, visibility.WorldBounds, cameraPosition, mesh.LODDistance);
			if (statistics.Triangles + range.IndexCount / 3 > MaxOccluderTriangles)
				continue;
			const std::optional<bool> doubleSided = queryOpaque(mesh, submesh);
			if (!doubleSided)
				continue;
			statistics.Triangles += range.IndexCount / 3;
			chosen.push_back({ visibility.Screen.IsBounded ? visibility.Screen.Depth : 0.0f,
							   { std::span(source.Vertices).subspan(submesh.BaseVertex, submesh.VertexCount), std::span(source.Indices).subspan(range.BaseIndex, range.IndexCount), mesh.Model, *doubleSided } });
		}
		statistics.Occluders = static_cast<uint32_t>(chosen.size());
		if (chosen.empty())
			return true;
		std::ranges::stable_sort(chosen, {}, &Chosen::Depth);
		std::vector<Occluder> occluders;
		occluders.reserve(chosen.size());
		for (const Chosen& occluder : chosen)
			occluders.push_back(occluder.Draw);
		buffer.Rasterize(occluders);

		if (!ForEachRange([&](uint32_t begin, uint32_t end) {
				const uint32_t last = GetSubmeshEnd(end);
				for (uint32_t submesh = m_Meshes[begin].FirstSubmesh; submesh < last; submesh++)
					m_Submeshes[submesh].Visible = m_Submeshes[submesh].InView && !buffer.IsHidden(m_Submeshes[submesh].Screen);
			}))
			return false;
		statistics.Occluded = static_cast<uint32_t>(std::ranges::count_if(m_Submeshes, [](const SubmeshVisibility& visibility) { return visibility.InView && !visibility.Visible; }));
		return true;
	}

	AABB SceneMeshes::GetVisibleBounds() const
	{
		AABB bounds;
		for (const SubmeshVisibility& visibility : m_Submeshes)
			if (visibility.Visible)
				bounds.Expand(visibility.WorldBounds);
		return bounds;
	}

}
