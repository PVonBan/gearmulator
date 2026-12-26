#pragma once

#include <array>
#include <memory>
#include "jucePluginEditorLib/tempoSyncUi.h"

#include "baseLib/event.h"

#include "jucePluginEditorLib/presetBar.h"

#include "jucePluginEditorLib/led.h"
#include "jucePluginEditorLib/pluginEditor.h"

#include "RmlUi/Core/Types.h"

namespace candyVerbJucePlugin
{
	class CandyVerbProcessor;

	// Knobs and combos bind to the parameters, and the sections that depend on the algorithm switch with
	// data-if on Algorithm_value in the skin. The editor drives the input meter LEDs and the shared preset bar at the top
	// (jucePluginEditorLib/presetBar.h); the value readout in the bar is the framework's FocusedParameterName /
	// FocusedParameterValue.
	class CandyVerbEditor final : public jucePluginEditorLib::Editor
	{
	public:
		CandyVerbEditor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin);
		~CandyVerbEditor() override;
		void create() override;
		bool supportsParameterTooltips() const override { return false; }
		bool useCompactSettings() const override { return true; }
		bool usePresetBar() const override { return true; }

	private:
		std::unique_ptr<jucePluginEditorLib::TempoSyncUi> m_tempoUi;
		std::array<std::unique_ptr<jucePluginEditorLib::Led>, 6> m_meterLeds;
		baseLib::EventListener<> m_onInputMeterChanged;
		std::unique_ptr<jucePluginEditorLib::PresetSource> m_presets;
		std::unique_ptr<jucePluginEditorLib::PresetBar> m_presetBar;
	};
}
