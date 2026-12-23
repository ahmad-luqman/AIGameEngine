#include "Suevite/UI/UIFonts.h"

#include "Suevite/Core/FileSystem.h"
#include "Suevite/Core/Log.h"
#include "Suevite/Project/Project.h"
#include "Suevite/Scene/Components.h"
#include "Suevite/UI/TrueTypeValidator.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
#include <unordered_map>

namespace Suevite {

	namespace {

		struct FontEntry
		{
			ImFont* Font = nullptr;
			std::string Error;
			// Loaded, but some glyphs draw blank (RepairTrueTypeFont).
			std::string Warning;
			// For a failure: the file's modification time before it was read (nullopt: it did not exist). A
			// change makes the next Get try again, so fixing or adding the file needs no restart.
			std::optional<std::filesystem::file_time_type> FailedStamp;

			bool Failed() const { return Font == nullptr; }
		};

		// Keyed by the resolved file path, so the same file named two ways loads once and another project's
		// file with the same relative path is a different font.
		using FontCache = std::unordered_map<std::string, FontEntry>;
		// Fonts belong to a context's atlas, which keeps them until the context is destroyed. So each context has a cache of
		// its own: emptying it whenever another context takes over would add every font to the atlas again afterwards.
		std::unordered_map<ImGuiContext*, FontCache> s_Caches;

		// Repaired glyphs listed in a warning.
		constexpr size_t MaxListedGlyphs = 5;

		void OnContextShutdown(ImGuiContext* context, ImGuiContextHook*)
		{
			s_Caches.erase(context);
		}

		// The current context's cache. A shutdown hook drops it with the context, so it never holds fonts of a dead atlas
		// (even if a new context reuses the old one's address).
		FontCache& GetCache()
		{
			ImGuiContext* context = ImGui::GetCurrentContext();
			const auto [it, added] = s_Caches.try_emplace(context);
			if (!added || !context)
				return it->second;
			// One hook per context, however often the caches are cleared.
			for (const ImGuiContextHook& hook : context->Hooks)
			{
				if (hook.Type == ImGuiContextHookType_Shutdown && hook.Callback == &OnContextShutdown)
					return it->second;
			}
			ImGuiContextHook hook;
			hook.Type = ImGuiContextHookType_Shutdown;
			hook.Callback = &OnContextShutdown;
			ImGui::AddContextHook(context, &hook);
			return it->second;
		}

		std::filesystem::path ResolveFile(const std::string& path)
		{
			return Project::ResolvePath(path).lexically_normal();
		}

		std::optional<std::filesystem::file_time_type> GetStamp(const std::filesystem::path& file)
		{
			// Archive files never change.
			if (FileSystem::FindMounted(file))
				return std::filesystem::file_time_type{};
			std::error_code error;
			const std::filesystem::file_time_type time = std::filesystem::last_write_time(file, error);
			return error ? std::nullopt : std::optional(time);
		}

		// Reads a font file, refusing anything that is not a regular file of at most MaxTrueTypeFontSize
		// before allocating for it.
		std::optional<std::vector<uint8_t>> ReadFontFile(const std::filesystem::path& file, std::string& outError)
		{
			const std::string name = FileSystem::PathToUtf8(file);
			std::error_code error;
			const std::optional<uint64_t> size = FileSystem::GetRegularFileSize(file, error);
			if (error)
			{
				outError = fmt::format("'{}' could not be read: {}", name, FileSystem::DescribeError(error));
				return std::nullopt;
			}
			if (!size)
			{
				outError = fmt::format("'{}' does not exist or is not a file", name);
				return std::nullopt;
			}
			if (*size > MaxTrueTypeFontSize)
			{
				outError = fmt::format("'{}' is larger than {} MB", name, MaxTrueTypeFontSize / (size_t{ 1024 } * 1024));
				return std::nullopt;
			}
			std::string readError;
			std::optional<std::vector<uint8_t>> data = FileSystem::ReadBinaryFile(file, &readError);
			if (!data)
				outError = fmt::format("'{}' could not be read ({})", name, readError);
			return data;
		}

		// The warning for a font whose broken glyphs were blanked; empty when none were.
		std::string DescribeRepairs(const std::vector<TrueTypeFontCheck::BrokenGlyph>& repaired)
		{
			if (repaired.empty())
				return {};
			std::string glyphs;
			for (size_t i = 0; i < repaired.size() && i < MaxListedGlyphs; i++)
				glyphs += fmt::format("{}glyph {}: {}", i > 0 ? "; " : "", repaired[i].Index, repaired[i].Problem);
			return fmt::format("{} glyph(s) cannot be drawn safely and draw blank ({}{})", repaired.size(), glyphs, repaired.size() > MaxListedGlyphs ? "; ..." : "");
		}

	}

	ImFont* UIFonts::GetDefault()
	{
		ImGuiIO& io = ImGui::GetIO();
		if (io.FontDefault)
			return io.FontDefault;
		if (!io.Fonts->Fonts.empty())
			return io.Fonts->Fonts[0];
		// Not AddFontDefault, which picks the bitmap or the scalable font by the context's style: text must measure and draw
		// the same in every context.
		return io.Fonts->AddFontDefaultVector();
	}

	ImFont* UIFonts::LoadFromMemory(std::vector<uint8_t> data, const std::string& name, std::string& outError, std::string* outWarning)
	{
		std::vector<TrueTypeFontCheck::BrokenGlyph> repaired;
		if (std::string problem = RepairTrueTypeFont(data, &repaired); !problem.empty())
		{
			outError = std::move(problem);
			return nullptr;
		}
		if (std::string warning = DescribeRepairs(repaired); !warning.empty())
		{
			SV_CORE_WARN("UI font '{}': {}", name, warning);
			if (outWarning)
				*outWarning = std::move(warning);
		}

		// ImGui's default font is the atlas's first one: make sure that is the built-in font, not a game font
		// loaded before ImGui's first frame (the editor's own UI would switch to it).
		GetDefault();

		// The atlas reads the data whenever it rasterizes new glyphs, so it takes ownership of a copy.
		void* copy = IM_ALLOC(data.size());
		std::memcpy(copy, data.data(), data.size());
		ImFontConfig config;
		config.FontDataOwnedByAtlas = true;
		std::snprintf(config.Name, sizeof(config.Name), "%s", name.c_str());
		// The size only matters to code that draws with the font's default size; the UI always passes one.
		ImFont* font = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(copy, static_cast<int>(data.size()), UITextComponent::DefaultFontSize, &config);
		if (!font)
		{
			// Unreachable while ImGui asserts on fonts stb rejects; the check should have rejected it first.
			outError = "stb_truetype rejected a font that passed the font check (please report this as a bug)";
			return nullptr;
		}
		// Without U+2026 or U+0085, ImGui builds an ellipsis from the '.' glyph's bitmap and asserts when that
		// glyph has none (a blank or repaired '.'). The game UI never elides text, so it needs no ellipsis:
		// U+0085 then falls back like any other missing character.
		font->EllipsisAutoBake = false;
		return font;
	}

	ImFont* UIFonts::Get(const std::string& path)
	{
		if (path.empty())
			return GetDefault();
		FontCache& fonts = GetCache();
		const std::filesystem::path file = ResolveFile(path);
		const std::string key = FileSystem::PathToUtf8(file);
		auto it = fonts.find(key);
		const bool retry = it != fonts.end() && it->second.Failed() && it->second.FailedStamp != GetStamp(file);
		if (it == fonts.end() || retry)
		{
			FontEntry entry;
			// Taken before reading, so a file saved while it is read is read again next time.
			const std::optional<std::filesystem::file_time_type> stamp = GetStamp(file);
			if (std::optional<std::vector<uint8_t>> data = ReadFontFile(file, entry.Error))
				entry.Font = LoadFromMemory(std::move(*data), path, entry.Error, &entry.Warning);
			if (entry.Failed())
			{
				entry.FailedStamp = stamp;
				SV_CORE_ERROR("UI font '{}': {}; using the built-in font", path, entry.Error);
			}
			it = fonts.insert_or_assign(key, std::move(entry)).first;
		}
		return it->second.Failed() ? GetDefault() : it->second.Font;
	}

	std::string UIFonts::CheckFile(const std::string& path)
	{
		std::string problem;
		std::optional<std::vector<uint8_t>> data = ReadFontFile(ResolveFile(path), problem);
		if (!data)
			return problem;
		std::vector<TrueTypeFontCheck::BrokenGlyph> repaired;
		problem = RepairTrueTypeFont(*data, &repaired);
		return problem.empty() ? DescribeRepairs(repaired) : problem;
	}

	std::string UIFonts::GetError(const std::string& path)
	{
		if (path.empty())
			return {};
		FontCache& fonts = GetCache();
		const std::filesystem::path file = ResolveFile(path);
		auto it = fonts.find(FileSystem::PathToUtf8(file));
		// A failure whose file changed since is tried again on the next Get: it is no longer the error.
		if (it == fonts.end() || (it->second.Failed() && it->second.FailedStamp != GetStamp(file)))
			return {};
		return it->second.Error;
	}

	std::string UIFonts::GetWarning(const std::string& path)
	{
		if (path.empty())
			return {};
		FontCache& fonts = GetCache();
		auto it = fonts.find(FileSystem::PathToUtf8(ResolveFile(path)));
		return it != fonts.end() ? it->second.Warning : std::string();
	}

	void UIFonts::Clear()
	{
		s_Caches.clear();
	}

}
