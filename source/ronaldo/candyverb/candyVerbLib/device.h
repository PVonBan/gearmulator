#pragma once

#include <array>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "patch.h"

#include "synthLib/delayLine.h"
#include "synthLib/device.h"

namespace candyVerbLib
{
	class Board;
	class Firmware;
	class Rom;

	// The DEP-5 as a plugin device. Nothing of the front panel is exposed: the editor edits a virtual patch
	// (patch.h) through emulator-only SysEx, and the device turns it into the firmware's own APR message, sent
	// over the emulated MIDI input at wire speed. The pots stay put and no button is ever pressed, so the
	// firmware takes every value from APR. Native APR from the host is accepted too; program changes, memory
	// recalls and bulk dumps are not, since they would replace the patch with the unit's own memories. The plugin
	// recalls the factory memories itself (Rom::factoryMemory, Patch::recall) and sends the patch.
	class Device final : public synthLib::Device
	{
	public:
		explicit Device(const synthLib::DeviceCreateParams& _params);
		~Device() override;

		// The host's rate: the direct signal is never resampled (Board::processHostFrame).
		float getSamplerate() const override { return m_samplerate; }
		bool followsHostSamplerate() const override { return true; }
		bool setSamplerate(float _samplerate) override;
		bool isValid() const override { return m_boards[0] != nullptr; }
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
		Board& board() { return active(); }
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
		void setParam(Param _param, int _value); // under m_mutex
		void emit(const sysex::Bytes& _sysex); // under m_mutex
		void applyAnalog();
		void deliver();
		void checkSettled();
		void updateMeter(uint32_t _frames);
		uint32_t elapsedFrames();
		Board& active() { return *m_boards[m_active]; }
		Board& standby() { return *m_boards[m_active ^ 1]; }

		std::unique_ptr<Rom> m_rom;
		// Two DEP-5s. One plays; a recalled memory or a new algorithm, which the firmware uploads with the output
		// muted for 0.3 to 0.9 s, goes to the other while the first keeps playing, and the output crosses over once
		// the new one plays. Edits within an algorithm go to the playing unit as before. The resting unit is not run.
		std::array<std::unique_ptr<Board>, 2> m_boards;
		std::array<std::unique_ptr<Firmware>, 2> m_firmwares; // what is read from the firmware's state
		size_t m_active = 0;
		float m_samplerate = 0;
		uint64_t m_boardFrames = 0; // the playing Board::audioFrames at the last elapsedFrames
		bool m_heard = false; // audio has been processed: a recall before that is made in place
		bool m_recall = false; // the next APR is a recall: it goes to the standby unit
		bool m_takingOver = false; // the standby unit has the patch and is uploading it
		uint32_t m_unmuted = 0; // host samples the standby has played unmuted with nothing left to read
		uint32_t m_quiet = 0; // host samples its wet leg has been silent
		bool m_sawLoad = false; // its wet leg went silent: the firmware is loading the new program
		double m_wetEnvelope = 0, m_envelopeDecay = 0;
		uint32_t m_fade = 0, m_fadeLength = 0, m_fadeDelay = 0; // the crossover, as in digiSpaceLib::Device
		double m_fadeWet = 1.0;

		std::mutex m_mutex;
		Patch m_patch;
		bool m_aprDirty = false, m_analogDirty = true;
		std::vector<synthLib::SMidiEvent> m_midiOut;

		std::optional<sysex::Parameters> m_delivered;
		uint32_t m_settleFrames = 0;

		uint32_t m_meterFrames = 0;
		uint8_t m_meterLeds = 0xff;

		synthLib::DelayLine<2> m_outputDelay;
	};
} // namespace candyVerbLib
