#include "Suevite/Automation/McpServer.h"

#include "Suevite/Asset/ImageUtils.h"
#include "Suevite/Automation/AutomationLimits.h"
#include "Suevite/Automation/CommandRegistry.h"
#include "Suevite/Automation/CommandSchema.h"
#include "Suevite/Core/Base64.h"
#include "Suevite/Core/FileSystem.h"
#include "Suevite/Core/JsonUtils.h"
#include "Suevite/Core/Log.h"

#include <istream>
#include <ostream>

namespace Suevite {

	using json = nlohmann::json;

	namespace {

		// Models scale larger pictures down themselves, after the client has carried every byte, and refuse images over 5 MB,
		// which base64 makes of 3.75 MB.
		constexpr uint32_t MaxImageSide = 1568;
		constexpr size_t MaxImageBytes = size_t{ 3500 } * 1024;

		json TextContent(std::string text)
		{
			return { { "type", "text" }, { "text", std::move(text) } };
		}

		// Adds the images a result names to its content. The command has run, so one that cannot be attached is only noted.
		void AttachImages(const CommandInfo& command, const json& result, json& content)
		{
			for (const std::string& field : command.ImageResults)
			{
				const auto path = result.find(field);
				if (path == result.end() || !path->is_string())
					continue;
				std::string error;
				const std::optional<ImagePreview> preview = MakeImagePreview(FileSystem::PathFromUtf8(path->get<std::string>()), MaxImageSide, MaxImageBytes, error);
				if (!preview)
				{
					content.push_back(TextContent(fmt::format("The image in '{}' is not attached: {}", field, error)));
					continue;
				}
				content.push_back({ { "type", "image" }, { "data", EncodeBase64(preview->Png) }, { "mimeType", "image/png" } });
				if (preview->IsScaled())
					content.push_back(TextContent(fmt::format("The image in '{}' is attached at {}x{}; the file has {}x{} pixels.", field, preview->Width, preview->Height, preview->SourceWidth, preview->SourceHeight)));
			}
		}

	}

	bool McpServer::Serve(std::istream& input, std::ostream& output, const CommandRegistry& registry, AutomationSession& session)
	{
		std::string line;
		char byte;
		while (input.get(byte))
		{
			if (byte != '\n')
			{
				if (line.size() == MaxAutomationLineBytes)
				{
					SV_CORE_ERROR("MCP: request exceeds {} byte frame limit", MaxAutomationLineBytes);
					return false;
				}
				line.push_back(byte);
				continue;
			}
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			if (const auto response = HandleRequest(registry, session, ParseJson(line)))
				output << response->dump(-1, ' ', false, json::error_handler_t::replace) << std::endl;
			line.clear();
			if (!output)
			{
				SV_CORE_ERROR("MCP: failed to write response to stdout");
				return false;
			}
		}
		// A trailing partial frame is never executed: stdio messages must end in a newline.
		if (!input.eof() || input.bad())
		{
			SV_CORE_ERROR("MCP: failed to read stdin");
			return false;
		}
		if (!line.empty())
		{
			SV_CORE_ERROR("MCP: incomplete final frame (missing newline)");
			return false;
		}
		if (!output)
		{
			SV_CORE_ERROR("MCP: stdout is unavailable");
			return false;
		}
		return true;
	}

	json McpServer::Error(const json& id, int code, const std::string& message)
	{
		return { { "jsonrpc", "2.0" }, { "id", id }, { "error", { { "code", code }, { "message", message } } } };
	}

	std::optional<json> McpServer::HandleRequest(const CommandRegistry& registry, AutomationSession& session, const json& request)
	{
		if (request.is_discarded())
			return Error(nullptr, -32700, "Parse error");
		if (!request.is_object())
			return Error(nullptr, -32600, "Expected a JSON-RPC request object (batches are not supported)");
		const bool hasID = request.contains("id");
		const json id = request.value("id", json());
		// The server issues no requests, so unsolicited client responses have nothing to complete.
		// Never answer a response with another response (which could create an error loop).
		if (hasID && request.value("jsonrpc", json()) == "2.0" && !request.contains("method") && (request.contains("result") != request.contains("error")))
			return std::nullopt;
		if (hasID && !id.is_string() && !id.is_number_integer())
			return Error(nullptr, -32600, "Request id must be a string or integer");
		if (!request.contains("jsonrpc") || request["jsonrpc"] != "2.0" || !request.contains("method") || !request["method"].is_string())
			return Error(id, -32600, "Expected jsonrpc 2.0 and a string method");
		const std::string method = request["method"].get<std::string>();
		const json params = request.value("params", json::object());
		// Notifications must not receive a reply, even if their method/parameters are unsupported.
		if (!hasID)
		{
			if (method == "notifications/initialized" && params.is_object() && m_State == State::Initializing)
				m_State = State::Ready;
			return std::nullopt;
		}
		if (!params.is_object())
			return Error(id, -32602, "params must be an object");
		const auto result = [&](json value) { return json{ { "jsonrpc", "2.0" }, { "id", id }, { "result", std::move(value) } }; };
		if (method == "ping")
			return result(json::object());
		if (method == "initialize")
		{
			if (m_State != State::New)
				return Error(id, -32600, "Connection is already initialized");
			if (!params.contains("protocolVersion") || !params["protocolVersion"].is_string() || !params.contains("capabilities") || !params["capabilities"].is_object() || !params.contains("clientInfo") || !params["clientInfo"].is_object())
				return Error(id, -32602, "initialize requires protocolVersion, capabilities and clientInfo");
			const auto& client = params["clientInfo"];
			if (!client.contains("name") || !client["name"].is_string() || !client.contains("version") || !client["version"].is_string())
				return Error(id, -32602, "clientInfo requires string name and version");
			m_State = State::Initializing;
			return result({ { "protocolVersion", ProtocolVersion }, { "capabilities", { { "tools", json::object() } } }, { "serverInfo", { { "name", "suevite" }, { "version", SV_VERSION } } } });
		}
		if (m_State != State::Ready)
			return Error(id, -32600, "Initialize the connection and send notifications/initialized first");
		if (method == "tools/list")
		{
			if (params.contains("cursor"))
				return Error(id, -32602, "This server returns all tools in one page; omit cursor");
			json tools = json::array();
			for (const auto& [name, command] : registry.GetCommands())
			{
				json schema = command.InputSchema;
				if (!command.ImageResults.empty())
					schema["properties"][IncludeImageArgument] = CommandSchema::Boolean("attach the image to the result, scaled down when large (default true); false returns only its path");
				tools.push_back({ { "name", name }, { "description", command.Description }, { "inputSchema", std::move(schema) } });
			}
			return result({ { "tools", std::move(tools) } });
		}
		if (method == "tools/call")
		{
			if (!params.contains("name") || !params["name"].is_string() || (params.contains("arguments") && !params["arguments"].is_object()))
				return Error(id, -32602, "tools/call requires a string name and object arguments");
			const std::string name = params["name"].get<std::string>();
			const CommandInfo* command = registry.Find(name);
			if (!command)
				return Error(id, -32602, "Unknown tool: " + name);
			json arguments = params.value("arguments", json::object());
			bool includeImage = !command->ImageResults.empty();
			if (const auto option = arguments.find(IncludeImageArgument); includeImage && option != arguments.end())
			{
				if (!option->is_boolean())
					return result({ { "content", json::array({ TextContent("parameter 'includeImage' must be a boolean") }) }, { "isError", true } });
				includeImage = option->get<bool>();
				arguments.erase(option);
			}
			const json response = registry.HandleRequest(session, { { "command", name }, { "params", std::move(arguments) } });
			const bool ok = response["ok"].get<bool>();
			const json& value = response[ok ? "result" : "error"];
			json output = { { "content", json::array({ TextContent(ok ? value.dump(-1, ' ', false, json::error_handler_t::replace) : value.get<std::string>()) }) }, { "isError", !ok } };
			// Of a failure too: how a comparison differs matters most when it fails.
			if (const auto images = response.find("result"); includeImage && images != response.end() && images->is_object())
				AttachImages(*command, *images, output["content"]);
			if (ok && value.is_object())
				output["structuredContent"] = value;
			return result(std::move(output));
		}
		return Error(id, -32601, "Method not found: " + method);
	}

}
