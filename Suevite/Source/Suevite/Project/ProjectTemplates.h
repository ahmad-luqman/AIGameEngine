#pragma once

#include "Suevite/Core/Base.h"

#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace Suevite {

	class Project;

	// New projects that begin with files of their own: the starter game (Suevite/Templates/Starter, embedded at build time by
	// cmake/ProjectTemplates.cmake so that the editor and CLI need no folder beside them) or a scene.
	class ProjectTemplates
	{
	public:
		struct File
		{
			// Relative to the project, with forward slashes.
			std::string_view Path;
			std::string_view Contents;
		};

		// The scene every template starts with.
		static constexpr const char* StartScene = "Assets/Scenes/Main.bscene";

		// Views of static storage. Without the .gitignore, which Project::Create writes.
		static std::span<const File> GetStarterFiles();
		// Project::Create, then the files, StartScene among them; a project file there gives the settings, under the new
		// name. All or nothing: refuses a directory that already holds one of the files, and a failure removes what was
		// written (but not empty folders and the .gitignore rule), so the same call works once its cause is fixed.
		static Ref<Project> Create(const std::filesystem::path& path, const std::string& name, std::span<const File> files, std::string& outError);
	};

}
