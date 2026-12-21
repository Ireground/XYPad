#include "PluginProcessor.h"
#include "PluginEditor.h"
using namespace juce;

AudioProcessorValueTreeState::ParameterLayout XYPadProcessor::layout (const String& token)
{
    AudioProcessorValueTreeState::ParameterLayout l;
    auto pct = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v * 100)) + " %"; });

    // The links MUST stay first and in this order: REAPER stores links by parameter number.
    for (int i = 0; i < xy::numLinks; ++i)
    {
        auto at = AudioParameterFloatAttributes().withAutomatable (false);      // messengers for the links: never recorded as envelopes
        // Link 1 answers with this copy's own token. Another copy on the same track answers with another one.
        if (i == 0) at = at.withStringFromValueFunction ([token] (float, int) { return token; });
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "link" + String (i + 1), 1 }, "Link " + String (i + 1) + " (internal)",
                                                      NormalisableRange<float> (0, 1), 0.5f, at));
    }
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "x", 1 }, "X", NormalisableRange<float> (0, 1), 0.5f, pct));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "y", 1 }, "Y", NormalisableRange<float> (0, 1), 0.5f, pct));
    NormalisableRange<float> ms (0, 2000, 1); ms.setSkewForCentre (200);
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "glide", 1 }, "Glide", ms, 30.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return v < 0.5f ? String ("Off") : String (roundToInt (v)) + " ms"; })));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "spring", 1 }, "Spring back", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "on", 1 }, "On", true));

    // ---- 1.1: the dot moves by itself (added after the 1.0 parameters, so saved projects keep working)
    using namespace motion;
    StringArray divs, lfoShapes, shapes;
    for (auto* d : divisionNames) divs.add (d);
    for (auto* d : lfoShapeNames) lfoShapes.add (d);
    for (auto* d : shapeNames) shapes.add (d);
    auto hz = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, v < 1 ? 2 : 1) + " Hz"; });
    auto deg = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + String::fromUTF8 ("\xc2\xb0"); });
    auto pct100 = AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v * 100)) + " %"; });
    NormalisableRange<float> rate (0.02f, 20.0f); rate.setSkewForCentre (1.0f);

    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Motion", StringArray { "Hand", "LFO", "Bounce", "Shape" }, 0));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "restart", 1 }, "Restart", StringArray { "Song", "Notes", "Free" }, 0));
    for (int i = 1; i <= 2; ++i)
    {
        const String id = "l" + String (i), nm = "LFO " + String (i) + " ";
        l.add (std::make_unique<AudioParameterBool>   (ParameterID { id + "On", 1 }, nm + "On", true));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { id + "Target", 1 }, nm + "Moves", StringArray { "X", "Y", "Both" }, i - 1));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { id + "Shape", 1 }, nm + "Shape", lfoShapes, 0));
        l.add (std::make_unique<AudioParameterBool>   (ParameterID { id + "Sync", 1 }, nm + "Sync", true));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { id + "Rate", 1 }, nm + "Rate", rate, 0.5f, hz));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { id + "Div", 1 }, nm + "Division", divs, 3));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { id + "Depth", 1 }, nm + "Depth", NormalisableRange<float> (0, 1), 1.0f, pct100));
        l.add (std::make_unique<AudioParameterFloat>  (ParameterID { id + "Phase", 1 }, nm + "Phase", NormalisableRange<float> (0, 360, 1), i == 2 ? 90.0f : 0.0f, deg));
    }
    l.add (std::make_unique<AudioParameterBool>   (ParameterID { "bSync", 1 }, "Ball Sync", true));
    l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "bRate", 1 }, "Ball Throw", rate, 1.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, v < 1 ? 2 : 1) + " /s"; })));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "bDiv", 1 }, "Ball Throw (synced)", divs, 7));
    l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "bAngle", 1 }, "Ball Angle", NormalisableRange<float> (0, 360, 1), 35.0f, deg));
    l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "bGravity", 1 }, "Ball Gravity", NormalisableRange<float> (-1, 1), 0.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { const int p = roundToInt (std::abs (v) * 100); return p == 0 ? String ("Off") : (v > 0 ? "Down " : "Up ") + String (p) + " %"; })));
    l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "bBounce", 1 }, "Ball Bounciness", NormalisableRange<float> (0, 1), 1.0f, pct100));
    l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "bAccel", 1 }, "Ball Acceleration", NormalisableRange<float> (-1, 1), 0.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { const int p = roundToInt (v * 100); return p == 0 ? String ("Off") : (p > 0 ? "+" : "") + String (p) + " %"; })));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "sShape", 1 }, "Shape", shapes, 4));
    l.add (std::make_unique<AudioParameterBool>   (ParameterID { "sBoth", 1 }, "Shape Both ways", false));
    l.add (std::make_unique<AudioParameterBool>   (ParameterID { "sSync", 1 }, "Shape Sync", true));
    l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "sRate", 1 }, "Shape Rate", rate, 0.25f, hz));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "sDiv", 1 }, "Shape Division", divs, 1));
    l.add (std::make_unique<AudioParameterFloat>  (ParameterID { "sSize", 1 }, "Shape Width", NormalisableRange<float> (0.05f, 1), 0.7f, pct100));
    // 1.2: the X and Y macros' ends
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "xMin", 1 }, "X Macro Start", NormalisableRange<float> (0, 1), 0.0f, pct100));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "xMax", 1 }, "X Macro End", NormalisableRange<float> (0, 1), 1.0f, pct100));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "yMin", 1 }, "Y Macro Start", NormalisableRange<float> (0, 1), 0.0f, pct100));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "yMax", 1 }, "Y Macro End", NormalisableRange<float> (0, 1), 1.0f, pct100));
    // 1.3
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "sSizeY", 1 }, "Shape Height", NormalisableRange<float> (0.05f, 1), 0.7f, pct100));
    return l;
}

XYPadProcessor::XYPadProcessor() : XYPadProcessor ("XYPad-" + Uuid().toString().substring (0, 12)) {}

XYPadProcessor::XYPadProcessor (const String& t)
    : AudioProcessor (BusesProperties().withInput ("Input", AudioChannelSet::stereo(), true).withOutput ("Output", AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "XYPad", layout (t)), token (t)
{
    for (int i = 0; i < xy::numLinks; ++i) outs[(size_t) i] = apvts.getParameter ("link" + String (i + 1));
}

bool XYPadProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto o = l.getMainOutputChannelSet();
    return (o == AudioChannelSet::stereo() || o == AudioChannelSet::mono()) && l.getMainInputChannelSet() == o;
}

motion::Pt XYPadProcessor::motionTarget (int n, bool playStarted, bool noteOn, double ppq, bool hasPpq)
{
    using namespace motion;
    const Pt centre { value ("x"), value ("y") };
    const int m = mode();
    const double bpm = bpmNow.load(), secs = n / sr;
    const bool modeChanged = std::exchange (lastMode, m) != m;

    // time, in beats and seconds, from the chosen starting point
    const int restart = (int) value ("restart");
    if (noteOn) { noteBeats = freeBeats; noteSecs = freeSecs; }
    double tb = freeBeats, ts = freeSecs;
    freeBeats += secs * bpm / 60.0;
    freeSecs += secs;
    if (restart == song && playing && hasPpq) { tb = ppq + secs * bpm / 60.0; ts = tb * 60.0 / bpm; }      // where the block ends
    else if (restart == notes) { tb = freeBeats - noteBeats; ts = freeSecs - noteSecs; }
    else { tb = freeBeats; ts = freeSecs; }

    if (m == bounce)
    {
        const bool sync = value ("bSync") > 0.5f;
        const float now[4] { value ("bAngle"), value ("bRate"), value ("bDiv"), (float) sync };
        bool again = rethrow.exchange (false) || modeChanged || ! std::equal (now, now + 4, lastThrow);
        std::copy (now, now + 4, lastThrow);
        if (restart == song && playStarted) again = true;
        if (restart == notes && noteOn) again = true;
        if (held) { ball.p = centre; ballBase = ball.total; ballSamples = 0; return centre; }
        if (again) { ball.throwFrom (centre, value ("bAngle")); ballBase = 0; ballSamples = 0; }
        const double rate = sync ? bpm / 60.0 / divisionBeats[juce::jlimit (0, numDivisions - 1, (int) value ("bDiv"))] / sr
                                 : value ("bRate") / sr;          // trips per sample
        if (rate != ballRate) { ballBase += ballSamples * ballRate; ballSamples = 0; ballRate = rate; if (again) ballBase = 0; }
        ballSamples += n;
        ball.advanceTo (ballBase + ballSamples * ballRate, value ("bGravity"), value ("bBounce"), value ("bAccel"));
        return ball.p;
    }
    if (held || m == hand) return centre;

    if (m == lfo)
    {
        Pt p { 0.5, 0.5 };                       // 100 % depth sweeps the whole macro, from end to end
        for (int i = 0; i < 2; ++i)
        {
            const String id = "l" + String (i + 1);
            auto v = [&] (const char* k) { return apvts.getRawParameterValue (id + k)->load(); };
            if (v ("On") < 0.5f) continue;
            const double phase = (v ("Sync") > 0.5f ? tb / divisionBeats[juce::jlimit (0, numDivisions - 1, (int) v ("Div"))] : ts * v ("Rate")) + v ("Phase") / 360.0;
            const double d = lfoValue ((int) v ("Shape"), phase, (uint32_t) (i + 1)) * v ("Depth") * 0.5;
            const int target = (int) v ("Target");
            if (target != 1) p.x += d;
            if (target != 0) p.y += d;
        }
        return p;
    }
    // shape
    const double trips = value ("sSync") > 0.5f ? tb / divisionBeats[juce::jlimit (0, numDivisions - 1, (int) value ("sDiv"))] : ts * value ("sRate");
    const int s = (int) value ("sShape");
    if (s == drawShape && ! hasPath()) return centre;
    const auto o = shapePoint (s, tripPosition (trips, value ("sBoth") > 0.5f), &path());
    const double w = value ("sSize"), h = value ("sSizeY");
    const auto c = shapeCentre (centre, w, h);
    return { c.x + o.x * w * 0.5, c.y + o.y * h * 0.5 };
}

void XYPadProcessor::rebuildPath()
{
    const int next = 1 - pathIndex.load();
    paths[(size_t) next] = motion::makePath (drawnRaw, drawSmooth);
    pathIndex = next;
}

void XYPadProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)     // audio and MIDI pass straight through
{
    double ppq = 0; bool hasPpq = false, play = false;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            play = pos->getIsPlaying();
            if (auto b = pos->getBpm()) bpmNow = (float) jlimit (20.0, 999.0, *b);
            if (auto q = pos->getPpqPosition()) { ppq = *q; hasPpq = true; }
        }
    playing = play;
    const bool was = std::exchange (wasPlaying, play), started = play && ! was;
    bool noteOn = false;
    for (const auto m : midi) if (m.getMessage().isNoteOn()) noteOn = true;
    const auto goal = motionTarget (buffer.getNumSamples(), started, noteOn, ppq, hasPpq);

    const bool jump = snap.exchange (false), again = resend.exchange (false);
    if (! isOn() && ! again) return;                                            // off: everything holds its place
    const float ms = apvts.getRawParameterValue ("glide")->load();
    // the glide time is the time to get (almost) all the way there
    const float k = jump || ms < 0.5f ? 1.0f : 1.0f - (float) std::exp (-4.0 * buffer.getNumSamples() / (sr * ms * 0.001));
    for (int a = 0; a < 2; ++a)
    {
        const float target = (float) jlimit (0.0, 1.0, a == 0 ? goal.x : goal.y);
        float v = live[a].load();
        if (isOn()) v += (target - v) * k;
        if (isOn() && std::abs (target - v) < 2.0e-4f) v = target;
        live[a] = v;
        const float mv = (float) jlimit (0.0, 1.0, macroOf (a, v));
        if (! again && std::abs (mv - sent[a]) < 1.0e-5f) continue;
        sent[a] = mv;
        for (int i = 0; i < xy::perAxis; ++i) outs[(size_t) (a * xy::perAxis + i)]->setValueNotifyingHost (mv);
    }
}

//==============================================================================
//  REAPER links
//==============================================================================
int XYPadProcessor::findOurFx (void* track) const
{
    int first = -1, count = 0;
    for (int i = 0; i < reaper.getFXCount (track); ++i)
    {
        if (! reaper.getParamName (track, i, 0).startsWith ("Link 1 (internal)") || reaper.getParamName (track, i, xy::numLinks) != "X") continue;
        if (reaper.formatParamValue (track, i, 0, 0.5) == token) return i;
        if (first < 0) first = i;
        ++count;
    }
    return count == 1 ? first : -1;
}

bool XYPadProcessor::readLink (void* track, int fx, int p, int& index, Link& li) const
{
    const String k = "param." + String (p) + ".";
    if (reaper.getConfig (track, fx, k + "plink.active") != "1" || reaper.getConfig (track, fx, k + "plink.effect").getIntValue() != ourFx) return false;
    index = reaper.getConfig (track, fx, k + "plink.param").getIntValue();
    if (index < 0 || index >= xy::numLinks) return false;
    li.valid = true; li.fx = fx; li.param = p;
    li.start = reaper.getConfig (track, fx, k + "mod.baseline").getDoubleValue() + reaper.getConfig (track, fx, k + "plink.offset").getDoubleValue();
    li.end = li.start + reaper.getConfig (track, fx, k + "plink.scale").getDoubleValue();
    li.guid = reaper.getFXGuid (track, fx);
    li.fxName = reaper.getFXName (track, fx);
    li.name = reaper.getParamName (track, fx, p);
    return true;
}

void XYPadProcessor::refreshLinks (bool full)
{
    auto* track = reaper.isAvailable() ? reaper.getTrack() : nullptr;
    if (track == nullptr) { status = Status::notReaper; return; }
    const int before = ourFx;
    ourFx = findOurFx (track);
    status = ourFx < 0 ? Status::notFound : Status::ok;
    if (ourFx < 0) return;
    full = full || ourFx != before;

    for (int s = 0; s < xy::numLinks && ! full; ++s)        // quick look at the links we know
    {
        auto& li = links[(size_t) s];
        if (! li.valid) continue;
        const int fx = reaper.getFXGuid (track, li.fx) == li.guid ? li.fx : reaper.findFXByGuid (track, li.guid);
        Link fresh; int index = -1;
        if (fx < 0 || ! readLink (track, fx, li.param, index, fresh) || index != s) full = true;
        else li = fresh;
    }
    if (! full) return;

    std::array<Link, xy::numLinks> found;
    for (int fx = 0; fx < reaper.getFXCount (track); ++fx)
        if (fx != ourFx)
            for (int p = 0, n = reaper.getNumParams (track, fx); p < n; ++p)
            {
                Link li; int index = -1;
                if (readLink (track, fx, p, index, li)) found[(size_t) index] = li;
            }
    links = found;
}

int XYPadProcessor::linkFor (int fx, int param) const
{
    for (int i = 0; i < xy::numLinks; ++i) if (links[(size_t) i].valid && links[(size_t) i].fx == fx && links[(size_t) i].param == param) return i;
    return -1;
}

int XYPadProcessor::countLinks (int a) const
{
    int n = 0;
    for (int i = 0; i < xy::perAxis; ++i) n += links[(size_t) (a * xy::perAxis + i)].valid;
    return n;
}

bool XYPadProcessor::assign (int a, const ReaperBridge::Touched& t, String& message)
{
    auto* track = reaper.getTrack();
    if (track == nullptr || t.track != track || ourFx < 0 || t.fx == ourFx) return false;
    const String name = reaper.getParamName (track, t.fx, t.param), axisName = a == 0 ? "X" : "Y";

    const int old = linkFor (t.fx, t.param);
    if (old >= 0 && xy::axisOf (old) == a) { message = name + " is already on " + axisName; return true; }
    int s = -1;
    for (int i = xy::perAxis; --i >= 0;) if (! links[(size_t) (a * xy::perAxis + i)].valid) s = a * xy::perAxis + i;
    if (s < 0) { message = axisName + " is full: four parameters is the maximum"; return true; }

    // Nothing should jump in the sound: the first parameter gets the full range and the dot moves to it,
    // the next ones get the widest range that passes through their present value at the dot's place.
    const double now = jlimit (0.0, 1.0, reaper.getParamNormalized (track, t.fx, t.param));
    double start = 0, end = 1;
    if (countLinks (a) == 0)
    {
        auto* p = axis (a);
        const auto pad = (float) padFor (a, now);
        p->beginChangeGesture(); p->setValueNotifyingHost (pad); p->endChangeGesture();
        live[a] = pad;
    }
    else
    {
        const double d = macroValue (a);
        if (now <= d) end = d > 0 ? now / d : 1.0;
        else start = (now - d) / (1.0 - d);
    }
    if (old >= 0) { links[(size_t) old] = {}; }
    outs[(size_t) s]->setValueNotifyingHost ((float) macroValue (a));
    resend = true;                                          // the audio side must not think it already sent this

    const String k = "param." + String (t.param) + ".";
    reaper.setConfig (track, t.fx, k + "mod.active", "1");
    reaper.setConfig (track, t.fx, k + "plink.effect", String (ourFx));
    reaper.setConfig (track, t.fx, k + "plink.param", String (s));
    reaper.setConfig (track, t.fx, k + "plink.active", "1");
    links[(size_t) s] = { true, reaper.getFXGuid (track, t.fx), reaper.getFXName (track, t.fx), name, t.fx, t.param, start, end };
    setRange (s, start, end);
    reaper.undoPoint ("XY Pad: assign " + name + " to " + axisName);
    message = links[(size_t) s].fxName + "  >  " + name + "  is on " + axisName;
    return true;
}

void XYPadProcessor::setRange (int s, double start, double end)
{
    auto& li = links[(size_t) s];
    auto* track = reaper.getTrack();
    if (! li.valid || track == nullptr) return;
    li.start = jlimit (0.0, 1.0, start); li.end = jlimit (0.0, 1.0, end);
    const String k = "param." + String (li.param) + ".";
    reaper.setConfig (track, li.fx, k + "mod.baseline", String (li.start, 6));
    reaper.setConfig (track, li.fx, k + "plink.offset", "0");
    reaper.setConfig (track, li.fx, k + "plink.scale", String (li.end - li.start, 6));
}

void XYPadProcessor::removeLink (int s)
{
    const auto li = links[(size_t) s];
    links[(size_t) s] = {};
    auto* track = reaper.getTrack();
    if (! li.valid || track == nullptr) return;
    const double now = li.start + (li.end - li.start) * macroValue (xy::axisOf (s));       // leave the knob where it is
    const String k = "param." + String (li.param) + ".";
    reaper.setConfig (track, li.fx, k + "plink.active", "0");
    if (reaper.getConfig (track, li.fx, k + "lfo.active") != "1" && reaper.getConfig (track, li.fx, k + "acs.active") != "1")
        reaper.setConfig (track, li.fx, k + "mod.active", "0");
    reaper.setParamNormalized (track, li.fx, li.param, now);
    reaper.undoPoint ("XY Pad: remove " + li.name);
}

String XYPadProcessor::format (int s, double v) const
{
    const auto& li = links[(size_t) s];
    return li.valid ? reaper.formatParamValue (reaper.getTrack(), li.fx, li.param, v) : String();
}

//==============================================================================
void XYPadProcessor::getStateInformation (MemoryBlock& dest)
{
    auto st = apvts.copyState();
    st.setProperty ("uiScale", uiScale.load(), nullptr);
    st.setProperty ("padSize", padSize.load(), nullptr);
    String pts;
    for (auto& q : drawnRaw) pts << String (q.x, 4) << "," << String (q.y, 4) << ";";
    st.setProperty ("path", pts, nullptr);
    st.setProperty ("drawStyle", drawStyle, nullptr);
    st.setProperty ("drawSmooth", drawSmooth, nullptr);
    if (auto xml = st.createXml()) copyXmlToBinary (*xml, dest);
}

void XYPadProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    const auto st = ValueTree::fromXml (*xml);
    uiScale = jlimit (0.75f, 2.5f, (float) st.getProperty ("uiScale", 1.0f));
    padSize = jlimit (0, 2, (int) st.getProperty ("padSize", 1));
    drawStyle = jlimit (0, 1, (int) st.getProperty ("drawStyle", 0));
    drawSmooth = jlimit (0.0f, 1.0f, (float) st.getProperty ("drawSmooth", 0.3f));
    std::vector<motion::Pt> raw;
    for (auto& t : StringArray::fromTokens (st.getProperty ("path").toString(), ";", ""))
        if (t.contains (",")) raw.push_back ({ t.upToFirstOccurrenceOf (",", false, false).getDoubleValue(), t.fromFirstOccurrenceOf (",", false, false).getDoubleValue() });
    setDrawn (std::move (raw));
    apvts.replaceState (st);
    snap = true; resend = true; rethrow = true;
}

AudioProcessorEditor* XYPadProcessor::createEditor() { return new XYPadEditor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new XYPadProcessor(); }
