#include "CandyVerbProcessor.h"

#include <algorithm>
#include <iterator>
#include <span>

#include "CandyVerbController.h"
#include "CandyVerbEditor.h"
#include "skins.h"
#include "BinaryData.h"

#include "candyVerbLib/device.h"
#include "candyVerbLib/patch.h"
#include "baseLib/binarystream.h"
#include "synthLib/deviceException.h"
#include "jucePluginLib/processorPropertiesInit.h"
#include "jucePluginEditorLib/pluginEditorState.h"
#include "jucePluginEditorLib/pluginEntry.h"

namespace candyVerbJucePlugin
{
	namespace
	{
		juce::PropertiesFile::Options getConfigOptions()
		{
			juce::PropertiesFile::Options result;
			result.applicationName = "DSP56300Emulator_CandyVerb";
			result.filenameSuffix = ".settings";
			result.folderName = "DSP56300Emulator_CandyVerb";
			result.osxLibrarySubFolder = "Application Support/DSP56300Emulator_CandyVerb";
			return result;
		}

		juce::File getPresetFolder()
		{
			return getConfigOptions().getDefaultFile().getParentDirectory().getChildFile("Presets");
		}

		constexpr const char* g_presetExtension = ".cvpreset";
		constexpr uint8_t g_presetMagic[4] = {'C', 'V', 'P', 'R'};
		constexpr uint8_t g_presetVersion = 1;
		constexpr size_t g_maxPresetNameLength = 32;

		// What a file name can carry on every system; empty if nothing is left
		juce::String cleanPresetName(const std::string& _name)
		{
			const auto raw = juce::String::fromUTF8(_name.c_str());
			const juce::String forbidden("/\\:*?\"<>|");
			juce::String name;
			for (const auto c : raw)
			{
				if (c >= 32 && c != 127 && forbidden.indexOfChar(c) < 0)
					name += juce::String::charToString(c);
			}
			name = name.trim();
			while (name.startsWithChar('.'))
				name = name.substring(1).trim();
			return name.substring(0, int(g_maxPresetNameLength)).trim();
		}

		constexpr const char* g_romMissing = "The DEP-5 firmware 1.6 (a 32 KiB image or the two 16 KiB EPROM dumps) was not found.";
	}

	CandyVerbProcessor::CandyVerbProcessor()
		: jucePluginEditorLib::Processor(
			BusesProperties()
				.withInput("Input", juce::AudioChannelSet::stereo(), true)
				.withOutput("Output", juce::AudioChannelSet::stereo(), true),
			::candyVerbJucePlugin::getConfigOptions(), pluginLib::initProcessorProperties())
	{
		m_rom = candyVerbLib::Rom::find();
		loadUserPresets();

		if (m_rom)
		{
			const auto word = [&](unsigned _address) { return m_rom->data[_address] | m_rom->data[_address + 1] << 8; };
			const auto add = [&](candyVerbLib::Param _param, const char* _name, unsigned _table, bool _rate = false)
			{
				std::vector<double> times(256);
				for (unsigned i = 0; i < times.size(); ++i)
					times[i] = _rate ? (m_rom->data[_table + i] ? 10000.0 / m_rom->data[_table + i] : INFINITY)
						: word(_table + 2 * i);
				m_tempoSync.add(uint8_t(_param), _name, std::move(times));
			};
			add(candyVerbLib::Param::DelayTime, "DelayTime", 0x3ce6);
			add(candyVerbLib::Param::PreDelay, "PreDelay", 0x34e6);
			add(candyVerbLib::Param::GateTime, "GateTime", 0x38e6);
			add(candyVerbLib::Param::ChorusRate, "ChorusRate", 0x30e6, true);
		}

		// An effect with a handful of knobs: no region locking, no MIDI devices of its own, no routing matrix, no MIDI
		// learn (the host automates the parameters), and no DSP bridge (no DSP56300 to run remotely). Before
		// getController(), which would create the MIDI learn translator.
		Features features;
		features.lockRegions = false;
		features.physicalMidiPorts = false;
		features.midiRoutingMatrix = false;
		features.midiLearn = false;
		features.dspBridge = false;
		setFeatures(features);

		setResamplerMode(synthLib::Resampler::Mode::MameHq);
	}

	jucePluginEditorLib::PluginEditorState* CandyVerbProcessor::createEditorState()
	{
		return new jucePluginEditorLib::PluginEditorStateT<CandyVerbEditor>(*this, g_includedSkins);
	}

	synthLib::Device* CandyVerbProcessor::newDevice(const synthLib::DeviceCreateParams& _params)
	{
		return new candyVerbLib::Device(_params);
	}

	void CandyVerbProcessor::getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const
	{
		pluginLib::Processor::getRemoteDeviceParams(_params);
		if (!m_rom)
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, g_romMissing);
		_params.romData = m_rom->data;
		_params.romName = m_rom->name;
	}

	std::vector<std::string> CandyVerbProcessor::findNewFirmwareImages()
	{
		if (!m_rom)
			m_rom = candyVerbLib::Rom::find();
		return {};
	}

	pluginLib::Controller* CandyVerbProcessor::createController()
	{
		// The firmware takes no clock; keep the host's out of its MIDI input.
		getPlugin().setMidiClockEnabled(false);

		auto* controller = new CandyVerbController(*this);
		for (const auto& control : m_tempoSync.controls())
		{
			auto* parameter = controller->getParameter(control->name, 0);
			control->enabled = [controller, id = candyVerbLib::Param(control->parameter)]
			{
				const int algorithm = controller->getParameter("Algorithm", 0)->getUnnormalizedValue();
				if (id == candyVerbLib::Param::ChorusRate)
					return algorithm != 1 && algorithm != 6;
				if (id == candyVerbLib::Param::DelayTime)
					return algorithm == 9;
				if (id == candyVerbLib::Param::GateTime)
					return (algorithm >= 6 && algorithm <= 8) || algorithm == 10;
				return algorithm != 0 && algorithm != 9;
			};
			control->apply = [parameter](int _value)
			{
				if (parameter && parameter->getUnnormalizedValue() != _value)
					parameter->setUnnormalizedValue(_value, pluginLib::Parameter::Origin::Unknown);
			};
		}
		return controller;
	}

	int CandyVerbProcessor::getNumPrograms()
	{
		return static_cast<int>(candyVerbLib::sysex::MemoryCount);
	}

	// The current program is not loaded again: hosts re-apply it after restoring a state (JUCE's VST3 wrapper has the
	// same rule), which would replace an edited patch with the factory memory.
	void CandyVerbProcessor::setCurrentProgram(const int _index)
	{
		if (!isFactoryPreset(_index) || _index == m_currentPreset || !m_rom)
			return;
		recallPreset(_index);
	}

	std::optional<candyVerbLib::Patch> CandyVerbProcessor::getPresetPatch(const int _index)
	{
		if (isUserPreset(_index))
			return m_userPresets[size_t(_index - FactoryPresetCount)].patch;
		if (!isFactoryPreset(_index))
			return {};
		// Read once: the panel compares against the current preset several times a second
		if (!m_factoryPatchesRead && m_rom)
		{
			const candyVerbLib::Rom rom(m_rom->data);
			for (size_t i = 0; i < m_factoryPatches.size(); ++i)
			{
				if (const auto memory = rom.factoryMemory(i))
				{
					candyVerbLib::Patch patch;
					patch.recall(*memory);
					m_factoryPatches[i] = patch;
				}
			}
			m_factoryPatchesRead = true;
		}
		return m_factoryPatches[size_t(_index)];
	}

	bool CandyVerbProcessor::recallPreset(const int _index)
	{
		const auto patch = getPresetPatch(_index);
		if (!patch)
			return false;
		m_currentPreset = _index;
		if (isFactoryPreset(_index))
			m_currentProgram = _index;
		static_cast<CandyVerbController&>(getController()).recallPatch(*patch);
		return true;
	}

	void CandyVerbProcessor::selectPreset(const int _index)
	{
		if (_index >= 0 && _index < getPresetCount())
			recallPreset(_index);
	}

	// By what the firmware is sent, so a function the algorithm does not use cannot make the preset look edited
	bool CandyVerbProcessor::isCurrentPresetModified()
	{
		if (!hasController())
			return false;
		const auto preset = getPresetPatch(m_currentPreset);
		if (!preset)
			return false;
		const auto knobs = static_cast<CandyVerbController&>(getController()).snapshot();
		return preset->toApr() != knobs.toApr();
	}

	std::string CandyVerbProcessor::getPresetName(const int _index)
	{
		if (isUserPreset(_index))
			return m_userPresets[size_t(_index - FactoryPresetCount)].name;
		const auto number = _index + 1;
		return (number < 10 ? "0" : "") + std::to_string(number) + " " + getProgramName(_index).toStdString();
	}

	void CandyVerbProcessor::loadUserPresets()
	{
		m_userPresets.clear();
		const auto folder = getPresetFolder();
		if (!folder.isDirectory())
			return;
		for (const auto& file : folder.findChildFiles(juce::File::findFiles, false, juce::String("*") + g_presetExtension))
		{
			juce::MemoryBlock data;
			if (!file.loadFileAsData(data) || data.getSize() <= sizeof(g_presetMagic) + 1)
				continue;
			const auto* bytes = static_cast<const uint8_t*>(data.getData());
			if (!std::equal(std::begin(g_presetMagic), std::end(g_presetMagic), bytes) || bytes[sizeof(g_presetMagic)] != g_presetVersion)
				continue;
			const auto message = candyVerbLib::remote::parse(
				std::span<const uint8_t>(bytes + sizeof(g_presetMagic) + 1, data.getSize() - sizeof(g_presetMagic) - 1));
			const auto* patch = message ? std::get_if<candyVerbLib::Patch>(&*message) : nullptr;
			if (!patch)
				continue;
			m_userPresets.push_back({file.getFileNameWithoutExtension().toStdString(), *patch});
		}
		std::sort(m_userPresets.begin(), m_userPresets.end(), [](const UserPreset& _a, const UserPreset& _b)
		{
			return juce::String(_a.name).compareIgnoreCase(juce::String(_b.name)) < 0;
		});
	}

	std::string CandyVerbProcessor::saveUserPreset(const std::string& _name)
	{
		if (!hasController())
			return {};
		const auto base = cleanPresetName(_name);
		if (base.isEmpty())
			return {};

		// Only the preset that is current is overwritten by its own name; any other taken name gets a number
		const auto current = m_currentPreset.load();
		const auto exists = [this](const juce::String& _candidate)
		{
			return std::any_of(m_userPresets.begin(), m_userPresets.end(), [&](const UserPreset& _p)
			{
				return juce::String(_p.name).equalsIgnoreCase(_candidate);
			});
		};
		const auto currentName = isUserPreset(current) ? juce::String(getPresetName(current)) : juce::String();
		auto name = base;
		for (int n = 2; exists(name) && !name.equalsIgnoreCase(currentName); ++n)
		{
			const auto suffix = " " + juce::String(n);
			name = base.substring(0, int(g_maxPresetNameLength) - suffix.length()).trim() + suffix;
		}

		const auto sysex = candyVerbLib::remote::makePatch(static_cast<CandyVerbController&>(getController()).snapshot());
		std::vector<uint8_t> bytes(std::begin(g_presetMagic), std::end(g_presetMagic));
		bytes.push_back(g_presetVersion);
		bytes.insert(bytes.end(), sysex.begin(), sysex.end());

		const auto folder = getPresetFolder();
		if (!folder.createDirectory().wasOk())
			return {};
		if (!folder.getChildFile(name + g_presetExtension).replaceWithData(bytes.data(), bytes.size()))
			return {};

		loadUserPresets();
		for (size_t i = 0; i < m_userPresets.size(); ++i)
		{
			if (juce::String(m_userPresets[i].name).equalsIgnoreCase(name))
				m_currentPreset = FactoryPresetCount + int(i);
		}
		return name.toStdString();
	}

	bool CandyVerbProcessor::deleteUserPreset(const int _index)
	{
		if (!isUserPreset(_index))
			return false;
		const auto name = m_userPresets[size_t(_index - FactoryPresetCount)].name;
		if (!getPresetFolder().getChildFile(juce::String(name) + g_presetExtension).deleteFile())
			return false;
		loadUserPresets();
		// Stay where the list was: the preset that took its place, or the last one
		recallPreset(getPresetCount() > FactoryPresetCount ? std::min(_index, getPresetCount() - 1) : int(m_currentProgram));
		return true;
	}

	const juce::String CandyVerbProcessor::getProgramName(const int _index)
	{
		const auto name = candyVerbLib::factoryMemoryName(static_cast<size_t>(std::max(_index, 0)));
		return juce::String(name.data(), name.size());
	}

	// The knobs rather than the device's patch: edits reach the device only while the host processes audio, and Logic
	// does not process an idle track, so a project saved before playback lost them.
	bool CandyVerbProcessor::getStateForSaving(std::vector<uint8_t>& _state)
	{
		const auto start = _state.size();
		if (!jucePluginEditorLib::Processor::getStateForSaving(_state))
			return false;
		if (!hasController())
			return true;
		_state.resize(start + 2); // the framework header
		const auto patch = candyVerbLib::remote::makePatch(static_cast<CandyVerbController&>(getController()).snapshot());
		_state.insert(_state.end(), patch.begin(), patch.end());
		return true;
	}

	void CandyVerbProcessor::getCurrentProgramStateInformation(juce::MemoryBlock& _data)
	{
		static_cast<juce::AudioProcessor&>(*this).getStateInformation(_data); // include tempo divisions in host preset files, too
	}

	void CandyVerbProcessor::saveChunkData(baseLib::BinaryStream& _s)
	{
		jucePluginEditorLib::Processor::saveChunkData(_s);
		m_tempoSync.save(_s);
		{
			baseLib::ChunkWriter cw(_s, "CVPG", 1);
			_s.write(static_cast<uint8_t>(m_currentProgram));
		}
		// The user preset the panel shows, by name; none: the factory memory above
		baseLib::ChunkWriter cw(_s, "CVPU", 1);
		_s.write(isUserPreset(m_currentPreset) ? getPresetName(m_currentPreset) : std::string());
	}

	void CandyVerbProcessor::loadChunkData(baseLib::ChunkReader& _cr)
	{
		jucePluginEditorLib::Processor::loadChunkData(_cr);
		m_tempoSync.load(_cr);
		_cr.add("CVPG", 1, [this](baseLib::BinaryStream& _bs, uint32_t)
		{
			const auto program = _bs.read<uint8_t>();
			if (program < getNumPrograms())
			{
				m_currentProgram = program; // the state carries the patch itself
				m_currentPreset = program;
			}
		});
		_cr.add("CVPU", 1, [this](baseLib::BinaryStream& _bs, uint32_t)
		{
			const auto name = _bs.readString();
			for (size_t i = 0; i < m_userPresets.size(); ++i)
			{
				if (!name.empty() && m_userPresets[i].name == name)
					m_currentPreset = FactoryPresetCount + int(i);
			}
		});
	}
}

TUS_PLUGIN_ENTRY(candyVerbJucePlugin::CandyVerbProcessor)
