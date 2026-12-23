#pragma once

#include <nlohmann/json.hpp>

#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Suevite {

	class AutomationSession;

	// The argument MCP adds to commands with ImageResults, which their own parameters therefore cannot use.
	inline constexpr const char* IncludeImageArgument = "includeImage";

	// Thrown by command handlers to report a user-facing error (bad parameters, missing entity...).
	class CommandError : public std::runtime_error
	{
	public:
		using std::runtime_error::runtime_error;
		// A failure that still has something to show, such as a comparison that found a difference.
		CommandError(const std::string& message, nlohmann::json result)
			: std::runtime_error(message)
			, m_Result(std::make_shared<const nlohmann::json>(std::move(result)))
		{
		}

		// Null without one.
		const nlohmann::json* GetResult() const { return m_Result.get(); }

	private:
		// Shared, so that copying the exception cannot throw.
		std::shared_ptr<const nlohmann::json> m_Result;
	};

	// Boundary commands cannot run inside an editor transaction; history controls never author edits.
	enum class CommandPolicy
	{
		Normal,
		EditBoundary,
		HistoryControl
	};

	struct CommandInfo
	{
		std::string Name;
		std::string Description;
		// The same schema validates requests and is published by help and MCP tools/list.
		nlohmann::json InputSchema;
		std::function<nlohmann::json(AutomationSession&, const nlohmann::json&)> Handler;
		CommandPolicy Policy = CommandPolicy::Normal;
		// Fields of the result that may hold the path of an image the command has finished writing. MCP attaches those
		// images (McpServer), so an agent sees them without reading files.
		std::vector<std::string> ImageResults = {};
	};

	// The automation API: named commands taking and returning JSON. Used by the suevite CLI and by the
	// editor's TCP server, so AI agents (and scripts) can build games without the GUI.
	//
	// Protocol (one request):   { "id": <any>, "command": "entity.create", "params": { ... } }
	// Response:                 { "id": <same>, "ok": true, "result": { ... } }
	//                           { "id": <same>, "ok": false, "error": "message" }
	// A JSON array of requests is executed in order and answered with an array of responses.
	// A request with "expectError": "<text>" (for tests) succeeds only if the command fails with an error
	// containing <text>; the response then has "ok": true and the error as "expectedError".
	class CommandRegistry
	{
	public:
		CommandRegistry();

		// Logs and rejects invalid or duplicate definitions without replacing an existing command.
		bool Register(CommandInfo command);
		const CommandInfo* Find(const std::string& name) const;
		const std::map<std::string, CommandInfo>& GetCommands() const { return m_Commands; }

		nlohmann::json Execute(AutomationSession& session, const std::string& command, const nlohmann::json& params) const;
		// Handles a request object or an array of requests (see protocol above).
		nlohmann::json HandleRequest(AutomationSession& session, const nlohmann::json& request) const;

	private:
		std::map<std::string, CommandInfo> m_Commands;
	};

	// Registers every engine command (project, scene, entity, component, prefab, asset, script, play,
	// input, render, log, assertions, events). Defined in BuiltinCommands.cpp.
	void RegisterBuiltinCommands(CommandRegistry& registry);

}
