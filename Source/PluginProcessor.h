#pragma once
#include <JuceHeader.h>
#include "ReaperBridge.h"

// XY Pad: two automatable parameters (X and Y) that drive up to four parameters each,
// on any plugin of the same REAPER track. The links themselves are REAPER parameter links.
namespace xy
{
    constexpr int perAxis = 4, numLinks = perAxis * 2;       // links 0-3 follow X, 4-7 follow Y
    inline int axisOf (int link) { return link / perAxis; }
    constexpr int padPixels[3] = { 260, 380, 560 };
}

class XYPadProcessor : public juce::AudioProcessor
{
public:
    XYPadProcessor();

    void prepareToPlay (double rate, int) override { sr = rate > 0 ? rate : 48000.0; snap = true; resend = true; }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "XY Pad"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    juce::VST3ClientExtensions* getVST3ClientExtensions() override { return &ext; }

    juce::AudioProcessorValueTreeState apvts;
    juce::RangedAudioParameter* axis (int a) const { return apvts.getParameter (a == 0 ? "x" : "y"); }
    bool isOn() const { return apvts.getRawParameterValue ("on")->load() > 0.5f; }
    std::atomic<float> live[2] { 0.5f, 0.5f };               // after the glide
    std::atomic<bool> playing { false };

    // ---- links (message thread)
    struct Link { bool valid = false; juce::String guid, fxName, name; int fx = -1, param = -1; double start = 0, end = 1; };
    std::array<Link, xy::numLinks> links;
    enum class Status { notReaper, notFound, ok } status = Status::notReaper;
    ReaperBridge reaper;
    int ourFx = -1;

    void refreshLinks (bool full);
    bool assign (int axisIndex, const ReaperBridge::Touched&, juce::String& message);
    int  linkFor (int fx, int param) const;
    void setRange (int link, double start, double end);
    void removeLink (int link);
    int  countLinks (int axisIndex) const;
    juce::String format (int link, double v) const;

    std::atomic<float> uiScale { 1.0f };
    std::atomic<int> padSize { 1 };

private:
    struct Ext : juce::VST3ClientExtensions
    {
        explicit Ext (XYPadProcessor& o) : owner (o) {}
        void setIHostApplication (Steinberg::FUnknown* p) override { owner.reaper.connect (p); }
        XYPadProcessor& owner;
    } ext { *this };

    static juce::AudioProcessorValueTreeState::ParameterLayout layout (const juce::String& token);
    XYPadProcessor (const juce::String& token);
    int findOurFx (void* track) const;
    bool readLink (void* track, int fx, int param, int& index, Link&) const;

    const juce::String token;                                // unique per copy, so each one can find itself on the track
    std::array<juce::RangedAudioParameter*, xy::numLinks> outs {};
    float sent[2] { -1.0f, -1.0f };
    double sr = 48000.0;
    std::atomic<bool> snap { true }, resend { true };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (XYPadProcessor)
};
