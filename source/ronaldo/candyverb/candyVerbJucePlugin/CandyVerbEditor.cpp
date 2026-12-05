#include "CandyVerbEditor.h"

#include <algorithm>
#include <cmath>

#include "CandyVerbController.h"
#include "CandyVerbProcessor.h"

#include "jucePluginEditorLib/pluginEditorState.h"
#include "jucePluginEditorLib/pluginProcessor.h"

#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "juceRmlUi/rmlInplaceEditor.h"
#include "juceRmlUi/rmlMenu.h"

#include "RmlUi/Core/Elements/ElementFormControlInput.h"
#include "RmlUi/Core/StringUtilities.h"

namespace candyVerbJucePlugin
{
	CandyVerbEditor::CandyVerbEditor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin)
		: Editor(_processor, _skin)
	{
	}

	CandyVerbEditor::~CandyVerbEditor()
	{
		stopTimer();
	}

	CandyVerbProcessor& CandyVerbEditor::candyVerbProcessor() const
	{
		return static_cast<CandyVerbProcessor&>(getProcessor());
	}

	void CandyVerbEditor::create()
	{
		Editor::create();
		m_tempoUi = std::make_unique<jucePluginEditorLib::TempoSyncUi>(*this,
			static_cast<CandyVerbProcessor&>(getProcessor()).tempoSync());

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

		createPresetBar();
	}

	void CandyVerbEditor::createPresetBar()
	{
		m_presetName = findChild("presetName", false);
		m_presetDelete = findChild("presetDelete", false);

		const auto onClick = [this](const char* _id, std::function<void()> _action)
		{
			if (auto* element = findChild(_id, false))
				juceRmlUi::EventListener::AddClick(element, std::move(_action));
		};
		onClick("presetPrev", [this] { stepPreset(-1); });
		onClick("presetNext", [this] { stepPreset(1); });
		onClick("presetSave", [this] { savePreset(); });
		onClick("presetDelete", [this] { deletePreset(); });

		if (m_presetName)
		{
			// Only a click on the name itself: the rename field of Save is inside it
			juceRmlUi::EventListener::Add(m_presetName, Rml::EventId::Click, [this](Rml::Event& _event)
			{
				if (_event.GetTargetElement() == m_presetName)
					openPresetList(_event);
			});
		}

		onClick("zoomOut", [this] { stepZoom(-1); });
		onClick("zoomIn", [this] { stepZoom(1); });
		m_zoomValue = findChild("zoomValue", false);

		// Output trim: drag (right or up raises it), the wheel, double-click for 0 dB. It is the framework's output
		// gain, saved with the project, the same value as the slider in the settings.
		m_outValue = findChild("outValue", false);
		if (m_outValue)
		{
			using juceRmlUi::EventListener;
			EventListener::Add(m_outValue, Rml::EventId::Mousedown, [this](Rml::Event& _event)
			{
				m_trimDragStart = juceRmlUi::helper::getMousePos(_event);
				m_trimDragDb = outputTrimDb();
			});
			EventListener::Add(m_outValue, Rml::EventId::Drag, [this](Rml::Event& _event)
			{
				const auto delta = juceRmlUi::helper::getMousePos(_event) - m_trimDragStart;
				setOutputTrim(m_trimDragDb + (delta.x - delta.y) * 0.1f); // 10 px is 1 dB
			});
			EventListener::Add(m_outValue, Rml::EventId::Mousescroll, [this](Rml::Event& _event)
			{
				const auto wheel = juceRmlUi::helper::getMouseWheelDelta(_event);
				if (wheel.y == 0.0f)
					return;
				_event.StopPropagation();
				setOutputTrim(outputTrimDb() + (wheel.y > 0.0f ? -0.5f : 0.5f));
			});
			EventListener::Add(m_outValue, Rml::EventId::Dblclick, [this](Rml::Event&) { setOutputTrim(0.0f); });
		}

		updatePresetBar();
		startTimer(200);
	}

	float CandyVerbEditor::outputTrimDb() const
	{
		const auto gain = getProcessor().getOutputGain();
		return gain > 0.0f ? 20.0f * std::log10(gain) : -24.0f;
	}

	void CandyVerbEditor::setOutputTrim(float _db)
	{
		_db = std::clamp(std::round(_db * 2.0f) / 2.0f, -24.0f, 24.0f); // the settings slider's range, in half dB steps
		getProcessor().setOutputGain(_db == 0.0f ? 1.0f : std::pow(10.0f, _db / 20.0f)); // 0 dB is exactly unity
		updatePresetBar();
	}

	// The next size of the framework's list (50..400 %) up or down, the same steps as Ctrl and the wheel
	void CandyVerbEditor::stepZoom(const int _direction)
	{
		const auto* state = getProcessor().getEditorState();
		if (!state || !state->evSetGuiScale)
			return;
		const auto scale = juce::roundToInt(getProcessor().getConfig().getDoubleValue("scale", 100));
		const auto& scales = jucePluginEditorLib::g_guiScales;
		if (_direction > 0)
		{
			const auto it = std::upper_bound(scales.begin(), scales.end(), scale);
			if (it != scales.end())
				state->evSetGuiScale(*it);
		}
		else
		{
			const auto it = std::lower_bound(scales.begin(), scales.end(), scale);
			if (it != scales.begin())
				state->evSetGuiScale(*std::prev(it));
		}
	}

	void CandyVerbEditor::stepPreset(const int _direction)
	{
		auto& processor = candyVerbProcessor();
		const auto count = processor.getPresetCount();
		processor.selectPreset((processor.getCurrentPreset() + _direction + count) % count);
		updatePresetBar();
	}

	void CandyVerbEditor::openPresetList(Rml::Event& _event)
	{
		auto& processor = candyVerbProcessor();
		const auto current = processor.getCurrentPreset();
		const auto select = [this](const int _index)
		{
			candyVerbProcessor().selectPreset(_index);
			updatePresetBar();
		};

		// One submenu per ten memories (1-10, 11-20, ...)
		juceRmlUi::Menu menu;
		for (int first = 0; first < CandyVerbProcessor::FactoryPresetCount; first += 10)
		{
			const auto last = std::min(first + 10, CandyVerbProcessor::FactoryPresetCount);
			juceRmlUi::Menu sub;
			for (int i = first; i < last; ++i)
				sub.addEntry(processor.getPresetName(i), i == current, [select, i] { select(i); });
			menu.addSubMenu(std::to_string(first + 1) + " - " + std::to_string(last), std::move(sub));
		}
		if (processor.getPresetCount() > CandyVerbProcessor::FactoryPresetCount)
		{
			menu.addSeparator();
			for (int i = CandyVerbProcessor::FactoryPresetCount; i < processor.getPresetCount(); ++i)
				menu.addEntry(processor.getPresetName(i), i == current, [select, i] { select(i); });
		}
		_event.StopPropagation();
		menu.runModal(_event);
	}

	void CandyVerbEditor::savePreset()
	{
		if (!m_presetName)
			return;
		auto& processor = candyVerbProcessor();
		const auto current = processor.getCurrentPreset();
		// A user preset is offered under its own name: saving it again overwrites it
		const auto initial = processor.isUserPreset(current) ? processor.getPresetName(current) : std::string("My preset");
		new juceRmlUi::InplaceEditor(m_presetName, initial, [this](const std::string& _name)
		{
			candyVerbProcessor().saveUserPreset(_name);
			updatePresetBar();
		});
	}

	void CandyVerbEditor::deletePreset()
	{
		auto& processor = candyVerbProcessor();
		if (!processor.isUserPreset(processor.getCurrentPreset()))
			return;
		if (m_deleteArmedTicks <= 0)
		{
			m_deleteArmedTicks = 15; // 3 s at 5 ticks a second
			updatePresetBar();
			return;
		}
		m_deleteArmedTicks = 0;
		processor.deleteUserPreset(processor.getCurrentPreset());
		updatePresetBar();
	}

	void CandyVerbEditor::timerCallback()
	{
		if (m_deleteArmedTicks > 0)
			--m_deleteArmedTicks;
		updatePresetBar();
	}

	// The name with a * once the knobs differ from the preset, and Delete for a user preset only
	void CandyVerbEditor::updatePresetBar()
	{
		auto& processor = candyVerbProcessor();
		const auto current = processor.getCurrentPreset();
		const auto user = processor.isUserPreset(current);

		if (m_presetName)
		{
			auto text = processor.getPresetName(current);
			if (processor.isCurrentPresetModified())
				text += " *";

			// While the rename field is open the name must not be replaced under it
			bool renaming = false;
			for (int i = 0; i < m_presetName->GetNumChildren(); ++i)
				renaming = renaming || dynamic_cast<Rml::ElementFormControlInput*>(m_presetName->GetChild(i)) != nullptr;

			if (!renaming && text != m_shownName)
			{
				m_shownName = text;
				m_presetName->SetInnerRML(Rml::StringUtilities::EncodeRml(text));
			}
			m_presetName->SetClass("user", user);
		}

		if (m_outValue)
		{
			const auto db = outputTrimDb();
			const auto text = std::abs(db) < 0.05f ? std::string("0 dB") : juce::String(db, 1).toStdString() + " dB";
			if (text != m_shownOut)
			{
				m_shownOut = text;
				m_outValue->SetInnerRML(Rml::StringUtilities::EncodeRml(text));
			}
		}

		if (m_zoomValue)
		{
			const auto text = std::to_string(juce::roundToInt(getProcessor().getConfig().getDoubleValue("scale", 100))) + "%";
			if (text != m_shownZoom)
			{
				m_shownZoom = text;
				m_zoomValue->SetInnerRML(Rml::StringUtilities::EncodeRml(text));
			}
		}

		if (m_presetDelete)
		{
			if (!user)
				m_deleteArmedTicks = 0;
			if (user != m_shownDelete)
			{
				m_shownDelete = user;
				juceRmlUi::helper::setVisible(m_presetDelete, user);
			}
			const auto armed = m_deleteArmedTicks > 0;
			if (armed != m_shownArmed)
			{
				m_shownArmed = armed;
				m_presetDelete->SetClass("armed", armed);
				m_presetDelete->SetInnerRML(armed ? "SURE?" : "DELETE");
			}
		}
	}
}
