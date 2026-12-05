#pragma once

#include <optional>
#include <string>
#include <vector>

#include "presetSource.h"

#include "juce_events/juce_events.h"

namespace Rml
{
	class Element;
	class Event;
}

namespace jucePluginEditorLib
{
	class Editor;
	class PresetBar;

	// The preset browser of the TUS effects with a patch manager (OL-3S, Triplex R/D/X), board B. It replaces the
	// four-column patch manager view: filters on the left (the algorithm, then tags), search and All / Favourites /
	// User / Recent on top, one sortable list, details on the right.
	//
	// A click or up / down plays a preset, a double-click or Enter keeps it, Esc goes back to the one loaded before,
	// as the NAM Player capture picker does. The bar's previous / next walk the filtered list.
	//
	// The skin holds an element with id "presetBrowserHost" where the browser goes, usually the browser tab's page.
	class PresetBrowser final : private juce::Timer
	{
	public:
		PresetBrowser(Editor& _editor, PresetBar& _bar, PresetSource& _source);
		~PresetBrowser() override;

		PresetBrowser(const PresetBrowser&) = delete;
		PresetBrowser& operator=(const PresetBrowser&) = delete;

		bool isValid() const { return m_root != nullptr; }
		bool isShown() const;

		// Keep the preset that plays: it becomes the one Esc goes back to
		void keep();
		// Back to the preset loaded before the browser started playing others
		void back();

	private:
		enum class Chip { All, Favourites, User, Recent };
		enum class Sort { List, Name, Category, Bank };

		void timerCallback() override;
		void bind();
		void onShown();
		void rebuildFilters();
		void rebuildList();
		void updateSelection();
		void updateDetails();
		void audition(size_t _index);
		void moveSelection(int _delta);
		void toggleFavourite(size_t _index);
		void onKey(Rml::Event& _event);
		void setSort(Sort _sort);

		Editor& m_editor;
		PresetBar& m_bar;
		PresetSource& m_source;

		Rml::Element* m_root = nullptr;
		Rml::Element* m_categories = nullptr;
		Rml::Element* m_tags = nullptr;
		Rml::Element* m_list = nullptr;
		Rml::Element* m_count = nullptr;
		Rml::Element* m_search = nullptr;
		std::vector<Rml::Element*> m_rowElements;

		std::vector<PresetSource::Info> m_infos;	// the whole list, refreshed when it changes
		std::vector<size_t> m_rows;					// what the list shows, in its order
		std::string m_category, m_tag, m_searchText;
		Chip m_chip = Chip::All;
		Sort m_sort = Sort::List;
		bool m_sortAscending = true;

		bool m_wasShown = false;
		std::optional<size_t> m_before;				// what Esc goes back to
		std::optional<size_t> m_shownCurrent;
		size_t m_shownCount = static_cast<size_t>(-1);
	};
}
