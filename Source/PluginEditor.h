#pragma once
#include <JuceHeader.h>
#include <deque>
#include "PluginProcessor.h"
#include "ThemePanel.h"

class XYPadEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit XYPadEditor (XYPadProcessor&);
    ~XYPadEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    friend struct EditorTest;
    using R = juce::Rectangle<float>;
    using P = juce::Point<float>;
    // Everything clickable. index = axis, link or pad size, depending on the kind.
    enum Kind { None, Pad, Power, ScaleBtn, ThemeBtn, Size, Glide, Spring, Centre, Assign, Row, RangeStart, RangeEnd, RangeBody, Flip, Remove };
    struct Hit { Kind kind = None; int index = 0; bool edge = false; bool operator== (const Hit& o) const { return kind == o.kind && index == o.index && edge == o.edge; } };

    void timerCallback() override;
    void setPadSize (int);
    void applySize (float scale);
    void setParam (const char* id, float normalised);
    void movePad (P delta, bool fine, bool lock);
    void sendPad();
    void learn (int axisIndex);
    void checkLearn();
    void say (const juce::String& t) { message = t; messageTicks = 240; repaint(); }
    Hit hitAt (P) const;
    juce::String tip() const;

    // ---- layout (unscaled); it follows the pad size
    float ps() const { return (float) xy::padPixels[proc.padSize.load()]; }
    float W() const { return ps() + 372.0f; }
    float H() const { return ps() + 206.0f; }
    float uiScale() const { return (float) getWidth() / W(); }
    P pos (const juce::MouseEvent& e) const { return e.position / uiScale(); }
    R pad() const { return { 44, 56, ps(), ps() }; }
    R powerArea() const { return { 18, 14, 24, 24 }; }
    R scaleArea() const { return { W() - 172, 14, 66, 24 }; }
    R themeArea() const { return { W() - 98, 14, 78, 24 }; }
    R glideArea() const { return { 10, ps() + 90, 70, 78 }; }
    R sizeArea() const { return { 90, ps() + 108, 214, 26 }; }
    R springArea() const { return { 90, ps() + 140, 130, 26 }; }
    R centreArea() const { return { 226, ps() + 140, 78, 26 }; }
    R group (int a) const { const float h = (ps() + 104.0f) / 2.0f; return { ps() + 58, 56 + (float) a * (h + 8), 304, h }; }
    R assignArea (int a) const { const auto g = group (a); return { g.getRight() - 92, g.getY() + 6, 82, 23 }; }
    R row (int link) const { const auto g = group (xy::axisOf (link)); const float h = juce::jmin (52.0f, (g.getHeight() - 38.0f) / 4.0f); return { g.getX() + 8, g.getY() + 34 + (float) (link % 4) * h, g.getWidth() - 16, h - 3 }; }
    R rowBar (int link) const { const auto r = row (link); return { r.getX() + 12, r.getBottom() - 15, r.getWidth() - 24, 10 }; }
    R flipArea (int link) const { const auto r = row (link); return { r.getRight() - 46, r.getY(), 20, r.getHeight() - 17 }; }
    R removeArea (int link) const { const auto r = row (link); return { r.getRight() - 23, r.getY(), 20, r.getHeight() - 17 }; }
    R edgeBar (int a) const { const auto p = pad(); return a == 0 ? R (p.getX() + 9, p.getBottom() + 8, p.getWidth() - 18, 14) : R (18, p.getY() + 9, 14, p.getHeight() - 18); }
    int shownLink (int a) const;                      // the parameter the pad's edge slider shows
    P handle (int link, double v, bool edge) const;   // where value v sits on a range slider
    P dotAt (float x, float y) const { const auto r = pad().reduced (9); return { r.getX() + x * r.getWidth(), r.getBottom() - y * r.getHeight() }; }

    void button (juce::Graphics&, R, const juce::String&, bool on, bool over, float alpha = 1.0f) const;
    void drawPad (juce::Graphics&) const;
    void drawGlide (juce::Graphics&) const;
    void drawRange (juce::Graphics&, int link, bool edge) const;
    void drawGroup (juce::Graphics&, int a) const;

    XYPadProcessor& proc;
    ThemePanel theme;
    juce::LookAndFeel_V4 look;
    Hit hover, active;
    P last, virt, lockSum;
    int lockAxis = -1, selected[2] { 0, 0 };
    double dragStart = 0, dragEnd = 0;
    P dragFrom;
    float glideDrag = 0;
    int learning = -1;
    ReaperBridge::Touched base; bool baseValid = false; double baseValue = 0;
    struct Crumb { float x, y; juce::uint32 time; };
    std::deque<Crumb> trail;
    juce::String message;
    int messageTicks = 0, ticks = 0, fxCount = -1;
    juce::uint32 lastFull = 0;
    float shown[4] { -1, -1, -1, -1 };
    bool sizeReady = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (XYPadEditor)
};
