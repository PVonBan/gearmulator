#pragma once

#include <chrono>
#include <map>
#include <memory>

#include "presetSource.h"

#include "jucePluginLib/patchdb/patchdbtypes.h"

namespace jucePluginEditorLib
{
	namespace patchManager
	{
		class PatchManager;
	}

	// The PresetSource of a product whose presets are in the patch manager's PatchDB (OL-3S, Triplex): the ROM banks in
	// their order, then the user banks (local storage). The list follows the DB as it loads and changes. Saving makes
	// a new preset in the first user bank (one is created if there is none) or replaces the user preset that is loaded.
	class PatchDbPresetSource final : public PresetSource
	{
	public:
		explicit PatchDbPresetSource(Processor& _processor);
		~PatchDbPresetSource() override;

		size_t getCount() const override;
		Info getInfo(size_t _index) const override;
		std::optional<size_t> getCurrent() const override;
		bool isModified() const override { return false; } // the DB cannot tell an edited sound from its preset
		void select(size_t _index) override;
		std::optional<size_t> save(const std::string& _name, const std::vector<std::string>& _tags,
			std::optional<size_t> _replace) override;
		bool remove(size_t _index) override;
		bool canSave() const override;
		// A/B: the state's messages go to the device as MIDI, the way a patch load does, instead of a state load:
		// a device that hides the reload of a patch (the OL-3S's two units) hides this one too
		void restoreState(const std::vector<uint8_t>& _state) override;

		pluginLib::patchDB::PatchPtr getPatch(size_t _index) const;

	private:
		struct Entry
		{
			pluginLib::patchDB::PatchPtr patch;
			pluginLib::patchDB::DataSourceNodePtr source;
		};

		patchManager::PatchManager* pm() const;
		uint32_t part() const;
		void rebuild() const;
		void applyPending() const;

		mutable std::vector<Entry> m_entries;
		mutable std::map<pluginLib::patchDB::DataSourceNodePtr, pluginLib::patchDB::SearchHandle> m_searches;
		mutable std::chrono::steady_clock::time_point m_lastRebuild{};
		mutable std::string m_pendingName; // a new preset is renamed once the DB has stored it and it is loaded
	};
}
