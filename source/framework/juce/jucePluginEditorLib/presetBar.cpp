#include "presetBar.h"
#include "juceRmlUi/juceRmlComponent.h"

#include <algorithm>
#include <cmath>

#include "pluginEditor.h"
#include "pluginEditorState.h"
#include "pluginProcessor.h"

#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "juceRmlUi/rmlInplaceEditor.h"
#include "juceRmlUi/rmlMenu.h"

#include "synthLib/plugin.h"

#include "juce_gui_basics/juce_gui_basics.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/ComputedValues.h"
#include "RmlUi/Core/Input.h"
#include "RmlUi/Core/Elements/ElementFormControlInput.h"
#include "RmlUi/Core/StringUtilities.h"

namespace jucePluginEditorLib
{
	namespace
	{
		constexpr const char* g_configFavourites = "presetFavourites";
		constexpr const char* g_configRecent = "presetRecent";
		// 2: the zoom is one of the bar's steps. A scale saved before (any size a window was dragged to) is not kept.
		constexpr const char* g_configZoomVersion = "presetBarZoom";
		constexpr size_t g_recentMax = 10;
		constexpr float g_maxScreenHeight = 0.85f;

		void setText(Rml::Element* _element, const std::string& _text, std::string& _shown)
		{
			if (!_element || _text == _shown)
				return;
			_shown = _text;
			_element->SetInnerRML(Rml::StringUtilities::EncodeRml(_text));
			// the bar refreshes from a timer, not from an event: ask for the frame that shows it
			juceRmlUi::RmlComponent::requestUpdate(_element);
		}
	}

	bool PresetSource::captureState(std::vector<uint8_t>& _state)
	{
		_state.clear();
		return m_processor.getPlugin().getState(_state, synthLib::StateTypeGlobal);
	}

	void PresetSource::restoreState(const std::vector<uint8_t>& _state)
	{
		if (_state.empty())
			return;
		m_processor.getPlugin().setState(_state);
		// as after a project load: a controller that keeps its own copy of the sound (DigiSpace, CandyVerb) reads it
		// again, or undo, redo and A/B change the sound and leave the knobs where they were
		if (m_processor.hasController())
			m_processor.getController().onStateLoaded();
	}

	PresetBar::PresetBar(Editor& _editor, PresetSource& _source, Options _options)
		: m_editor(_editor), m_source(_source), m_options(std::move(_options))
	{
		if (auto* state = m_editor.getProcessor().getEditorState())
			state->setGuiScales(m_options.zoomSteps);

		auto* host = m_editor.findChild("presetBarHost", false);
		if (host)
			m_root = juceRmlUi::helper::createTemplate("presetbar", host);
		if (m_root)
			bind();

		for (auto* p : m_editor.getProcessor().getParameters())
			p->addListener(this);
		m_abTrimDb = {outputTrimDb(), outputTrimDb()};

		refresh();
		startTimer(200);
	}

	PresetBar::~PresetBar()
	{
		for (auto* p : m_editor.getProcessor().getParameters())
			p->removeListener(this);
		*m_alive = false;
		closePopups();
		m_repeat.stop();
		stopTimer();
	}

	void PresetBar::bind()
	{
		using juceRmlUi::EventListener;
		const auto find = [this](const char* _id) { return juceRmlUi::helper::findChild(m_root, _id, false); };
		const auto onClick = [&](const char* _id, std::function<void()> _action)
		{
			if (auto* e = find(_id))
				EventListener::AddClick(e, std::move(_action));
		};

		m_fold = find("pbFold");
		m_number = find("pbNumber");
		m_name = find("pbName");
		m_nameText = find("pbNameText");
		m_modified = find("pbModified");
		m_favourite = find("pbFavourite");
		m_a = find("pbA");
		m_b = find("pbB");
		m_zoom = find("pbZoom");
		m_out = find("pbOut");

		if (m_fold)
		{
			juceRmlUi::helper::setVisible(m_fold, static_cast<bool>(m_options.onFold));
			if (auto* sep = find("pbFoldSep"))
				juceRmlUi::helper::setVisible(sep, static_cast<bool>(m_options.onFold));
			EventListener::AddClick(m_fold, [this] { setFolded(!m_options.folded); });
			m_fold->SetClass("folded", m_options.folded);
		}

		onClick("pbPrev", [this] { step(-1); });
		onClick("pbNext", [this] { step(1); });
		if (m_name)
		{
			EventListener::Add(m_name, Rml::EventId::Click, [this](Rml::Event& _event)
			{
				// the rename field of Save sits inside the name: a click into it is not one on the name
				if (dynamic_cast<Rml::ElementFormControlInput*>(_event.GetTargetElement()))
					return;
				openQuickList(_event);
			});
			EventListener::Add(m_name, Rml::EventId::Mousescroll, [this](Rml::Event& _event)
			{
				const auto wheel = juceRmlUi::helper::getMouseWheelDelta(_event);
				if (wheel.y == 0.0f)
					return;
				_event.StopPropagation();
				step(wheel.y > 0.0f ? 1 : -1);
			});
		}
		if (m_favourite)
		{
			EventListener::AddClick(m_favourite, [this]
			{
				const auto current = m_source.getCurrent();
				if (!current)
					return;
				const auto info = m_source.getInfo(*current);
				setFavourite(info, !isFavourite(info));
				refresh();
			});
		}
		if (auto* browse = find("pbBrowse"))
		{
			EventListener::Add(browse, Rml::EventId::Click, [this](Rml::Event& _event)
			{
				if (m_options.onBrowse)
					m_options.onBrowse();
				else
					openFullList(_event);
			});
		}
		onClick("pbUndo", [this] { undo(); });
		onClick("pbRedo", [this] { redo(); });
		updateUndoButtons();
		onClick("pbA", [this] { selectAb(0); });
		onClick("pbB", [this] { selectAb(1); });
		onClick("pbSave", [this] { save(); });
		if (auto* more = find("pbMore"))
			EventListener::Add(more, Rml::EventId::Click, [this](Rml::Event& _event) { openMoreMenu(_event); });
		// Output trim: the framework's output gain, saved with the project, the same value as the slider in the
		// settings. Drag (right or up raises it, 10 px a dB), the wheel in half dB, double-click for 0 dB.
		if (m_out)
		{
			EventListener::Add(m_out, Rml::EventId::Mousedown, [this](Rml::Event& _event)
			{
				const auto pos = juceRmlUi::helper::getMousePos(_event);
				m_trimDragX = pos.x;
				m_trimDragY = pos.y;
				m_trimDragDb = outputTrimDb();
			});
			EventListener::Add(m_out, Rml::EventId::Drag, [this](Rml::Event& _event)
			{
				const auto pos = juceRmlUi::helper::getMousePos(_event);
				setOutputTrim(m_trimDragDb + ((pos.x - m_trimDragX) - (pos.y - m_trimDragY)) * 0.1f);
			});
			EventListener::Add(m_out, Rml::EventId::Mousescroll, [this](Rml::Event& _event)
			{
				const auto wheel = juceRmlUi::helper::getMouseWheelDelta(_event);
				if (wheel.y == 0.0f)
					return;
				_event.StopPropagation();
				setOutputTrim(outputTrimDb() + (wheel.y > 0.0f ? -0.5f : 0.5f));
			});
			EventListener::Add(m_out, Rml::EventId::Dblclick, [this](Rml::Event&) { setOutputTrim(0.0f); });
		}

		onClick("pbZoomOut", [this] { stepZoom(-1); });
		onClick("pbZoomIn", [this] { stepZoom(1); });
		if (m_zoom)
			EventListener::Add(m_zoom, Rml::EventId::Dblclick, [this](Rml::Event&)
			{
				if (auto* state = m_editor.getProcessor().getEditorState())
					state->setGuiScale(m_options.defaultZoom);
			});
	}

	int PresetBar::chooseZoom(Editor& _editor, const Options& _options)
	{
		auto& config = _editor.getProcessor().getConfig();
		const auto& steps = _options.zoomSteps;
		int zoom = _options.defaultZoom;
		if (config.getIntValue(g_configZoomVersion, 0) >= 2)
		{
			// the nearest step: a window dragged by its corner saves any size
			const auto saved = config.getDoubleValue("scale", _options.defaultZoom);
			zoom = *std::min_element(steps.begin(), steps.end(), [saved](const int _a, const int _b)
			{
				return std::abs(_a - saved) < std::abs(_b - saved);
			});
		}

		// never taller than about 85% of the screen: the largest step that fits
		const auto* state = _editor.getProcessor().getEditorState();
		const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
		if (state && display && state->getHeight() > 0)
		{
			const auto maxHeight = static_cast<float>(display->userArea.getHeight()) * g_maxScreenHeight;
			const auto heightAt = [state](const int _percent)
			{
				return static_cast<float>(state->getHeight()) * state->getRootScale() * static_cast<float>(_percent) / 100.0f;
			};
			while (zoom > steps.front() && heightAt(zoom) > maxHeight)
			{
				auto it = std::lower_bound(steps.begin(), steps.end(), zoom);
				if (it == steps.begin())
					break;
				zoom = *std::prev(it);
			}
		}
		return zoom;
	}

	void PresetBar::refresh()
	{
		// once, after the editor is up: the window opens at one of the bar's steps. Only once: a window being dragged by
		// its corner passes through any size, and snapping it back meanwhile would fight the drag.
		if (!m_zoomChecked && (m_editor.getProcessor().getConfig().getIntValue(g_configZoomVersion, 0) < 2
			|| std::find(m_options.zoomSteps.begin(), m_options.zoomSteps.end(),
				juce::roundToInt(m_editor.getProcessor().getConfig().getDoubleValue("scale", 100))) == m_options.zoomSteps.end()
			|| chooseZoom(m_editor, m_options) != juce::roundToInt(m_editor.getProcessor().getConfig().getDoubleValue("scale", 100))))
		{
			const auto zoom = chooseZoom(m_editor, m_options);
			m_editor.getProcessor().getConfig().setValue(g_configZoomVersion, 2);
			if (auto* state = m_editor.getProcessor().getEditorState())
				state->setGuiScale(zoom);
		}
		m_zoomChecked = true;

		const auto current = m_source.getCurrent();
		const auto info = current ? m_source.getInfo(*current) : PresetSource::Info{};
		if (current && !m_pendingTags.first.empty() && info.user && info.name == m_pendingTags.first)
		{
			setTags(info.key, m_pendingTags.second);
			m_pendingTags = {};
		}
		if (current && info.key != m_lastKey)
		{
			m_lastKey = info.key;
			noteRecent(info.key);
		}

		setText(m_number, info.number, m_shownNumber);

		// A skin may show the preset on its front panel too (Triplex: the display's program line and name)
		if (auto* root = m_editor.getRmlRootElement())
		{
			auto number = current && !info.number.empty() ? info.number : std::string("---");
			if (number.size() < 3 && std::all_of(number.begin(), number.end(), [](const char _c) { return _c >= '0' && _c <= '9'; }))
				number.insert(0, 3 - number.size(), '0');
			setText(root->GetElementById("panelPresetNumber"), number, m_shownPanelNumber);
			// the same as LED digits, without leading zeros (the D-330's display)
			auto digits = number;
			while (digits.size() > 1 && digits[0] == '0')
				digits.erase(0, 1);
			setText(root->GetElementById("panelPresetDigits"), digits, m_shownPanelDigits);
			setText(root->GetElementById("panelPresetName"), current ? info.name : std::string("(not a preset)"), m_shownPanelName);
			if (auto* screen = root->GetElementById("panelScreen"))
				screen->SetClass("noPreset", !current);
		}
		setText(m_nameText, current ? info.name : std::string("(not a preset)"), m_shownName);
		if (m_name)
			m_name->SetClass("user", info.user);

		// a skin may fold on its own (Triplex: a click on the open page tab): the button follows the body
		if (m_options.onFold)
		{
			if (const auto* root = m_editor.getRmlRootElement())
			{
				const bool folded = root->IsClassSet("folded");
				if (folded != m_options.folded)
				{
					m_options.folded = folded;
					if (m_fold)
						m_fold->SetClass("folded", folded);
				}
			}
		}

		const int modified = current && m_source.isModified() ? 1 : 0;
		if (m_modified && modified != m_shownModified)
		{
			m_shownModified = modified;
			m_modified->SetInnerRML(modified ? "*" : "");
		}

		const int favourite = current && isFavourite(info) ? 1 : 0;
		if (m_favourite && favourite != m_shownFavourite)
		{
			m_shownFavourite = favourite;
			m_favourite->SetClass("on", favourite != 0);
		}

		if (m_abSlot != m_shownAb)
		{
			m_shownAb = m_abSlot;
			if (m_a)
				m_a->SetClass("on", m_abSlot == 0);
			if (m_b)
				m_b->SetClass("on", m_abSlot == 1);
		}

		if (m_out)
		{
			const auto db = outputTrimDb();
			setText(m_out, std::abs(db) < 0.05f ? std::string(m_outOneDecimal ? "0.0 dB" : "0 dB") : juce::String(db, 1).toStdString() + " dB", m_shownOut);
		}

		const auto zoom = juce::roundToInt(m_editor.getProcessor().getConfig().getDoubleValue("scale", 100));
		setText(m_zoom, std::to_string(zoom) + "%", m_shownZoom);
	}

	void PresetBar::step(const int _direction)
	{
		const auto count = m_source.getCount();
		if (!count || !_direction)
			return;

		std::vector<size_t> all;
		const auto* list = &m_browseList;
		if (m_browseList.empty())
		{
			all.resize(count);
			for (size_t i = 0; i < count; ++i)
				all[i] = i;
			list = &all;
		}

		const auto current = m_source.getCurrent();
		const auto it = current ? std::find(list->begin(), list->end(), *current) : list->end();
		size_t pos;
		if (it == list->end())
			pos = _direction > 0 ? 0 : list->size() - 1;
		else
		{
			const auto n = static_cast<long>(list->size());
			pos = static_cast<size_t>(((static_cast<long>(it - list->begin()) + _direction) % n + n) % n);
		}
		m_source.select((*list)[pos]);
		refresh();
	}

	bool PresetBar::isFavourite(const PresetSource::Info& _info) const
	{
		if (_info.key.empty())
			return false;
		const auto list = readList(g_configFavourites);
		return std::find(list.begin(), list.end(), _info.key) != list.end();
	}

	void PresetBar::setFavourite(const PresetSource::Info& _info, const bool _favourite)
	{
		if (_info.key.empty())
			return;
		auto list = readList(g_configFavourites);
		list.erase(std::remove(list.begin(), list.end(), _info.key), list.end());
		if (_favourite)
			list.push_back(_info.key);
		writeList(g_configFavourites, list);
	}

	std::vector<std::string> PresetBar::getRecentKeys() const
	{
		return readList(g_configRecent);
	}

	void PresetBar::noteRecent(const std::string& _key)
	{
		if (_key.empty())
			return;
		auto list = readList(g_configRecent);
		list.erase(std::remove(list.begin(), list.end(), _key), list.end());
		list.insert(list.begin(), _key);
		if (list.size() > g_recentMax)
			list.resize(g_recentMax);
		writeList(g_configRecent, list);
	}

	std::vector<std::string> PresetBar::readList(const char* _configKey) const
	{
		std::vector<std::string> result;
		juce::StringArray lines;
		lines.addLines(m_editor.getProcessor().getConfig().getValue(_configKey));
		for (const auto& line : lines)
			if (line.isNotEmpty())
				result.push_back(line.toStdString());
		return result;
	}

	void PresetBar::writeList(const char* _configKey, const std::vector<std::string>& _list) const
	{
		juce::StringArray lines;
		for (const auto& s : _list)
			lines.add(s);
		auto& config = m_editor.getProcessor().getConfig();
		config.setValue(_configKey, lines.joinIntoString("\n"));
		config.saveIfNeeded();
	}

	void PresetBar::Repeat::start(const int _direction)
	{
		m_direction = _direction;
		m_bar.step(_direction);
		startTimer(450); // the first repeat after a pause, then faster
	}

	void PresetBar::Repeat::timerCallback()
	{
		if (!m_direction)
		{
			stopTimer();
			return;
		}
		m_bar.step(m_direction);
		startTimer(140);
	}

	void PresetBar::addStepButton(Rml::Element* _button, const int _direction)
	{
		if (!_button)
			return;
		using juceRmlUi::EventListener;
		EventListener::Add(_button, Rml::EventId::Mousedown, [this, _direction](Rml::Event& _event)
		{
			if (juceRmlUi::helper::isContextMenu(_event))
				return;
			_event.StopPropagation();
			m_repeat.start(_direction);
		});
		EventListener::Add(_button, Rml::EventId::Mouseup, [this](Rml::Event&) { m_repeat.stop(); });
		EventListener::Add(_button, Rml::EventId::Mouseout, [this](Rml::Event&) { m_repeat.stop(); });
	}

	void PresetBar::addWheelStep(Rml::Element* _element)
	{
		if (!_element)
			return;
		juceRmlUi::EventListener::Add(_element, Rml::EventId::Mousescroll, [this](Rml::Event& _event)
		{
			const auto wheel = juceRmlUi::helper::getMouseWheelDelta(_event);
			if (wheel.y == 0.0f)
				return;
			_event.StopPropagation();
			step(wheel.y > 0.0f ? 1 : -1);
		});
	}

	void PresetBar::setFolded(const bool _folded)
	{
		if (!m_options.onFold || _folded == m_options.folded)
			return;
		m_options.folded = _folded;
		if (m_fold)
			m_fold->SetClass("folded", _folded);
		m_options.onFold(_folded);
	}

	Rml::Element* PresetBar::createPopup(const std::string& _class)
	{
		auto* doc = m_root ? m_root->GetOwnerDocument() : nullptr;
		if (!doc)
			return nullptr;
		auto e = doc->CreateElement("div");
		e->SetClassNames(_class);
		auto* popup = doc->AppendChild(std::move(e));
		setPopupFont(popup);
		return popup;
	}

	void PresetBar::setPopupFont(Rml::Element* _popup) const
	{
		// the bar's own size, which the skin chose: the popups sit in the document, outside the bar
		if (_popup && m_root)
			_popup->SetProperty("font-size", std::to_string(m_root->GetComputedValues().font_size()) + "px");
	}

	void PresetBar::closePopupsLater()
	{
		// after the event that asks for it: removing the popup while one of its elements handles an event would
		// destroy that element under the event
		juce::MessageManager::callAsync([this, alive = m_alive]
		{
			if (*alive)
				closePopups();
		});
	}

	void PresetBar::closePopups()
	{
		m_quickItems.clear();
		m_quickHighlight = -1;
		for (auto** e : {&m_quick, &m_saveBox, &m_saveShade})
		{
			if (*e && (*e)->GetParentNode())
				(*e)->GetParentNode()->RemoveChild(*e);
			*e = nullptr;
		}
		m_quickList = nullptr;
		m_saveTagBox = nullptr;
	}

	void PresetBar::openQuickList(Rml::Event& _event)
	{
		_event.StopPropagation();
		if (m_quick)
		{
			closePopups();
			return;
		}
		closePopups();
		m_quick = createPopup("pbq");
		if (!m_quick || !m_name)
			return;

		// under the preset name
		const auto pos = m_name->GetAbsoluteOffset(Rml::BoxArea::Border);
		m_quick->SetProperty("left", std::to_string(pos.x) + "px");
		m_quick->SetProperty("top", std::to_string(pos.y + m_name->GetBox().GetSize(Rml::BoxArea::Border).y + 2.0f) + "px");

		auto* doc = m_quick->GetOwnerDocument();
		auto input = doc->CreateElement("input");
		input->SetAttribute("type", "text");
		input->SetClassNames("pbq-search");
		auto* search = m_quick->AppendChild(std::move(input));

		auto list = doc->CreateElement("div");
		list->SetClassNames("pbq-list");
		m_quickList = m_quick->AppendChild(std::move(list));

		using juceRmlUi::EventListener;
		auto foot = doc->CreateElement("div");
		foot->SetClassNames("pbq-foot");
		auto* footer = m_quick->AppendChild(std::move(foot));
		const auto addButton = [&](const std::string& _text, std::function<void()> _action)
		{
			auto b = doc->CreateElement("div");
			b->SetClassNames("pbr-btn");
			b->SetInnerRML(Rml::StringUtilities::EncodeRml(_text));
			juceRmlUi::EventListener::AddClick(footer->AppendChild(std::move(b)), std::move(_action));
		};
		if (m_options.onBrowse)
		{
			addButton("Open browser", [this]
			{
				closePopupsLater();
				m_options.onBrowse();
			});
		}
		else
		{
			// the whole list as a menu, by category: what the grid button opens without a browser
			auto b = doc->CreateElement("div");
			b->SetClassNames("pbr-btn");
			b->SetInnerRML("All presets");
			EventListener::Add(footer->AppendChild(std::move(b)), Rml::EventId::Click, [this](Rml::Event& _e)
			{
				openFullList(_e);
				closePopupsLater();
			});
		}
		if (m_source.canSave())
		{
			addButton("Save...", [this]
			{
				closePopupsLater();
				juce::MessageManager::callAsync([this, alive = m_alive] { if (*alive) openSaveDialog(); });
			});
		}

		EventListener::Add(search, Rml::EventId::Change, [this, search](Rml::Event&)
		{
			if (auto* in = dynamic_cast<Rml::ElementFormControlInput*>(search))
				fillQuickList(in->GetValue());
		});
		EventListener::Add(search, Rml::EventId::Keydown, [this](Rml::Event& _e)
		{
			const auto key = juceRmlUi::helper::getKeyIdentifier(_e);
			if (key == Rml::Input::KI_ESCAPE)
				closePopupsLater();
			else if ((key == Rml::Input::KI_DOWN || key == Rml::Input::KI_UP) && !m_quickItems.empty())
			{
				if (m_quickHighlight >= 0)
					m_quickItems[static_cast<size_t>(m_quickHighlight)].first->SetClass("hl", false);
				const auto n = static_cast<int>(m_quickItems.size());
				m_quickHighlight = ((m_quickHighlight + (key == Rml::Input::KI_DOWN ? 1 : -1)) % n + n) % n;
				auto* item = m_quickItems[static_cast<size_t>(m_quickHighlight)].first;
				item->SetClass("hl", true);
				item->ScrollIntoView(false);
			}
			else if (key == Rml::Input::KI_RETURN && !m_quickItems.empty())
				selectFromPopup(m_quickItems[static_cast<size_t>(std::max(0, m_quickHighlight))].second);
			else
				return;
			_e.StopPropagation();
		});

		// a click anywhere else closes it
		EventListener::Add(doc, Rml::EventId::Mousedown, [this](Rml::Event& _e)
		{
			if (!m_quick)
				return;
			for (auto* e = _e.GetTargetElement(); e; e = e->GetParentNode())
				if (e == m_quick || e == m_name)
					return;
			closePopups();
		});

		fillQuickList({});
		search->Focus();
	}

	void PresetBar::selectFromPopup(const size_t _index)
	{
		closePopupsLater();
		m_source.select(_index);
		refresh();
	}

	void PresetBar::fillQuickList(const std::string& _search)
	{
		if (!m_quickList)
			return;
		while (m_quickList->GetNumChildren() > 0)
			m_quickList->RemoveChild(m_quickList->GetChild(0));
		m_quickItems.clear();
		m_quickHighlight = -1;

		const auto count = m_source.getCount();
		const auto current = m_source.getCurrent();
		std::vector<PresetSource::Info> infos(count);
		for (size_t i = 0; i < count; ++i)
			infos[i] = m_source.getInfo(i);

		auto* doc = m_quickList->GetOwnerDocument();
		const auto add = [&](const std::string& _class, const std::string& _text) -> Rml::Element*
		{
			auto e = doc->CreateElement("div");
			e->SetClassNames(_class);
			if (!_text.empty())
				e->SetInnerRML(Rml::StringUtilities::EncodeRml(_text));
			return m_quickList->AppendChild(std::move(e));
		};
		const auto addPreset = [&](const size_t _i)
		{
			auto* item = add(current && *current == _i ? "pbq-item cur" : "pbq-item", {});
			const auto& info = infos[_i];
			auto n = doc->CreateElement("span");
			n->SetClassNames("pbq-name");
			n->SetInnerRML(Rml::StringUtilities::EncodeRml(info.number.empty() ? info.name : info.number + "  " + info.name));
			item->AppendChild(std::move(n));
			auto c = doc->CreateElement("span");
			c->SetClassNames("pbq-cat");
			c->SetInnerRML(Rml::StringUtilities::EncodeRml(current && *current == _i ? std::string("loaded") : info.category));
			item->AppendChild(std::move(c));
			juceRmlUi::EventListener::AddClick(item, [this, _i] { selectFromPopup(_i); });
			m_quickItems.emplace_back(item, _i);
		};

		std::string needle = _search;
		std::transform(needle.begin(), needle.end(), needle.begin(), [](const unsigned char _c) { return static_cast<char>(std::tolower(_c)); });
		if (!needle.empty())
		{
			size_t shown = 0;
			for (size_t i = 0; i < count && shown < 60; ++i)
			{
				auto name = infos[i].name;
				std::transform(name.begin(), name.end(), name.begin(), [](const unsigned char _c) { return static_cast<char>(std::tolower(_c)); });
				if (name.find(needle) == std::string::npos)
					continue;
				addPreset(i);
				++shown;
			}
			if (!shown)
				add("pbq-empty", "Nothing matches");
			return;
		}

		const auto indexOf = [&infos](const std::string& _key) -> std::optional<size_t>
		{
			for (size_t i = 0; i < infos.size(); ++i)
				if (infos[i].key == _key)
					return i;
			return {};
		};
		const auto section = [&](const std::string& _title, const std::vector<size_t>& _items, const std::string& _empty)
		{
			add("pbq-sec", _title);
			if (_items.empty())
				add("pbq-empty", _empty);
			for (const auto i : _items)
				addPreset(i);
		};
		std::vector<size_t> recent, favourites, user;
		for (const auto& key : getRecentKeys())
			if (const auto i = indexOf(key))
				recent.push_back(*i);
		for (const auto& key : readList(g_configFavourites))
			if (const auto i = indexOf(key))
				favourites.push_back(*i);
		for (size_t i = 0; i < count; ++i)
			if (infos[i].user)
				user.push_back(i);
		section("RECENT", recent, "Nothing loaded yet");
		section("FAVOURITES", favourites, "Star a preset and it shows here.");
		section("YOUR PRESETS", user, "None yet. Save makes one.");
	}

	std::vector<std::string> PresetBar::getTags(const PresetSource::Info& _info) const
	{
		std::vector<std::string> tags = _info.tags;
		for (const auto& line : readList("presetTags"))
		{
			const auto tab = line.find('\t');
			if (tab == std::string::npos || line.substr(0, tab) != _info.key)
				continue;
			juce::StringArray list;
			list.addTokens(line.substr(tab + 1), ",", "");
			for (const auto& t : list)
				if (t.isNotEmpty() && std::find(tags.begin(), tags.end(), t.toStdString()) == tags.end())
					tags.push_back(t.toStdString());
		}
		return tags;
	}

	void PresetBar::setTags(const std::string& _key, const std::vector<std::string>& _tags)
	{
		auto lines = readList("presetTags");
		lines.erase(std::remove_if(lines.begin(), lines.end(), [&](const std::string& _l)
		{
			return _l.substr(0, _l.find('\t')) == _key;
		}), lines.end());
		if (!_tags.empty())
		{
			juce::StringArray list;
			for (const auto& t : _tags)
				list.add(t);
			lines.push_back(_key + "\t" + list.joinIntoString(",").toStdString());
		}
		writeList("presetTags", lines);
	}

	std::vector<std::string> PresetBar::getAllTags() const
	{
		std::vector<std::string> all;
		const auto addTag = [&all](const std::string& _t)
		{
			if (!_t.empty() && std::find(all.begin(), all.end(), _t) == all.end())
				all.push_back(_t);
		};
		for (const auto& line : readList("presetTags"))
		{
			const auto tab = line.find('\t');
			if (tab == std::string::npos)
				continue;
			juce::StringArray list;
			list.addTokens(line.substr(tab + 1), ",", "");
			for (const auto& t : list)
				addTag(t.toStdString());
		}
		const auto count = m_source.getCount();
		for (size_t i = 0; i < count; ++i)
			for (const auto& t : m_source.getInfo(i).tags)
				addTag(t);
		for (const auto* t : {"vocals", "drums", "guitar", "bright", "dark", "short", "long"})
			addTag(t);
		return all;
	}

	void PresetBar::buildSaveTags()
	{
		auto* tagBox = m_saveTagBox;
		if (!tagBox)
			return;
		auto* doc = tagBox->GetOwnerDocument();
		while (tagBox->GetNumChildren() > 0)
			tagBox->RemoveChild(tagBox->GetChild(0));
		auto all = getAllTags();
		for (const auto& t : m_saveTags)
			if (std::find(all.begin(), all.end(), t) == all.end())
				all.push_back(t);
		for (const auto& t : all)
		{
			auto e = doc->CreateElement("div");
			const bool on = std::find(m_saveTags.begin(), m_saveTags.end(), t) != m_saveTags.end();
			e->SetClassNames(on ? "pbs-tag on" : "pbs-tag");
			e->SetInnerRML(Rml::StringUtilities::EncodeRml(t));
			auto* chip = tagBox->AppendChild(std::move(e));
			juceRmlUi::EventListener::AddClick(chip, [this, t, chip]
			{
				const auto it = std::find(m_saveTags.begin(), m_saveTags.end(), t);
				const bool add = it == m_saveTags.end();
				if (add)
					m_saveTags.push_back(t);
				else
					m_saveTags.erase(it);
				chip->SetClass("on", add);
			});
		}
		auto in = doc->CreateElement("input");
		in->SetClassNames("pbs-newtag");
		in->SetAttribute("type", "text");
		in->SetAttribute("maxlength", 20);
		auto* newTag = tagBox->AppendChild(std::move(in));
		juceRmlUi::EventListener::Add(newTag, Rml::EventId::Keydown, [this, newTag](Rml::Event& _e)
		{
			if (juceRmlUi::helper::getKeyIdentifier(_e) != Rml::Input::KI_RETURN)
				return;
			_e.StopPropagation();
			auto* field = dynamic_cast<Rml::ElementFormControlInput*>(newTag);
			const auto text = field ? juce::String(field->GetValue()).trim().toLowerCase().toStdString() : std::string();
			if (!text.empty() && std::find(m_saveTags.begin(), m_saveTags.end(), text) == m_saveTags.end())
				m_saveTags.push_back(text);
			// rebuilt after this event: the field that sent it must not be removed under it
			juce::MessageManager::callAsync([this, alive = m_alive]
			{
				if (*alive && m_saveTagBox)
					buildSaveTags();
			});
		});
	}

	void PresetBar::openSaveDialog()
	{
		if (!m_source.canSave())
			return;
		closePopups();
		const auto current = m_source.getCurrent();
		const auto info = current ? m_source.getInfo(*current) : PresetSource::Info{};
		m_saveTags = current ? getTags(info) : std::vector<std::string>{};

		m_saveShade = createPopup("pbs-shade");
		m_saveBox = createPopup("pbs");
		if (!m_saveBox)
			return;
		auto* doc = m_saveBox->GetOwnerDocument();

		// centred in the window
		const auto docSize = doc->GetBox().GetSize(Rml::BoxArea::Border);
		const auto em = m_root ? m_root->GetComputedValues().font_size() : 14.0f;
		m_saveBox->SetProperty("left", std::to_string(std::max(0.0f, (docSize.x - 28.2f * em) * 0.5f)) + "px");
		m_saveBox->SetProperty("top", std::to_string(std::max(0.0f, (docSize.y - 20.0f * em) * 0.4f)) + "px");

		const auto add = [&](Rml::Element* _parent, const char* _tag, const std::string& _class, const std::string& _text = {})
		{
			auto e = doc->CreateElement(_tag);
			e->SetClassNames(_class);
			if (!_text.empty())
				e->SetInnerRML(Rml::StringUtilities::EncodeRml(_text));
			return _parent->AppendChild(std::move(e));
		};

		add(m_saveBox, "div", "pbs-title", "SAVE PRESET");
		add(m_saveBox, "div", "pbs-label", "Name");
		auto* name = add(m_saveBox, "input", "pbs-name");
		name->SetAttribute("type", "text");
		name->SetAttribute("maxlength", 32);
		const auto initial = info.user ? info.name : (current ? info.name + " 2" : std::string("My preset"));
		if (auto* in = dynamic_cast<Rml::ElementFormControlInput*>(name))
			in->SetValue(initial);

		add(m_saveBox, "div", "pbs-label", "Tags (click to add)");
		m_saveTagBox = add(m_saveBox, "div", "pbs-tags");
		buildSaveTags();

		add(m_saveBox, "div", "pbs-note", "Saved with the plug-in, so every song can use it. Factory presets are never overwritten.");
		auto* buttons = add(m_saveBox, "div", "pbs-buttons");
		const auto getName = [name]
		{
			auto* in = dynamic_cast<Rml::ElementFormControlInput*>(name);
			return in ? juce::String(in->GetValue()).trim().toStdString() : std::string();
		};
		const auto doSave = [this, getName](const std::optional<size_t> _replace)
		{
			const auto n = getName();
			if (n.empty())
				return;
			const auto tags = m_saveTags;
			const auto saved = m_source.save(n, tags, _replace);
			// the tags go with the key the preset will have; the processor's and the DB's keys are known once saved
			if (saved)
				setTags(m_source.getInfo(*saved).key, tags);
			else
				m_pendingTags = {n, tags}; // stored asynchronously (PatchDB): tagged once it shows up, see refresh()
			closePopupsLater();
			refresh();
		};
		auto* cancel = add(buttons, "div", "pbr-btn", "Cancel");
		juceRmlUi::EventListener::AddClick(cancel, [this] { closePopupsLater(); });
		if (info.user && current)
		{
			auto* replace = add(buttons, "div", "pbr-btn", "Replace " + info.name);
			juceRmlUi::EventListener::AddClick(replace, [doSave, current] { doSave(current); });
		}
		auto* saveNew = add(buttons, "div", "pbr-btn pbr-pri", "Save as new");
		juceRmlUi::EventListener::AddClick(saveNew, [doSave] { doSave(std::nullopt); });

		juceRmlUi::EventListener::Add(name, Rml::EventId::Keydown, [this, doSave](Rml::Event& _e)
		{
			const auto key = juceRmlUi::helper::getKeyIdentifier(_e);
			if (key == Rml::Input::KI_RETURN)
				doSave(std::nullopt);
			else if (key == Rml::Input::KI_ESCAPE)
				closePopupsLater();
			else
				return;
			_e.StopPropagation();
		});
		name->Focus();
	}

	void PresetBar::openFullList(Rml::Event& _event)
	{
		// One submenu per category, in list order: the grid button of a product without a browser
		const auto count = m_source.getCount();
		const auto current = m_source.getCurrent();

		juceRmlUi::Menu menu;
		std::shared_ptr<juceRmlUi::Menu> sub;
		std::string category;
		bool subChecked = false;
		const auto flush = [&]
		{
			if (sub)
				menu.addSubMenu(category.empty() ? std::string("Presets") : category, sub, subChecked);
			sub.reset();
			subChecked = false;
		};
		for (size_t i = 0; i < count; ++i)
		{
			const auto info = m_source.getInfo(i);
			const auto group = info.user ? std::string("Your presets") : info.category;
			if (!sub || group != category)
			{
				flush();
				sub = std::make_shared<juceRmlUi::Menu>();
				category = group;
			}
			const bool checked = current && *current == i;
			subChecked = subChecked || checked;
			auto label = info.number.empty() ? info.name : info.number + "  " + info.name;
			sub->addEntry(label, checked, [this, i] { m_source.select(i); refresh(); });
		}
		flush();
		_event.StopPropagation();
		menu.runModal(_event);
	}

	void PresetBar::openMoreMenu(Rml::Event& _event)
	{
		const auto current = m_source.getCurrent();
		const bool user = current && m_source.getInfo(*current).user;

		juceRmlUi::Menu menu;
		if (m_source.canSave())
			menu.addEntry("Save...", [this] { save(); });

		addDeleteEntry(menu);
		menu.addSeparator();
		menu.addEntry("Copy " + std::string(m_abSlot == 0 ? "A to B" : "B to A"), [this] { copyAbToOther(); });
		menu.addSeparator();
		menu.addEntry("Default size (" + std::to_string(m_options.defaultZoom) + "%)", [this]
		{
			if (auto* state = m_editor.getProcessor().getEditorState())
				state->setGuiScale(m_options.defaultZoom);
		});
		if (m_extendMore)
			m_extendMore(menu);
		_event.StopPropagation();
		menu.runModal(_event);
	}

	void PresetBar::timerCallback()
	{
		refresh();
		updateUndo();
		updateLevelMatch();
	}

	void PresetBar::parameterValueChanged(int, float)
	{
		// any thread: only the time, the timer does the rest
		m_lastParamChange.store(juce::jmax(1u, juce::Time::getMillisecondCounter()), std::memory_order_relaxed);
	}

	void PresetBar::updateUndo()
	{
		const auto now = juce::Time::getMillisecondCounter();
		if (m_undoCurrent.empty())
		{
			m_source.captureState(m_undoCurrent);
			return;
		}
		const auto t = m_lastParamChange.load(std::memory_order_relaxed);
		if (m_undoRestoring && now - m_undoRestoring > 2000)
			m_undoRestoring = 0;
		if (t == 0 || now - t < 500)
			return;
		m_lastParamChange.store(0, std::memory_order_relaxed);

		std::vector<uint8_t> state;
		if (!m_source.captureState(state) || state == m_undoCurrent)
			return;
		if (m_undoRestoring)
		{
			// the undo's own change settling: what is now there is the current step
			m_undoRestoring = 0;
			m_undoCurrent = std::move(state);
			return;
		}
		m_undo.push_back(std::move(m_undoCurrent));
		while (m_undo.size() > 50)
			m_undo.pop_front();
		m_redo.clear();
		m_undoCurrent = std::move(state);
		updateUndoButtons();
	}

	void PresetBar::updateUndoButtons()
	{
		if (!m_root)
			return;
		if (auto* e = juceRmlUi::helper::findChild(m_root, "pbUndo", false))
			e->SetClass("disabled", m_undo.empty());
		if (auto* e = juceRmlUi::helper::findChild(m_root, "pbRedo", false))
			e->SetClass("disabled", m_redo.empty());
	}

	void PresetBar::addDeleteEntry(juceRmlUi::Menu& menu)
	{
		const auto current = m_source.getCurrent();
		const bool user = current && m_source.getInfo(*current).user;
		if (user)
		{
			// asks twice: the submenu holds the one entry that deletes
			juceRmlUi::Menu remove;
			const auto name = m_source.getInfo(*current).name;
			remove.addEntry("Delete \"" + name + "\" for good", [this, index = *current]
			{
				m_source.remove(index);
				refresh();
			});
			menu.addSubMenu("Delete preset", std::move(remove));
		}
		else
		{
			menu.addEntry("Delete preset (only your own)", false, false, {});
		}
	}

	void PresetBar::duplicateCurrent()
	{
		const auto current = m_source.getCurrent();
		const auto name = current ? m_source.getInfo(*current).name : std::string("Preset");
		const auto tags = current ? getTags(m_source.getInfo(*current)) : std::vector<std::string>{};
		if (const auto index = m_source.save(name + " copy", tags, std::nullopt))
			setTags(m_source.getInfo(*index).key, tags);
		refresh();
	}

	void PresetBar::undo()
	{
		updateUndo();
		if (m_undo.empty())
			return;
		m_redo.push_back(std::move(m_undoCurrent));
		m_undoCurrent = std::move(m_undo.back());
		m_undo.pop_back();
		m_undoRestoring = juce::jmax(1u, juce::Time::getMillisecondCounter());
		m_source.restoreState(m_undoCurrent);
		refresh();
		updateUndoButtons();
	}

	void PresetBar::redo()
	{
		if (m_redo.empty())
			return;
		m_undo.push_back(std::move(m_undoCurrent));
		m_undoCurrent = std::move(m_redo.back());
		m_redo.pop_back();
		m_undoRestoring = juce::jmax(1u, juce::Time::getMillisecondCounter());
		m_source.restoreState(m_undoCurrent);
		refresh();
		updateUndoButtons();
	}

	void PresetBar::copyAbToOther()
	{
		m_source.captureState(m_abOther);
		m_abTrimDb[1 - m_abSlot] = m_abTrimDb[m_abSlot];
	}

	void PresetBar::levelMatch()
	{
		if (m_match.step != 0)
			return;
		m_match = {};
		m_match.step = 1;
		m_match.firstSlot = m_abSlot;
		m_match.since = juce::Time::getMillisecondCounter();
		float peak, rms;
		m_editor.getProcessor().getOutputLevels().getLevel(0, peak, rms);	// starts the measurement
	}

	void PresetBar::updateLevelMatch()
	{
		if (m_match.step == 0)
			return;
		const auto now = juce::Time::getMillisecondCounter();
		if (now - m_match.since < 1200)
			return;
		auto& levels = m_editor.getProcessor().getOutputLevels();
		float sum = 0.0f;
		const auto channels = juce::jmax(1u, juce::jmin(2u, levels.getChannelCount()));
		for (uint32_t c = 0; c < channels; ++c)
		{
			float peak = 0.0f, rms = 0.0f;
			levels.getLevel(c, peak, rms);
			sum += rms;
		}
		// the level before the slot's own trim
		const auto gain = m_editor.getProcessor().getOutputGain();
		const auto raw = gain > 0.0f ? sum / static_cast<float>(channels) / gain : 0.0f;
		m_match.rms[static_cast<size_t>(m_abSlot)] = raw;
		if (m_match.step == 1)
		{
			m_match.step = 2;
			m_match.since = now;
			selectAb(1 - m_abSlot);
			return;
		}
		m_match.step = 0;
		levels.stop();
		const auto a = m_match.rms[0], b = m_match.rms[1];
		if (a > 1e-5f && b > 1e-5f)
		{
			// the louder one comes down to the quieter one
			const auto diff = 20.0f * std::log10(a / b);
			// equally loud: trim A + level A (dB) = trim B + level B (dB)
			if (diff > 0.0f)
				m_abTrimDb[0] = std::clamp(m_abTrimDb[1] - diff, -24.0f, 24.0f);
			else
				m_abTrimDb[1] = std::clamp(m_abTrimDb[0] + diff, -24.0f, 24.0f);
		}
		selectAb(m_match.firstSlot);
	}

	void PresetBar::selectAb(const int _slot)
	{
		if (_slot == m_abSlot)
			return;
		std::vector<uint8_t> now;
		if (!m_source.captureState(now))
			return;
		// the first time B holds what A holds: a copy to edit
		if (m_abOther.empty())
			m_abOther = now;
		else
			m_source.restoreState(m_abOther);
		m_abOther = std::move(now);
		// each slot keeps its own OUT trim (level-match sets them)
		m_abTrimDb[static_cast<size_t>(m_abSlot)] = outputTrimDb();
		m_abSlot = _slot;
		setOutputTrim(m_abTrimDb[static_cast<size_t>(m_abSlot)]);
		refresh();
	}

	float PresetBar::outputTrimDb() const
	{
		const auto gain = m_editor.getProcessor().getOutputGain();
		return gain > 0.0f ? 20.0f * std::log10(gain) : -24.0f;
	}

	void PresetBar::setOutputTrim(float _db)
	{
		_db = std::clamp(std::round(_db * 2.0f) / 2.0f, -24.0f, 24.0f); // the settings slider's range, in half dB steps
		m_editor.getProcessor().setOutputGain(_db == 0.0f ? 1.0f : std::pow(10.0f, _db / 20.0f)); // 0 dB is exactly unity
		refresh();
	}

	void PresetBar::stepZoom(const int _direction)
	{
		if (auto* state = m_editor.getProcessor().getEditorState())
			state->zoomGui(_direction);
		refresh();
	}
}
