// Prefab files as read from disk: nested records and their overrides expand against a prefab in a scratch project, and
// what was accepted goes through the same steps saving it would take.
#include "FuzzCommon.h"

#include <Suevite/Core/FileSystem.h>
#include <Suevite/Project/Project.h>
#include <Suevite/Scene/Prefab.h>
#include <Suevite/Scene/SceneSerializer.h>

#include <cstdlib>
#include <filesystem>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace {

	// Inputs can reach a real nested prefab (Tests/Fuzz/Corpus/FuzzPrefab names it). The directory is per process: fuzz
	// jobs run side by side.
	std::filesystem::path MakeProject()
	{
		std::error_code error;
		const auto directory = std::filesystem::temp_directory_path(error) / ("SueviteFuzzPrefab-" + std::to_string(std::random_device{}()));
		std::string createError;
		Suevite::Project::SetActive(Suevite::Project::Create(directory, "Fuzz", createError));
		Suevite::FileSystem::WriteTextFile(directory / "Assets/Prefabs/Base.bprefab", R"({ "Format": "SuevitePrefab", "Entities": [
			{ "ID": 1, "Name": "Base", "Parent": 0, "Components": { "PointLight": { "Intensity": 1 } } },
			{ "ID": 2, "Name": "Child", "Parent": 1, "Components": { "BoneAttachment": { "Target": 1 } } }
		] })");
		Suevite::FileSystem::WriteTextFile(directory / "Assets/Prefabs/Nest.bprefab", R"({ "Format": "SuevitePrefab", "Version": 4, "Entities": [
			{ "ID": 1, "Name": "Nest", "Parent": 0, "Components": {} },
			{ "ID": 2, "Parent": 1, "Components": { "Prefab": { "Prefab": "Assets/Prefabs/Base.bprefab" } } }
		] })");
		return directory;
	}

}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	SueviteFuzz::Init();
	static const std::filesystem::path project = MakeProject();
	nlohmann::json entities;
	std::string error;
	Suevite::Prefab::ReadReport report;
	const std::filesystem::path path = project / "Assets/Prefabs/Fuzz.bprefab";
	if (!Suevite::Prefab::ReadText(SueviteFuzz::AsText(data, size), path, entities, error, &report))
		return 0;
	if (!Suevite::Prefab::Normalize(entities, "Fuzz.bprefab", error))
		return 0;
	nlohmann::json file;
	std::vector<std::string> warnings;
	const auto root = entities[0]["Components"].contains("Prefab") ? Suevite::PrefabFileRoot::Variant : Suevite::PrefabFileRoot::Plain;
	if (!Suevite::Prefab::ToFileEntities(entities, path, root, file, warnings, error))
		return 0;
	// What a prefab reads as, it writes as the same entities, and what it writes it can read: an ID lost here is an entity
	// lost from every instance.
	const nlohmann::json document = { { "Format", Suevite::SceneSerializer::PrefabFormatName }, { "Version", Suevite::SceneSerializer::FormatVersion }, { "Entities", std::move(file) } };
	nlohmann::json reread;
	if (!Suevite::Prefab::ReadText(document.dump(), path, reread, error) || !Suevite::Prefab::Normalize(reread, "Fuzz.bprefab", error))
		abort();
	const auto ids = [](const nlohmann::json& records) {
		std::set<uint64_t> found;
		for (const nlohmann::json& record : records)
			found.insert(record["ID"].get<uint64_t>());
		return found;
	};
	if (ids(entities) != ids(reread))
		abort();
	return 0;
}
