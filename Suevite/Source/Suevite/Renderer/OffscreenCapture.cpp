#include "Suevite/Renderer/OffscreenCapture.h"

#include "Suevite/ImGui/GameUIOverlay.h"
#include "Suevite/Renderer/DebugDraw.h"
#include "Suevite/Renderer/GraphicsDevice.h"
#include "Suevite/Renderer/RenderUtils.h"
#include "Suevite/Renderer/SceneRenderer.h"
#include "Suevite/Renderer/VulkanLoader.h"
#include "Suevite/Scene/Scene.h"
#include "Suevite/UI/UIFonts.h"

#include <imgui.h>
#include <nlohmann/json.hpp>

#include <optional>
#include <utility>

namespace Suevite {

	namespace {

		// The device's own images are never drawn into: captures render into the scene renderer's output.
		constexpr uint32_t DeviceImageSize = 16;

		// Makes a context current for its lifetime. Headless text measurement uses a context of its own while none is
		// current, and must go on doing so between captures, so that taking one cannot change how a game lays out its text.
		class ImGuiContextScope
		{
		public:
			explicit ImGuiContextScope(ImGuiContext* context)
				: m_Previous(ImGui::GetCurrentContext())
			{
				ImGui::SetCurrentContext(context);
			}
			~ImGuiContextScope() { ImGui::SetCurrentContext(m_Previous); }
			ImGuiContextScope(const ImGuiContextScope&) = delete;
			ImGuiContextScope& operator=(const ImGuiContextScope&) = delete;

		private:
			ImGuiContext* m_Previous;
		};

	}

	struct OffscreenCapture::Impl
	{
		Scope<GraphicsDevice> Device;
		Scope<SceneRenderer> Renderer;
		ImGuiContext* UIContext = nullptr;
		ImGuiRenderer UIRenderer;
		bool HasRendered = false;

		Impl() = default;
		Impl(const Impl&) = delete;
		Impl& operator=(const Impl&) = delete;
		~Impl()
		{
			if (Device)
				Device->WaitIdle();
			if (UIContext)
			{
				{
					// Also after a failed Init, which leaves what it had created: nothing may outlive the device.
					const ImGuiContextScope scope(UIContext);
					UIRenderer.Shutdown();
				}
				ImGui::DestroyContext(UIContext);
			}
			Renderer.reset();
			Device.reset();
			VulkanLoader::Unload();
		}

		bool Initialize(const OffscreenCaptureSpecification& specification, std::string& outError)
		{
			if (!VulkanLoader::Load())
			{
				outError = "rendering needs Vulkan, and no Vulkan loader was found (see the log)";
				return false;
			}
			GraphicsDeviceSpecification deviceSpecification;
			deviceSpecification.ApplicationName = specification.ApplicationName;
			deviceSpecification.EnableValidation = specification.EnableValidation;
			deviceSpecification.DeviceSelector = specification.DeviceSelector;
			Device = GraphicsDevice::CreateOffscreen(DeviceImageSize, DeviceImageSize, deviceSpecification);
			if (!Device)
			{
				outError = "rendering needs a GPU with Vulkan 1.3, and none could be used (see the log)";
				return false;
			}
			Renderer = CreateScope<SceneRenderer>(Device->GetDevice(), SceneRendererSpecification{ .Memory = &Device->GetMemory() });
			if (!Renderer->Initialize())
			{
				outError = "renderer initialization failed (see the log)";
				return false;
			}

			// Creating a context makes it current if none is.
			ImGuiContext* previous = ImGui::GetCurrentContext();
			UIContext = ImGui::CreateContext();
			ImGui::SetCurrentContext(previous);
			const ImGuiContextScope scope(UIContext);
			ImGui::GetIO().IniFilename = nullptr;
			// Before the first frame, which would add a default font of its own choice.
			UIFonts::GetDefault();
			if (UIRenderer.Init(Device->GetDevice(), false))
				return true;
			outError = "game UI renderer initialization failed (see the log)";
			return false;
		}

		bool Render(Scene& scene, const RenderCamera& camera, uint32_t width, uint32_t height, RendererDebugView debugView, bool includeImmediateUI)
		{
			Renderer->SetRenderScale(scene.GetEffectiveGraphicsSettings().RenderScale);
			Renderer->SetViewportSize(width, height);
			{
				const ScopedDebugView scopedDebugView(scene, debugView);
				// Nothing else draws the scripts' debug lines here, and the editor's screenshots leave them out.
				const DebugLineStash stash;
				Renderer->ResetExposure();
				Renderer->Render(scene, camera, 0.0f);
			}
			if (Renderer->GetStatistics().Failed)
				return false;
			if (debugView != RendererDebugView::None)
				return true;

			const ImGuiContextScope scope(UIContext);
			ImGuiIO& io = ImGui::GetIO();
			io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
			io.DeltaTime = 1.0f / 60.0f;
			ImGui::NewFrame();
			DrawGameUIOverlay(UIRenderer, Device->GetDevice(), scene, *Renderer, width, height, includeImmediateUI);
			ImGui::EndFrame();
			return true;
		}
	};

	OffscreenCapture::OffscreenCapture(OffscreenCaptureSpecification specification)
		: m_Specification(std::move(specification))
	{
	}

	OffscreenCapture::~OffscreenCapture() = default;

	bool OffscreenCapture::EnsureInitialized(std::string& outError)
	{
		if (m_Impl)
			return true;
		auto impl = CreateScope<Impl>();
		if (!impl->Initialize(m_Specification, outError))
			return false;
		m_Impl = std::move(impl);
		return true;
	}

	bool OffscreenCapture::Capture(Scene& scene, const std::filesystem::path& path, uint32_t width, uint32_t height, RendererDebugView debugView, bool includeImmediateUI, std::string& outError)
	{
		// Before the device: a scene that cannot be rendered should say so without a GPU too.
		const std::optional<RenderCamera> camera = GetPrimaryRenderCamera(scene, width, height);
		if (!camera)
		{
			outError = "the scene has no primary camera; add an entity with a Camera component whose Primary is true";
			return false;
		}
		if (!EnsureInitialized(outError))
			return false;
		if (!m_Impl->Device->BeginFrame())
		{
			outError = "the offscreen device cannot start a frame (see the log)";
			return false;
		}
		bool saved = false;
		m_Impl->HasRendered = m_Impl->Render(scene, *camera, width, height, debugView, includeImmediateUI);
		if (m_Impl->HasRendered)
			saved = SaveScreenshot(*m_Impl->Renderer, path, outError);
		else
			outError = "capture render failed; see the renderer error in the log";
		// The renderer frees replaced assets every few hundred frames, which are captures here: far apart, and long enough to
		// fill the GPU's memory with old versions of an asset someone is working on.
		m_Impl->Renderer->GetResources().CollectGarbage();
		// Presents nothing here, but frees what the frame no longer uses.
		m_Impl->Device->Present();
		return saved;
	}

	nlohmann::json OffscreenCapture::GetMemoryStats() const
	{
		return m_Impl ? ToJson(m_Impl->Device->GetMemory().GetStatistics()) : nlohmann::json();
	}

	bool OffscreenCapture::GetStats(nlohmann::json& outStats, std::string& outError) const
	{
		if (!m_Impl || !m_Impl->HasRendered)
		{
			outError = "nothing has been rendered yet; without a window the statistics are the last render.screenshot's or render.compare's";
			return false;
		}
		outStats = GetRenderStats(*m_Impl->Renderer);
		if (m_Impl->Device->IsValidationActive())
			outStats["validationErrors"] = m_Impl->Device->GetValidationErrorCount();
		else
			outStats["validationErrors"] = nullptr;
		return true;
	}

}
