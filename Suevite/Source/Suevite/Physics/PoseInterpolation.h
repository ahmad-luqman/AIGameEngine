#pragma once

#include "Suevite/Scene/Components.h"

#include <entt/entt.hpp>

#include <vector>

namespace Suevite {

	// Shows entities that physics moves between their last two fixed steps, so motion is smooth at any frame rate. While
	// shown, their TransformComponents hold the pose in between; otherwise they hold the simulated one, bit for bit, which is
	// all that physics, networking, saves and gameplay before the step ever see. Used through Scene::ShownPoses.
	class PoseInterpolation
	{
	public:
		// Forgets the previous step: what this step does not move is shown where it is.
		void BeginStep() { m_Poses.clear(); }
		// A pose the step wrote. Without `rotates` only the translation is interpolated: scripts turn characters every frame.
		void Record(entt::entity entity, const TransformComponent& before, const TransformComponent& after, bool rotates);

		// Shows the poses `fraction` (0..1) of the way through the last step, until the matching Hide. Calls nest.
		void Show(entt::registry& registry, float fraction);
		// Puts the simulated poses back. What something wrote while the poses were shown is kept as it was written.
		void Hide(entt::registry& registry);

	private:
		struct Pose
		{
			entt::entity Entity = entt::null;
			bool Rotates = false;
			glm::vec3 PreviousTranslation = glm::vec3(0.0f);
			glm::vec3 Translation = glm::vec3(0.0f);
			glm::vec3 ShownTranslation = glm::vec3(0.0f);
			glm::quat PreviousRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			glm::quat ShownRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

			// Takes over a translation something else wrote. The last step's movement goes on from there.
			void MoveTo(const glm::vec3& translation);
			void TurnTo(const glm::quat& rotation);
		};
		std::vector<Pose> m_Poses;
		int m_Shown = 0;
	};

}
