#include "Suevite/Physics/PoseInterpolation.h"

#include "Suevite/Core/Assert.h"

namespace Suevite {

	void PoseInterpolation::Record(entt::entity entity, const TransformComponent& before, const TransformComponent& after, bool rotates)
	{
		SV_CORE_ASSERT(m_Shown == 0, "physics must not step while poses are shown");
		const bool turned = rotates && before.Rotation != after.Rotation;
		if (before.Translation == after.Translation && !turned)
			return;
		Pose& pose = m_Poses.emplace_back();
		pose.Entity = entity;
		pose.Rotates = turned;
		pose.PreviousTranslation = before.Translation;
		pose.Translation = after.Translation;
		pose.PreviousRotation = before.Rotation;
		pose.Rotation = after.Rotation;
	}

	void PoseInterpolation::Pose::MoveTo(const glm::vec3& translation)
	{
		PreviousTranslation += translation - Translation;
		Translation = translation;
	}

	void PoseInterpolation::Pose::TurnTo(const glm::quat& rotation)
	{
		PreviousRotation = rotation;
		Rotation = rotation;
	}

	void PoseInterpolation::Show(entt::registry& registry, float fraction)
	{
		if (m_Shown++ > 0)
			return;
		for (Pose& pose : m_Poses)
		{
			auto* transform = registry.valid(pose.Entity) ? registry.try_get<TransformComponent>(pose.Entity) : nullptr;
			if (!transform)
				continue;
			// Moved since the step, by a script or a network correction.
			if (transform->Translation != pose.Translation)
				pose.MoveTo(transform->Translation);
			pose.ShownTranslation = glm::mix(pose.PreviousTranslation, pose.Translation, fraction);
			transform->Translation = pose.ShownTranslation;
			if (!pose.Rotates)
				continue;
			if (transform->Rotation != pose.Rotation)
				pose.TurnTo(transform->Rotation);
			pose.ShownRotation = Math::Slerp(pose.PreviousRotation, pose.Rotation, fraction);
			transform->Rotation = pose.ShownRotation;
		}
	}

	void PoseInterpolation::Hide(entt::registry& registry)
	{
		SV_CORE_ASSERT(m_Shown > 0, "Hide without Show");
		if (--m_Shown > 0)
			return;
		for (Pose& pose : m_Poses)
		{
			auto* transform = registry.valid(pose.Entity) ? registry.try_get<TransformComponent>(pose.Entity) : nullptr;
			if (!transform)
				continue;
			if (transform->Translation == pose.ShownTranslation)
				transform->Translation = pose.Translation;
			else
				pose.MoveTo(transform->Translation);
			if (!pose.Rotates)
				continue;
			if (transform->Rotation == pose.ShownRotation)
				transform->Rotation = pose.Rotation;
			else
				pose.TurnTo(transform->Rotation);
		}
	}

}
