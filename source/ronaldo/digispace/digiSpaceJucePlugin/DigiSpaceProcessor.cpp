#include "DigiSpaceProcessor.h"

#include <algorithm>
#include <iterator>
#include <span>

#include "DigiSpaceController.h"
#include "DigiSpaceEditor.h"
#include "skins.h"
#include "BinaryData.h"
#include "baseLib/binarystream.h"

#include "digiSpaceLib/device.h"
#include "digiSpaceLib/patch.h"
#include "synthLib/deviceException.h"
#include "jucePluginLib/processorPropertiesInit.h"
#include "jucePluginEditorLib/pluginEditorState.h"
#include "jucePluginEditorLib/pluginEntry.h"

namespace digiSpaceJucePlugin
{
	namespace
	{
		juce::PropertiesFile::Options getConfigOptions()
		{
			juce::PropertiesFile::Options result;
			result.applicationName = "DSP56300Emulator_DigiSpace";
			result.filenameSuffix = ".settings";
			result.folderName = "DSP56300Emulator_DigiSpace";
			result.osxLibrarySubFolder = "Application Support/DSP56300Emulator_DigiSpace";
			return result;
		}

		juce::File getPresetFolder()
		{
			return getConfigOptions().getDefaultFile().getParentDirectory().getChildFile("Presets");
		}

		constexpr const char* g_presetExtension = ".dspreset";
		constexpr uint8_t g_presetMagic[4] = {'D', 'S', 'P', 'R'};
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

		constexpr const char* g_romMissing = "The RE-3 firmware 1.0.0 (a 32 KiB image or the A/B lane pair) was not found.";
	}

	DigiSpaceProcessor::DigiSpaceProcessor()
		: jucePluginEditorLib::Processor(
			BusesProperties()
				.withInput("Input", juce::AudioChannelSet::stereo(), true)
				.withOutput("Output", juce::AudioChannelSet::stereo(), true),
			::digiSpaceJucePlugin::getConfigOptions(), pluginLib::initProcessorProperties())
	{
		m_rom = digiSpaceLib::Rom::find();
		loadUserPresets();

		std::vector<double> times(digiSpaceLib::KnobMax + 1);
		for (unsigned i = 0; i < times.size(); ++i)
			times[i] = digiSpaceLib::repeatDelaySamples(i) / 32.0;
		m_tempoSync.add(uint8_t(digiSpaceLib::Param::RepeatRate), "RepeatRate", std::move(times));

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

	jucePluginEditorLib::PluginEditorState* DigiSpaceProcessor::createEditorState()
	{
		return new jucePluginEditorLib::PluginEditorStateT<DigiSpaceEditor>(*this, g_includedSkins);
	}

	synthLib::Device* DigiSpaceProcessor::newDevice(const synthLib::DeviceCreateParams& _params)
	{
		return new digiSpaceLib::Device(_params);
	}

	void DigiSpaceProcessor::getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const
	{
		pluginLib::Processor::getRemoteDeviceParams(_params);
		if (!m_rom)
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, g_romMissing);
		_params.romData = m_rom->data;
		_params.romName = m_rom->name;
	}

	std::vector<std::string> DigiSpaceProcessor::findNewFirmwareImages()
	{
		if (!m_rom)
			m_rom = digiSpaceLib::Rom::find();
		return {};
	}

	pluginLib::Controller* DigiSpaceProcessor::createController()
	{
		// The firmware takes no clock; keep the host's out of its MIDI input.
		getPlugin().setMidiClockEnabled(false);

		auto* controller = new DigiSpaceController(*this);
		for (const auto& control : m_tempoSync.controls())
		{
			auto* parameter = controller->getParameter(control->name, 0);
			control->apply = [parameter](int _value)
			{
				if (parameter && parameter->getUnnormalizedValue() != _value)
					parameter->setUnnormalizedValue(_value, pluginLib::Parameter::Origin::Unknown);
			};
			control->enabled = [controller] { return controller->getParameter("Mode", 0)->getUnnormalizedValue() < 3; };
		}
		return controller;
	}

	void DigiSpaceProcessor::setCurrentProgram(const int _index)
	{
		if (!isFactoryPreset(_index) || _index == m_currentPreset)
			return;
		recallPreset(_index);
	}

	std::optional<digiSpaceLib::Patch> DigiSpaceProcessor::getPresetPatch(const int _index)
	{
		if (isUserPreset(_index))
			return m_userPresets[size_t(_index - FactoryPresetCount)].patch;
		if (!isFactoryPreset(_index))
			return {};
		// Read once: the panel compares against the current preset several times a second
		if (!m_factoryPatchesRead && m_rom)
		{
			const digiSpaceLib::Rom rom(m_rom->data);
			for (size_t i = 0; i < m_factoryPatches.size(); ++i)
				m_factoryPatches[i] = rom.factoryMemory(i);
			m_factoryPatchesRead = true;
		}
		return m_factoryPatches[size_t(_index)];
	}

	bool DigiSpaceProcessor::recallPreset(const int _index)
	{
		const auto patch = getPresetPatch(_index);
		if (!patch)
			return false;
		m_currentPreset = _index;
		if (isFactoryPreset(_index))
			m_currentProgram = _index;
		static_cast<DigiSpaceController&>(getController()).recallMemory(*patch);
		return true;
	}

	void DigiSpaceProcessor::selectPreset(const int _index)
	{
		if (_index >= 0 && _index < getPresetCount())
			recallPreset(_index);
	}

	bool DigiSpaceProcessor::isCurrentPresetModified()
	{
		if (!hasController())
			return false;
		const auto preset = getPresetPatch(m_currentPreset);
		if (!preset)
			return false;
		const auto knobs = static_cast<DigiSpaceController&>(getController()).snapshot();
		// INPUT and DRY/WET follow the panel, not the preset: they are the last two parameters
		for (size_t i = 0; i < size_t(digiSpaceLib::Param::InputLevel); ++i)
		{
			const auto param = digiSpaceLib::Param(i);
			if ((*preset)[param] != knobs[param])
				return true;
		}
		return false;
	}

	std::string DigiSpaceProcessor::getPresetName(const int _index)
	{
		if (isUserPreset(_index))
			return m_userPresets[size_t(_index - FactoryPresetCount)].name;
		return getProgramName(_index).toStdString();
	}

	void DigiSpaceProcessor::loadUserPresets()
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
			const auto message = digiSpaceLib::remote::parse(
				std::span<const uint8_t>(bytes + sizeof(g_presetMagic) + 1, data.getSize() - sizeof(g_presetMagic) - 1));
			const auto* patch = message ? std::get_if<digiSpaceLib::Patch>(&*message) : nullptr;
			if (!patch)
				continue;
			m_userPresets.push_back({file.getFileNameWithoutExtension().toStdString(), *patch});
		}
		std::sort(m_userPresets.begin(), m_userPresets.end(), [](const UserPreset& _a, const UserPreset& _b)
		{
			return juce::String(_a.name).compareIgnoreCase(juce::String(_b.name)) < 0;
		});
	}

	std::string DigiSpaceProcessor::saveUserPreset(const std::string& _name)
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

		const auto sysex = digiSpaceLib::remote::makePatch(static_cast<DigiSpaceController&>(getController()).snapshot());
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

	bool DigiSpaceProcessor::deleteUserPreset(const int _index)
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

	const juce::String DigiSpaceProcessor::getProgramName(const int _index)
	{
		if (_index < 0 || _index >= getNumPrograms())
			return {};
		constexpr const char* names[] = {"SECHO-1", "SECHO-2", "SECHO-3", "RECHO-1", "RECHO-2"};
		return juce::String(names[_index / 5]) + " / " + juce::String(_index % 5 + 1);
	}

	void DigiSpaceProcessor::saveChunkData(baseLib::BinaryStream& _s)
	{
		jucePluginEditorLib::Processor::saveChunkData(_s);
		m_tempoSync.save(_s);
		{
			baseLib::ChunkWriter cw(_s, "DSPG", 1);
			_s.write(static_cast<uint8_t>(m_currentProgram));
		}
		// The user preset the panel shows, by name; none: the factory memory above
		baseLib::ChunkWriter cw(_s, "DSPU", 1);
		_s.write(isUserPreset(m_currentPreset) ? getPresetName(m_currentPreset) : std::string());
	}

	void DigiSpaceProcessor::loadChunkData(baseLib::ChunkReader& _cr)
	{
		jucePluginEditorLib::Processor::loadChunkData(_cr);
		m_tempoSync.load(_cr);
		_cr.add("DSPG", 1, [this](baseLib::BinaryStream& _bs, uint32_t)
		{
			const auto program = _bs.read<uint8_t>();
			if (program < getNumPrograms())
			{
				m_currentProgram = program;
				m_currentPreset = program;
			}
		});
		_cr.add("DSPU", 1, [this](baseLib::BinaryStream& _bs, uint32_t)
		{
			const auto name = _bs.readString();
			for (size_t i = 0; i < m_userPresets.size(); ++i)
			{
				if (!name.empty() && m_userPresets[i].name == name)
					m_currentPreset = FactoryPresetCount + int(i);
			}
		});
	}

	// The knobs rather than the device's patch: edits reach the device only while the host processes audio, and Logic
	// does not process an idle track, so a project saved before playback lost them.
	bool DigiSpaceProcessor::getStateForSaving(std::vector<uint8_t>& _state)
	{
		const auto start = _state.size();
		if (!jucePluginEditorLib::Processor::getStateForSaving(_state))
			return false;
		if (!hasController())
			return true;
		_state.resize(start + 2); // the framework header
		const auto patch = digiSpaceLib::remote::makePatch(static_cast<DigiSpaceController&>(getController()).snapshot());
		_state.insert(_state.end(), patch.begin(), patch.end());
		return true;
	}

	void DigiSpaceProcessor::getCurrentProgramStateInformation(juce::MemoryBlock& _data)
	{
		static_cast<juce::AudioProcessor&>(*this).getStateInformation(_data); // include tempo divisions in host preset files, too
	}
}

TUS_PLUGIN_ENTRY(digiSpaceJucePlugin::DigiSpaceProcessor)
