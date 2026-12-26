// suevite - headless access to Suevite's automation API.
//
//   suevite [options] <command> [params-json]   run one command, print the response
//   suevite [options] batch <file.json | ->     run an array of requests, print an array of responses
//   suevite [options] mcp                       MCP JSON-RPC on stdin/stdout
//   suevite [options] serve                     JSON requests on stdin (one per line), responses on stdout
//
// Options:
//   --project <dir>   open this project first
//   --scene <path>    open this project-relative scene first; it is saved automatically after
//                     successful commands or clean MCP EOF (use --no-save to prevent that)
//   --no-save         never save automatically
//   --verbose         also print engine info logs (stderr)
//
// Responses go to stdout as JSON; logs go to stderr. Legacy modes fail if any command fails.
// MCP tool errors are replies; only startup, transport or auto-save failure makes the process fail.

#include "Suevite/Audio/AudioEngine.h"
#include "Suevite/Automation/AutomationSession.h"
#include "Suevite/Renderer/OffscreenCapture.h"
#include "Suevite/Automation/CommandRegistry.h"
#include "Suevite/Automation/McpServer.h"
#include "Suevite/Core/CommandLine.h"
#include "Suevite/Core/CrashReporter.h"
#include "Suevite/Core/FileSystem.h"
#include "Suevite/Core/JsonUtils.h"
#include "Suevite/Core/Log.h"
#include "Suevite/Core/Platform.h"

#include <iostream>
#include <string>

using namespace Suevite;

namespace {

	// Script errors, log lines and names in responses may not be valid UTF-8; the output must still be JSON.
	std::string Dump(const nlohmann::json& response, int indent)
	{
		return response.dump(indent, ' ', false, nlohmann::json::error_handler_t::replace);
	}

	void PrintUsage()
	{
		std::cerr << "usage: suevite [--project <dir>] [--scene <path>] [--no-save] [--gpu <index|name>] [--verbose] <command> [params-json]\n"
				  << "       suevite [...] batch <requests.json | ->\n"
				  << "       suevite [...] serve | mcp\n"
				  << "Run 'suevite help' to list commands.\n";
	}

	bool AllSucceeded(const nlohmann::json& response)
	{
		if (response.is_array())
		{
			for (const nlohmann::json& item : response)
			{
				if (!AllSucceeded(item))
					return false;
			}
			return true;
		}
		return response.value("ok", false);
	}

	// Saves the scene opened with --scene after changes, so one-shot invocations persist their work.
	bool AutoSave(const CommandRegistry& registry, AutomationSession& session, bool enabled)
	{
		if (!enabled)
			return true;
		// The scene to save waits behind the open prefab, and saving it would need prefab.close first.
		if (session.IsEditingPrefab() && (session.IsDirty() || session.IsWaitingSceneDirty()))
		{
			std::cerr << "suevite: '" << session.GetPrefabPath() << "' is still open, so unsaved edits (in the prefab or in the scene waiting behind it) were not saved: prefab.save and prefab.close it first\n";
			return false;
		}
		if (!session.IsDirty() || session.GetScenePath().empty())
			return true;
		const nlohmann::json response = registry.HandleRequest(session, { { "command", "scene.save" } });
		if (!response.value("ok", false))
			std::cerr << "suevite: auto-save failed: " << response.value("error", "") << "\n";
		return response.value("ok", false);
	}

}

int main(int argc, char** argv)
{
	Log::Init();
	// UTF-8 on every platform, like the JSON parameters and asset paths the values become.
	const CommandLine commandLine(Platform::GetProcessArguments(argc, argv), { "project", "scene", "gpu" });
	Log::SetConsoleLevel(commandLine.HasFlag("verbose") ? LogLevel::Info : LogLevel::Warn);
	CrashReporter::Install({ "suevite" });
	for (const std::string& error : commandLine.GetErrors())
		std::cerr << "suevite: " << error << "\n";

	const std::vector<std::string>& positional = commandLine.GetPositional();
	if (positional.empty() || !commandLine.GetErrors().empty())
	{
		PrintUsage();
		return 2;
	}

	const std::string& mode = positional[0];
	AudioEngine::Init(true);
	CommandRegistry registry;
	AutomationSession session;
	session.HostName = "cli";
	// The GPU is only touched by the first command that renders. Freed before the log it reports to shuts down.
	auto capture = CreateScope<OffscreenCapture>(OffscreenCaptureSpecification{ .ApplicationName = "suevite", .DeviceSelector = commandLine.GetValue("gpu").value_or("") });
	session.Screenshot = [&](const std::filesystem::path& path, uint32_t width, uint32_t height, std::string& outError) {
		return capture->Capture(*session.GetScene(), path, width, height, session.GetDebugView(), session.IsPlaying() && !session.IsSimulating(), outError);
	};
	session.RenderStats = [&](nlohmann::json& outStats, std::string& outError) { return capture->GetStats(outStats, outError); };
	session.GpuMemoryStats = [&] { return capture->GetMemoryStats(); };
	int exitCode = 0;

	auto run = [&](const nlohmann::json& request) {
		const nlohmann::json response = registry.HandleRequest(session, request);
		if (!AllSucceeded(response))
			exitCode = 1;
		return response;
	};

	// Startup: project and scene.
	if (const auto project = commandLine.GetValue("project"))
	{
		const nlohmann::json response = run({ { "command", "project.open" }, { "params", { { "path", *project } } } });
		if (!response.value("ok", false))
		{
			(mode == "mcp" ? std::cerr : std::cout) << Dump(response, 2) << std::endl;
			return 1;
		}
	}
	if (const auto scene = commandLine.GetValue("scene"))
	{
		const nlohmann::json response = run({ { "command", "scene.open" }, { "params", { { "path", *scene } } } });
		if (!response.value("ok", false))
		{
			(mode == "mcp" ? std::cerr : std::cout) << Dump(response, 2) << std::endl;
			return 1;
		}
		// Opening merges instances of prefabs saved since the scene was. That alone must not make a read-only
		// invocation rewrite the scene: it is saved with the session's own edits, if any.
		const nlohmann::json& result = response["result"];
		if (result.value("prefabInstances", 0) > 0)
			std::cerr << "suevite: merged " << result["prefabInstances"].get<size_t>() << " prefab instance(s) saved since the scene was\n";
		if (const auto warnings = result.find("warnings"); warnings != result.end())
			for (const auto& warning : *warnings)
				std::cerr << "suevite: " << warning.get<std::string>() << "\n";
		session.ClearDirty();
	}
	const bool autoSave = commandLine.GetValue("scene").has_value() && !commandLine.HasFlag("no-save");

	if (mode == "mcp")
	{
		McpServer server;
		if (!server.Serve(std::cin, std::cout, registry, session))
			exitCode = 1;
	}
	else if (mode == "serve")
	{
		std::string line;
		while (std::getline(std::cin, line))
		{
			if (line.empty())
				continue;
			const nlohmann::json request = ParseJson(line);
			const nlohmann::json response = request.is_discarded() ? nlohmann::json{ { "ok", false }, { "error", "invalid JSON" } } : run(request);
			std::cout << Dump(response, -1) << std::endl;
		}
	}
	else if (mode == "batch")
	{
		if (positional.size() < 2)
		{
			PrintUsage();
			return 2;
		}
		std::string text;
		if (positional[1] == "-")
			text.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
		else if (auto file = FileSystem::ReadTextFile(FileSystem::PathFromUtf8(positional[1])))
			text = *file;
		else
		{
			std::cerr << "suevite: cannot read '" << positional[1] << "'\n";
			return 2;
		}
		const nlohmann::json requests = ParseJson(text);
		if (requests.is_discarded())
		{
			std::cerr << "suevite: batch input is not valid JSON\n";
			return 2;
		}
		std::cout << Dump(run(requests), 2) << std::endl;
	}
	else
	{
		nlohmann::json params = nlohmann::json::object();
		if (positional.size() >= 2)
		{
			params = ParseJson(positional[1]);
			if (mode == "help" && params.is_discarded())
				params = { { "command", positional[1] } };
			if (params.is_discarded() || !params.is_object())
			{
				std::cerr << "suevite: params must be a JSON object, e.g. '{\"name\": \"Player\"}'\n";
				return 2;
			}
		}
		std::cout << Dump(run({ { "command", mode }, { "params", params } }), 2) << std::endl;
	}

	session.StopPlay();
	if (autoSave && session.IsDirty() && exitCode != 0)
		std::cerr << "suevite: dirty scene was not auto-saved because the session failed\n";
	if (!AutoSave(registry, session, autoSave && exitCode == 0))
		exitCode = 1;
	capture.reset();
	AudioEngine::Shutdown();
	Log::Shutdown();
	return exitCode;
}
