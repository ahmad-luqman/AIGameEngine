#include "Suevite/Project/ProjectTemplates.h"

#include "Suevite/Core/FileSystem.h"
#include "Suevite/Project/Project.h"

#include <vector>

namespace Suevite {

	namespace {

		// Whether anything is there, a link to nothing included: neither writing nor cleaning up may replace it. A path that
		// cannot be looked at counts too.
		bool IsTaken(const std::filesystem::path& path)
		{
			std::error_code error;
			return std::filesystem::symlink_status(path, error).type() != std::filesystem::file_type::not_found;
		}

		Ref<Project> WriteProject(const std::filesystem::path& directory, const std::string& name, std::span<const ProjectTemplates::File> files, std::string& outError)
		{
			for (const ProjectTemplates::File& file : files)
			{
				if (!FileSystem::WriteTextFile(directory / FileSystem::PathFromUtf8(file.Path), file.Contents, outError))
					return nullptr;
			}
			// Loaded, so that the settings and input actions come from the files.
			const Ref<Project> written = Project::Load(directory, outError);
			if (!written)
				return nullptr;
			written->GetConfig().Name = name;
			written->SetStartScene(ProjectTemplates::StartScene);
			if (!written->Save(outError))
				return nullptr;
			// As the next Load will find it. That one tolerates a start scene it cannot resolve; a new project has no excuse.
			Ref<Project> project = Project::Load(directory, outError);
			if (project && project->GetConfig().StartScene.empty())
			{
				outError = "the start scene does not resolve: " + project->GetStartSceneError();
				return nullptr;
			}
			// A linked Assets folder, or one spelled 'assets', gives nothing in it an identity, and the scene names its scripts
			// and prefabs by theirs.
			if (project && !project->GetAssets().FindID(ProjectTemplates::StartScene))
			{
				outError = "the assets in '" + FileSystem::PathToUtf8(directory / Project::AssetDirectoryName) + "' cannot be indexed (it must be a real folder with exactly that name)";
				return nullptr;
			}
			return project;
		}

	}

	Ref<Project> ProjectTemplates::Create(const std::filesystem::path& path, const std::string& name, std::span<const File> files, std::string& outError)
	{
		// As Project::Create resolves it, so that the checks, the files and the cleanup all mean the same place.
		std::error_code pathError;
		const std::filesystem::path directory = std::filesystem::absolute(path, pathError).lexically_normal();
		if (pathError)
		{
			outError = "invalid project directory '" + FileSystem::PathToUtf8(path) + "'";
			return nullptr;
		}
		std::vector<std::filesystem::path> created{ directory / Project::FileName };
		// Project::Create refuses an existing project itself, and says so better than the first file in the way would.
		if (!IsTaken(directory / Project::FileName))
		{
			for (const File& file : files)
			{
				const std::filesystem::path target = directory / FileSystem::PathFromUtf8(file.Path);
				if (IsTaken(target))
				{
					outError = "'" + FileSystem::PathToUtf8(target) + "' already exists (move it away to create the project here)";
					return nullptr;
				}
				created.push_back(target);
				// Saving the project gives an asset without a sidecar one.
				std::filesystem::path sidecar = target;
				sidecar += ".meta";
				if (!IsTaken(sidecar))
					created.push_back(sidecar);
			}
		}

		// Checks the name and the directory, and makes the folders a project has.
		const Ref<Project> empty = Project::Create(directory, name, outError);
		if (!empty)
			return nullptr;
		Ref<Project> project = WriteProject(empty->GetDirectory(), name, files, outError);
		if (!project)
		{
			for (const std::filesystem::path& file : created)
			{
				std::error_code error;
				std::filesystem::remove(file, error);
				if (error)
					outError += "; cannot remove the incomplete project's '" + FileSystem::PathToUtf8(file) + "': " + FileSystem::DescribeError(error);
			}
		}
		return project;
	}

}
