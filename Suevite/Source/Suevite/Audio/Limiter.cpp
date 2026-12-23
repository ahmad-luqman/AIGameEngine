#include "Suevite/Audio/Limiter.h"

#include "Suevite/Core/Assert.h"

#include <algorithm>
#include <cmath>

namespace Suevite {

	Limiter::Limiter(uint32_t channels, uint32_t sampleRate)
		: m_Channels(channels)
	{
		SV_CORE_ASSERT(channels > 0 && sampleRate > 0, "a limiter needs a format");
		const auto window = static_cast<size_t>(std::max(1L, std::lround(LookAheadSeconds * static_cast<float>(sampleRate))));
		m_Release = 1.0 - std::exp(-1.0 / (static_cast<double>(ReleaseSeconds) * sampleRate));
		m_Delay.resize(window * channels);
		m_Gains.resize(window);
		m_Needs.resize(window);
		Reset();
	}

	void Limiter::Reset()
	{
		std::ranges::fill(m_Delay, 0.0f);
		std::ranges::fill(m_Gains, 1.0f);
		m_GainSum = static_cast<double>(m_Gains.size());
		m_UnityFrames = m_Gains.size();
		m_Position = 0;
		m_Envelope = 1.0;
		m_NeedCount = 0;
		m_PublishedGain.store(1.0f, std::memory_order_relaxed);
	}

	float Limiter::AddNeed(float gain)
	{
		const size_t capacity = m_Needs.size();
		if (m_NeedCount > 0 && m_Needs[m_FirstNeed].Frame + capacity <= m_Frame)
		{
			m_FirstNeed = (m_FirstNeed + 1) % capacity;
			m_NeedCount--;
		}
		// An earlier need that is no lower can never be the lowest again.
		while (m_NeedCount > 0 && m_Needs[(m_FirstNeed + m_NeedCount - 1) % capacity].Gain >= gain)
			m_NeedCount--;
		m_Needs[(m_FirstNeed + m_NeedCount) % capacity] = { m_Frame, gain };
		m_NeedCount++;
		return m_Needs[m_FirstNeed].Gain;
	}

	void Limiter::Process(std::span<float> samples)
	{
		const size_t window = m_Gains.size();
		float gain = 1.0f;
		for (size_t offset = 0; offset + m_Channels <= samples.size(); offset += m_Channels)
		{
			const std::span<float> frame = samples.subspan(offset, m_Channels);
			float peak = 0.0f;
			for (float& sample : frame)
			{
				// No gain makes these playable.
				if (!std::isfinite(sample))
					sample = 0.0f;
				peak = std::max(peak, std::abs(sample));
			}
			const float lowest = AddNeed(peak > 1.0f ? 1.0f / peak : 1.0f);
			m_Envelope = std::min(static_cast<double>(lowest), m_Envelope + (1.0 - m_Envelope) * m_Release);
			// Close enough to stop limiting, so the samples pass unchanged again.
			if (lowest == 1.0f && m_Envelope > 0.9999)
				m_Envelope = 1.0;

			const auto applied = static_cast<float>(m_Envelope);
			m_GainSum += static_cast<double>(applied) - m_Gains[m_Position];
			m_Gains[m_Position] = applied;
			m_UnityFrames = applied == 1.0f ? std::min(m_UnityFrames + 1, window) : 0;
			// Drops what rounding left in the sum.
			if (m_UnityFrames == window)
				m_GainSum = static_cast<double>(window);
			gain = static_cast<float>(m_GainSum / static_cast<double>(window));

			std::ranges::copy(frame, m_Delay.begin() + static_cast<std::ptrdiff_t>(m_Position * m_Channels));
			m_Position = (m_Position + 1) % window;
			for (size_t channel = 0; channel < m_Channels; channel++)
			{
				const float delayed = m_Delay[m_Position * m_Channels + channel];
				// The clamp is for rounding only.
				frame[channel] = gain == 1.0f ? delayed : std::clamp(delayed * gain, -1.0f, 1.0f);
			}
			m_Frame++;
		}
		m_PublishedGain.store(gain, std::memory_order_relaxed);
	}

}
