#include "sxxMeterLeds.h"

#include <cmath>

#include "sxxController.h"
#include "sxxEditor.h"

#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlInterfaces.h"
#include "juceRmlUi/rmlEventListener.h"

#include "jucePluginEditorLib/pluginProcessor.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ID.h"
#include "RmlUi/Core/Property.h"
#include "RmlUi/Core/StyleTypes.h"

namespace sxxJucePlugin
{
	namespace
	{
		// 24 segments on the approved scale (boards T12 / T14): the labels −36, −24, −12, −6 and 0 dB sit evenly over the
		// first 23 segments, so a segment's level comes from its place between them; the last segment is CLIP and lights at
		// full scale (0 dBFS). A segment lights when the peak reaches its level.
		float segmentDb(const size_t _i)
		{
			constexpr float pos[] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
			constexpr float db[] = {-36.0f, -24.0f, -12.0f, -6.0f, 0.0f};
			const float x = static_cast<float>(_i) / static_cast<float>(MeterLeds::kLedCount - 2);
			for (size_t k = 1; k < 5; ++k)
			{
				if (x <= pos[k])
				{
					const float t = (x - pos[k - 1]) / (pos[k] - pos[k - 1]);
					return db[k - 1] + t * (db[k] - db[k - 1]);
				}
			}
			return 0.0f;
		}

		const std::array<float, MeterLeds::kLedCount>& thresholds()
		{
			static const auto table = []
			{
				std::array<float, MeterLeds::kLedCount> t{};
				for (size_t i = 0; i + 1 < MeterLeds::kLedCount; ++i)
					t[i] = std::pow(10.0f, segmentDb(i) / 20.0f) * 0.999f;	// -0 dB lights at the 0 label, not only above it
				t[MeterLeds::kLedCount - 1] = 1.0f;
				return t;
			}();
			return table;
		}

		uint32_t computeMask(const float _gain)
		{
			uint32_t mask = 0;
			const auto& t = thresholds();
			for (size_t i = 0; i < MeterLeds::kLedCount; ++i)
			{
				if (_gain >= t[i])
					mask |= 1u << i;
			}
			return mask;
		}
	}

	MeterLeds::MeterLeds(Editor& _editor, Controller& _controller) : m_editor(_editor)
	{
		// LED IDs follow the ledMeter_<L|R>_<index> convention from srvTrancy.rml.
		// Index 0 is the lowest segment (-36 dB), index 23 CLIP.
		for (size_t i = 0; i < kLedCount; ++i)
		{
			m_ledsLeft[i]  = _editor.findChild<Rml::Element>("ledMeter_L_" + std::to_string(i), false);
			m_ledsRight[i] = _editor.findChild<Rml::Element>("ledMeter_R_" + std::to_string(i), false);
		}

		// Cache the RmlComponent off whichever LED resolved first — repainting
		// happens once per gain update rather than per LED toggled.
		for (auto* e : m_ledsLeft)
		{
			if (e)
			{
				m_rmlComponent = juceRmlUi::RmlComponent::fromElement(e);
				break;
			}
		}

		// Force the LEDs to the hidden baseline. The CSS default is visible, so
		// the very first apply() must run a real diff against m_litMask = 0xFF.
		const auto changedL = apply(m_ledsLeft,  0, m_litMaskLeft);
		const auto changedR = apply(m_ledsRight, 0, m_litMaskRight);
		if ((changedL || changedR) && m_rmlComponent)
			m_rmlComponent->enqueueUpdate();

		// Match the existing LED-sysex listener pattern in sxxEditor.cpp — no
		// thread marshalling. parseMidiMessage runs on the JUCE message thread
		// when readMidiOut delivers events back to the host.
		m_btIn = _editor.findChild<Rml::Element>("btMeterIn", false);
		m_btOut = _editor.findChild<Rml::Element>("btMeterOut", false);
		if (m_btIn)
			juceRmlUi::EventListener::AddClick(m_btIn, [this] { setShowOutput(false); });
		if (m_btOut)
			juceRmlUi::EventListener::AddClick(m_btOut, [this] { setShowOutput(true); });

		m_listener.set(_controller.onMeterGainChanged,
			[this](const float _l, const float _r)
		{
			// No component, no LEDs. The render thread reads their properties, so they change under its lock.
			if (!m_rmlComponent)
				return;
			juceRmlUi::RmlInterfaces::ScopedAccess access(*m_rmlComponent);
			float l = _l, r = _r;
			if (m_showOutput)
			{
				// the plug-in's own output levels, measured while someone reads them
				auto& levels = m_editor.getProcessor().getOutputLevels();
				float rms = 0.0f;
				if (!levels.getLevel(0, l, rms))
					l = 0.0f;
				if (!levels.getLevel(levels.getChannelCount() > 1 ? 1 : 0, r, rms))
					r = l;
			}
			const auto cL = apply(m_ledsLeft,  computeMask(l), m_litMaskLeft);
			const auto cR = apply(m_ledsRight, computeMask(r), m_litMaskRight);
			if (cL || cR)
				m_rmlComponent->enqueueUpdate();
		});
	}

	MeterLeds::~MeterLeds() = default;

	void MeterLeds::setShowOutput(const bool _output)
	{
		m_showOutput = _output;
		if (m_btIn)
			m_btIn->SetClass("on", !_output);
		if (m_btOut)
			m_btOut->SetClass("on", _output);
		if (!_output)
			m_editor.getProcessor().getOutputLevels().stop();
		if (m_rmlComponent)
			m_rmlComponent->enqueueUpdate();
	}

	bool MeterLeds::apply(const std::array<Rml::Element*, kLedCount>& _leds, const uint32_t _newMask, uint32_t& _oldMask) const
	{
		if (_newMask == _oldMask)
			return false;

		const auto diff = _newMask ^ _oldMask;
		for (size_t i = 0; i < kLedCount; ++i)
		{
			if (!(diff & (1u << i)))
				continue;
			auto* led = _leds[i];
			if (!led)
				continue;
			const bool lit = (_newMask & (1u << i)) != 0;
			led->SetProperty(Rml::PropertyId::Visibility,
				Rml::Property(static_cast<int>(lit ? Rml::Style::Visibility::Visible
				                                   : Rml::Style::Visibility::Hidden),
				              Rml::Unit::KEYWORD));
		}
		_oldMask = _newMask;
		return true;
	}
}
