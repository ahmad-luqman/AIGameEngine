#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Suevite {

	// Keeps a mix within full scale without clipping it: it looks LookAheadSeconds ahead (the delay it adds), turns the
	// gain down before a peak arrives and back up slowly after it. A mix that stays within full scale passes unchanged.
	// Process never allocates or blocks, so it can run on the audio thread.
	class Limiter
	{
	public:
		static constexpr float LookAheadSeconds = 0.002f;
		static constexpr float ReleaseSeconds = 0.1f;

		Limiter(uint32_t channels, uint32_t sampleRate);

		// Forgets the mix so far. Not while another thread is in Process.
		void Reset();
		// Limits interleaved frames in place.
		void Process(std::span<float> samples);

		uint32_t GetChannels() const { return m_Channels; }
		uint32_t GetDelayFrames() const { return static_cast<uint32_t>(m_Gains.size()) - 1; }
		// The gain at the end of the last block, 1 while nothing is limited. Safe from any thread.
		float GetGain() const { return m_PublishedGain.load(std::memory_order_relaxed); }

	private:
		struct Need
		{
			uint64_t Frame = 0;
			float Gain = 1.0f;
		};

		// The lowest gain any frame of the window needs, after adding this frame's.
		float AddNeed(float gain);

	private:
		uint32_t m_Channels = 0;
		double m_Release = 0.0;
		uint64_t m_Frame = 0;
		// Rings of one window: the delayed frames, and the gains whose average is applied. The average is a ramp that has
		// reached what a frame needs when the frame comes out.
		std::vector<float> m_Delay;
		std::vector<float> m_Gains;
		double m_GainSum = 0.0;
		size_t m_Position = 0;
		// Frames since a gain below 1 went into m_Gains.
		size_t m_UnityFrames = 0;
		// In double: near 1 the release is smaller than a float can add.
		double m_Envelope = 1.0;
		// The needs that can still be the window's lowest, ascending: a ring, as a deque could allocate.
		std::vector<Need> m_Needs;
		size_t m_FirstNeed = 0;
		size_t m_NeedCount = 0;
		std::atomic<float> m_PublishedGain = 1.0f;
	};

}
