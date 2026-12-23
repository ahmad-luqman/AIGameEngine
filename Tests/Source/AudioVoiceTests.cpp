#include <doctest/doctest.h>

#include <Suevite/Audio/AudioEngine.h>
#include <Suevite/Audio/AudioSystem.h>
#include <Suevite/Audio/Limiter.h>
#include <Suevite/Automation/AutomationSession.h>
#include <Suevite/Automation/CommandRegistry.h>
#include <Suevite/Core/FileSystem.h>
#include <Suevite/Project/Project.h>
#include <Suevite/Scene/Entity.h>
#include <Suevite/Scene/Scene.h>

#include "AutomationTestUtils.h"
#include "TestUtils.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <string>
#include <vector>

using namespace Suevite;
using SueviteTest::HeadlessAudio;

namespace {

	constexpr float Step = 1.0f / 60.0f;

	float Peak(std::span<const float> samples)
	{
		float peak = 0.0f;
		for (const float sample : samples)
			peak = std::max(peak, std::abs(sample));
		return peak;
	}

	// The largest change between neighboring samples of a channel: a click shows as one far above the tone's own.
	float LargestStep(std::span<const float> stereo)
	{
		float step = 0.0f;
		for (size_t i = 2; i < stereo.size(); i++)
			step = std::max(step, std::abs(stereo[i] - stereo[i - 2]));
		return step;
	}

	int UpwardCrossings(std::span<const float> stereo)
	{
		int crossings = 0;
		for (size_t i = 2; i < stereo.size(); i += 2)
			crossings += stereo[i - 2] < 0.0f && stereo[i] >= 0.0f ? 1 : 0;
		return crossings;
	}

	// A project with a low voice limit and a scene playing in it, with a listener at the origin.
	class VoiceScene
	{
	public:
		explicit VoiceScene(uint32_t maxVoices)
			: m_Project("AudioVoices")
		{
			Project::GetActive()->GetConfig().MaxVoices = maxVoices;
			m_Project.WriteFile("Assets/Tone.wav", SueviteTest::MakeWav(2.0f, 48000));
			// One second of 440 Hz, then one of 880 Hz.
			std::string low = SueviteTest::MakeWav(2.0f, 48000);
			const std::string high = SueviteTest::MakeWav(2.0f, 48000, 880.0);
			std::copy(high.end() - 96000, high.end(), low.end() - 96000);
			m_Project.WriteFile("Assets/TwoTones.wav", low);
			m_Project.WriteFile("Assets/High.wav", SueviteTest::MakeWav(2.0f, 48000, 4000.0));
			// Two periods in 96 frames.
			m_Project.WriteFile("Assets/Short.wav", SueviteTest::MakeWav(0.002f, 48000, 1000.0));
			m_Listener = m_Scene.CreateEntity("Listener");
			m_Listener.AddComponent<AudioListenerComponent>();
		}
		~VoiceScene() { m_Scene.OnRuntimeStop(); }

		VoiceScene(const VoiceScene&) = delete;
		VoiceScene& operator=(const VoiceScene&) = delete;

		Entity Add(const std::string& name, float volume, uint32_t priority = 0, const std::string& clip = "Assets/Tone.wav", bool loop = true)
		{
			Entity entity = m_Scene.CreateEntity(name);
			AudioSourceComponent source;
			source.Clip = clip;
			source.Volume = volume;
			source.Priority = priority;
			source.Spatial = false;
			source.Loop = loop;
			source.PlayOnStart = true;
			entity.AddComponent<AudioSourceComponent>(source);
			return entity;
		}

		Entity AddSpatial(const std::string& name, const glm::vec3& position, const std::string& clip = "Assets/Tone.wav")
		{
			Entity entity = Add(name, 1.0f, 0, clip);
			entity.GetComponent<AudioSourceComponent>().Spatial = true;
			entity.GetComponent<TransformComponent>().Translation = position;
			return entity;
		}

		void AddScript(Entity entity, const std::string& source)
		{
			m_Project.WriteFile("Assets/Scripts/Voice.lua", source);
			entity.AddComponent<ScriptComponent>().Script = "Assets/Scripts/Voice.lua";
		}

		Entity AddWall(const glm::vec3& position, bool trigger = false)
		{
			Entity wall = m_Scene.CreateEntity("Wall");
			wall.GetComponent<TransformComponent>().Translation = position;
			auto& body = wall.AddComponent<RigidBodyComponent>();
			body.Type = RigidBodyType::Static;
			body.IsTrigger = trigger;
			wall.AddComponent<BoxColliderComponent>();
			return wall;
		}

		AudioSystem& Start()
		{
			m_Scene.OnRuntimeStart();
			return Audio();
		}
		AudioSystem& Audio() { return *m_Scene.GetAudioSystem(); }
		void Run(float seconds)
		{
			for (int i = 0; i < static_cast<int>(std::lround(seconds / Step)); i++)
				m_Scene.OnUpdate(Step);
		}
		// What the next seconds sound like, without an update between.
		std::vector<float> Listen(float seconds)
		{
			std::vector<float> mix;
			REQUIRE(AudioEngine::ReadDeviceless(seconds, mix));
			return mix;
		}

		Scene& GetScene() { return m_Scene; }
		Entity GetListener() const { return m_Listener; }

	private:
		HeadlessAudio m_Engine;
		SueviteTest::TempProject m_Project;
		Scene m_Scene;
		Entity m_Listener;
	};

}

TEST_SUITE("AudioVoices")
{
	TEST_CASE("The limiter only delays a mix within full scale")
	{
		Limiter limiter(2, 48000);
		CHECK(limiter.GetDelayFrames() == 95);
		std::vector<float> in(9600);
		for (size_t i = 0; i < in.size(); i++)
			in[i] = std::sin(static_cast<float>(i) * 0.37f);
		in[500] = 1.0f;
		in[501] = -1.0f;
		std::vector<float> out = in;
		// In uneven blocks, as devices ask for them.
		for (size_t offset = 0; offset < out.size(); offset += 254)
			limiter.Process(std::span(out).subspan(offset, std::min<size_t>(254, out.size() - offset)));
		const size_t delay = size_t{ limiter.GetDelayFrames() } * 2;
		CHECK(std::all_of(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(delay), [](float sample) { return sample == 0.0f; }));
		CHECK(std::equal(out.begin() + static_cast<std::ptrdiff_t>(delay), out.end(), in.begin()));
		CHECK(limiter.GetGain() == 1.0f);
	}

	TEST_CASE("The limiter holds peaks at full scale without clipping, and lets go again")
	{
		for (const uint32_t rate : { 8000u, 48000u, 192000u })
		{
			CAPTURE(rate);
			Limiter limiter(2, rate);
			// A second at four times full scale on the left, with single spikes on the right, then a second of quiet.
			std::vector<float> mix(size_t{ rate } * 4);
			for (size_t frame = 0; frame < rate; frame++)
			{
				mix[frame * 2] = 4.0f * std::sin(6.2831853f * 200.0f * static_cast<float>(frame) / static_cast<float>(rate));
				mix[frame * 2 + 1] = frame % 1777 == 1000 ? 9.0f : 0.1f;
			}
			for (size_t i = size_t{ rate } * 2; i < mix.size(); i++)
				mix[i] = 0.25f;
			const std::vector<float> in = mix;
			limiter.Process(std::span(mix).first(rate));
			CHECK(limiter.GetGain() < 0.3f);
			limiter.Process(std::span(mix).subspan(rate));
			CHECK(Peak(mix) <= 1.0f);
			CHECK(Peak(mix) > 0.95f);
			CHECK(limiter.GetGain() == 1.0f);
			CHECK(mix.back() == 0.25f);
			// One gain for both channels, moving slowly: clipping would flatten the sine instead. (Compared where both are
			// far from zero.)
			const size_t delay = limiter.GetDelayFrames();
			for (size_t frame = delay; frame < rate; frame++)
			{
				const float left = in[(frame - delay) * 2];
				const float right = in[(frame - delay) * 2 + 1];
				if (std::abs(left) > 1.0f && std::abs(mix[frame * 2] / left - mix[frame * 2 + 1] / right) > 1e-4f)
				{
					CHECK(mix[frame * 2] / left == doctest::Approx(mix[frame * 2 + 1] / right).epsilon(0.001));
					break;
				}
			}
		}
	}

	TEST_CASE("The limiter turns down in a ramp, and back up slowly")
	{
		Limiter limiter(2, 48000);
		std::vector<float> mix(size_t{ 48000 } * 2, 0.5f);
		for (size_t i = 0; i < mix.size(); i += 2)
			mix[i] = 0.0f;
		// A single spike on the left; the right shows the gain.
		mix[2000] = 4.0f;
		limiter.Process(mix);
		const auto gain = [&](size_t frame) { return mix[(frame + limiter.GetDelayFrames()) * 2 + 1] / 0.5f; };
		CHECK(gain(1000) == doctest::Approx(0.25).epsilon(0.001));
		float step = 0.0f;
		for (size_t frame = 1; frame < 40000; frame++)
			step = std::max(step, std::abs(gain(frame) - gain(frame - 1)));
		CHECK(step < 0.01f);
		// A tenth of a second later about two thirds of the way back.
		CHECK(gain(5800) > 0.65f);
		CHECK(gain(5800) < 0.8f);
	}

	TEST_CASE("The limiter recovers from samples that are not numbers")
	{
		Limiter limiter(1, 48000);
		std::vector<float> mix(48000, 0.5f);
		mix[10] = std::numeric_limits<float>::quiet_NaN();
		mix[20] = std::numeric_limits<float>::infinity();
		mix[30] = -std::numeric_limits<float>::infinity();
		limiter.Process(mix);
		CHECK(std::ranges::all_of(mix, [](float sample) { return sample == 0.0f || sample == 0.5f; }));
		CHECK(mix.back() == 0.5f);
		CHECK(limiter.GetGain() == 1.0f);
	}

	TEST_CASE("A mix past full scale is limited, and the stats say by how much")
	{
		VoiceScene scene(64);
		for (int i = 0; i < 12; i++)
			scene.Add("Loud", 1.0f);
		AudioSystem& audio = scene.Start();
		CHECK(audio.GetStats().LimiterReduction == 0.0f);
		scene.Run(0.5f);
		// 12 tones of 8000/32768 add up to 2.93.
		CHECK(audio.GetStats().LimiterReduction == doctest::Approx(20.0 * std::log10(2.93)).epsilon(0.05));
		const std::vector<float> mix = scene.Listen(0.5f);
		CHECK(Peak(mix) <= 1.0f);
		CHECK(Peak(mix) > 0.95f);
		CHECK(audio.SetBusVolume(AudioBus::Master, 0.1f));
		scene.Run(2.0f);
		CHECK(audio.GetStats().LimiterReduction == 0.0f);
	}

	TEST_CASE("Over MaxVoices the highest priorities sound, then the loudest")
	{
		VoiceScene scene(2);
		Entity quiet = scene.Add("Quiet", 0.1f);
		Entity loud = scene.Add("Loud", 1.0f);
		Entity middle = scene.Add("Middle", 0.5f);
		Entity important = scene.Add("Important", 0.01f, 5);
		AudioSystem& audio = scene.Start();
		const auto silenced = [&] {
			std::string names;
			for (Entity entity : { quiet, loud, middle, important })
			{
				CHECK(audio.IsPlaying(entity));
				if (audio.IsSilenced(entity))
					names += entity.GetName() + " ";
			}
			return names;
		};
		CHECK(silenced() == "Quiet Middle ");
		scene.Run(0.1f);
		CHECK(silenced() == "Quiet Middle ");
		AudioStats stats = audio.GetStats();
		CHECK(stats.Playing == 2);
		CHECK(stats.Silenced == 2);
		CHECK(stats.Dropped == 0);
		CHECK(stats.MaxVoices == 2);

		// Priority applies while playing.
		quiet.GetComponent<AudioSourceComponent>().Priority = 6;
		scene.Run(0.1f);
		CHECK(silenced() == "Loud Middle ");
		// A voice that ends makes room for the next.
		audio.Stop(quiet);
		scene.Run(0.1f);
		CHECK(audio.IsSilenced(middle));
		CHECK_FALSE(audio.IsSilenced(loud));
		// So does the volume of its bus.
		middle.GetComponent<AudioSourceComponent>().Bus = AudioBus::Music;
		REQUIRE(audio.Play(middle));
		audio.SetBusVolume(AudioBus::SFX, 0.2f);
		scene.Run(0.1f);
		CHECK(audio.IsSilenced(loud));
		CHECK_FALSE(audio.IsSilenced(middle));
	}

	TEST_CASE("Nearly equal voices do not swap, and ties go to the lower ID")
	{
		VoiceScene scene(1);
		Entity first = scene.Add("First", 0.5f);
		Entity second = scene.Add("Second", 0.5f);
		AudioSystem& audio = scene.Start();
		Entity winner = first.GetUUID() < second.GetUUID() ? first : second;
		Entity loser = winner == first ? second : first;
		CHECK_FALSE(audio.IsSilenced(winner));
		loser.GetComponent<AudioSourceComponent>().Volume = 0.6f;
		REQUIRE(audio.Play(loser));
		scene.Run(0.1f);
		CHECK(audio.IsSilenced(loser));
		loser.GetComponent<AudioSourceComponent>().Volume = 0.7f;
		REQUIRE(audio.Play(loser));
		scene.Run(0.1f);
		CHECK_FALSE(audio.IsSilenced(loser));
		CHECK(audio.IsSilenced(winner));
	}

	TEST_CASE("A silenced source keeps its place, and fades back in there")
	{
		for (const bool stream : { false, true })
		{
			CAPTURE(stream);
			VoiceScene scene(1);
			Entity tones = scene.Add("Tones", 0.5f, 0, "Assets/TwoTones.wav", false);
			tones.GetComponent<AudioSourceComponent>().Stream = stream;
			Entity blocker = scene.Add("Blocker", 1.0f);
			blocker.GetComponent<AudioSourceComponent>().PlayOnStart = false;
			AudioSystem& audio = scene.Start();
			scene.Run(0.2f);
			REQUIRE(audio.Play(blocker));
			scene.Run(1.1f);
			CHECK(audio.IsSilenced(tones));
			CHECK(audio.IsPlaying(tones));
			audio.Stop(blocker);
			scene.Run(Step);
			CHECK_FALSE(audio.IsSilenced(tones));
			// 1.3 s in: the second tone. (The limiter still holds the end of the blocker's.)
			scene.Listen(0.02f);
			const std::vector<float> mix = scene.Listen(0.25f);
			CHECK(UpwardCrossings(mix) == doctest::Approx(220).epsilon(0.01));
			CHECK(LargestStep(mix) < 0.02f);
			// It ends when it would have ended.
			CHECK(audio.IsPlaying(tones));
			scene.Run(0.5f);
			CHECK_FALSE(audio.IsPlaying(tones));
		}
	}

	TEST_CASE("A silenced source keeps its place while no update runs, and past the end of its loop")
	{
		VoiceScene scene(1);
		Entity tones = scene.Add("Tones", 0.5f, 0, "Assets/TwoTones.wav");
		Entity blocker = scene.Add("Blocker", 1.0f);
		AudioSystem& audio = scene.Start();
		scene.Run(0.1f);
		CHECK(audio.IsSilenced(tones));
		// As while the game is paused: the mix runs on.
		scene.Listen(3.1f);
		audio.Stop(blocker);
		scene.Run(Step);
		CHECK_FALSE(audio.IsSilenced(tones));
		// 3.2 s in, 1.2 s into the second round.
		CHECK(UpwardCrossings(scene.Listen(0.25f)) == doctest::Approx(220).epsilon(0.02));
	}

	TEST_CASE("A silenced source moves through its clip at its Doppler-shifted speed")
	{
		VoiceScene scene(1);
		Entity leaving = scene.AddSpatial("Leaving", { 0.0f, 0.0f, -2.0f });
		leaving.GetComponent<AudioSourceComponent>().Doppler = 1.0f;
		leaving.GetComponent<AudioSourceComponent>().Loop = false;
		scene.Add("Blocker", 1.0f, 1);
		AudioSystem& audio = scene.Start();
		CHECK(audio.IsSilenced(leaving));
		// At 100 units per second the two seconds of the clip take 2 * (343 + 100) / 343 = 2.58.
		const auto run = [&](int frames) {
			for (int i = 0; i < frames; i++)
			{
				leaving.GetComponent<TransformComponent>().Translation.z -= 100.0f * Step;
				scene.Run(Step);
			}
		};
		run(150);
		CHECK(audio.IsPlaying(leaving));
		run(10);
		CHECK_FALSE(audio.IsPlaying(leaving));
	}

	TEST_CASE("A source resumes wherever its loop is, at its start too")
	{
		VoiceScene scene(1);
		Entity loop = scene.Add("Loop", 1.0f, 0, "Assets/Short.wav");
		Entity silent = scene.Add("Silent", 0.0f, 1);
		silent.GetComponent<AudioSourceComponent>().PlayOnStart = false;
		AudioSystem& audio = scene.Start();
		scene.Run(0.1f);
		// Once per frame of the clip.
		for (int i = 0; i < 96; i++)
		{
			REQUIRE(audio.Play(silent));
			audio.Update(0.0f);
			scene.Listen((960.5f + static_cast<float>(i)) / 48000.0f);
			audio.Stop(silent);
			audio.Update(0.0f);
			if (const float peak = Peak(scene.Listen(0.03f)); !(peak > 0.2f))
			{
				CAPTURE(i);
				CHECK(peak > 0.2f);
			}
			CHECK(audio.IsPlaying(loop));
		}
	}

	TEST_CASE("A dropped one-shot fades out")
	{
		VoiceScene scene(1);
		Entity silent = scene.Add("Silent", 0.0f, 1);
		silent.GetComponent<AudioSourceComponent>().PlayOnStart = false;
		AudioSystem& audio = scene.Start();
		for (int i = 0; i < 10; i++)
		{
			REQUIRE(audio.PlayOneShot("Assets/Tone.wav", nullptr));
			scene.Run(0.1f);
			const float tonesOwn = LargestStep(scene.Listen(0.02f + 0.0003f * static_cast<float>(i)));
			std::vector<float> mix = scene.Listen(0.01f);
			REQUIRE(audio.Play(silent));
			audio.Update(0.0f);
			const std::vector<float> after = scene.Listen(0.03f);
			mix.insert(mix.end(), after.begin(), after.end());
			CHECK(LargestStep(mix) < tonesOwn * 1.2f);
			CHECK(Peak(std::span(mix).last(480)) == 0.0f);
			audio.Stop(silent);
			scene.Run(Step);
			CHECK(audio.GetActiveSoundCount() == 0);
		}
	}

	TEST_CASE("Silencing and resuming do not click")
	{
		for (const bool stream : { false, true })
		{
			CAPTURE(stream);
			VoiceScene scene(1);
			Entity tone = scene.Add("Tone", 1.0f);
			tone.GetComponent<AudioSourceComponent>().Stream = stream;
			Entity silent = scene.Add("Silent", 0.0f, 1);
			silent.GetComponent<AudioSourceComponent>().PlayOnStart = false;
			AudioSystem& audio = scene.Start();
			scene.Run(0.1f);
			const float tonesOwn = LargestStep(scene.Listen(0.1f));
			// At every phase of the tone. OnUpdate mixes a frame unheard, so the fades are caught by updates of no time.
			for (int i = 0; i < 20; i++)
			{
				REQUIRE(audio.Play(silent));
				audio.Update(0.0f);
				CHECK(audio.IsSilenced(tone));
				std::vector<float> mix = scene.Listen(i % 2 == 0 ? 0.0301f : 0.004f);
				audio.Stop(silent);
				audio.Update(0.0f);
				CHECK_FALSE(audio.IsSilenced(tone));
				const std::vector<float> resumed = scene.Listen(0.0507f);
				mix.insert(mix.end(), resumed.begin(), resumed.end());
				CHECK(LargestStep(mix) < tonesOwn * 1.2f);
				CHECK(Peak(std::span(mix).last(480)) > 0.2f);
			}
		}
	}

	TEST_CASE("Silenced sources end, loop on and suspend their effects")
	{
		VoiceScene scene(1);
		scene.Add("Blocker", 1.0f, 9);
		Entity once = scene.Add("Once", 0.5f, 0, "Assets/Tone.wav", false);
		once.GetComponent<AudioSourceComponent>().Pitch = 2.0f;
		once.GetComponent<AudioSourceComponent>().Distortion = 0.5f;
		Entity looping = scene.Add("Looping", 0.5f);
		Entity distorted = scene.Add("Distorted", 0.4f);
		distorted.GetComponent<AudioSourceComponent>().Distortion = 0.5f;
		AudioSystem& audio = scene.Start();
		scene.Run(0.8f);
		CHECK(audio.IsPlaying(once));
		CHECK_FALSE(audio.IsProcessingSourceEffects(once));
		scene.Run(0.4f);
		// Two seconds at twice the speed.
		CHECK_FALSE(audio.IsPlaying(once));
		CHECK_FALSE(audio.IsSilenced(once));
		CHECK(audio.GetStats().Silenced == 2);
		scene.Run(3.0f);
		CHECK(audio.IsPlaying(looping));
		audio.Stop(scene.GetScene().FindEntityByName("Blocker"));
		scene.Run(0.1f);
		CHECK_FALSE(audio.IsSilenced(looping));
		CHECK_FALSE(audio.IsPlaying(once));
		CHECK(std::abs(Peak(scene.Listen(0.1f)) - 0.122f) < 0.003f);
		// Its effects were suspended.
		CHECK_FALSE(audio.IsProcessingSourceEffects(distorted));
		audio.Stop(looping);
		scene.Run(0.1f);
		CHECK(audio.IsProcessingSourceEffects(distorted));
		CHECK(Peak(scene.Listen(0.1f)) > 0.05f);
	}

	TEST_CASE("One-shots over MaxVoices are dropped, quiet or cut short, and still report success")
	{
		VoiceScene scene(2);
		Entity music = scene.Add("Music", 1.0f, 1);
		AudioSystem& audio = scene.Start();
		scene.Run(0.1f);
		for (int i = 0; i < 5; i++)
			CHECK(audio.PlayOneShot("Assets/Tone.wav", nullptr, 0.5f));
		CHECK_FALSE(audio.PlayOneShot("Assets/Missing.wav", nullptr));
		// Nothing over the limit sounds, not even until the update.
		CHECK(Peak(scene.Listen(0.05f)) < 0.245f * 1.5f + 0.01f);
		scene.Run(Step);
		CHECK_FALSE(audio.IsSilenced(music));
		CHECK(audio.GetStats().Playing == 2);
		CHECK(audio.GetStats().Dropped == 4);
		CHECK(audio.GetActiveSoundCount() == 2);

		// A louder one takes the place of the one playing, an important one that of the music.
		CHECK(audio.PlayOneShot("Assets/Tone.wav", nullptr, 0.9f));
		scene.Run(0.1f);
		CHECK(audio.GetStats().Dropped == 5);
		CHECK(audio.GetActiveSoundCount() == 2);
		AudioOneShotOptions important;
		important.Priority = 2;
		CHECK(audio.PlayOneShot("Assets/Tone.wav", nullptr, 0.1f, AudioBus::SFX, important));
		CHECK(audio.PlayOneShot("Assets/Tone.wav", nullptr, 0.1f, AudioBus::SFX, important));
		scene.Run(0.1f);
		CHECK(audio.IsSilenced(music));
		CHECK(audio.IsPlaying(music));
		scene.Run(2.2f);
		CHECK_FALSE(audio.IsSilenced(music));
		CHECK(audio.GetActiveSoundCount() == 1);
	}

	TEST_CASE("A solid body in the way occludes a source, smoothly")
	{
		VoiceScene scene(8);
		Entity speaker = scene.Add("Speaker", 1.0f);
		speaker.GetComponent<AudioSourceComponent>().Spatial = true;
		speaker.GetComponent<TransformComponent>().Translation = { 0.0f, 0.0f, -4.0f };
		AudioSystem& audio = scene.Start();
		Entity wall = scene.AddWall({ 0.0f, 0.0f, -2.0f });
		scene.Run(0.2f);
		CHECK(audio.GetOcclusion(speaker) == 0.0f);
		const float open = Peak(scene.Listen(0.1f));

		speaker.GetComponent<AudioSourceComponent>().Occlusion = 0.8f;
		scene.Run(Step);
		CHECK(audio.GetOcclusion(speaker) > 0.0f);
		CHECK(audio.GetOcclusion(speaker) < 0.3f);
		scene.Run(1.0f);
		CHECK(audio.GetOcclusion(speaker) == 0.8f);
		CHECK(Peak(scene.Listen(0.1f)) < open * 0.62f);

		scene.GetScene().DestroyEntity(wall);
		scene.Run(1.0f);
		CHECK(audio.GetOcclusion(speaker) == 0.0f);
		CHECK(std::abs(Peak(scene.Listen(0.1f)) - open) < open * 0.02f);
	}

	TEST_CASE("Occlusion muffles, and leaves a lower LowPass alone")
	{
		const auto level = [](float occlusion, float lowPass) {
			VoiceScene scene(8);
			Entity speaker = scene.AddSpatial("Speaker", { 0.0f, 0.0f, -4.0f }, "Assets/High.wav");
			speaker.GetComponent<AudioSourceComponent>().Occlusion = occlusion;
			speaker.GetComponent<AudioSourceComponent>().LowPass = lowPass;
			scene.AddWall({ 0.0f, 0.0f, -2.0f });
			scene.Start();
			scene.Run(1.0f);
			return Peak(scene.Listen(0.1f));
		};
		const float open = level(0.0f, 0.0f);
		// Half the volume, and a 500 Hz low-pass (12 dB per octave) three octaves above its cutoff.
		CHECK(level(1.0f, 0.0f) < open * 0.012f);
		CHECK(level(1.0f, 0.0f) > open * 0.004f);
		const float dull = level(0.0f, 200.0f);
		CHECK(std::abs(level(1.0f, 200.0f) - dull * 0.5f) < dull * 0.05f);
	}

	TEST_CASE("A source that a script moves into the open as it starts plays at full volume")
	{
		const auto level = [](float occlusion) {
			VoiceScene scene(8);
			Entity speaker = scene.AddSpatial("Speaker", { 0.0f, 0.0f, -4.0f });
			speaker.GetComponent<AudioSourceComponent>().Occlusion = occlusion;
			scene.AddScript(speaker, "local S = {}\nfunction S:OnCreate() self.Entity.Translation = Vec3(0, 0, 4) end\nreturn S\n");
			scene.AddWall({ 0.0f, 0.0f, -2.0f });
			AudioSystem& audio = scene.Start();
			scene.Run(0.5f);
			CHECK(audio.GetOcclusion(speaker) == 0.0f);
			return Peak(scene.Listen(0.1f));
		};
		const float open = level(0.0f);
		CHECK(open > 0.01f);
		CHECK(std::abs(level(1.0f) - open) < open * 0.02f);
	}

	TEST_CASE("The nearer of two sources sounds")
	{
		VoiceScene scene(1);
		Entity first = scene.AddSpatial("First", { 0.0f, 0.0f, -2.0f });
		Entity second = scene.AddSpatial("Second", { 0.0f, 0.0f, -20.0f });
		AudioSystem& audio = scene.Start();
		CHECK_FALSE(audio.IsSilenced(first));
		CHECK(audio.IsSilenced(second));
		std::swap(first.GetComponent<TransformComponent>().Translation, second.GetComponent<TransformComponent>().Translation);
		scene.Run(0.1f);
		CHECK(audio.IsSilenced(first));
		CHECK_FALSE(audio.IsSilenced(second));
	}

	TEST_CASE("The nearer of two far one-shots sounds")
	{
		VoiceScene scene(1);
		AudioSystem& audio = scene.Start();
		const glm::vec3 distant(0.0f, 0.0f, -1000.0f);
		const glm::vec3 nearer(0.0f, 0.0f, -100.0f);
		REQUIRE(audio.PlayOneShot("Assets/Tone.wav", &distant));
		scene.Run(0.1f);
		const float before = Peak(scene.Listen(0.1f));
		REQUIRE(audio.PlayOneShot("Assets/Tone.wav", &nearer));
		scene.Run(0.1f);
		CHECK(audio.GetStats().Dropped == 1);
		CHECK(Peak(scene.Listen(0.1f)) > before * 5.0f);
	}

	TEST_CASE("What a source or listener is mounted on, or lies on, does not occlude")
	{
		VoiceScene scene(8);
		Entity crate = scene.AddWall({ 0.0f, 0.0f, -6.0f });
		Entity vehicle = scene.AddWall({ 0.0f, 0.0f, -1.5f });
		Entity speaker = scene.AddSpatial("Speaker", { 0.0f, 0.0f, 0.0f });
		speaker.GetComponent<AudioSourceComponent>().Occlusion = 1.0f;
		scene.GetScene().SetParent(speaker, crate, false);
		scene.GetScene().SetParent(scene.GetListener(), vehicle, false);
		scene.GetListener().GetComponent<TransformComponent>().Translation = { 0.0f, 0.0f, 1.5f };
		// On and just inside the face of a wall to the right of the listener.
		scene.AddWall({ 3.0f, 0.0f, 0.0f });
		Entity touching = scene.AddSpatial("Touching", { 2.55f, 0.0f, 0.0f });
		Entity inside = scene.AddSpatial("Inside", { 2.8f, 0.0f, 0.0f });
		touching.GetComponent<AudioSourceComponent>().Occlusion = 1.0f;
		inside.GetComponent<AudioSourceComponent>().Occlusion = 1.0f;
		AudioSystem& audio = scene.Start();
		scene.Run(0.5f);
		CHECK(audio.GetOcclusion(speaker) == 0.0f);
		CHECK(audio.GetOcclusion(touching) == 0.0f);
		CHECK(audio.GetOcclusion(inside) == 1.0f);
	}

	TEST_CASE("A wall that comes in the way of a one-shot occludes it")
	{
		VoiceScene scene(8);
		AudioSystem& audio = scene.Start();
		const glm::vec3 position(0.0f, 0.0f, -4.0f);
		AudioOneShotOptions options;
		options.Occlusion = 1.0f;
		REQUIRE(audio.PlayOneShot("Assets/Tone.wav", &position, 1.0f, AudioBus::SFX, options));
		scene.Run(0.1f);
		const float open = Peak(scene.Listen(0.1f));
		scene.AddWall({ 0.0f, 0.0f, -2.0f });
		scene.Run(0.8f);
		CHECK(Peak(scene.Listen(0.1f)) < open * 0.55f);
	}

	TEST_CASE("Triggers, characters and what the source or listener belongs to do not occlude")
	{
		VoiceScene scene(8);
		Entity speaker = scene.Add("Speaker", 1.0f);
		auto& source = speaker.GetComponent<AudioSourceComponent>();
		source.Spatial = true;
		source.Occlusion = 1.0f;
		speaker.GetComponent<TransformComponent>().Translation = { 0.0f, 0.0f, -6.0f };
		scene.AddWall({ 0.0f, 0.0f, -2.0f }, true);
		Entity character = scene.GetScene().CreateEntity("Character");
		character.GetComponent<TransformComponent>().Translation = { 0.0f, 0.0f, -3.0f };
		character.AddComponent<CharacterControllerComponent>().GravityFactor = 0.0f;
		character.AddComponent<CapsuleColliderComponent>();
		// The box around the speaker, and one the listener carries.
		Entity box = scene.AddWall({ 0.0f, 0.0f, 1.0f });
		scene.GetScene().SetParent(box, speaker, false);
		Entity held = scene.AddWall({ 0.0f, 0.0f, -1.0f });
		scene.GetScene().SetParent(held, scene.GetListener(), false);
		AudioSystem& audio = scene.Start();
		scene.Run(0.1f);
		CHECK(audio.GetOcclusion(speaker) == 0.0f);

		// A real wall does, at once for a sound that starts behind it, and for one-shots.
		scene.AddWall({ 0.0f, 0.0f, -4.4f });
		scene.Run(Step);
		REQUIRE(audio.Play(speaker));
		CHECK(audio.GetOcclusion(speaker) == 1.0f);
		audio.Stop(speaker);
		CHECK(audio.GetOcclusion(speaker) == 0.0f);
		const glm::vec3 behind(0.0f, 0.0f, -6.0f);
		const auto level = [&](float occlusion) {
			AudioOneShotOptions options;
			options.Occlusion = occlusion;
			CHECK(audio.PlayOneShot("Assets/Tone.wav", &behind, 1.0f, AudioBus::SFX, options));
			scene.Listen(0.02f);
			const float peak = Peak(scene.Listen(0.1f));
			scene.Run(2.1f);
			return peak;
		};
		const float open = level(0.0f);
		CHECK(level(1.0f) < open * 0.5f);
		AudioOneShotOptions invalid;
		invalid.Occlusion = 1.5f;
		CHECK_FALSE(audio.PlayOneShot("Assets/Tone.wav", &behind, 1.0f, AudioBus::SFX, invalid));
	}

	TEST_CASE("An occluded source gives way to an open one as loud")
	{
		VoiceScene scene(1);
		std::vector<Entity> speakers;
		for (const float x : { -4.0f, 4.0f })
		{
			Entity speaker = scene.Add("Speaker", 1.0f);
			speaker.GetComponent<AudioSourceComponent>().Spatial = true;
			speaker.GetComponent<AudioSourceComponent>().Occlusion = 1.0f;
			speaker.GetComponent<TransformComponent>().Translation = { x, 0.0f, 0.0f };
			speakers.push_back(speaker);
		}
		AudioSystem& audio = scene.Start();
		scene.Run(0.1f);
		const size_t heard = audio.IsSilenced(speakers[0]) ? 1 : 0;
		scene.AddWall({ heard == 0 ? -2.0f : 2.0f, 0.0f, 0.0f });
		scene.Run(0.5f);
		CHECK(audio.IsSilenced(speakers[heard]));
		CHECK_FALSE(audio.IsSilenced(speakers[1 - heard]));
	}

	TEST_CASE("audio.stats reports the playing scene, and scripts give one-shots a priority")
	{
		using SueviteTest::Run;
		HeadlessAudio engine;
		SueviteTest::TempProject project("AudioVoicesAutomation");
		project.WriteFile("Assets/Tone.wav", SueviteTest::MakeWav(2.0f, 48000));
		project.WriteFile("Assets/Shots.lua", R"(
			local S = {}
			function S:OnCreate() self.Frame = 0 end
			function S:OnUpdate()
				self.Frame = self.Frame + 1
				if self.Frame == 1 then Audio.PlayOneShot("Assets/Tone.wav", nil, 0.1, "SFX") end
				if self.Frame == 2 then Audio.PlayOneShot("Assets/Tone.wav", nil, 0.1, "SFX", { Priority = 5 }) end
			end
			return S)");
		CommandRegistry registry;
		RegisterBuiltinCommands(registry);
		AutomationSession session;
		Run(registry, session, "scene.new", { { "name", "Voices" }, { "empty", true } });
		Run(registry, session, "project.set", { { "maxVoices", 2 } });
		for (const char* name : { "A", "B", "C" })
		{
			Run(registry, session, "entity.create", { { "name", name } });
			Run(registry, session, "component.set", { { "entity", name }, { "component", "AudioSource" }, { "data", { { "Clip", "Assets/Tone.wav" }, { "Loop", true }, { "PlayOnStart", true }, { "Spatial", false }, { "Priority", 1 } } } });
		}
		Run(registry, session, "entity.create", { { "name", "Shots" } });
		Run(registry, session, "component.set", { { "entity", "Shots" }, { "component", "Script" }, { "data", { { "Script", "Assets/Shots.lua" } } } });
		Run(registry, session, "play.start");
		nlohmann::json stats = Run(registry, session, "audio.stats");
		CHECK(stats["playing"] == 2);
		CHECK(stats["silenced"] == 1);
		CHECK(stats["dropped"] == 0);
		CHECK(stats["maxVoices"] == 2);
		Run(registry, session, "play.step", { { "frames", 1 } });
		CHECK(Run(registry, session, "audio.stats")["dropped"] == 1);
		Run(registry, session, "play.step", { { "frames", 1 } });
		stats = Run(registry, session, "audio.stats");
		CHECK(stats["playing"] == 2);
		CHECK(stats["silenced"] == 2);
		CHECK(stats["dropped"] == 1);
		Run(registry, session, "play.stop");
	}

	TEST_CASE("MaxVoices is a validated project setting")
	{
		SueviteTest::TempProject temp("AudioVoicesSetting");
		CHECK(Project::GetActiveMaxVoices() == ProjectConfig::DefaultMaxVoices);
		Project::GetActive()->GetConfig().MaxVoices = 12;
		std::string error;
		REQUIRE_MESSAGE(Project::GetActive()->Save(error), error);
		const std::filesystem::path file = temp.GetDirectory() / Project::FileName;
		nlohmann::json data = nlohmann::json::parse(*FileSystem::ReadTextFile(file));
		CHECK(data["MaxVoices"] == 12);
		const auto load = [&](const nlohmann::json& value) {
			REQUIRE(FileSystem::WriteTextFile(file, value.dump()));
			return Project::Load(temp.GetDirectory(), error);
		};
		const Ref<Project> kept = load(data);
		REQUIRE_MESSAGE(kept, error);
		CHECK(kept->GetConfig().MaxVoices == 12);
		for (const nlohmann::json& bad : { nlohmann::json(0), nlohmann::json(1025), nlohmann::json(-1), nlohmann::json("7") })
		{
			data["MaxVoices"] = bad;
			CHECK_FALSE(load(data));
			CHECK(error.find("MaxVoices must be an integer in [1, 1024]") != std::string::npos);
		}
		data.erase("MaxVoices");
		const Ref<Project> older = load(data);
		REQUIRE_MESSAGE(older, error);
		CHECK(older->GetConfig().MaxVoices == ProjectConfig::DefaultMaxVoices);
	}
}
