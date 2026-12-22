// Scene and prefab JSON (.bscene / .bprefab) as read from disk: parse, deserialize, lay out the UI and let the
// widgets take a click and a navigation step.
#include "FuzzCommon.h"

#include <Suevite/Core/Input.h>
#include <Suevite/Core/JsonUtils.h>
#include <Suevite/Scene/Entity.h>
#include <Suevite/Scene/Scene.h>
#include <Suevite/Scene/SceneSerializer.h>
#include <Suevite/UI/UIInteraction.h>
#include <Suevite/UI/UILayout.h>

#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
	SueviteFuzz::Init();
	const nlohmann::json json = Suevite::ParseJson(SueviteFuzz::AsText(data, size));
	if (json.is_discarded())
		return 0;

	std::string error;
	{
		Suevite::Scene scene;
		if (Suevite::SceneSerializer::DeserializeScene(scene, json, error))
		{
			// Whatever loaded must serialize and hash again (round trip of accepted input), and lay out its UI.
			Suevite::SceneSerializer::SerializeScene(scene);
			Suevite::SceneSerializer::ComputeStateHash(scene);
			std::vector<Suevite::UIDrawCommand> commands;
			Suevite::UILayout::BuildCommands(scene, { 1920.0f, 1080.0f }, commands);

			Suevite::UIInteraction interaction;
			Suevite::Input::SetMousePosition({ 960.0f, 540.0f });
			Suevite::Input::SetMouseButtonState(Suevite::MouseCode::Left, true);
			Suevite::Input::SetKeyState(Suevite::KeyCode::Tab, true);
			interaction.Update(scene, 1.0f / 60.0f);
			Suevite::Input::EndFrame();
			Suevite::Input::SetMouseButtonState(Suevite::MouseCode::Left, false);
			Suevite::Input::SetKeyState(Suevite::KeyCode::Tab, false);
			Suevite::Input::SetKeyState(Suevite::KeyCode::Right, true);
			interaction.Update(scene, 1.0f / 60.0f);
			Suevite::Input::Reset();
		}
	}
	if (json.is_object() && json.contains("Entities"))
	{
		Suevite::Scene scene;
		Suevite::SceneSerializer::DeserializeEntityTree(scene, json["Entities"], Suevite::Entity(), error);
	}
	return 0;
}
