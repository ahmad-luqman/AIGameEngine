#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace Suevite {

	// The secret a client of the editor's automation server sends first. Every start makes a new one and leaves it in a file
	// that only the user's account can read, so other accounts on the computer, and web pages, cannot run commands. Programs
	// running as the user can read the file: they could already do whatever the editor can.
	class AutomationToken
	{
	public:
		// 32 random bytes as hexadecimal text; empty when the system has no random numbers to give.
		static AutomationToken Create();
		// Where the editor listening on `port` leaves its token: <user data>/SueviteEditor/Automation/<port>.token.
		static std::optional<std::filesystem::path> GetFile(uint16_t port, std::string& outError);

		AutomationToken() = default;
		~AutomationToken() { Withdraw(); }
		AutomationToken(AutomationToken&& other) noexcept;
		AutomationToken& operator=(AutomationToken&& other) noexcept;
		AutomationToken(const AutomationToken&) = delete;
		AutomationToken& operator=(const AutomationToken&) = delete;

		const std::string& GetText() const { return m_Text; }
		// Writes the file, replacing what an editor that crashed left there. Only while listening on the port, which makes
		// the file this process's own.
		bool Publish(uint16_t port, std::string& outError);
		// Deletes the published file, if any. Before the port is given up.
		void Withdraw();

	private:
		std::string m_Text;
		std::filesystem::path m_File;
	};

}
