#include "Suevite/Automation/AutomationToken.h"

#include "Suevite/Automation/EditorPreferences.h"
#include "Suevite/Core/FileSystem.h"
#include "Suevite/Core/Log.h"

#include <spdlog/fmt/fmt.h>

#include <exception>
#include <random>
#include <system_error>
#include <utility>

namespace Suevite {

	AutomationToken AutomationToken::Create()
	{
		AutomationToken token;
		try
		{
			// The operating system's cryptographic generator with every standard library Suevite builds with.
			std::random_device random;
			for (int i = 0; i < 8; i++)
				token.m_Text += fmt::format("{:08x}", static_cast<uint32_t>(random()));
		}
		catch (const std::exception& e)
		{
			SV_CORE_ERROR("Automation: no random numbers for an access token: {}", e.what());
			token.m_Text.clear();
		}
		return token;
	}

	std::optional<std::filesystem::path> AutomationToken::GetFile(uint16_t port, std::string& outError)
	{
		const auto directory = EditorPreferences::GetDirectory(outError);
		if (!directory)
			return std::nullopt;
		return *directory / "Automation" / fmt::format("{}.token", port);
	}

	AutomationToken::AutomationToken(AutomationToken&& other) noexcept
		: m_Text(std::exchange(other.m_Text, {}))
		, m_File(std::exchange(other.m_File, {}))
	{
	}

	AutomationToken& AutomationToken::operator=(AutomationToken&& other) noexcept
	{
		if (this != &other)
		{
			Withdraw();
			m_Text = std::exchange(other.m_Text, {});
			m_File = std::exchange(other.m_File, {});
		}
		return *this;
	}

	bool AutomationToken::Publish(uint16_t port, std::string& outError)
	{
		if (m_Text.empty())
		{
			outError = "there is no access token to protect it with";
			return false;
		}
		const auto file = GetFile(port, outError);
		if (!file || !FileSystem::WritePrivateTextFile(*file, m_Text + "\n", outError))
			return false;
		m_File = *file;
		return true;
	}

	void AutomationToken::Withdraw()
	{
		if (m_File.empty())
			return;
		std::error_code error;
		std::filesystem::remove(m_File, error);
		if (error)
			SV_CORE_WARN("Automation: cannot delete the access token '{}': {}", FileSystem::PathToUtf8(m_File), FileSystem::DescribeError(error));
		m_File.clear();
	}

}
