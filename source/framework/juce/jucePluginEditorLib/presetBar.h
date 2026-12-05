#pragma once

#include <functional>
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

	// The bar at the top of the TUS effects (DigiSpace, CandyVerb, OL-3S, Triplex R/D/X), one template for all of them
	// (jucePluginData/tus_presetbar.rml, board A): fold, previous, the preset (number, name, * when edited, the quick list
	// behind it), next, favourite, the browser, A/B compare, Save and a menu, and the zoom.
	//
	// The skin holds an empty element with id "presetBarHost" where the bar goes. The product gives it its presets as a
	// PresetSource. Favourites and the recent list are kept in the plugin's config, by the presets' keys.
	class PresetBar final : private juce::Timer
	{
	public:
		struct Options
		{
			// The fold button (Triplex, OL-3S): called with true to show the front panel alone
			std::function<void(bool)> onFold;
			bool folded = false;
			// The grid button: the product's browser, or, without one, the full list as a menu
			std::function<void()> onBrowse;
			// The zoom steps in percent and the default; the window never opens taller than about 85% of the screen
			std::vector<int> zoomSteps{75, 90, 100, 110, 125, 150};
			int defaultZoom = 100;
		};

		PresetBar(Editor& _editor, PresetSource& _source, Options _options);
		~PresetBar() override;

		PresetBar(const PresetBar&) = delete;
		PresetBar& operator=(const PresetBar&) = delete;

		// Previous / next in the list being browsed (the ▲ ▼ beside a panel's display call this too)
		void step(int _direction);

		// What ◀ ▶ step through: what the browser shows (a search, a category, the favourites). Empty: the whole list.
		void setBrowseList(std::vector<size_t> _indices) { m_browseList = std::move(_indices); }
		const std::vector<size_t>& getBrowseList() const { return m_browseList; }

		bool isFavourite(const PresetSource::Info& _info) const;
		void setFavourite(const PresetSource::Info& _info, bool _favourite);
		std::vector<std::string> getRecentKeys() const;

		void setFolded(bool _folded);
		bool isFolded() const { return m_options.folded; }

		void refresh();

		// the zoom the window opens at: the saved step, or the default, or the largest step whose window fits the screen
		static int chooseZoom(Editor& _editor, const Options& _options);

	private:
		void timerCallback() override { refresh(); }

		void bind();
		void openQuickList(Rml::Event& _event);
		void openFullList(Rml::Event& _event);
		void openMoreMenu(Rml::Event& _event);
		void save();
		void selectAb(int _slot);
		void stepZoom(int _direction);
		void noteRecent(const std::string& _key);
		std::vector<std::string> readList(const char* _configKey) const;
		void writeList(const char* _configKey, const std::vector<std::string>& _list) const;

		Editor& m_editor;
		PresetSource& m_source;
		Options m_options;

		Rml::Element* m_root = nullptr;
		Rml::Element* m_number = nullptr;
		Rml::Element* m_name = nullptr;
		Rml::Element* m_nameText = nullptr;
		Rml::Element* m_modified = nullptr;
		Rml::Element* m_favourite = nullptr;
		Rml::Element* m_fold = nullptr;
		Rml::Element* m_a = nullptr;
		Rml::Element* m_b = nullptr;
		Rml::Element* m_zoom = nullptr;

		std::vector<size_t> m_browseList;
		std::string m_shownName, m_shownNumber, m_shownZoom, m_lastKey;
		bool m_zoomChecked = false;
		int m_shownFavourite = -1, m_shownModified = -1, m_shownAb = -1;

		// A/B: the slot that plays and what the other one holds
		int m_abSlot = 0;
		std::vector<uint8_t> m_abOther;
	};
}
