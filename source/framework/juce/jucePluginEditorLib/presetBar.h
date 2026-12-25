#pragma once

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "presetSource.h"

#include "juce_events/juce_events.h"
#include "juce_audio_processors/juce_audio_processors.h"

#include <atomic>
#include <deque>

namespace Rml
{
	class Element;
	class Event;
}

namespace juceRmlUi
{
	class Menu;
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
	class PresetBar final : private juce::Timer, private juce::AudioProcessorParameter::Listener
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
			std::vector<int> zoomSteps{75, 90, 100, 110, 125, 150, 175, 200};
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

		// A preset's tags: its own (the PatchDB's) and those given to it with Save, kept in the config by key
		std::vector<std::string> getTags(const PresetSource::Info& _info) const;
		void setTags(const std::string& _key, const std::vector<std::string>& _tags);
		std::vector<std::string> getAllTags() const;

		// The Save dialog (board C): name, tags, Save as new, Replace for a preset of the user's
		void openSaveDialog();
		void closePopups();
		void closePopupsLater();

		// A panel's own previous / next buttons (board E): a click steps, holding repeats. And an element the wheel
		// steps over (the panel's display).
		void addStepButton(Rml::Element* _button, int _direction);
		void addWheelStep(Rml::Element* _element);

		void setFolded(bool _folded);
		// The output trim as "0.0 dB" rather than "0 dB" (Triplex, board T14)
		void setOutAlwaysOneDecimal(bool _oneDecimal) { m_outOneDecimal = _oneDecimal; m_shownOut.clear(); refresh(); }
		bool isFolded() const { return m_options.folded; }

		// A product's own sections of the ⋯ menu (View, MIDI, Unit, Help...), added after the bar's own entries
		void setMoreMenuExtension(std::function<void(juceRmlUi::Menu&)> _extend) { m_extendMore = std::move(_extend); }

		// Undo / redo (DESIGN_GUIDE): the whole state once the parameters have settled for half a second, 50 steps; a
		// preset load is one step
		// Duplicate saves the current sound as a new preset of the user's named "<name> copy"; the delete entry asks twice
		void duplicateCurrent();
		void addDeleteEntry(juceRmlUi::Menu& _menu);

		void undo();
		void redo();
		bool canUndo() const { return !m_undo.empty(); }
		bool canRedo() const { return !m_redo.empty(); }

		// Compare (board T0): A / B, copy one to the other, and level-match: measures both while audio plays and trims
		// OUT per slot so they play equally loud
		void selectAbSlot(int _slot) { selectAb(_slot); }
		int getAbSlot() const { return m_abSlot; }
		void copyAbToOther();
		void levelMatch();
		bool isLevelMatching() const { return m_match.step != 0; }

		void refresh();

		// the zoom the window opens at: the saved step, or the default, or the largest step whose window fits the screen
		static int chooseZoom(Editor& _editor, const Options& _options);

	private:
		void timerCallback() override;
		void parameterValueChanged(int, float) override;
		void parameterGestureChanged(int, bool) override {}
		void updateUndo();
		void updateUndoButtons();
		void updateLevelMatch();

		void bind();
		void openQuickList(Rml::Event& _event);
		void openFullList(Rml::Event& _event);
		void openMoreMenu(Rml::Event& _event);
		void save() { openSaveDialog(); }
		void fillQuickList(const std::string& _search);
		void selectFromPopup(size_t _index);
		void buildSaveTags();
		Rml::Element* createPopup(const std::string& _class);
		void setPopupFont(Rml::Element* _popup) const;
		void selectAb(int _slot);
		void stepZoom(int _direction);
		float outputTrimDb() const;
		void setOutputTrim(float _db);
		void noteRecent(const std::string& _key);
		std::vector<std::string> readList(const char* _configKey) const;
		void writeList(const char* _configKey, const std::vector<std::string>& _list) const;

		Editor& m_editor;
		PresetSource& m_source;
		Options m_options;
		std::function<void(juceRmlUi::Menu&)> m_extendMore;

		std::atomic<uint32_t> m_lastParamChange{0};
		std::deque<std::vector<uint8_t>> m_undo;
		std::vector<std::vector<uint8_t>> m_redo;
		std::vector<uint8_t> m_undoCurrent;
		uint32_t m_undoRestoring = 0;	// the time of an undo / redo, its own change is not a new step

		std::array<float, 2> m_abTrimDb{0.0f, 0.0f};
		struct LevelMatch
		{
			int step = 0;
			uint32_t since = 0;
			int firstSlot = 0;
			std::array<float, 2> rms{0.0f, 0.0f};
		};
		LevelMatch m_match;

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
		Rml::Element* m_out = nullptr;
		float m_trimDragDb = 0.0f;
		float m_trimDragX = 0.0f, m_trimDragY = 0.0f;
		std::string m_shownOut;
		bool m_outOneDecimal = false;

		std::vector<size_t> m_browseList;
		std::string m_shownName, m_shownNumber, m_shownZoom, m_lastKey;
		std::string m_shownPanelNumber, m_shownPanelName, m_shownPanelDigits;
		bool m_zoomChecked = false;
		int m_shownFavourite = -1, m_shownModified = -1, m_shownAb = -1;

		// hold-to-repeat of a step button: the direction held, 0 for none, and the ticks to the next step
		class Repeat final : public juce::Timer
		{
		public:
			explicit Repeat(PresetBar& _bar) : m_bar(_bar) {}
			void start(int _direction);
			void stop() { m_direction = 0; stopTimer(); }
		private:
			void timerCallback() override;
			PresetBar& m_bar;
			int m_direction = 0;
		};
		Repeat m_repeat{*this};

		// A/B: the slot that plays and what the other one holds
		int m_abSlot = 0;
		std::vector<uint8_t> m_abOther;

		// the quick list and the Save dialog: elements of the document while open
		Rml::Element* m_quick = nullptr;
		Rml::Element* m_quickList = nullptr;
		std::vector<std::pair<Rml::Element*, size_t>> m_quickItems;
		int m_quickHighlight = -1;
		Rml::Element* m_saveShade = nullptr;
		Rml::Element* m_saveBox = nullptr;
		std::vector<std::string> m_saveTags;
		Rml::Element* m_saveTagBox = nullptr;
		std::pair<std::string, std::vector<std::string>> m_pendingTags; // name, tags of a preset still being stored
		std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
	};
}
