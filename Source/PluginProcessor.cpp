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
        auto at = AudioParameterFloatAttributes().withAutomatable (true);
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

void XYPadProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer&)     // audio and MIDI pass straight through
{
    if (auto* ph = getPlayHead()) if (auto pos = ph->getPosition()) playing = pos->getIsPlaying();

    const bool jump = snap.exchange (false), again = resend.exchange (false);
    if (! isOn() && ! again) return;                                            // off: everything holds its place
    const float ms = apvts.getRawParameterValue ("glide")->load();
    // the glide time is the time to get (almost) all the way there
    const float k = jump || ms < 0.5f ? 1.0f : 1.0f - (float) std::exp (-4.0 * buffer.getNumSamples() / (sr * ms * 0.001));
    for (int a = 0; a < 2; ++a)
    {
        const float target = apvts.getRawParameterValue (a == 0 ? "x" : "y")->load();
        float v = live[a].load();
        if (isOn()) v += (target - v) * k;
        if (isOn() && std::abs (target - v) < 2.0e-4f) v = target;
        live[a] = v;
        if (! again && std::abs (v - sent[a]) < 1.0e-5f) continue;
        sent[a] = v;
        for (int i = 0; i < xy::perAxis; ++i) outs[(size_t) (a * xy::perAxis + i)]->setValueNotifyingHost (v);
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
        p->beginChangeGesture(); p->setValueNotifyingHost ((float) now); p->endChangeGesture();
        live[a] = (float) now;
    }
    else
    {
        const double d = live[a].load();
        if (now <= d) end = d > 0 ? now / d : 1.0;
        else start = (now - d) / (1.0 - d);
    }
    if (old >= 0) { links[(size_t) old] = {}; }
    outs[(size_t) s]->setValueNotifyingHost (live[a].load());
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
    const double now = li.start + (li.end - li.start) * live[xy::axisOf (s)].load();       // leave the knob where it is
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
    if (auto xml = st.createXml()) copyXmlToBinary (*xml, dest);
}

void XYPadProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    const auto st = ValueTree::fromXml (*xml);
    uiScale = jlimit (0.75f, 2.5f, (float) st.getProperty ("uiScale", 1.0f));
    padSize = jlimit (0, 2, (int) st.getProperty ("padSize", 1));
    apvts.replaceState (st);
    snap = true; resend = true;
}

AudioProcessorEditor* XYPadProcessor::createEditor() { return new XYPadEditor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new XYPadProcessor(); }
