#include "device.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "board.h"
#include "firmware.h"
#include "rom.h"

#include "synthLib/deviceException.h"
#include "synthLib/midiToSysex.h"

namespace digiSpaceLib
{
	namespace
	{
		constexpr double StreamVolts = 0.35; // peak volts at the jacks for host full scale
		// The crossover from the unit that played to the one that recalled the new mode. It starts a while after the
		// new unit has every knob set, so its echoes and reverb have built up from the input (it starts from an empty
		// memory, as a mode change on the unit does), and lasts long enough not to be heard as a cut.
		constexpr float WarmUpSeconds = 0.25f;
		constexpr float CrossoverSeconds = 0.25f;
	} // namespace

	Device::Device(const synthLib::DeviceCreateParams& _params) : synthLib::Device(_params)
	{
		try
		{
			m_rom = std::make_unique<Rom>(_params.romData);
		}
		catch (const std::exception& e)
		{
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, e.what());
		}
		if (!m_rom->isDigiSpace())
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, "Not an RE-3 firmware image");
		// The host stream as jack volts, the same reference in and out: a fully dry signal keeps its level at INPUT
		// 34%, and host full scale at INPUT's panel "0" lights all the meter LEDs, the converter clipping 4 dB above.
		Board::AnalogIo::Calibration calibration;
		calibration.inputVoltsPerFullScale = calibration.outputVoltsPerFullScale = StreamVolts;
		setSamplerate(_params.hostSamplerate > 0 ? _params.hostSamplerate : float(Board::SampleRate));
		const auto hostRate = uint32_t(std::lround(m_samplerate));
		for (auto& unit : m_units)
			unit = std::make_unique<Unit>(*m_rom, calibration, hostRate);
		m_patch.set(Param::Mode, int(active().mode()));
		for (size_t k = 0; k < KnobCount; ++k)
			if (active().knob(k) >= 0)
				m_patch.set(Param(size_t(Param::Warmth) + k), active().knob(k));
		if (const auto memory = m_rom->factoryMemory(0))
			m_patch = *memory;
		for (auto& unit : m_units)
			unit->applyAnalog(m_patch);
		m_analogDirty = false;
	}

	Device::~Device() = default;

	bool Device::getState(std::vector<uint8_t>& _state, synthLib::StateType)
	{
		std::lock_guard lock(m_mutex);
		const auto patch = remote::makePatch(m_patch);
		_state.insert(_state.end(), patch.begin(), patch.end());
		return true;
	}

	bool Device::setState(const std::vector<uint8_t>& _state, synthLib::StateType)
	{
		synthLib::SysexBufferList messages;
		synthLib::MidiToSysex::splitMultipleSysex(messages, synthLib::SysexBuffer(_state.begin(), _state.end()));
		std::lock_guard lock(m_mutex);
		for (const auto& message : messages)
			receive(message);
		return !messages.empty();
	}

	void Device::readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		std::lock_guard lock(m_mutex);
		_midiOut.insert(_midiOut.end(), m_midiOut.begin(), m_midiOut.end());
		m_midiOut.clear();
	}

	bool Device::setSamplerate(const float _samplerate)
	{
		if (!(_samplerate > 0))
			return false;
		m_samplerate = _samplerate;
		for (auto& unit : m_units)
			if (unit)
				unit->board().setHostRate(uint32_t(std::lround(_samplerate)));
		m_controlInterval = std::max<uint32_t>(1, uint32_t(std::lround(_samplerate / 1000.0f)));
		m_controlPhase = 0;
		return true;
	}

	// The direct signal waits for the wet leg's converters; the host compensates it.
	uint32_t Device::getInternalLatencyInputToOutput() const { return candyVerbLib::HostLink::latency(); }

	void Device::processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs,
							  const size_t _samples)
	{
		// The plugin reports getExtraLatencySamples() of latency to the host. The board runs on the audio thread
		// and has no buffer of its own to hold the output back, so without this the host would compensate for a
		// delay that is not there and the output would land early (EMU-105). Zero unless configured.
		m_outputDelay.setLength(getExtraLatencySamples());

		const auto& cal = active().board().analogIo().calibration();
		size_t done = 0;
		while (done < _samples)
		{
			// A control step at the start of every interval, counted from the first sample: not once per host block.
			// The firmware's recalls and knob steps are decisions taken at these points, and with one step per block
			// a large buffer made them slow and a small one fast (the same patch played differently at 32 and 4096).
			if (m_controlPhase == 0)
			{
				std::lock_guard lock(m_mutex);
				control();
			}
			const size_t n = std::min<size_t>(_samples - done, m_controlInterval - m_controlPhase);
			auto* playing = &active();
			auto* incoming = m_takingOver ? &standby() : nullptr; // fed the input from the start of its recall
			for (size_t i = done; i < done + n; ++i)
			{
				const double left = _inputs[0] ? _inputs[0][i] : 0.0f;
				const double right = _inputs[1] ? _inputs[1][i] : left;
				const Board::AnalogIo::Stereo in{left * cal.inputVoltsPerFullScale, right * cal.inputVoltsPerFullScale};
				auto volts = playing->board().processHostFrame(in);
				if (incoming)
				{
					const auto next = incoming->board().processHostFrame(in);
					if (m_fadeLength && m_fadeDelay)
						--m_fadeDelay;
					else if (m_fadeLength)
					{
						// The dry signal is the same in both units and sums in phase: gains that sum to one keep it
						// level (sin², cos²). The wet signals of two modes are unrelated and sum in power: gains whose
						// squares sum to one keep them level (sin, cos). BALANCE sets how much of each there is.
						const double a = 1.5707963267948966 * double(m_fade) / double(m_fadeLength);
						const double s = std::sin(a), c = std::cos(a);
						const double gIn = s * s + (s - s * s) * m_fadeWet;
						const double gOut = c * c + (c - c * c) * m_fadeWet;
						volts = {volts[0] * gOut + next[0] * gIn, volts[1] * gOut + next[1] * gIn};
						if (++m_fade >= m_fadeLength)
						{
							// The new unit plays alone from here.
							m_active ^= 1;
							m_takingOver = false;
							m_fade = m_fadeLength = m_fadeDelay = 0;
							volts = next;
							playing = incoming;
							incoming = nullptr;
						}
					}
				}
				decltype(m_outputDelay)::Frame out{float(volts[0] / cal.outputVoltsPerFullScale),
												   float(volts[1] / cal.outputVoltsPerFullScale)};
				m_outputDelay.process(out);
				_outputs[0][i] = out[0];
				_outputs[1][i] = out[1];
			}
			done += n;
			m_controlPhase = (m_controlPhase + uint32_t(n)) % m_controlInterval;
		}
	}

	// One control step. The playing unit follows the patch; a mode change it has not been recalled into goes to
	// the other unit, which plays the new mode alone once it has crossed over.
	void Device::control()
	{
		if (m_analogDirty)
		{
			for (auto& unit : m_units)
				unit->applyAnalog(m_patch);
			m_analogDirty = false;
		}
		auto& playing = active();
		const uint32_t frames = playing.elapsedFrames();
		const auto mode = unsigned(m_patch[Param::Mode]);
		if (!m_takingOver && playing.inMode() && mode != playing.mode())
		{
			// Only once the playing unit is in a mode of its own: the first recall after the boot (or one that never
			// arrived) is made in place, before anything was heard.
			standby().prepareTakeOver();
			m_takingOver = true;
		}
		if (m_takingOver && !m_fadeLength && mode == playing.mode())
			m_takingOver = false; // changed back before the crossover: the playing unit simply carries on
		if (m_takingOver)
		{
			// The playing unit holds the patch it had; the knobs move on the unit that takes over.
			auto& next = standby();
			next.update(m_patch, next.elapsedFrames());
			if (!m_fadeLength && next.settled(m_patch))
			{
				m_fade = 0;
				m_fadeLength = std::max<uint32_t>(1, uint32_t(std::lround(m_samplerate * CrossoverSeconds)));
				m_fadeDelay = uint32_t(std::lround(m_samplerate * WarmUpSeconds));
				m_fadeWet = std::clamp(double(m_patch[Param::Balance]) / 100.0, 0.0, 1.0);
			}
		}
		else
			playing.update(m_patch, frames);
		updateMeter(frames);
	}

	// The meter approximates the six input LED thresholds from the panel spacing, with the top LED 3 dB below ADC clipping.
	void Device::updateMeter(const uint32_t _frames)
	{
		m_meterFrames += _frames;
		if (m_meterFrames < Board::SampleRate / 30)
			return;
		m_meterFrames = 0;
		static constexpr double topLed = 12, topLedDbfs = -3;
		static constexpr std::array<double, 6> thresholdsDb{-6, -3, 0, 3, 6, 12};
		const auto peak = active().board().inputPeak();
		const double db = peak ? 20.0 * std::log10(peak / 32768.0) : -200.0;
		uint8_t leds = 0;
		while (leds < thresholdsDb.size() && db >= topLedDbfs + thresholdsDb[leds] - topLed)
			++leds;
		if (leds == m_meterLeds)
			return;
		m_meterLeds = leds;
		emit(remote::makeInputMeter(leds));
	}

	void Device::resetOnTransport()
	{
		// the reverb's DRAM, silent: no echo or reverb tail reaches into the next play. The firmware, the patch and the
		// analog path stay as they are
		for (auto& unit : m_units)
			unit->board().clearDram();
	}

	bool Device::sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>&)
	{
		if (_ev.sysex.empty())
			return true; // the device owns the program changes: none from the host reaches the firmware
		std::lock_guard lock(m_mutex);
		receive(_ev.sysex);
		return true;
	}

	void Device::receive(const synthLib::SysexBuffer& _sysex)
	{
		const auto message = remote::parse(_sysex);
		if (!message)
			return;
		const auto set = [&](const Param _param, const int _value)
		{
			if (m_patch.set(_param, _value) && _param >= Param::InputLevel)
				m_analogDirty = true;
		};
		if (const auto* param = std::get_if<remote::SetParam>(&*message))
			set(param->param, param->value);
		else if (std::holds_alternative<remote::RequestPatch>(*message))
			emit(remote::makePatch(m_patch));
		else if (const auto* patch = std::get_if<Patch>(&*message))
		{
			for (size_t i = 0; i < ParamCount; ++i)
				set(Param(i), (*patch)[Param(i)]);
		}
	}

	void Device::emit(const remote::Bytes& _sysex)
	{
		synthLib::SMidiEvent ev(synthLib::MidiEventSource::Internal);
		ev.sysex.assign(_sysex.begin(), _sysex.end());
		m_midiOut.push_back(std::move(ev));
	}

} // namespace digiSpaceLib
