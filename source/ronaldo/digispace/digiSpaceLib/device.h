#pragma once

#include <array>
#include <memory>
#include <mutex>
#include <vector>

#include "patch.h"
#include "unit.h"

#include "synthLib/delayLine.h"
#include "synthLib/device.h"

namespace digiSpaceLib
{
	class Board;
	class Firmware;
	class Rom;

	// The RE-3 as a plugin device. The firmware has no SysEx, so the editor's virtual patch (patch.h) is turned
	// into the inputs it does read: a program change recalls the mode (through the factory program map), and
	// each knob is set by moving its pot and pre-arming the firmware's pickup so the next ADC scan takes the
	// exact value. No button is pressed and nothing from the host reaches the firmware. A state is the patch alone:
	// the path to it (recalls, knob order, the mode before) leaves no DSP word of its own.
	class Device final : public synthLib::Device
	{
	public:
		explicit Device(const synthLib::DeviceCreateParams& _params);
		~Device() override;

		// The host's rate: the direct signal is never resampled (Board::processHostFrame).
		float getSamplerate() const override { return m_samplerate; }
		bool followsHostSamplerate() const override { return true; }
		bool setSamplerate(float _samplerate) override;
		bool isValid() const override { return m_units[0] != nullptr; }
		bool getState(std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool setState(const std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		uint32_t getChannelCountIn() override { return 2; }
		uint32_t getChannelCountOut() override { return 2; }
		bool setDspClockPercent(uint32_t _percent) override { return _percent == 100; }
		uint32_t getDspClockPercent() const override { return 100; }
		uint64_t getDspClockHz() const override { return 12000000; }
		uint32_t getInternalLatencyInputToOutput() const override;
		bool canResetOnTransport() const override { return true; }

		// Tests and consoles only; the plugin talks MIDI.
		Board& board() { return active().board(); }
		bool crossingOver() const { return m_takingOver; }

	protected:
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut) override;
		void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs,
						  size_t _samples) override;
		bool sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response) override;
		void resetOnTransport() override;
		// the reverb and the output stage, which drains the cut tail through its coupling capacitors
		uint32_t getResetOnTransportSettleMs() const override { return 2000; }

	private:
		void receive(const synthLib::SysexBuffer& _sysex); // under m_mutex
		void emit(const remote::Bytes& _sysex); // under m_mutex
		void control(); // under m_mutex
		void updateMeter(uint32_t _frames);
		Unit& active() { return *m_units[m_active]; }
		Unit& standby() { return *m_units[m_active ^ 1]; }

		std::unique_ptr<Rom> m_rom;
		// Two RE-3s. One plays; a mode change is recalled on the other while the first keeps playing, and the output
		// crosses over to it once it plays the new mode with every knob set. The real unit is silent for the 0.7 to
		// 1.4 s of a recall (the DSP image upload, then the knobs), a gap in the music the plugin does not repeat.
		// The resting unit is not run, so it costs nothing until a mode changes.
		std::array<std::unique_ptr<Unit>, 2> m_units;
		size_t m_active = 0;
		bool m_takingOver = false; // the standby is recalling the patch's mode
		uint32_t m_fade = 0, m_fadeLength = 0; // host samples into the crossover, its length; 0 = none running
		uint32_t m_fadeDelay = 0; // host samples before the crossover starts (the new unit warming up)
		double m_fadeWet = 1.0; // BALANCE at the crossover's start, 0..1: how its gains are shaped
		float m_samplerate = 0;

		std::mutex m_mutex;
		Patch m_patch;
		bool m_analogDirty = true;
		std::vector<synthLib::SMidiEvent> m_midiOut;

		// Input level LEDs, sent to the editor when they change.
		uint32_t m_meterFrames = 0;
		uint8_t m_meterLeds = 0xff;

		// The control logic (update, the meter, the analog path) runs at a fixed interval of host samples, counted
		// from the first sample, not once per host block: the knob steps, the recalls and the settle times then land
		// at the same sample whatever the host's block size, so an offline bounce, a 32-sample and a 4096-sample
		// buffer all play the same (see processAudio).
		uint32_t m_controlInterval = 48; // host samples, about 1 ms
		uint32_t m_controlPhase = 0; // host samples since the last control step

		// Holds the output back by the extra latency the plugin reports to the host. See processAudio.
		synthLib::DelayLine<2> m_outputDelay;
	};
} // namespace digiSpaceLib
