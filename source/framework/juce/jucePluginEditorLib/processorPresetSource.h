#pragma once

#include <functional>
#include <string>

#include "presetSource.h"

namespace jucePluginEditorLib
{
	// The PresetSource of a product that keeps its presets in its processor: the factory memories first, then the
	// user's own (DigiSpace, CandyVerb). P has getPresetCount(), getCurrentPreset(), getPresetName(int),
	// selectPreset(int), isUserPreset(int), isCurrentPresetModified(), saveUserPreset(name) -> saved name or empty,
	// deleteUserPreset(int) and FactoryPresetCount.
	template<typename P>
	class ProcessorPresetSource final : public PresetSource
	{
	public:
		// _category names the factory preset's group (a mode, a range of memories)
		ProcessorPresetSource(P& _processor, std::function<std::string(int)> _category)
			: PresetSource(_processor), m_p(_processor), m_category(std::move(_category))
		{
		}

		size_t getCount() const override { return static_cast<size_t>(m_p.getPresetCount()); }

		Info getInfo(const size_t _index) const override
		{
			const auto i = static_cast<int>(_index);
			Info info;
			info.name = m_p.getPresetName(i);
			info.user = m_p.isUserPreset(i);
			if (info.user)
			{
				info.number = "U" + std::to_string(i - P::FactoryPresetCount + 1);
				info.category = "Your presets";
				info.bank = "User";
				info.key = "user:" + info.name;
			}
			else
			{
				info.number = std::to_string(i + 1);
				info.category = m_category ? m_category(i) : std::string();
				info.bank = "Factory";
				info.key = "factory:" + std::to_string(i);
			}
			return info;
		}

		std::optional<size_t> getCurrent() const override
		{
			const auto current = m_p.getCurrentPreset();
			if (current < 0 || current >= m_p.getPresetCount())
				return {};
			return static_cast<size_t>(current);
		}

		bool isModified() const override { return m_p.isCurrentPresetModified(); }

		void select(const size_t _index) override { m_p.selectPreset(static_cast<int>(_index)); }

		std::optional<size_t> save(const std::string& _name, const std::vector<std::string>&, std::optional<size_t> _replace) override
		{
			// The processor replaces the current user preset when it is saved under its own name, and numbers a taken
			// name for a new one. The bar offers Replace only for the preset that is current, so it is that one.
			const auto name = m_p.saveUserPreset(_replace ? m_p.getPresetName(static_cast<int>(*_replace)) : _name);
			if (name.empty())
				return {};
			for (int i = P::FactoryPresetCount; i < m_p.getPresetCount(); ++i)
				if (m_p.getPresetName(i) == name)
					return static_cast<size_t>(i);
			return {};
		}

		bool remove(const size_t _index) override { return m_p.deleteUserPreset(static_cast<int>(_index)); }

		bool hasBrowser() const override { return false; }

	private:
		P& m_p;
		std::function<std::string(int)> m_category;
	};
}
