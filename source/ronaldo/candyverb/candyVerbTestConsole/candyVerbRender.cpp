// Headless, deterministic renderer for the CandyVerb device: the golden-render and timing tool for the review
// (no audio device, no GUI). Usage:
//   candyVerbRender <romFolderOrFile> <rate> <seconds> <scene> [out.wav]
// scene: m<0..98>   factory memory n (displayed n+1)
//        a<algorithm 0..10>:<reverbType 0..21>:<input>:<balance>   a plain patch of that algorithm
// Stress modes, from the environment (any combination, all deterministic):
//   CV_BLOCK=<n>          host block size (default 256)
//   CV_RATE=<sec>:<rate>  switch the sample rate to <rate> after <sec> seconds (the host rate changes mid-run)
//   CV_SWEEP=1            every block, move one knob through its whole range (the knob changes with the block)
//   CV_SILENT=<sec>       the input is silent from <sec> on, so what follows is the echo and reverb tail
//   CV_TRANSPORT=<sec>    every <sec> seconds the host stops and starts again (reset on transport on)
//   CV_STEADY=1           a steady input (sine and noise at a fixed level, no plucks): a gap in the output shows
//   CV_MEMORY=<sec>:<n>   recall factory memory n after <sec> seconds, as the editor does (one patch message)
// The input is a fixed synthetic stereo programme (noise plucks and a sine, from a fixed PRNG), so a hash printed
// here changes only when the output changes.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "candyVerbLib/device.h"
#include "candyVerbLib/patch.h"
#include "candyVerbLib/rom.h"

namespace
{
	struct Prng
	{
		uint32_t s = 0x1234567u;
		float next() // -1..1
		{
			s ^= s << 13; s ^= s >> 17; s ^= s << 5;
			return float(int32_t(s)) / 2147483648.0f;
		}
	};

	void writeWav(const char* _path, const std::vector<float>& _interleaved, uint32_t _rate)
	{
		FILE* f = fopen(_path, "wb");
		if (!f)
			return;
		const uint32_t bytes = uint32_t(_interleaved.size() * 4);
		const uint16_t fmt = 3, ch = 2, bits = 32, align = 8;
		const uint32_t byteRate = _rate * 8, fmtSize = 16, riff = 36 + bytes;
		fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmtSize, 4, 1, f);
		fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&_rate, 4, 1, f); fwrite(&byteRate, 4, 1, f);
		fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
		fwrite(_interleaved.data(), 4, _interleaved.size(), f);
		fclose(f);
	}
}

int main(int _argc, char** _argv)
{
	if (_argc < 5)
	{
		puts("usage: candyVerbRender <rom> <rate> <seconds> <scene> [out.wav]");
		return 2;
	}
	const std::string romPath = _argv[1];
	const uint32_t rate = uint32_t(atoi(_argv[2]));
	const double seconds = atof(_argv[3]);
	const std::string scene = _argv[4];
	const char* wavPath = _argc > 5 ? _argv[5] : nullptr;

	try
	{
		candyVerbLib::Rom rom(romPath);
		synthLib::DeviceCreateParams params;
		params.hostSamplerate = float(rate);
		params.preferredSamplerate = float(rate);
		params.romData.assign(rom.data().begin(), rom.data().end());
		params.romName = "DEP-5";
		candyVerbLib::Device device(params);

		candyVerbLib::Patch patch;
		if (scene[0] == 'm')
		{
			const auto memory = rom.factoryMemory(size_t(atoi(scene.c_str() + 1)));
			if (!memory)
			{
				puts("no such factory memory");
				return 2;
			}
			patch.recall(*memory);
		}
		else if (scene[0] == 'a')
		{
			int alg = 0, type = 0, in = 34, bal = 100;
			if (sscanf(scene.c_str() + 1, "%d:%d:%d:%d", &alg, &type, &in, &bal) < 2)
			{
				puts("bad scene");
				return 2;
			}
			patch.set(candyVerbLib::Param::Algorithm, alg);
			patch.set(candyVerbLib::Param::ReverbType, type);
			patch.set(candyVerbLib::Param::InputLevel, in);
			patch.set(candyVerbLib::Param::Balance, bal);
		}
		else
		{
			puts("bad scene");
			return 2;
		}
		const auto state = candyVerbLib::remote::makePatch(patch);
		device.setState(std::vector<uint8_t>(state.begin(), state.end()), synthLib::StateTypeGlobal);

		const size_t total = size_t(seconds * rate);
		const size_t block = getenv("CV_BLOCK") ? size_t(atoi(getenv("CV_BLOCK"))) : 256;
		std::vector<float> inL(block), inR(block), outL(block), outR(block), spare(block);
		std::vector<float> all;
		if (wavPath)
			all.reserve(total * 2);

		const char* rateEnv = getenv("CV_RATE");
		double rateSwitchAt = -1;
		uint32_t rateSwitchTo = 0;
		if (rateEnv)
		{
			float to = 0;
			if (sscanf(rateEnv, "%lf:%f", &rateSwitchAt, &to) == 2)
				rateSwitchTo = uint32_t(to);
		}
		const bool sweep = getenv("CV_SWEEP") != nullptr;
		const bool steady = getenv("CV_STEADY") != nullptr;
		double changeAt = -1; int changeTo = 0;
		if (const char* c = getenv("CV_MEMORY"))
			sscanf(c, "%lf:%d", &changeAt, &changeTo);
		const double silentAt = getenv("CV_SILENT") ? atof(getenv("CV_SILENT")) : -1.0;

		const double transportEvery = getenv("CV_TRANSPORT") ? atof(getenv("CV_TRANSPORT")) : 0.0;
		if (transportEvery > 0)
			device.setResetOnTransport(true);
		bool crossing = false;
		size_t blockIndex = 0, nextTransport = transportEvery > 0 ? size_t(transportEvery * rate) : size_t(-1);
		bool playing = true;
		uint32_t curRate = rate;

		Prng prng;
		uint64_t hash = 1469598103934665603ull;
		double peak = 0, maxStep = 0, sum = 0;
		size_t nonFinite = 0;
		float prevL = 0, prevR = 0;
		size_t pos = 0;
		const size_t pluck = size_t(0.7 * rate);
		std::vector<synthLib::SMidiEvent> midiIn, midiOut;
		while (pos < total)
		{
			const size_t n = std::min(block, total - pos);
			for (size_t i = 0; i < n; ++i)
			{
				const size_t t = pos + i;
				const double tt = double(t % pluck) / rate;
				const float env = steady ? 0.5f : float(std::exp(-tt / 0.05));
				const float tone = float(0.25 * std::sin(2.0 * 3.14159265358979 * 220.0 * double(t) / rate)) * env;
				inL[i] = 0.4f * prng.next() * env + tone;
				inR[i] = 0.4f * prng.next() * env + tone * 0.8f;
				if (silentAt >= 0 && double(t) >= silentAt * rate)
					inL[i] = inR[i] = 0.0f;
			}
			synthLib::TAudioInputs ins{};
			synthLib::TAudioOutputs outs{};
			ins[0] = inL.data(); ins[1] = inR.data();
			outs.fill(spare.data());
			outs[0] = outL.data(); outs[1] = outR.data();
			midiOut.clear();
			midiIn.clear();
			if (changeAt >= 0 && pos >= size_t(changeAt * curRate))
			{
				if (const auto memory = rom.factoryMemory(size_t(changeTo)))
				{
					auto next = patch;
					next.recall(*memory);
					const auto sysex = candyVerbLib::remote::makePatch(next);
					synthLib::SMidiEvent ev(synthLib::MidiEventSource::Host);
					ev.sysex.assign(sysex.begin(), sysex.end());
					midiIn.push_back(std::move(ev));
				}
				changeAt = -1;
			}
			if (rateSwitchTo && rateSwitchAt >= 0 && pos >= size_t(rateSwitchAt * curRate))
			{
				device.setSamplerate(float(rateSwitchTo));
				curRate = rateSwitchTo;
				rateSwitchAt = -1;
			}
			if (sweep)
			{
				static constexpr candyVerbLib::Param sweepParams[] = {candyVerbLib::Param::OutputLevel, candyVerbLib::Param::LowGain,
					candyVerbLib::Param::MiddleGain, candyVerbLib::Param::HighGain, candyVerbLib::Param::ReverbTime,
					candyVerbLib::Param::HfDamp, candyVerbLib::Param::PreDelay, candyVerbLib::Param::Balance};
				const auto param = sweepParams[blockIndex % 8];
				const auto range = candyVerbLib::paramRange(param);
				const auto phase = double(blockIndex / 8 % 64) / 63.0;
				const auto tri = phase * 2.0 > 1.0 ? 2.0 - phase * 2.0 : phase * 2.0;
				const auto value = uint16_t(range.min + tri * (range.max - range.min));
				const auto sysex = candyVerbLib::remote::makeSetParam(param, value);
				synthLib::SMidiEvent ev(synthLib::MidiEventSource::Host);
				ev.sysex.assign(sysex.begin(), sysex.end());
				midiIn.push_back(std::move(ev));
			}
			if (pos >= nextTransport)
			{
				// stop in this block, start again in the next one
				playing = !playing;
				synthLib::SMidiEvent ev(synthLib::MidiEventSource::Host);
				ev.type = synthLib::MidiEventType::HostTransport;
				ev.transport.isPlaying = playing;
				midiIn.push_back(std::move(ev));
				nextTransport = playing ? pos + size_t(transportEvery * curRate) : pos + n;
			}
			device.process(ins, outs, n, midiIn, midiOut);
			if (device.crossingOver() != crossing)
			{
				crossing = !crossing;
				printf("t=%.3f %s\n", double(pos + n) / curRate, crossing ? "recalling on the standby unit" : "crossed over");
			}
			++blockIndex;
			for (size_t i = 0; i < n; ++i)
			{
				for (const float v : {outL[i], outR[i]})
				{
					uint32_t bits;
					memcpy(&bits, &v, 4);
					for (int b = 0; b < 4; ++b) { hash ^= (bits >> (8 * b)) & 0xff; hash *= 1099511628211ull; }
					if ((bits & 0x7f800000u) == 0x7f800000u) ++nonFinite; else { peak = std::max(peak, double(std::fabs(v))); sum += v; }
				}
				maxStep = std::max({maxStep, double(std::fabs(outL[i] - prevL)), double(std::fabs(outR[i] - prevR))});
				prevL = outL[i]; prevR = outR[i];
				if (wavPath) { all.push_back(outL[i]); all.push_back(outR[i]); }
			}
			pos += n;
		}
		if (wavPath)
			writeWav(wavPath, all, rate);
		printf("scene=%s rate=%u frames=%zu hash=%016llx peak=%.6f maxstep=%.6f dc=%.3e nonfinite=%zu\n", scene.c_str(), rate, total,
			   (unsigned long long)hash, peak, maxStep, sum / double(total * 2), nonFinite);
		return nonFinite ? 1 : 0;
	}
	catch (const std::exception& e)
	{
		printf("error: %s\n", e.what());
		return 3;
	}
}
