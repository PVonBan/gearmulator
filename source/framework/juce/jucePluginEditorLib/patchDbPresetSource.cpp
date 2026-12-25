#include "patchDbPresetSource.h"

#include <algorithm>
#include <mutex>
#include <shared_mutex>

#include "pluginProcessor.h"
#include "patchmanager/patchmanager.h"

#include "jucePluginLib/patchdb/datasource.h"
#include "jucePluginLib/patchdb/patch.h"
#include "jucePluginLib/patchdb/search.h"
#include "jucePluginLib/patchmanager/state.h"

namespace jucePluginEditorLib
{
	namespace
	{
		using namespace pluginLib::patchDB;

		// The list is rebuilt from the DB's searches at most this often: the bar asks several times a second
		constexpr auto g_rebuildInterval = std::chrono::milliseconds(400);

		std::string firstTag(const Patch& _patch, const TagType _type)
		{
			const auto& added = _patch.getTags(_type).getAdded();
			return added.empty() ? std::string() : *added.begin();
		}
	}

	PatchDbPresetSource::PatchDbPresetSource(Processor& _processor) : PresetSource(_processor)
	{
	}

	PatchDbPresetSource::~PatchDbPresetSource()
	{
		if (auto* p = pm())
			for (const auto& [ds, handle] : m_searches)
				p->cancelSearch(handle);
	}

	patchManager::PatchManager* PatchDbPresetSource::pm() const
	{
		return m_processor.getPatchManager();
	}

	uint32_t PatchDbPresetSource::part() const
	{
		auto* p = pm();
		return p ? p->getCurrentPart() : 0;
	}

	void PatchDbPresetSource::rebuild() const
	{
		const auto now = std::chrono::steady_clock::now();
		if (now - m_lastRebuild < g_rebuildInterval && !m_entries.empty())
			return;
		m_lastRebuild = now;

		auto* p = pm();
		if (!p)
		{
			m_entries.clear();
			return;
		}

		m_entries.clear();
		for (const auto type : {SourceType::Rom, SourceType::LocalStorage})
		{
			const auto set = p->getDataSourcesOfSourceType(type);
			std::vector<DataSourceNodePtr> sources(set.begin(), set.end());
			std::sort(sources.begin(), sources.end(), [](const DataSourceNodePtr& _a, const DataSourceNodePtr& _b)
			{
				if (_a->bank != _b->bank)
					return _a->bank < _b->bank;
				return _a->name < _b->name;
			});

			for (const auto& ds : sources)
			{
				// one search per bank, kept up to date by the DB as patches are added, removed or renamed
				auto it = m_searches.find(ds);
				if (it == m_searches.end())
				{
					SearchRequest request;
					request.sourceNode = ds;
					it = m_searches.emplace(ds, p->search(std::move(request))).first;
				}
				const auto search = p->getSearch(it->second);
				if (!search)
					continue;

				std::vector<PatchPtr> patches;
				{
					std::shared_lock lock(search->resultsMutex);
					patches.assign(search->results.begin(), search->results.end());
				}
				pluginLib::patchManager::sortPatches(patches, type);
				for (auto& patch : patches)
					m_entries.push_back({std::move(patch), ds});
			}
		}
		applyPending();
	}

	void PatchDbPresetSource::applyPending() const
	{
		if (m_pendingName.empty())
			return;
		// the saved copy is loaded once the DB stored it (copyPatchesToLocalStorage selects it)
		const auto current = getCurrent();
		if (!current || m_entries[*current].source->type != SourceType::LocalStorage)
			return;
		auto patch = m_entries[*current].patch;
		const auto name = std::move(m_pendingName);
		m_pendingName.clear();
		if (patch->getName() != name)
			pm()->renamePatch(patch, name);
	}

	size_t PatchDbPresetSource::getCount() const
	{
		rebuild();
		return m_entries.size();
	}

	PatchPtr PatchDbPresetSource::getPatch(const size_t _index) const
	{
		rebuild();
		return _index < m_entries.size() ? m_entries[_index].patch : PatchPtr();
	}

	PresetSource::Info PatchDbPresetSource::getInfo(const size_t _index) const
	{
		rebuild();
		Info info;
		if (_index >= m_entries.size())
			return info;
		const auto& e = m_entries[_index];
		const auto& patch = *e.patch;
		info.name = patch.getName();
		info.user = e.source->type == SourceType::LocalStorage;
		info.bank = e.source->name;
		if (patch.program != g_invalidProgram)
			info.number = info.user ? "U" + std::to_string(patch.program + 1) : std::to_string(patch.program + 1);
		// OL-3S tags the algorithm as CustomA; otherwise the DB's own category
		info.category = firstTag(patch, TagType::CustomA);
		if (info.category.empty())
			info.category = firstTag(patch, TagType::Category);
		if (info.category.empty())
			info.category = e.source->name;
		for (const auto& tag : patch.getTags(TagType::Tag).getAdded())
			info.tags.push_back(tag);
		info.key = e.source->name + ":" + std::to_string(patch.program) + ":" + info.name;
		return info;
	}

	std::optional<size_t> PatchDbPresetSource::getCurrent() const
	{
		auto* p = pm();
		if (!p)
			return {};
		rebuild();
		const auto key = p->getState().getPatch(part());
		if (!key.isValid())
			return {};
		for (size_t i = 0; i < m_entries.size(); ++i)
		{
			if (PatchKey(*m_entries[i].patch) == key)
				return i;
		}
		return {};
	}

	void PatchDbPresetSource::select(const size_t _index)
	{
		rebuild();
		auto* p = pm();
		if (!p || _index >= m_entries.size())
			return;
		// The overload that takes the search the patch is from: it loads the patch into the device (activatePatch:
		// the Triplex's ROM programs as a program change). The one without only marks the patch as selected.
		const auto& e = m_entries[_index];
		const auto it = m_searches.find(e.source);
		if (it != m_searches.end())
			p->setSelectedPatch(part(), e.patch, it->second);
	}

	void PatchDbPresetSource::restoreState(const std::vector<uint8_t>& _state)
	{
		// synthLib::Plugin::getState(): a version byte and the state type, then the device's sysex messages
		if (_state.size() < 3)
			return;
		// A device whose state is not a sysex stream (the Triplex: its RAM image) restores it as a state load. Its
		// bytes split at 0xf0 / 0xf7 were never messages, so undo and A/B changed nothing there
		if (_state[2] != 0xf0)
		{
			PresetSource::restoreState(_state);
			return;
		}
		size_t start = 2;
		for (size_t i = 2; i < _state.size(); ++i)
		{
			if (_state[i] == 0xf0)
				start = i;
			else if (_state[i] == 0xf7)
			{
				synthLib::SMidiEvent ev(synthLib::MidiEventSource::Editor);
				ev.sysex.assign(_state.begin() + static_cast<std::ptrdiff_t>(start), _state.begin() + static_cast<std::ptrdiff_t>(i) + 1);
				m_processor.addMidiEvent(ev);
			}
		}
		// the controller asks the device for its sound behind these messages, so the editor shows what was restored
		if (m_processor.hasController())
			m_processor.getController().onStateLoaded();
	}

	bool PatchDbPresetSource::canSave() const
	{
		return pm() != nullptr;
	}

	std::optional<size_t> PatchDbPresetSource::save(const std::string& _name, const std::vector<std::string>& _tags,
		const std::optional<size_t> _replace)
	{
		auto* p = pm();
		if (!p)
			return {};
		rebuild();
		const auto target = part();
		auto patch = p->requestPatchForPart(target, 0);
		if (!patch)
			return {};

		if (_replace && *_replace < m_entries.size() && m_entries[*_replace].source->type == SourceType::LocalStorage)
		{
			const auto existing = m_entries[*_replace].patch;
			p->replacePatch(existing, patch);
			if (existing->getName() != _name)
				p->renamePatch(existing, _name);
			m_lastRebuild = {};
			return _replace;
		}

		// a new preset: into the first user bank, or a new one
		m_pendingName = _name;
		(void)_tags; // the Save dialog's tags come with board C
		const auto banks = p->getDataSourcesOfSourceType(SourceType::LocalStorage);
		if (!banks.empty())
		{
			p->copyPatchesToLocalStorage(*banks.begin(), {patch}, static_cast<int>(target));
		}
		else
		{
			DataSource ds;
			ds.name = "User Bank";
			ds.type = SourceType::LocalStorage;
			ds.origin = DataSourceOrigin::Manual;
			ds.timestamp = std::chrono::system_clock::now();
			p->addDataSource(ds, [p, patch, target](const bool _success, const std::shared_ptr<DataSourceNode>& _ds)
			{
				if (_success)
					p->copyPatchesToLocalStorage(_ds, {patch}, static_cast<int>(target));
			});
		}
		m_lastRebuild = {};
		return {}; // stored asynchronously: it shows in the list, loaded, a moment later
	}

	bool PatchDbPresetSource::remove(const size_t _index)
	{
		auto* p = pm();
		rebuild();
		if (!p || _index >= m_entries.size() || m_entries[_index].source->type != SourceType::LocalStorage)
			return false;
		p->removePatches(m_entries[_index].source, {m_entries[_index].patch});
		m_lastRebuild = {};
		return true;
	}
}
