#include <doctest/doctest.h>

#include <Suevite/Core/Log.h>
#include <Suevite/Physics/PhysicsLayers.h>
#include <Suevite/Physics/PhysicsWorld.h>
#include <Suevite/Project/Project.h>
#include <Suevite/Renderer/RenderUtils.h>
#include <Suevite/Scene/ComponentRegistry.h>
#include <Suevite/Scene/Entity.h>
#include <Suevite/Scene/Scene.h>
#include <Suevite/Scripting/ScriptEngine.h>

#include "TestUtils.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <string>

using namespace Suevite;

namespace {

	constexpr float Step = 1.0f / 60.0f;
	// The capsule's half height plus radius: where the centre rests above the ground. Jolt keeps the
	// character a small padding (2 cm) above it.
	constexpr float StandingHeight = 1.0f;

	Entity CreateGround(Scene& scene)
	{
		Entity ground = scene.CreateEntity("Ground");
		ground.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
		ground.AddComponent<RigidBodyComponent>();
		ground.AddComponent<BoxColliderComponent>().HalfExtents = { 50.0f, 0.5f, 50.0f };
		return ground;
	}

	Entity CreateStaticBox(Scene& scene, const std::string& name, const glm::vec3& position, const glm::vec3& halfExtents)
	{
		Entity box = scene.CreateEntity(name);
		box.GetTransform().Translation = position;
		box.AddComponent<RigidBodyComponent>();
		box.AddComponent<BoxColliderComponent>().HalfExtents = halfExtents;
		return box;
	}

	// A 2 m tall capsule character (radius 0.5) centred on its entity.
	Entity CreateCharacter(Scene& scene, const glm::vec3& position)
	{
		Entity character = scene.CreateEntity("Character");
		character.GetTransform().Translation = position;
		character.AddComponent<CapsuleColliderComponent>();
		character.AddComponent<CharacterControllerComponent>();
		return character;
	}

	void Simulate(Scene& scene, float seconds, const std::function<void()>& everyFrame = {})
	{
		const int frames = static_cast<int>(std::lround(seconds / Step));
		for (int i = 0; i < frames; i++)
		{
			if (everyFrame)
				everyFrame();
			scene.OnUpdate(Step);
		}
	}

	// Replaces the component through the registry, as SetComponent and component.set do.
	void SetController(Entity entity, const std::function<void(CharacterControllerComponent&)>& change)
	{
		CharacterControllerComponent controller = entity.GetComponent<CharacterControllerComponent>();
		change(controller);
		entity.AddOrReplaceComponent<CharacterControllerComponent>(controller);
	}

	Entity AddScripted(Scene& scene, const std::string& name, const std::string& script)
	{
		Entity entity = scene.CreateEntity(name);
		entity.AddComponent<ScriptComponent>().Script = script;
		return entity;
	}

	nlohmann::json Field(Scene& scene, Entity entity, const std::string& name)
	{
		return scene.GetScriptEngine()->GetInstanceField(entity, name).value_or(nlohmann::json());
	}

	glm::vec3 Position(Entity entity)
	{
		return entity.GetTransform().Translation;
	}

}

TEST_SUITE("Physics")
{
	TEST_CASE("A character falls, lands on the ground and reports it")
	{
		Scene scene;
		CreateGround(scene);
		Entity character = CreateCharacter(scene, { 0.0f, 4.0f, 0.0f });

		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		CHECK(physics.HasCharacter(character));
		CHECK(physics.GetCharacterCount() == 1);
		// The character is not a rigid body.
		CHECK(physics.GetBodyCount() == 1);
		CHECK_FALSE(physics.HasBody(character));

		Simulate(scene, 0.5f);
		// Free fall: 4 - 0.5 * 9.81 * 0.25 ~= 2.77
		CHECK(Position(character).y == doctest::Approx(2.77f).epsilon(0.03));
		CHECK_FALSE(physics.IsCharacterGrounded(character));
		CHECK_FALSE(physics.GetCharacterGroundNormal(character).has_value());
		CHECK(physics.GetLinearVelocity(character).y < -4.0f);

		Simulate(scene, 1.5f);
		CHECK(Position(character).y == doctest::Approx(StandingHeight).epsilon(0.03));
		CHECK(physics.IsCharacterGrounded(character));
		const auto normal = physics.GetCharacterGroundNormal(character);
		REQUIRE(normal.has_value());
		CHECK(normal->y == doctest::Approx(1.0f).epsilon(0.001));
		CHECK(glm::length(physics.GetLinearVelocity(character)) < 0.05f);

		// Queries and other bodies see the character through its inner body.
		const auto hit = physics.Raycast({ 0.0f, 5.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 10.0f);
		REQUIRE(hit.has_value());
		CHECK(hit->EntityID == character.GetUUID());
		CHECK(physics.OverlapSphere({ 0.0f, 1.0f, 0.0f }, 0.1f) == std::vector<UUID>{ character.GetUUID() });
		scene.OnSimulationStop();
	}

	TEST_CASE("OnLateUpdate and the camera see an interpolated character where the frame shows it")
	{
		SueviteTest::TempProject temp("CharacterInterpolation");
		REQUIRE(temp.IsValid());
		Project::GetActive()->GetConfig().InterpolatePhysics = true;
		temp.WriteFile("Assets/Scripts/Walker.lua", R"(local W = {}
function W:OnUpdate(dt)
	self.Entity:Move(Vec3(6, 0, 0))
	self.Turn = Quat.FromEuler(Vec3(0, Time.GetElapsed(), 0))
	self.Entity.Rotation = self.Turn
end
function W:OnLateUpdate(dt)
	self.Late = self.Entity.Translation.x
	-- Only its place is interpolated: a turn shows in the frame that made it.
	local now = self.Entity.Rotation
	self.Turned = now.y * self.Turn.y + now.w * self.Turn.w > 0.999999
end
return W)");
		Scene scene;
		CreateGround(scene);
		Entity walker = CreateCharacter(scene, { 0.0f, 1.02f, 0.0f });
		walker.AddComponent<ScriptComponent>().Script = "Assets/Scripts/Walker.lua";
		Entity camera = scene.CreateEntity("Camera");
		camera.AddComponent<CameraComponent>().Primary = true;
		REQUIRE(scene.SetParent(camera, walker));
		scene.OnRuntimeStart();
		const float frame = 1.0f / 144.0f;
		for (int i = 0; i < 30; i++)
			scene.OnUpdate(frame);
		float late = Field(scene, walker, "Late").get<float>();
		for (int i = 0; i < 50; i++)
		{
			scene.OnUpdate(frame);
			const float next = Field(scene, walker, "Late").get<float>();
			CHECK(next - late == doctest::Approx(6.0f * frame).epsilon(0.02));
			late = next;
			const auto view = GetPrimaryRenderCamera(scene, 64, 64);
			REQUIRE(view.has_value());
			CHECK(view->Position.x == doctest::Approx(late).epsilon(0.001));
			CHECK(Field(scene, walker, "Turned") == true);
		}
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("Move walks the character, which stops at walls and slides along them")
	{
		Scene scene;
		CreateGround(scene);
		// Wall face at x = 2.5.
		CreateStaticBox(scene, "Wall", { 3.0f, 2.0f, 0.0f }, { 0.5f, 2.0f, 10.0f });
		Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });

		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		Simulate(scene, 0.25f);
		REQUIRE(physics.IsCharacterGrounded(character));

		physics.MoveCharacter(character, { 2.0f, 0.0f, 0.0f });
		// The velocity holds until the next Move.
		Simulate(scene, 0.5f);
		CHECK(Position(character).x == doctest::Approx(1.0f).epsilon(0.05));
		CHECK(Position(character).y == doctest::Approx(StandingHeight).epsilon(0.03));
		CHECK(physics.GetLinearVelocity(character).x == doctest::Approx(2.0f).epsilon(0.05));
		CHECK(physics.IsCharacterGrounded(character));

		Simulate(scene, 1.5f);
		// Stopped by the wall: centre one radius (plus padding) from its face.
		CHECK(Position(character).x == doctest::Approx(2.0f).epsilon(0.02));
		CHECK(std::abs(physics.GetLinearVelocity(character).x) < 0.05f);

		// Pushing diagonally into the wall slides along it.
		physics.MoveCharacter(character, { 2.0f, 0.0f, 2.0f });
		Simulate(scene, 0.5f);
		CHECK(Position(character).x < 2.05f);
		CHECK(Position(character).z == doctest::Approx(1.0f).epsilon(0.1));

		physics.MoveCharacter(character, { 0.0f, 0.0f, 0.0f });
		const glm::vec3 stopped = Position(character);
		Simulate(scene, 0.5f);
		CHECK(glm::length(Position(character) - stopped) < 0.01f);
		scene.OnSimulationStop();
	}

	TEST_CASE("A character climbs steps up to StepHeight")
	{
		for (const float stepHeight : { 0.3f, 0.1f })
		{
			CAPTURE(stepHeight);
			Scene scene;
			CreateGround(scene);
			// A 0.2 m step whose edge is at x = 1.5.
			CreateStaticBox(scene, "Step", { 6.5f, 0.1f, 0.0f }, { 5.0f, 0.1f, 5.0f });
			// A flat-bottomed box: a capsule's round bottom also rolls over edges lower than its radius.
			Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });
			character.RemoveComponent<CapsuleColliderComponent>();
			character.AddComponent<BoxColliderComponent>().HalfExtents = { 0.4f, 1.0f, 0.4f };
			character.GetComponent<CharacterControllerComponent>().StepHeight = stepHeight;

			scene.OnSimulationStart();
			PhysicsWorld& physics = *scene.GetPhysicsWorld();
			Simulate(scene, 0.25f);
			physics.MoveCharacter(character, { 2.0f, 0.0f, 0.0f });
			Simulate(scene, 2.0f);
			if (stepHeight > 0.2f)
			{
				CHECK(Position(character).x > 3.5f);
				CHECK(Position(character).y == doctest::Approx(StandingHeight + 0.2f).epsilon(0.03));
				CHECK(physics.IsCharacterGrounded(character));
			}
			else
			{
				CHECK(Position(character).x < 1.1f);
				CHECK(Position(character).y == doctest::Approx(StandingHeight).epsilon(0.03));
			}
			scene.OnSimulationStop();
		}
	}

	TEST_CASE("A character stands on slopes up to SlopeLimit and slides down steeper ones")
	{
		for (const float angle : { 30.0f, 60.0f })
		{
			CAPTURE(angle);
			Scene scene;
			// A ramp rising towards +X: turning about Z tilts its top normal towards -X.
			Entity ramp = CreateStaticBox(scene, "Ramp", { 0.0f, 0.0f, 0.0f }, { 10.0f, 0.5f, 10.0f });
			ramp.GetTransform().Rotation = glm::angleAxis(glm::radians(angle), glm::vec3(0.0f, 0.0f, 1.0f));
			Entity character = CreateCharacter(scene, { 0.0f, 3.0f, 0.0f });
			REQUIRE(character.GetComponent<CharacterControllerComponent>().SlopeLimit == 45.0f);

			scene.OnSimulationStart();
			PhysicsWorld& physics = *scene.GetPhysicsWorld();
			Simulate(scene, 1.0f);
			const glm::vec3 landed = Position(character);
			Simulate(scene, 0.5f);
			const glm::vec3 expectedNormal(-std::sin(glm::radians(angle)), std::cos(glm::radians(angle)), 0.0f);
			const auto normal = physics.GetCharacterGroundNormal(character);
			REQUIRE(normal.has_value());
			CHECK(glm::dot(*normal, expectedNormal) == doctest::Approx(1.0f).epsilon(0.01));
			if (angle < 45.0f)
			{
				CHECK(physics.IsCharacterGrounded(character));
				CHECK(glm::length(Position(character) - landed) < 0.02f);
			}
			else
			{
				CHECK_FALSE(physics.IsCharacterGrounded(character));
				// Sliding down the ramp, towards -X.
				CHECK(Position(character).x < landed.x - 0.3f);
				CHECK(Position(character).y < landed.y - 0.5f);
			}
			scene.OnSimulationStop();
		}
	}

	TEST_CASE("A character walks down slopes on the ground and falls off ledges")
	{
		Scene scene;
		CreateGround(scene);
		// A 20 degree ramp descending towards +X, then a 2 m high ledge whose edge is at x = 12.
		Entity ramp = CreateStaticBox(scene, "Ramp", { 0.0f, 10.0f, 0.0f }, { 5.0f, 0.5f, 5.0f });
		ramp.GetTransform().Rotation = glm::angleAxis(glm::radians(-20.0f), glm::vec3(0.0f, 0.0f, 1.0f));
		CreateStaticBox(scene, "Ledge", { 9.0f, 1.0f, 0.0f }, { 3.0f, 1.0f, 5.0f });
		Entity character = CreateCharacter(scene, { -3.0f, 13.0f, 0.0f });

		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		Simulate(scene, 1.0f);
		REQUIRE(physics.IsCharacterGrounded(character));
		physics.MoveCharacter(character, { 2.0f, 0.0f, 0.0f });
		// Stick-to-floor keeps it on the ramp instead of hopping down it.
		int airborneFrames = 0;
		Simulate(scene, 1.5f, [&]() { airborneFrames += physics.IsCharacterGrounded(character) ? 0 : 1; });
		CHECK(airborneFrames == 0);
		CHECK(Position(character).x > -0.5f);

		// Off the ramp's end it falls to the ledge, walks on and drops off the ledge's edge to the ground.
		Simulate(scene, 7.0f);
		CHECK(Position(character).x > 13.0f);
		CHECK(Position(character).y == doctest::Approx(StandingHeight).epsilon(0.03));
		CHECK(physics.IsCharacterGrounded(character));
		scene.OnSimulationStop();
	}

	TEST_CASE("Moving up from the ground jumps; ceilings stop the rise at once")
	{
		for (const bool ceiling : { false, true })
		{
			CAPTURE(ceiling);
			Scene scene;
			CreateGround(scene);
			// Its underside at y = 2.6 leaves 0.6 m above the character's head.
			if (ceiling)
				CreateStaticBox(scene, "Ceiling", { 0.0f, 3.1f, 0.0f }, { 5.0f, 0.5f, 5.0f });
			Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });

			scene.OnSimulationStart();
			PhysicsWorld& physics = *scene.GetPhysicsWorld();
			Simulate(scene, 0.25f);
			REQUIRE(physics.IsCharacterGrounded(character));

			physics.MoveCharacter(character, { 0.0f, 5.0f, 0.0f });
			Simulate(scene, 2.0f * Step);
			CHECK_FALSE(physics.IsCharacterGrounded(character));
			// The vertical part of Move no longer matters in the air: gravity takes over.
			physics.MoveCharacter(character, { 0.0f, 0.0f, 0.0f });
			float peak = Position(character).y;
			float landedAfter = 0.0f;
			float time = 2.0f * Step;
			while (time < 2.0f && landedAfter == 0.0f)
			{
				scene.OnUpdate(Step);
				time += Step;
				peak = std::max(peak, Position(character).y);
				if (physics.IsCharacterGrounded(character))
					landedAfter = time;
			}
			if (ceiling)
			{
				CHECK(peak < 1.65f);
				// Rising 0.6 m and falling back takes about 0.5 s; staying pressed against the ceiling until
				// gravity cancelled the jump speed would take about 0.9 s.
				CHECK(landedAfter > 0.0f);
				CHECK(landedAfter < 0.65f);
			}
			else
			{
				// 1 + 5^2 / (2 * 9.81) ~= 2.27
				CHECK(peak == doctest::Approx(2.27f).epsilon(0.03));
				CHECK(landedAfter == doctest::Approx(1.02f).epsilon(0.1));
			}
			CHECK(Position(character).y == doctest::Approx(StandingHeight).epsilon(0.03));
			scene.OnSimulationStop();
		}
	}

	TEST_CASE("JumpGrace lets an upward Move jump once just after walking off a ledge")
	{
		// Walks the character off a 2 m high ledge (edge at x = 2) and, `delay` seconds after it left the ground, asks
		// to go up for a few steps; returns its vertical speed then and the height it gained or lost since asking.
		struct Result
		{
			float Rising;
			float Climb;
		};
		const auto walkOff = [](float grace, float delay, const std::function<void(Scene&, Entity)>& inTheAir = {}) {
			Scene scene;
			CreateGround(scene);
			CreateStaticBox(scene, "Ledge", { 0.0f, 1.0f, 0.0f }, { 2.0f, 1.0f, 5.0f });
			Entity character = CreateCharacter(scene, { 0.0f, 2.0f + StandingHeight, 0.0f });
			character.GetComponent<CharacterControllerComponent>().JumpGrace = grace;
			scene.OnSimulationStart();
			PhysicsWorld& physics = *scene.GetPhysicsWorld();
			Simulate(scene, 0.25f);
			REQUIRE(physics.IsCharacterGrounded(character));
			physics.MoveCharacter(character, { 4.0f, 0.0f, 0.0f });
			for (int frame = 0; frame < 120 && physics.IsCharacterGrounded(character); frame++)
				scene.OnUpdate(Step);
			REQUIRE_FALSE(physics.IsCharacterGrounded(character));
			Simulate(scene, delay);
			if (inTheAir)
				inTheAir(scene, character);
			const float before = Position(character).y;
			physics.MoveCharacter(character, { 4.0f, 5.0f, 0.0f });
			Simulate(scene, 2.0f * Step);
			const float rising = physics.GetLinearVelocity(character).y;
			// Still within the grace and still asking to go up: no second jump.
			Simulate(scene, 4.0f * Step);
			CHECK(physics.GetLinearVelocity(character).y < rising);
			physics.MoveCharacter(character, { 4.0f, 0.0f, 0.0f });
			Simulate(scene, 0.2f);
			const Result result{ rising, Position(character).y - before };
			scene.OnSimulationStop();
			return result;
		};
		// A tenth of a second after walking off, an upward request jumps only with a grace that long.
		for (const float grace : { 0.0f, 0.05f, 0.25f })
		{
			CAPTURE(grace);
			const Result result = walkOff(grace, 0.1f);
			if (grace > 0.1f)
			{
				CHECK(result.Rising > 4.0f);
				CHECK(result.Climb > 0.4f);
			}
			else
			{
				CHECK(result.Rising < 0.0f);
				CHECK(result.Climb < 0.0f);
			}
		}
		// Rebuilding the character in mid-air (a new layer) after its grace jump keeps the jump spent: asking to go
		// up again (within a long grace) does not jump a second time.
		const Result rebuilt = walkOff(1.0f, 0.1f, [](Scene& scene, Entity character) {
			PhysicsWorld& physics = *scene.GetPhysicsWorld();
			physics.MoveCharacter(character, { 4.0f, 5.0f, 0.0f });
			Simulate(scene, 2.0f * Step);
			REQUIRE(physics.GetLinearVelocity(character).y > 4.0f);
			physics.MoveCharacter(character, { 4.0f, 0.0f, 0.0f });
			Simulate(scene, 0.15f);
			auto capsule = character.GetComponent<CapsuleColliderComponent>();
			capsule.Radius *= 0.9f;
			character.AddOrReplaceComponent<CapsuleColliderComponent>(capsule);
			auto controller = character.GetComponent<CharacterControllerComponent>();
			controller.Layer = "Rebuilt";
			character.AddOrReplaceComponent<CharacterControllerComponent>(controller);
		});
		CHECK(rebuilt.Rising < 4.0f);
	}

	TEST_CASE("JumpGrace gives one jump per time off the ground and none to a character that never stood")
	{
		Scene scene;
		CreateGround(scene);
		CreateStaticBox(scene, "Ledge", { 0.0f, 1.0f, 0.0f }, { 2.0f, 1.0f, 5.0f });
		// Starts in the air above the ground beside the ledge.
		Entity character = CreateCharacter(scene, { 6.0f, 6.0f, 0.0f });
		character.GetComponent<CharacterControllerComponent>().JumpGrace = 0.25f;
		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		// It never stood, so asking to go up in the air does nothing.
		physics.MoveCharacter(character, { 0.0f, 5.0f, 0.0f });
		Simulate(scene, 3.0f * Step);
		CHECK(physics.GetLinearVelocity(character).y < 0.0f);
		physics.MoveCharacter(character, { 0.0f, 0.0f, 0.0f });
		Simulate(scene, 2.0f);
		REQUIRE(physics.IsCharacterGrounded(character));

		// A jump held from the ground is not boosted again by the grace once airborne: it rises under gravity alone.
		physics.MoveCharacter(character, { 0.0f, 5.0f, 0.0f });
		Simulate(scene, 2.0f * Step);
		const float takeOff = physics.GetLinearVelocity(character).y;
		REQUIRE(takeOff > 4.0f);
		Simulate(scene, 0.2f);
		CHECK(physics.GetLinearVelocity(character).y == doctest::Approx(takeOff - 9.81f * 0.2f).epsilon(0.05));
		physics.MoveCharacter(character, { 0.0f, 0.0f, 0.0f });
		Simulate(scene, 1.5f);
		REQUIRE(physics.IsCharacterGrounded(character));

		// A request too small to lift off neither jumps nor spends the grace: walking off afterwards still allows one.
		character.GetTransform().Translation = { 0.0f, 2.0f + StandingHeight, 0.0f };
		physics.MoveCharacter(character, { 0.0f, 1e-4f, 0.0f });
		Simulate(scene, 0.25f);
		REQUIRE(physics.IsCharacterGrounded(character));
		physics.MoveCharacter(character, { 4.0f, 1e-4f, 0.0f });
		for (int frame = 0; frame < 120 && physics.IsCharacterGrounded(character); frame++)
			scene.OnUpdate(Step);
		Simulate(scene, 0.05f);
		physics.MoveCharacter(character, { 4.0f, 5.0f, 0.0f });
		Simulate(scene, 2.0f * Step);
		CHECK(physics.GetLinearVelocity(character).y > 4.0f);
		scene.OnSimulationStop();
	}

	TEST_CASE("Without gravity the Move velocity applies on every axis")
	{
		Scene scene;
		CreateGround(scene);
		Entity character = CreateCharacter(scene, { 0.0f, 3.0f, 0.0f });
		character.GetComponent<CharacterControllerComponent>().GravityFactor = 0.0f;
		// Without strength the character does not push the ball itself: only its body's restitution bounces it.
		character.GetComponent<CharacterControllerComponent>().MaxStrength = 0.0f;

		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		Simulate(scene, 0.5f);
		CHECK(Position(character).y == doctest::Approx(3.0f).epsilon(0.001));
		physics.MoveCharacter(character, { 0.0f, 1.0f, 0.0f });
		Simulate(scene, 1.0f);
		CHECK(Position(character).y == doctest::Approx(4.0f).epsilon(0.02));
		physics.MoveCharacter(character, { 0.0f, -4.0f, 0.0f });
		Simulate(scene, 2.0f);
		CHECK(Position(character).y == doctest::Approx(StandingHeight).epsilon(0.03));
		CHECK(physics.IsCharacterGrounded(character));
		scene.OnSimulationStop();
	}

	TEST_CASE("A character stands on whatever gravity pulls it against")
	{
		// Gravity along -X makes +X the character's up, while its capsule still stands along local Y.
		Scene scene;
		scene.GetPhysicsSettings().Gravity = { -9.81f, 0.0f, 0.0f };
		CreateStaticBox(scene, "Wall", { -0.5f, 0.0f, 0.0f }, { 0.5f, 50.0f, 50.0f });
		Entity character = CreateCharacter(scene, { 2.0f, 0.0f, 0.0f });

		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		Simulate(scene, 1.5f);
		CHECK(Position(character).x == doctest::Approx(0.5f).epsilon(0.05));
		CHECK(physics.IsCharacterGrounded(character));
		const std::optional<glm::vec3> normal = physics.GetCharacterGroundNormal(character);
		REQUIRE(normal.has_value());
		CHECK(normal->x == doctest::Approx(1.0f).epsilon(0.01));
		scene.OnSimulationStop();
	}

	TEST_CASE("A character pushes dynamic bodies with at most MaxStrength")
	{
		for (const float strength : { 500.0f, 0.0f })
		{
			CAPTURE(strength);
			Scene scene;
			CreateGround(scene);
			Entity crate = scene.CreateEntity("Crate");
			crate.GetTransform().Translation = { 2.0f, 0.5f, 0.0f };
			auto& body = crate.AddComponent<RigidBodyComponent>();
			body.Type = RigidBodyType::Dynamic;
			body.Mass = 10.0f;
			crate.AddComponent<BoxColliderComponent>();
			Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });
			character.GetComponent<CharacterControllerComponent>().MaxStrength = strength;

			scene.OnSimulationStart();
			PhysicsWorld& physics = *scene.GetPhysicsWorld();
			Simulate(scene, 0.25f);
			physics.MoveCharacter(character, { 2.0f, 0.0f, 0.0f });
			Simulate(scene, 2.0f);
			if (strength > 0.0f)
			{
				CHECK(Position(crate).x > 3.0f);
				CHECK(Position(character).x > 2.0f);
			}
			else
			{
				CHECK(Position(crate).x == doctest::Approx(2.0f).epsilon(0.01));
				// Stopped at the crate's face (x = 1.5) by its radius.
				CHECK(Position(character).x < 1.05f);
			}
			scene.OnSimulationStop();
		}
	}

	TEST_CASE("Characters push each other, unless their layers do not collide")
	{
		// Ghost ignores Default; the ground is on a third layer both collide with.
		PhysicsLayers layers;
		std::string error;
		REQUIRE(layers.Add("Ghost", error));
		REQUIRE(layers.Add("Floor", error));
		layers.SetCollides(0, 1, false);
		Scene scene;
		scene.SetPhysicsLayers(layers);
		CreateGround(scene).GetComponent<RigidBodyComponent>().Layer = "Floor";
		// Each walker starts 1.5 m from a standing character (0.5 m between the capsules) and walks into it.
		Entity pusher = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });
		Entity pushed = CreateCharacter(scene, { 1.5f, StandingHeight, 0.0f });
		Entity ghost = CreateCharacter(scene, { 0.0f, StandingHeight, 5.0f });
		ghost.GetComponent<CharacterControllerComponent>().Layer = "Ghost";
		Entity bystander = CreateCharacter(scene, { 1.5f, StandingHeight, 5.0f });

		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		Simulate(scene, 1.5f, [&]() {
			physics.MoveCharacter(pusher, { 2.0f, 0.0f, 0.0f });
			physics.MoveCharacter(ghost, { 2.0f, 0.0f, 0.0f });
		});
		// The pushed character keeps about a capsule's width ahead of the pusher, which is not held back.
		CHECK(Position(pusher).x > 2.0f);
		CHECK(Position(pushed).x - Position(pusher).x == doctest::Approx(1.0f).epsilon(0.1));
		CHECK(Position(pushed).y == doctest::Approx(StandingHeight).epsilon(0.03));
		// The ghost walks straight through the bystander, which stays put.
		CHECK(Position(ghost).x == doctest::Approx(3.0f).epsilon(0.03));
		CHECK(Position(bystander).x == doctest::Approx(1.5f).epsilon(0.01));

		// A rebuilt character (a new layer) is still pushed; a destroyed one is gone from the others' view.
		auto pushedController = pushed.GetComponent<CharacterControllerComponent>();
		pushedController.Layer = "Rebuilt";
		pushed.AddOrReplaceComponent<CharacterControllerComponent>(pushedController);
		auto walk = [&]() { physics.MoveCharacter(pusher, { 2.0f, 0.0f, 0.0f }); };
		Simulate(scene, 0.5f, walk);
		CHECK(Position(pushed).x - Position(pusher).x == doctest::Approx(1.0f).epsilon(0.1));
		const float pusherAt = Position(pusher).x;
		scene.DestroyEntity(pushed);
		Simulate(scene, 0.5f, walk);
		CHECK(physics.GetCharacterCount() == 3);
		CHECK(Position(pusher).x - pusherAt == doctest::Approx(1.0f).epsilon(0.03));
		scene.OnSimulationStop();
	}

	TEST_CASE("A character rides a kinematic platform")
	{
		Scene scene;
		Entity platform = CreateStaticBox(scene, "Platform", { 0.0f, -0.5f, 0.0f }, { 3.0f, 0.5f, 3.0f });
		platform.GetComponent<RigidBodyComponent>().Type = RigidBodyType::Kinematic;
		Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });

		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		Simulate(scene, 0.25f);
		REQUIRE(physics.IsCharacterGrounded(character));
		const float platformStart = Position(platform).x;
		const float characterStart = Position(character).x;
		Simulate(scene, 1.0f, [&]() { platform.GetTransform().Translation.x += Step; });
		CHECK(Position(platform).x - platformStart == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(Position(character).x - characterStart == doctest::Approx(1.0f).epsilon(0.1));
		CHECK(physics.IsCharacterGrounded(character));
		scene.OnSimulationStop();
	}

	TEST_CASE("Moving a character's transform teleports it; its rotation follows the entity")
	{
		Scene scene;
		CreateGround(scene);
		Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });
		// A box collider shows the rotation in queries: 2 m long along local X.
		character.RemoveComponent<CapsuleColliderComponent>();
		character.AddComponent<BoxColliderComponent>().HalfExtents = { 1.0f, 1.0f, 0.25f };

		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		Simulate(scene, 0.25f);
		character.GetTransform().Translation = { 10.0f, 5.0f, 0.0f };
		scene.OnUpdate(Step);
		CHECK(Position(character).x == doctest::Approx(10.0f));
		CHECK(Position(character).y < 5.0f);
		CHECK(Position(character).y > 4.9f);
		Simulate(scene, 1.5f);
		CHECK(physics.IsCharacterGrounded(character));

		auto hitsAt = [&](const glm::vec3& point) {
			const auto hits = physics.OverlapSphere(point, 0.05f);
			return std::ranges::find(hits, character.GetUUID()) != hits.end();
		};
		const glm::vec3 center = Position(character);
		CHECK(hitsAt(center + glm::vec3(0.8f, 0.0f, 0.0f)));
		CHECK_FALSE(hitsAt(center + glm::vec3(0.0f, 0.0f, 0.8f)));
		character.GetTransform().Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		Simulate(scene, 2.0f * Step);
		CHECK(hitsAt(center + glm::vec3(0.0f, 0.0f, 0.8f)));
		CHECK_FALSE(hitsAt(center + glm::vec3(0.8f, 0.0f, 0.0f)));
		scene.OnSimulationStop();
	}

	TEST_CASE("CharacterController changes apply in place; the layer, colliders and removal rebuild it")
	{
		PhysicsLayers layers;
		std::string error;
		REQUIRE(layers.Add("Ghost", error));
		layers.SetCollides(0, 1, false);

		Scene scene;
		scene.SetPhysicsLayers(layers);
		CreateGround(scene);
		Entity character = CreateCharacter(scene, { 0.0f, 10.0f, 0.0f });

		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		physics.MoveCharacter(character, { 1.0f, 0.0f, 0.0f });
		Simulate(scene, 0.5f);
		const float fallSpeed = physics.GetLinearVelocity(character).y;
		REQUIRE(fallSpeed < -4.0f);

		// Settings a live character takes, set every frame, neither stop the fall nor log anything.
		const uint64_t since = Log::GetHistory().GetTotalCount();
		Simulate(scene, 2.0f * Step, [&]() { SetController(character, [](auto& c) { c.SlopeLimit = 30.0f; c.MaxStrength = 50.0f; }); });
		CHECK(physics.GetLinearVelocity(character).y < fallSpeed);
		CHECK(physics.GetLinearVelocity(character).x == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(SueviteTest::CountLogMessages(since, "Physics:") == 0);

		// A changed layer rebuilds the character and keeps its velocity and Move: Ghost falls through the ground.
		SetController(character, [](auto& c) { c.Layer = "Ghost"; });
		const float beforeRebuild = physics.GetLinearVelocity(character).y;
		scene.OnUpdate(Step);
		CHECK(physics.HasCharacter(character));
		CHECK(physics.GetLinearVelocity(character).y < beforeRebuild);
		CHECK(physics.GetLinearVelocity(character).x == doctest::Approx(1.0f).epsilon(0.01));
		Simulate(scene, 1.5f);
		CHECK(Position(character).y < -2.0f);

		// Without a collider there is no character; adding one back builds it.
		character.RemoveComponent<CapsuleColliderComponent>();
		scene.OnUpdate(Step);
		CHECK_FALSE(physics.HasCharacter(character));
		CHECK(SueviteTest::CountLogMessages(since, "no valid collider") == 1);
		character.AddComponent<SphereColliderComponent>();
		scene.OnUpdate(Step);
		CHECK(physics.HasCharacter(character));

		// A RigidBody is ignored while the controller is present and takes over once it is removed.
		character.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		scene.OnUpdate(Step);
		CHECK(physics.HasCharacter(character));
		CHECK_FALSE(physics.HasBody(character));
		CHECK(SueviteTest::CountLogMessages(since, "RigidBody is ignored") == 1);
		character.RemoveComponent<CharacterControllerComponent>();
		scene.OnUpdate(Step);
		CHECK_FALSE(physics.HasCharacter(character));
		CHECK(physics.HasBody(character));
		CHECK(physics.GetCharacterCount() == 0);

		// Calls on an entity without a character do nothing.
		physics.MoveCharacter(character, { 1.0f, 0.0f, 0.0f });
		CHECK_FALSE(physics.IsCharacterGrounded(character));
		CHECK_FALSE(physics.GetCharacterGroundNormal(character).has_value());
		scene.OnSimulationStop();
	}

	TEST_CASE("Scaling a character during play rebuilds its shape at the new size")
	{
		Scene scene;
		CreateGround(scene);
		Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });
		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		Simulate(scene, 0.5f);
		CHECK(Position(character).y == doctest::Approx(StandingHeight).epsilon(0.03));

		// Half the size: the capsule's centre settles half as high, and it stays the same one character.
		character.GetTransform().Scale = glm::vec3(0.5f);
		Simulate(scene, 1.0f);
		CHECK(physics.GetCharacterCount() == 1);
		CHECK(Position(character).y == doctest::Approx(0.5f * StandingHeight).epsilon(0.05));
		CHECK(physics.IsCharacterGrounded(character));

		// A zero scale leaves a new character unbuilt until the scale is valid again.
		Entity flat = CreateCharacter(scene, { 5.0f, StandingHeight, 0.0f });
		flat.GetTransform().Scale = glm::vec3(0.0f);
		scene.OnUpdate(Step);
		CHECK_FALSE(physics.HasCharacter(flat));
		flat.GetTransform().Scale = glm::vec3(1.0f);
		scene.OnUpdate(Step);
		CHECK(physics.HasCharacter(flat));
		scene.OnSimulationStop();
	}

	TEST_CASE("Invalid CharacterController values are sanitized and reported once")
	{
		Scene scene;
		CreateGround(scene);
		Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });
		auto& controller = character.GetComponent<CharacterControllerComponent>();
		controller.SlopeLimit = 120.0f;
		controller.StepHeight = -1.0f;
		controller.MaxStrength = -5.0f;
		controller.Mass = -1.0f;
		controller.JumpGrace = -1.0f;
		controller.Layer = "Nowhere";

		const uint64_t since = Log::GetHistory().GetTotalCount();
		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		const CharacterControllerComponent same = controller;
		Simulate(scene, 0.5f, [&]() { character.AddOrReplaceComponent<CharacterControllerComponent>(same); });
		CHECK(physics.HasCharacter(character));
		CHECK(physics.IsCharacterGrounded(character));
		CHECK(SueviteTest::CountLogMessages(since, "SlopeLimit 120 must be within [1, 90] degrees; using 90") == 1);
		CHECK(SueviteTest::CountLogMessages(since, "StepHeight -1") == 1);
		CHECK(SueviteTest::CountLogMessages(since, "MaxStrength -5") == 1);
		CHECK(SueviteTest::CountLogMessages(since, "Mass -1") == 1);
		CHECK(SueviteTest::CountLogMessages(since, "JumpGrace -1 must be within [0, 10] seconds; using 0") == 1);
		CHECK(SueviteTest::CountLogMessages(since, "unknown physics layer 'Nowhere'") == 1);

		// Fixing a value logs the remaining problems once more.
		SetController(character, [](auto& c) { c.SlopeLimit = 45.0f; });
		Simulate(scene, 2.0f * Step);
		CHECK(SueviteTest::CountLogMessages(since, "SlopeLimit") == 1);
		CHECK(SueviteTest::CountLogMessages(since, "StepHeight -1") == 2);

		// Move ignores non-finite velocities.
		physics.MoveCharacter(character, { NAN, 0.0f, 0.0f });
		Simulate(scene, 2.0f * Step);
		CHECK(std::isfinite(Position(character).x));
		scene.OnSimulationStop();
	}

	TEST_CASE("Scripts drive a character and it enters triggers")
	{
		SueviteTest::TempProject project("ScriptCharacter");
		const std::string script = project.WriteFile("Assets/Scripts/Walker.lua", R"(
			local Walker = {}
			function Walker:OnCreate() self.Triggers = 0; self.Frames = 0; self.GroundedFrames = 0 end
			function Walker:OnUpdate(dt)
				if self.Entity.Name ~= "Walker" then return end
				self.Frames = self.Frames + 1
				self.Entity:Move(Vec3(3, 0, 0))
				if self.Entity:IsGrounded() then
					self.GroundedFrames = self.GroundedFrames + 1
					self.NormalY = self.Entity:GetGroundNormal().y
				end
				self.Speed = self.Entity:GetLinearVelocity().x
				local ok, err = pcall(function() Scene.FindEntityByName("Zone"):Move(Vec3(1, 0, 0)) end)
				self.MoveError = not ok and tostring(err):find("needs the CharacterController component") ~= nil
				self.ZoneNormal = Scene.FindEntityByName("Zone"):GetGroundNormal() == nil
			end
			function Walker:OnTriggerEnter(other) self.Triggers = self.Triggers + 1; self.Other = other.Name end
			return Walker
		)");

		Scene scene;
		CreateGround(scene);
		Entity walker = AddScripted(scene, "Walker", script);
		walker.GetTransform().Translation = { 0.0f, StandingHeight, 0.0f };
		walker.AddComponent<CapsuleColliderComponent>();
		walker.AddComponent<CharacterControllerComponent>();
		Entity zone = AddScripted(scene, "Zone", script);
		zone.GetTransform().Translation = { 4.0f, 1.0f, 0.0f };
		zone.AddComponent<RigidBodyComponent>().IsTrigger = true;
		zone.AddComponent<BoxColliderComponent>();

		scene.OnRuntimeStart();
		Simulate(scene, 3.0f);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		// The character walks through the trigger, which does not block it.
		CHECK(Position(walker).x > 7.0f);
		CHECK(Field(scene, walker, "Triggers") == 1);
		CHECK(Field(scene, walker, "Other") == "Zone");
		CHECK(Field(scene, zone, "Triggers") == 1);
		CHECK(Field(scene, zone, "Other") == "Walker");
		CHECK(Field(scene, walker, "GroundedFrames").get<int>() > Field(scene, walker, "Frames").get<int>() - 3);
		CHECK(Field(scene, walker, "NormalY").get<double>() == doctest::Approx(1.0).epsilon(0.001));
		CHECK(Field(scene, walker, "Speed").get<double>() == doctest::Approx(3.0).epsilon(0.02));
		CHECK(Field(scene, walker, "MoveError") == true);
		CHECK(Field(scene, walker, "ZoneNormal") == true);
		scene.OnRuntimeStop();
	}

	TEST_CASE("A fast character leaving a trigger still gets where it left")
	{
		// 40 m/s covers two thirds of a meter per step; the parting is measured with the character's own speed.
		SueviteTest::TempProject project("FastCharacterExit");
		const std::string script = project.WriteFile("Assets/Scripts/Exit.lua", R"(
			local Exit = {}
			function Exit:OnTriggerExit(other, contact)
				self.Exits = (self.Exits or 0) + 1
				if contact then self.NormalX = contact.Normal.x end
			end
			return Exit
		)");
		Scene scene;
		CreateGround(scene);
		Entity runner = AddScripted(scene, "Runner", script);
		runner.GetTransform().Translation = { 0.0f, StandingHeight, 0.0f };
		runner.AddComponent<CapsuleColliderComponent>();
		runner.AddComponent<CharacterControllerComponent>();
		Entity zone = scene.CreateEntity("Zone");
		zone.GetTransform().Translation = { 4.0f, 1.0f, 0.0f };
		zone.AddComponent<RigidBodyComponent>().IsTrigger = true;
		zone.AddComponent<BoxColliderComponent>();

		scene.OnRuntimeStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		Simulate(scene, 1.0f, [&]() { physics.MoveCharacter(runner, { 40.0f, 0.0f, 0.0f }); });
		CHECK(Field(scene, runner, "Exits") == 1);
		// It left through the zone's +X face, moving away from it.
		REQUIRE(Field(scene, runner, "NormalX").is_number());
		CHECK(Field(scene, runner, "NormalX").get<float>() == doctest::Approx(1.0f).epsilon(0.02));
		scene.OnRuntimeStop();
	}

	TEST_CASE("A character's collider materials are ignored with one warning")
	{
		Scene scene;
		CreateGround(scene);
		Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });
		auto& capsule = character.GetComponent<CapsuleColliderComponent>();
		capsule.OverrideMaterial = true;
		capsule.Friction = -1.0f;
		const uint64_t since = Log::GetHistory().GetTotalCount();
		scene.OnSimulationStart();
		Simulate(scene, 0.5f);
		CHECK(SueviteTest::CountLogMessages(since, "OverrideMaterial has no effect here (characters do not use collider materials)") == 1);
		// The value it never uses is not checked either.
		CHECK(SueviteTest::CountLogMessages(since, "Friction must not be negative") == 0);
		scene.OnSimulationStop();
	}

	TEST_CASE("A character walks up walkable slopes but not steeper ones; SlopeLimit is at least 1 degree")
	{
		auto climb = [](float angle, float slopeLimit, uint64_t& since) {
			Scene scene;
			// A ramp rising towards +X.
			Entity ramp = CreateStaticBox(scene, "Ramp", { 0.0f, 0.0f, 0.0f }, { 10.0f, 0.5f, 10.0f });
			ramp.GetTransform().Rotation = glm::angleAxis(glm::radians(angle), glm::vec3(0.0f, 0.0f, 1.0f));
			Entity character = CreateCharacter(scene, { 0.0f, 3.0f, 0.0f });
			character.GetComponent<CharacterControllerComponent>().SlopeLimit = slopeLimit;
			since = Log::GetHistory().GetTotalCount();
			scene.OnSimulationStart();
			PhysicsWorld& physics = *scene.GetPhysicsWorld();
			Simulate(scene, 1.0f);
			const glm::vec3 landed = Position(character);
			physics.MoveCharacter(character, { 2.0f, 0.0f, 0.0f });
			int groundedFrames = 0;
			Simulate(scene, 1.0f, [&]() { groundedFrames += physics.IsCharacterGrounded(character) ? 1 : 0; });
			const glm::vec3 climbed = Position(character) - landed;
			scene.OnSimulationStop();
			return std::pair(climbed, groundedFrames);
		};

		uint64_t since = 0;
		const auto [up, grounded] = climb(30.0f, 45.0f, since);
		CHECK(up.x > 1.0f);
		CHECK(up.y > 0.5f);
		CHECK(grounded >= 58);
		// Too steep to stand on: it slides back down instead of climbing.
		const auto [blocked, steepGrounded] = climb(60.0f, 45.0f, since);
		CHECK(blocked.y < 0.0f);
		CHECK(steepGrounded == 0);
		// SlopeLimit 0 would switch Jolt's slope check off and make every slope walkable.
		const auto [flatOnly, flatGrounded] = climb(30.0f, 0.0f, since);
		CHECK(SueviteTest::CountLogMessages(since, "SlopeLimit 0 must be within [1, 90] degrees; using 1") == 1);
		CHECK(flatOnly.y < 0.0f);
		CHECK(flatGrounded == 0);
	}

	TEST_CASE("Rigid-body velocity calls on a character warn once; a rebuild keeps it on the ground")
	{
		Scene scene;
		CreateGround(scene);
		Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });
		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		Simulate(scene, 0.5f);
		REQUIRE(physics.IsCharacterGrounded(character));

		const uint64_t since = Log::GetHistory().GetTotalCount();
		for (int i = 0; i < 3; i++)
		{
			physics.AddImpulse(character, { 0.0f, 50.0f, 0.0f });
			physics.SetLinearVelocity(character, { 5.0f, 0.0f, 0.0f });
			physics.AddForce(character, { 0.0f, 500.0f, 0.0f });
			scene.OnUpdate(Step);
		}
		CHECK(SueviteTest::CountLogMessages(since, "does nothing on character 'Character'") == 1);
		CHECK(glm::length(Position(character) - glm::vec3(0.0f, StandingHeight, 0.0f)) < 0.05f);

		// A new layer rebuilds the character; a jump asked for on that very step still happens.
		auto rebuiltController = character.GetComponent<CharacterControllerComponent>();
		rebuiltController.Layer = "Rebuilt";
		character.AddOrReplaceComponent<CharacterControllerComponent>(rebuiltController);
		physics.MoveCharacter(character, { 0.0f, 5.0f, 0.0f });
		scene.OnUpdate(Step);
		physics.MoveCharacter(character, { 0.0f, 0.0f, 0.0f });
		Simulate(scene, 0.2f);
		CHECK(Position(character).y > StandingHeight + 0.4f);
		scene.OnSimulationStop();
	}

	TEST_CASE("Destroying a character during play ends its trigger overlaps")
	{
		SueviteTest::TempProject project("CharacterDestroyed");
		const std::string script = project.WriteFile("Assets/Scripts/Zone.lua", R"(
			local Zone = {}
			function Zone:OnCreate() self.Enters = 0; self.Exits = 0 end
			function Zone:OnTriggerEnter(other) self.Enters = self.Enters + 1 end
			function Zone:OnTriggerExit(other) self.Exits = self.Exits + 1 end
			return Zone
		)");

		Scene scene;
		CreateGround(scene);
		Entity zone = AddScripted(scene, "Zone", script);
		zone.GetTransform().Translation = { 0.0f, 1.0f, 0.0f };
		zone.AddComponent<RigidBodyComponent>().IsTrigger = true;
		zone.AddComponent<BoxColliderComponent>().HalfExtents = { 2.0f, 1.0f, 2.0f };
		Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });

		scene.OnRuntimeStart();
		Simulate(scene, 0.5f);
		REQUIRE(Field(scene, zone, "Enters") == 1);
		scene.DestroyEntity(character);
		Simulate(scene, 0.5f);
		CHECK(Field(scene, zone, "Exits") == 1);
		CHECK(scene.GetPhysicsWorld()->GetCharacterCount() == 0);
		CHECK(scene.GetScriptEngine()->GetErrors().empty());
		scene.OnRuntimeStop();
	}

	TEST_CASE("A character can be shaped by a MeshCollider, which uses its convex hull")
	{
		Scene scene;
		CreateGround(scene);
		Entity character = scene.CreateEntity("Crate");
		character.GetTransform().Translation = { 0.0f, 3.0f, 0.0f };
		character.AddComponent<MeshComponent>().Mesh = "builtin://Cube";
		character.AddComponent<MeshColliderComponent>();
		character.AddComponent<CharacterControllerComponent>();

		const uint64_t since = Log::GetHistory().GetTotalCount();
		scene.OnSimulationStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		REQUIRE(physics.HasCharacter(character));
		CHECK(SueviteTest::CountLogMessages(since, "a character collides by the convex hull of its MeshCollider; set Convex") == 1);
		Simulate(scene, 1.5f);
		CHECK(physics.IsCharacterGrounded(character));
		// The unit cube rests on its base (plus Jolt's small character padding).
		CHECK(Position(character).y == doctest::Approx(0.5f).epsilon(0.05));
		// Other bodies and queries see its (smaller) inner body.
		const auto hit = physics.Raycast({ 0.0f, 5.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 10.0f);
		REQUIRE(hit.has_value());
		CHECK(hit->EntityID == character.GetUUID());
		scene.OnSimulationStop();
	}

	TEST_CASE("A character's body does not inherit the combine modes of a removed body")
	{
		Scene scene;
		CreateGround(scene);
		// A body whose restitution Min stops every bounce; removed during play, so Jolt reuses its slot for the
		// character's inner body created right after.
		Entity stale = CreateStaticBox(scene, "Stale", { 20.0f, 0.5f, 0.0f }, glm::vec3(0.5f));
		stale.GetComponent<RigidBodyComponent>().RestitutionCombine = PhysicsCombineMode::Min;
		Entity ball = scene.CreateEntity("Ball");
		ball.GetTransform().Translation = { 0.0f, 6.0f, 0.0f };
		auto& body = ball.AddComponent<RigidBodyComponent>();
		body.Type = RigidBodyType::Dynamic;
		body.Restitution = 0.8f;
		body.LinearDamping = 0.0f;
		ball.AddComponent<SphereColliderComponent>().Radius = 0.25f;

		scene.OnSimulationStart();
		scene.DestroyEntity(stale);
		scene.OnUpdate(Step);
		Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });
		character.GetComponent<CharacterControllerComponent>().GravityFactor = 0.0f;
		// Without strength the character does not push the ball itself: only its body's restitution bounces it.
		character.GetComponent<CharacterControllerComponent>().MaxStrength = 0.0f;
		scene.OnUpdate(Step);
		REQUIRE(scene.GetPhysicsWorld()->HasCharacter(character));

		// Default modes take the larger restitution (0.8), so the ball bounces off the character's head.
		float lowest = 100.0f;
		float highestAfter = 0.0f;
		Simulate(scene, 2.5f, [&]() {
			const float y = ball.GetTransform().Translation.y;
			if (y < lowest)
				lowest = y;
			else if (lowest < 3.0f)
				highestAfter = std::max(highestAfter, y);
		});
		CHECK(lowest > 1.5f);
		CHECK(highestAfter > lowest + 1.0f);
		scene.OnSimulationStop();
	}

	TEST_CASE("CharacterController round-trips through the component registry")
	{
		Scene scene;
		Entity entity = scene.CreateEntity("Character");
		const ComponentInfo* info = ComponentRegistry::Find("CharacterController");
		REQUIRE(info);
		info->Add(entity);
		std::string error;
		REQUIRE(info->Deserialize(entity, { { "SlopeLimit", 30 }, { "StepHeight", 0.5 }, { "MaxStrength", 250 }, { "Mass", 80 }, { "GravityFactor", 2 }, { "Layer", "Player" } }, error));
		const auto& controller = entity.GetComponent<CharacterControllerComponent>();
		CHECK(controller.SlopeLimit == 30.0f);
		CHECK(controller.StepHeight == 0.5f);
		CHECK(controller.MaxStrength == 250.0f);
		CHECK(controller.Mass == 80.0f);
		CHECK(controller.GravityFactor == 2.0f);
		CHECK(controller.Layer == "Player");
		CHECK(info->Serialize(entity)["Layer"] == "Player");
		CHECK_FALSE(info->Deserialize(entity, { { "Slope", 30 } }, error));
	}

	TEST_CASE("Character prediction: inputs record each step, replay identically and restore state")
	{
		Scene scene;
		CreateGround(scene);
		CreateStaticBox(scene, "Wall", { 3.0f, 1.0f, 0.0f }, { 0.5f, 2.0f, 5.0f });
		Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });
		scene.OnRuntimeStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		Simulate(scene, 0.5f);
		REQUIRE(physics.IsCharacterGrounded(character));

		// Nothing is recorded until asked, and a driven character records nothing.
		physics.MoveCharacter(character, { 2.0f, 0.0f, 0.0f });
		Simulate(scene, 0.1f);
		CHECK(physics.TakeCharacterInputs(character).empty());

		physics.SetCharacterInputRecording(character, true);
		const std::optional<CharacterState> start = physics.GetCharacterState(character);
		REQUIRE(start);
		const glm::quat startRotation = character.GetTransform().Rotation;
		// Walk into the wall and jump: steps, collisions and air time all go through the replay.
		std::vector<CharacterInput> recorded;
		for (int frame = 0; frame < 120; frame++)
		{
			physics.MoveCharacter(character, frame == 30 ? glm::vec3(2.0f, 5.0f, 0.0f) : glm::vec3(2.0f, 0.0f, 0.5f));
			scene.OnUpdate(Step);
			for (const CharacterInput& input : physics.TakeCharacterInputs(character))
				recorded.push_back(input);
		}
		CHECK(recorded.size() == 120);
		CHECK(recorded[30].Velocity.y == doctest::Approx(5.0f));
		const std::optional<CharacterState> end = physics.GetCharacterState(character);
		REQUIRE(end);
		CHECK(end->Position.x < 2.6f);
		CHECK(end->Position.x > 1.5f);

		// Back to the start, then the same inputs: the same place, step for step.
		REQUIRE(physics.SetCharacterState(character, *start));
		character.GetTransform().Rotation = startRotation;
		CHECK(character.GetTransform().Translation.x == doctest::Approx(start->Position.x));
		for (const CharacterInput& input : recorded)
			REQUIRE(physics.StepCharacter(character, input));
		const std::optional<CharacterState> replayed = physics.GetCharacterState(character);
		REQUIRE(replayed);
		CHECK(glm::length(replayed->Position - end->Position) < 1e-4f);
		CHECK(glm::length(replayed->Velocity - end->Velocity) < 1e-4f);
		CHECK(replayed->Jumped == end->Jumped);
		// Replays are not recorded as new steps.
		CHECK(physics.TakeCharacterInputs(character).empty());

		// Turning recording off drops what waits.
		scene.OnUpdate(Step);
		physics.SetCharacterInputRecording(character, false);
		CHECK(physics.TakeCharacterInputs(character).empty());

		// The state's time in the air is capped and finite, and invalid input is refused.
		CHECK(std::isfinite(physics.GetCharacterState(character)->SinceGrounded));
		CHECK_FALSE(physics.StepCharacter(character, { { NAN, 0.0f, 0.0f }, glm::quat(1, 0, 0, 0) }));
		CHECK_FALSE(physics.StepCharacter(character, { { 0.0f, 0.0f, 0.0f }, glm::quat(0, 0, 0, 0) }));
		CharacterState invalid = *start;
		invalid.Position.x = INFINITY;
		CHECK_FALSE(physics.SetCharacterState(character, invalid));
		Entity plain = scene.CreateEntity("Plain");
		CHECK_FALSE(physics.StepCharacter(plain, {}));
		CHECK_FALSE(physics.GetCharacterState(plain));
		CHECK_FALSE(physics.SetCharacterState(plain, *start));
	}

	TEST_CASE("Character prediction: a restored state steps exactly as the state it came from")
	{
		Scene scene;
		CreateGround(scene);
		Entity character = CreateCharacter(scene, { 0.0f, StandingHeight, 0.0f });
		SetController(character, [](CharacterControllerComponent& controller) { controller.JumpGrace = 0.2f; });
		scene.OnRuntimeStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		Simulate(scene, 0.5f);
		const glm::quat rotation = character.GetTransform().Rotation;
		// What a state and some inputs lead to, from wherever the character is now.
		const auto run = [&](const CharacterState& from, const std::vector<CharacterInput>& inputs) {
			REQUIRE(physics.SetCharacterState(character, from));
			for (const CharacterInput& input : inputs)
				REQUIRE(physics.StepCharacter(character, input));
			return *physics.GetCharacterState(character);
		};
		const CharacterInput still{ glm::vec3(0.0f), rotation };
		const CharacterInput jump{ { 1.0f, 4.0f, 0.0f }, rotation };

		// In the air after a jump: velocity, air time and the spent jump all carry over.
		physics.MoveCharacter(character, jump.Velocity);
		Simulate(scene, 0.1f);
		physics.MoveCharacter(character, still.Velocity);
		const CharacterState airborne = *physics.GetCharacterState(character);
		REQUIRE(airborne.Jumped);
		REQUIRE(airborne.SinceGrounded > 0.0f);
		REQUIRE(airborne.Velocity.y > 0.0f);
		const std::vector<CharacterInput> fall(30, jump);
		const CharacterState first = run(airborne, fall);
		Simulate(scene, 1.0f);
		const CharacterState again = run(airborne, fall);
		CHECK(glm::length(again.Position - first.Position) < 1e-5f);
		CHECK(glm::length(again.Velocity - first.Velocity) < 1e-5f);
		CHECK(again.SinceGrounded == first.SinceGrounded);
		CHECK(again.Jumped == first.Jumped);
		// A spent jump stays spent: asking to jump in mid-air only steers.
		CHECK(first.Velocity.y < airborne.Velocity.y);

		// A grounded state put on an airborne character can jump at once.
		Simulate(scene, 1.0f);
		const CharacterState grounded = *physics.GetCharacterState(character);
		REQUIRE(physics.IsCharacterGrounded(character));
		physics.MoveCharacter(character, jump.Velocity);
		Simulate(scene, 0.2f);
		physics.MoveCharacter(character, still.Velocity);
		const CharacterState jumped = run(grounded, { jump });
		CHECK(jumped.Velocity.y > 3.0f);
		CHECK(jumped.Jumped);
	}

	TEST_CASE("A driven character follows its transform and moves only through StepCharacter")
	{
		Scene scene;
		CreateGround(scene);
		Entity character = CreateCharacter(scene, { 0.0f, 3.0f, 0.0f });
		scene.OnRuntimeStart();
		PhysicsWorld& physics = *scene.GetPhysicsWorld();
		physics.SetDrivenExternally(character, true);
		CHECK(physics.IsDrivenExternally(character));
		// No gravity and no Move: it stays where its transform puts it.
		physics.MoveCharacter(character, { 3.0f, 0.0f, 0.0f });
		Simulate(scene, 0.5f);
		CHECK(character.GetTransform().Translation == glm::vec3(0.0f, 3.0f, 0.0f));
		// It follows a new transform, and queries see it there.
		character.GetTransform().Translation = { 5.0f, 3.0f, 0.0f };
		Simulate(scene, 0.05f);
		const std::optional<RaycastHit> hit = physics.Raycast({ 5.0f, 10.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 20.0f);
		REQUIRE(hit);
		CHECK(hit->EntityID == character.GetUUID());
		// StepCharacter still moves it (a host applying a client's input).
		REQUIRE(physics.StepCharacter(character, { { 0.0f, 0.0f, 6.0f }, glm::quat(1, 0, 0, 0) }));
		CHECK(character.GetTransform().Translation.z > 0.05f);
		// Turned off, it simulates again: it falls to the ground.
		physics.SetDrivenExternally(character, false);
		physics.MoveCharacter(character, { 0.0f, 0.0f, 0.0f });
		Simulate(scene, 1.5f);
		CHECK(character.GetTransform().Translation.y == doctest::Approx(StandingHeight).epsilon(0.05));
	}
}
