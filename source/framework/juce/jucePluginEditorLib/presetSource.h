#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace jucePluginEditorLib
{
	class Processor;

	// What the shared preset bar (presetBar.h) and its quick list and browser need of a product's presets. The products
	// keep their presets in different places (DigiSpace and CandyVerb in their processors, OL-3S and Triplex in the patch
	// manager's PatchDB); each implements this once and the bar works the same on all of them.
	//
	// All calls come from the message thread.
	class PresetSource
	{
	public:
		struct Info
		{
			std::string name;
			std::string number;		// as the panel shows it ("111", "U3"), empty for none
			std::string category;	// algorithm or mode, the browser's first filter
			std::string bank;		// "Factory", "User", a bank's name
			std::vector<std::string> tags;
			bool user = false;		// the user's own: can be replaced and deleted
			// Stays the same across sessions and list changes: favourites and the recent list are stored by it
			std::string key;
		};

		virtual ~PresetSource() = default;

		// The whole list, in the order the bar steps through it when nothing filters it
		virtual size_t getCount() const = 0;
		virtual Info getInfo(size_t _index) const = 0;

		// The preset the panel shows, if it is one of the list (a state from a project may be none)
		virtual std::optional<size_t> getCurrent() const = 0;
		// The sound was changed since the preset loaded
		virtual bool isModified() const = 0;

		// Loads a preset
		virtual void select(size_t _index) = 0;

		// Saves the current sound as a preset of the user's. With _replace, over that preset (only ever a user one).
		// Returns the index of the saved preset, or nothing if it could not be saved.
		virtual std::optional<size_t> save(const std::string& _name, const std::vector<std::string>& _tags,
			std::optional<size_t> _replace) = 0;
		virtual bool remove(size_t _index) = 0;
		virtual bool canSave() const { return true; }

		// A/B compare: the sound as it is now, and back to one captured earlier. The default captures the device state;
		// a product whose state load is slow or audible overrides it.
		virtual bool captureState(std::vector<uint8_t>& _state);
		virtual void restoreState(const std::vector<uint8_t>& _state);

		// Set by the products that have no browser of their own: the bar's grid button opens this list instead
		virtual bool hasBrowser() const { return true; }

	protected:
		explicit PresetSource(Processor& _processor) : m_processor(_processor) {}
		Processor& m_processor;
	};
}
