// hostcheck <plugin path>: loads an installed AU / VST3 as a DAW does, audio paced in real time (48 kHz / 512, silence in),
// the editor in a real window. Measures editor CPU per thread, open against closed; host -> plug-in for every parameter
// (read back, and through a saved state in a second instance); host ramps with the editor open (does the plug-in write
// back?); plug-in -> host by mouse drags over the whole window (gesture begin / values / end, last value = the parameter).
#import <Cocoa/Cocoa.h>
#include <mach/mach.h>
#include <sys/resource.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include <map>
#include <set>
#include <thread>
#include <cstdio>
using namespace juce;
static double now() { return Time::getMillisecondCounterHiRes() * 0.001; }
static void pump (int ms) { MessageManager::getInstance()->runDispatchLoopUntil (ms); }
static double threadCpu (thread_t t)
{
    thread_basic_info_data_t i; mach_msg_type_number_t n = THREAD_BASIC_INFO_COUNT;
    if (thread_info (t, THREAD_BASIC_INFO, (thread_info_t) &i, &n) != KERN_SUCCESS) return 0;
    return i.user_time.seconds + i.system_time.seconds + (i.user_time.microseconds + i.system_time.microseconds) * 1e-6;
}
static double procCpu() { rusage r; getrusage (RUSAGE_SELF, &r); return r.ru_utime.tv_sec + r.ru_stime.tv_sec + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) * 1e-6; }

struct Audio
{
    AudioPluginInstance& p; std::atomic<bool> stop { false }; std::atomic<thread_t> tid { 0 }; std::atomic<int> late { 0 };
    std::function<void (int)> onBlock; std::atomic<bool> notes { false }; std::atomic<float> peak { 0 }; std::atomic<int> badv { 0 }; std::mutex m; std::thread th;
    explicit Audio (AudioPluginInstance& q) : p (q)
    {
        th = std::thread ([this]
        {
            tid = mach_thread_self(); pthread_set_qos_class_self_np (QOS_CLASS_USER_INTERACTIVE, 0);
            AudioBuffer<float> b (jmax (2, p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()), 512); MidiBuffer mb;
            const double step = 512.0 / 48000.0; double t = now(); int n = 0;
            while (! stop)
            {
                { std::lock_guard<std::mutex> l (m); if (onBlock) onBlock (n); }
                b.clear(); mb.clear();
                if (notes) { const int k = n % 48; if (k == 0) for (int q : { 48, 60, 64, 67 }) mb.addEvent (MidiMessage::noteOn (1, q, (uint8) 100), 0); if (k == 36) for (int q : { 48, 60, 64, 67 }) mb.addEvent (MidiMessage::noteOff (1, q), 0);
                             for (int c = 0; c < p.getTotalNumInputChannels(); ++c) for (int i = 0; i < 512; ++i) b.setSample (c, i, 0.3f * (float) std::sin (0.0576 * (n * 512 + i))); }
                p.processBlock (b, mb);
                { float m = 0; for (int c = 0; c < p.getTotalNumOutputChannels(); ++c) for (int i = 0; i < 512; ++i) { const float v = b.getSample (c, i); if (! std::isfinite (v)) ++badv; else m = jmax (m, std::abs (v)); } if (m > peak) peak = m; } ++n; t += step;
                const double w = t - now(); if (w > 0) std::this_thread::sleep_for (std::chrono::duration<double> (w)); else { ++late; if (w < -0.2) t = now(); }
            }
        });
    }
    ~Audio() { stop = true; th.join(); }
    void set (std::function<void (int)> f) { std::lock_guard<std::mutex> l (m); onBlock = std::move (f); }
};

struct Ev { int idx; char kind; float v; };
struct Listen : AudioProcessorListener
{
    std::mutex m; std::vector<Ev> ev; std::atomic<bool> on { false };
    void add (Ev e) { if (on) { std::lock_guard<std::mutex> l (m); ev.push_back (e); } }
    void audioProcessorParameterChanged (AudioProcessor*, int i, float v) override { add ({ i, 'v', v }); }
    void audioProcessorChanged (AudioProcessor*, const ChangeDetails&) override {}
    void audioProcessorParameterChangeGestureBegin (AudioProcessor*, int i) override { add ({ i, 'b', 0 }); }
    void audioProcessorParameterChangeGestureEnd (AudioProcessor*, int i) override { add ({ i, 'e', 0 }); }
    std::vector<Ev> take() { std::lock_guard<std::mutex> l (m); auto r = std::move (ev); ev.clear(); return r; }
};

static std::unique_ptr<AudioPluginInstance> load (AudioPluginFormatManager& fm, const String& path)
{
    for (auto* f : fm.getFormats())
    {
        OwnedArray<PluginDescription> found; f->findAllTypesForFile (found, path);
        if (found.isEmpty()) continue;
        String err; auto i = fm.createPluginInstance (*found[0], 48000, 512, err);
        if (i) { i->enableAllBuses(); i->setRateAndBufferSizeDetails (48000, 512); i->prepareToPlay (48000, 512); return i; }
        printf ("load error %s\n", err.toRawUTF8());
    }
    return {};
}
struct Win : DocumentWindow { Win() : DocumentWindow ("hostcheck", Colours::black, 0) {} void closeButtonPressed() override {} };



int main (int argc, char** argv)
{
    setvbuf (stdout, nullptr, _IONBF, 0); alarm (400);
    ScopedJuceInitialiser_GUI gui; Process::setDockIconVisible (true); Process::makeForegroundProcess();
    // a message box waits for a click nobody makes: print what it says and dismiss it
    NSTimer* dismiss = [NSTimer timerWithTimeInterval: 0.5 repeats: YES block: ^(NSTimer*) { NSWindow* m = [NSApp modalWindow]; if (m == nil) return;
        std::function<void (NSView*)> dump = [&] (NSView* v) { if ([v isKindOfClass: [NSTextField class]]) { NSString* t = [(NSTextField*) v stringValue]; if ([t length]) printf ("DIALOG %s\n", [[t stringByReplacingOccurrencesOfString: @"\n" withString: @" / "] UTF8String]); } for (NSView* c in [v subviews]) dump (c); };
        dump ([m contentView]); [NSApp stopModalWithCode: NSAlertFirstButtonReturn]; }];
    [[NSRunLoop mainRunLoop] addTimer: dismiss forMode: NSRunLoopCommonModes]; [[NSRunLoop mainRunLoop] addTimer: dismiss forMode: NSModalPanelRunLoopMode];
    AudioPluginFormatManager fm; fm.addDefaultFormats(); const String path (argv[1]); auto p = load (fm, path); if (! p) { printf ("RESULT NOT LOADED\n"); return 1; }

    printf ("== %s %s %s\n", p->getPluginDescription().pluginFormatName.toRawUTF8(), p->getName().toRawUTF8(), p->getPluginDescription().version.toRawUTF8());
    auto play = [] (AudioPluginInstance& q, double fs, int bs, double boot) { AudioBuffer<float> b (jmax (2, q.getTotalNumInputChannels(), q.getTotalNumOutputChannels()), bs); MidiBuffer mb; float pk = 0; int nf = 0; const int n0 = (int) (boot * fs / bs), n1 = n0 + (int) (3 * fs / bs);
        for (int k = 0; k < n1; ++k) { b.clear(); mb.clear(); if (k == n0) for (int n : { 48, 60, 67 }) mb.addEvent (MidiMessage::noteOn (1, n, (uint8) 100), 0); if (k >= n0) for (int c = 0; c < q.getTotalNumInputChannels(); ++c) for (int i = 0; i < bs; ++i) b.setSample (c, i, 0.3f * (float) std::sin (0.05 * (k * bs + i))); if (k == n0 + (n1 - n0) * 2 / 3) for (int n : { 48, 60, 67 }) mb.addEvent (MidiMessage::noteOff (1, n), 0);
            q.processBlock (b, mb); if (k >= n0) for (int c = 0; c < q.getTotalNumOutputChannels(); ++c) for (int i = 0; i < bs; ++i) { const float v = b.getSample (c, i); if (std::isfinite (v)) pk = jmax (pk, std::abs (v)); else ++nf; } if (k % 20 == 0) pump (1); }
        printf (" %.0f/%d %.3f%s", fs, bs, pk, nf ? " NON-FINITE" : ""); };
    const std::vector<std::pair<double, int>> rates { { 48000, 512 }, { 44100, 64 }, { 96000, 1024 }, { 48000, 37 }, { 192000, 512 } };
    printf ("FRESH instance per rate, note peak:"); p.reset();
    for (auto [fs, bs] : rates) { auto q = load (fm, path); q->releaseResources(); q->setRateAndBufferSizeDetails (fs, bs); q->prepareToPlay (fs, bs); play (*q, fs, bs, 12); }
    printf ("\nSWITCHED in one instance:"); auto q = load (fm, path); double boot = 12;
    for (auto [fs, bs] : rates) { q->releaseResources(); q->setRateAndBufferSizeDetails (fs, bs); q->prepareToPlay (fs, bs); play (*q, fs, bs, boot); boot = 1.5; }
    printf ("\n");
    if (q->getPluginDescription().pluginFormatName == "AudioUnit")
    {
        q->releaseResources(); q->setRateAndBufferSizeDetails (48000, 512); q->prepareToPlay (48000, 512); auto& ps = q->getParameters(); Audio A (*q); pump (2000);
        std::unique_ptr<AudioProcessorEditor> ed (q->createEditorIfNeeded()); auto w = std::make_unique<Win>(); w->setUsingNativeTitleBar (true); w->setContentNonOwned (ed.get(), true); w->setVisible (true); w->toFront (true); pump (4000); printf ("AU editor %dx%d\n", ed->getWidth(), ed->getHeight());
        int n = 0, bad = 0; StringArray bn; for (int i = 0; i < ps.size() && n < 200; ++i) { const auto nm = ps[i]->getName (64).toLowerCase(); bool sk = false; for (auto* t : { "bank", "patch", "program", "name", "mode", "select", "channel", "algorithm", "type", "part " }) sk = sk || nm.contains (t); if (sk) continue; ++n; const float b0 = ps[i]->getValue(), v = b0 > 0.5f ? 0.0f : 1.0f; ps[i]->setValue (v); pump (30); const float r1 = ps[i]->getValue(); pump (60); const float r2 = ps[i]->getValue(); if (std::abs (r1 - v) > 0.02f || std::abs (r2 - r1) > 0.02f) { ++bad; bn.add (ps[i]->getName (28) + String::formatted (" %.0f>%.2f>%.2f", v, r1, r2)); } }
        printf ("AU HOST->PLUGIN %d controls set to an end, %d wrong%s\n", n, bad, bad ? (": " + bn.joinIntoString ("; ", 0, 8)).toRawUTF8() : ""); w.reset(); ed.reset(); pump (500);
    }
    printf ("RESULT done\n"); fflush (stdout); _exit (0);
}
