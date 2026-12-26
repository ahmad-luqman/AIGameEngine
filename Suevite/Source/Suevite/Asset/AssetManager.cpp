#include "Suevite/Asset/AssetManager.h"

#include "Suevite/Animation/AnimationGraph.h"
#include "Suevite/Animation/AnimationJointMap.h"
#include "Suevite/Animation/AnimationMask.h"
#include "Suevite/Asset/AssetKey.h"
#include "Suevite/Asset/AssetRegistry.h"
#include "Suevite/Asset/MaterialAsset.h"
#include "Suevite/Asset/MeshImporter.h"
#include "Suevite/Core/Assert.h"
#include "Suevite/Core/FileSystem.h"
#include "Suevite/Core/JobSystem.h"
#include "Suevite/Core/JsonUtils.h"
#include "Suevite/Core/Log.h"
#include "Suevite/Core/MemoryTracker.h"
#include "Suevite/Core/Profiler.h"
#include "Suevite/Project/Project.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace Suevite {

	namespace {

		void CheckProject();

		template<typename T>
		struct LoadResult
		{
			Ref<T> Asset;
			std::string Error;
			// The other files a model reads (MeshSource::ExternalFiles), kept for a failed load too.
			std::vector<std::string> Dependencies;
		};

		template<typename T>
		struct CacheEntry : LoadResult<T>
		{
			JobHandle Job;
			// A deferred image starts only after this parent's completion fence.
			JobHandle ParentJob;
			Ref<const LoadResult<T>> Pending;
			// Prepared work stays on the main thread until its dependency is ready to schedule.
			std::function<void()> Work;
			// Other paths reported during import; dependencies are unknown until the load finishes.
			std::unordered_set<std::string> Changed;
			// The mark of the last request (AssetManager::MarkRequests).
			uint64_t Requested = 0;
		};

		uint64_t s_RequestMark = 0;

		std::unordered_map<std::string, CacheEntry<MeshSource>> s_Meshes;
		std::unordered_map<std::string, CacheEntry<TextureSource>> s_Textures;
		std::unordered_map<std::string, CacheEntry<const AnimationGraph>> s_Graphs;
		std::unordered_map<std::string, CacheEntry<const AnimationMask>> s_Masks;
		std::unordered_map<std::string, CacheEntry<const AnimationJointMap>> s_JointMaps;
		// Material files and imported "<model>#material/<n>" materials (the latter alias their published model).
		std::unordered_map<std::string, CacheEntry<const MaterialData>> s_Materials;

		std::string Extension(const std::string& path)
		{
			return FileSystem::GetLowercaseExtension(FileSystem::PathFromUtf8(path));
		}

		Ref<MeshSource> LoadMesh(const std::string& key, const std::filesystem::path& path, const std::filesystem::path& root, std::vector<std::string>& outDependencies, std::string& outError)
		{
			if (Primitives::IsBuiltinKey(key))
			{
				Ref<MeshSource> mesh = Primitives::CreateFromKey(key);
				if (!mesh)
					outError = "unknown built-in mesh '" + key + "' (valid: builtin://Cube, Sphere, Plane, Cylinder, Capsule)";
				return mesh;
			}
			if (!AssetManager::IsMeshFile(key))
			{
				outError = "'" + key + "' is not a supported mesh file (.gltf, .glb)";
				return nullptr;
			}
			return MeshImporter::LoadGltf(path, key, root, outDependencies, outError);
		}

		Ref<TextureSource> LoadTexture(const std::string& key, const std::filesystem::path& path, const Ref<MeshSource>& mesh, const std::string& meshError, std::string& outError)
		{
			if (key.find(EmbeddedImageMarker) != std::string::npos)
			{
				const std::string meshKey(GetAssetSource(key));
				const auto parsed = ParseSubAssetIndex(key, EmbeddedImageMarker);
				if (!parsed)
				{
					outError = "invalid embedded image key '" + key + "'";
					return nullptr;
				}
				const uint32_t index = *parsed;
				if (!mesh)
				{
					outError = "cannot load '" + meshKey + "' for embedded image: " + (meshError.empty() ? "mesh unavailable" : meshError);
					return nullptr;
				}
				if (index >= mesh->EmbeddedImages.size() || mesh->EmbeddedImages[index].empty())
				{
					outError = "'" + meshKey + "' has no embedded image " + std::to_string(index);
					return nullptr;
				}
				Ref<TextureSource> texture = TextureSource::LoadFromMemory(mesh->EmbeddedImages[index].data(), mesh->EmbeddedImages[index].size(), outError);
				if (!texture)
					outError = key + ": " + outError;
				return texture;
			}
			return TextureSource::LoadFromFile(path, outError);
		}

		Ref<const MaterialData> LoadMaterialFile(const std::string& key, std::string& outError)
		{
			std::string readError;
			const auto text = FileSystem::ReadTextFile(Project::ResolvePath(key), &readError);
			if (!text)
			{
				outError = "cannot read material '" + key + "' (" + readError + ")";
				return nullptr;
			}
			std::vector<std::string> warnings;
			auto material = MaterialAsset::FromText(*text, outError, &warnings);
			if (!material)
				return nullptr;
			for (const auto& warning : warnings)
				SV_CORE_WARN("Material '{}': {}", key, warning);
			material->Name = FileSystem::PathToUtf8(FileSystem::PathFromUtf8(key).stem());
			return CreateRef<const MaterialData>(std::move(*material));
		}

		Ref<const MaterialData> ResolveMaterial(const std::string& key, bool wait)
		{
			CheckProject();
			if (key.empty())
				return nullptr;
			if (auto it = s_Materials.find(key); it != s_Materials.end())
			{
				it->second.Requested = s_RequestMark;
				return it->second.Asset;
			}
			CacheEntry<const MaterialData> entry;
			if (AssetRegistry::IsUnresolvedKey(key))
				entry.Error = Project::GetActive()->GetAssets().DescribeUnresolved(key);
			else if (!MaterialAsset::IsMaterialKey(key))
				entry.Error = "'" + key + "' is not a material (a .bmaterial file or <.gltf/.glb model>#material/<n>)";
			else if (const auto index = ParseSubAssetIndex(key, ImportedMaterialMarker); !index)
				entry.Asset = LoadMaterialFile(key, entry.Error);
			else
			{
				const std::string meshKey(GetAssetSource(key));
				const Ref<MeshSource> mesh = wait ? AssetManager::GetMesh(meshKey) : AssetManager::RequestMesh(meshKey);
				// Nothing is cached while the model streams in: the published model resolves the next request.
				if (!mesh && AssetManager::IsLoading(meshKey))
					return nullptr;
				if (!mesh)
					entry.Error = "cannot load '" + meshKey + "' for its material: " + AssetManager::GetError(meshKey);
				else if (*index >= mesh->GetImportedMaterialCount())
					entry.Error = fmt::format("'{}' has no material {} (it has {})", meshKey, *index, mesh->GetImportedMaterialCount());
				else
					entry.Asset = Ref<const MaterialData>(mesh, &mesh->Materials[*index]);
			}
			if (!entry.Asset)
				SV_CORE_ERROR("Material '{}': {}", key, entry.Error);
			entry.Requested = s_RequestMark;
			return s_Materials.emplace(key, std::move(entry)).first->second.Asset;
		}

		// A JSON asset (an animation graph, mask or joint map: T::FromText), read through FileSystem so a mounted archive serves it.
		template<typename T>
		Ref<const T> LoadJsonAsset(const std::string& key, const char* kind, std::string& outError)
		{
			std::string readError;
			const auto text = FileSystem::ReadTextFile(Project::ResolvePath(key), &readError);
			if (!text)
			{
				// GetError's other readers (inspector warnings, Lua errors) show this without the log line's prefix, so it names
				// the file itself.
				outError = fmt::format("cannot read animation {} '{}' ({})", kind, key, readError);
				return nullptr;
			}
			auto asset = T::FromText(*text, outError);
			return asset ? CreateRef<const T>(std::move(*asset)) : nullptr;
		}

		// The cached JSON asset of `key`, loaded (and a failure logged) once.
		template<typename T>
		Ref<const T> GetJsonAsset(std::unordered_map<std::string, CacheEntry<const T>>& cache, const std::string& key, const char* kind)
		{
			CheckProject();
			if (key.empty())
				return nullptr;
			if (auto it = cache.find(key); it != cache.end())
			{
				it->second.Requested = s_RequestMark;
				return it->second.Asset;
			}
			CacheEntry<const T> entry;
			entry.Requested = s_RequestMark;
			entry.Asset = LoadJsonAsset<T>(key, kind, entry.Error);
			if (!entry.Asset)
				SV_CORE_ERROR("Animation {} '{}': {}", kind, key, entry.Error);
			return cache.emplace(key, std::move(entry)).first->second.Asset;
		}

	}

	Ref<const AnimationMask> AssetManager::GetAnimationMask(const std::string& key)
	{
		return GetJsonAsset(s_Masks, key, "mask");
	}

	Ref<const AnimationJointMap> AssetManager::GetAnimationJointMap(const std::string& key)
	{
		return GetJsonAsset(s_JointMaps, key, "joint map");
	}

	Ref<const AnimationGraph> AssetManager::GetAnimationGraph(const std::string& key)
	{
		return GetJsonAsset(s_Graphs, key, "graph");
	}

	Ref<const MaterialData> AssetManager::RequestMaterial(const std::string& key)
	{
		return ResolveMaterial(key, false);
	}

	Ref<const MaterialData> AssetManager::GetMaterial(const std::string& key)
	{
		return ResolveMaterial(key, true);
	}

	namespace {
		template<typename T>
		void FailScheduling(CacheEntry<T>& entry, std::string error)
		{
			entry.Work = {};
			entry.Pending.reset();
			entry.ParentJob = {};
			entry.Job = {};
			entry.Error = std::move(error);
			SV_CORE_ERROR("AssetManager scheduling failed: {}", entry.Error);
		}

		template<typename T>
		void Start(const std::string& key, CacheEntry<T>& entry)
		{
			if (!entry.Work)
				return;
			// Scheduling never waits; blocking callers join their parent before looking up the entry.
			if (!entry.ParentJob.IsComplete())
				return;
			std::string schedulingError;
			try
			{
				entry.Job = JobSystem::Get().Submit(std::move(entry.Work));
				if (!entry.Job)
					schedulingError = "'" + key + "': asset load not scheduled";
			}
			catch (const std::exception& error)
			{
				FailScheduling(entry, "'" + key + "': scheduling exception: " + error.what());
				return;
			}
			catch (...)
			{
				FailScheduling(entry, "'" + key + "': unknown scheduling exception");
				return;
			}
			entry.Work = {};
			if (!schedulingError.empty())
				FailScheduling(entry, std::move(schedulingError));
		}

		template<typename T, typename F>
		void Prepare(const std::string& key, CacheEntry<T>& entry, const F& load)
		{
			try
			{
				auto result = CreateRef<LoadResult<T>>();
				entry.Pending = result;
				entry.Work = [key, result, load] {
					try
					{
						load(*result);
						if (result->Asset)
						{
							result->Asset->Key = key;
							result->Asset->UpdateMemoryUsage();
						}
					}
					catch (const std::exception& error)
					{
						result->Asset.reset();
						result->Error = "'" + key + "': worker exception: " + error.what();
					}
					catch (...)
					{
						result->Asset.reset();
						result->Error = "'" + key + "': unknown worker exception";
					}
					// Persistent hosts may publish later; one-shot hosts can exit without publishing.
					if (!result->Asset && result->Error.empty())
						result->Error = "'" + key + "': load produced no asset";
					if (!result->Asset && result.use_count() > 1)
						SV_CORE_ERROR("AssetManager '{}': {}", key, result->Error);
				};
				Start(key, entry);
			}
			catch (const std::exception& error)
			{
				FailScheduling(entry, "'" + key + "': preparing load exception: " + error.what());
			}
			catch (...)
			{
				FailScheduling(entry, "'" + key + "': unknown preparing load exception");
			}
		}

		template<typename T>
		void Publish(const std::string& key, CacheEntry<T>& entry)
		{
			Start(key, entry);
			if (!entry.Pending || entry.Work || !entry.Job.IsComplete())
				return;
			auto result = std::move(entry.Pending);
			// Dependency jobs may still read the completed result; publication must not move or write it.
			static_cast<LoadResult<T>&>(entry) = *result;
			if (entry.Job && !entry.Job.Succeeded())
			{
				entry.Asset.reset();
				if (entry.Error.empty())
					entry.Error = "'" + key + "': asset job failed (see job diagnostic)";
			}
			if (!entry.Asset && entry.Error.empty())
				entry.Error = "'" + key + "': load produced no asset";
			entry.Job = {};
			entry.ParentJob = {};
		}

		// Returns a changed dependency instead of exposing a result that needs another import.
		std::string PublishMesh(const std::string& key, CacheEntry<MeshSource>& entry)
		{
			if (entry.Pending)
			{
				if (!entry.Job.IsComplete())
					return {};
				for (const auto& file : entry.Pending->Dependencies)
					if (entry.Changed.contains(file))
						return file;
				entry.Changed.clear();
			}
			Publish(key, entry);
			return {};
		}

		void RetryMesh(const std::string& key, const std::string& dependency)
		{
			SV_CORE_INFO("AssetManager '{}': '{}' changed while loading; retrying", key, dependency);
			// Preserve requested children on automatic retry. Explicit Reload discards their entries.
			std::vector<std::string> images;
			for (const auto& [imageKey, entry] : s_Textures)
				if (AssetManager::GetSourceFile(imageKey) == key)
					images.push_back(imageKey);
			AssetManager::Reload(key);
			AssetManager::RequestMesh(key);
			for (const auto& image : images)
				AssetManager::RequestTexture(image);
		}

		// Project changes discard all project-dependent entries: workers own their paths and results.
		void CheckProject()
		{
			SV_CORE_ASSERT(!JobSystem::Get().IsInJob(), "Asset cache APIs belong to the main thread");
			static std::weak_ptr<Project> s_Project;
			static std::filesystem::path s_Root;
			const auto& project = Project::GetActive();
			const auto root = Project::ResolvePath("");
			if (s_Project.lock() != project || s_Root != root)
			{
				// Completed built-ins have no project dependency and stay useful across project switches.
				std::erase_if(s_Meshes, [](const auto& entry) { return entry.second.Pending || !Primitives::IsBuiltinKey(entry.first); });
				s_Textures.clear();
				s_Graphs.clear();
				s_Masks.clear();
				s_JointMaps.clear();
				s_Materials.clear();
				s_Project = project;
				s_Root = root;
			}
		}
	}

	Ref<MeshSource> AssetManager::RequestMesh(const std::string& key)
	{
		CheckProject();
		if (key.empty())
			return nullptr;
		auto [it, inserted] = s_Meshes.try_emplace(key);
		auto& entry = it->second;
		entry.Requested = s_RequestMark;
		if (inserted)
		{
			const auto path = Project::ResolvePath(key);
			const auto root = Project::GetActive() ? Project::GetActive()->GetDirectory() : path.parent_path();
			Prepare(key, entry, [key, path, root](LoadResult<MeshSource>& result) {
				result.Asset = LoadMesh(key, path, root, result.Dependencies, result.Error);
			});
		}
		// Request calls never publish merely because a worker has finished.
		return entry.Asset;
	}

	Ref<MeshSource> AssetManager::GetMesh(const std::string& key)
	{
		RequestMesh(key);
		for (;;)
		{
			auto it = s_Meshes.find(key);
			if (it == s_Meshes.end())
				return nullptr;
			if (!it->second.Pending)
				return it->second.Asset;
			// Wait may execute jobs. Retain only the fence across it, then validate a fresh lookup.
			const auto job = it->second.Job;
			JobSystem::Get().Wait(job);
			it = s_Meshes.find(key);
			if (it == s_Meshes.end())
				return nullptr;
			const auto dependency = PublishMesh(key, it->second);
			if (!dependency.empty())
				RetryMesh(key, dependency);
		}
	}

	Ref<MeshSource> AssetManager::FindLoadedMesh(const std::string& key)
	{
		CheckProject();
		const auto it = s_Meshes.find(key);
		return it != s_Meshes.end() ? it->second.Asset : nullptr;
	}

	Ref<TextureSource> AssetManager::RequestTexture(const std::string& key)
	{
		CheckProject();
		if (key.empty())
			return nullptr;
		if (auto existing = s_Textures.find(key); existing != s_Textures.end())
		{
			existing->second.Requested = s_RequestMark;
			return existing->second.Asset;
		}
		Ref<MeshSource> mesh;
		Ref<const LoadResult<MeshSource>> parentResult;
		JobHandle parentJob;
		std::string parentError;
		if (key.find(EmbeddedImageMarker) != std::string::npos)
		{
			const std::string meshKey(GetAssetSource(key));
			mesh = RequestMesh(meshKey);
			if (auto parent = s_Meshes.find(meshKey); parent != s_Meshes.end())
			{
				parentResult = parent->second.Pending;
				parentJob = parent->second.Job;
				parentError = parent->second.Error;
			}
		}
		auto [it, inserted] = s_Textures.try_emplace(key);
		auto& entry = it->second;
		entry.Requested = s_RequestMark;
		if (inserted)
		{
			const auto path = Project::ResolvePath(key);
			entry.ParentJob = std::move(parentJob);
			Prepare(key, entry, [key, path, mesh, parentResult, parentError](LoadResult<TextureSource>& result) {
				SV_PROFILE_SCOPE("Decode texture");
				const auto parent = parentResult ? parentResult->Asset : mesh;
				const auto& error = parentResult ? parentResult->Error : parentError;
				result.Asset = LoadTexture(key, path, parent, error, result.Error);
			});
		}
		return entry.Asset;
	}

	Ref<TextureSource> AssetManager::GetTexture(const std::string& key)
	{
		// Joining the parent can retry it and recreate this image entry; do so before looking it up.
		if (key.find(EmbeddedImageMarker) != std::string::npos)
			GetMesh(GetSourceFile(key));
		RequestTexture(key);
		auto it = s_Textures.find(key);
		if (it == s_Textures.end())
			return nullptr;
		if (it->second.Pending)
		{
			Start(key, it->second);
			const auto job = it->second.Job;
			JobSystem::Get().Wait(job);
			it = s_Textures.find(key);
			if (it == s_Textures.end())
				return nullptr;
			Publish(key, it->second);
		}
		return it->second.Asset;
	}

	bool AssetManager::IsLoading(const std::string& key)
	{
		CheckProject();
		if (auto it = s_Meshes.find(key); it != s_Meshes.end() && it->second.Pending)
			return true;
		if (auto it = s_Textures.find(key); it != s_Textures.end() && it->second.Pending)
			return true;
		return false;
	}

	void AssetManager::PublishCompleted()
	{
		SV_PROFILE_SCOPE("Publish assets");
		CheckProject();
		std::vector<std::pair<std::string, std::string>> retry;
		for (auto& [key, entry] : s_Meshes)
		{
			const auto dependency = PublishMesh(key, entry);
			if (!dependency.empty())
				retry.emplace_back(key, dependency);
		}
		// Retry after traversal, since replacing entries can invalidate map iterators.
		for (const auto& [key, dependency] : retry)
			RetryMesh(key, dependency);
		for (auto& [key, entry] : s_Textures)
		{
			// Loading, retried and late-completing parents must be validated before exposing their images.
			if (const auto parent = s_Meshes.find(GetSourceFile(key)); parent != s_Meshes.end() && parent->second.Pending)
				continue;
			Publish(key, entry);
		}
	}

	void AssetManager::WaitForLoads()
	{
		// Snapshot keys rather than retaining map entries across cooperative waits.
		const auto keys = GetLoadedKeys();
		for (const auto& key : keys)
			if (s_Meshes.contains(key))
				GetMesh(key);
		for (const auto& key : keys)
			if (s_Textures.contains(key))
				GetTexture(key);
		PublishCompleted();
	}

	std::string AssetManager::GetError(const std::string& key)
	{
		CheckProject();
		if (auto it = s_Meshes.find(key); it != s_Meshes.end())
			return it->second.Error;
		if (auto it = s_Textures.find(key); it != s_Textures.end())
			return it->second.Error;
		if (auto it = s_Graphs.find(key); it != s_Graphs.end())
			return it->second.Error;
		if (auto it = s_Masks.find(key); it != s_Masks.end())
			return it->second.Error;
		if (auto it = s_JointMaps.find(key); it != s_JointMaps.end())
			return it->second.Error;
		if (auto it = s_Materials.find(key); it != s_Materials.end())
			return it->second.Error;
		return {};
	}

	void AssetManager::Reload(const std::string& key)
	{
		CheckProject();
		s_Graphs.erase(key);
		s_Masks.erase(key);
		s_JointMaps.erase(key);
		s_Meshes.erase(key);
		s_Textures.erase(key);
		s_Materials.erase(key);
		// Embedded images and imported materials belong to their mesh file.
		const std::string images = key + std::string(EmbeddedImageMarker);
		const std::string materials = key + std::string(ImportedMaterialMarker);
		std::erase_if(s_Textures, [&](const auto& entry) { return entry.first.starts_with(images); });
		std::erase_if(s_Materials, [&](const auto& entry) { return entry.first.starts_with(materials); });
	}

	std::vector<std::string> AssetManager::ReloadChanged(const std::vector<std::string>& paths)
	{
		CheckProject();
		if (paths.empty())
			return {};
		const std::unordered_set<std::string> changed(paths.begin(), paths.end());
		std::set<std::string> keys;
		for (auto& [key, entry] : s_Meshes)
		{
			if (Primitives::IsBuiltinKey(key))
				continue;
			if (entry.Pending)
				entry.Changed.insert(paths.begin(), paths.end());
			const bool readsChangedFile = std::any_of(entry.Dependencies.begin(), entry.Dependencies.end(), [&](const std::string& file) { return changed.contains(file); });
			if (changed.contains(key) || readsChangedFile)
				keys.insert(key);
		}
		for (const auto& [key, entry] : s_Textures)
		{
			// An embedded image goes with its model file (Reload drops those).
			const std::string source = GetSourceFile(key);
			if (changed.contains(source) || keys.contains(source))
				keys.insert(key);
		}
		// JSON assets are one file each.
		const auto byPath = [&](const auto& cache) {
			for (const auto& [key, entry] : cache)
				if (changed.contains(key))
					keys.insert(key);
		};
		byPath(s_Graphs);
		byPath(s_Masks);
		byPath(s_JointMaps);
		// A material file's entry holds decoded texture paths: it drops when the file or a texture it names (or that texture's
		// sidecar: a reassigned UUID) changes. A reference that did not resolve can only resolve through metadata, so such an
		// entry drops when any sidecar changes or a file returns next to its sidecar. Imported materials drop with their model.
		const bool metadataChanged = std::any_of(paths.begin(), paths.end(), [](const std::string& path) {
			return path.ends_with(".meta") || FileSystem::Exists(Project::ResolvePath(path + ".meta"));
		});
		for (const auto& [key, entry] : s_Materials)
		{
			const std::string source = GetSourceFile(key);
			const auto reads = [&](const std::string* texture) {
				if (texture->empty())
					return false;
				if (AssetRegistry::IsUnresolvedKey(*texture))
					return metadataChanged;
				const std::string file = GetSourceFile(*texture);
				return changed.contains(file) || changed.contains(file + ".meta");
			};
			const bool texturesChanged = entry.Asset && key == source && std::ranges::any_of(MaterialAsset::GetMaps(*entry.Asset), reads);
			if (changed.contains(source) || keys.contains(source) || texturesChanged)
				keys.insert(key);
		}
		for (const std::string& key : keys)
			Reload(key);
		return { keys.begin(), keys.end() };
	}

	std::string AssetManager::GetSourceFile(const std::string& key)
	{
		return std::string(GetAssetSource(key));
	}

	void AssetManager::Clear()
	{
		s_Graphs.clear();
		s_Masks.clear();
		s_JointMaps.clear();
		s_Meshes.clear();
		s_Textures.clear();
		s_Materials.clear();
	}

	uint64_t AssetManager::MarkRequests()
	{
		return ++s_RequestMark;
	}

	std::vector<std::string> AssetManager::ReleaseUnused(std::unordered_set<std::string> used, uint64_t mark)
	{
		CheckProject();
		const auto isUsed = [&](const auto& item) { return item.second.Pending || item.second.Requested >= mark || used.contains(item.first); };
		// From what needs others to what is needed: materials name textures and models, embedded images name models, and models
		// name textures. A model's own images count through the model, whichever of them is in use.
		std::vector<std::string> needed;
		for (const auto& item : s_Materials)
		{
			if (!isUsed(item))
				continue;
			needed.push_back(item.first);
			if (item.second.Asset)
				for (std::string& texture : MaterialAsset::GetTextures(*item.second.Asset))
					needed.push_back(std::move(texture));
		}
		used.insert(needed.begin(), needed.end());
		for (const auto& item : s_Textures)
			if (isUsed(item))
				needed.push_back(item.first);
		needed.insert(needed.end(), used.begin(), used.end());
		for (const std::string& key : needed)
			used.insert(GetSourceFile(key));
		needed.clear();
		for (const auto& item : s_Meshes)
		{
			if (!isUsed(item))
				continue;
			needed.push_back(item.first);
			if (item.second.Asset)
				for (const MaterialData& material : item.second.Asset->Materials)
					for (std::string& texture : MaterialAsset::GetTextures(material))
						needed.push_back(std::move(texture));
		}
		used.insert(needed.begin(), needed.end());

		std::vector<std::string> released;
		const auto release = [&](auto& cache) {
			std::erase_if(cache, [&](const auto& item) {
				if (isUsed(item) || used.contains(GetSourceFile(item.first)) || Primitives::IsBuiltinKey(item.first))
					return false;
				released.push_back(item.first);
				return true;
			});
		};
		release(s_Meshes);
		release(s_Textures);
		release(s_Graphs);
		release(s_Masks);
		release(s_JointMaps);
		release(s_Materials);
		std::sort(released.begin(), released.end());
		return released;
	}

	std::vector<std::string> AssetManager::GetLoadedKeys()
	{
		CheckProject();
		std::vector<std::string> keys;
		keys.reserve(s_Meshes.size() + s_Textures.size() + s_Graphs.size() + s_Masks.size() + s_JointMaps.size() + s_Materials.size());
		for (const auto& [key, entry] : s_Meshes)
			keys.push_back(key);
		for (const auto& [key, entry] : s_Textures)
			keys.push_back(key);
		for (const auto& [key, entry] : s_Graphs)
			keys.push_back(key);
		for (const auto& [key, entry] : s_Masks)
			keys.push_back(key);
		for (const auto& [key, entry] : s_JointMaps)
			keys.push_back(key);
		for (const auto& [key, entry] : s_Materials)
			keys.push_back(key);
		std::sort(keys.begin(), keys.end());
		keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
		return keys;
	}

	namespace {

		template<typename T>
		std::vector<std::string> SortedKeys(const std::unordered_map<std::string, CacheEntry<T>>& cache)
		{
			std::vector<std::string> keys;
			keys.reserve(cache.size());
			for (const auto& [key, entry] : cache)
				keys.push_back(key);
			std::sort(keys.begin(), keys.end());
			return keys;
		}

		// Erases the entries whose key is not in `before` (sorted). Directly rather than through Reload, which would also
		// drop the embedded images of a model that was already loaded.
		template<typename T>
		void EraseAddedSince(std::unordered_map<std::string, CacheEntry<T>>& cache, const std::vector<std::string>& before)
		{
			std::erase_if(cache, [&](const auto& entry) { return !std::binary_search(before.begin(), before.end(), entry.first); });
		}

	}

	AssetManager::TemporaryLoads::TemporaryLoads()
	{
		CheckProject();
		m_Meshes = SortedKeys(s_Meshes);
		m_Textures = SortedKeys(s_Textures);
		m_Graphs = SortedKeys(s_Graphs);
		m_Masks = SortedKeys(s_Masks);
		m_JointMaps = SortedKeys(s_JointMaps);
		m_Materials = SortedKeys(s_Materials);
	}

	AssetManager::TemporaryLoads::~TemporaryLoads()
	{
		EraseAddedSince(s_Meshes, m_Meshes);
		EraseAddedSince(s_Textures, m_Textures);
		EraseAddedSince(s_Graphs, m_Graphs);
		EraseAddedSince(s_Masks, m_Masks);
		EraseAddedSince(s_JointMaps, m_JointMaps);
		EraseAddedSince(s_Materials, m_Materials);
	}

	Entity AssetManager::ImportModel(Scene& scene, const std::string& key, Entity parent, std::string& outError)
	{
		Ref<MeshSource> mesh = GetMesh(key);
		if (!mesh)
		{
			outError = GetError(key);
			return {};
		}
		const std::string name = Primitives::IsBuiltinKey(key) ? key.substr(10) : FileSystem::PathToUtf8(FileSystem::PathFromUtf8(key).stem());
		return MeshImporter::InstantiateHierarchy(scene, *mesh, name, parent);
	}

	std::vector<std::string> AssetManager::ListAssets(const std::vector<std::string>& extensions, std::string* outError, std::set<std::string>* outSkipped)
	{
		if (outError)
			outError->clear();
		if (outSkipped)
			outSkipped->clear();
		std::vector<std::string> result;
		const std::filesystem::path root = Project::ResolvePath(Project::AssetDirectoryName);
		std::error_code error;
		if (!std::filesystem::is_directory(root, error))
		{
			if (outError)
				*outError = "cannot scan Assets/: " + (error ? FileSystem::DescribeError(error) : "not a directory");
			return result;
		}

		const auto wanted = [&](const std::string& extension) { return extensions.empty() || std::find(extensions.begin(), extensions.end(), extension) != extensions.end(); };
		const std::filesystem::path projectDirectory = root.parent_path();
		std::filesystem::path last = root;
		for (auto it = std::filesystem::recursive_directory_iterator(root, error); !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
		{
			last = it->path();
			std::set<std::string> skippedEntry;
			if (FileSystem::SkipNonUtf8Entry(it, projectDirectory, skippedEntry))
			{
				// A folder may hold files of any type, and an entry that cannot be told from one counts as one (a link to nothing
				// is told apart: it is no folder).
				std::error_code folderError;
				const bool folder = it->is_directory(folderError) || (folderError && folderError != std::errc::no_such_file_or_directory);
				if (outSkipped && (folder || wanted(FileSystem::GetLowercaseExtension(it->path()))))
					outSkipped->merge(skippedEntry);
				continue;
			}
			const bool regular = it->is_regular_file(error);
			// A link to nothing is no file, and no reason to stop.
			if (error == std::errc::no_such_file_or_directory)
				error.clear();
			if (error)
				break;
			if (!regular || FileSystem::GetLowercaseExtension(it->path()) == ".meta")
				continue;
			const std::string path = Project::MakeRelative(it->path());
			if (wanted(Extension(path)))
				result.push_back(path);
		}
		if (error && outError)
			*outError = "cannot scan all asset files, stopping at '" + FileSystem::DescribePath(last.lexically_relative(projectDirectory)) + "': " + FileSystem::DescribeError(error);
		std::sort(result.begin(), result.end());
		return result;
	}

	AssetManager::FolderListing AssetManager::ListFolder(const std::filesystem::path& folder)
	{
		FolderListing listing;
		const std::filesystem::path projectDirectory = Project::ResolvePath(Project::AssetDirectoryName).parent_path();
		std::vector<std::filesystem::directory_entry> files;
		std::error_code error;
		for (auto it = std::filesystem::directory_iterator(folder, error); !error && it != std::filesystem::directory_iterator(); it.increment(error))
		{
			if (FileSystem::RecordNonUtf8Entry(*it, projectDirectory, listing.Skipped))
				continue;
			// Read once per entry: a link's target may change while the sort compares it.
			std::error_code typeError;
			if (it->is_directory(typeError))
				listing.Entries.push_back(*it);
			else if (FileSystem::GetLowercaseExtension(it->path()) != ".meta")
				files.push_back(*it);
		}
		if (error)
			listing.Error = "cannot list all of this folder: " + FileSystem::DescribeError(error);
		const auto byName = [](const std::filesystem::directory_entry& a, const std::filesystem::directory_entry& b) { return a.path().filename() < b.path().filename(); };
		std::sort(listing.Entries.begin(), listing.Entries.end(), byName);
		std::sort(files.begin(), files.end(), byName);
		listing.Entries.insert(listing.Entries.end(), files.begin(), files.end());
		return listing;
	}

	bool AssetManager::IsMeshFile(const std::string& path)
	{
		const std::string extension = Extension(path);
		return extension == ".gltf" || extension == ".glb";
	}

	bool AssetManager::IsTextureFile(const std::string& path)
	{
		const std::string extension = Extension(path);
		return extension == ".ktx2" || extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".tga" || extension == ".bmp" || extension == ".hdr";
	}

}
