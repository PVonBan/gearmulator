#include "DigiSpaceEditor.h"

#include "DigiSpaceController.h"
#include "DigiSpaceProcessor.h"

#include "jucePluginEditorLib/processorPresetSource.h"

#include "juceRmlUi/juceRmlComponent.h"

namespace digiSpaceJucePlugin
{
	DigiSpaceEditor::DigiSpaceEditor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin)
		: Editor(_processor, _skin)
	{
	}

	DigiSpaceEditor::~DigiSpaceEditor()
	{
		// the bar uses the presets
		m_presetBar.reset();
		m_presets.reset();
	}

	void DigiSpaceEditor::create()
	{
		Editor::create();
		auto& processor = static_cast<DigiSpaceProcessor&>(getProcessor());
		m_tempoUi = std::make_unique<jucePluginEditorLib::TempoSyncUi>(*this, processor.tempoSync());

		// meterLed0 is -6, meterLed5 is +12; each is the lit overlay of its LED.
		auto& controller = static_cast<DigiSpaceController&>(getProcessor().getController());
		for (size_t i = 0; i < m_meterLeds.size(); ++i)
		{
			auto* lit = findChild("meterLed" + std::to_string(i), false);
			if (!lit)
				continue;
			m_meterLeds[i] = std::make_unique<jucePluginEditorLib::Led>(*this, lit);
			m_meterLeds[i]->setSourceCallback([&controller, i]
			{
				return controller.getInputMeterLeds() > i ? 1.0f : 0.0f;
			});
		}

		// The LEDs are read once per frame, and an idle editor makes one every 2 seconds
		m_onInputMeterChanged.set(controller.onInputMeterChanged, [this]
		{
			if (auto* comp = getRmlComponent())
				comp->enqueueUpdate();
		});

		// The 25 factory memories are five per mode, in the mode's order; a group is named after the mode of its
		// first memory ("SECHO 1" -> "SECHO")
		m_presets = std::make_unique<jucePluginEditorLib::ProcessorPresetSource<DigiSpaceProcessor>>(processor,
			[&processor](const int _index)
			{
				auto name = processor.getPresetName(_index / 5 * 5);
				const auto space = name.find(' ');
				return space == std::string::npos ? name : name.substr(0, space);
			});
		jucePluginEditorLib::PresetBar::Options options;
		options.defaultZoom = 100; // the skin's 100% is the new default size, 800 points wide
		m_presetBar = std::make_unique<jucePluginEditorLib::PresetBar>(*this, *m_presets, std::move(options));
	}
}
