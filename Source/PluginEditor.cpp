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
    if (padGesture) for (int a = 0; a < 2; ++a) proc.axis (a)->endChangeGesture();
    proc.held = false;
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
    const int a = edge ? link : xy::axisOf (link);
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
    if (motionPanel().contains (p))
    {
        const auto ctls = motionCtls();
        for (int i = 0; i < (int) ctls.size(); ++i) if (ctls[(size_t) i].area.contains (p)) return { MCtl, i };
        return {};
    }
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
        const auto r = rangeOf (s, edge);
        const float d0 = p.getDistanceFrom (handle (s, r.first, edge)), d1 = p.getDistanceFrom (handle (s, r.second, edge));
        if (jmin (d0, d1) < 10.0f) return { d0 < d1 ? RangeStart : RangeEnd, s, edge };
        return { RangeBody, s, edge };
    };
    for (int a = 0; a < 2; ++a) if (edgeBar (a).expanded (a == 0 ? 8.0f : 5.0f, a == 0 ? 5.0f : 8.0f).contains (p)) return range (a, true);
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
    if (drawingOn() && proc.drawStyle == 1) { lineHover = h.kind == Pad ? padPoint (pos (e)) : P (-1, -1); repaint(); }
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
        case MCtl:
        {
            const auto ctls = motionCtls();
            const auto& c = ctls[(size_t) i];
            if (c.knob) knobValue = c.get();
            else { if (c.click) c.click(); active = {}; }
            break;
        }
        case Pad:
        {
            if (e.mods.isPopupMenu()) { active = {}; return; }
            if (drawingOn())
            {
                const auto q = padPoint (p);
                if (proc.drawStyle == 0) stroke = { q };
                else if (stroke.size() >= 3 && q.getDistanceFrom (stroke.front()) < 0.03f) { stroke.push_back (stroke.front()); finishDrawing(); active = {}; }
                else stroke.push_back (q);
                break;
            }
            if (proc.mode() != motion::hand) proc.held = true;
            flick.clear();
            for (int a = 0; a < 2; ++a) proc.axis (a)->beginChangeGesture();
            padGesture = true;
            lockAxis = -1; lockSum = {};
            virt = { proc.axis (0)->getValue(), proc.axis (1)->getValue() };
            if (! e.mods.isShiftDown() && ! e.mods.isCtrlDown())       // Shift and Ctrl carry on from where the dot is
            {
                const auto r = pad().reduced (9);
                virt = { jlimit (0.0f, 1.0f, (p.x - r.getX()) / r.getWidth()), jlimit (0.0f, 1.0f, (r.getBottom() - p.y) / r.getHeight()) };
                sendPad();
            }
            flick.push_back ({ Time::getMillisecondCounterHiRes(), virt });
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
        {
            if (! active.edge) selected[xy::axisOf (i)] = i % xy::perAxis;
            const auto r = rangeOf (i, active.edge);
            dragStart = r.first; dragEnd = r.second;
            break;
        }
        case None: break;
    }
    repaint();
}

void XYPadEditor::mouseDrag (const MouseEvent& e)
{
    const auto p = pos (e), d = p - last;
    last = p;
    if (active.kind == Pad && drawingOn())
    {
        if (proc.drawStyle == 0) { const auto q = padPoint (p); if (stroke.empty() || q.getDistanceFrom (stroke.back()) > 0.004f) stroke.push_back (q); }
        repaint(); return;
    }
    if (active.kind == Pad)
    {
        movePad (d, e.mods.isShiftDown(), e.mods.isCtrlDown());
        const double t = Time::getMillisecondCounterHiRes();
        flick.push_back ({ t, P (jlimit (0.0f, 1.0f, virt.x), jlimit (0.0f, 1.0f, virt.y)) });
        while (flick.size() > 2 && t - flick.front().first > 80) flick.pop_front();
        return;
    }
    if (active.kind == MCtl)
    {
        const auto ctls = motionCtls();
        const auto& c = ctls[(size_t) active.index];
        if (c.knob) { knobValue = jlimit (0.0f, 1.0f, knobValue + (d.x - d.y) * (e.mods.isShiftDown() ? 0.0012f : 0.006f)); c.set (knobValue); repaint(); }
        return;
    }
    if (active.kind == Glide)
    {
        glideDrag = jlimit (0.0f, 1.0f, glideDrag + (d.x - d.y) * (e.mods.isShiftDown() ? 0.0012f : 0.006f));
        proc.apvts.getParameter ("glide")->setValueNotifyingHost (glideDrag);
        repaint(); return;
    }
    if (active.kind != RangeStart && active.kind != RangeEnd && active.kind != RangeBody) return;

    const int s = active.index, a = active.edge ? s : xy::axisOf (s);
    const auto b = active.edge ? edgeBar (a) : rowBar (s);
    double v = active.edge && a == 1 ? -d.y / b.getHeight() : d.x / b.getWidth();
    if (e.mods.isShiftDown()) v *= 0.2;
    const double before0 = dragStart, before1 = dragEnd;
    if (active.kind != RangeEnd) dragStart += v;
    if (active.kind != RangeStart) dragEnd += v;
    if (active.kind == RangeBody && (jmin (dragStart, dragEnd) < 0.0 || jmax (dragStart, dragEnd) > 1.0)) { dragStart = before0; dragEnd = before1; }
    setRangeOf (s, active.edge, dragStart, dragEnd);
    repaint();
}

void XYPadEditor::mouseUp (const MouseEvent& e)
{
    if (active.kind == Pad && drawingOn())
    {
        if (proc.drawStyle == 0) finishDrawing();
        active = {}; repaint(); return;
    }
    if (active.kind == Pad)
    {
        const int m = proc.mode();
        if (m == motion::hand && proc.apvts.getParameter ("spring")->getValue() > 0.5f) { virt = { 0.5f, 0.5f }; sendPad(); }     // recorded too, as one move
        if (m == motion::bounce && flick.size() >= 2)
        {
            // a flick throws the ball: its direction and speed become the throw
            const double now = Time::getMillisecondCounterHiRes(), dt = jmax (1.0, flick.back().first - flick.front().first) / 1000.0;
            const auto dv = flick.back().second - flick.front().second;
            const double speed = std::hypot (dv.x, dv.y) / dt;
            if (now - flick.back().first < 60 && speed > 0.6)
            {
                auto setP = [this] (const char* id, float v) { auto* q = proc.apvts.getParameter (id); q->beginChangeGesture(); q->setValueNotifyingHost (q->convertTo0to1 (v)); q->endChangeGesture(); };
                float ang = (float) radiansToDegrees (std::atan2 (dv.y, dv.x));
                if (ang < 0) ang += 360;
                setP ("bAngle", ang);
                if (proc.value ("bSync") > 0.5f) setP ("bDiv", (float) motion::nearestDivision (proc.bpmNow.load() / 60.0 / speed));
                else setP ("bRate", (float) jlimit (0.02, 20.0, speed));
                proc.rethrow = true;
            }
        }
        if (std::exchange (padGesture, false)) for (int a = 0; a < 2; ++a) proc.axis (a)->endChangeGesture();
        proc.held = false;
    }
    if (active.kind == Glide) proc.apvts.getParameter ("glide")->endChangeGesture();
    if ((active.kind == RangeStart || active.kind == RangeEnd || active.kind == RangeBody) && ! active.edge && pos (e).getDistanceFrom (dragFrom) > 0.5f)
        proc.reaper.undoPoint ("XY Pad: range of " + proc.links[(size_t) active.index].name);
    active = {};
    hover = hitAt (pos (e));
    repaint();
}

void XYPadEditor::mouseDoubleClick (const MouseEvent& e)
{
    const auto h = hitAt (pos (e));
    if (h.kind == Pad && drawingOn()) { if (proc.drawStyle == 1) finishDrawing(); repaint(); return; }
    if (h.kind == MCtl) { const auto ctls = motionCtls(); if (ctls[(size_t) h.index].knob) ctls[(size_t) h.index].reset(); repaint(); return; }
    if (h.kind == Pad) { virt = { 0.5f, 0.5f }; sendPad(); }
    if (h.kind == Glide) { glideDrag = proc.apvts.getParameter ("glide")->getDefaultValue(); proc.apvts.getParameter ("glide")->setValueNotifyingHost (glideDrag); }
    if ((h.kind == RangeStart || h.kind == RangeEnd || h.kind == RangeBody) && h.edge)
    {
        const auto r = rangeOf (h.index, true);
        setRangeOf (h.index, true, r.first > r.second ? 1.0 : 0.0, r.first > r.second ? 0.0 : 1.0);
        active = {};
    }
    else if (h.kind == RangeStart || h.kind == RangeEnd || h.kind == RangeBody)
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
    // where the dot is going
    const auto future = preview();
    g.saveState();
    { Path clip; clip.addRoundedRectangle (p, 7.0f); g.reduceClipRegion (clip); }
    if (future.size() > 1)
    {
        Path f;
        for (size_t i = 0; i < future.size(); ++i) { const auto q = dotAt (future[i].x, future[i].y); if (i == 0) f.startNewSubPath (q); else f.lineTo (q); }
        if (proc.mode() == motion::bounce)
        {
            Path dashed; const float dash[] = { 4.0f, 5.0f };
            PathStrokeType (1.4f).createDashedStroke (dashed, f, dash, 2);
            g.setColour (T.accent.withAlpha (0.35f * al)); g.fillPath (dashed);
        }
        else { g.setColour (T.accent.withAlpha (0.22f * al)); g.strokePath (f, PathStrokeType (2.0f, PathStrokeType::curved, PathStrokeType::rounded)); }
    }
    g.restoreState();
    if (drawingOn())
    {
        Path f;
        for (size_t i = 0; i < stroke.size(); ++i) { const auto q = dotAt (stroke[i].x, stroke[i].y); if (i == 0) f.startNewSubPath (q); else f.lineTo (q); }
        if (proc.drawStyle == 1 && ! stroke.empty() && lineHover.x >= 0) f.lineTo (dotAt (lineHover.x, lineHover.y));
        g.setColour (T.accent); g.strokePath (f, PathStrokeType (2.5f, PathStrokeType::curved, PathStrokeType::rounded));
        if (proc.drawStyle == 1) for (auto& q : stroke) g.fillEllipse (R (7, 7).withCentre (dotAt (q.x, q.y)));
        if (stroke.empty())
        {
            g.setColour (T.label); g.setFont (ui::font (14.0f));
            g.drawText (proc.drawStyle == 0 ? "Draw a path with the mouse" : "Click point after point", p, Justification::centred, false);
        }
        return;
    }
    const auto now = Time::getMillisecondCounter();
    for (size_t i = 1; i < trail.size(); ++i)
    {
        const float age = jlimit (0.0f, 1.0f, 1.0f - (float) (now - trail[i].time) / (float) trailMs);
        g.setColour (T.accent.withAlpha (0.6f * age * al));
        g.drawLine ({ dotAt (trail[i - 1].x, trail[i - 1].y), dotAt (trail[i].x, trail[i].y) }, 1.0f + 3.5f * age);
    }
    const bool moving = proc.mode() != motion::hand;
    auto centre = dotAt (proc.axis (0)->getValue(), proc.axis (1)->getValue());
    const auto ghost = dotAt (proc.live[0], proc.live[1]);
    const auto dot = moving ? ghost : centre;
    if (proc.mode() == motion::shape)
    {
        const auto sc = motion::shapeCentre ({ proc.axis (0)->getValue(), proc.axis (1)->getValue() }, proc.value ("sSize"), proc.value ("sSizeY"));
        centre = dotAt ((float) sc.x, (float) sc.y);
    }
    if (moving && active.kind != Pad && proc.mode() != motion::lfo)
    {   // the centre (or the ball's start point): a small ring you can drag
        g.setColour (T.text.withAlpha (0.7f * al)); g.drawEllipse (R (12, 12).withCentre (centre), 1.5f);
        g.drawLine (centre.x - 9, centre.y, centre.x - 6, centre.y, 1.5f); g.drawLine (centre.x + 6, centre.y, centre.x + 9, centre.y, 1.5f);
        g.drawLine (centre.x, centre.y - 9, centre.x, centre.y - 6, 1.5f); g.drawLine (centre.x, centre.y + 6, centre.x, centre.y + 9, 1.5f);
    }
    g.setColour (T.accent.withAlpha (0.35f * al));
    g.fillRect (dot.x - 0.6f, p.getY() + 4, 1.2f, p.getHeight() - 8);
    g.fillRect (p.getX() + 4, dot.y - 0.6f, p.getWidth() - 8, 1.2f);
    if (! moving && ghost.getDistanceFrom (dot) > 2) { g.setColour (T.accent.withAlpha (0.6f * al)); g.fillEllipse (R (9, 9).withCentre (ghost)); }
    const bool grab = active.kind == Pad;
    if (grab) { g.setColour (T.accent.withAlpha (0.22f)); g.fillEllipse (R (40, 40).withCentre (dot)); }
    g.setColour (T.inset); g.fillEllipse (R (24, 24).withCentre (dot));
    g.setColour (T.accent.interpolatedWith (T.inset, 1.0f - al)); g.fillEllipse (R (19, 19).withCentre (dot));

    // what the dot means right now
    g.setFont (ui::font (12.0f, true));
    for (int a = 0; a < 2; ++a)
    {
        const int s = shownLink (a);
        const double macro = moving ? proc.macroValue (a) : proc.macroOf (a, proc.axis (a)->getValue());
        g.setColour (s >= 0 ? T.text : T.label);
        String t = a == 0 ? "X" : "Y";
        if (s >= 0)
        {
            const auto& li = proc.links[(size_t) s];
            t << "  " << li.name << "  " << proc.format (s, li.start + (li.end - li.start) * macro);
        }
        else t << "  " << roundToInt (macro * 100) << " %";
        if (a == 0) g.drawText (t, R (p.getX() + 10, p.getBottom() - 24, p.getWidth() - 20, 18), Justification::centredRight, true);
        else        g.drawText (t, R (p.getX() + 10, p.getY() + 6, p.getWidth() - 20, 18), Justification::centredLeft, true);
    }
}

void XYPadEditor::drawRange (Graphics& g, int s, bool edge) const
{
    const auto rg = rangeOf (s, edge);
    const int a = edge ? s : xy::axisOf (s);
    const P h0 = handle (s, rg.first, edge), h1 = handle (s, rg.second, edge);
    const bool over = (hover.index == s && hover.edge == edge) || (active.index == s && active.edge == edge);
    g.setColour (T.track.withAlpha (0.6f)); g.drawLine ({ handle (s, 0, edge), handle (s, 1, edge) }, 4.0f);
    g.setColour (T.accent.withAlpha (0.75f)); g.drawLine ({ h0, h1 }, 4.0f);
    // live value
    const double m = proc.macroValue (a);
    const P v = handle (s, edge ? m : rg.first + (rg.second - rg.first) * m, edge);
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
        case MCtl:     { const auto c = motionCtls(); return hover.index < (int) c.size() ? c[(size_t) hover.index].tip : String(); }
        case Pad:
            if (drawingOn()) return proc.drawStyle == 0 ? "Hold the mouse down and draw. Let go to finish." : "Click to add points. Double-click, or click the first point, to finish.";
            if (proc.mode() == motion::bounce) return "Grab the ball and flick it to throw it. Let go slowly: it carries on from there.";
            if (proc.mode() == motion::lfo) return "Grab the dot to hold it. Let go and the LFOs carry on. Pull in the macro circles on the edges to move over a smaller area.";
            if (proc.mode() != motion::hand) return "Drag to move the centre: the motion carries on around it.";
            return "Shift: fine moves. Ctrl: straight lines. Double-click: centre.";
        case Power:    return "Off freezes everything where it is.";
        case ScaleBtn: return "Size of the whole window. You can also drag the corner.";
        case ThemeBtn: return "Skins and colours, shared with your other plugins.";
        case Size:     return hover.index == 0 ? "Small pad: tiny hand moves cover the full range." : hover.index == 1 ? "Medium pad." : "Large pad: more hand movement, so finer control.";
        case Glide:    return "How long the sound takes to follow the dot.";
        case Spring:   return proc.mode() == motion::hand ? "On: the dot jumps back to the centre when you let go." : "Spring back works with Hand only.";
        case Centre:   return "Puts the dot in the middle.";
        case Assign:   return "Click, then turn the knob you want. Up to four per direction.";
        case Row:      return {};
        case RangeStart: case RangeEnd: case RangeBody:
            if (hover.edge)
            {
                const auto r = rangeOf (hover.index, true);
                return String (hover.index == 0 ? "X" : "Y") + " macro: " + String (roundToInt (r.first * 100)) + " % to " + String (roundToInt (r.second * 100))
                       + " %. The whole pad, and every motion, moves it between these two circles. Double-click: 0 to 100 %.";
            }
            return "This knob's own range inside the macro. Drag the circles, or the line to move it. Double-click: full range.";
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
        drawRange (g, a, true);
        drawGroup (g, a);
    }
    drawGlide (g);
    drawMotion (g);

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
    if (line.isEmpty() && drawingOn()) line = proc.drawStyle == 0 ? "Hold the mouse down on the pad and draw your path." : "Click points on the pad. Double-click, or click the first point, to finish.";
    if (line.isEmpty() && learning >= 0) line = String ("Turn the knob you want on ") + (learning == 0 ? "X" : "Y") + ". Click Assign again to cancel.";
    if (line.isEmpty()) line = tip();
    if (line.isEmpty())
        line = proc.status == XYPadProcessor::Status::notReaper ? "XY Pad links to other plugins in REAPER only."
             : proc.status == XYPadProcessor::Status::notFound ? "Put XY Pad straight in the track's FX chain, not in a container or the input FX."
             : "Automate X and Y to record your moves.";
    g.setColour (message.isNotEmpty() || learning >= 0 ? T.text : T.label); g.setFont (ui::font (12.5f));
    g.drawFittedText (line, R (14, H() - 33, W() - 28, 26).toNearestInt(), Justification::centredLeft, 2, 0.85f);
}

//==============================================================================
//  Motion panel
//==============================================================================
XYPadEditor::Ctl XYPadEditor::paramKnob (R a, const String& label, const String& id, const String& tip, bool bipolar) const
{
    auto* p = proc.apvts.getParameter (id);
    Ctl c; c.knob = true; c.area = a; c.text = label; c.tip = tip; c.bipolar = bipolar;
    c.get = [p] { return p->getValue(); };
    c.set = [p] (float v) { p->setValueNotifyingHost (jlimit (0.0f, 1.0f, v)); };
    c.value = [p] { return p->getCurrentValueAsText(); };
    c.reset = [p] { p->beginChangeGesture(); p->setValueNotifyingHost (p->getDefaultValue()); p->endChangeGesture(); };
    return c;
}

XYPadEditor::Ctl XYPadEditor::paramButton (R a, const String& text, const String& id, float v, const String& tip, int group) const
{
    auto* p = proc.apvts.getParameter (id);
    const float target = p->convertTo0to1 (v);
    Ctl c; c.area = a; c.text = text; c.tip = tip; c.group = group;
    const bool toggle = dynamic_cast<AudioParameterBool*> (p) != nullptr && group == 0;
    c.on = std::abs (p->getValue() - target) < 1e-3f;
    c.click = [p, target, toggle]
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (toggle && p->getValue() > 0.5f ? 0.0f : target);
        p->endChangeGesture();
    };
    return c;
}

std::vector<XYPadEditor::Ctl> XYPadEditor::motionCtls() const
{
    using namespace motion;
    auto* self = const_cast<XYPadEditor*> (this);
    std::vector<Ctl> v;
    const auto mp = motionPanel();
    const int m = proc.mode();
    const float x0 = mp.getX() + 10, y0 = mp.getY();
    const char* modes[] = { "Hand", "LFO", "Bounce", "Shape" };
    const char* modeTips[] = { "You move the dot.", "Two LFOs move the dot. Drag on the pad to move their centre.",
                               "A ball that bounces off the walls. Flick it on the pad to throw it.", "The dot follows a shape. Drag on the pad to move it." };
    for (int i = 0; i < 4; ++i)
        v.push_back (paramButton ({ x0 + (float) (i % 2) * 76, y0 + 28 + (float) (i / 2) * 30, 72, 26 }, modes[i], "mode", (float) i, modeTips[i]));
    if (m == hand) return v;

    for (int i = 0; i < 3; ++i)
        v.push_back (paramButton ({ x0 + (float) i * 49.3f, y0 + 110, 49.3f, 26 }, i == 0 ? (m == bounce ? "Play" : "Song") : i == 1 ? "Notes" : "Free", "restart", (float) i,
            i == 0 ? (m == bounce ? String ("A new throw each time playback starts: renders sound like what you heard.") : String ("Locked to the song position: every play and render is the same."))
                   : i == 1 ? String ("Starts again on every MIDI note.") : String ("Keeps running, never starts again."), 1));

    const float rx = mp.getX() + 176, rw = mp.getRight() - 10 - rx, ry = y0 + 10;
    if (m == lfo)
    {
        const float sw = (rw - 10) / 2;
        for (int i = 0; i < 2; ++i)
        {
            const String id = "l" + String (i + 1);
            const float sx = rx + (float) i * (sw + 10);
            auto pw = paramButton ({ sx + 4, ry + 2, 22, 22 }, "", id + "On", 1, "Switches this LFO on or off.");
            pw.icon = 1; v.push_back (pw);
            const char* tg[] = { "X", "Y", "Both" };
            for (int k = 0; k < 3; ++k) v.push_back (paramButton ({ sx + sw - 112 + (float) k * 36, ry + 2, 36, 22 }, tg[k], id + "Target", (float) k, "What this LFO moves.", 10 + i));
            const float iw = (sw - 8) / 7;
            for (int k = 0; k < numLfoShapes; ++k)
            {
                auto b = paramButton ({ sx + 4 + (float) k * iw, ry + 30, iw, 24 }, "", id + "Shape", (float) k, lfoShapeNames[k], 20 + i);
                b.icon = 100 + k; v.push_back (b);
            }
            const bool sync = proc.value ((id + "Sync").toRawUTF8()) > 0.5f;
            v.push_back (paramButton ({ sx + 4, ry + 82, 50, 24 }, "Sync", id + "Sync", 1, "On: the speed follows the song's tempo."));
            const float kw = (sw - 62) / 3;
            v.push_back (paramKnob ({ sx + 58, ry + 58, kw, 72 }, "Rate", id + (sync ? "Div" : "Rate"), "How fast it goes."));
            v.push_back (paramKnob ({ sx + 58 + kw, ry + 58, kw, 72 }, "Depth", id + "Depth", "How far it moves the dot."));
            v.push_back (paramKnob ({ sx + 58 + kw * 2, ry + 58, kw, 72 }, "Phase", id + "Phase", "Where it starts. Two sines at 90 degrees make a circle."));
        }
    }
    else if (m == bounce)
    {
        const bool sync = proc.value ("bSync") > 0.5f;
        const float kw = jmin (66.0f, (rw - 100) / 5);
        v.push_back (paramKnob ({ rx, ry + 14, kw, 84 }, "Throw", sync ? "bDiv" : "bRate", "How hard it's thrown: the time to cross the pad once."));
        v.push_back (paramKnob ({ rx + kw, ry + 14, kw, 84 }, "Angle", "bAngle", "The direction of the throw. 0 is right, 90 is up."));
        v.push_back (paramKnob ({ rx + kw * 2, ry + 14, kw, 84 }, "Gravity", "bGravity", "Pulls the ball down (right) or up (left). Up makes great risers.", true));
        v.push_back (paramKnob ({ rx + kw * 3, ry + 14, kw, 84 }, "Bounciness", "bBounce", "How much energy the ball keeps after hitting a wall."));
        v.push_back (paramKnob ({ rx + kw * 4, ry + 14, kw, 84 }, "Accel", "bAccel", "Right: the ball keeps speeding up. Left: it slows down.", true));
        const float bx = rx + kw * 5 + 6, bw = rw - kw * 5 - 6;
        v.push_back (paramButton ({ bx, ry + 20, bw, 26 }, "Sync", "bSync", 1, "On: the throw follows the song's tempo."));
        Ctl again; again.area = { bx, ry + 54, bw, 26 }; again.text = "Throw again"; again.tip = "Throws the ball again from the start point.";
        again.click = [self] { self->proc.rethrow = true; };
        v.push_back (again);
    }
    else
    {
        const bool drawn = (int) proc.value ("sShape") == drawShape, sync = proc.value ("sSync") > 0.5f;
        const float tw = (rw - 7 * 5) / 8;
        for (int k = 0; k < numShapes; ++k)
        {
            auto b = paramButton ({ rx + (float) k * (tw + 5), ry, tw, 40 }, "", "sShape", (float) k, k == drawShape ? "Draw your own path on the pad." : shapeNames[k]);
            b.icon = 200 + k;
            if (k == drawShape)
            {
                auto inner = b.click;
                b.click = [self, inner] { inner(); if (! self->proc.hasPath()) { self->drawing = true; self->stroke.clear(); } };
            }
            v.push_back (b);
        }
        v.push_back (paramButton ({ rx, ry + 50, 75, 24 }, "One way", "sBoth", 0, "Goes to the end, then jumps back to the start.", 30));
        v.push_back (paramButton ({ rx + 75, ry + 50, 75, 24 }, "Both ways", "sBoth", 1, "Goes to the end, then back again.", 30));
        v.push_back (paramButton ({ rx, ry + 80, 72, 24 }, "Sync", "sSync", 1, "On: the speed follows the song's tempo."));
        if (drawn)
        {
            Ctl d; d.area = { rx + 78, ry + 80, 72, 24 }; d.text = "Draw"; d.on = drawing; d.tip = "Draw a new path on the pad. Click again to cancel.";
            d.click = [self] { self->drawing = ! self->drawing; self->stroke.clear(); };
            v.push_back (d);
            for (int k = 0; k < 2; ++k)
            {
                Ctl s; s.area = { rx + (float) k * 75, ry + 108, 75, 24 }; s.text = k == 0 ? "Freehand" : "Lines"; s.group = 31; s.on = proc.drawStyle == k;
                s.tip = k == 0 ? "Draw with the mouse held down." : "Click point after point for straight lines. Double-click, or click the first point, to finish.";
                s.click = [self, k] { self->proc.drawStyle = k; self->stroke.clear(); };
                v.push_back (s);
            }
        }
        const float kx = rx + 160, kw = jmin (64.0f, (rw - 160) / 4);
        v.push_back (paramKnob ({ kx, ry + 46, kw, 84 }, "Rate", sync ? "sDiv" : "sRate", "How long one trip along the shape takes."));
        v.push_back (paramKnob ({ kx + kw, ry + 46, kw, 84 }, "Width", "sSize", "How wide the shape is. 100 % fills the pad from side to side."));
        v.push_back (paramKnob ({ kx + kw * 2, ry + 46, kw, 84 }, "Height", "sSizeY", "How tall the shape is. 100 % fills the pad from bottom to top."));
        if (drawn)
        {
            Ctl k; k.knob = true; k.area = { kx + kw * 3, ry + 46, kw, 84 }; k.text = "Smooth"; k.tip = "Rounds off the drawn path.";
            k.get = [self] { return self->proc.drawSmooth; };
            k.set = [self] (float x) { self->proc.drawSmooth = jlimit (0.0f, 1.0f, x); self->proc.rebuildPath(); };
            k.value = [self] { return String (roundToInt (self->proc.drawSmooth * 100)) + " %"; };
            k.reset = [self] { self->proc.drawSmooth = 0.3f; self->proc.rebuildPath(); };
            v.push_back (k);
        }
    }
    return v;
}

void XYPadEditor::drawIcon (Graphics& g, int icon, R a, Colour c) const
{
    g.setColour (c);
    if (icon == 1)
    {
        const auto m = a.getCentre();
        Path arc; arc.addCentredArc (m.x, m.y + 1, 6.5f, 6.5f, 0, 0.65f, MathConstants<float>::twoPi - 0.65f, true);
        g.strokePath (arc, PathStrokeType (1.8f, PathStrokeType::curved, PathStrokeType::rounded));
        g.drawLine (m.x, m.y - 7, m.x, m.y, 1.8f);
        return;
    }
    Path p;
    if (icon >= 200)
    {
        const int s = icon - 200;
        const auto b = a.reduced (a.getHeight() * 0.16f).withSizeKeepingCentre (jmin (a.getWidth(), a.getHeight()) * 0.68f, a.getHeight() * 0.68f);
        if (s == motion::drawShape && ! proc.hasPath())
        {   // a pencil
            g.drawLine (b.getX() + 3, b.getBottom() - 3, b.getRight() - 3, b.getY() + 3, 3.0f);
            g.fillEllipse (R (4, 4).withCentre ({ b.getX() + 2, b.getBottom() - 2 }));
            return;
        }
        for (int i = 0; i <= 160; ++i)
        {
            const auto q = motion::shapePoint (s, i / 160.0, &proc.path());
            const P pt (b.getCentreX() + (float) q.x * b.getWidth() * 0.5f, b.getCentreY() - (float) q.y * b.getHeight() * 0.5f);
            if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
            if (i == 160) g.fillEllipse (R (4.5f, 4.5f).withCentre (pt));          // where it ends: tells Spiral in from Spiral out
        }
        g.strokePath (p, PathStrokeType (1.5f, PathStrokeType::curved, PathStrokeType::rounded));
        return;
    }
    const auto b = a.reduced (a.getWidth() * 0.18f, a.getHeight() * 0.28f);
    for (int i = 0; i <= 64; ++i)
    {
        const double ph = i / 64.0 * 2.0 - 0.001;
        const auto y = motion::lfoValue (icon - 100, ph, 7);
        const P pt (b.getX() + b.getWidth() * (float) i / 64.0f, b.getCentreY() - (float) y * b.getHeight() * 0.5f);
        if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
    }
    g.strokePath (p, PathStrokeType (1.4f, PathStrokeType::mitered, PathStrokeType::rounded));
}

void XYPadEditor::drawKnob (Graphics& g, const Ctl& c, bool over) const
{
    const auto a = c.area;
    const float r = jmin (a.getWidth() * 0.5f - 6, (a.getHeight() - 34) * 0.5f);
    const P m (a.getCentreX(), a.getY() + 17 + r);
    const float a0 = -2.36f, a1 = 2.36f, v = jlimit (0.0f, 1.0f, c.get()), an = a0 + v * (a1 - a0);
    g.setColour (T.label); g.setFont (ui::font (12.0f)); g.drawText (c.text, a.withHeight (15), Justification::centred, false);
    g.setColour (T.text); g.setFont (ui::font (12.0f, over)); g.drawFittedText (c.value(), a.withTop (a.getBottom() - 16).toNearestInt(), Justification::centred, 1, 0.8f);
    const PathStrokeType st (T.knobStyle == 4 ? 3.5f : 3.0f, PathStrokeType::curved, PathStrokeType::rounded);
    Path back, on;
    const float from = c.bipolar ? 0.0f : a0;
    back.addCentredArc (m.x, m.y, r, r, 0, a0, a1, true);
    on.addCentredArc (m.x, m.y, r, r, 0, jmin (from, an), jmax (from, an), true);
    g.setColour (T.track.withAlpha (0.6f)); g.strokePath (back, st);
    g.setColour (T.accent); g.strokePath (on, st);
    if (T.knobStyle == 4)
    {
        const auto h = m.getPointOnCircumference (r, an);
        const float hr = over ? 6.0f : 5.0f;
        g.setColour (T.panel); g.fillEllipse (R (hr * 2 + 4, hr * 2 + 4).withCentre (h));
        g.setColour (T.accent); g.fillEllipse (R (hr * 2, hr * 2).withCentre (h));
        return;
    }
    const float ri = r - 5;
    g.setGradientFill ({ T.knobTop, m.x, m.y - ri, T.knobBottom, m.x, m.y + ri, false }); g.fillEllipse (R (ri * 2, ri * 2).withCentre (m));
    g.setColour (T.knobFace); g.fillEllipse (R (ri * 1.56f, ri * 1.56f).withCentre (m));
    g.setColour (T.knobPointer); g.drawLine ({ m.getPointOnCircumference (ri * 0.3f, an), m.getPointOnCircumference (ri * 0.92f, an) }, 2.2f);
}

void XYPadEditor::drawMotion (Graphics& g) const
{
    const auto mp = motionPanel();
    g.setColour (T.panel); g.fillRoundedRectangle (mp, 7.0f);
    g.setColour (T.label); g.setFont (ui::font (12.5f));
    g.drawText ("Motion", R (mp.getX() + 10, mp.getY() + 6, 140, 18), Justification::centredLeft, false);
    const int m = proc.mode();
    if (m != motion::hand) g.drawText ("Restart", R (mp.getX() + 10, mp.getY() + 90, 140, 18), Justification::centredLeft, false);
    const float rx = mp.getX() + 176;
    if (m == motion::hand)
    {
        g.setColour (T.label); g.setFont (ui::font (13.0f));
        g.drawFittedText ("You move the dot with the mouse.\nPick LFO, Bounce or Shape to make it move by itself:\nthe knobs on your plugins follow, and you can still grab it.",
                          R (rx, mp.getY() + 10, mp.getRight() - rx - 10, mp.getHeight() - 20).toNearestInt(), Justification::centredLeft, 4);
    }
    if (m == motion::lfo)
    {
        const float sw = (mp.getRight() - 10 - rx - 10) / 2;
        for (int i = 0; i < 2; ++i)
        {
            const R s (rx + (float) i * (sw + 10), mp.getY() + 8, sw, mp.getHeight() - 16);
            g.setColour (T.inset); g.fillRoundedRectangle (s, 6.0f);
            const bool on = proc.value (i == 0 ? "l1On" : "l2On") > 0.5f;
            g.setColour (on ? T.accent : T.label); g.setFont (ui::font (13.5f, true));
            g.drawText ("LFO " + String (i + 1), R (s.getX() + 30, s.getY() + 4, 60, 22), Justification::centredLeft, false);
        }
    }

    const auto ctls = motionCtls();
    // joined buttons: one rounded outline per group
    std::map<int, R> groups;
    for (auto& c : ctls) if (c.group != 0) groups[c.group] = groups.count (c.group) ? groups[c.group].getUnion (c.area) : c.area;
    for (int i = 0; i < (int) ctls.size(); ++i)
    {
        const auto& c = ctls[(size_t) i];
        const bool over = (hover.kind == MCtl && hover.index == i) || (active.kind == MCtl && active.index == i);
        if (c.knob) { drawKnob (g, c, over); continue; }
        const auto fill = ui::fill();
        if (c.group != 0)
        {
            const auto gr = groups[c.group];
            Path clip; clip.addRoundedRectangle (gr, jmin (ui::round(), gr.getHeight() * 0.5f));
            g.saveState(); g.reduceClipRegion (clip);
            g.setColour (c.on ? fill : ui::button (over)); g.fillRect (c.area);
            g.restoreState();
        }
        else if (c.icon == 1)
        {
            drawIcon (g, 1, c.area, c.on ? T.accent : T.label.withAlpha (over ? 1.0f : 0.6f));
            continue;
        }
        else
        {
            g.setColour (c.on ? (over ? fill.brighter (0.1f) : fill) : ui::button (over));
            g.fillRoundedRectangle (c.area, jmin (ui::round(), c.area.getHeight() * 0.5f));
        }
        const auto tc = c.on ? ith::onColour (fill) : T.text;
        if (c.icon >= 100) drawIcon (g, c.icon, c.area, tc);
        else { g.setColour (tc); g.setFont (ui::font (12.5f, c.on)); g.drawFittedText (c.text, c.area.toNearestInt(), Justification::centred, 1, 0.8f); }
    }
}

std::vector<XYPadEditor::P> XYPadEditor::preview() const
{
    using namespace motion;
    std::vector<P> pts;
    const int m = proc.mode();
    const Pt c { proc.axis (0)->getValue(), proc.axis (1)->getValue() };
    if (m == shape)
    {
        const int s = (int) proc.value ("sShape");
        if (s == drawShape && ! proc.hasPath()) return pts;
        const double w = proc.value ("sSize"), h = proc.value ("sSizeY");
        const auto sc = shapeCentre (c, w, h);
        for (int i = 0; i <= 240; ++i) { const auto o = shapePoint (s, i / 240.0, &proc.path()); pts.push_back ({ (float) (sc.x + o.x * w * 0.5), (float) (sc.y + o.y * h * 0.5) }); }
    }
    else if (m == lfo)
    {
        const double bpm = proc.bpmNow.load();
        double per[2] { 0, 0 }, longest = 0, shortest = 1e9;
        for (int i = 0; i < 2; ++i)
        {
            const String id = "l" + String (i + 1);
            if (proc.value ((id + "On").toRawUTF8()) < 0.5f) continue;
            per[i] = proc.value ((id + "Sync").toRawUTF8()) > 0.5f ? divisionBeats[(int) proc.value ((id + "Div").toRawUTF8())] * 60.0 / bpm : 1.0 / proc.value ((id + "Rate").toRawUTF8());
            longest = jmax (longest, per[i]); shortest = jmin (shortest, per[i]);
        }
        if (longest <= 0) return pts;
        const double span = jmin (longest * 2.0, shortest * 64.0);
        for (int k = 0; k <= 600; ++k)
        {
            Pt p { 0.5, 0.5 };
            const double t = span * k / 600.0;
            for (int i = 0; i < 2; ++i)
            {
                if (per[i] <= 0) continue;
                const String id = "l" + String (i + 1);
                const double d = lfoValue ((int) proc.value ((id + "Shape").toRawUTF8()), t / per[i] + proc.value ((id + "Phase").toRawUTF8()) / 360.0, (uint32_t) (i + 1))
                               * proc.value ((id + "Depth").toRawUTF8()) * 0.5;
                const int tg = (int) proc.value ((id + "Target").toRawUTF8());
                if (tg != 1) p.x += d;
                if (tg != 0) p.y += d;
            }
            pts.push_back ({ (float) jlimit (0.0, 1.0, p.x), (float) jlimit (0.0, 1.0, p.y) });
        }
    }
    else if (m == bounce)
    {
        Ball b; b.throwFrom (c, proc.value ("bAngle"));
        pts.push_back ({ (float) c.x, (float) c.y });
        for (int k = 0; k < 300; ++k) { b.advance (1.0 / 50.0, proc.value ("bGravity"), proc.value ("bBounce"), proc.value ("bAccel")); pts.push_back ({ (float) b.p.x, (float) b.p.y }); }
    }
    return pts;
}

void XYPadEditor::finishDrawing()
{
    std::vector<P> pts;
    for (auto& q : stroke) if (pts.empty() || q.getDistanceFrom (pts.back()) > 1e-4f) pts.push_back (q);
    stroke.clear();
    drawing = false;
    if (pts.size() < 2) { say ("Too short: draw a longer path"); return; }
    // keep it where it was drawn: the centre goes in the middle of the path, Size matches its width
    float x0 = 1, y0 = 1, x1 = 0, y1 = 0;
    for (auto& q : pts) { x0 = jmin (x0, q.x); x1 = jmax (x1, q.x); y0 = jmin (y0, q.y); y1 = jmax (y1, q.y); }
    const P c ((x0 + x1) / 2, (y0 + y1) / 2);
    const float hx = jmax (0.025f, (x1 - x0) / 2), hy = jmax (0.025f, (y1 - y0) / 2);
    std::vector<motion::Pt> raw;
    for (auto& q : pts) raw.push_back ({ (q.x - c.x) / hx, (q.y - c.y) / hy });
    proc.setDrawn (std::move (raw));
    setParam ("x", c.x); setParam ("y", c.y);
    for (auto [id, v] : { std::pair<const char*, float> { "sSize", hx * 2 }, { "sSizeY", hy * 2 } })
    {
        auto* sz = proc.apvts.getParameter (id);
        sz->beginChangeGesture(); sz->setValueNotifyingHost (sz->convertTo0to1 (jlimit (0.05f, 1.0f, v))); sz->endChangeGesture();
    }
    say ("Path saved. Change the speed with Rate, and round it off with Smooth.");
}

std::pair<double, double> XYPadEditor::rangeOf (int index, bool edge) const
{
    if (edge) return { proc.value (XYPadProcessor::lowId (index)), proc.value (XYPadProcessor::highId (index)) };
    const auto& li = proc.links[(size_t) index];
    return { li.start, li.end };
}

void XYPadEditor::setRangeOf (int index, bool edge, double start, double end)
{
    if (! edge) { proc.setRange (index, start, end); return; }
    for (auto [id, v] : { std::pair<const char*, double> { XYPadProcessor::lowId (index), start }, { XYPadProcessor::highId (index), end } })
    {
        auto* p = proc.apvts.getParameter (id);
        p->beginChangeGesture(); p->setValueNotifyingHost ((float) jlimit (0.0, 1.0, v)); p->endChangeGesture();
    }
}
