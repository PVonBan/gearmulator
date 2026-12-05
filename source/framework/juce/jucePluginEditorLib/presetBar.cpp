#include "presetBar.h"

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
		}
	}

	bool PresetSource::captureState(std::vector<uint8_t>& _state)
	{
		_state.clear();
		return m_processor.getPlugin().getState(_state, synthLib::StateTypeGlobal);
	}

	void PresetSource::restoreState(const std::vector<uint8_t>& _state)
	{
		if (!_state.empty())
			m_processor.getPlugin().setState(_state);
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

		refresh();
		startTimer(200);
	}

	PresetBar::~PresetBar()
	{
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
		onClick("pbA", [this] { selectAb(0); });
		onClick("pbB", [this] { selectAb(1); });
		onClick("pbSave", [this] { save(); });
		if (auto* more = find("pbMore"))
			EventListener::Add(more, Rml::EventId::Click, [this](Rml::Event& _event) { openMoreMenu(_event); });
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
		if (current && info.key != m_lastKey)
		{
			m_lastKey = info.key;
			noteRecent(info.key);
		}

		setText(m_number, info.number, m_shownNumber);
		setText(m_nameText, current ? info.name : std::string("(not a preset)"), m_shownName);
		if (m_name)
			m_name->SetClass("user", info.user);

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

	void PresetBar::setFolded(const bool _folded)
	{
		if (!m_options.onFold || _folded == m_options.folded)
			return;
		m_options.folded = _folded;
		if (m_fold)
			m_fold->SetClass("folded", _folded);
		m_options.onFold(_folded);
	}

	void PresetBar::openQuickList(Rml::Event& _event)
	{
		// Recent, favourites, the user's own, then the browser and Save (board C). The search field comes with the
		// quick list's own popup.
		const auto count = m_source.getCount();
		const auto current = m_source.getCurrent();

		std::vector<PresetSource::Info> infos(count);
		for (size_t i = 0; i < count; ++i)
			infos[i] = m_source.getInfo(i);
		const auto indexOf = [&infos](const std::string& _key) -> std::optional<size_t>
		{
			for (size_t i = 0; i < infos.size(); ++i)
				if (infos[i].key == _key)
					return i;
			return {};
		};

		juceRmlUi::Menu menu;
		const auto addPreset = [&](const size_t _i)
		{
			auto label = infos[_i].number.empty() ? infos[_i].name : infos[_i].number + "  " + infos[_i].name;
			menu.addEntry(label, current && *current == _i, [this, _i]
			{
				m_source.select(_i);
				refresh();
			});
		};
		const auto addSection = [&](const std::string& _title, const std::vector<size_t>& _items, const std::string& _empty)
		{
			menu.addEntry(_title, false, false, {}, "pb-section");
			if (_items.empty())
				menu.addEntry(_empty, false, false, {}, "pb-empty");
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

		addSection("RECENT", recent, "Nothing loaded yet");
		addSection("FAVOURITES", favourites, "Star a preset and it shows here");
		addSection("YOUR PRESETS", user, "None yet. Save makes one");
		menu.addSeparator();
		if (m_options.onBrowse)
			menu.addEntry("Open browser", [this] { m_options.onBrowse(); });
		else
		{
			auto full = std::make_shared<juceRmlUi::Menu>();
			for (size_t i = 0; i < count; ++i)
			{
				auto label = infos[i].number.empty() ? infos[i].name : infos[i].number + "  " + infos[i].name;
				full->addEntry(label, current && *current == i, [this, i] { m_source.select(i); refresh(); });
			}
			menu.addSubMenu("All presets", full);
		}
		if (m_source.canSave())
			menu.addEntry("Save...", [this] { save(); });

		_event.StopPropagation();
		menu.runModal(_event);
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
		menu.addSeparator();
		menu.addEntry("Copy " + std::string(m_abSlot == 0 ? "A to B" : "B to A"), [this]
		{
			m_source.captureState(m_abOther);
		});
		menu.addSeparator();
		menu.addEntry("Default size (" + std::to_string(m_options.defaultZoom) + "%)", [this]
		{
			if (auto* state = m_editor.getProcessor().getEditorState())
				state->setGuiScale(m_options.defaultZoom);
		});
		_event.StopPropagation();
		menu.runModal(_event);
	}

	void PresetBar::save()
	{
		if (!m_name || !m_source.canSave())
			return;
		const auto current = m_source.getCurrent();
		const auto info = current ? m_source.getInfo(*current) : PresetSource::Info{};
		// a preset of the user's is offered under its own name: saving it again replaces it
		const auto initial = info.user ? info.name : (current ? info.name + " 2" : std::string("My preset"));
		const std::optional<size_t> replace = info.user ? current : std::nullopt;
		new juceRmlUi::InplaceEditor(m_name, initial, [this, replace, name = info.name](const std::string& _name)
		{
			// a different name makes a new preset, the same name of a user preset replaces it
			m_source.save(_name, {}, _name == name ? replace : std::nullopt);
			refresh();
		});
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
		m_abSlot = _slot;
		refresh();
	}

	void PresetBar::stepZoom(const int _direction)
	{
		if (auto* state = m_editor.getProcessor().getEditorState())
			state->zoomGui(_direction);
		refresh();
	}
}
