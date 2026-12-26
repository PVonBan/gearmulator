#include "CandyVerbEditor.h"

#include "CandyVerbController.h"
#include "CandyVerbProcessor.h"

#include "jucePluginEditorLib/processorPresetSource.h"

#include "juceRmlUi/juceRmlComponent.h"

#include <algorithm>

namespace candyVerbJucePlugin
{
	CandyVerbEditor::CandyVerbEditor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin)
		: Editor(_processor, _skin)
	{
	}

	CandyVerbEditor::~CandyVerbEditor()
	{
		// the bar uses the presets
		m_presetBar.reset();
		m_presets.reset();
	}

	void CandyVerbEditor::create()
	{
		Editor::create();
		auto& processor = static_cast<CandyVerbProcessor&>(getProcessor());
		m_tempoUi = std::make_unique<jucePluginEditorLib::TempoSyncUi>(*this, processor.tempoSync());

		// meterLed0 is -20, meterLed5 is +6; each is the lit overlay of its LED.
		auto& controller = static_cast<CandyVerbController&>(getProcessor().getController());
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

		// The 99 memories in groups of ten (1-10, 11-20, ...)
		m_presets = std::make_unique<jucePluginEditorLib::ProcessorPresetSource<CandyVerbProcessor>>(processor,
			[](const int _index)
			{
				const auto first = _index / 10 * 10;
				const auto last = std::min(first + 10, CandyVerbProcessor::FactoryPresetCount);
				return "Memories " + std::to_string(first + 1) + "-" + std::to_string(last);
			});
		jucePluginEditorLib::PresetBar::Options options;
		options.defaultZoom = 100; // the skin's 100% is the new default size, 880 points wide
		m_presetBar = std::make_unique<jucePluginEditorLib::PresetBar>(*this, *m_presets, std::move(options));
	}
}
