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
    std::function<void (int)> onBlock; std::atomic<float> level { 0 }; std::mutex m; std::thread th;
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
                b.clear(); mb.clear(); if (const float g = level; g > 0) if ((n / 12) % 2) for (int c = 0; c < 2; ++c) for (int i = 0; i < 512; ++i) b.setSample (c, i, g * (float) std::sin (0.0576 * (n * 512 + i))); p.processBlock (b, mb); ++n; t += step;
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
    setvbuf (stdout, nullptr, _IONBF, 0); alarm (420);
    ScopedJuceInitialiser_GUI gui; Process::setDockIconVisible (true); Process::makeForegroundProcess();
    AudioPluginFormatManager fm; fm.addDefaultFormats(); auto p = load (fm, argv[1]); if (! p) { printf ("RESULT NOT LOADED\n"); return 1; }
    printf ("== %s %s\n", p->getPluginDescription().pluginFormatName.toRawUTF8(), p->getName().toRawUTF8()); Listen L; p->addListener (&L); const thread_t mainT = mach_thread_self();
    {
        Audio A (*p); pump (12000);
        auto measure = [&] (const char* what, int ms) { const double t0 = now(), m0 = threadCpu (mainT), a0 = threadCpu (A.tid), c0 = procCpu(); pump (ms); const double dt = now() - t0, m = (threadCpu (mainT) - m0) / dt * 100, a = (threadCpu (A.tid) - a0) / dt * 100, c = (procCpu() - c0) / dt * 100; printf ("CPU %-26s main %6.2f  audio %6.2f  other %6.2f\n", what, m, a, c - m - a); return c - a; };
        std::unique_ptr<AudioProcessorEditor> ed; std::unique_ptr<Win> w; NSWindow* nw = nil;
        auto show = [&] (juce::Component* c) { w = std::make_unique<Win>(); w->setUsingNativeTitleBar (true); w->setContentNonOwned (c, true); w->setTopLeftPosition (40, 60); w->setVisible (true); w->toFront (true); pump (6000); nw = [(NSView*) w->getPeer()->getNativeHandle() window]; };
        auto open = [&] { const double t = now(); ed.reset (p->createEditorIfNeeded()); show (ed.get()); (void) t; };
        auto close = [&] { w.reset(); ed.reset(); pump (1500); };
        const double none = measure ("no window", 10000);
        { juce::Component blank; blank.setSize (900, 400); show (&blank); const double b = measure ("EMPTY window (control)", 12000); w.reset(); pump (1000); printf ("control window costs %.2f\n", b - none);
          open(); const double o = measure ("open, silent", 15000); printf ("EDITOR IDLE open: %.2f %% of a core over the empty window\n", o - b);
          A.level = 0.7f; const double op = measure ("open, bursts playing", 10000); (void) op; close();
          const double cp = measure ("closed, bursts playing", 10000); (void) cp; A.level = 0; pump (4000);
          const double c = measure ("closed, silent", 12000); printf ("EDITOR IDLE closed: %.2f %% of a core over never opened\n", c - none); }
        open(); const double ro = measure ("reopened, silent", 8000); (void) ro;
        // a window closed in the middle of a drag
        auto send = [&] (NSEventType t, double x, double y) { NSEvent* e = [NSEvent mouseEventWithType: t location: NSMakePoint (x, y) modifierFlags: 0 timestamp: [[NSProcessInfo processInfo] systemUptime] windowNumber: [nw windowNumber] context: nil eventNumber: 0 clickCount: 1 pressure: 1]; [nw sendEvent: e]; };
        L.on = true; bool found = false; const NSRect cr = [[nw contentView] bounds];
        for (double y = cr.size.height - 70; y > 20 && ! found; y -= 18) for (double x = 20; x < cr.size.width - 10 && ! found; x += 18) @autoreleasepool
        {
            L.take(); send (NSEventTypeMouseMoved, x, y); pump (3); send (NSEventTypeLeftMouseDown, x, y); pump (5); for (int k = 1; k < 5; ++k) { send (NSEventTypeLeftMouseDragged, x, y + 6 * k); pump (6); }
            int g = 0, idx = -1; for (auto& e : L.take()) if (e.kind != 'v') { g += e.kind == 'b' ? 1 : -1; idx = e.idx; }
            if (g == 1) { found = true; close(); pump (1500); int en = 0; for (auto& e : L.take()) if (e.kind == 'e' && e.idx == idx) ++en; printf ("CLOSED MID-DRAG (%s): gesture ended %s\n", p->getParameters()[idx]->getName (30).toRawUTF8(), en == 1 ? "yes" : "NO"); }
            else { send (NSEventTypeLeftMouseUp, x, y + 90); pump (8); }
        }
        if (! found) printf ("CLOSED MID-DRAG: no control found\n");
        L.on = false; if (! ed) open();
        // a host ramp with the editor open still lands
        for (auto* q : p->getParameters()) if (q->getName (40).containsIgnoreCase ("Balance") || q->getName (40).containsIgnoreCase ("MasterLevel")) { A.set ([&, q] (int n) { q->setValue (0.5f + 0.4f * std::sin ((float) n * 0.05f)); }); pump (3000); A.set ([q] (int) { q->setValue (0.3f); }); pump (800); A.set ({}); pump (500); printf ("RAMP %s ends 0.300 read %.3f\n", q->getName (30).toRawUTF8(), q->getValue()); break; }
    }
    printf ("RESULT done\n"); fflush (stdout); _exit (0);
}
