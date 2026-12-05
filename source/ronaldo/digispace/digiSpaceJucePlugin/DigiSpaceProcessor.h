#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>
#include "jucePluginLib/tempoSync.h"
#include <atomic>

#include "digiSpaceLib/patch.h"
#include "digiSpaceLib/rom.h"
#include "jucePluginEditorLib/pluginProcessor.h"

namespace digiSpaceJucePlugin
{
	class DigiSpaceProcessor : public jucePluginEditorLib::Processor
	{
	public:
		DigiSpaceProcessor();

		jucePluginEditorLib::PluginEditorState* createEditorState() override;
		synthLib::Device* newDevice(const synthLib::DeviceCreateParams& _params) override;
		void getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const override;
		pluginLib::Controller* createController() override;
		double getTailLengthSeconds() const override { return 10.0; } // echo feedback near self-oscillation at full intensity
		bool getStateForSaving(std::vector<uint8_t>& _state) override;
		void getCurrentProgramStateInformation(juce::MemoryBlock& _data) override;

		int getNumPrograms() override { return int(digiSpaceLib::Rom::FactoryMemoryCount); }
		int getCurrentProgram() override { return m_currentProgram; }
		void setCurrentProgram(int _index) override;
		const juce::String getProgramName(int _index) override;
		void changeProgramName(int, const juce::String&) override {}
		void saveChunkData(baseLib::BinaryStream& _s) override;
		void loadChunkData(baseLib::ChunkReader& _cr) override;

		pluginLib::TempoSync& tempoSync() { return m_tempoSync; }

		// The panel's presets: the 25 factory memories, then the user's own, sorted by name. The host's program list
		// stays the factory memories (a host does not expect that list to grow). Message thread only.
		static constexpr int FactoryPresetCount = int(digiSpaceLib::Rom::FactoryMemoryCount);
		int getPresetCount() const { return FactoryPresetCount + int(m_userPresets.size()); }
		int getCurrentPreset() const { return m_currentPreset; }
		static bool isFactoryPreset(const int _index) { return _index >= 0 && _index < FactoryPresetCount; }
		bool isUserPreset(const int _index) const { return _index >= FactoryPresetCount && _index < getPresetCount(); }
		std::string getPresetName(int _index);
		void selectPreset(int _index);
		// The knobs differ from the current preset's (INPUT and DRY/WET are not stored in presets)
		bool isCurrentPresetModified();
		// Writes the knobs as a user preset and makes it current. A name that another user preset has gets a number.
		// Returns the name it was saved under, empty if nothing was saved.
		std::string saveUserPreset(const std::string& _name);
		bool deleteUserPreset(int _index);

	protected:
		void setStateInformation(const void* _data, int _size) override
		{
			m_tempoSync.clear();
			pluginLib::Processor::setStateInformation(_data, _size);
		}
		void setCurrentProgramStateInformation(const void* _data, int _size) override
		{
			setStateInformation(_data, _size);
		}
		void processBpm(float _bpm) override { m_tempoSync.process(_bpm); }
		// The board renders on the audio thread: an extra block would only delay the output.
		uint32_t getDefaultLatencyBlocks() override { return 0; }

	private:
		struct UserPreset
		{
			std::string name;
			digiSpaceLib::Patch patch;
		};

		std::vector<std::string> findNewFirmwareImages() override;
		std::optional<digiSpaceLib::Patch> getPresetPatch(int _index);
		void loadUserPresets();
		bool recallPreset(int _index);

		pluginLib::TempoSync m_tempoSync;
		// Found again by a reboot while missing, on the message thread, where the reboot reads it
		std::optional<digiSpaceLib::Rom::Found> m_rom;
		std::atomic<int> m_currentProgram{0}; // the last factory memory, what the host sees
		std::atomic<int> m_currentPreset{0};  // what the panel shows: a factory memory or a user preset
		std::array<std::optional<digiSpaceLib::Patch>, size_t(FactoryPresetCount)> m_factoryPatches;
		bool m_factoryPatchesRead = false;
		std::vector<UserPreset> m_userPresets;

		JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DigiSpaceProcessor)
	};
}
