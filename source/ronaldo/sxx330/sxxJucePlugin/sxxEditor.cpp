#include "sxxEditor.h"

#include <cctype>
#include <algorithm>
#include <array>

#include <juceRmlPlugin/skinConverter/skinConverterOptions.h>

#include "sxxController.h"
#include "sxxLcd.h"
#include "sxxLcdMainParam.h"
#include "sxxLcdSmall.h"
#include "sxxMeterLeds.h"
#include "sxxMidiLed.h"
#include "sxxPatchManager.h"
#include "sxxPluginProcessor.h"

#include "baseLib/filesystem.h"

#include "sxxLib/romloader.h"
#include "sxxLib/frontPanel.h"
#include "sxxLib/srv330sysex.h"

#include "jucePluginEditorLib/pluginProcessor.h"
#include <shared_mutex>
#include "jucePluginEditorLib/focusedParameter.h"
#include "jucePluginLib/patchdb/search.h"
#include "jucePluginLib/midiLearnTranslator.h"
#include "jucePluginLib/pluginVersion.h"
#include "jucePluginEditorLib/pluginEditorState.h"
#include "jucePluginEditorLib/patchmanager/patchmanager.h"
#include "juceRmlUi/rmlElemButton.h"

#include "juceRmlUi/rmlElemComboBox.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlInterfaces.h"
#include "juceRmlUi/rmlMenu.h"
#include "jucePluginLib/filetype.h"
#include "RmlUi/Core/Input.h"
#include "RmlUi/Core/Context.h"
#include "juceRmlPlugin/rmlParameterBinding.h"
#include "juceRmlUi/rmlInplaceEditor.h"
#include "juceRmlUi/rmlElemValue.h"

#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/StringUtilities.h"

namespace juceRmlUi
{
	class ElemButton;
}

namespace sxxJucePlugin
{
	namespace
	{
		constexpr std::array<int, 6> g_zoomSteps{100, 110, 125, 150, 175, 200};
		constexpr uint8_t g_ctlPageFirstCc = 102;

		// Strip every " (Type ...)" suffix so an algorithm shows its base structure name.
		std::string stripAlgorithmType(std::string_view _name)
		{
			std::string s(_name);
			for (std::string::size_type p; (p = s.find(" (Type")) != std::string::npos;)
			{
				const auto e = s.find(')', p);
				if (e == std::string::npos)
					break;
				s.erase(p, e - p + 1);
			}
			return s;
		}
	}

	Editor::Editor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin)
		: jucePluginEditorLib::Editor(_processor, _skin)
		, m_controller(dynamic_cast<Controller&>(_processor.getController()))
	{
	}
	void Editor::updateRom()
	{
		const juceRmlUi::RmlInterfaces::ScopedAccess access(*getRmlComponent());

		if(auto* romName = findChild("romName", false))
		{
			// Only this device's ROM: the processor already filtered them by model and hands its first one to the
			// device, so anything else would name a firmware that is not the one running.
			const auto* proc = dynamic_cast<const Processor*>(&getProcessor());
			const auto& roms = proc->getRoms();

			romName->SetInnerRML(Rml::StringUtilities::EncodeRml(roms.empty() ? std::string("<No ROM found>") : roms.front().getName()));
		}

		// Restrict the algorithm dropdown to algorithms a factory program can produce.
		// The SRV-330's algorithm is program-bound (you recall a program that uses it),
		// and only ~33 of the firmware's 58 internal (structure x Type) algorithm slots
		// have a factory program. The other 25 are un-programmed variant slots that can't
		// be selected on the real unit either (the algorithm is never directly editable),
		// so they are hidden entries: left out of the menu and the wheel - every entry
		// shown actually loads - but still named when a patch from elsewhere uses one.
		//
		// SRV-330 only: the names come from its own table and the pruning is about its
		// structure x Type slots. The SDE-330 and SDX-330 list exactly their reachable
		// algorithms in the parameter description, which is what the combo shows by
		// default - overriding that here labelled them with SRV-330 reverb names.
		if (m_controller.getModel() == sxxLib::DeviceType::Srv)
		{
			if (auto* algoCombo = findChild<juceRmlUi::ElemComboBox>("AlgorithmNumber", false))
			{
				if (auto* proc = dynamic_cast<Processor*>(&getProcessor()))
				{
					std::vector<juceRmlUi::ElemComboBox::Entry> entries;
					for (uint8_t a = 0; a < static_cast<uint8_t>(sxxLib::srv330::Algorithm::Count); ++a)
					{
						const bool reachable = proc->findFirstProgramByAlgorithm(a) >= 0;
						entries.push_back({stripAlgorithmType(sxxLib::srv330::algorithmName(static_cast<sxxLib::srv330::Algorithm>(a))), a, !reachable});
					}
					algoCombo->setCollapseDuplicates(true);
					if (!entries.empty())
						algoCombo->setEntries(entries);
				}
			}
		}
	}

	void Editor::hideNotesNotInForce()
	{
		Rml::ElementList combos;
		getRmlRootElement()->GetElementsByTagName(combos, "combo");

		for (auto* element : combos)
		{
			auto* combo = dynamic_cast<juceRmlUi::ElemComboBox*>(element);
			const auto name = element->GetAttribute<Rml::String>("param", "");
			if (!combo || name.rfind("Note", 0) != 0)
				continue;

			const auto* parameter = m_controller.getParameter(name, 0);
			if (!parameter)
				continue;

			// as the parameter binding fills a combo, with 0 kept for display only
			std::vector<juceRmlUi::ElemComboBox::Entry> entries;
			const auto& range = parameter->getDescription().range;
			for (int value = range.getStart(); value <= range.getEnd(); ++value)
			{
				const auto text = parameter->getText(parameter->convertTo0to1(static_cast<float>(value)), 0);
				entries.push_back({text.toStdString(), value, value == 0});
			}
			combo->setEntries(entries);
		}
	}

	void Editor::create()
	{
		jucePluginEditorLib::Editor::create();

		updateRom();
		m_onFirmwareChanged.set(getProcessor().evFirmwareChanged, [this](uint32_t) { updateRom(); });

		if (auto* lcd = findChild("lcdSmall"))
		{
			m_lcdSmall.reset(new SxxLcdSmall(lcd));
		}

		if (auto* lcd = findChild("lcd"))
		{
			m_lcd.reset(new SxxLcd(lcd, m_lcdSmall.get(), static_cast<Processor&>(getProcessor())));
			m_lcdMainParam.reset(new LcdMainParam(lcd, m_controller));
		}

		m_meterLeds.reset(new MeterLeds(*this, m_controller));
		m_midiLed.reset(new MidiLed(*this, m_controller));
		m_tempoUi = std::make_unique<jucePluginEditorLib::TempoSyncUi>(*this, static_cast<Processor&>(getProcessor()).tempoSync());

		if (m_controller.getModel() == sxxLib::DeviceType::Sde)
			hideNotesNotInForce();

		onPartChanged.set(m_controller.onCurrentPartChanged, [this](const uint8_t& _part)
		{
			setCurrentPart(_part);
		});

		// Of the unit's own panel only BYPASS is left, with its LED. The plugin browses its patches itself, the
		// firmware's menus are not offered
		addButton("btBypass", sxxLib::ButtonType::SwitchTypeBypass);

		// SAVE stores the current program as a preset of the user's, with the bar's Save dialog (board C)
		addClick("btSave", [this](Rml::Event& _event)
		{
			if (!m_presetUi)
				return;
			_event.StopPropagation();
			m_presetUi->bar().openSaveDialog();
		});

		installProgramScroll();

		// 100% = the new default size, 990 points wide (rootScale 0.565)
		// Zoom 100 to 200%: the edit pages' smallest text (13dp, 10 pt at 100%) is under the guide's 10 pt floor below 100%
		m_presetUi = std::make_unique<jucePluginEditorLib::PatchDbPresetUi>(*this, "button_2_browser", "lcd", 100,
			std::vector<int>{g_zoomSteps.begin(), g_zoomSteps.end()});

		// Boards T17 to T19: the shared bar in its 12/10 order. Fold opens and closes the editor like the panel's
		// Editor button (the skin's "folded" variable), the panel's bypass sits at the bar's end, the trim reads 0.0 dB
		if (findChild("btEditor", false))
		{
			// The bar's own fold button folds through the bar and leaves the edit page closed: a copy of it, wired
			// to the panel's Editor button (as the ⋯ menu's Editor entry is), takes its place
			auto* fold = findChild("pbFold", false);
			if (fold && fold->GetParentNode())
			{
				auto copy = fold->GetOwnerDocument()->CreateElement("button");
				copy->SetId("pbFoldTriplex");
				copy->SetClass("pb-ib", true);
				copy->SetClass("pb-fold", true);
				copy->SetAttribute("title", "Open or close the editor");
				copy->SetInnerRML(fold->GetInnerRML());
				auto* added = fold->GetParentNode()->InsertBefore(std::move(copy), fold);
				juceRmlUi::helper::setVisible(fold, false);
				if (auto* sep = findChild("pbFoldSep", false))
					juceRmlUi::helper::setVisible(sep, true);
				juceRmlUi::EventListener::Add(added, Rml::EventId::Click, [this](Rml::Event&)
				{
					if (auto* bt = findChild("btEditor", false))
						bt->Click();
				});
				m_foldCopy = added;
				syncFoldCopy();
			}
		}
		m_presetUi->bar().setOutAlwaysOneDecimal(true);
		if (auto* bypass = findChild("btBypass", false))
		{
			if (auto* bar = bypass->GetOwnerDocument() ? bypass->GetOwnerDocument()->QuerySelector(".pb") : nullptr)
			{
				auto sep = bar->GetOwnerDocument()->CreateElement("div");
				sep->SetClass("pb-sep", true);
				bar->AppendChild(std::move(sep));
				if (auto* parent = bypass->GetParentNode())
				{
					auto moved = parent->RemoveChild(bypass);
					bar->AppendChild(std::move(moved));
				}
			}
		}

		// The ⋯ menu's sections (board T0): Preset, View, MIDI, Unit, Help
		m_presetUi->bar().setMoreMenuExtension([this](juceRmlUi::Menu& _menu) { addMoreMenuSections(_menu); });

		// controller pages follow the skin's script; the keyboard and the screen reader (DESIGN_GUIDE)
		m_onSkinVar.set(getProcessor().getSkinVariables().evChanged, [this](const std::string& _name, pluginLib::SkinVariables::Scope)
		{
			if (_name == "ctlPages" || _name == "ctlPage")
				juce::MessageManager::callAsync([this, alive = m_alive] { if (*alive) applyControllerPage(); });
			if (_name == "folded")
				juce::MessageManager::callAsync([this, alive = m_alive] { if (*alive) syncFoldCopy(); });
		});
		installKeyboard();

		m_onSettingsOpened.set(onSettingsOpened, [this] { unfoldForSettings(); });

		m_onLedMask.set(m_controller.getFrontPanel().evLedMask, [this](const std::vector<bool>& _leds)
		{
			if (_leds.size() <= sxxLib::frontPanel::LedBypass)
				return;
			const juceRmlUi::RmlInterfaces::ScopedAccess access(*getRmlComponent());
			if (const auto btBypass = findChild<juceRmlUi::ElemButton>("btBypass", false))
				btBypass->SetPseudoClass("ledOn", _leds[sxxLib::frontPanel::LedBypass]);
		});

		// about five seconds for the browser to list the factory presets, the ROM is read in the background
		m_factoryPresetsTicks = 500;
		startTimer(10);
	}

	void Editor::addMoreMenuSections(juceRmlUi::Menu& _menu)
	{
#ifdef JUCE_MAC
		const std::string ctrl = "Cmd";
#else
		const std::string ctrl = "Ctrl";
#endif
		auto& bar = m_presetUi->bar();
		auto& vars = getProcessor().getSkinVariables();
		const auto readVar = [&vars](const char* _name, const int64_t _default = 0) -> int64_t
		{
			const auto* v = vars.get(_name, pluginLib::SkinVariables::Scope::Instance);
			return v && std::holds_alternative<int64_t>(*v) ? std::get<int64_t>(*v) : _default;
		};
		const auto setVar = [this](const char* _name, const int64_t _v)
		{
			getProcessor().getSkinVariables().set(_name, _v, pluginLib::SkinVariables::Scope::Instance);
		};

		_menu.addSeparator();

		// Preset (board T0)
		{
			juceRmlUi::Menu m;
			m.addEntry("Save as new...", [&bar] { bar.openSaveDialog(); });
			m.addEntry("Rename... (Save, Replace)", [&bar] { bar.openSaveDialog(); });
			m.addEntry("Duplicate", [&bar] { bar.duplicateCurrent(); });
			bar.addDeleteEntry(m);
			m.addSeparator();
			m.addEntry("Import (.syx, .mid)...", [this] { importPresets(); });
			juceRmlUi::Menu ex;
			ex.addEntry("This preset...", [this] { exportPresets(false); });
			ex.addEntry("Your presets (bank)...", [this] { exportPresets(true); });
			m.addSubMenu("Export", std::move(ex));
			m.addEntry("Show presets folder", [this]
			{
				juce::File(getProcessor().getPatchManagerDataFolder()).revealToUser();
			});
			_menu.addSubMenu("Preset", std::move(m));
		}

		// Edit
		{
			juceRmlUi::Menu m;
			m.addEntry("Undo  (" + ctrl + "+Z)", bar.canUndo(), false, [&bar] { bar.undo(); });
			m.addEntry("Redo  (Shift+" + ctrl + "+Z)", bar.canRedo(), false, [&bar] { bar.redo(); });
			m.addSeparator();
			m.addEntry("Copy settings  (" + ctrl + "+C)", [this] { copyCurrentPatchToClipboard(); });
			m.addEntry("Paste settings  (" + ctrl + "+V)", [this] { replaceCurrentPatchFromClipboard(); });
			m.addSeparator();
			juceRmlUi::Menu init;
			init.addEntry("Initialise for good (every value to its default, the algorithm stays)", [this] { initialiseProgram(); });
			m.addSubMenu("Initialise program...", std::move(init));
			juceRmlUi::Menu lane;
			lane.addEntry("A / L to B / R", [this] { copyLane(false); });
			lane.addEntry("B / R to A / L", [this] { copyLane(true); });
			m.addSubMenu("Copy section to other lane", std::move(lane));
			_menu.addSubMenu("Edit", std::move(m));
		}

		// Compare
		{
			juceRmlUi::Menu m;
			m.addEntry("A", bar.getAbSlot() == 0, [&bar] { bar.selectAbSlot(0); });
			m.addEntry("B", bar.getAbSlot() == 1, [&bar] { bar.selectAbSlot(1); });
			m.addSeparator();
			m.addEntry(bar.getAbSlot() == 0 ? "Copy A to B" : "Copy B to A", [&bar] { bar.copyAbToOther(); });
			m.addEntry(bar.isLevelMatching() ? "Level-matching A / B..." : "Level-match A / B (while audio plays)", !bar.isLevelMatching(), false,
				[&bar] { bar.levelMatch(); });
			_menu.addSubMenu("Compare", std::move(m));
		}

		// View
		{
			juceRmlUi::Menu m;
			if (findChild("btEditor", false))
			{
				m.addEntry("Editor", readVar("folded") == 0, [this]
				{
					if (auto* bt = findChild("btEditor", false))
						bt->Click();
				});
				juceRmlUi::Menu edit;
				const auto cur = readVar("editView");
				const char* names[] = {"Tabs", "Flow", "Graph"};
				for (int64_t i = 0; i < 3; ++i)
					edit.addEntry(std::string(names[i]) + "  (" + ctrl + "+" + std::to_string(i + 1) + ")", cur == i, [setVar, i] { setVar("editView", i); });
				m.addSubMenu("Edit view", std::move(edit));
			}
			if (auto* state = getProcessor().getEditorState())
			{
				juceRmlUi::Menu zoom;
				const auto scale = juce::roundToInt(getProcessor().getConfig().getDoubleValue("scale", 100));
				for (const int s : g_zoomSteps)
					zoom.addEntry(std::to_string(s) + "%", scale == s, [state, s] { state->setGuiScale(s); });
				m.addSubMenu("Zoom", std::move(zoom));
			}
			const bool showValues = readVar("showValues", 1) != 0;
			m.addEntry("Always show values", showValues, [setVar, showValues] { setVar("showValues", showValues ? 0 : 1); });
			const bool tips = !getProcessor().getConfig().getBoolValue("disableTooltips", false);
			m.addEntry("Tooltips", tips, [this, tips]
			{
				getProcessor().getConfig().setValue("disableTooltips", tips);
				if (auto* fp = getFocusedParameter())
					fp->setTooltipEnabled(!tips);
			});
			m.addEntry("Reset window size (100%)", [this]
			{
				if (auto* state = getProcessor().getEditorState())
					state->setGuiScale(100);
			});
			_menu.addSubMenu("View", std::move(m));
		}

		// MIDI
		{
			juceRmlUi::Menu m;
			m.addEntry(isMidiLearnMode() ? "Exit MIDI learn" : "MIDI learn... (then move a control)", isMidiLearnMode(), [this]
			{
				setMidiLearnMode(!isMidiLearnMode());
			});
			juceRmlUi::Menu clear;
			clear.addEntry("Clear every learned control for good", [this] { clearAllLearned(); });
			m.addSubMenu("Clear all learned", std::move(clear));
			addControllerPageMenu(m);
			m.addEntry("Program change map... (Settings, MIDI)", [this]
			{
				juce::MessageManager::callAsync([this] { showSettings(true); });
			});
			_menu.addSubMenu("MIDI", std::move(m));
		}

		// Unit
		{
			juceRmlUi::Menu m;
			const auto* proc = dynamic_cast<const Processor*>(&getProcessor());
			const bool haveRom = proc && !proc->getRoms().empty();
			m.addEntry("ROM: " + (haveRom ? proc->getRoms().front().getName() : std::string("none loaded")), false, false, {});
			m.addEntry("Firmware runs at 44.1 kHz, host at " + juce::String(getProcessor().getHostSamplerate() / 1000.0f, 1).toStdString() + " kHz",
				false, false, {});
			m.addEntry("Latency: " + std::to_string(getProcessor().getLatencySamples()) + " samples (reported to the host)", false, false, {});
			m.addSeparator();
			juceRmlUi::Menu reset;
			reset.addEntry("Reset unit for good (reloads the firmware)", [this] { getProcessor().rebootDevice(); });
			m.addSubMenu("Reset unit...", std::move(reset));
			m.addEntry("Unit settings...", [this] { juce::MessageManager::callAsync([this] { showSettings(true); }); });
			_menu.addSubMenu("Unit", std::move(m));
		}

		// Help
		{
			juceRmlUi::Menu m;
			m.addEntry("Manual", [] { juce::URL("https://theusualsuspects.io").launchInDefaultBrowser(); });
			juceRmlUi::Menu keys;
			for (const auto& k : {ctrl + "+1 / 2 / 3: Tabs, Flow, Graph", ctrl + "+Z, Shift+" + ctrl + "+Z: undo, redo",
				ctrl + "+C / V: copy, paste the settings", ctrl + "+S: Save", std::string("[ ]: previous / next preset"),
				std::string("Tab, Shift+Tab: next / previous control"), std::string("Up / Down (Shift: fine): change the focused value"),
				std::string("Enter: type a value"), std::string("Esc: close a popup")})
				keys.addEntry(k, false, false, {});
			m.addSubMenu("Keyboard shortcuts", std::move(keys));
			m.addEntry("Report a problem...", [] { juce::URL("https://tus.youtrack.cloud/").launchInDefaultBrowser(); });
			m.addSeparator();
			m.addEntry("About: version " + pluginLib::Version::getVersionString() + " (" + pluginLib::Version::getVersionDate() + "), GPL v3",
				[] { juce::URL("https://theusualsuspects.io").launchInDefaultBrowser(); });
			_menu.addSubMenu("Help", std::move(m));
		}
	}

	void Editor::initialiseProgram()
	{
		auto& c = getProcessor().getController();
		const auto count = c.getParameterDescriptions().getDescriptions().size();
		for (uint32_t i = 0; i < count; ++i)
		{
			auto* p = c.getParameter(i, 0);
			if (!p)
				continue;
			const auto& name = p->getDescription().name;
			// the algorithm stays: changing it is a program change on this firmware (see Processor::loadFactoryProgram)
			if (name == "AlgorithmNumber" || name == "BYPAS" || name.empty() || name.front() == '[')
				continue;
			p->setValueNotifyingHost(p->getDefaultValue(), pluginLib::Parameter::Origin::Ui);
		}
	}

	void Editor::copyLane(const bool _backwards)
	{
		// the lanes' parameters are named alike: A / B (R-330 delays, 3D sources), L / R (D-330 delays)
		auto& c = getProcessor().getController();
		const auto count = c.getParameterDescriptions().getDescriptions().size();
		const std::pair<char, char> pairs[] = {{'A', 'B'}, {'L', 'R'}};
		for (uint32_t i = 0; i < count; ++i)
		{
			auto* from = c.getParameter(i, 0);
			if (!from)
				continue;
			const auto name = from->getDescription().name;
			if (name.empty())
				continue;
			for (const auto& [a, b] : pairs)
			{
				const char src = _backwards ? b : a;
				const char dst = _backwards ? a : b;
				if (name.back() != src)
					continue;
				auto target = name;
				target.back() = dst;
				if (auto* to = c.getParameter(target, 0))
					to->setValueNotifyingHost(from->getValue(), pluginLib::Parameter::Origin::Ui);
			}
		}
	}

	void Editor::clearAllLearned()
	{
		auto* t = getProcessor().getMidiLearnTranslator();
		if (!t)
			return;
		auto preset = t->getPreset();
		preset.getMappings().clear();
		t->setPreset(preset);
		applyControllerPage();
	}

	void Editor::importPresets()
	{
		jucePluginEditorLib::Editor::loadPreset([this](const juce::File& _file)
		{
			auto* pm = getPatchManager();
			if (!pm)
				return;
			const auto patches = pm->loadPatchesFromFiles(std::vector<std::string>{_file.getFullPathName().toStdString()});
			if (patches.empty())
				return;
			if (patches.size() == 1)
			{
				pm->activatePatch(patches.front(), m_controller.getCurrentPart());
				return;
			}
			// a bank: added as a data source, its presets then show in the browser
			pluginLib::patchDB::DataSource ds;
			ds.type = pluginLib::patchDB::SourceType::File;
			ds.name = _file.getFullPathName().toStdString();
			ds.origin = pluginLib::patchDB::DataSourceOrigin::Manual;
			pm->addDataSource(ds);
		});
	}

	void Editor::exportPresets(const bool _bank)
	{
		auto* pm = getPatchManager();
		if (!pm)
			return;
		const auto write = [this](synthLib::SysexBufferList _list)
		{
			if (_list.empty())
				return;
			jucePluginEditorLib::Editor::savePreset(pluginLib::FileType::Syx, [_list](const juce::File& _file)
			{
				auto file = _file.hasFileExtension(".syx") ? _file : _file.withFileExtension(".syx");
				jucePluginEditorLib::Editor::savePresets(pluginLib::FileType::Syx, file.getFullPathName().toStdString(), _list);
			});
		};
		if (!_bank)
		{
			if (const auto p = pm->requestPatchForPart(pm->getCurrentPart()))
				write({p->sysex});
			return;
		}
		pluginLib::patchDB::SearchRequest req;
		req.sourceType = pluginLib::patchDB::SourceType::LocalStorage;
		pm->search(std::move(req), [write](const pluginLib::patchDB::Search& _search)
		{
			synthLib::SysexBufferList list;
			{
				std::shared_lock lock(_search.resultsMutex);
				for (const auto& p : _search.results)
					list.push_back(p->sysex);
			}
			juce::MessageManager::callAsync([write, list] { write(list); });
		});
	}

	// ---- controller pages (board T0: the 8-knob pages; DESIGN_GUIDE checklist) ----
	// The skin's script lists the pages (skin variable ctlPages: "Name:Param,Param,...|..."): page 1 the main view,
	// then one per group the algorithm uses, live controls only. The selected page (ctlPage) drives CC 102 to 109, as
	// MIDI learn mappings that this code owns; "Add to controller page" fills the user's own page (ctlUser).

	std::vector<std::pair<std::string, std::vector<std::string>>> Editor::readControllerPages() const
	{
		std::vector<std::pair<std::string, std::vector<std::string>>> pages;
		const auto* v = getProcessor().getSkinVariables().get("ctlPages", pluginLib::SkinVariables::Scope::Instance);
		if (!v || !std::holds_alternative<std::string>(*v))
			return pages;
		juce::StringArray list;
		list.addTokens(juce::String(std::get<std::string>(*v)), "|", "");
		for (const auto& entry : list)
		{
			const auto name = entry.upToFirstOccurrenceOf(":", false, false);
			juce::StringArray ps;
			ps.addTokens(entry.fromFirstOccurrenceOf(":", false, false), ",", "");
			ps.removeEmptyStrings();
			std::vector<std::string> params;
			for (const auto& p : ps)
				params.push_back(p.toStdString());
			pages.emplace_back(name.toStdString(), std::move(params));
		}
		return pages;
	}

	void Editor::addControllerPageMenu(juceRmlUi::Menu& _menu)
	{
		juceRmlUi::Menu m;
		const auto pages = readControllerPages();
		const auto* sel = getProcessor().getSkinVariables().get("ctlPage", pluginLib::SkinVariables::Scope::Instance);
		const int64_t cur = sel && std::holds_alternative<int64_t>(*sel) ? std::get<int64_t>(*sel) : 0;
		for (size_t i = 0; i < pages.size(); ++i)
		{
			std::string label = "Page " + std::to_string(i + 1) + ": " + pages[i].first;
			m.addEntry(label, static_cast<int64_t>(i) == cur, [this, i]
			{
				getProcessor().getSkinVariables().set("ctlPage", static_cast<int64_t>(i), pluginLib::SkinVariables::Scope::Instance);
			});
		}
		m.addSeparator();
		m.addEntry("CC 102 to 109 move the page's 8 controls", false, false, {});
		_menu.addSubMenu("Controller pages", std::move(m));
	}

	void Editor::syncFoldCopy()
	{
		if (!m_foldCopy)
			return;
		const auto* v = getProcessor().getSkinVariables().get("folded", pluginLib::SkinVariables::Scope::Instance);
		const bool folded = !v || !std::holds_alternative<int64_t>(*v) || std::get<int64_t>(*v) != 0;
		m_foldCopy->SetClass("folded", folded);
		juceRmlUi::RmlComponent::requestUpdate(m_foldCopy);
	}

	void Editor::applyControllerPage()
	{
		auto* t = getProcessor().getMidiLearnTranslator();
		if (!t)
			return;
		const auto pages = readControllerPages();
		const auto* sel = getProcessor().getSkinVariables().get("ctlPage", pluginLib::SkinVariables::Scope::Instance);
		size_t cur = sel && std::holds_alternative<int64_t>(*sel) ? static_cast<size_t>(std::max<int64_t>(0, std::get<int64_t>(*sel))) : 0;
		if (cur >= pages.size())
			cur = 0;
		auto preset = t->getPreset();
		auto& maps = preset.getMappings();
		maps.erase(std::remove_if(maps.begin(), maps.end(), [](const pluginLib::MidiLearnMapping& _m)
		{
			return _m.type == pluginLib::MidiLearnMapping::Type::ControlChange && _m.controller >= g_ctlPageFirstCc && _m.controller < g_ctlPageFirstCc + 8;
		}), maps.end());
		if (cur < pages.size())
		{
			const auto& params = pages[cur].second;
			for (size_t i = 0; i < params.size() && i < 8; ++i)
			{
				pluginLib::MidiLearnMapping m;
				m.type = pluginLib::MidiLearnMapping::Type::ControlChange;
				m.controller = static_cast<uint8_t>(g_ctlPageFirstCc + i);
				m.paramName = params[i];
				maps.push_back(m);
			}
		}
		t->setPreset(preset);
	}

	void Editor::addParameterMenuEntries(juceRmlUi::Menu& _menu, pluginLib::Parameter& _param)
	{
		auto& vars = getProcessor().getSkinVariables();
		const auto* v = vars.get("ctlUser", pluginLib::SkinVariables::Scope::Instance);
		juce::StringArray user;
		if (v && std::holds_alternative<std::string>(*v))
			user.addTokens(juce::String(std::get<std::string>(*v)), ",", "");
		user.removeEmptyStrings();
		const auto name = juce::String(_param.getDescription().name);
		if (user.contains(name))
		{
			_menu.addEntry("Remove from your controller page", [this, user, name]() mutable
			{
				user.removeString(name);
				getProcessor().getSkinVariables().set("ctlUser", user.joinIntoString(",").toStdString(), pluginLib::SkinVariables::Scope::Instance);
			});
			return;
		}
		_menu.addEntry("Add to your controller page" + std::string(user.size() >= 8 ? " (full: 8)" : ""), user.size() < 8, false, [this, user, name]() mutable
		{
			user.add(name);
			getProcessor().getSkinVariables().set("ctlUser", user.joinIntoString(",").toStdString(), pluginLib::SkinVariables::Scope::Instance);
		});
	}

	void Editor::installKeyboard()
	{
		auto* comp = getRmlComponent();
		if (!comp || !comp->getContext())
			return;
		auto* root = comp->getContext()->GetRootElement();

		juceRmlUi::EventListener::Add(root, Rml::EventId::Keydown, [this](Rml::Event& _event)
		{
			auto* target = _event.GetTargetElement();
			if (target && (target->GetTagName() == "input" || target->GetTagName() == "textarea"))
				return;
			const auto key = juceRmlUi::helper::getKeyIdentifier(_event);
			const bool cmd = juceRmlUi::helper::getKeyModCommand(_event);
			const bool shift = _event.GetParameter<int>("shift_key", 0) != 0;
			auto& bar = m_presetUi->bar();
			if (cmd && key == Rml::Input::KI_Z)
			{
				if (shift) bar.redo(); else bar.undo();
				_event.StopPropagation();
				return;
			}
			if (cmd && key == Rml::Input::KI_S)
			{
				bar.openSaveDialog();
				_event.StopPropagation();
				return;
			}
			if (cmd)
				return;
			if (key == Rml::Input::KI_OEM_4 || key == Rml::Input::KI_OEM_6)
			{
				bar.step(key == Rml::Input::KI_OEM_4 ? -1 : 1);
				_event.StopPropagation();
				return;
			}
			// the focused control: arrows change it (Shift: one step), Enter types a value
			auto* focus = getRmlComponent()->getContext()->GetFocusElement();
			auto* value = dynamic_cast<juceRmlUi::ElemValue*>(focus);
			if (!value)
				return;
			const bool up = key == Rml::Input::KI_UP || key == Rml::Input::KI_RIGHT;
			const bool down = key == Rml::Input::KI_DOWN || key == Rml::Input::KI_LEFT;
			if (up || down)
			{
				const auto range = value->getRange();
				const float step = shift || range <= 127.0f ? 1.0f : std::max(1.0f, std::round(range / 100.0f));
				value->setValue(std::clamp(value->getValue() + (up ? step : -step), value->getMinValue(), value->getMaxValue()));
				updateAccessibleFocus();
				_event.StopPropagation();
				return;
			}
			if (key == Rml::Input::KI_RETURN || key == Rml::Input::KI_NUMPADENTER)
			{
				if (auto* p = getRmlParameterBinding()->getParameterForElement(focus))
				{
					auto* param = const_cast<pluginLib::Parameter*>(p);
					new juceRmlUi::InplaceEditor(focus, param->getText(param->getValue(), 0).toStdString(), [param](const std::string& _text)
					{
						param->setValueNotifyingHost(juce::jlimit(0.0f, 1.0f, param->getValueForText(juce::String(_text).trim())),
							pluginLib::Parameter::Origin::Ui);
					});
					_event.StopPropagation();
				}
			}
		});

		// the focus mark and the screen reader follow the focus (focus does not bubble: the capture phase sees it)
		juceRmlUi::EventListener::Add(root, Rml::EventId::Focus, [this](Rml::Event& _event)
		{
			if (auto* t = _event.GetTargetElement())
			{
				for (auto* e = t; e; e = e->GetParentNode())
				{
					if (e->IsClassSet("knobItem"))
					{
						e->SetClass("kbFocus", true);
						break;
					}
				}
			}
			updateAccessibleFocus();
		}, true);
		juceRmlUi::EventListener::Add(root, Rml::EventId::Blur, [](Rml::Event& _event)
		{
			for (auto* e = _event.GetTargetElement(); e; e = e->GetParentNode())
			{
				if (e->IsClassSet("knobItem"))
				{
					e->SetClass("kbFocus", false);
					break;
				}
			}
		}, true);
	}

	void Editor::updateAccessibleFocus()
	{
		auto* comp = getRmlComponent();
		if (!comp || !comp->getContext())
			return;
		auto* focus = comp->getContext()->GetFocusElement();
		juceRmlUi::RmlComponent::AccessibleInfo info;
		if (focus)
		{
			if (const auto* p = getRmlParameterBinding()->getParameterForElement(focus))
			{
				auto* param = const_cast<pluginLib::Parameter*>(p);
				// what the control is called on screen first: the screen reader must not read an internal id such as
				// "AlgorithmNumber"
				for (auto* e = focus; e && info.name.empty(); e = e->GetParentNode())
				{
					// an editor knob's title, or the label of a front panel band (MIX, INPUT, VOLUME, ALGORITHM)
					if (e->IsClassSet("knobItem"))
					{
						if (auto* title = e->QuerySelector(".knobTitle"))
							info.name = title->GetInnerRML();
					}
					else if (e->IsClassSet("fpBand"))
					{
						if (auto* label = e->QuerySelector(".fpKLabel, .fpLabel"))
						{
							// printed in capitals: "MIX" reads as "Mix"
							info.name = label->GetInnerRML();
							for (size_t i = 1; i < info.name.size(); ++i)
								if (info.name[i - 1] != ' ')
									info.name[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(info.name[i])));
						}
						break;
					}
				}
				if (info.name.empty() && p->getDescription().displayName != p->getDescription().name)
					info.name = p->getDescription().displayName;
				if (info.name.empty())
				{
					// "AlgorithmNumber" -> "Algorithm Number"
					for (const auto c : p->getDescription().name)
					{
						if (std::isupper(static_cast<unsigned char>(c)) && !info.name.empty() && info.name.back() != ' ')
							info.name += ' ';
						info.name += c;
					}
				}
				info.value = param->getText(param->getValue(), 0).toStdString();
				info.setValue = [param](const std::string& _text)
				{
					param->setValueNotifyingHost(juce::jlimit(0.0f, 1.0f, param->getValueForText(juce::String(_text))), pluginLib::Parameter::Origin::Ui);
				};
			}
			else
			{
				const auto title = focus->GetAttribute<Rml::String>("title", "");
				info.name = title.empty() ? focus->GetInnerRML() : title;
			}
		}
		comp->setAccessibleFocus(std::move(info));
	}

	void Editor::unfoldForSettings()
	{
		auto* doc = getDocument();
		if (!doc || !doc->IsClassSet("folded"))
			return;

		// the class right away, the variable for the project and for triplex.lua
		doc->SetClass("folded", false);
		getProcessor().getSkinVariables().set("folded", int64_t{0}, pluginLib::SkinVariables::Scope::Instance);

		if (auto* page = findChild("page_1_param", false))
			selectTabWithElement(page);
	}

	void Editor::timerCallback()
	{
		auto& processor = getProcessor();

		if (m_factoryPresetsTicks)
		{
			auto* pm = dynamic_cast<PatchManager*>(getPatchManager());
			if (!pm || pm->showFactoryPresets())
				m_factoryPresetsTicks = 0;
			else
				--m_factoryPresetsTicks;
		}

		// a drag loads a preset at most every 200 ms, the unit needs the time to switch, the last one it asked for
		// always loads
		if (m_programTarget >= 0)
		{
			const auto now = juce::Time::getMillisecondCounterHiRes();
			if (now - m_lastProgramLoadMs >= 200.0)
			{
				static_cast<Processor&>(processor).loadFactoryProgram(m_programTarget);
				m_programTarget = -1;
				m_lastProgramLoadMs = now;
			}
		}

		if (processor.isNonRealtime())
			return;

		m_idleMidi.clear();
		const auto serviced = processor.getPlugin().serviceIdle(m_idleMidi, [&processor] { return !processor.isNonRealtime(); });
		if (!m_idleMidi.empty())
			m_controller.enqueueMidiMessages(m_idleMidi);

		// Every 10 ms only while it has work: the unit run while the host plays nothing, a preset being dragged in,
		// the factory presets being listed. While the host runs the unit, 40 ms, which wakes the editor a quarter as
		// often; a host that stops is noticed within that and the 10 ms come back.
		const int interval = (serviced || m_programTarget >= 0 || m_factoryPresetsTicks) ? 10 : 40;
		if (getTimerInterval() != interval)
			startTimer(interval);
	}

	void Editor::installProgramScroll()
	{
		auto* digits = findChild("lcdSmall", false);
		if (!digits)
			return;

		// Drag events, not mouse moves: RmlUi sends a move to the element under the pointer only, and above the
		// window there is none. A drag keeps going to the element it started on. Up is the next preset, like the
		// wheel turned up
		juceRmlUi::EventListener::Add(digits, Rml::EventId::Dragstart, [this](Rml::Event& _event)
		{
			m_programDragY = juceRmlUi::helper::getMousePos(_event).y;
		});

		juceRmlUi::EventListener::Add(digits, Rml::EventId::Drag, [this](Rml::Event& _event)
		{
			constexpr float kPxPerStep = 12.0f;
			const auto y = juceRmlUi::helper::getMousePos(_event).y;
			const auto steps = static_cast<int>((m_programDragY - y) / kPxPerStep);
			if (steps == 0)
				return;
			m_programDragY -= static_cast<float>(steps) * kPxPerStep;
			stepProgram(steps);
		});

		juceRmlUi::EventListener::Add(digits, Rml::EventId::Mousescroll, [this](Rml::Event& _event)
		{
			const auto delta = juceRmlUi::helper::getMouseWheelDelta(_event).y;
			if (delta == 0.0f)
				return;
			stepProgram(delta < 0.0f ? 1 : -1);
			_event.StopPropagation();
		});

		m_onDisplayProgramChanged.set(static_cast<Processor&>(getProcessor()).evDisplayProgramChanged, [this]
		{
			const juceRmlUi::RmlInterfaces::ScopedAccess access(*getRmlComponent());
			updateProgramModified();
		});
		updateProgramModified();
	}

	void Editor::stepProgram(const int _steps)
	{
		auto& proc = static_cast<Processor&>(getProcessor());
		const auto count = proc.getNumPrograms();
		if (proc.isProgramModified() || count <= 0)
			return;

		// a patch that is no factory preset starts at the first one
		const auto from = m_programTarget >= 0 ? m_programTarget : (proc.getDisplayProgramNumber() >= 0 ? proc.getCurrentProgram() : -1);
		const auto to = from < 0 ? 0 : std::clamp(from + _steps, 0, count - 1);
		if (to != from)
			m_programTarget = to;
	}

	void Editor::updateProgramModified()
	{
		const bool modified = static_cast<Processor&>(getProcessor()).isProgramModified();
		if (auto* mark = findChild("programModified", false))
			mark->SetClass("shown", modified);
		if (auto* digits = findChild("lcdSmall", false))
			digits->SetClass("programLocked", modified);
	}

	void Editor::initSkinConverterOptions(rmlPlugin::skinConverter::SkinConverterOptions& _skinConverterOptions)
	{
		jucePluginEditorLib::Editor::initSkinConverterOptions(_skinConverterOptions);

		_skinConverterOptions.idReplacements.insert({"ContainerPatchManager", "container-patchmanager"});
	}

	Editor::~Editor()
	{
		*m_alive = false;
		m_presetUi.reset();
		stopTimer();
	}

	void Editor::addButton(const std::string& _name, sxxLib::ButtonType _type)
	{
		const auto bt = findChild<juceRmlUi::ElemButton>(_name);

		juceRmlUi::EventListener::Add(bt, Rml::EventId::Mousedown, [this, _type](Rml::Event& _event)
		{
			toggleButton(_type, true);
		});

		juceRmlUi::EventListener::Add(bt, Rml::EventId::Mouseup, [this, _type](Rml::Event& _event)
		{
			toggleButton(_type, false);
		});
	}

	void Editor::toggleButton(sxxLib::ButtonType _type, bool _pressed)
	{
		m_controller.sendButton(_type, _pressed);

		// Front-panel edits don't trigger any MIDI from the SRV-330 firmware (manual
		// §2 — only EXP-pedal CC and MIDI-THRU bypass are transmitted). Schedule a
		// delayed pull of the edit buffer so any parameter changes the user makes via
		// UP/DOWN/EDIT/etc. eventually show up in the JUCE editor. Repeated button
		// presses within the delay window coalesce to a single refresh.
		m_controller.requestEditBufferDelayed();
	}
}
