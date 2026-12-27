// Headless, deterministic renderer and stress tool for the JE-8086, through synthLib::Plugin as the plug-in uses it: the
// golden-render, timing and robustness tool of the review (no audio device, no GUI). Usage:
//   jeRender <rom> <home> <rate> <seconds> <scene> [out.wav]
// <home>/roms holds the SRAM image. <seconds> counts from the end of the boot (JE_BOOT seconds, default 9, not hashed).
// scene: p<0..127>  factory patch into the upper part    f<0..63>  factory performance    i  what the SRAM starts with
//        fuzz       malformed SysEx, each case in a child process    state  save and reload into a second instance
// From the environment, any combination:
//   JE_BLOCK=<n>  host block (256)      JE_LATENCY=<blocks>  plug-in latency setting (0)
//   JE_RATE=<sec>:<rate>  host rate changes there      JE_TRANSPORT=<sec>  the host stops / starts every <sec> seconds
//   JE_ENGINE=jit|interpreter      JE_RELEASE=<sec>  all notes are released there, the tail level is printed
//   JE_BEND=1  a pitch bend and mod wheel message every block    JE_STATS=1  frames the DSPs ran interpreted / compiled
//   JE_PROGRAMS=<sec>  the next preset every <sec> seconds while playing; the slowest blocks are printed
//   JE_SYNC=1  DSP kernels compile on the calling thread (profiling)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "jeLib/device.h"
#include "jeLib/je8086.h"
#include "jeLib/rom.h"
#include "jeLib/state.h"
#include "synthLib/plugin.h"

using namespace jeLib;

namespace
{
	double envNumber(const char* _name, const double _default) { const auto* e = getenv(_name); return e ? atof(e) : _default; }

	struct Unit
	{
		Unit(const Rom& _rom, const std::string& _home, const float _rate, const uint32_t _block)
		{
			synthLib::DeviceCreateParams params;
			params.romData = _rom.getData();
			params.romName = _rom.getName();
			params.homePath = _home;
			params.hostSamplerate = params.preferredSamplerate = _rate;
			device = std::make_unique<Device>(params);
			plugin = std::make_unique<synthLib::Plugin>(device.get(), [](synthLib::Device*) {});
			plugin->setHostSamplerate(_rate, 0.0f);
			plugin->setBlockSize(_block);
			plugin->setLatencyBlocks(static_cast<uint32_t>(envNumber("JE_LATENCY", 0)));
			if (const auto* e = getenv("JE_ENGINE"))
				device->getJe8086().setEspEngine(!strcmp(e, "interpreter") ? esp::Engine::Interpreter : esp::Engine::Jit);
			if (getenv("JE_SYNC"))
				device->getJe8086().forEachEsp([](const auto& _asic) { const_cast<std::decay_t<decltype(_asic)>&>(_asic).setBackgroundCompile(false); });
			resize(_block);
			rate = _rate;
		}

		void resize(const uint32_t _block) { block = _block; for (auto& o : out) o.assign(_block, 0.0f); }

		void midi(const uint8_t _a, const uint8_t _b, const uint8_t _c, const uint32_t _offset = 0) const
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Host, _a, _b, _c, _offset);
			plugin->addMidiEvent(e);
		}

		void sysex(const synthLib::SysexBuffer& _s, const synthLib::MidiEventSource _source = synthLib::MidiEventSource::Host) const
		{
			synthLib::SMidiEvent e(_source);
			e.sysex = _s;
			plugin->addMidiEvent(e);
		}

		void process(const uint32_t _n, const bool _playing = false)
		{
			synthLib::TAudioInputs in{};
			synthLib::TAudioOutputs outs{};
			outs[0] = out[0].data(); outs[1] = out[1].data();
			plugin->process(in, outs, _n, 120.0f, ppq, _playing, true);
			if (_playing)
				ppq += _n / rate * 2.0;
			midiOut.clear();
			plugin->getMidiOut(midiOut);
			midiOutCount += midiOut.size();
		}

		void run(const double _seconds)
		{
			for (auto left = static_cast<size_t>(_seconds * rate); left;)
			{
				const auto n = static_cast<uint32_t>(std::min<size_t>(left, block));
				process(n);
				left -= n;
			}
		}

		std::unique_ptr<Device> device;
		std::unique_ptr<synthLib::Plugin> plugin;
		std::vector<float> out[2];
		std::vector<synthLib::SMidiEvent> midiOut;
		size_t midiOutCount = 0;
		uint32_t block = 0;
		double rate = 0, ppq = 0;
	};

	// a preset of the ROM, moved to the temp performance as Controller::createSingleMessages() does it
	void loadPreset(const Unit& _u, const Rom& _rom, const std::string& _scene)
	{
		std::vector<std::vector<Rom::Preset>> banks;
		if (!_rom.getPresets(banks))
			return;
		const bool performance = _scene[0] == 'f';
		size_t index = static_cast<size_t>(atoi(_scene.c_str() + 1));
		for (const auto& bank : banks)
			for (const auto& preset : bank)
			{
				if (preset.empty() || (State::getAddressArea(preset.front()) == AddressArea::UserPerformance) != performance)
					continue;
				if (index--)
					continue;
				for (auto s : preset)
				{
					const auto addr = static_cast<uint32_t>(State::getAddress(s));
					const auto local = performance
						? addr & static_cast<uint32_t>(UserPerformanceArea::BlockMask)
						: static_cast<uint32_t>(PerformanceData::PatchUpper) | (addr & static_cast<uint32_t>(UserPatchArea::BlockMask));
					State::setAddress(s, static_cast<uint32_t>(AddressArea::PerformanceTemp) | local);
					State::updateChecksum(s);
					_u.sysex(s);
				}
				return;
			}
		puts("preset not found");
		exit(2);
	}

	void requestState(const Unit& _u)
	{
		_u.sysex(State::createSystemRequest(), synthLib::MidiEventSource::Editor);
		_u.sysex(State::createPerformanceRequest(AddressArea::PerformanceTemp, UserPerformanceArea::UserPerformance01), synthLib::MidiEventSource::Editor);
	}

	uint64_t fnv(uint64_t _h, const void* _d, const size_t _n)
	{
		for (size_t i = 0; i < _n; ++i) { _h ^= static_cast<const uint8_t*>(_d)[i]; _h *= 1099511628211ull; }
		return _h;
	}

	int fuzz(const Rom& _rom, const std::string& _home)
	{
#ifndef _WIN32
		int failed = 0, cases = 0;
		const uint32_t areas[] = {static_cast<uint32_t>(AddressArea::System), static_cast<uint32_t>(AddressArea::PerformanceTemp),
			static_cast<uint32_t>(AddressArea::PerformanceTemp) | static_cast<uint32_t>(PerformanceData::PatchUpper)};
		// every truncation of a DT1 and an RQ1, the F7 kept or lost
		for (const auto area : areas) for (const uint8_t cmd : {0x11, 0x12}) for (const bool eox : {true, false})
			for (size_t length = 1; length <= 16; ++length)
			{
				synthLib::SysexBuffer s = {0xf0, 0x41, 0x10, 0x00, 0x06, cmd};
				for (int i = 3; i >= 0; --i) s.push_back(static_cast<uint8_t>((area >> (8 * i)) & 0x7f));
				s.resize(16, 1);
				s.resize(length);
				if (eox && length > 1) s.back() = 0xf7;
				++cases;
				fflush(stdout);
				const auto child = fork();
				if (!child)
				{
					alarm(20);
					State state;
					state.receive(s);
					std::vector<synthLib::SMidiEvent> r;
					r.emplace_back(synthLib::MidiEventSource::Device);
					state.createSystemDump(r.back());
					state.createTempPerformanceDumps(r);
					State::getName(s);
					State::createReplyMatcher(s);
					_exit(0);
				}
				int status = 0;
				waitpid(child, &status, 0);
				if (!WIFEXITED(status) || WEXITSTATUS(status))
				{
					++failed;
					printf("FAIL state area=%08x cmd=%02x eox=%d length=%zu %s %d\n", area, cmd, eox, length, WIFSIGNALED(status) ? "signal" : "exit", WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
				}
			}
		// a corrupt saved state through the whole plug-in: truncated and with random bytes, then the unit has to play
		for (int c = 0; c < 6; ++c)
		{
			++cases;
			fflush(stdout);
			const auto child = fork();
			if (!child)
			{
				alarm(240);
				Unit u(_rom, _home, 48000, 256);
				u.run(9);
				requestState(u);
				u.run(3);
				std::vector<uint8_t> st;
				u.plugin->getState(st, synthLib::StateTypeGlobal);
				uint32_t x = 12345u + static_cast<uint32_t>(c);
				if (c < 3) st.resize(st.size() * static_cast<size_t>(c + 1) / 4);
				else for (int i = 0; i < 200; ++i) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; st[x % st.size()] = static_cast<uint8_t>(x >> 24); }
				u.plugin->setState(st);
				u.run(2);
				loadPreset(u, _rom, "f0");
				u.run(1);
				u.midi(0x90, 60, 100);
				float peak = 0;
				for (int b = 0; b < 200; ++b) { u.process(256); for (const auto v : u.out[0]) peak = std::max(peak, std::fabs(v)); }
				_exit(peak > 0.0001f && peak < 24.0f ? 0 : 9);
			}
			int status = 0;
			waitpid(child, &status, 0);
			if (!WIFEXITED(status) || WEXITSTATUS(status))
			{
				++failed;
				printf("FAIL corrupt state case %d: %s %d\n", c, WIFSIGNALED(status) ? "signal" : "exit", WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
			}
		}
		printf("fuzz cases=%d failed=%d\n", cases, failed);
		return failed ? 1 : 0;
#else
		return 0;
#endif
	}

	float peakOf(Unit& _u, const int _blocks)
	{
		float peak = 0;
		for (int b = 0; b < _blocks; ++b) { _u.process(_u.block); for (const auto v : _u.out[0]) peak = std::max(peak, std::fabs(v)); }
		return peak;
	}

	std::vector<uint8_t> saved(const Unit& _u)
	{
		std::vector<uint8_t> s;
		if (!_u.plugin->getState(s, synthLib::StateTypeGlobal)) s.clear();
		return s;
	}

	int stateTest(const Rom& _rom, const std::string& _home)
	{
		int bad = 0;
		const auto check = [&](const bool _ok, const char* _what) { printf("%s %s\n", _ok ? "ok  " : "FAIL", _what); bad += !_ok; };
		const auto volume = [](const Unit& _u, const int _v)
		{
			std::vector<synthLib::SMidiEvent> e;
			synthLib::fp::sendParam(e, 6, 0, _v);
			for (const auto& m : e) _u.sysex(m.sysex, synthLib::MidiEventSource::Editor);
		};

		for (const char* preset : {"f0", "f17", "p40"})
		{
			Unit a(_rom, _home, 48000, 256);
			a.run(9);
			loadPreset(a, _rom, preset);
			a.run(1);
			requestState(a);
			a.run(3);
			const auto before = saved(a);
			a.sysex(State::createParameterChange(PerformanceData::PatchUpper, static_cast<Patch>(0x1c), 77), synthLib::MidiEventSource::Editor);
			volume(a, 92);
			a.run(1);
			const auto sa = saved(a);
			check(sa.size() > 600 && sa != before, "the edits are in a full state");

			Unit b(_rom, _home, 48000, 256);
			check(b.plugin->setState(sa), "state accepted");
			check(saved(b) == sa, "saved again before any audio ran");
			b.run(12);

			// what the firmware itself holds: its answers alone, in a mirror that has seen nothing else
			State mirror;
			size_t replies = 0;
			requestState(b);
			for (int i = 0; i < 600; ++i)
			{
				b.process(256);
				for (const auto& e : b.midiOut) if (e.source == synthLib::MidiEventSource::Device && mirror.receive(e.sysex)) ++replies;
			}
			std::vector<synthLib::SMidiEvent> dumps;
			dumps.emplace_back(synthLib::MidiEventSource::Device);
			check(mirror.createSystemDump(dumps.back()) && mirror.createTempPerformanceDumps(dumps) && replies > 4, "the firmware answered");
			bool all = true;
			for (const auto& d : dumps)
				all &= std::search(sa.begin(), sa.end(), d.sysex.begin(), d.sysex.end()) != sa.end();
			check(all, "the firmware holds what was saved");
			check(saved(b) == sa, "saved again after it");
		}
		{
			int drift = 0;
			Unit a(_rom, _home, 48000, 256);
			for (int v = 0; v <= 2400; v += 1)
			{
				volume(a, v);
				const auto s = saved(a);
				a.plugin->setState(s);
				drift += saved(a) != s;
				std::vector<synthLib::SMidiEvent> e;
				synthLib::fp::sendParam(e, 6, 0, v);
				drift += std::search(s.begin(), s.end(), e[0].sysex.begin(), e[0].sysex.end()) == s.end();
			}
			printf("master volume: %d of 2401 settings change\n", drift);
			check(!drift, "master volume survives a save");
		}
		{
			Unit a(_rom, _home, 48000, 256);
			a.run(0.5);
			volume(a, 300);
			loadPreset(a, _rom, "p40");
			const auto s = saved(a);
			// the patch as it was sent, looked for in the state
			std::vector<std::vector<Rom::Preset>> banks;
			_rom.getPresets(banks);
			const auto& patch = banks[0][40].front();
			const auto has = [&patch](const std::vector<uint8_t>& _s) { return std::search(_s.begin(), _s.end(), patch.begin() + 10, patch.end() - 2) != _s.end(); };
			printf("state saved during the boot: %zu bytes, the patch has %zu\n", s.size(), patch.size());
			check(has(s), "saved during the boot: the patch is there");
			Unit b(_rom, _home, 48000, 256);
			b.plugin->setState(s);
			b.run(9);
			requestState(b);
			b.run(3);
			const auto t = saved(b);
			std::vector<synthLib::SMidiEvent> e;
			synthLib::fp::sendParam(e, 6, 0, 300);
			check(std::search(t.begin(), t.end(), e[0].sysex.begin(), e[0].sysex.end()) != t.end() && t.size() > 600 && has(t), "volume and patch come back");
		}
		{
			Unit a(_rom, _home, 48000, 256);
			a.run(10);
			volume(a, 0x7fffffff);
			a.midi(0x90, 60, 127);
			const auto peak = peakOf(a, 200);
			printf("absurd volume: peak %.3f\n", peak);
			check(peak > 0.001f && peak < 24.0f, "an absurd volume is limited");
		}
		return bad ? 1 : 0;
	}
}

int main(const int _argc, char** _argv)
{
	if (_argc < 6)
	{
		puts("usage: jeRender <rom> <home> <rate> <seconds> <scene> [out.wav]");
		return 2;
	}

	const Rom rom{std::string(_argv[1])};
	if (!rom.isValid()) { puts("rom not valid"); return 2; }

	const std::string home = _argv[2], scene = _argv[5];
	double rate = atof(_argv[3]);
	const double seconds = atof(_argv[4]);

	try
	{
		if (scene == "fuzz") return fuzz(rom, home);
		if (scene == "state") return stateTest(rom, home);

		const auto block = static_cast<uint32_t>(envNumber("JE_BLOCK", 256));
		Unit u(rom, home, static_cast<float>(rate), block);
		// whole blocks of any size end on the same sample
		u.run(envNumber("JE_BOOT", 9));
		if (scene[0] != 'i')
			loadPreset(u, rom, scene);
		u.run(1);

		double rateAt = -1, rateTo = 0;
		if (const auto* e = getenv("JE_RATE")) sscanf(e, "%lf:%lf", &rateAt, &rateTo);
		const double release = envNumber("JE_RELEASE", -1), transport = envNumber("JE_TRANSPORT", 0);
		const bool bend = getenv("JE_BEND") != nullptr;
		const double programs = envNumber("JE_PROGRAMS", 0);
		int program = 0;
		std::vector<double> load;	// of each block: its time over its length

		// a chord on, off after 0.6 s, the next one after 1 s. Events carry their sample, so they land alike for any block
		struct Note { double t; uint8_t a, b, c; };
		std::vector<Note> notes;
		for (int i = 0; i < static_cast<int>(seconds); ++i)
			for (const int k : {0, 7, 12, 16})
			{
				if (release >= 0 && i + 0.013 >= release) continue;
				const auto n = static_cast<uint8_t>(48 + k + (i * 5) % 12);
				notes.push_back({i + 0.013, 0x90, n, static_cast<uint8_t>(70 + 13 * (i % 4))});
			}
		for (const auto& n : std::vector<Note>(notes))
			notes.push_back({release >= 0 ? std::min(n.t + 0.6, release) : n.t + 0.6, 0x80, n.b, 0});
		std::stable_sort(notes.begin(), notes.end(), [](const Note& _a, const Note& _b) { return _a.t < _b.t; });

		uint64_t hash = 1469598103934665603ull;
		double peak = 0, sum = 0, tail = 0, t = 0;
		size_t nonFinite = 0, next = 0, blocks = 0, frames = 0;
		std::vector<float> all;
		const auto wall = std::chrono::steady_clock::now();
		for (size_t left = static_cast<size_t>(seconds * rate); left;)
		{
			if (rateAt >= 0 && t >= rateAt)
			{
				rate = u.rate = rateTo; rateAt = -1;
				u.plugin->setHostSamplerate(static_cast<float>(rate), 0.0f);
				left = static_cast<size_t>((seconds - t) * rate);
			}
			const auto n = static_cast<uint32_t>(std::min<size_t>(left, block));
			// the first sample at or behind the note's time; one that falls on the block end belongs to the next block
			for (; next < notes.size(); ++next)
			{
				const auto& e = notes[next];
				const auto offset = std::max(0.0, std::ceil((e.t - t) * rate - 1e-6));
				if (offset >= n)
					break;
				u.midi(e.a, e.b, e.c, static_cast<uint32_t>(offset));
			}
			if (bend)
			{
				u.midi(0xe0, 0, static_cast<uint8_t>(blocks * 7 % 128));
				u.midi(0xb0, 1, static_cast<uint8_t>(blocks * 3 % 128));
			}
			if (programs > 0 && t >= programs * (program + 1))
				loadPreset(u, rom, scene.substr(0, 1) + std::to_string(++program));
			const auto blockStart = std::chrono::steady_clock::now();
			u.process(n, transport > 0 && static_cast<int>(t / transport) % 2 == 1);
			load.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now() - blockStart).count() * rate / n);
			for (uint32_t i = 0; i < n; ++i)
				for (const auto& o : u.out)
				{
					uint32_t bits; memcpy(&bits, &o[i], 4);
					hash = fnv(hash, &bits, 4);
					if ((bits & 0x7f800000u) == 0x7f800000u) { ++nonFinite; continue; }	// isfinite is folded away by -ffast-math
					const double v = std::fabs(o[i]);
					peak = std::max(peak, v); sum += v * v;
					if (left - n < rate / 2) tail = std::max(tail, v);
					if (_argc > 6) all.push_back(o[i]);
				}
			t += n / rate; left -= n; ++blocks; frames += n;
		}
		const double cpu = std::chrono::duration<double>(std::chrono::steady_clock::now() - wall).count();
		if (_argc > 6)
			if (auto* f = fopen(_argv[6], "wb")) { fwrite(all.data(), 4, all.size(), f); fclose(f); }	// raw float stereo
		printf("scene=%s hash=%016llx peak=%.5f rms=%.5f tail=%.6f nonfinite=%zu latency=%u midiout=%zu realtime=%.1f%%\n", scene.c_str(), static_cast<unsigned long long>(hash),
			peak, std::sqrt(sum / static_cast<double>(2 * frames)), tail, nonFinite, u.plugin->getLatencyMidiToOutput(), u.midiOutCount, 100.0 * cpu / seconds);
		if (programs > 0)
		{
			const auto over = std::count_if(load.begin(), load.end(), [](const double _l) { return _l > 1.0; });
			std::sort(load.rbegin(), load.rend());
			printf("  %d presets, %zu blocks, over real time: %zu, slowest %.2f %.2f %.2f, median %.2f\n", program, load.size(), static_cast<size_t>(over), load[0], load[1], load[2], load[load.size() / 2]);
		}
		if (getenv("JE_STATS"))
			u.device->getJe8086().forEachEsp([](const auto& _asic)
			{
				const auto& s = _asic.statistics();
				printf("  ESP frames interpreted=%llu native=%llu compiles=%llu adopted=%llu failed=%llu reused=%llu\n", static_cast<unsigned long long>(s.interpreted),
					static_cast<unsigned long long>(s.native), static_cast<unsigned long long>(s.compiles), static_cast<unsigned long long>(s.adopted), static_cast<unsigned long long>(s.failed), static_cast<unsigned long long>(s.reused));
			});
		return nonFinite ? 1 : 0;
	}
	catch (const std::exception& e)
	{
		printf("error: %s\n", e.what());
		return 3;
	}
}
