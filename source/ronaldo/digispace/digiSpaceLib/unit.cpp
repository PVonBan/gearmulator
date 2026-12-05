#include "unit.h"

#include <algorithm>

#include "board.h"
#include "firmware.h"
#include "rom.h"

#include "synthLib/deviceException.h"

namespace digiSpaceLib
{
	namespace
	{
		constexpr unsigned Secho1 = 0, Secho3 = 2, RechoFirst = 3; // Param::Mode values
		// A knob moves like a quick turn of the real one: at most this many counts per firmware scan (~24 ms),
		// a full sweep in about half a second. The firmware has no ramps of its own: each scan it takes uploads
		// its coefficients (or, for REPEAT RATE, the echo taps) in one step, so a jump the hardware cannot make
		// would be one large step.
		constexpr int KnobStep = 51;
		constexpr size_t ReverbKnob = size_t(Param::Reverb) - size_t(Param::Warmth);
		// A recall uploads the mode's DSP image and clears the knob values; set the knobs after that.
		constexpr uint32_t RecallSettleFrames = Board::SampleRate / 10;
		constexpr uint32_t RecallTimeoutFrames = Board::SampleRate * 2;
		constexpr uint32_t KnobRetryFrames = Board::SampleRate / 10;
		// A main loop pass (scan, MIDI, display) is a few ms; by then a taken knob's handler has started.
		constexpr uint32_t HandlerStartFrames = Board::SampleRate / 100;
		constexpr uint16_t BatteryChannel = 3, BatteryOk = 1000; // below 200 at boot initialises the RAM
	} // namespace

	Unit::Unit(const Rom& _rom, const candyVerbLib::AnalogIo::Calibration& _calibration, const uint32_t _hostRate)
	{
		m_board = std::make_unique<Board>(_rom);
		m_firmware = std::make_unique<Firmware>(*m_board);
		m_board->configureAnalog(_calibration);
		m_board->setHostRate(_hostRate);
		m_board->setAnalog(BatteryChannel, BatteryOk);
		// A blank battery RAM is taken as valid and holds no program map: run the firmware's own factory reset.
		m_board->factoryReset();
		if (m_firmware->memory() != 0 || m_firmware->mode() != 1)
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, "RE-3 factory reset failed");
		// The boot banner scrolls for about 4.5 s before the unit plays.
		m_board->runStates(6 * Board::CpuStateRate);
		const auto mode = m_firmware->mode();
		m_mode = mode >= 1 && mode <= ModeCount ? mode - 1u : 0u;
		for (size_t k = 0; k < KnobCount; ++k)
		{
			// The reading is ffff until a scan takes the pot; the value is the firmware's own after the reset.
			const auto value = m_firmware->knobValue(k);
			m_knobs[k] = value <= 99 ? knobAdc(value) : -1; // otherwise set at the first update
			if (m_knobs[k] >= 0)
				positionKnob(k, uint16_t(m_knobs[k]));
		}
	}

	Unit::~Unit() = default;

	// DSP frames run since the last call: the firmware's timing is board time, whatever the host rate.
	uint32_t Unit::elapsedFrames()
	{
		const auto frames = m_board->audioFrames();
		const auto elapsed = frames >= m_boardFrames ? frames - m_boardFrames : frames;
		m_boardFrames = frames;
		return uint32_t(elapsed);
	}

	void Unit::applyAnalog(const Patch& _patch)
	{
		const auto scale = [](const uint16_t _percent) { return uint16_t((_percent * 1023 + 50) / 100); };
		m_board->setInputAttenuator(scale(_patch[Param::InputLevel]));
		m_board->setBalance(scale(_patch[Param::Balance]));
	}

	bool Unit::settled(const Patch& _patch) const
	{
		if (!inMode() || m_mode != unsigned(_patch[Param::Mode]) || m_armedKnob < KnobCount)
			return false;
		for (size_t k = 0; k < KnobCount; ++k)
		{
			if (m_knobs[k] != _patch[Param(size_t(Param::Warmth) + k)])
				return false;
			if (knobActive(k, m_mode) && m_firmware->knobValue(k) != knobDisplay(unsigned(m_knobs[k])))
				return false;
		}
		return true;
	}

	void Unit::prepareTakeOver()
	{
		m_modeRecalled = false;
		m_secho3Prepared = false;
		m_recalling = false;
		m_armedKnob = KnobCount;
		m_board->clearDram(); // the echo and reverb memory this unit held when it last played
		elapsedFrames(); // the frames it ran before it rested are not the recall's
	}

	void Unit::update(const Patch& _patch, const uint32_t _frames)
	{
		if (m_recalling)
		{
			// Wait for the recall to land, then for its DSP upload, before the knobs go on top.
			const bool landed = m_firmware->mode() == m_mode + 1 && m_firmware->memory() == 1;
			m_recallFrames += _frames;
			if (landed)
				m_recallSettleFrames += _frames; // from the landing: the recall itself takes ~0.4 s
			if (landed ? m_recallSettleFrames < RecallSettleFrames : m_recallFrames < RecallTimeoutFrames)
				return;
			m_recalling = false;
			if (!landed)
				m_modeRecalled = false; // never arrived: send it again
			m_knobs.fill(-1); // the recall cleared them: set all five again
		}
		if (m_midiRingDirty)
			clearMidiRing();
		for (auto& frames : m_knobFrames)
			frames += _frames;
		// One knob at a time, each handled to the end. The scan notes only the last knob it took, and while a
		// knob's handler runs the timer interrupt scans too: a knob it takes there abandons the running handler
		// by unwinding the stack to the main loop. REVERB computes for ~150 ms before it writes the reverb
		// section, so another knob moved meanwhile left the section as it was, its 0..99 value already shown.
		if (m_armedKnob < KnobCount)
		{
			const auto k = m_armedKnob;
			if (m_firmware->knobBaseline(k) != m_knobs[k]) // the scan copies the reading it takes into the baseline
			{
				if (m_knobFrames[k] > KnobRetryFrames)
					setKnob(k, uint16_t(m_knobs[k])); // a scan landing while the firmware is busy can be lost
				return;
			}
			if (!m_knobTaken)
			{
				m_knobTaken = true; // from here, give the main loop time to start the handler
				m_takenFrames = 0;
				return;
			}
			m_takenFrames += _frames;
			if (m_takenFrames < HandlerStartFrames || m_firmware->handlerRunning())
				return;
			m_armedKnob = KnobCount;
		}
		// The boot left the panel settings of a mode, not one of its memories: recall even that mode once, so a
		// state ends where a mode change does, whatever mode the device booted into.
		const auto mode = unsigned(_patch[Param::Mode]);
		if (mode != m_mode || !m_modeRecalled)
		{
			// SECHO-3 ignores REVERB, yet runs the reverb section with the words the mode before it left: REVERB at 0
			// there (off) left SECHO-3 7.8 dB from REVERB at 1000. It is entered from a fresh SECHO-1 memory 1, so
			// the section is that memory's, whatever came before.
			if (mode == Secho3 && !m_secho3Prepared)
			{
				if (recallMode(Secho1))
				{
					m_secho3Prepared = true;
					m_modeRecalled = false; // SECHO-1 is a step on the way, not the mode
					return;
				}
			}
			else if (recallMode(mode))
			{
				m_secho3Prepared = false;
				return;
			}
		}
		// The knobs take turns, so a turn of one does not hold the others back.
		for (size_t i = 0; i < KnobCount; ++i)
		{
			const auto k = (m_nextKnob + i) % KnobCount;
			const int value = _patch[Param(size_t(Param::Warmth) + k)];
			const bool active = knobActive(k, m_mode);
			// For an active knob, the handler shows its value: one that does not after a while is armed again.
			const bool landed = m_knobs[k] >= 0 &&
								(!active || m_firmware->knobValue(k) == knobDisplay(unsigned(m_knobs[k])));
			if (m_knobs[k] == value)
			{
				if (landed || m_knobFrames[k] <= KnobRetryFrames)
					continue;
				setKnob(k, uint16_t(value));
			}
			// Unknown (after a recall) or ignored in this mode: no DSP step to soften, set it at once. REVERB too: its
			// handler computes for ~150 ms before it rewrites the whole section, and a quick turn of the real knob
			// abandons every computation but the last one, so its steps would only slow it down (1.8 s for a sweep).
			else if (m_knobs[k] < 0 || !active || k == ReverbKnob)
				setKnob(k, uint16_t(value));
			// Turning: the next step once the firmware has taken the previous one.
			else if (landed || m_knobFrames[k] > KnobRetryFrames)
				setKnob(k, uint16_t(m_knobs[k] + std::clamp(value - m_knobs[k], -KnobStep, KnobStep)));
			else
				continue;
			m_nextKnob = (k + 1) % KnobCount;
			return;
		}
	}

	// Program change on the basic channel, to the first program the map sends to memory 1 of the mode.
	bool Unit::recallMode(const unsigned _mode)
	{
		if (m_board->pendingMidiBytes())
			return true;
		const auto program = m_firmware->programFor(uint8_t(_mode * 5 + 1));
		if (program < 0)
			return false; // no program reaches the mode; keep the current one
		// A SECHO recall gets the RECHO shadows as the boot leaves them, whatever ran before: after RECHO, SECHO-3
		// was 27.7 dB from a unit that never was in RECHO.
		if (_mode < RechoFirst)
			m_firmware->clearRechoShadows();
		const uint8_t message[] = {uint8_t(0xc0 | m_firmware->channel()), uint8_t(program)};
		m_board->receiveMidi(message);
		m_mode = _mode;
		m_modeRecalled = true;
		m_armedKnob = KnobCount; // the recall clears the knobs; all are set again after it
		m_recalling = true;
		m_recallFrames = m_recallSettleFrames = 0;
		m_midiRingDirty = true;
		return true;
	}

	// A unit that only sees its panel has nothing in the MIDI ring; once the parser has taken a program change, the
	// ring goes back to that, so no interrupt can make the firmware read it again (Firmware::clearMidiRing).
	void Unit::clearMidiRing()
	{
		if (m_board->pendingMidiBytes() || !m_firmware->midiRingEmpty())
			return; // the parser has not taken it all yet
		m_firmware->clearMidiRing();
		m_midiRingDirty = false;
	}

	// The pot and what the scan holds of it, all at the reading the firmware already has: the knob is where the unit
	// thinks it is, and no scan takes it. A pot left elsewhere is taken by the next scan that notices it.
	void Unit::positionKnob(const size_t _knob, const uint16_t _adc)
	{
		const auto adc = std::min<uint16_t>(_adc, KnobMax);
		m_board->setAnalog(knobChannel(_knob), adc);
		m_firmware->settleKnob(_knob, adc);
	}

	void Unit::setKnob(const size_t _knob, const uint16_t _adc)
	{
		const auto adc = std::min<uint16_t>(_adc, KnobMax);
		m_board->setAnalog(knobChannel(_knob), adc);
		m_firmware->armKnob(_knob, adc);
		m_knobs[_knob] = adc;
		m_knobFrames[_knob] = 0;
		m_armedKnob = _knob;
		m_knobTaken = false;
	}
} // namespace digiSpaceLib
