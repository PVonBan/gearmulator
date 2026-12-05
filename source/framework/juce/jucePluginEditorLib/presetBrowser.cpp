#include "presetBrowser.h"

#include <algorithm>
#include <map>

#include "pluginEditor.h"
#include "presetBar.h"

#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/Elements/ElementFormControlInput.h"
#include "RmlUi/Core/Input.h"
#include "RmlUi/Core/StringUtilities.h"

namespace jucePluginEditorLib
{
	namespace
	{
		std::string lower(std::string _s)
		{
			std::transform(_s.begin(), _s.end(), _s.begin(), [](const unsigned char _c) { return static_cast<char>(std::tolower(_c)); });
			return _s;
		}

		Rml::Element* addDiv(Rml::Element* _parent, const std::string& _class, const std::string& _text = {})
		{
			auto e = _parent->GetOwnerDocument()->CreateElement("div");
			e->SetClassNames(_class);
			if (!_text.empty())
				e->SetInnerRML(Rml::StringUtilities::EncodeRml(_text));
			return _parent->AppendChild(std::move(e));
		}

		void clearChildren(Rml::Element* _e)
		{
			while (_e && _e->GetNumChildren() > 0)
				_e->RemoveChild(_e->GetChild(_e->GetNumChildren() - 1));
		}
	}

	PresetBrowser::PresetBrowser(Editor& _editor, PresetBar& _bar, PresetSource& _source)
		: m_editor(_editor), m_bar(_bar), m_source(_source)
	{
		if (auto* host = m_editor.findChild("presetBrowserHost", false))
			m_root = juceRmlUi::helper::createTemplate("presetbrowser", host);
		if (!m_root)
			return;
		// the template's wrapper fills the host
		m_root->SetProperty("width", "100%");
		m_root->SetProperty("height", "100%");
		bind();
		startTimer(250);
	}

	PresetBrowser::~PresetBrowser()
	{
		stopTimer();
	}

	bool PresetBrowser::isShown() const
	{
		return m_root && m_root->IsVisible(true);
	}

	void PresetBrowser::bind()
	{
		using juceRmlUi::EventListener;
		const auto find = [this](const char* _id) { return juceRmlUi::helper::findChild(m_root, _id, false); };

		m_categories = find("pbrCategories");
		m_tags = find("pbrTags");
		m_list = find("pbrList");
		m_count = find("pbrCount");
		m_search = find("pbrSearch");

		if (m_search)
		{
			EventListener::Add(m_search, Rml::EventId::Change, [this](Rml::Event&)
			{
				if (auto* input = dynamic_cast<Rml::ElementFormControlInput*>(m_search))
				{
					const auto text = input->GetValue();
					if (text != m_searchText)
					{
						m_searchText = text;
						rebuildList();
					}
				}
			});
		}

		const std::pair<const char*, Chip> chips[] = {{"pbrChipAll", Chip::All}, {"pbrChipFav", Chip::Favourites},
			{"pbrChipUser", Chip::User}, {"pbrChipRecent", Chip::Recent}};
		for (const auto& [id, chip] : chips)
		{
			if (auto* e = find(id))
			{
				EventListener::AddClick(e, [this, chip = chip] { m_chip = chip; rebuildList(); });
			}
		}

		if (auto* e = find("pbrSortName"))
			EventListener::AddClick(e, [this] { setSort(Sort::Name); });
		if (auto* e = find("pbrSortCategory"))
			EventListener::AddClick(e, [this] { setSort(Sort::Category); });
		if (auto* e = find("pbrSortBank"))
			EventListener::AddClick(e, [this] { setSort(Sort::Bank); });

		if (auto* e = find("pbrKeep"))
			EventListener::AddClick(e, [this] { keep(); });
		if (auto* e = find("pbrBack"))
			EventListener::AddClick(e, [this] { back(); });
		if (auto* e = find("pbrFav"))
			EventListener::AddClick(e, [this]
			{
				if (const auto current = m_source.getCurrent())
					toggleFavourite(*current);
			});
		if (auto* e = find("pbrDelete"))
			EventListener::AddClick(e, [this]
			{
				const auto current = m_source.getCurrent();
				if (!current || !m_source.getInfo(*current).user)
					return;
				m_source.remove(*current);
				m_shownCount = static_cast<size_t>(-1);
			});

		// The keys while the browser shows: on the whole document, as the list itself has no focus to give
		if (auto* doc = m_root->GetOwnerDocument())
			EventListener::Add(doc, Rml::EventId::Keydown, [this](Rml::Event& _event) { onKey(_event); });
	}

	void PresetBrowser::timerCallback()
	{
		const bool shown = isShown();
		if (shown && !m_wasShown)
			onShown();
		m_wasShown = shown;
		if (!shown)
			return;

		// the list changed (the DB finished loading, a preset was saved or deleted)
		if (m_source.getCount() != m_shownCount)
		{
			rebuildFilters();
			rebuildList();
		}
		updateSelection();
	}

	void PresetBrowser::onShown()
	{
		m_before = m_source.getCurrent();
		m_shownCount = static_cast<size_t>(-1);
	}

	void PresetBrowser::rebuildFilters()
	{
		const auto count = m_source.getCount();
		m_infos.resize(count);
		for (size_t i = 0; i < count; ++i)
		{
			m_infos[i] = m_source.getInfo(i);
			m_infos[i].tags = m_bar.getTags(m_infos[i]); // with the ones given with Save
		}
		m_shownCount = count;

		// categories in the order they first appear, with their counts
		std::vector<std::string> categories;
		std::map<std::string, size_t> categoryCount, tagCount;
		for (const auto& info : m_infos)
		{
			if (categoryCount[info.category]++ == 0)
				categories.push_back(info.category);
			for (const auto& t : info.tags)
				++tagCount[t];
		}

		const auto addFilter = [this](Rml::Element* _parent, const std::string& _name, const size_t _count,
			const bool _on, std::function<void()> _action)
		{
			auto* row = addDiv(_parent, _on ? "pbr-filter on" : "pbr-filter");
			addDiv(row, "pbr-filtername", _name);
			addDiv(row, "pbr-filtercount", _count ? std::to_string(_count) : std::string());
			juceRmlUi::EventListener::AddClick(row, std::move(_action));
		};

		if (m_categories)
		{
			clearChildren(m_categories);
			addFilter(m_categories, "All", count, m_category.empty(), [this] { m_category.clear(); rebuildFilters(); rebuildList(); });
			for (const auto& c : categories)
				addFilter(m_categories, c.empty() ? std::string("(none)") : c, categoryCount[c], c == m_category,
					[this, c] { m_category = c; rebuildFilters(); rebuildList(); });
		}
		if (m_tags)
		{
			clearChildren(m_tags);
			if (tagCount.empty())
				addDiv(m_tags, "pbr-filter", "Save adds tags");
			for (const auto& [t, n] : tagCount)
				addFilter(m_tags, t, n, t == m_tag, [this, t = t] { m_tag = m_tag == t ? std::string() : t; rebuildFilters(); rebuildList(); });
		}
	}

	void PresetBrowser::rebuildList()
	{
		if (!m_list)
			return;
		if (m_infos.size() != m_source.getCount())
			rebuildFilters();

		const auto search = lower(m_searchText);
		const auto recent = m_bar.getRecentKeys();
		m_rows.clear();
		for (size_t i = 0; i < m_infos.size(); ++i)
		{
			const auto& info = m_infos[i];
			if (!m_category.empty() && info.category != m_category)
				continue;
			if (!m_tag.empty() && std::find(info.tags.begin(), info.tags.end(), m_tag) == info.tags.end())
				continue;
			if (!search.empty() && lower(info.name).find(search) == std::string::npos)
				continue;
			if (m_chip == Chip::Favourites && !m_bar.isFavourite(info))
				continue;
			if (m_chip == Chip::User && !info.user)
				continue;
			if (m_chip == Chip::Recent && std::find(recent.begin(), recent.end(), info.key) == recent.end())
				continue;
			m_rows.push_back(i);
		}

		if (m_chip == Chip::Recent && m_sort == Sort::List)
		{
			// the most recent first
			std::stable_sort(m_rows.begin(), m_rows.end(), [&](const size_t _a, const size_t _b)
			{
				return std::find(recent.begin(), recent.end(), m_infos[_a].key) < std::find(recent.begin(), recent.end(), m_infos[_b].key);
			});
		}
		else if (m_sort != Sort::List)
		{
			const auto field = [this](const size_t _i) -> const std::string&
			{
				const auto& info = m_infos[_i];
				return m_sort == Sort::Name ? info.name : m_sort == Sort::Category ? info.category : info.bank;
			};
			std::stable_sort(m_rows.begin(), m_rows.end(), [&](const size_t _a, const size_t _b)
			{
				const auto a = lower(field(_a)), b = lower(field(_b));
				return m_sortAscending ? a < b : b < a;
			});
		}

		// The bar's previous / next walk what shows here
		m_bar.setBrowseList(m_rows);

		clearChildren(m_list);
		m_rowElements.clear();
		for (size_t r = 0; r < m_rows.size(); ++r)
		{
			const auto index = m_rows[r];
			const auto& info = m_infos[index];
			std::string cls = "pbr-row";
			if (r & 1)
				cls += " odd";
			if (m_bar.isFavourite(info))
				cls += " fav";
			auto* row = addDiv(m_list, cls);
			auto* star = addDiv(row, "pbr-cstar");
			star->SetInnerRML(R"(<svg class="pbr-star pbr-staroff" src="tus_pb_star.svg"/><svg class="pbr-star pbr-staron" src="tus_pb_staron.svg"/>)");
			addDiv(row, "pbr-cname", info.number.empty() ? info.name : info.number + "  " + info.name);
			addDiv(row, "pbr-ccat", info.category);
			addDiv(row, "pbr-cbank", info.bank);

			// the star toggles the favourite without playing the preset
			juceRmlUi::EventListener::Add(star, Rml::EventId::Click, [this, index](Rml::Event& _event)
			{
				_event.StopPropagation();
				toggleFavourite(index);
			});
			juceRmlUi::EventListener::Add(row, Rml::EventId::Click, [this, index](Rml::Event&) { audition(index); });
			juceRmlUi::EventListener::Add(row, Rml::EventId::Dblclick, [this, index](Rml::Event&)
			{
				audition(index);
				keep();
			});
			m_rowElements.push_back(row);
		}

		if (m_count)
			m_count->SetInnerRML(std::to_string(m_rows.size()) + " of " + std::to_string(m_infos.size()));

		// the chips and the sort headers show what is chosen
		const auto find = [this](const char* _id) { return juceRmlUi::helper::findChild(m_root, _id, false); };
		const std::pair<const char*, Chip> chips[] = {{"pbrChipAll", Chip::All}, {"pbrChipFav", Chip::Favourites},
			{"pbrChipUser", Chip::User}, {"pbrChipRecent", Chip::Recent}};
		for (const auto& [id, chip] : chips)
			if (auto* e = find(id))
				e->SetClass("on", chip == m_chip);
		const std::pair<const char*, Sort> sorts[] = {{"pbrSortName", Sort::Name}, {"pbrSortCategory", Sort::Category},
			{"pbrSortBank", Sort::Bank}};
		for (const auto& [id, sort] : sorts)
		{
			if (auto* e = find(id))
			{
				e->SetClass("asc", sort == m_sort && m_sortAscending);
				e->SetClass("desc", sort == m_sort && !m_sortAscending);
			}
		}

		m_shownCurrent.reset();
		updateSelection();
	}

	void PresetBrowser::setSort(const Sort _sort)
	{
		// a click on the sorted column turns the order round, a third click goes back to the list's own order
		if (m_sort != _sort)
		{
			m_sort = _sort;
			m_sortAscending = true;
		}
		else if (m_sortAscending)
			m_sortAscending = false;
		else
			m_sort = Sort::List;
		rebuildList();
	}

	void PresetBrowser::updateSelection()
	{
		const auto current = m_source.getCurrent();
		if (current == m_shownCurrent)
			return;
		m_shownCurrent = current;
		for (size_t r = 0; r < m_rowElements.size(); ++r)
		{
			const bool sel = current && m_rows[r] == *current;
			m_rowElements[r]->SetClass("sel", sel);
			if (sel)
				m_rowElements[r]->ScrollIntoView(false);
		}
		updateDetails();
	}

	void PresetBrowser::updateDetails()
	{
		const auto find = [this](const char* _id) { return juceRmlUi::helper::findChild(m_root, _id, false); };
		const auto set = [&](const char* _id, const std::string& _text)
		{
			if (auto* e = find(_id))
				e->SetInnerRML(Rml::StringUtilities::EncodeRml(_text));
		};
		const auto current = m_source.getCurrent();
		const auto info = current ? m_source.getInfo(*current) : PresetSource::Info{};
		const auto before = m_before ? m_source.getInfo(*m_before) : PresetSource::Info{};
		const bool changed = current != m_before;

		set("pbrInfoName", current ? info.name : std::string("-"));
		set("pbrInfoCategory", info.category);
		set("pbrInfoBank", info.bank);
		set("pbrInfoBefore", m_before ? before.name : std::string("-"));
		if (auto* tags = find("pbrInfoTags"))
		{
			clearChildren(tags);
			for (const auto& t : m_bar.getTags(info))
				addDiv(tags, "pbr-tag", t);
		}
		set("pbrKeep", changed ? "Keep " + info.name : std::string("Kept"));
		set("pbrBack", m_before && changed ? "Back to " + before.name : std::string("Back"));
		if (auto* e = find("pbrKeep"))
			e->SetClass("disabled", !changed);
		if (auto* e = find("pbrBack"))
			e->SetClass("disabled", !changed || !m_before);
		set("pbrFav", current && m_bar.isFavourite(info) ? "Remove from favourites" : "Add to favourites");
		if (auto* e = find("pbrDelete"))
		{
			e->SetClass("disabled", !info.user);
			e->SetInnerRML(info.user ? "Delete " + Rml::StringUtilities::EncodeRml(info.name) : "Delete (your own only)");
		}
	}

	void PresetBrowser::audition(const size_t _index)
	{
		m_source.select(_index);
		m_bar.refresh();
		updateSelection();
	}

	void PresetBrowser::keep()
	{
		m_before = m_source.getCurrent();
		m_shownCurrent.reset();
		updateSelection();
	}

	void PresetBrowser::back()
	{
		if (m_before && m_source.getCurrent() != m_before)
			audition(*m_before);
	}

	void PresetBrowser::moveSelection(const int _delta)
	{
		if (m_rows.empty())
			return;
		const auto current = m_source.getCurrent();
		const auto it = current ? std::find(m_rows.begin(), m_rows.end(), *current) : m_rows.end();
		long pos = it == m_rows.end() ? (_delta > 0 ? -1 : static_cast<long>(m_rows.size())) : static_cast<long>(it - m_rows.begin());
		pos = std::clamp<long>(pos + _delta, 0, static_cast<long>(m_rows.size()) - 1);
		audition(m_rows[static_cast<size_t>(pos)]);
	}

	void PresetBrowser::toggleFavourite(const size_t _index)
	{
		if (_index >= m_source.getCount())
			return;
		const auto info = m_source.getInfo(_index);
		m_bar.setFavourite(info, !m_bar.isFavourite(info));
		m_bar.refresh();
		rebuildList();
	}

	void PresetBrowser::onKey(Rml::Event& _event)
	{
		if (!isShown())
			return;
		// typing into the search field is not a command
		if (dynamic_cast<Rml::ElementFormControlInput*>(_event.GetTargetElement()))
		{
			if (juceRmlUi::helper::getKeyIdentifier(_event) != Rml::Input::KI_ESCAPE)
				return;
		}
		switch (juceRmlUi::helper::getKeyIdentifier(_event))
		{
		case Rml::Input::KI_UP:		moveSelection(-1); break;
		case Rml::Input::KI_DOWN:	moveSelection(1); break;
		case Rml::Input::KI_RETURN:	keep(); break;
		case Rml::Input::KI_ESCAPE:	back(); break;
		case Rml::Input::KI_F:
			if (const auto current = m_source.getCurrent())
				toggleFavourite(*current);
			break;
		default:
			return;
		}
		_event.StopPropagation();
	}
}
