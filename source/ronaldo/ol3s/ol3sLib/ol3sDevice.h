#pragma once

#include "ol3s.h"

#include <array>
#include <memory>
#include <vector>

namespace boss
{
	// The OL-3S as the plugin and the DSPBridge server create it.
	//
	// Two SE-70s. One plays; a patch change (a program change, or a whole patch written to the temporary buffer, which
	// is how the patch manager loads one) is recalled on the other while the first keeps playing, and the output
	// crosses over to it once it plays the new patch. The real unit mutes its whole output, the direct signal too, for
	// 20 to 100 ms on a patch change (the CSP program upload) and fades back in over 10 ms: a gap in the music the
	// plugin does not repeat. The resting unit is not run, so a steady patch costs what one unit costs; a change costs
	// a second unit for about 0.6 s.
	//
	// Before the resting unit takes the change it gets what the playing one holds that a recall reads: the 100 patch
	// memories (copied from its battery SRAM), the System Function block and the INPUT level. From the change on it is
	// the unit the host talks to (MIDI, the editor, the state); the other only plays until the crossover.
	//
	// The first patch change after the boot, and any change while no audio has run yet, is recalled in place, so a
	// session or a render that sets its patch first starts exactly as before.
	//
	// Each unit runs the firmware factory-reset key sequence once it is constructed, so SRAM boots populated with the
	// factory defaults instead of an uninitialized (zero) image, and starts offline, on its play screen instead of its
	// splash screens. Any DAW-saved state restored via setState() afterwards still wins over this baseline.
	class Ol3sDevice final : public synthLib::Device
	{
	public:
		explicit Ol3sDevice(const synthLib::DeviceCreateParams& _params);
		~Ol3sDevice() override;

		float getSamplerate() const override { return active().getSamplerate(); }
		bool followsHostSamplerate() const override { return true; }
		bool canResetOnTransport() const override { return true; }
		bool setSamplerate(float _rate) override;
		uint32_t getInternalLatencyInputToOutput() const override { return active().getInternalLatencyInputToOutput(); }
		void getDynamicSamplerates(std::vector<float>& _dst) const override { active().getDynamicSamplerates(_dst); }
		bool isValid() const override { return active().isValid(); }
		bool getState(std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool setState(const std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool getStateWithPendingMidi(std::vector<uint8_t>& _state, synthLib::StateType _type,
			const std::vector<synthLib::SMidiEvent>& _pendingMidi) override;
		uint32_t getChannelCountIn() override { return 2; }
		uint32_t getChannelCountOut() override { return 2; }
		bool setDspClockPercent(uint32_t) override { return false; }
		uint32_t getDspClockPercent() const override { return 100; }
		uint64_t getDspClockHz() const override { return active().getDspClockHz(); }

		// Tests and consoles: the unit the host talks to, and whether a patch change is being taken over
		Ol3s& unit() { return control(); }
		bool crossingOver() const { return m_phase != Phase::Idle; }

		// Bytes of battery SRAM that hold the 100 patch memories: 100 records of 142 bytes from address 0, found by
		// comparing the Standard and Guitar factory resets. A recall, the firmware's own scratch and a menu never write
		// there; WRITE on the panel and a patch-memory DT1 do.
		static constexpr size_t kPatchMemoryBytes = 100 * 142;

	protected:
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut) override;
		void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, size_t _samples) override;
		bool sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response) override;
		void resetOnTransport() override;
		uint32_t getResetOnTransportSettleMs() const override { return active().getResetOnTransportSettleMs(); }
		void resetOnTransportSettled() override;

	private:
		enum class Phase
		{
			Idle,		// one unit plays and takes the host's MIDI
			Loading,	// the other unit recalls the new patch, fed the input; the first still plays the old one
			WarmUp,		// the new patch plays (unheard), its delays and reverb build up from the input
			Crossing,	// the output moves from the old unit to the new one
		};

		Ol3s& active() { return *m_units[m_active]; }
		const Ol3s& active() const { return *m_units[m_active]; }
		Ol3s& incoming() { return *m_units[m_active ^ 1]; }
		// the unit that gets the host's MIDI and answers it: the one that will play
		Ol3s& control() { return m_phase == Phase::Idle ? active() : incoming(); }
		const Ol3s& control() const { return m_phase == Phase::Idle ? active() : *m_units[m_active ^ 1]; }

		static bool isPatchChange(const synthLib::SMidiEvent& _ev);
		void beginTakeOver();
		void finishTakeOver();
		void step(uint32_t _samples);
		void forwardHostSettings();

		std::array<std::unique_ptr<Ol3s>, 2> m_units;
		size_t m_active = 0;

		Phase m_phase = Phase::Idle;
		uint32_t m_phaseSamples = 0;	// host samples since the phase began
		bool m_seenMute = false;		// the incoming unit muted for the recall
		uint32_t m_fade = 0, m_fadeLength = 0;
		uint64_t m_played = 0;			// host samples the device has played, see isPatchChange's use in sendMidi

		// Takeover decisions are taken every kStep host samples, counted from the first sample, never per host block:
		// the crossover lands on the same sample whatever the host's block size.
		static constexpr uint32_t kStep = 32;
		uint32_t m_stepPhase = 0;

		std::vector<float> m_bufL, m_bufR;	// the incoming unit's output
		std::vector<synthLib::SMidiEvent> m_discard;
	};
}
