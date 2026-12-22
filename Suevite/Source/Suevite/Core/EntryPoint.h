#pragma once

// Include exactly once, in the translation unit that defines Suevite::CreateApplication.

#include "Suevite/Core/Application.h"
#include "Suevite/Core/CrashReporter.h"
#include "Suevite/Core/FileSystem.h"
#include "Suevite/Core/Log.h"
#include "Suevite/Core/Platform.h"

int main(int argc, char** argv)
{
	Suevite::Log::Init();
	// Before anything that can crash. Reports are named after the executable (an exported game's is the game's name).
	Suevite::CrashReporter::Install({ Suevite::FileSystem::PathToUtf8(Suevite::FileSystem::GetExecutablePath().stem()) });

	int exitCode = 1;
	{
		Suevite::Application* application = Suevite::CreateApplication({ Suevite::Platform::GetProcessArguments(argc, argv) });
		if (application)
		{
			exitCode = application->Run();
			delete application;
		}
	}

	Suevite::Log::Shutdown();
	return exitCode;
}
