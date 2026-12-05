#pragma once

#include <array>
#include <memory>
#include "jucePluginEditorLib/tempoSyncUi.h"

#include "juce_events/juce_events.h"

#include "jucePluginEditorLib/led.h"
#include "jucePluginEditorLib/pluginEditor.h"

#include "RmlUi/Core/Types.h"

namespace candyVerbJucePlugin
{
	class CandyVerbProcessor;

	// Knobs and combos bind to the parameters, and the sections that depend on the algorithm switch with
	// data-if on Algorithm_value in the skin. The editor drives the input meter LEDs and the preset bar: previous / next, the
	// list behind the name, Save and Delete for the user's own presets, an output trim (the framework's output gain, the
	// same value as the slider in the settings) and zoom buttons. The value readout is the skin's
	// FocusedParameterName / FocusedParameterValue, which the framework fills.
	class CandyVerbEditor final : public jucePluginEditorLib::Editor, private juce::Timer
	{
	public:
		CandyVerbEditor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin);
		~CandyVerbEditor() override;
		void create() override;
		bool supportsParameterTooltips() const override { return false; }
		bool useCompactSettings() const override { return true; }

	private:
		void createPresetBar();
		void timerCallback() override;
		void updatePresetBar();
		void stepPreset(int _direction);
		void openPresetList(Rml::Event& _event);
		void savePreset();
		void deletePreset();
		float outputTrimDb() const;
		void setOutputTrim(float _db);
		void stepZoom(int _direction);
		CandyVerbProcessor& candyVerbProcessor() const;

		Rml::Element* m_presetName = nullptr;
		Rml::Element* m_presetDelete = nullptr;
		Rml::Element* m_outValue = nullptr;
		Rml::Element* m_zoomValue = nullptr;
		Rml::Vector2f m_trimDragStart;
		float m_trimDragDb = 0.0f;
		std::string m_shownName, m_shownOut, m_shownZoom;
		bool m_shownDelete = false;
		bool m_shownArmed = false;
		int m_deleteArmedTicks = 0; // Delete asks twice: it counts down the seconds the second click is valid

		std::unique_ptr<jucePluginEditorLib::TempoSyncUi> m_tempoUi;
		std::array<std::unique_ptr<jucePluginEditorLib::Led>, 6> m_meterLeds;
	};
}
