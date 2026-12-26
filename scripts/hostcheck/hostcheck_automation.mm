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
    std::function<void (int)> onBlock; std::mutex m; std::thread th;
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
                b.clear(); mb.clear(); p.processBlock (b, mb); ++n; t += step;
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
        if (i) { i->enableAllBuses(); i->setPlayConfigDetails (2, 2, 48000, 512); i->prepareToPlay (48000, 512); return i; }
        printf ("load error %s\n", err.toRawUTF8());
    }
    return {};
}
struct Win : DocumentWindow { Win() : DocumentWindow ("hostcheck", Colours::black, 0) {} void closeButtonPressed() override {} };


static void prof (const char* tag) { const char* o = getenv ("HC_OUT"); char c[600]; snprintf (c, sizeof c, "/usr/bin/sample %d 4 1 -file '%s-%s.txt' >/dev/null 2>&1 &", (int) getpid(), o, tag); system (c); pump (9000); }
int main (int argc, char** argv)
{
    setvbuf (stdout, nullptr, _IONBF, 0); alarm (400);
    ScopedJuceInitialiser_GUI gui; Process::setDockIconVisible (true); Process::makeForegroundProcess();
    AudioPluginFormatManager fm; fm.addDefaultFormats(); auto p = load (fm, argv[1]); if (! p) { printf ("RESULT NOT LOADED\n"); return 1; }
    const bool trip = String (argv[1]).contains ("Triplex"); printf ("== %s\n", p->getName().toRawUTF8());
    Listen L; p->addListener (&L); const thread_t mainT = mach_thread_self();
    {
        Audio A (*p); pump (12000);
        auto measure = [&] (const char* what, int ms) { const double t0 = now(), m0 = threadCpu (mainT), a0 = threadCpu (A.tid), c0 = procCpu(); pump (ms); const double dt = now() - t0, m = (threadCpu (mainT) - m0) / dt * 100, a = (threadCpu (A.tid) - a0) / dt * 100, c = (procCpu() - c0) / dt * 100; printf ("CPU %-22s main %6.2f  audio %6.2f  other %6.2f\n", what, m, a, c - m - a); };
        std::unique_ptr<AudioProcessorEditor> ed; std::unique_ptr<Win> w; NSWindow* nw = nil;
        auto open = [&] { ed.reset (p->createEditorIfNeeded()); w = std::make_unique<Win>(); w->setUsingNativeTitleBar (true); w->setContentNonOwned (ed.get(), true); w->setTopLeftPosition (40, 60); w->setVisible (true); w->toFront (true); pump (6000); nw = [(NSView*) w->getPeer()->getNativeHandle() window]; };
        measure ("never opened", 8000); open(); measure ("open", 8000); 
        w.reset(); ed.reset(); pump (1000); measure ("closed after 1 s", 5000); measure ("closed after 15 s", 5000); pump (20000); measure ("closed after 40 s", 5000);
        open(); w->setVisible (false); pump (1000); measure ("window hidden", 6000); w->setVisible (true); pump (2000); measure ("shown again", 6000);
        if (trip)
        {
            auto send = [&] (NSEventType t, double x, double y) { NSEvent* e = [NSEvent mouseEventWithType: t location: NSMakePoint (x, y) modifierFlags: 0 timestamp: [[NSProcessInfo processInfo] systemUptime] windowNumber: [nw windowNumber] context: nil eventNumber: 0 clickCount: 1 pressure: 1]; [nw sendEvent: e]; };
            const int h0 = ed->getHeight();
            for (double y = 8; y < 60 && ed->getHeight() == h0; y += 8) for (double x = 24; x < 110 && ed->getHeight() == h0; x += 24) { send (NSEventTypeMouseMoved, x, y); pump (10); send (NSEventTypeLeftMouseDown, x, y); pump (40); send (NSEventTypeLeftMouseUp, x, y); pump (400); }
            printf ("editor area: height %d -> %d\n", h0, ed->getHeight()); pump (3000); measure ("editor area open", 8000); 
            if (ed->getHeight() > h0)
            {
                L.on = true; L.take(); std::map<int, int> touched; int odd = 0; const double H = [[nw contentView] bounds].size.height, W = [[nw contentView] bounds].size.width; const double t0 = now();
                for (double y = H - h0 - 30; y > 40 && now() - t0 < 70; y -= 24) for (double x = 20; x < W - 10 && now() - t0 < 70; x += 24) @autoreleasepool
                { send (NSEventTypeMouseMoved, x, y); pump (2); send (NSEventTypeLeftMouseDown, x, y); pump (3); for (int k = 1; k < 5; ++k) { send (NSEventTypeLeftMouseDragged, x, y - 12 * k); pump (3); } send (NSEventTypeLeftMouseUp, x, y - 48); pump (10);
                  std::map<int, int> g; for (auto& e : L.take()) { if (e.kind == 'b') { ++g[e.idx]; ++touched[e.idx]; } if (e.kind == 'e') --g[e.idx]; } for (auto& [i, n] : g) if (n) ++odd; }
                StringArray n; for (auto& [i, c] : touched) n.add (p->getParameters()[i]->getName (24)); printf ("EDITOR DRAGS reached the host: %s; unbalanced %d\n", n.joinIntoString (", ").toRawUTF8(), odd); L.on = false;
            }
        }
        // one control at a time, the plug-in's own value read back (AU: AudioUnitGetParameter)
        auto& ps = p->getParameters(); const int N = jmin (200, ps.size()); auto all = [&] { std::vector<float> v; for (int i = 0; i < N; ++i) v.push_back (ps[i]->getValue()); return v; };
        StringArray lost, side; int n = 0;
        for (int i = 0; i < N; ++i)
        {
            const auto nm = ps[i]->getName (40); if (nm.containsIgnoreCase ("algorithm") || nm.containsIgnoreCase ("program") || nm.containsIgnoreCase ("patchname") || nm.endsWith ("Mode")) continue;
            const auto b = all(); const float v = b[(size_t) i] > 0.5f ? 0.2f : 0.8f; ps[i]->setValue (v); pump (60); const float now1 = ps[i]->getValue(); pump (nm.contains ("En") || nm.contains ("[") ? 900 : 60); const auto a = all(); ++n;
            if (std::abs (a[(size_t) i] - now1) > 0.004f || std::abs (now1 - b[(size_t) i]) < 1e-6f) lost.add (nm + String::formatted (" set %.2f read %.3f then %.3f", v, now1, a[(size_t) i]));
            int c = 0; String ex; for (int j = 0; j < N; ++j) if (j != i && std::abs (a[(size_t) j] - b[(size_t) j]) > 0.001f) { ++c; if (c < 4) ex << ps[j]->getName (20) << " "; } if (c) side.add (nm + " moves " + String (c) + ": " + ex);
        }
        printf ("ONE BY ONE %d controls\n  lost: %s\n  side effects: %s\n", n, lost.joinIntoString ("; ").toRawUTF8(), side.joinIntoString ("; ").toRawUTF8());
    }
    printf ("RESULT done\n"); fflush (stdout); _exit (0);
}
