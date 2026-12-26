#include "Suevite/Project/Project.h"

#include "Suevite/Core/FileSystem.h"
#include "Suevite/Core/JsonUtils.h"
#include "Suevite/Core/Log.h"
#include "Suevite/Renderer/RenderMath.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <sstream>
#include <system_error>

namespace Suevite {

	Ref<Project> Project::s_ActiveProject;

	std::optional<std::array<uint16_t, 4>> ParseProjectVersion(std::string_view version)
	{
		std::array<uint16_t, 4> numbers{};
		size_t count = 0;
		size_t start = 0;
		while (true)
		{
			const size_t end = std::min(version.find('.', start), version.size());
			const std::string_view part = version.substr(start, end - start);
			// from_chars alone would accept a digit prefix ("1x"); every character must be a digit.
			if (count == numbers.size() || part.empty() || part.size() > 5 || part.find_first_not_of("0123456789") != std::string_view::npos || (part.size() > 1 && part[0] == '0'))
				return std::nullopt;
			uint32_t value = 0;
			if (std::from_chars(part.data(), part.data() + part.size(), value).ec != std::errc() || value > UINT16_MAX)
				return std::nullopt;
			numbers[count++] = static_cast<uint16_t>(value);
			if (end == version.size())
				break;
			start = end + 1;
		}
		if (count < 3)
			return std::nullopt;
		return numbers;
	}

	bool ValidateProjectText(const ProjectConfig& config, std::string& outError)
	{
		for (const auto& [key, value] : { std::pair{ "Name", &config.Name }, std::pair{ "Company", &config.Company } })
		{
			if (value->size() > ProjectConfig::MaxTextLength)
			{
				outError = fmt::format("{} must be at most {} bytes", key, ProjectConfig::MaxTextLength);
				return false;
			}
		}
		return true;
	}

	GraphicsSettings Project::GetActiveGraphicsSettings()
	{
		return s_ActiveProject ? s_ActiveProject->m_Config.Graphics : GraphicsSettings{};
	}

	Ref<Project> Project::Create(const std::filesystem::path& directory, const std::string& name, std::string& outError)
	{
		std::error_code error;
		// Normal, since "missing/../Game" exists only once the folders below are made: the checks would find nothing there.
		const std::filesystem::path absolute = std::filesystem::absolute(directory, error).lexically_normal();
		if (error)
		{
			outError = "invalid project directory '" + FileSystem::PathToUtf8(directory) + "'";
			return nullptr;
		}
		if (FileSystem::IsTaken(absolute / FileName))
		{
			outError = "a project already exists in '" + FileSystem::PathToUtf8(absolute) + "'";
			return nullptr;
		}
		// A new project has no actions, so Save writes no input file: one left there would be loaded as its own.
		if (FileSystem::IsTaken(absolute / InputFileName))
		{
			outError = "'" + FileSystem::PathToUtf8(absolute / InputFileName) + "' already exists (move it away to create a project here)";
			return nullptr;
		}

		// Before anything is written: Load would refuse such a project.
		ProjectConfig config;
		config.Name = name;
		if (!ValidateProjectText(config, outError))
			return nullptr;

		for (const char* sub : { "Assets", "Assets/Scenes", "Assets/Scripts", "Assets/Prefabs", "Assets/Models", "Assets/Textures", "Assets/Audio", "Assets/Environments" })
		{
			std::filesystem::create_directories(absolute / sub, error);
			if (error)
			{
				outError = "cannot create '" + FileSystem::PathToUtf8(absolute / sub) + "': " + FileSystem::DescribeError(error);
				return nullptr;
			}
		}

		// Editor caches (thumbnails) are rebuilt from the assets and never belong in version control; keep an existing
		// ignore file (a fresh repository's, say) and add the rule.
		const std::filesystem::path ignorePath = absolute / ".gitignore";
		const auto existing = FileSystem::ReadTextFile(ignorePath);
		if (!existing && FileSystem::Exists(ignorePath))
		{
			outError = "cannot read '" + FileSystem::PathToUtf8(ignorePath) + "' to add the Cache/ rule";
			return nullptr;
		}
		std::string ignore = existing.value_or("");
		const auto ignoresCache = [](const std::string& text) {
			std::istringstream lines(text);
			for (std::string line; std::getline(lines, line);)
			{
				if (!line.empty() && line.back() == '\r')
					line.pop_back();
				if (line == "Cache/" || line == "Cache" || line == "/Cache/" || line == "/Cache")
					return true;
			}
			return false;
		};
		if (!ignoresCache(ignore))
		{
			if (!ignore.empty() && ignore.back() != '\n')
				ignore += '\n';
			if (!FileSystem::WriteTextFile(ignorePath, ignore + "Cache/\n", outError))
				return nullptr;
		}

		Ref<Project> project = CreateRef<Project>();
		project->m_Directory = absolute;
		project->m_Assets = AssetRegistry(absolute);
		project->m_Config = std::move(config);
		if (!project->Save(outError))
			return nullptr;
		return project;
	}

	Ref<Project> Project::Load(const std::filesystem::path& path, std::string& outError)
	{
		std::error_code error;
		std::filesystem::path filePath = std::filesystem::absolute(path, error);
		if (std::filesystem::is_directory(filePath, error))
			filePath /= FileName;
		const std::string fileText = FileSystem::PathToUtf8(filePath);

		const auto text = FileSystem::ReadTextFile(filePath);
		if (!text)
		{
			outError = "cannot read project file '" + fileText + "'";
			return nullptr;
		}

		const nlohmann::json data = ParseJson(*text);
		if (data.is_discarded() || !data.is_object())
		{
			outError = "'" + fileText + "' is not valid JSON";
			return nullptr;
		}
		if (const auto format = data.find("Format"); format != data.end() && *format != FormatName)
		{
			outError = "'" + fileText + "' has 'Format' " + format->dump() + ", expected \"" + FormatName + "\"";
			return nullptr;
		}

		Ref<Project> project = CreateRef<Project>();
		project->m_Directory = filePath.parent_path();
		project->m_Assets = AssetRegistry(project->m_Directory);
		if (!project->m_Assets.Refresh(outError))
		{
			SV_CORE_ERROR("Project metadata: {}", outError);
			outError.clear();
		}
		for (const auto& [asset, problem] : project->m_Assets.GetProblems())
			SV_CORE_ERROR("Asset metadata {}.meta: {}", asset, problem);
		for (const std::string& entry : project->m_Assets.GetSkipped())
			SV_CORE_WARN("Asset '{}': {}", entry, FileSystem::NonUtf8NameProblem);
		ProjectConfig& config = project->m_Config;
		try
		{
			config.Name = data.value("Name", config.Name);
			if (data.contains("StartScene") && !project->m_Assets.Decode(data["StartScene"], config.StartScene, outError))
			{
				const auto& reference = data["StartScene"];
				if (!reference.is_object() || reference.size() != 2 || !reference.contains("Path") || !reference["Path"].is_string() || !reference.contains("UUID") || !reference["UUID"].is_string() || !AssetRegistry::ParseID(reference["UUID"].get_ref<const std::string&>(), outError))
					return nullptr;
				project->m_UnresolvedStartScene = reference;
				project->m_StartSceneError = outError;
				SV_CORE_ERROR("Project: {}", outError);
				config.StartScene.clear();
				outError.clear();
			}
			config.Fullscreen = data.value("Fullscreen", config.Fullscreen);
			config.Company = data.value("Company", config.Company);
			config.Version = data.value("Version", config.Version);
			// An icon whose file is gone keeps its identity (an asset-uuid key): validation and export report it, and
			// saving writes the reference back unchanged.
			if (data.contains("Icon") && !project->m_Assets.Decode(data["Icon"], config.Icon, outError, true))
			{
				outError = "invalid project file '" + fileText + "': Icon: " + outError;
				return nullptr;
			}
			if (!outError.empty())
			{
				SV_CORE_ERROR("Project icon: {}", outError);
				outError.clear();
			}
		}
		catch (const nlohmann::json::exception& e)
		{
			outError = "invalid project file '" + fileText + "': " + e.what();
			return nullptr;
		}
		if (!ParseProjectVersion(config.Version))
		{
			outError = fmt::format("invalid project file '{}': Version '{}' must be {}", fileText, config.Version, VersionFormat);
			return nullptr;
		}
		if (!ValidateProjectText(config, outError))
		{
			outError = fmt::format("invalid project file '{}': {}", fileText, outError);
			return nullptr;
		}
		nlohmann::json graphicsPatch = nlohmann::json::object();
		for (const char* key : { "VSync", "ShadowQuality", "SSAOQuality", "RenderScale", "OcclusionCulling", "GpuMemoryBudget", "DynamicResolution", "TargetFrameRate", "MinRenderScale" })
			if (data.contains(key))
				graphicsPatch[key] = data[key];
		if (!PatchGraphicsSettings(graphicsPatch, config.Graphics, outError))
		{
			outError = fmt::format("invalid project file '{}': {}", fileText, outError);
			return nullptr;
		}
		for (const auto& [key, field] : { std::pair{ "RandomSeed", &config.RandomSeed }, std::pair{ "ScriptInstructionLimit", &config.ScriptInstructionLimit } })
		{
			if (const auto value = data.find(key); value != data.end() && !JsonToUInt32(*value, *field))
			{
				outError = fmt::format("invalid project file '{}': {} must be an integer between 0 and {}", fileText, key, UINT32_MAX);
				return nullptr;
			}
		}
		// The window size reaches the runtime's window unchecked otherwise (a negative value would wrap around).
		for (const auto& [key, size] : { std::pair{ "WindowWidth", &config.WindowWidth }, std::pair{ "WindowHeight", &config.WindowHeight } })
		{
			const auto value = data.find(key);
			if (value != data.end() && (!JsonToUInt32(*value, *size) || *size < ProjectConfig::MinWindowSize || *size > ProjectConfig::MaxWindowSize))
			{
				outError = fmt::format("invalid project file '{}': {} must be an integer in [{}, {}]", fileText, key, ProjectConfig::MinWindowSize, ProjectConfig::MaxWindowSize);
				return nullptr;
			}
		}
		if (const auto voices = data.find("MaxVoices"); voices != data.end() && (!JsonToUInt32(*voices, config.MaxVoices) || config.MaxVoices < 1 || config.MaxVoices > ProjectConfig::MaxVoicesLimit))
		{
			outError = fmt::format("invalid project file '{}': MaxVoices must be an integer in [1, {}]", fileText, ProjectConfig::MaxVoicesLimit);
			return nullptr;
		}
		if (const auto step = data.find("FixedTimestep"); step != data.end() && (!JsonToFloat(*step, config.FixedTimestep) || !IsValidFixedTimestep(config.FixedTimestep)))
		{
			outError = fmt::format("invalid project file '{}': FixedTimestep must be a number of seconds in (0, {}]", fileText, MaxFixedTimestep);
			return nullptr;
		}
		if (const auto interpolate = data.find("InterpolatePhysics"); interpolate != data.end())
		{
			if (!interpolate->is_boolean())
			{
				outError = fmt::format("invalid project file '{}': InterpolatePhysics must be true or false", fileText);
				return nullptr;
			}
			config.InterpolatePhysics = interpolate->get<bool>();
		}
		if (const auto layers = data.find("PhysicsLayers"); layers != data.end())
		{
			std::string layerError;
			auto physics = PhysicsLayers::FromJson(*layers, layerError);
			if (!physics)
			{
				outError = "invalid project file '" + fileText + "': " + layerError;
				return nullptr;
			}
			config.Physics = std::move(*physics);
		}
		if (const auto network = data.find("Network"); network != data.end())
		{
			std::string networkError;
			auto settings = NetworkSettings::FromJson(*network, networkError);
			if (!settings)
			{
				outError = "invalid project file '" + fileText + "': " + networkError;
				return nullptr;
			}
			config.Network = *settings;
		}
		auto actions = ReadInputActions(project->GetInputFilePath(), outError);
		if (!actions)
			return nullptr;
		config.InputActions = std::move(*actions);
		project->m_SavedInputActions = config.InputActions;
		return project;
	}

	std::optional<InputActionMap> Project::ReadInputActions(const std::filesystem::path& path, std::string& outError)
	{
		// Only a file that is not there means "no actions"; one that cannot be checked is an error, not an empty map.
		std::error_code statusError;
		const std::filesystem::file_status status = std::filesystem::status(path, statusError);
		if (status.type() == std::filesystem::file_type::not_found)
			return InputActionMap{};
		std::string reason;
		if (statusError)
			reason = ": " + FileSystem::DescribeError(statusError);
		else if (status.type() != std::filesystem::file_type::regular)
			reason = ": it is not a file";
		const auto text = reason.empty() ? FileSystem::ReadTextFile(path) : std::nullopt;
		if (!text)
		{
			outError = "cannot read input actions file '" + FileSystem::PathToUtf8(path) + "'" + reason;
			return std::nullopt;
		}
		std::string error;
		const nlohmann::json data = ParseJson(*text, error);
		auto actions = data.is_discarded() ? std::nullopt : InputActionMap::FromJson(data, error);
		if (!actions)
		{
			outError = "invalid input actions file '" + FileSystem::PathToUtf8(path) + "': " + error;
			return std::nullopt;
		}
		return actions;
	}

	void Project::SetStartScene(std::string path)
	{
		m_Config.StartScene = std::move(path);
		m_UnresolvedStartScene = nullptr;
		m_StartSceneError.clear();
	}

	bool Project::Save(std::string& outError, bool replaceUnresolvedStartScene)
	{
		nlohmann::json startScene;
		if (m_Config.StartScene.empty() && !m_UnresolvedStartScene.is_null() && !replaceUnresolvedStartScene)
			startScene = m_UnresolvedStartScene;
		else if ((!m_Config.StartScene.empty() && !m_Assets.Refresh(outError)) || !m_Assets.Encode(m_Config.StartScene, startScene, outError))
			return false;
		nlohmann::json icon;
		if (!m_Assets.Encode(m_Config.Icon, icon, outError))
			return false;

		const bool writeInput = m_Config.InputActions != m_SavedInputActions;
		const bool inputExisted = FileSystem::Exists(GetInputFilePath());
		// The file as it is now (it may have been edited by hand since it was loaded), to put back exactly. Plain values
		// rather than an optional: GCC's -Wmaybe-uninitialized misfires on optional conditionals in Release.
		std::string previousInput;
		bool previousInputRead = false;
		if (writeInput && inputExisted)
		{
			if (auto text = FileSystem::ReadTextFile(GetInputFilePath()))
			{
				previousInput = std::move(*text);
				previousInputRead = true;
			}
		}
		if (writeInput && !FileSystem::WriteTextFile(GetInputFilePath(), m_Config.InputActions.ToJson().dump(1, '\t'), outError))
			return false;
		const nlohmann::json data = {
			{ "Format", FormatName },
			{ "Name", m_Config.Name },
			{ "Version", m_Config.Version },
			{ "Company", m_Config.Company },
			{ "Icon", icon },
			{ "StartScene", startScene },
			{ "WindowWidth", m_Config.WindowWidth },
			{ "WindowHeight", m_Config.WindowHeight },
			{ "Fullscreen", m_Config.Fullscreen },
			{ "VSync", m_Config.Graphics.VSync },
			{ "ShadowQuality", GraphicsQualityName(m_Config.Graphics.ShadowQuality) },
			{ "SSAOQuality", GraphicsQualityName(m_Config.Graphics.SSAOQuality) },
			{ "RenderScale", m_Config.Graphics.RenderScale },
			{ "OcclusionCulling", m_Config.Graphics.OcclusionCulling },
			{ "GpuMemoryBudget", m_Config.Graphics.GpuMemoryBudget },
			{ "DynamicResolution", m_Config.Graphics.DynamicResolution.Enabled },
			{ "TargetFrameRate", m_Config.Graphics.DynamicResolution.TargetFrameRate },
			{ "MinRenderScale", m_Config.Graphics.DynamicResolution.MinScale },
			{ "PhysicsLayers", m_Config.Physics.ToJson() },
			{ "FixedTimestep", m_Config.FixedTimestep },
			{ "InterpolatePhysics", m_Config.InterpolatePhysics },
			{ "RandomSeed", m_Config.RandomSeed },
			{ "ScriptInstructionLimit", m_Config.ScriptInstructionLimit },
			{ "MaxVoices", m_Config.MaxVoices },
			{ "Network", m_Config.Network.ToJson() },
		};
		if (!FileSystem::WriteTextFile(GetProjectFilePath(), data.dump(1, '\t'), outError))
		{
			// Neither file changes then: put back the input actions written above (or remove the file they created).
			if (!writeInput)
				return false;
			std::string restoreError;
			std::error_code removeError;
			if (inputExisted)
				FileSystem::WriteTextFile(GetInputFilePath(), previousInputRead ? previousInput : m_SavedInputActions.ToJson().dump(1, '\t'), restoreError);
			else if (!std::filesystem::remove(GetInputFilePath(), removeError) && removeError)
				restoreError = FileSystem::DescribeError(removeError);
			if (!restoreError.empty())
				outError += "; " + FileSystem::PathToUtf8(GetInputFilePath()) + " was already updated and could not be put back: " + restoreError;
			return false;
		}
		if (writeInput)
			m_SavedInputActions = m_Config.InputActions;
		if (replaceUnresolvedStartScene || !m_Config.StartScene.empty())
		{
			m_UnresolvedStartScene = nullptr;
			m_StartSceneError.clear();
		}
		return true;
	}

	std::filesystem::path Project::ResolveNativePath(const std::filesystem::path& relativePath)
	{
		// Unresolved identity keys must never be interpreted as ordinary files, even if one mimics the key.
		if (FileSystem::PathToGenericUtf8(relativePath).starts_with("asset-uuid:"))
			return {};
		if (relativePath.is_absolute())
			return relativePath;
		if (s_ActiveProject)
			return s_ActiveProject->m_Directory / relativePath;
		std::error_code error;
		return std::filesystem::absolute(relativePath, error);
	}

	std::filesystem::path Project::ResolvePath(std::string_view relativePath)
	{
		return ResolveNativePath(FileSystem::PathFromUtf8(relativePath));
	}

	bool Project::IsInside(const std::filesystem::path& path)
	{
		if (!s_ActiveProject)
			return true;
		std::filesystem::path root = s_ActiveProject->m_Directory.lexically_normal();
		if (!root.has_filename()) // a trailing separator
			root = root.parent_path();
		std::error_code error;
		const std::filesystem::path absolute = std::filesystem::absolute(path, error).lexically_normal();
		if (error)
			return false;
		const std::filesystem::path relative = absolute.lexically_relative(root);
		if (!relative.empty() && *relative.begin() != "..")
			return true;
		// The project's folder may have other names: another case where the disk ignores case, or a link to it. Only the disk
		// knows, so it is asked instead of comparing the text less strictly.
		for (std::filesystem::path folder = absolute; folder.has_relative_path(); folder = folder.parent_path())
			if (std::filesystem::equivalent(folder, root, error))
				return true;
		return false;
	}

	std::string Project::MakeRelative(const std::filesystem::path& absolutePath)
	{
		if (!s_ActiveProject)
			return FileSystem::PathToGenericUtf8(absolutePath);
		std::error_code error;
		const std::filesystem::path relative = std::filesystem::relative(absolutePath, s_ActiveProject->m_Directory, error);
		if (error || relative.empty() || *relative.begin() == "..")
			return FileSystem::PathToGenericUtf8(absolutePath);
		return FileSystem::PathToGenericUtf8(relative);
	}

}
