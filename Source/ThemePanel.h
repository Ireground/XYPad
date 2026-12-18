#pragma once
#include <JuceHeader.h>
#include "IregroundTheme.h"

namespace ui
{
    juce::Font font (float size, bool bold = false);
    juce::Colour fill();        // colour of a selected button
    juce::Colour button (bool over);
    float round();              // corner radius of buttons
}

// Skins and theme adjustments, shared with the other Ireground plugins
class ThemePanel : public juce::Component, private juce::ChangeListener
{
public:
    ThemePanel() { setSize (panelW, panelH); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent& e) override { if (dragSlider >= 0) setSlider (dragSlider, e.position.x); }
    void mouseUp (const juce::MouseEvent&) override     { if (dragSlider >= 0) { dragSlider = -1; changed (true); } }
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    std::function<void()> onChange;
    static constexpr int panelW = 340, panelH = 352;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    using R = juce::Rectangle<float>;
    R skinArea (int i) const   { const float w = ((float) panelW - 32.0f - 18.0f) / 4.0f; return { 16.0f + (float) i * (w + 6.0f), 46.0f, w, 28.0f }; }
    R sliderArea (int k) const { return { 16.0f, k == 0 ? 102.0f : 270.0f, (float) panelW - 32.0f, 22.0f }; }
    R accentArea (int i) const { return { 16.0f + (float) i * 34.5f, 154.0f, 26.0f, 26.0f }; }
    R tintArea (int i) const   { return { 16.0f + (float) i * 34.5f, 212.0f, 26.0f, 26.0f }; }
    R resetArea() const { return { 16.0f, (float) panelH - 42.0f, 116.0f, 26.0f }; }
    R closeArea() const { return { (float) panelW - 38.0f, 12.0f, 22.0f, 22.0f }; }
    void setSlider (int which, float x);
    void changed (bool store);
    int dragSlider = -1;
};
