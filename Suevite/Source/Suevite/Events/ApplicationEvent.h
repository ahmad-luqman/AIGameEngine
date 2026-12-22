#pragma once

#include "Suevite/Events/Event.h"

#include <filesystem>
#include <string>
#include <vector>

namespace Suevite {

	class WindowResizeEvent : public Event
	{
	public:
		WindowResizeEvent(uint32_t width, uint32_t height)
			: m_Width(width)
			, m_Height(height)
		{
		}

		uint32_t GetWidth() const { return m_Width; }
		uint32_t GetHeight() const { return m_Height; }

		std::string ToString() const override
		{
			return "WindowResizeEvent: " + std::to_string(m_Width) + ", " + std::to_string(m_Height);
		}

		SV_EVENT_CLASS_TYPE(WindowResize)
		SV_EVENT_CLASS_CATEGORY(EventCategoryApplication)

	private:
		uint32_t m_Width = 0;
		uint32_t m_Height = 0;
	};

	class WindowCloseEvent : public Event
	{
	public:
		SV_EVENT_CLASS_TYPE(WindowClose)
		SV_EVENT_CLASS_CATEGORY(EventCategoryApplication)
	};

	class WindowFocusEvent : public Event
	{
	public:
		SV_EVENT_CLASS_TYPE(WindowFocus)
		SV_EVENT_CLASS_CATEGORY(EventCategoryApplication)
	};

	class WindowLostFocusEvent : public Event
	{
	public:
		SV_EVENT_CLASS_TYPE(WindowLostFocus)
		SV_EVENT_CLASS_CATEGORY(EventCategoryApplication)
	};

	// Files dragged onto the window.
	class WindowDropEvent : public Event
	{
	public:
		explicit WindowDropEvent(std::vector<std::filesystem::path> paths)
			: m_Paths(std::move(paths))
		{
		}

		const std::vector<std::filesystem::path>& GetPaths() const { return m_Paths; }

		SV_EVENT_CLASS_TYPE(WindowDrop)
		SV_EVENT_CLASS_CATEGORY(EventCategoryApplication)

	private:
		std::vector<std::filesystem::path> m_Paths;
	};

}
