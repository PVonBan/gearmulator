#include "device.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "board.h"
#include "firmware.h"
#include "rom.h"

#include "synthLib/deviceException.h"
#include "synthLib/midiToSysex.h"

namespace candyVerbLib
{
	namespace
	{
		// The firmware's DSP-update thread recomputes and uploads well within this after the last MIDI byte;
		// only then does the edit buffer show what it accepted.
		constexpr uint32_t SettleFrames = Board::SampleRate * 3 / 10;
		constexpr double StreamVolts = 0.35; // peak volts at the jacks for host full scale
		// A recall on the standby unit: once it plays the new program, the crossover waits a warm-up (echoes and
		// reverb building from the input) and then crosses over.
		constexpr float QuietSeconds = 0.03f, WarmUpSeconds = 0.25f, CrossoverSeconds = 0.25f;
		constexpr float SilentReadySeconds = 1.5f;
		constexpr double LiveVolts = StreamVolts * 1e-3; // the wet leg 60 dB below full scale: a program plays
	}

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
		// The host stream as jack volts, the same reference in and out: a fully dry signal keeps its level at INPUT
		// 34%, and host full scale at INPUT's panel "0" lights all the meter LEDs, the converter clipping 4 dB above.
		// UNIGAIN stays at -20, the position matched to it (+4 only moves 24 dB from before the converter to after).
		AnalogIo::Calibration calibration;
		calibration.inputVoltsPerFullScale = calibration.outputVoltsPerFullScale = StreamVolts;
		for (size_t i = 0; i < m_boards.size(); ++i)
		{
			m_boards[i] = std::make_unique<Board>(*m_rom);
			m_firmwares[i] = std::make_unique<Firmware>(*m_boards[i]);
			m_boards[i]->configureAnalog(calibration);
		}
		setSamplerate(_params.hostSamplerate > 0 ? _params.hostSamplerate : float(Board::SampleRate));
		// Boot: the firmware initialises a blank battery RAM and uploads its first program.
		for (auto& board : m_boards)
			board->runStates(2 * Board::CpuStateRate);
		const auto edit = m_firmwares[m_active]->edit();
		m_patch.fromApr(edit);
		m_delivered = edit;
		applyAnalog();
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
		for (auto& board : m_boards)
			if (board)
				board->setHostRate(uint32_t(std::lround(_samplerate)));
		return true;
	}

	// The direct signal waits for the wet leg's converters; the host compensates it.
	uint32_t Device::getInternalLatencyInputToOutput() const { return HostLink::latency(); }

	// DSP frames run since the last call: the firmware's timing is board time, whatever the host rate.
	uint32_t Device::elapsedFrames()
	{
		const auto frames = active().audioFrames();
		const auto elapsed = frames >= m_boardFrames ? frames - m_boardFrames : frames;
		m_boardFrames = frames;
		return uint32_t(elapsed);
	}

	void Device::processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs,
							  const size_t _samples)
	{
		{
			std::lock_guard lock(m_mutex);
			if (m_analogDirty)
				applyAnalog();
			deliver();
		}
		// The plugin reports getExtraLatencySamples() of latency to the host. The board runs on the audio thread
		// and has no buffer of its own to hold the output back, so without this the host would compensate for a
		// delay that is not there and the output would land early (EMU-105). Zero unless configured.
		m_outputDelay.setLength(getExtraLatencySamples());

		const auto& cal = active().analogIo().calibration();
		const uint32_t quiet = std::max<uint32_t>(1, uint32_t(std::lround(m_samplerate * QuietSeconds)));
		m_envelopeDecay = std::exp(-1.0 / (0.005 * m_samplerate)); // a 5 ms peak follower
		const uint32_t timeout = uint32_t(std::lround(m_samplerate * SilentReadySeconds));
		for (size_t i = 0; i < _samples; ++i)
		{
			const double left = _inputs[0] ? _inputs[0][i] : 0.0f;
			const double right = _inputs[1] ? _inputs[1][i] : left;
			const AnalogIo::Stereo in{left * cal.inputVoltsPerFullScale, right * cal.inputVoltsPerFullScale};
			auto volts = active().processHostFrame(in);
			if (m_takingOver)
			{
				auto& next = standby();
				const auto incoming = next.processHostFrame(in);
				if (!m_fadeLength)
				{
					// Decided per sample, so the crossover lands on the same sample whatever the host's block size.
					// Ready once the upload's mute has come and gone, or, for a patch the firmware takes without
					// one, once it has had the time it needs to take it (as checkSettled waits).
					// Ready once the old program has stopped and the new one plays. Loading a program, the firmware
					// lets the old one run for 60 to 90 ms, then the wet leg is silent (far below any signal) for up
					// to 0.9 s while the new program loads, and comes back with it. A patch taken without a load, or
					// a silent input: once the longest load is surely over.
					const auto wet = next.wetVolts();
					m_wetEnvelope = std::max({std::abs(wet[0]), std::abs(wet[1]), m_wetEnvelope * m_envelopeDecay});
					const bool busy = next.pendingMidiBytes() || next.muting();
					m_unmuted = busy ? 0 : m_unmuted + 1;
					m_quiet = m_wetEnvelope < LiveVolts ? m_quiet + 1 : 0;
					m_sawLoad |= m_quiet >= quiet;
					if ((m_sawLoad && !busy && m_wetEnvelope >= LiveVolts) || m_unmuted >= timeout)
					{
						m_fade = 0;
						m_fadeLength = std::max<uint32_t>(1, uint32_t(std::lround(m_samplerate * CrossoverSeconds)));
						m_fadeDelay = uint32_t(std::lround(m_samplerate * WarmUpSeconds));
					}
				}
				else if (m_fadeDelay)
					--m_fadeDelay;
				else
				{
					// The dry signal sums in phase (gains summing to one), the two programs' wet signals in power
					// (squares summing to one); BALANCE sets how much of each there is.
					const double a = 1.5707963267948966 * double(m_fade) / double(m_fadeLength);
					const double s = std::sin(a), c = std::cos(a);
					const double gIn = s * s + (s - s * s) * m_fadeWet;
					const double gOut = c * c + (c - c * c) * m_fadeWet;
					volts = {volts[0] * gOut + incoming[0] * gIn, volts[1] * gOut + incoming[1] * gIn};
					if (++m_fade >= m_fadeLength)
					{
						// The new unit plays alone from here: its frames are the device's.
						m_active ^= 1;
						m_takingOver = false;
						m_fade = m_fadeLength = m_fadeDelay = 0;
						m_boardFrames = active().audioFrames();
						volts = incoming;
					}
				}
			}
			decltype(m_outputDelay)::Frame out{float(volts[0] / cal.outputVoltsPerFullScale),
											   float(volts[1] / cal.outputVoltsPerFullScale)};
			m_outputDelay.process(out);
			_outputs[0][i] = out[0];
			_outputs[1][i] = out[1];
		}
		std::lock_guard lock(m_mutex);
		m_heard = true;
		const auto frames = elapsedFrames();
		if (m_delivered && !m_takingOver && !active().pendingMidiBytes())
		{
			m_settleFrames += frames;
			checkSettled();
		}
		updateMeter(frames);
	}

	void Device::resetOnTransport()
	{
		// the reverb's DRAM and the chorus' delay memory, silent: no tail reaches into the next play. The firmware, the
		// patch and the analog path stay as they are
		for (auto& board : m_boards)
			board->clearDram();
	}

	bool Device::sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>&)
	{
		if (_ev.sysex.empty())
			return true; // the patch is set by SysEx only: no program change, CC or note reaches the firmware
		std::lock_guard lock(m_mutex);
		receive(_ev.sysex);
		return true;
	}

	void Device::receive(const synthLib::SysexBuffer& _sysex)
	{
		if (const auto message = remote::parse(_sysex))
		{
			if (const auto* set = std::get_if<remote::SetParam>(&*message))
				setParam(set->param, set->value);
			else if (std::holds_alternative<remote::RequestPatch>(*message))
				emit(remote::makePatch(m_patch));
			else if (const auto* patch = std::get_if<Patch>(&*message))
			{
				m_recall = true; // a recalled memory or preset
				for (size_t i = 0; i < ParamCount; ++i)
					setParam(Param(i), (*patch)[Param(i)]);
			}
			return;
		}
		// Native APR from the host: take its values and tell the editor.
		if (const auto native = sysex::parse(_sysex))
		{
			if (const auto* apr = std::get_if<sysex::Parameters>(&native->data))
			{
				for (const auto param : m_patch.fromApr(*apr))
					emit(remote::makeSetParam(param, m_patch[param]));
				m_aprDirty = true;
				m_recall = true;
			}
		}
	}

	void Device::setParam(const Param _param, const int _value)
	{
		if (!m_patch.set(_param, _value))
			return;
		if (_param >= Param::InputLevel)
			m_analogDirty = true;
		else
			m_aprDirty = true;
		if (_param == Param::Algorithm)
			m_recall = true; // a new program for the DSP, uploaded muted
	}

	void Device::emit(const sysex::Bytes& _sysex)
	{
		synthLib::SMidiEvent ev(synthLib::MidiEventSource::Internal);
		ev.sysex.assign(_sysex.begin(), _sysex.end());
		m_midiOut.push_back(std::move(ev));
	}

	void Device::applyAnalog()
	{
		const auto scale = [](const uint16_t _percent) { return uint16_t((_percent * 1023 + 50) / 100); };
		for (auto& board : m_boards)
		{
			board->setInputAttenuator(scale(m_patch[Param::InputLevel]));
			board->setBalance(scale(m_patch[Param::Balance]));
			board->setLowLevel(true);
		}
		m_analogDirty = false;
	}

	// One APR at a time, at 31.25 kbaud. Edits that arrive meanwhile only change m_patch, so the next APR
	// carries all of them: automating several knobs never builds a queue.
	void Device::deliver()
	{
		if (!m_aprDirty || m_fadeLength)
			return; // during the crossover the patch waits: it goes to the unit that plays alone after it
		// A recall goes to the standby unit once audio runs (before that nothing is heard, and it is made in place);
		// so does any edit while a recall is under way, since that unit plays from the crossover on.
		const bool toStandby = m_takingOver || (m_recall && m_heard);
		auto& board = toStandby ? standby() : active();
		if (board.pendingMidiBytes())
			return;
		m_aprDirty = false;
		const auto apr = m_patch.toApr();
		if (!toStandby && m_delivered && *m_delivered == apr)
		{
			m_recall = false;
			return;
		}
		if (toStandby && !m_takingOver)
		{
			if (m_delivered ? *m_delivered == apr : false)
			{
				m_recall = false;
				return; // the patch the playing unit has: nothing to recall
			}
			board.clearDram(); // the echo and reverb memory it held when it last played
			m_takingOver = true;
			m_fadeWet = std::clamp(double(m_patch[Param::Balance]) / 100.0, 0.0, 1.0);
		}
		m_recall = false;
		board.receiveMidi(sysex::makeApr(apr, m_firmwares[m_active ^ (toStandby ? 1 : 0)]->channel()));
		m_delivered = apr;
		m_settleFrames = 0;
		m_unmuted = m_quiet = 0;
		m_wetEnvelope = 0;
		m_sawLoad = false;
	}

	// The meter approximates the six input LED thresholds from the panel spacing, with the top LED 3 dB below ADC clipping.
	void Device::updateMeter(const uint32_t _frames)
	{
		m_meterFrames += _frames;
		if (m_meterFrames < Board::SampleRate / 30)
			return;
		m_meterFrames = 0;
		static constexpr double topLed = 6, topLedDbfs = -3;
		static constexpr std::array<double, 6> thresholdsDb{-20, -10, -6, 0, 3, 6};
		const auto peak = active().inputPeak();
		const double db = peak ? 20.0 * std::log10(peak / 32768.0) : -200.0;
		uint8_t leds = 0;
		while (leds < thresholdsDb.size() && db >= topLedDbfs + thresholdsDb[leds] - topLed)
			++leds;
		if (leds == m_meterLeds)
			return;
		m_meterLeds = leds;
		emit(remote::makeInputMeter(leds));
	}

	// The firmware clamps some values (reverb time per type, Q, level): once it has settled, take what it holds
	// into the patch so the editor shows what is playing.
	void Device::checkSettled()
	{
		if (m_aprDirty || m_settleFrames < SettleFrames)
			return;
		const auto edit = m_firmwares[m_active]->edit();
		if (edit != *m_delivered)
		{
			for (const auto param : m_patch.fromApr(edit))
				emit(remote::makeSetParam(param, m_patch[param]));
		}
		m_delivered.reset();
	}
} // namespace candyVerbLib
