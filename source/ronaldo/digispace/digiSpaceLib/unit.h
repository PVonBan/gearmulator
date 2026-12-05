#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "patch.h"

#include "candyVerbLib/analogIo.h"

namespace digiSpaceLib
{
	class Board;
	class Firmware;
	class Rom;

	// One RE-3 and what the plugin has given its firmware: the board, the firmware's state, and the control logic
	// that steers them to a patch through the inputs the firmware reads (a program change recalls the mode, each
	// knob is set by moving its pot and pre-arming the pickup). The device runs two: one plays, and on a mode
	// change the other recalls the new mode while the first keeps playing (see Device).
	class Unit
	{
	public:
		Unit(const Rom& _rom, const candyVerbLib::AnalogIo::Calibration& _calibration, uint32_t _hostRate);
		~Unit();
		Unit(const Unit&) = delete;
		Unit& operator=(const Unit&) = delete;

		Board& board() { return *m_board; }
		Firmware& firmware() { return *m_firmware; }

		// One control step towards _patch; _frames are the DSP frames run since the last one (elapsedFrames).
		void update(const Patch& _patch, uint32_t _frames);
		uint32_t elapsedFrames();
		void applyAnalog(const Patch& _patch);

		unsigned mode() const { return m_mode; } // Param::Mode value the firmware was last sent
		int knob(size_t _knob) const { return m_knobs[_knob]; } // ADC reading, -1 = unknown
		// The unit plays the patch's mode from a recall of its own, nothing is on the way to it.
		bool inMode() const { return m_modeRecalled && !m_recalling; }
		// The mode is recalled, every knob is at the patch's reading and the firmware has taken it: what the unit
		// plays now is the patch.
		bool settled(const Patch& _patch) const;
		// Before a unit takes over from the other: the next update recalls the mode afresh, whatever this unit last
		// played, so the mode starts from where a mode change always starts (no tail of its own, the path to it
		// leaves nothing).
		void prepareTakeOver();

	private:
		bool recallMode(unsigned _mode);
		void clearMidiRing();
		void positionKnob(size_t _knob, uint16_t _adc);
		void setKnob(size_t _knob, uint16_t _adc);

		std::unique_ptr<Board> m_board;
		std::unique_ptr<Firmware> m_firmware; // what is read from and written into the firmware's state
		uint64_t m_boardFrames = 0; // Board::audioFrames at the last elapsedFrames

		unsigned m_mode = 0;
		std::array<int, KnobCount> m_knobs{}; // ADC readings, -1 = unknown
		std::array<uint32_t, KnobCount> m_knobFrames{}; // since the knob was last armed
		size_t m_nextKnob = 0; // the knobs take turns
		size_t m_armedKnob = KnobCount; // armed and not yet handled to the end; KnobCount = none
		bool m_knobTaken = false; // the scan took the armed knob
		uint32_t m_takenFrames = 0;
		bool m_modeRecalled = false; // the boot's panel settings are not a recall
		bool m_secho3Prepared = false; // SECHO-1 recalled on the way to SECHO-3
		bool m_recalling = false;
		uint32_t m_recallFrames = 0, m_recallSettleFrames = 0; // since the program change, since it landed
		bool m_midiRingDirty = false; // a program change is still in the firmware's MIDI ring
	};
} // namespace digiSpaceLib
