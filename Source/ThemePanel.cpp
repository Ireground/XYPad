#include "ThemePanel.h"
using namespace juce;

namespace ui
{
    Font font (float size, bool bold)
    {
       #if JUCE_WINDOWS
        return Font (FontOptions ("Segoe UI", size * 1.08f, bold ? Font::bold : Font::plain));
       #else
        return Font (FontOptions (size, bold ? Font::bold : Font::plain));
       #endif
    }
    Colour fill()
    {
        const auto& t = ith::palette();
        return t.knobStyle == 3 ? t.accent.withMultipliedSaturation (0.62f).withMultipliedBrightness (0.94f) : t.accent;
    }
    Colour button (bool over)
    {
        const auto& t = ith::palette();
        const auto c = t.knobStyle == 4 ? t.inset : t.inset2;
        return over ? (t.dark ? c.brighter (0.14f) : c.darker (0.06f)) : c;
    }
    float round() { return ith::palette().knobStyle == 3 ? 10.0f : 5.0f; }
}

void ThemePanel::paint (Graphics& g)
{
    const auto& T = ith::palette();
    auto& st = ith::state();
    const auto& a = st.cur();
    const auto mouse = getMouseXYRelative().toFloat();
    const bool over = isMouseOver (true);
    auto r = getLocalBounds().toFloat();
    g.setColour (T.panel); g.fillRoundedRectangle (r, 10.0f);
    g.setColour (T.accent.withAlpha (0.6f)); g.drawRoundedRectangle (r.reduced (0.6f), 10.0f, 1.2f);
    g.setColour (T.text); g.setFont (ui::font (16.0f, true));
    g.drawText ("Theme", 16, 10, 200, 26, Justification::centredLeft);
    const auto x = closeArea().reduced (6.0f);
    g.setColour (over && closeArea().contains (mouse) ? T.text : T.label);
    g.drawLine ({ x.getTopLeft(), x.getBottomRight() }, 1.8f); g.drawLine ({ x.getTopRight(), x.getBottomLeft() }, 1.8f);

    for (int i = 0; i < ith::numSkins; ++i)
    {
        const auto b = skinArea (i);
        const bool on = st.skin == i;
        g.setColour (on ? ui::fill() : ui::button (over && b.contains (mouse)));
        g.fillRoundedRectangle (b, 6.0f);
        g.setColour (on ? ith::onColour (ui::fill()) : T.text);
        g.setFont (ui::font (13.0f, true));
        g.drawText (ith::skins[i].name, b, Justification::centred);
    }
    g.setFont (ui::font (12.5f)); g.setColour (T.label);
    g.drawText ("Accent", 16, 134, 200, 16, Justification::centredLeft);
    g.drawText ("Background tint", 16, 192, 200, 16, Justification::centredLeft);
    for (int k = 0; k < 2; ++k)
    {
        const auto s = sliderArea (k);
        const float v = k == 0 ? 1.0f - a.bright : a.tintStrength, al = k == 0 || a.tint != 0 ? 1.0f : 0.4f;
        g.setColour (T.label.withMultipliedAlpha (al)); g.setFont (ui::font (12.5f));
        g.drawText (k == 0 ? "Brightness" : "Tint strength", s.translated (0, -18).withHeight (16), Justification::centredLeft);
        const float x0 = s.getX() + 8, x1 = s.getRight() - 8, y = s.getCentreY(), hx = x0 + v * (x1 - x0);
        g.setColour (T.track.withAlpha (0.6f * al)); g.fillRoundedRectangle (x0, y - 2, x1 - x0, 4, 2);
        g.setColour (T.accent.withMultipliedAlpha (al)); g.fillRoundedRectangle (x0, y - 2, hx - x0, 4, 2);
        g.setColour (T.panel); g.fillEllipse (hx - 9, y - 9, 18, 18);
        g.setColour (T.accent.withMultipliedAlpha (al)); g.fillEllipse (hx - 7, y - 7, 14, 14);
    }
    bool swatch = false;
    for (auto c : ith::accents) if (a.accent == Colour (c)) swatch = true;
    for (int i = 0; i <= ith::numAccents; ++i)
    {
        const auto b = accentArea (i);
        const bool custom = i == ith::numAccents, on = custom ? ! swatch : a.accent == Colour (ith::accents[i]);
        g.setColour (custom ? st.accentNow() : Colour (ith::accents[i])); g.fillEllipse (b.reduced (2));
        if (custom) { g.setColour (ith::onColour (st.accentNow())); g.setFont (ui::font (16, true)); g.drawText ("+", b, Justification::centred); }
        if (on) { g.setColour (T.text); g.drawEllipse (b, 2.0f); }
    }
    for (int i = 0; i < ith::numTints; ++i)
    {
        const auto b = tintArea (i);
        g.setColour (ith::hsl (ith::tints[i].hue, jmin (100.0f, ith::tints[i].sat * 1.8f), 55)); g.fillEllipse (b.reduced (2));
        if (a.tint == i) { g.setColour (T.text); g.drawEllipse (b, 2.0f); }
    }
    const auto rb = resetArea();
    g.setColour (ui::button (over && rb.contains (mouse))); g.fillRoundedRectangle (rb, 6);
    g.setColour (T.text); g.setFont (ui::font (13, true)); g.drawText ("Reset this skin", rb, Justification::centred);
    g.setColour (T.label); g.setFont (ui::font (12));
    g.drawText ("Shared with your other plugins", Rectangle<int> (136, panelH - 42, panelW - 152, 26), Justification::centredRight);
}

void ThemePanel::changed (bool store)
{
    ith::rebuild();
    if (store) ith::save();
    if (onChange) onChange();
    repaint();
}

void ThemePanel::setSlider (int which, float x)
{
    const auto s = sliderArea (which);
    const float v = jlimit (0.0f, 1.0f, (x - s.getX() - 8) / (s.getWidth() - 16));
    auto& a = ith::state().cur();
    if (which == 0) a.bright = 1.0f - v; else a.tintStrength = v;
    changed (false);
}

void ThemePanel::mouseDown (const MouseEvent& e)
{
    const auto p = e.position;
    auto& st = ith::state();
    auto& a = st.cur();
    dragSlider = -1;
    if (closeArea().contains (p)) { setVisible (false); return; }
    if (resetArea().contains (p)) { a = ith::State::defaults (st.skin); changed (true); return; }
    for (int i = 0; i < ith::numSkins; ++i) if (skinArea (i).contains (p)) { st.skin = i; changed (true); return; }
    for (int i = 0; i < ith::numAccents; ++i) if (accentArea (i).contains (p)) { a.accent = Colour (ith::accents[i]); changed (true); return; }
    if (accentArea (ith::numAccents).contains (p))
    {
        auto pick = std::make_unique<ColourSelector> (ColourSelector::showColourAtTop | ColourSelector::showSliders | ColourSelector::showColourspace);
        pick->setCurrentColour (st.accentNow(), dontSendNotification);
        pick->setSize (260, 290);
        pick->addChangeListener (this);
        CallOutBox::launchAsynchronously (std::move (pick), localAreaToGlobal (accentArea (ith::numAccents).getSmallestIntegerContainer()), nullptr);
        return;
    }
    for (int i = 0; i < ith::numTints; ++i) if (tintArea (i).contains (p)) { a.tint = i; changed (true); return; }
    for (int k = 0; k < 2; ++k) if (sliderArea (k).contains (p)) { dragSlider = k; setSlider (k, p.x); return; }
}

void ThemePanel::mouseDoubleClick (const MouseEvent& e)
{
    const auto d = ith::State::defaults (ith::state().skin);
    if (sliderArea (0).contains (e.position)) { ith::state().cur().bright = d.bright; changed (true); }
    if (sliderArea (1).contains (e.position)) { ith::state().cur().tintStrength = d.tintStrength; changed (true); }
}

void ThemePanel::changeListenerCallback (ChangeBroadcaster* b)
{
    if (auto* c = dynamic_cast<ColourSelector*> (b)) { ith::state().cur().accent = c->getCurrentColour().withAlpha (1.0f); changed (true); }
}
