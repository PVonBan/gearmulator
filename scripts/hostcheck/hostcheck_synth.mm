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
    setvbuf (stdout, nullptr, _IONBF, 0); alarm (540);
    ScopedJuceInitialiser_GUI gui; Process::setDockIconVisible (true); Process::makeForegroundProcess();
    // a message box waits for a click nobody makes: print what it says and dismiss it
    NSTimer* dismiss = [NSTimer timerWithTimeInterval: 0.5 repeats: YES block: ^(NSTimer*) { NSWindow* m = [NSApp modalWindow]; if (m == nil) return;
        std::function<void (NSView*)> dump = [&] (NSView* v) { if ([v isKindOfClass: [NSTextField class]]) { NSString* t = [(NSTextField*) v stringValue]; if ([t length]) printf ("DIALOG %s\n", [[t stringByReplacingOccurrencesOfString: @"\n" withString: @" / "] UTF8String]); } for (NSView* c in [v subviews]) dump (c); };
        dump ([m contentView]); [NSApp stopModalWithCode: NSAlertFirstButtonReturn]; }];
    [[NSRunLoop mainRunLoop] addTimer: dismiss forMode: NSRunLoopCommonModes]; [[NSRunLoop mainRunLoop] addTimer: dismiss forMode: NSModalPanelRunLoopMode];
    AudioPluginFormatManager fm; fm.addDefaultFormats(); const String path (argv[1]); auto p = load (fm, path); if (! p) { printf ("RESULT NOT LOADED\n"); return 1; }
    auto& ps = p->getParameters();
    printf ("== %s %s %s, %d in %d out, %d parameters, latency %d\n", p->getPluginDescription().pluginFormatName.toRawUTF8(), p->getName().toRawUTF8(), p->getPluginDescription().version.toRawUTF8(), p->getTotalNumInputChannels(), p->getTotalNumOutputChannels(), ps.size(), p->getLatencySamples());
    Listen L; p->addListener (&L); const thread_t mainT = mach_thread_self();
    auto skip = [] (const String& n) { const auto l = n.toLowerCase(); for (auto* w : { "midi cc", "midi pc", "midi pitch", "midi after", "program", "algorithm", "bank", "patch", "name", "channel", "bypass", "mode", "select", "tempo", "part ", "version" }) if (l.contains (w)) return true; return false; };
    std::vector<int> idx; for (int i = 0; i < ps.size() && idx.size() < 150; ++i) if (! skip (ps[i]->getName (64))) idx.push_back (i);
    {
        Audio A (*p); pump (14000);
        auto measure = [&] (const char* what, int ms) { const double t0 = now(), m0 = threadCpu (mainT), a0 = threadCpu (A.tid), c0 = procCpu(); const int l0 = A.late; pump (ms); const double dt = now() - t0, m = (threadCpu (mainT) - m0) / dt * 100, a = (threadCpu (A.tid) - a0) / dt * 100, c = (procCpu() - c0) / dt * 100; printf ("CPU %-22s main %6.2f  audio %6.2f  other %6.2f  total %6.2f  late %d\n", what, m, a, c - m - a, c, A.late - l0); return std::pair<double, double> (m, c); };
        std::unique_ptr<AudioProcessorEditor> ed; std::unique_ptr<Win> w; NSWindow* nw = nil;
        auto show = [&] (juce::Component* c) { w = std::make_unique<Win>(); w->setUsingNativeTitleBar (true); w->setContentNonOwned (c, true); w->setTopLeftPosition (40, 60); w->setVisible (true); w->toFront (true); pump (6000); nw = [(NSView*) w->getPeer()->getNativeHandle() window]; };
        auto close = [&] { w.reset(); ed.reset(); pump (1500); };
        A.peak = 0; A.notes = true; pump (6000); A.notes = false; printf ("SOUND peak %.3f, non-finite samples %d\n", A.peak.load(), A.badv.load()); pump (4000);
        const auto none = measure ("never opened", 10000);
        std::pair<double, double> blankv; { juce::Component blank; blank.setSize (900, 500); show (&blank); blankv = measure ("EMPTY window (control)", 10000); w.reset(); pump (1000); }
        const double to = now(); ed.reset (p->createEditorIfNeeded()); if (! ed) { printf ("RESULT no editor\n"); _exit (1); } printf ("editor %dx%d in %.0f ms\n", ed->getWidth(), ed->getHeight(), (now() - to) * 1000); show (ed.get());
        const auto o = measure ("open, silent", 12000); A.notes = true; measure ("open, playing", 6000); close(); measure ("closed, playing", 6000); A.notes = false; pump (3000);
        const auto c = measure ("closed, silent", 12000);
        printf ("EDITOR IDLE open: main %.2f total %.2f | closed again: main %.2f total %.2f  (%% of a core)\n", o.first - blankv.first, o.second - blankv.second, c.first - none.first, c.second - none.second);
        // host -> plug-in, one control at a time, then the saved state in a new instance
        int lost = 0; StringArray ln; std::vector<float> want;
        for (int i : idx) { const float b = ps[i]->getValue(), v = b > 0.5f ? 0.25f : 0.75f; ps[i]->setValue (v); pump (40); const float r1 = ps[i]->getValue(); pump (60); const float r2 = ps[i]->getValue(); if (std::abs (r2 - r1) > 0.02f) { ++lost; ln.add (ps[i]->getName (28) + String::formatted (" %.2f>%.2f", r1, r2)); } }
        pump (3000); for (int i : idx) want.push_back (ps[i]->getValue());
        printf ("HOST->PLUGIN %d controls, %d did not hold%s\n", (int) idx.size(), lost, lost ? (": " + ln.joinIntoString ("; ", 0, 10)).toRawUTF8() : "");
        MemoryBlock s; p->getStateInformation (s);
        // plug-in -> host
        ed.reset (p->createEditorIfNeeded()); show (ed.get()); L.on = true; L.take(); std::map<int, int> touched; int unbal = 0, outg = 0, drags = 0; const NSRect cr = [[nw contentView] bounds];
        auto send = [&] (NSEventType t, double x, double y) { NSEvent* e = [NSEvent mouseEventWithType: t location: NSMakePoint (x, y) modifierFlags: 0 timestamp: [[NSProcessInfo processInfo] systemUptime] windowNumber: [nw windowNumber] context: nil eventNumber: 0 clickCount: 1 pressure: 1]; [nw sendEvent: e]; };
        const double t0 = now();
        for (double y = 20; y < cr.size.height - 50 && now() - t0 < 50; y += 26) for (double x = 16; x < cr.size.width - 8 && now() - t0 < 50; x += 26) @autoreleasepool
        {
            const double d = y > cr.size.height * 0.5 ? -1 : 1; send (NSEventTypeMouseMoved, x, y); pump (2); send (NSEventTypeLeftMouseDown, x, y); pump (3); for (int k = 1; k < 5; ++k) { send (NSEventTypeLeftMouseDragged, x, y + d * 16 * k); pump (3); } send (NSEventTypeLeftMouseUp, x, y + d * 64); pump (10); ++drags;
            std::map<int, int> g; std::set<int> gs, vs; for (auto& e : L.take()) { if (e.kind == 'b') { ++g[e.idx]; gs.insert (e.idx); } else if (e.kind == 'e') --g[e.idx]; else vs.insert (e.idx); } for (auto& [i, n] : g) if (n) ++unbal; for (int i : gs) ++touched[i]; (void) outg;
        }
        StringArray tn; for (auto& [i, n] : touched) tn.add (ps[i]->getName (22)); printf ("PLUGIN->HOST %d drags, %d controls reached the host, unbalanced gestures %d: %s\n", drags, (int) touched.size(), unbal, tn.joinIntoString (", ", 0, 14).toRawUTF8()); L.on = false; close();
        if (auto q = load (fm, path))
        {
            { Audio B (*q); pump (14000); q->setStateInformation (s.getData(), (int) s.getSize()); pump (6000); int d = 0; StringArray dn; auto& qs = q->getParameters(); for (size_t k = 0; k < idx.size(); ++k) if (ps[idx[k]]->getText (want[k], 32) != ps[idx[k]]->getText (qs[idx[k]]->getValue(), 32)) { ++d; dn.add (ps[idx[k]]->getName (28) + " " + ps[idx[k]]->getText (want[k], 16) + "/" + ps[idx[k]]->getText (qs[idx[k]]->getValue(), 16)); } printf ("STATE %d bytes in a new instance: %d of %d controls differ%s\n", (int) s.getSize(), d, (int) idx.size(), d ? (": " + dn.joinIntoString ("; ", 0, 10)).toRawUTF8() : ""); B.peak = 0; B.notes = true; pump (4000); printf ("STATE sound peak %.3f\n", B.peak.load()); }
            q.reset();
        }
    }
    for (auto [fs, bs] : { std::pair<double, int> (44100, 64), { 96000, 1024 }, { 48000, 37 }, { 192000, 512 }, { 48000, 512 } })
    {
        p->releaseResources(); p->setRateAndBufferSizeDetails (fs, bs); p->prepareToPlay (fs, bs); AudioBuffer<float> b (jmax (2, p->getTotalNumInputChannels(), p->getTotalNumOutputChannels()), bs); MidiBuffer mb; float pk = 0; int nf = 0; const int blocks = (int) (fs * 3 / bs); const double t0 = now();
        for (int k = 0; k < blocks; ++k) { b.clear(); mb.clear(); if (k == blocks / 3) mb.addEvent (MidiMessage::noteOn (1, 60, (uint8) 100), 0); if (k == blocks * 2 / 3) mb.addEvent (MidiMessage::noteOff (1, 60), 0); for (int c = 0; c < p->getTotalNumInputChannels(); ++c) for (int i = 0; i < bs; ++i) b.setSample (c, i, 0.3f * (float) std::sin (0.05 * (k * bs + i))); p->processBlock (b, mb); for (int c = 0; c < p->getTotalNumOutputChannels(); ++c) for (int i = 0; i < bs; ++i) { const float v = b.getSample (c, i); if (std::isfinite (v)) pk = jmax (pk, std::abs (v)); else ++nf; } if (k % 20 == 0) pump (1); }
        printf ("RATE %.0f / %d: peak %.3f, non-finite %d, %.2fx real time\n", fs, bs, pk, nf, 3.0 / (now() - t0));
    }
    printf ("RESULT done\n"); fflush (stdout); _exit (0);
}
