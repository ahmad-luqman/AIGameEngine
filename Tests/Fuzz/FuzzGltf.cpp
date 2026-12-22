// glTF / GLB import. The importer reads files (external buffers and images are resolved relative to the
// model), so each input is written to a scratch file inside a scratch project.
#include "FuzzCommon.h"

#include <Suevite/Animation/AnimationClipSet.h>
#include <Suevite/Animation/AnimationPose.h>
#include <Suevite/Asset/MeshImporter.h>
#include <Suevite/Core/FileSystem.h>
#include <Suevite/Project/Project.h>

#include <filesystem>
#include <string>
#include <unistd.h>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	SueviteFuzz::Init();
	// Per-process directory: libFuzzer may run several workers in parallel (-jobs/-workers).
	static const std::filesystem::path directory = std::filesystem::temp_directory_path() / ("SueviteFuzzGltf-" + std::to_string(getpid()));
	static const bool projectReady = [] {
		std::string error;
		Suevite::Ref<Suevite::Project> project = Suevite::Project::Create(directory, "FuzzGltf", error);
		if (!project)
			return false;
		Suevite::Project::SetActive(project);
		return true;
	}();
	if (!projectReady)
		return 0;

	// The leading byte picks the container so both the JSON (.gltf) and binary (.glb) parsers get input.
	if (size == 0)
		return 0;
	const bool binary = (data[0] & 1) != 0;
	const std::filesystem::path path = directory / (binary ? "Fuzz.glb" : "Fuzz.gltf");
	Suevite::FileSystem::WriteBinaryFile(path, data + 1, size - 1);
	std::string error;
	const auto source = Suevite::MeshImporter::LoadGltf(path, binary ? "Fuzz.glb" : "Fuzz.gltf", error);
	// Library glTFs are untrusted too: retarget the model's clips onto itself.
	if (source && !source->AnimationUnsupported)
	{
		// Onto a copy without clips, so the library's clips are not hidden by the model's and really bake.
		auto target = Suevite::CreateRef<Suevite::MeshSource>(*source);
		target->Animations.clear();
		Suevite::AnimationClipSet::Build(target, { Suevite::AnimationClipSet::Library{ .Entry = { .Mesh = "Fuzz.gltf" }, .Source = source } });
	}
	if (source)
		for (const auto& clip : source->Animations)
		{
			std::vector<glm::mat4> globals;
			if (!Suevite::EvaluateAnimation(*source, &clip, clip.Duration * .37f, globals))
				continue;
			std::vector<std::vector<glm::mat4>> palettes(source->Skins.size());
			for (size_t i = 0; i < source->Skins.size(); i++)
				palettes[i] = Suevite::BuildSkinPalette(source->Skins[i], globals);
			for (const auto& node : source->Nodes)
				if (node.Active && node.MeshIndex >= 0 && node.SkinIndex >= 0 && !palettes[node.SkinIndex].empty())
					for (uint32_t submesh : source->Meshes[node.MeshIndex].Submeshes)
					{
						Suevite::SkinBounds(*source, source->Submeshes[submesh], palettes[node.SkinIndex]);
						Suevite::CachedSkinBounds(*source, source->Submeshes[submesh], palettes[node.SkinIndex]);
					}
		}
	return 0;
}
