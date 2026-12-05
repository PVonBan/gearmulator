#include "ol3sDevice.h"

#include "ol3s_mcu.h"
#include "ol3ssysex.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace boss
{
	namespace
	{
		// A change within this long of the start is recalled in place (nothing was heard yet)
		constexpr float kInPlaceSeconds = 0.5f;
		// The incoming unit's echoes and reverb build up from the input for this long before the crossover starts (a
		// recall starts them from an empty memory, as on the unit), and the crossover lasts long enough not to be
		// heard as a cut.
		constexpr float kWarmUpSeconds = 0.25f;
		constexpr float kCrossoverSeconds = 0.25f;
		// The incoming unit that never muted took nothing that reloads (a program change on another channel, the same
		// patch); one that is still loading after this long crosses over all the same, it is where the host's edits are
		constexpr float kNoMuteSeconds = 0.5f;
		constexpr float kMaxLoadSeconds = 3.0f;
		constexpr int32_t kFaderFull = 0x7ff;

		uint32_t samplesFor(const float _seconds, const float _rate)
		{
			return std::max<uint32_t>(1, static_cast<uint32_t>(std::lround(_seconds * _rate)));
		}
	}

	Ol3sDevice::Ol3sDevice(const synthLib::DeviceCreateParams& _params) : synthLib::Device(_params)
	{
		for (auto& unit : m_units)
		{
			unit = std::make_unique<Ol3s>(_params);
			if (unit->isValid())
				unit->factoryReset();
		}
	}

	Ol3sDevice::~Ol3sDevice() = default;

	bool Ol3sDevice::setSamplerate(const float _rate)
	{
		bool ok = true;
		for (auto& unit : m_units)
			ok = unit->setSamplerate(_rate) && ok;
		return ok;
	}

	bool Ol3sDevice::getState(std::vector<uint8_t>& _state, const synthLib::StateType _type)
	{
		return control().getState(_state, _type);
	}

	bool Ol3sDevice::getStateWithPendingMidi(std::vector<uint8_t>& _state, const synthLib::StateType _type,
		const std::vector<synthLib::SMidiEvent>& _pendingMidi)
	{
		return control().getStateWithPendingMidi(_state, _type, _pendingMidi);
	}

	bool Ol3sDevice::setState(const std::vector<uint8_t>& _state, const synthLib::StateType _type)
	{
		// A whole state replaces everything, a takeover too: it lands on the unit that holds the newest edits, which
		// then plays alone, as it did before there were two units
		if (m_phase != Phase::Idle)
		{
			m_active ^= 1;
			m_phase = Phase::Idle;
			m_fade = m_fadeLength = 0;
		}
		return active().setState(_state, _type);
	}

	bool Ol3sDevice::isPatchChange(const synthLib::SMidiEvent& _ev)
	{
		if (_ev.sysex.empty())
			return (_ev.a & 0xf0) == 0xc0;

		// the controller's ordered writes come in its edit envelope: F0 7D 0B <sequence, 4 bytes> <message without F0>
		const auto& s = _ev.sysex;
		std::optional<ol3s::ParsedMessage> message;
		std::vector<uint8_t> inner;
		if (s.size() > 8 && s[1] == 0x7d && s[2] == 11)
		{
			inner.push_back(0xf0);
			inner.insert(inner.end(), s.begin() + 7, s.end());
			message = ol3s::parse(inner.data(), inner.size());
		}
		else
		{
			message = ol3s::parse(s.data(), s.size());
		}

		// a whole patch into the temporary buffer: the patch manager's load (algorithm, levels, ..., name)
		return message && message->kind == ol3s::ParsedMessage::Kind::DataSet1
			&& message->address == ol3s::kAddrTemporaryBuffer
			&& message->dataSize >= 1 + ol3s::kPatchNameMaxChars;
	}

	bool Ol3sDevice::sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response)
	{
		if (isPatchChange(_ev) && m_played >= samplesFor(kInPlaceSeconds, getSamplerate()))
		{
			if (m_phase == Phase::Idle)
			{
				beginTakeOver();
			}
			else if (m_phase != Phase::Crossing)
			{
				// another change while the new unit loads or warms up: it recalls that one too, wait for it again
				m_phase = Phase::Loading;
				m_phaseSamples = 0;
				m_seenMute = false;
			}
			// A change while the output crosses over is recalled in place by the unit that is taking over: rare (it
			// needs a change about 0.5 s after the last), and the old unit that still sounds hides part of the gap
		}
		return control().sendMidi(_ev, _response);
	}

	void Ol3sDevice::beginTakeOver()
	{
		auto& from = active();
		auto& to = incoming();

		// What a recall reads besides the patch itself. The resting unit is not running, so its SRAM can be written
		std::memcpy(to.mcu().sram.data(), from.mcu().sram.data(), kPatchMemoryBytes);

		std::vector<uint8_t> systemFrom, systemTo;
		if (from.m_state.readSystem(systemFrom) && (!to.m_state.readSystem(systemTo) || systemFrom != systemTo))
		{
			synthLib::SMidiEvent ev(synthLib::MidiEventSource::Host);
			const auto dt1 = ol3s::buildDataSet(ol3s::kDeviceIdBroadcast, ol3s::kAddrSystemFunction,
				systemFrom.data(), systemFrom.size());
			ev.sysex.assign(dt1.begin(), dt1.end());
			std::vector<synthLib::SMidiEvent> ignored;
			to.sendMidi(ev, ignored);
		}
		to.setInputVolume(from.m_inputVolume);

		m_phase = Phase::Loading;
		m_phaseSamples = 0;
		m_seenMute = false;
		m_fade = m_fadeLength = 0;

		// The editor follows the unit it talks to from here: its panel, LEDs and LCD as they are now
		from.readMidiOut(m_discard);
		m_discard.clear();
		to.emitFullState();
	}

	void Ol3sDevice::finishTakeOver()
	{
		// The new unit plays alone from here; the old one rests with the old patch
		active().setButtons(0);
		m_active ^= 1;
		m_phase = Phase::Idle;
		m_fade = m_fadeLength = 0;
	}

	void Ol3sDevice::step(const uint32_t _samples)
	{
		const float rate = getSamplerate();
		m_phaseSamples += _samples;
		switch (m_phase)
		{
		case Phase::Loading:
			{
				const auto& csp = incoming().cspDispatcher();
				const bool muted = csp.isMuted() || csp.isLoadMode();
				m_seenMute = m_seenMute || muted;
				const bool playsAgain = m_seenMute && !muted && csp.faderGain() >= kFaderFull;
				if (playsAgain || (!m_seenMute && m_phaseSamples >= samplesFor(kNoMuteSeconds, rate))
					|| m_phaseSamples >= samplesFor(kMaxLoadSeconds, rate))
				{
					m_phase = Phase::WarmUp;
					m_phaseSamples = 0;
				}
			}
			break;
		case Phase::WarmUp:
			if (m_phaseSamples >= samplesFor(kWarmUpSeconds, rate))
			{
				m_phase = Phase::Crossing;
				m_phaseSamples = 0;
				m_fade = 0;
				m_fadeLength = samplesFor(kCrossoverSeconds, rate);
			}
			break;
		default:
			break;
		}
	}

	void Ol3sDevice::forwardHostSettings()
	{
		for (auto& unit : m_units)
		{
			if (unit->getExtraLatencySamples() != getExtraLatencySamples())
				unit->setExtraLatencySamples(getExtraLatencySamples());
			unit->setNonRealtime(isNonRealtime());
		}
	}

	void Ol3sDevice::processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs,
		const size_t _samples)
	{
		forwardHostSettings();

		if (m_phase == Phase::Idle)
		{
			// one unit, the whole block, as without a second one
			active().processAudio(_inputs, _outputs, _samples);
			m_played += _samples;
			m_stepPhase = static_cast<uint32_t>((m_stepPhase + _samples) % kStep);
			return;
		}

		size_t done = 0;
		while (done < _samples)
		{
			if (m_phase == Phase::Idle)
			{
				// the crossover ended inside this block
				synthLib::TAudioInputs in{};
				synthLib::TAudioOutputs out{};
				for (size_t c = 0; c < in.size(); ++c)
					in[c] = _inputs[c] ? _inputs[c] + done : nullptr;
				for (size_t c = 0; c < out.size(); ++c)
					out[c] = _outputs[c] ? _outputs[c] + done : nullptr;
				active().processAudio(in, out, _samples - done);
				m_played += _samples - done;
				m_stepPhase = static_cast<uint32_t>((m_stepPhase + _samples - done) % kStep);
				return;
			}
			const size_t n = std::min<size_t>(_samples - done, kStep - m_stepPhase);

			synthLib::TAudioInputs in{};
			synthLib::TAudioOutputs out{};
			for (size_t c = 0; c < in.size(); ++c)
				in[c] = _inputs[c] ? _inputs[c] + done : nullptr;
			for (size_t c = 0; c < out.size(); ++c)
				out[c] = _outputs[c] ? _outputs[c] + done : nullptr;

			active().processAudio(in, out, n);

			if (m_phase != Phase::Idle)
			{
				// fed the input from the start of its recall
				if (m_bufL.size() < kStep)
				{
					m_bufL.resize(kStep);
					m_bufR.resize(kStep);
				}
				synthLib::TAudioOutputs next{};
				next.fill(m_bufL.data());
				next[0] = m_bufL.data();
				next[1] = m_bufR.data();
				incoming().processAudio(in, next, n);

				if (m_phase == Phase::Crossing)
				{
					for (size_t i = 0; i < n; ++i)
					{
						// The direct signal is the same in both units and sums in phase: gains that sum to one keep it
						// level (sin², cos²). The effects of two patches are unrelated and sum in power: gains whose
						// squares sum to one keep them level (sin, cos). The board cannot tell how much of each a
						// patch has, so the gains sit halfway between: within 1.5 dB of level for either.
						const double a = 1.5707963267948966 * double(m_fade) / double(m_fadeLength);
						const double s = std::sin(a), c = std::cos(a);
						const auto gIn = float(s * s + (s - s * s) * 0.5);
						const auto gOut = float(c * c + (c - c * c) * 0.5);
						out[0][i] = out[0][i] * gOut + m_bufL[i] * gIn;
						out[1][i] = out[1][i] * gOut + m_bufR[i] * gIn;
						if (++m_fade >= m_fadeLength)
						{
							for (size_t j = i + 1; j < n; ++j)
							{
								out[0][j] = m_bufL[j];
								out[1][j] = m_bufR[j];
							}
							finishTakeOver();
							break;
						}
					}
				}
			}

			done += n;
			m_played += n;
			m_stepPhase += static_cast<uint32_t>(n);
			if (m_stepPhase == kStep)
			{
				m_stepPhase = 0;
				if (m_phase != Phase::Idle)
					step(kStep);
			}
		}
	}

	void Ol3sDevice::readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		if (m_phase == Phase::Idle)
		{
			active().readMidiOut(_midiOut);
			return;
		}
		// the editor hears the unit it talks to; what the old one still says is about the old patch
		incoming().readMidiOut(_midiOut);
		active().readMidiOut(m_discard);
		m_discard.clear();
	}

	void Ol3sDevice::resetOnTransport()
	{
		active().resetOnTransport();
		if (m_phase != Phase::Idle)
			incoming().resetOnTransport();
	}

	void Ol3sDevice::resetOnTransportSettled()
	{
		active().resetOnTransportSettled();
		if (m_phase != Phase::Idle)
			incoming().resetOnTransportSettled();
	}
}
