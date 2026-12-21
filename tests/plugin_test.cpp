// Runs the real plugin against a pretend REAPER track, and draws the window.
#include "PluginEditor.h"
#include <pluginterfaces/base/funknown.h>
using namespace juce;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { ++fails; printf ("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

struct Fx { String name; std::vector<String> params; std::vector<double> v; std::map<String, String> cfg; XYPadProcessor* xy = nullptr; int id[4]; };
static std::vector<Fx> fxs; static int tTrack = 0, touchedFx = -1, touchedParam = -1; static int trackDummy;
static void put (char* b, int n, const String& s) { s.copyToUTF8 (b, (size_t) n); }
static bool ltf (int* t, int* f, int* p) { if (touchedFx < 0) return false; *t = tTrack; *f = touchedFx; *p = touchedParam; return true; }
static void* gt (void*, int i) { return i == 0 ? (void*) &trackDummy : (void*) &tTrack; }
static void* gm (void*) { return nullptr; }
static int cnt (void*) { return (int) fxs.size(); }
static bool fname (void*, int f, char* b, int n) { if (f < 0 || f >= (int) fxs.size()) return false; put (b, n, fxs[(size_t) f].name); return true; }
static void* guid (void*, int f) { return f < 0 || f >= (int) fxs.size() ? nullptr : fxs[(size_t) f].id; }
static void gstr (const void* g, char* b) { put (b, 64, "{" + String (*(const int*) g) + "}"); }
static int np (void*, int f) { auto& x = fxs[(size_t) f]; return x.xy ? x.xy->getParameters().size() : (int) x.params.size(); }
static bool pn (void*, int f, int p, char* b, int n) { auto& x = fxs[(size_t) f]; if (p >= np (nullptr, f)) return false; put (b, n, x.xy ? x.xy->getParameters()[p]->getName (100) : x.params[(size_t) p]); return true; }
static double raw (int f, int p) { auto& x = fxs[(size_t) f]; return x.xy ? x.xy->getParameters()[p]->getValue() : x.v[(size_t) p]; }
static double gp (void*, int f, int p)
{
    auto& c = fxs[(size_t) f].cfg; const String k = "param." + String (p) + ".";
    if (c[k + "plink.active"] == "1") return jlimit (0.0, 1.0, c[k + "mod.baseline"].getDoubleValue() + (raw (c[k + "plink.effect"].getIntValue(), c[k + "plink.param"].getIntValue()) + c[k + "plink.offset"].getDoubleValue()) * c[k + "plink.scale"].getDoubleValue());
    return raw (f, p);
}
static bool sp (void*, int f, int p, double v) { fxs[(size_t) f].v[(size_t) p] = v; return true; }
static bool fp (void*, int f, int p, double v, char* b, int n) { auto& x = fxs[(size_t) f]; put (b, n, x.xy ? x.xy->getParameters()[p]->getText ((float) v, 128) : String (roundToInt (20.0 * std::pow (1000.0, v))) + " Hz"); return true; }
static bool gc (void*, int f, const char* k, char* b, int n) { auto& c = fxs[(size_t) f].cfg; if (! c.count (k)) return false; put (b, n, c[k]); return true; }
static bool sc (void*, int f, const char* k, const char* v) { fxs[(size_t) f].cfg[k] = v; return true; }
static void undo (const char*) {}

struct FakeHost : Steinberg::FUnknown
{
    Steinberg::tresult PLUGIN_API queryInterface (const Steinberg::TUID, void** o) override { *o = this; return Steinberg::kResultOk; }
    Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
    Steinberg::uint32 PLUGIN_API release() override { return 1; }
    virtual void* PLUGIN_API getReaperApi (Steinberg::CStringA f)
    {
        const std::map<String, void*> m { { "GetLastTouchedFX", (void*) ltf }, { "GetTrack", (void*) gt }, { "GetMasterTrack", (void*) gm }, { "TrackFX_GetCount", (void*) cnt }, { "TrackFX_GetFXName", (void*) fname },
            { "TrackFX_GetFXGUID", (void*) guid }, { "guidToString", (void*) gstr }, { "TrackFX_GetNumParams", (void*) np }, { "TrackFX_GetParamName", (void*) pn }, { "TrackFX_GetParamNormalized", (void*) gp },
            { "TrackFX_SetParamNormalized", (void*) sp }, { "TrackFX_FormatParamValueNormalized", (void*) fp }, { "TrackFX_GetNamedConfigParm", (void*) gc }, { "TrackFX_SetNamedConfigParm", (void*) sc }, { "Undo_OnStateChange", (void*) undo } };
        auto i = m.find (f); return i == m.end() ? nullptr : i->second;
    }
    virtual void* PLUGIN_API getReaperParent (Steinberg::uint32) { return &trackDummy; }
    virtual void* PLUGIN_API reaperExtended (Steinberg::uint32, void*, void*, void*) { return nullptr; }
};

struct Head : AudioPlayHead
{
    double bpm = 120, ppq = 0; bool play = false;
    Optional<PositionInfo> getPosition() const override { PositionInfo p; p.setBpm (bpm); p.setPpqPosition (ppq); p.setIsPlaying (play); return p; }
};
static void setv (XYPadProcessor& p, const char* id, float v) { auto* q = p.apvts.getParameter (id); q->setValueNotifyingHost (q->convertTo0to1 (v)); }
static void playTo (XYPadProcessor& p, Head& h, double toPpq, int block)
{
    while (h.ppq < toPpq - 1e-9)
    {
        const int n = (int) jmin ((double) block, std::ceil ((toPpq - h.ppq) * 60.0 / h.bpm * 48000.0));
        AudioBuffer<float> a (2, n); a.clear(); MidiBuffer m; p.processBlock (a, m);
        h.ppq += n / 48000.0 * h.bpm / 60.0;
    }
}
static void set (XYPadProcessor& p, const char* id, float v) { p.apvts.getParameter (id)->setValueNotifyingHost (v); }
static void run (XYPadProcessor& p, int blocks = 1) { for (int i = 0; i < blocks; ++i) { AudioBuffer<float> a (2, 480); a.clear(); a.setSample (0, 5, 0.7f); MidiBuffer m; m.addEvent (MidiMessage::noteOn (1, 60, (uint8) 90), 3); p.processBlock (a, m); CHECK (a.getSample (0, 5) == 0.7f && m.getNumEvents() == 1); } }
static bool near (double a, double b, double e = 1e-3) { return std::abs (a - b) < e; }

struct EditorTest
{
    static MouseEvent ev (XYPadEditor& e, Point<float> p, int mods = 0) { p *= e.uiScale(); return MouseEvent (Desktop::getInstance().getMainMouseSource(), p, ModifierKeys (ModifierKeys::leftButtonModifier | mods), 0, 0, 0, 0, 0, &e, &e, Time::getCurrentTime(), p, Time::getCurrentTime(), 1, false); }
    static void drag (XYPadEditor& e, Point<float> a, Point<float> b, int mods = 0) { e.mouseDown (ev (e, a, mods)); for (int i = 1; i <= 20; ++i) e.mouseDrag (ev (e, a + (b - a) * ((float) i / 20), mods)); e.mouseUp (ev (e, b, mods)); }
    static void tests (XYPadEditor& e, XYPadProcessor& p)
    {
        for (int z = 0; z < 3; ++z)
        {
            e.mouseDown (ev (e, { e.sizeArea().getX() + 10 + (float) z * 72, e.sizeArea().getCentreY() }));
            CHECK (p.padSize == z); CHECK (near (p.uiScale, 1.0, 0.01)); CHECK (near (e.getWidth(), xy::padPixels[z] + 372, 1));
            const auto r = e.pad();
            for (auto& a : { e.sizeArea(), e.centreArea(), e.glideArea() }) CHECK (a.getRight() < e.group (0).getX() && a.getY() > r.getBottom());
            for (int s = 0; s < 8; ++s) CHECK (e.group (s / 4).contains (e.row (s)));
            CHECK (e.group (1).getBottom() < e.H() - 30);
            drag (e, r.getCentre(), { r.getRight() + 50, r.getY() - 80 }); CHECK (near (p.axis (0)->getValue(), 1) && near (p.axis (1)->getValue(), 1));
            drag (e, r.getCentre(), r.getCentre() + Point<float> (50, 0), ModifierKeys::shiftModifier); CHECK (near (p.axis (0)->getValue(), 1));
            drag (e, r.getCentre(), r.getCentre());
            drag (e, r.getCentre(), r.getCentre() + Point<float> (50, 0), ModifierKeys::shiftModifier); CHECK (near (p.axis (0)->getValue(), 0.5 + 10.0 / (r.getWidth() - 18)));
            drag (e, r.getCentre(), r.getCentre());
            drag (e, r.getCentre(), r.getCentre() + Point<float> (60, 25), ModifierKeys::ctrlModifier); CHECK (p.axis (0)->getValue() > 0.55f && near (p.axis (1)->getValue(), 0.5));
            drag (e, r.getCentre(), r.getTopLeft()); e.mouseDoubleClick (ev (e, r.getCentre())); CHECK (near (p.axis (0)->getValue(), 0.5) && near (p.axis (1)->getValue(), 0.5));
        }
        set (p, "spring", 1); drag (e, e.pad().getCentre(), e.pad().getTopLeft()); CHECK (near (p.axis (0)->getValue(), 0.5)); set (p, "spring", 0);
        // resize, close, reopen
        e.applySize (1.5f); CHECK (near (p.uiScale, 1.5, 0.01));
        e.applySize (1.0f);
    }
    static void motionTests (XYPadEditor& e, XYPadProcessor& p)
    {
        // flick throws the ball up and to the right
        setv (p, "mode", 2); setv (p, "bSync", 0);
        const auto r = e.pad();
        drag (e, r.getCentre(), r.getCentre() + Point<float> (60, -60));
        CHECK (std::abs (p.value ("bAngle") - 45) < 3); CHECK (! p.held);
        // the motion panel: click LFO, then a shape thumbnail
        auto ctls = e.motionCtls();
        e.mouseDown (ev (e, ctls[1].area.getCentre())); e.mouseUp (ev (e, ctls[1].area.getCentre())); CHECK (p.mode() == 1);
        setv (p, "mode", 3); ctls = e.motionCtls();
        int drawBtn = -1, knob = -1;
        for (int i = 0; i < (int) ctls.size(); ++i) { if (ctls[(size_t) i].icon == 207) drawBtn = i; if (ctls[(size_t) i].knob && ctls[(size_t) i].text == "Height") knob = i; }
        CHECK (drawBtn >= 0 && knob >= 0);
        const float before = p.value ("sSizeY"), w0 = p.value ("sSize");
        drag (e, ctls[(size_t) knob].area.getCentre(), ctls[(size_t) knob].area.getCentre() + Point<float> (0, -30)); CHECK (p.value ("sSizeY") > before + 0.1f && p.value ("sSize") == w0);
        // draw freehand: pick Draw, draw a circle around the top right
        e.mouseDown (ev (e, ctls[(size_t) drawBtn].area.getCentre())); e.mouseUp (ev (e, ctls[(size_t) drawBtn].area.getCentre()));
        CHECK ((int) p.value ("sShape") == 7 && e.drawingOn());
        const auto in = r.reduced (9);
        auto at = [&] (float x, float y) { return Point<float> (in.getX() + x * in.getWidth(), in.getBottom() - y * in.getHeight()); };
        e.mouseDown (ev (e, at (0.9f, 0.7f)));
        for (int i = 1; i <= 60; ++i) { const float a = MathConstants<float>::twoPi * i / 60; e.mouseDrag (ev (e, at (0.7f + 0.2f * std::cos (a), 0.7f + 0.2f * std::sin (a)))); }
        e.mouseUp (ev (e, at (0.9f, 0.7f)));
        CHECK (p.hasPath() && ! e.drawing); CHECK (std::abs (p.value ("x") - 0.7f) < 0.02f && std::abs (p.value ("sSize") - 0.4f) < 0.03f && std::abs (p.value ("sSizeY") - 0.4f) < 0.03f);
        // straight lines: three clicks and a double-click make a triangle
        p.drawStyle = 1; e.drawing = true;
        for (auto q : { at (0.1f, 0.1f), at (0.5f, 0.9f), at (0.9f, 0.1f) }) { e.mouseDown (ev (e, q)); e.mouseUp (ev (e, q)); }
        e.mouseDown (ev (e, at (0.9f, 0.1f))); e.mouseDoubleClick (ev (e, at (0.9f, 0.1f)));
        CHECK (p.hasPath() && p.drawnRaw.size() == 3 && ! e.drawing);
        CHECK (std::abs (p.value ("x") - 0.5f) < 0.01f && std::abs (p.value ("y") - 0.5f) < 0.01f);
    }
    static void assignAndRange (XYPadEditor& e, XYPadProcessor& p)
    {
        touchedFx = 0; touchedParam = 0;                                     // cutoff was already the last touched knob
        e.learn (0); e.checkLearn(); CHECK (p.countLinks (0) == 0 && e.learning == 0);
        fxs[0].v[0] = 0.4; e.checkLearn(); CHECK (p.countLinks (0) == 1 && e.learning == -1); CHECK (near (p.axis (0)->getValue(), 0.4)); CHECK (near (gp (nullptr, 0, 0), 0.4));
        e.learn (1); touchedParam = 1; e.checkLearn(); CHECK (p.countLinks (1) == 1);
        const double was = gp (nullptr, 0, 2);
        e.learn (0); touchedParam = 2; e.checkLearn(); CHECK (p.countLinks (0) == 2); CHECK (near (gp (nullptr, 0, 2), was));     // no jump
        e.selected[0] = 0;
        set (p, "glide", 0); set (p, "x", 0); run (p); const auto b = e.rowBar (0);
        drag (e, e.handle (0, 0, false), { b.getX() + b.getWidth() * 0.3f, b.getCentreY() }); drag (e, e.handle (0, 1, false), { b.getX() + b.getWidth() * 0.8f, b.getCentreY() });
        CHECK (near (p.links[0].start, 0.3, 0.005) && near (p.links[0].end, 0.8, 0.005));
        CHECK (near (gp (nullptr, 0, 0), 0.3, 0.005)); set (p, "x", 1); run (p); CHECK (near (gp (nullptr, 0, 0), 0.8, 0.005));
        e.mouseDown (ev (e, e.flipArea (0).getCentre())); CHECK (near (gp (nullptr, 0, 0), 0.3, 0.005)); e.mouseDown (ev (e, e.flipArea (0).getCentre()));
        // the X macro on the pad's edge: 20 % to 60 %, so the right edge of the pad is 60 % of the knob's range
        const auto xb = e.edgeBar (0);
        drag (e, e.handle (0, 0, true), { xb.getX() + xb.getWidth() * 0.2f, xb.getCentreY() }); drag (e, e.handle (0, 1, true), { xb.getX() + xb.getWidth() * 0.6f, xb.getCentreY() });
        CHECK (near (p.value ("xMin"), 0.2, 0.005) && near (p.value ("xMax"), 0.6, 0.005)); run (p); CHECK (near (gp (nullptr, 0, 0), 0.3 + 0.5 * 0.6, 0.006));
        e.mouseDoubleClick (ev (e, e.handle (0, 0, true))); CHECK (near (p.value ("xMin"), 0) && near (p.value ("xMax"), 1));
        // the Y macro, vertical
        const auto v = e.edgeBar (1); drag (e, e.handle (1, 1, true), { v.getCentreX(), v.getY() + v.getHeight() * 0.25f }); CHECK (near (p.value ("yMax"), 0.75, 0.005));
        e.mouseDoubleClick (ev (e, e.handle (1, 0, true)));
    }
};

static void shot (XYPadProcessor& p, const String& skin, int size, const File& out, bool themeOpen = false)
{
    p.padSize = size;
    ith::ensureLoaded(); std::unique_ptr<AudioProcessorEditor> e (p.createEditor());
    ith::state().skin = jmax (0, ith::skinIndex (skin)); ith::rebuild();
    if (themeOpen) e->getChildComponent (0)->setVisible (true);
    auto im = e->createComponentSnapshot (e->getLocalBounds(), true, 1.0f);
    out.deleteFile(); FileOutputStream o (out); PNGImageFormat().writeImageToStream (im, o);
}

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI gui; const File dir (argc > 1 ? argv[1] : "/tmp"); FakeHost host;
    auto p = std::make_unique<XYPadProcessor>(), q = std::make_unique<XYPadProcessor>();
    tTrack = 1;
    fxs.push_back ({ "VST3i: Spire (Reveal Sound)", { "Cutoff", "Resonance", "Reverb Mix", "Detune", "Drive" }, { 0.2, 0.3, 0.1, 0.5, 0.9 }, {}, nullptr, { 11 } });
    fxs.push_back ({ "VST3: XYPad (Ireground)", {}, {}, {}, p.get(), { 22 } });
    fxs.push_back ({ "VST3: XYPad (Ireground)", {}, {}, {}, q.get(), { 33 } });
    for (auto* x : { p.get(), q.get() }) { x->getVST3ClientExtensions()->setIHostApplication (&host); x->setRateAndBufferSizeDetails (48000, 480); x->prepareToPlay (48000, 480); run (*x); x->refreshLinks (true); }
    CHECK (p->ourFx == 1 && q->ourFx == 2);
    for (int i = 0; i < 8; ++i) CHECK (! p->getParameters()[i]->isAutomatable());      // the Link messengers stay out of automation
    CHECK (p->getParameters()[8]->isAutomatable());                                   // two pads on one track find themselves

    {   // glide
        set (*p, "glide", p->apvts.getParameter ("glide")->convertTo0to1 (100)); set (*p, "x", 1); run (*p); CHECK (p->live[0] > 0.5f && p->live[0] < 0.9f); run (*p, 10); CHECK (p->live[0] > 0.97f); run (*p, 20); CHECK (p->live[0] == 1.0f);
        set (*p, "on", 0); set (*p, "x", 0); run (*p, 30); CHECK (p->live[0] == 1.0f); set (*p, "on", 1); run (*p, 40); CHECK (p->live[0] == 0.0f);
    }
    {
        std::unique_ptr<AudioProcessorEditor> e (p->createEditor()); auto& ed = dynamic_cast<XYPadEditor&> (*e);
        EditorTest::tests (ed, *p); p->padSize = 1; ed.setSize (752, 586);
        EditorTest::assignAndRange (ed, *p);
        EditorTest::motionTests (ed, *p); setv (*p, "mode", 0);
    }
    {   // ---- motion engine
        XYPadProcessor m; Head h; m.setPlayHead (&h); m.setRateAndBufferSizeDetails (48000, 480); m.prepareToPlay (48000, 480);
        set (m, "glide", 0); setv (m, "mode", 1); setv (m, "l1Depth", 0.6f); setv (m, "l2Depth", 0.6f); set (m, "x", 0.05f); h.play = true;
        double worst = 0;
        for (int k = 1; k <= 40; ++k) { playTo (m, h, k * 0.1, 480); worst = jmax (worst, std::abs (std::hypot (m.live[0] - 0.5, m.live[1] - 0.5) - 0.3)); }
        CHECK (worst < 0.01);                                                     // the two LFOs draw a circle in the middle, wherever the dot was
        setv (m, "l1Depth", 1); setv (m, "l2Target", 0); setv (m, "l2On", 0); double lo = 1, hi = 0;
        for (int k = 1; k <= 40; ++k) { playTo (m, h, 4 + k * 0.1, 480); lo = jmin (lo, (double) m.live[0]); hi = jmax (hi, (double) m.live[0]); }
        CHECK (lo < 0.01 && hi > 0.99);                                           // 100 %: the whole macro, end to end
        setv (m, "l2On", 1); setv (m, "l2Target", 1); set (m, "x", 0.5f);
        // song-locked: the same place in the song gives the same position, whatever the block size
        setv (m, "mode", 3);
        for (int sh = 0; sh < 7; ++sh)
        {
            setv (m, "sShape", (float) sh);
            XYPadProcessor m2; Head h2; m2.setPlayHead (&h2); m2.prepareToPlay (48000, 128); set (m2, "glide", 0); setv (m2, "mode", 3); setv (m2, "sShape", (float) sh); h2.play = true;
            h.ppq = 0; playTo (m, h, 5.37, 480); playTo (m2, h2, 5.37, 97);
            CHECK (std::abs (m.live[0] - m2.live[0]) < 0.004 && std::abs (m.live[1] - m2.live[1]) < 0.004);
        }
        // every shape at full width and height fills the whole pad, even with the centre in a corner, and never gets squashed on a wall
        setv (m, "sSize", 1); setv (m, "sSizeY", 1); set (m, "x", 0.1f); set (m, "y", 0.15f); setv (m, "sDiv", 3);
        for (int sh = 0; sh < 7; ++sh)
        {
            setv (m, "sShape", (float) sh); h.ppq = 0; double x0 = 1, x1 = 0, y0 = 1, y1 = 0; int onWall = 0, n = 0;
            for (int k = 1; k <= 400; ++k) { playTo (m, h, k * 0.01, 480); const double x = m.live[0], y = m.live[1]; x0 = jmin (x0, x); x1 = jmax (x1, x); y0 = jmin (y0, y); y1 = jmax (y1, y); onWall += (x < 1e-4 || x > 1 - 1e-4 || y < 1e-4 || y > 1 - 1e-4); ++n; }
            CHECK (x0 < 0.03 && x1 > 0.97 && y0 < 0.03 && y1 > 0.97); CHECK (onWall < n / 20);
        }
        set (m, "x", 0.5f); set (m, "y", 0.5f);
        // the ball: stays on the pad, and the same throw gives the same path
        setv (m, "mode", 2); setv (m, "bAccel", 0.8f);
        XYPadProcessor m3; Head h3; m3.setPlayHead (&h3); m3.prepareToPlay (48000, 64); set (m3, "glide", 0); setv (m3, "mode", 2); setv (m3, "bAccel", 0.8f);
        h.play = false; h3.play = false; run (m); { AudioBuffer<float> a (2, 64); MidiBuffer mb; m3.processBlock (a, mb); }
        h.play = true; h3.play = true; h.ppq = 0; h3.ppq = 0;
        bool inside = true;
        for (int k = 1; k <= 64; ++k) { playTo (m, h, k * 0.25, 480); playTo (m3, h3, k * 0.25, 64); inside = inside && m.live[0] >= 0 && m.live[0] <= 1 && m.live[1] >= 0 && m.live[1] <= 1; }
        CHECK (inside); CHECK (std::abs (m.live[0] - m3.live[0]) < 0.02 && std::abs (m.live[1] - m3.live[1]) < 0.02);
        // gravity down with soft bounces: it ends up resting on the floor
        setv (m, "bAccel", 0); setv (m, "bGravity", 1); setv (m, "bBounce", 0.5f); m.rethrow = true; playTo (m, h, h.ppq + 40, 480); CHECK (m.live[1] < 0.01f);
        // held: the dot stays in the hand
        m.held = true; set (m, "x", 0.2f); set (m, "y", 0.8f); run (m, 2); CHECK (near (m.live[0], 0.2) && near (m.live[1], 0.8)); m.held = false;
        // a drawn path survives saving
        m.setDrawn ({ { -1, -1 }, { 1, -1 }, { 0, 1 } }); MemoryBlock mb; m.getStateInformation (mb); XYPadProcessor c2; c2.setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (c2.drawnRaw.size() == 3 && std::abs (c2.path()[255].y - 1) < 1e-6);
    }
    String msg; ReaperBridge::Touched t { &trackDummy, 0, 3 };
    CHECK (q->assign (1, t, msg) && q->countLinks (1) == 1); p->refreshLinks (true); CHECK (p->countLinks (0) == 2 && p->countLinks (1) == 1);    // pads don't mix up links
    // the same knob moved from X to Y, and full axis
    CHECK (p->assign (1, { &trackDummy, 0, 2 }, msg)); p->refreshLinks (true); CHECK (p->countLinks (0) == 1 && p->countLinks (1) == 2);
    const double keep = gp (nullptr, 0, 2); p->removeLink (p->linkFor (0, 2)); CHECK (near (gp (nullptr, 0, 2), keep)); CHECK (p->countLinks (1) == 1);
    CHECK (p->assign (0, { &trackDummy, 0, 2 }, msg));
    // save and load: window, pad size and position
    p->padSize = 2; p->uiScale = 1.25f; set (*p, "x", 0.3f); run (*p, 3); MemoryBlock mb; p->getStateInformation (mb); XYPadProcessor c; c.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (c.padSize == 2 && near (c.uiScale, 1.25) && near (c.axis (0)->getValue(), 0.3)); p->uiScale = 1.0f;
    // plugin order changes
    set (*p, "x", 0.62f); set (*p, "y", 0.7f); run (*p, 5);
    shot (*p, "Simple", 0, dir.getChildFile ("small.png")); shot (*p, "Simple", 1, dir.getChildFile ("medium.png")); shot (*p, "Simple", 2, dir.getChildFile ("large.png"));
    for (int m = 1; m <= 3; ++m) { setv (*p, "mode", (float) m); if (m == 3) setv (*p, "sShape", 4); shot (*p, "Simple", 1, dir.getChildFile ("mode" + String (m) + ".png")); }
    setv (*p, "sShape", 7); shot (*p, "Simple", 0, dir.getChildFile ("draw_small.png")); setv (*p, "mode", 2); shot (*p, "Simple", 0, dir.getChildFile ("bounce_small.png")); setv (*p, "mode", 0);
    shot (*p, "Graphite", 1, dir.getChildFile ("graphite.png")); shot (*p, "Silver", 1, dir.getChildFile ("silver.png")); shot (c, "Simple", 1, dir.getChildFile ("empty.png"), true);
    printf (fails ? "%d FAILED\n" : "all ok\n", fails); return fails;
}
