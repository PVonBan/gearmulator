#pragma once

#include <array>
#include <cstdint>

#include "baseLib/event.h"

namespace juceRmlUi { class RmlComponent; }
namespace Rml { class Element; }

namespace sxxJucePlugin
{
	class Controller;
	class Editor;

	// Drives the stereo VU LED stripes in the editor from the device-side per-block
	// peak amplitudes. Listens to Controller::onMeterGainChanged and toggles each
	// LED's visibility based on a fixed dB threshold table — LEDs at or below the
	// current gain are visible, the rest are hidden. Internal lit-state is tracked
	// per stripe so we only touch the DOM (and request a repaint) when something
	// actually changed.
	class MeterLeds
	{
	public:
		// Number of LEDs per stripe. Must match the count of ledMeter_L_<i> /
		// ledMeter_R_<i> elements in the skin.
		static constexpr size_t kLedCount = 24;	// board T12 / T14: 24 segments, −36 … 0 dB and CLIP

		MeterLeds(Editor& _editor, Controller& _controller);
		~MeterLeds();

	private:
		// Returns true when at least one LED on the stripe toggled — caller uses
		// the OR of left/right results to decide whether to enqueue a repaint.
		bool apply(const std::array<Rml::Element*, kLedCount>& _leds, uint32_t _newMask, uint32_t& _oldMask) const;

		juceRmlUi::RmlComponent* m_rmlComponent = nullptr;
		std::array<Rml::Element*, kLedCount> m_ledsLeft{};
		std::array<Rml::Element*, kLedCount> m_ledsRight{};
		// Per-stripe lit bitmask (bit i = LED i visible). Initialised to "all
		// visible" so the first apply() forces the DOM into the hidden baseline.
		uint32_t m_litMaskLeft  = 0xFFFFFFFF;
		uint32_t m_litMaskRight = 0xFFFFFFFF;
		baseLib::EventListener<float, float> m_listener;

		// IN | OUT under the meter (board T12): the input as the unit meters it, or the plug-in's output
		void setShowOutput(bool _output);
		Editor& m_editor;
		Rml::Element* m_btIn = nullptr;
		Rml::Element* m_btOut = nullptr;
		bool m_showOutput = false;
	};
}
