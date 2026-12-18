#include "PluginEditor.h"
using namespace juce;

namespace
{
    const ith::Palette& T = ith::palette();
    constexpr uint32 trailMs = 900;
}

XYPadEditor::XYPadEditor (XYPadProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    ith::ownAccent() = Colour (0xffc4a2ff);
    ith::ensureLoaded(); ith::poll();
    addChildComponent (theme);
    theme.onChange = [this] { repaint(); };
    setResizable (true, true);
    applySize (proc.uiScale.load());
    sizeReady = true;
    resized();
    proc.refreshLinks (true);
    startTimerHz (60);
}

XYPadEditor::~XYPadEditor()
{
    if (active.kind == Pad) for (int a = 0; a < 2; ++a) proc.axis (a)->endChangeGesture();
}

void XYPadEditor::applySize (float s)
{
    s = jlimit (0.75f, 2.5f, s);
    const bool ready = std::exchange (sizeReady, false);
    if (auto* c = getConstrainer()) c->setFixedAspectRatio (0.0);
    setResizeLimits (roundToInt (W() * 0.75f), roundToInt (H() * 0.75f), roundToInt (W() * 2.5f), roundToInt (H() * 2.5f));
    setSize (roundToInt (W() * s), roundToInt (H() * s));
    if (auto* c = getConstrainer()) c->setFixedAspectRatio ((double) (W() / H()));
    sizeReady = ready;
    resized();
}

void XYPadEditor::setPadSize (int i)
{
    if (i == proc.padSize) return;
    const float s = uiScale();
    proc.padSize = i;
    trail.clear();
    applySize (s);                       // the window follows, the buttons keep their size
    repaint();
}

void XYPadEditor::resized()
{
    const float s = uiScale();
    if (sizeReady) proc.uiScale = s;
    theme.setTransform (AffineTransform::scale (s));
    theme.setTopLeftPosition (roundToInt (W()) - ThemePanel::panelW - 10, 50);
}

void XYPadEditor::setParam (const char* id, float v)
{
    auto* p = proc.apvts.getParameter (id);
    p->beginChangeGesture(); p->setValueNotifyingHost (jlimit (0.0f, 1.0f, v)); p->endChangeGesture();
    repaint();
}

int XYPadEditor::shownLink (int a) const
{
    const int s = a * xy::perAxis + selected[a];
    if (proc.links[(size_t) s].valid) return s;
    for (int i = 0; i < xy::perAxis; ++i) if (proc.links[(size_t) (a * xy::perAxis + i)].valid) return a * xy::perAxis + i;
    return -1;
}

XYPadEditor::P XYPadEditor::handle (int link, double v, bool edge) const
{
    const int a = xy::axisOf (link);
    const auto b = edge ? edgeBar (a) : rowBar (link);
    if (edge && a == 1) return { b.getCentreX(), b.getBottom() - (float) v * b.getHeight() };
    return { b.getX() + (float) v * b.getWidth(), b.getCentreY() };
}

//==============================================================================
void XYPadEditor::timerCallback()
{
    ++ticks;
    if (ticks % 60 == 0 && ! theme.isVisible() && ith::poll()) repaint();
    if (messageTicks > 0 && --messageTicks == 0) { message.clear(); repaint(); }

    const bool draggingRange = active.kind == RangeStart || active.kind == RangeEnd || active.kind == RangeBody;
    if (ticks % 20 == 0 && ! draggingRange)
    {
        const int n = proc.reaper.getFXCount (proc.reaper.getTrack());
        proc.refreshLinks (std::exchange (fxCount, n) != n);
        repaint();
    }
    checkLearn();

    const float now[4] { proc.axis (0)->getValue(), proc.axis (1)->getValue(), proc.live[0].load(), proc.live[1].load() };
    const auto t = Time::getMillisecondCounter();
    const bool moved = ! std::equal (now, now + 4, shown);
    if (moved)
    {
        std::copy (now, now + 4, shown);
        trail.push_back ({ now[2], now[3], t });
    }
    const bool had = ! trail.empty();
    while (! trail.empty() && t - trail.front().time > trailMs) trail.pop_front();
    if (moved || had || learning >= 0) repaint();
}

void XYPadEditor::learn (int a)
{
    learning = learning == a ? -1 : a;
    if (learning < 0) { say ("Assign cancelled"); return; }
    if (proc.status != XYPadProcessor::Status::ok)
    {
        learning = -1;
        say (proc.status == XYPadProcessor::Status::notReaper ? "Assigning works in REAPER only" : "Can't find XY Pad in this track's FX chain. It can't be inside an FX container or the input FX");
        return;
    }
    baseValid = proc.reaper.getLastTouched (base);
    baseValue = baseValid ? proc.reaper.getParamNormalized (base.track, base.fx, base.param) : 0.0;
    message.clear(); messageTicks = 0;
    repaint();
}

void XYPadEditor::checkLearn()
{
    ReaperBridge::Touched t;
    if (learning < 0 || ! proc.reaper.getLastTouched (t) || (t.track == proc.reaper.getTrack() && t.fx == proc.ourFx)) return;
    bool go = ! baseValid || t.track != base.track || t.fx != base.fx || t.param != base.param;
    // the knob that was touched last, touched again: only its value changes (an envelope could do that too, so not during playback)
    if (! go && ! proc.playing && proc.linkFor (t.fx, t.param) < 0)
        go = std::abs (proc.reaper.getParamNormalized (t.track, t.fx, t.param) - baseValue) > 0.002;
    if (! go) return;
    base = t; baseValid = true; baseValue = proc.reaper.getParamNormalized (t.track, t.fx, t.param);
    if (t.track != proc.reaper.getTrack()) { say ("That knob is on another track. Pick one on this track"); return; }
    String msg;
    if (proc.assign (learning, t, msg))
    {
        const int s = proc.linkFor (t.fx, t.param);
        if (s >= 0) selected[xy::axisOf (s)] = s % xy::perAxis;
        learning = -1;
        say (msg);
    }
}

//==============================================================================
//  Mouse
//==============================================================================
XYPadEditor::Hit XYPadEditor::hitAt (P p) const
{
    if (pad().contains (p)) return { Pad };
    if (powerArea().expanded (3).contains (p)) return { Power };
    if (scaleArea().contains (p)) return { ScaleBtn };
    if (themeArea().contains (p)) return { ThemeBtn };
    if (glideArea().contains (p)) return { Glide };
    if (springArea().contains (p)) return { Spring };
    if (centreArea().contains (p)) return { Centre };
    if (sizeArea().contains (p)) return { Size, jlimit (0, 2, (int) ((p.x - sizeArea().getX()) * 3 / sizeArea().getWidth())) };
    for (int a = 0; a < 2; ++a) if (assignArea (a).contains (p)) return { Assign, a };

    auto range = [&] (int s, bool edge) -> Hit
    {
        const auto& li = proc.links[(size_t) s];
        const float d0 = p.getDistanceFrom (handle (s, li.start, edge)), d1 = p.getDistanceFrom (handle (s, li.end, edge));
        if (jmin (d0, d1) < 10.0f) return { d0 < d1 ? RangeStart : RangeEnd, s, edge };
        return { RangeBody, s, edge };
    };
    for (int a = 0; a < 2; ++a) if (const int s = shownLink (a); s >= 0 && edgeBar (a).expanded (a == 0 ? 8.0f : 5.0f, a == 0 ? 5.0f : 8.0f).contains (p)) return range (s, true);
    for (int s = 0; s < xy::numLinks; ++s)
        if (proc.links[(size_t) s].valid && row (s).contains (p))
        {
            if (flipArea (s).contains (p)) return { Flip, s };
            if (removeArea (s).contains (p)) return { Remove, s };
            if (rowBar (s).expanded (8, 5).contains (p)) return range (s, false);
            return { Row, s };
        }
    return {};
}

void XYPadEditor::mouseEnter (const MouseEvent&)
{
    const auto t = Time::getMillisecondCounter();        // links can change behind our back (undo, REAPER's own window)
    if (t - lastFull > 3000) { lastFull = t; proc.refreshLinks (true); repaint(); }
}

void XYPadEditor::mouseMove (const MouseEvent& e)
{
    const auto h = hitAt (pos (e));
    setMouseCursor (h.kind == Pad ? MouseCursor::CrosshairCursor : h.kind == None ? MouseCursor::NormalCursor : MouseCursor::PointingHandCursor);
    if (! (h == hover)) { hover = h; repaint(); }
}
void XYPadEditor::mouseExit (const MouseEvent&) { hover = {}; repaint(); }

void XYPadEditor::sendPad()
{
    proc.axis (0)->setValueNotifyingHost (jlimit (0.0f, 1.0f, virt.x));
    proc.axis (1)->setValueNotifyingHost (jlimit (0.0f, 1.0f, virt.y));
    repaint();
}

void XYPadEditor::movePad (P d, bool fine, bool lock)
{
    if (! lock) { lockAxis = -1; lockSum = {}; }
    else if (lockAxis < 0)
    {
        lockSum += d;                                     // the first few pixels decide the direction
        if (jmax (std::abs (lockSum.x), std::abs (lockSum.y)) < 4.0f) return;
        lockAxis = std::abs (lockSum.x) >= std::abs (lockSum.y) ? 0 : 1;
        d = lockSum;
    }
    if (lockAxis == 0) d.y = 0;
    if (lockAxis == 1) d.x = 0;
    const auto r = pad().reduced (9);
    const float k = fine ? 0.2f : 1.0f;
    virt += P (d.x / r.getWidth(), -d.y / r.getHeight()) * k;
    if (fine) virt = { jlimit (0.0f, 1.0f, virt.x), jlimit (0.0f, 1.0f, virt.y) };
    sendPad();
}

void XYPadEditor::mouseDown (const MouseEvent& e)
{
    const auto p = pos (e);
    if (theme.isVisible()) theme.setVisible (false);
    active = hover = hitAt (p);
    last = dragFrom = p;
    const int i = active.index;

    switch (active.kind)
    {
        case Pad:
        {
            if (e.mods.isPopupMenu()) { active = {}; return; }
            for (int a = 0; a < 2; ++a) proc.axis (a)->beginChangeGesture();
            lockAxis = -1; lockSum = {};
            virt = { proc.axis (0)->getValue(), proc.axis (1)->getValue() };
            if (! e.mods.isShiftDown() && ! e.mods.isCtrlDown())       // Shift and Ctrl carry on from where the dot is
            {
                const auto r = pad().reduced (9);
                virt = { jlimit (0.0f, 1.0f, (p.x - r.getX()) / r.getWidth()), jlimit (0.0f, 1.0f, (r.getBottom() - p.y) / r.getHeight()) };
                sendPad();
            }
            break;
        }
        case Power:    setParam ("on", proc.isOn() ? 0.0f : 1.0f); break;
        case ThemeBtn: theme.setVisible (true); theme.toFront (false); break;
        case ScaleBtn:
        {
            look.setColour (PopupMenu::backgroundColourId, T.panel); look.setColour (PopupMenu::textColourId, T.text);
            look.setColour (PopupMenu::highlightedBackgroundColourId, T.accent); look.setColour (PopupMenu::highlightedTextColourId, ith::onColour (T.accent));
            PopupMenu m; m.setLookAndFeel (&look);
            for (int z : { 75, 100, 125, 150, 175, 200 })
                m.addItem (String (z) + " %", true, std::abs ((float) z - uiScale() * 100) < 1, [safe = SafePointer<XYPadEditor> (this), z] { if (safe) safe->applySize ((float) z / 100.0f); });
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal ((scaleArea() * uiScale()).toNearestInt())));
            active = {};
            break;
        }
        case Size:     setPadSize (i); active = {}; break;
        case Spring:   setParam ("spring", proc.apvts.getParameter ("spring")->getValue() > 0.5f ? 0.0f : 1.0f); break;
        case Centre:   setParam ("x", 0.5f); setParam ("y", 0.5f); break;
        case Glide:    glideDrag = proc.apvts.getParameter ("glide")->getValue(); proc.apvts.getParameter ("glide")->beginChangeGesture(); break;
        case Assign:   learn (i); break;
        case Row:      selected[xy::axisOf (i)] = i % xy::perAxis; break;
        case Flip:
        {
            selected[xy::axisOf (i)] = i % xy::perAxis;
            const auto li = proc.links[(size_t) i];
            proc.setRange (i, li.end, li.start);
            proc.reaper.undoPoint ("XY Pad: flip " + li.name);
            break;
        }
        case Remove:   say (proc.links[(size_t) i].name + " removed"); proc.removeLink (i); active = {}; break;
        case RangeStart: case RangeEnd: case RangeBody:
            selected[xy::axisOf (i)] = i % xy::perAxis;
            dragStart = proc.links[(size_t) i].start; dragEnd = proc.links[(size_t) i].end;
            break;
        case None: break;
    }
    repaint();
}

void XYPadEditor::mouseDrag (const MouseEvent& e)
{
    const auto p = pos (e), d = p - last;
    last = p;
    if (active.kind == Pad) { movePad (d, e.mods.isShiftDown(), e.mods.isCtrlDown()); return; }
    if (active.kind == Glide)
    {
        glideDrag = jlimit (0.0f, 1.0f, glideDrag + (d.x - d.y) * (e.mods.isShiftDown() ? 0.0012f : 0.006f));
        proc.apvts.getParameter ("glide")->setValueNotifyingHost (glideDrag);
        repaint(); return;
    }
    if (active.kind != RangeStart && active.kind != RangeEnd && active.kind != RangeBody) return;

    const int s = active.index, a = xy::axisOf (s);
    const auto b = active.edge ? edgeBar (a) : rowBar (s);
    double v = active.edge && a == 1 ? -d.y / b.getHeight() : d.x / b.getWidth();
    if (e.mods.isShiftDown()) v *= 0.2;
    const double before0 = dragStart, before1 = dragEnd;
    if (active.kind != RangeEnd) dragStart += v;
    if (active.kind != RangeStart) dragEnd += v;
    if (active.kind == RangeBody && (jmin (dragStart, dragEnd) < 0.0 || jmax (dragStart, dragEnd) > 1.0)) { dragStart = before0; dragEnd = before1; }
    proc.setRange (s, dragStart, dragEnd);
    repaint();
}

void XYPadEditor::mouseUp (const MouseEvent& e)
{
    if (active.kind == Pad)
    {
        if (proc.apvts.getParameter ("spring")->getValue() > 0.5f) { virt = { 0.5f, 0.5f }; sendPad(); }     // recorded too, as one move
        for (int a = 0; a < 2; ++a) proc.axis (a)->endChangeGesture();
    }
    if (active.kind == Glide) proc.apvts.getParameter ("glide")->endChangeGesture();
    if ((active.kind == RangeStart || active.kind == RangeEnd || active.kind == RangeBody) && pos (e).getDistanceFrom (dragFrom) > 0.5f)
        proc.reaper.undoPoint ("XY Pad: range of " + proc.links[(size_t) active.index].name);
    active = {};
    hover = hitAt (pos (e));
    repaint();
}

void XYPadEditor::mouseDoubleClick (const MouseEvent& e)
{
    const auto h = hitAt (pos (e));
    if (h.kind == Pad) { virt = { 0.5f, 0.5f }; sendPad(); }
    if (h.kind == Glide) { glideDrag = proc.apvts.getParameter ("glide")->getDefaultValue(); proc.apvts.getParameter ("glide")->setValueNotifyingHost (glideDrag); }
    if (h.kind == RangeStart || h.kind == RangeEnd || h.kind == RangeBody)
    {
        const auto li = proc.links[(size_t) h.index];
        const bool flipped = li.start > li.end;
        proc.setRange (h.index, flipped ? 1.0 : 0.0, flipped ? 0.0 : 1.0);
        proc.reaper.undoPoint ("XY Pad: full range of " + li.name);
        active = {};
    }
    repaint();
}

//==============================================================================
//  Drawing
//==============================================================================
void XYPadEditor::button (Graphics& g, R a, const String& t, bool on, bool over, float al) const
{
    const auto fill = ui::fill();
    g.setColour ((on ? (over ? fill.brighter (0.1f) : fill) : ui::button (over)).withMultipliedAlpha (al));
    g.fillRoundedRectangle (a, jmin (ui::round(), a.getHeight() * 0.5f));
    g.setColour ((on ? ith::onColour (fill) : T.text).withMultipliedAlpha (al));
    g.setFont (ui::font (13.0f, on));
    g.drawText (t, a, Justification::centred, false);
}

void XYPadEditor::drawPad (Graphics& g) const
{
    const auto p = pad(), in = p.reduced (9);
    const float al = proc.isOn() ? 1.0f : 0.4f;
    g.setColour (T.inset); g.fillRoundedRectangle (p, 7.0f);
    g.setColour (T.line.withAlpha (0.55f));
    for (int i = 1; i < 4; ++i)
    {
        const float f = (float) i / 4.0f, w = i == 2 ? 1.6f : 0.8f;
        g.fillRect (in.getX() + f * in.getWidth() - w / 2, p.getY() + 4, w, p.getHeight() - 8);
        g.fillRect (p.getX() + 4, in.getY() + f * in.getHeight() - w / 2, p.getWidth() - 8, w);
    }
    const auto now = Time::getMillisecondCounter();
    for (size_t i = 1; i < trail.size(); ++i)
    {
        const float age = jlimit (0.0f, 1.0f, 1.0f - (float) (now - trail[i].time) / (float) trailMs);
        g.setColour (T.accent.withAlpha (0.6f * age * al));
        g.drawLine ({ dotAt (trail[i - 1].x, trail[i - 1].y), dotAt (trail[i].x, trail[i].y) }, 1.0f + 3.5f * age);
    }
    const auto dot = dotAt (proc.axis (0)->getValue(), proc.axis (1)->getValue()), ghost = dotAt (proc.live[0], proc.live[1]);
    g.setColour (T.accent.withAlpha (0.35f * al));
    g.fillRect (dot.x - 0.6f, p.getY() + 4, 1.2f, p.getHeight() - 8);
    g.fillRect (p.getX() + 4, dot.y - 0.6f, p.getWidth() - 8, 1.2f);
    if (ghost.getDistanceFrom (dot) > 2) { g.setColour (T.accent.withAlpha (0.6f * al)); g.fillEllipse (R (9, 9).withCentre (ghost)); }
    const bool grab = active.kind == Pad;
    if (grab) { g.setColour (T.accent.withAlpha (0.22f)); g.fillEllipse (R (40, 40).withCentre (dot)); }
    g.setColour (T.inset); g.fillEllipse (R (24, 24).withCentre (dot));
    g.setColour (T.accent.interpolatedWith (T.inset, 1.0f - al)); g.fillEllipse (R (19, 19).withCentre (dot));

    // what the dot means right now
    g.setFont (ui::font (12.0f, true));
    for (int a = 0; a < 2; ++a)
    {
        const int s = shownLink (a);
        g.setColour (s >= 0 ? T.text : T.label);
        String t = a == 0 ? "X" : "Y";
        if (s >= 0)
        {
            const auto& li = proc.links[(size_t) s];
            t << "  " << li.name << "  " << proc.format (s, li.start + (li.end - li.start) * proc.axis (a)->getValue());
        }
        else t << "  " << roundToInt (proc.axis (a)->getValue() * 100) << " %";
        if (a == 0) g.drawText (t, R (p.getX() + 10, p.getBottom() - 24, p.getWidth() - 20, 18), Justification::centredRight, true);
        else        g.drawText (t, R (p.getX() + 10, p.getY() + 6, p.getWidth() - 20, 18), Justification::centredLeft, true);
    }
}

void XYPadEditor::drawRange (Graphics& g, int s, bool edge) const
{
    const auto& li = proc.links[(size_t) s];
    const int a = xy::axisOf (s);
    const P h0 = handle (s, li.start, edge), h1 = handle (s, li.end, edge);
    const bool over = (hover.index == s && hover.edge == edge) || (active.index == s && active.edge == edge);
    g.setColour (T.track.withAlpha (0.6f)); g.drawLine ({ handle (s, 0, edge), handle (s, 1, edge) }, 4.0f);
    g.setColour (T.accent.withAlpha (0.75f)); g.drawLine ({ h0, h1 }, 4.0f);
    // live value
    const P v = handle (s, li.start + (li.end - li.start) * proc.live[a].load(), edge);
    g.setColour (T.text); g.fillEllipse (R (6, 6).withCentre (v));
    // start handle is hollow, end handle is solid: you can see which way it goes
    for (int i = 0; i < 2; ++i)
    {
        const P h = i == 0 ? h0 : h1;
        const Kind k = i == 0 ? RangeStart : RangeEnd;
        const float r = over && (hover.kind == k || active.kind == k) ? 7.0f : 6.0f;
        g.setColour (T.panel); g.fillEllipse (R (r * 2 + 3, r * 2 + 3).withCentre (h));
        g.setColour (T.accent); g.fillEllipse (R (r * 2, r * 2).withCentre (h));
        if (i == 0) { g.setColour (T.panel); g.fillEllipse (R (r * 2 - 5, r * 2 - 5).withCentre (h)); }
    }
}

void XYPadEditor::drawGroup (Graphics& g, int a) const
{
    const auto b = group (a);
    g.setColour (T.panel); g.fillRoundedRectangle (b, 7.0f);
    g.setColour (T.accent); g.setFont (ui::font (15.0f, true));
    g.drawText (a == 0 ? "X" : "Y", b.withHeight (34).withTrimmedLeft (14), Justification::centredLeft, false);
    g.setColour (T.label); g.setFont (ui::font (12.5f));
    g.drawText (a == 0 ? "left to right" : "bottom to top", b.withHeight (34).withTrimmedLeft (32), Justification::centredLeft, false);
    const bool on = learning == a, pulse = on && (Time::getMillisecondCounter() / 350) % 2 == 0;
    button (g, assignArea (a), on ? "Turn a knob" : (a == 0 ? "Assign X" : "Assign Y"), on, pulse || (hover.kind == Assign && hover.index == a));

    const int shown1 = shownLink (a);
    for (int i = 0; i < xy::perAxis; ++i)
    {
        const int s = a * xy::perAxis + i;
        const auto& li = proc.links[(size_t) s];
        const auto r = row (s);
        if (! li.valid)
        {
            if (i == 0 && proc.countLinks (a) == 0)
            {
                g.setColour (T.label); g.setFont (ui::font (12.5f));
                g.drawFittedText (String ("Click Assign ") + (a == 0 ? "X" : "Y") + ", then turn a knob\non any plugin of this track.", b.withTrimmedTop (34).withTrimmedBottom (10).toNearestInt(), Justification::centred, 3);
            }
            continue;
        }
        const bool over = hover.index == s && hover.kind >= Row && ! hover.edge;
        if (s == shown1 || over) { g.setColour (s == shown1 ? T.inset : T.hover.withAlpha (0.5f)); g.fillRoundedRectangle (r, 5.0f); }
        const auto top = r.withHeight (r.getHeight() - 17).withTrimmedLeft (8).withTrimmedRight (50);
        g.setColour (T.text); g.setFont (ui::font (12.5f, s == shown1));
        g.drawText (li.name, top.withWidth (top.getWidth() * 0.52f), Justification::centredLeft, true);
        g.setColour (T.label); g.setFont (ui::font (11.0f));
        const bool rangeText = over && (hover.kind == RangeStart || hover.kind == RangeEnd || hover.kind == RangeBody);
        g.drawText (rangeText ? proc.format (s, li.start) + " > " + proc.format (s, li.end) : li.fxName, top.withTrimmedLeft (top.getWidth() * 0.54f), Justification::centredRight, true);

        const auto f = flipArea (s), x = removeArea (s);
        g.setColour (hover.kind == Flip && over ? T.accent : T.label);
        g.drawArrow ({ f.getX() + 3, f.getCentreY() - 3, f.getRight() - 3, f.getCentreY() - 3 }, 1.3f, 5, 4);
        g.drawArrow ({ f.getRight() - 3, f.getCentreY() + 3, f.getX() + 3, f.getCentreY() + 3 }, 1.3f, 5, 4);
        g.setColour (hover.kind == Remove && over ? T.red : T.label);
        const auto c = x.getCentre();
        g.drawLine (c.x - 4, c.y - 4, c.x + 4, c.y + 4, 1.5f); g.drawLine (c.x + 4, c.y - 4, c.x - 4, c.y + 4, 1.5f);
        drawRange (g, s, false);
    }
}

void XYPadEditor::drawGlide (Graphics& g) const
{
    const auto a = glideArea();
    auto* p = proc.apvts.getParameter ("glide");
    const bool over = hover.kind == Glide || active.kind == Glide;
    const P m (a.getCentreX(), a.getY() + 38);
    const float r = 18, a0 = -2.36f, a1 = 2.36f, an = a0 + p->getValue() * (a1 - a0);
    g.setColour (T.label); g.setFont (ui::font (12.5f)); g.drawText ("Glide", a.withHeight (16), Justification::centred, false);
    g.setColour (T.text); g.setFont (ui::font (12.5f, over)); g.drawText (p->getCurrentValueAsText(), a.withTop (a.getBottom() - 18), Justification::centred, false);
    const PathStrokeType st (T.knobStyle == 4 ? 4.0f : 3.0f, PathStrokeType::curved, PathStrokeType::rounded);
    Path back, on;
    back.addCentredArc (m.x, m.y, r, r, 0, a0, a1, true); on.addCentredArc (m.x, m.y, r, r, 0, a0, an, true);
    g.setColour (T.track.withAlpha (0.6f)); g.strokePath (back, st);
    g.setColour (T.accent); g.strokePath (on, st);
    if (T.knobStyle == 4)
    {
        const auto h = m.getPointOnCircumference (r, an);
        const float hr = over ? 6.5f : 5.5f;
        g.setColour (T.panel); g.fillEllipse (R (hr * 2 + 4, hr * 2 + 4).withCentre (h));
        g.setColour (T.accent); g.fillEllipse (R (hr * 2, hr * 2).withCentre (h));
        return;
    }
    const float ri = r - 5;
    g.setGradientFill ({ T.knobTop, m.x, m.y - ri, T.knobBottom, m.x, m.y + ri, false }); g.fillEllipse (R (ri * 2, ri * 2).withCentre (m));
    g.setColour (T.knobFace); g.fillEllipse (R (ri * 1.56f, ri * 1.56f).withCentre (m));
    g.setColour (T.knobPointer); g.drawLine ({ m.getPointOnCircumference (ri * 0.3f, an), m.getPointOnCircumference (ri * 0.92f, an) }, 2.4f);
}

String XYPadEditor::tip() const
{
    switch (hover.kind)
    {
        case Pad:      return "Shift: fine moves. Ctrl: straight lines. Double-click: centre.";
        case Power:    return "Off freezes everything where it is.";
        case ScaleBtn: return "Size of the whole window. You can also drag the corner.";
        case ThemeBtn: return "Skins and colours, shared with your other plugins.";
        case Size:     return hover.index == 0 ? "Small pad: tiny hand moves cover the full range." : hover.index == 1 ? "Medium pad." : "Large pad: more hand movement, so finer control.";
        case Glide:    return "How long the sound takes to follow the dot.";
        case Spring:   return "On: the dot jumps back to the centre when you let go.";
        case Centre:   return "Puts the dot in the middle.";
        case Assign:   return "Click, then turn the knob you want. Up to four per direction.";
        case Row:      return "Click to show this one on the edge of the pad.";
        case RangeStart: case RangeEnd: case RangeBody: return "Drag the circles to limit the range, or the line to move it. Double-click: full range.";
        case Flip:     return "Turns the direction around.";
        case Remove:   return "Removes it from the pad. The knob stays where it is.";
        case None:     break;
    }
    return {};
}

void XYPadEditor::paint (Graphics& g)
{
    g.addTransform (AffineTransform::scale (uiScale()));
    if (T.knobStyle == 4) g.fillAll (T.bg);
    else { g.setGradientFill ({ T.bgTop, 0, 0, T.bg, 0, H(), false }); g.fillRect (R (0, 0, W(), H())); }

    g.setColour (T.knobStyle == 4 ? T.inset2 : T.panel); g.fillRoundedRectangle (10, 5, W() - 20, 42, 7.0f);
    const auto pw = powerArea().getCentre();
    g.setColour (proc.isOn() ? T.accent : T.label.withAlpha (0.6f));
    Path arc; arc.addCentredArc (pw.x, pw.y + 1, 7.5f, 7.5f, 0, 0.65f, MathConstants<float>::twoPi - 0.65f, true);
    g.strokePath (arc, PathStrokeType (hover.kind == Power ? 2.6f : 2.1f, PathStrokeType::curved, PathStrokeType::rounded));
    g.drawLine (pw.x, pw.y - 9, pw.x, pw.y - 1, 2.1f);
    g.setFont (ui::font (18.0f, true)); g.drawText ("XY Pad", R (50, 7, 120, 24), Justification::centredLeft, false);
    g.setColour (T.label); g.setFont (ui::font (10.5f)); g.drawText ("v" JucePlugin_VersionString, R (50, 29, 120, 14), Justification::centredLeft, false);
    button (g, scaleArea(), String (roundToInt (uiScale() * 100)) + " %", false, hover.kind == ScaleBtn);
    button (g, themeArea(), "Theme", theme.isVisible(), hover.kind == ThemeBtn);

    drawPad (g);
    for (int a = 0; a < 2; ++a)
    {
        if (const int s = shownLink (a); s >= 0) drawRange (g, s, true);
        else
        {
            const auto b = edgeBar (a);
            g.setColour (T.track.withAlpha (0.35f));
            g.fillRoundedRectangle (a == 0 ? b.withSizeKeepingCentre (b.getWidth(), 4) : b.withSizeKeepingCentre (4, b.getHeight()), 2.0f);
        }
        drawGroup (g, a);
    }
    drawGlide (g);

    // pad size: joined buttons
    g.setColour (T.label); g.setFont (ui::font (12.5f)); g.drawText ("Pad size", sizeArea().translated (0, -19).withHeight (17), Justification::centredLeft, false);
    const auto sz = sizeArea();
    g.saveState();
    Path clip; clip.addRoundedRectangle (sz, jmin (ui::round(), 13.0f)); g.reduceClipRegion (clip);
    for (int i = 0; i < 3; ++i)
    {
        const R c (sz.getX() + sz.getWidth() * (float) i / 3, sz.getY(), sz.getWidth() / 3, sz.getHeight());
        const bool sel = i == proc.padSize;
        g.setColour (sel ? ui::fill() : ui::button (hover.kind == Size && hover.index == i)); g.fillRect (c);
        g.setColour (sel ? ith::onColour (ui::fill()) : T.text); g.setFont (ui::font (13.0f, sel));
        g.drawText (i == 0 ? "Small" : i == 1 ? "Medium" : "Large", c, Justification::centred, false);
    }
    g.restoreState();
    button (g, springArea(), "Spring back", proc.apvts.getParameter ("spring")->getValue() > 0.5f, hover.kind == Spring);
    button (g, centreArea(), "Centre", false, hover.kind == Centre);

    String line = message;
    if (line.isEmpty() && learning >= 0) line = String ("Turn the knob you want on ") + (learning == 0 ? "X" : "Y") + ". Click Assign again to cancel.";
    if (line.isEmpty()) line = tip();
    if (line.isEmpty())
        line = proc.status == XYPadProcessor::Status::notReaper ? "XY Pad links to other plugins in REAPER only."
             : proc.status == XYPadProcessor::Status::notFound ? "Put XY Pad straight in the track's FX chain, not in a container or the input FX."
             : "Automate X and Y to record your moves.";
    g.setColour (message.isNotEmpty() || learning >= 0 ? T.text : T.label); g.setFont (ui::font (12.5f));
    g.drawFittedText (line, R (14, H() - 33, W() - 28, 26).toNearestInt(), Justification::centredLeft, 2, 0.85f);
}
