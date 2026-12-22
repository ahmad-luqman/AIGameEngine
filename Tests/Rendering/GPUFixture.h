#pragma once

#include <doctest/doctest.h>

#include <Suevite/Core/Log.h>
#include <Suevite/Renderer/GraphicsDevice.h>
#include <Suevite/Renderer/VulkanLoader.h>

// Offscreen fixture shared by GPU tests; missing Vulkan or validation is a failure, not a skip.
inline Suevite::Scope<Suevite::GraphicsDevice> CreateTestGraphics()
{
	Suevite::Log::Init();
	REQUIRE(Suevite::VulkanLoader::Load());
	Suevite::GraphicsDeviceSpecification spec;
	spec.EnableValidation = true;
	auto graphics = Suevite::GraphicsDevice::CreateOffscreen(64, 64, spec);
	REQUIRE(graphics);
	REQUIRE(graphics->IsValidationActive());
	return graphics;
}
