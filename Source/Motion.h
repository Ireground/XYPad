#pragma once
#include <cmath>
#include <cstdint>
#include <array>
#include <vector>
#include <algorithm>

// The math that moves the dot by itself: LFOs, shapes and the bouncing ball.
// Pure functions with no JUCE, so the audio side and the window draw exactly the same thing.
namespace motion
{
    constexpr double pi = 3.14159265358979323846;
    struct Pt { double x = 0, y = 0; };

    enum Mode { hand, lfo, bounce, shape };
    enum Restart { song, notes, freeRun };          // for the ball, "song" means: every time playback starts

    // ---- note lengths for synced speeds (in beats), longest first
    inline const char* divisionNames[] = { "8 bars", "4 bars", "2 bars", "1 bar", "1/2", "1/4 D", "1/2 T", "1/4", "1/8 D", "1/4 T", "1/8", "1/8 T", "1/16" };
    constexpr double divisionBeats[] = { 32, 16, 8, 4, 2, 1.5, 4.0 / 3.0, 1, 0.75, 2.0 / 3.0, 0.5, 1.0 / 3.0, 0.25 };
    constexpr int numDivisions = 13;

    inline int nearestDivision (double beats)
    {
        int best = 0;
        for (int i = 1; i < numDivisions; ++i)
            if (std::abs (std::log (divisionBeats[i] / beats)) < std::abs (std::log (divisionBeats[best] / beats))) best = i;
        return best;
    }

    inline double frac (double v) { return v - std::floor (v); }

    // ---- LFO
    inline const char* lfoShapeNames[] = { "Sine", "Triangle", "Saw up", "Saw down", "Square", "Random", "Smooth random" };
    constexpr int numLfoShapes = 7;

    inline double hash (int64_t n, uint32_t seed)
    {
        uint64_t z = (uint64_t) n * 0x9E3779B97F4A7C15ull + seed * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return (double) (z >> 11) / (double) (1ull << 53) * 2.0 - 1.0;
    }

    // phase in cycles; returns -1..1
    inline double lfoValue (int shapeIndex, double phase, uint32_t seed)
    {
        const double f = frac (phase);
        switch (shapeIndex)
        {
            case 0:  return std::sin (2 * pi * phase);
            case 1:  return 1.0 - 4.0 * std::abs (frac (phase + 0.75) - 0.5);      // starts at 0, rising
            case 2:  return 2.0 * f - 1.0;
            case 3:  return 1.0 - 2.0 * f;
            case 4:  return f < 0.5 ? 1.0 : -1.0;
            case 5:  return hash ((int64_t) std::floor (phase), seed);
            default:
            {
                const auto n = (int64_t) std::floor (phase);
                const double a = hash (n, seed), b = hash (n + 1, seed), w = 0.5 - 0.5 * std::cos (pi * f);
                return a + (b - a) * w;
            }
        }
    }

    // ---- shapes: t from 0 to 1 is one trip; the result fits in -1..1
    inline const char* shapeNames[] = { "Circle", "Figure 8", "Spiral in", "Spiral out", "Coil", "Cone", "Curl", "Draw" };
    constexpr int numShapes = 8, drawShape = 7, pathPoints = 256;
    using Path = std::array<Pt, pathPoints>;

    inline Pt pathAt (const Path& p, double t)
    {
        const double f = std::clamp (t, 0.0, 1.0) * (pathPoints - 1);
        const int i = std::min ((int) f, pathPoints - 2);
        const double w = f - i;
        return { p[i].x + (p[i + 1].x - p[i].x) * w, p[i].y + (p[i + 1].y - p[i].y) * w };
    }

    inline Pt rawShapePoint (int s, double t, const Path* drawn)
    {
        const double a = 2 * pi * t;
        switch (s)
        {
            case 0: return { std::cos (a), std::sin (a) };
            case 1: return { std::sin (a), std::sin (2 * a) * 0.75 };
            case 2: { const double r = 1 - t; return { r * std::cos (a * 4), r * std::sin (a * 4) }; }
            case 3: return { t * std::cos (a * 4), t * std::sin (a * 4) };
            case 4: return { 0.9 * std::cos (a * 5), 0.85 * (2 * t - 1) + 0.12 * std::sin (a * 5) };                          // a spring, going up
            case 5: { const double r = 1 - 0.85 * t; return { 0.95 * r * std::cos (a * 6), 0.82 * (2 * t - 1) + 0.14 * r * std::sin (a * 6) }; }   // wide at the bottom
            case 6:
            {
                const double th = pi - pi * 0.5 * t;                                                // along a quarter circle, with loops
                const double x = 0.6 + 1.6 * std::cos (th) + 0.2 * std::cos (a * 7 + pi);
                const double y = -1.0 + 1.6 * std::sin (th) + 0.2 * std::sin (a * 7 + pi);
                return { (x + 0.2) * 0.92, (y + 0.2) * 0.92 };
            }
            default: return drawn != nullptr ? pathAt (*drawn, t) : Pt();
        }
    }

    // the built-in shapes, stretched so they fill -1..1 both ways (Width and Height then mean what they say)
    inline Pt shapePoint (int s, double t, const Path* drawn)
    {
        if (s == drawShape) return rawShapePoint (s, t, drawn);
        struct Box { double x0, x1, y0, y1; };
        static const std::array<Box, numShapes> boxes = []
        {
            std::array<Box, numShapes> b {};
            for (int k = 0; k < drawShape; ++k)
            {
                Box q { 1e9, -1e9, 1e9, -1e9 };
                for (int i = 0; i <= 4000; ++i)
                {
                    const auto p = rawShapePoint (k, i / 4000.0, nullptr);
                    q.x0 = std::min (q.x0, p.x); q.x1 = std::max (q.x1, p.x); q.y0 = std::min (q.y0, p.y); q.y1 = std::max (q.y1, p.y);
                }
                b[(size_t) k] = q;
            }
            return b;
        }();
        const auto& q = boxes[(size_t) s];
        const auto p = rawShapePoint (s, t, drawn);
        return { (p.x - q.x0) / std::max (1e-9, q.x1 - q.x0) * 2 - 1, (p.y - q.y0) / std::max (1e-9, q.y1 - q.y0) * 2 - 1 };
    }

    // where a shape of this width and height sits: around the centre, but always fully on the pad
    inline Pt shapeCentre (Pt c, double w, double h)
    {
        return { std::clamp (c.x, w * 0.5, 1 - w * 0.5), std::clamp (c.y, h * 0.5, 1 - h * 0.5) };
    }

    // trips: how many trips since the start; bothWays goes there and back again
    inline double tripPosition (double trips, bool bothWays)
    {
        if (! bothWays) return frac (trips);
        const double u = frac (trips * 0.5) * 2.0;
        return u <= 1.0 ? u : 2.0 - u;
    }

    // ---- turning a hand-drawn line into an even path: same speed everywhere, optional smoothing
    inline Path makePath (const std::vector<Pt>& raw, double smooth)
    {
        Path out {};
        if (raw.size() < 2) { for (auto& p : out) p = raw.empty() ? Pt() : raw[0]; return out; }
        std::vector<double> len (raw.size(), 0.0);
        for (size_t i = 1; i < raw.size(); ++i) len[i] = len[i - 1] + std::hypot (raw[i].x - raw[i - 1].x, raw[i].y - raw[i - 1].y);
        const double total = std::max (len.back(), 1e-9);
        size_t j = 0;
        for (int i = 0; i < pathPoints; ++i)
        {
            const double d = total * i / (pathPoints - 1);
            while (j + 2 < raw.size() && len[j + 1] < d) ++j;
            const double seg = std::max (len[j + 1] - len[j], 1e-12), w = std::clamp ((d - len[j]) / seg, 0.0, 1.0);
            out[(size_t) i] = { raw[j].x + (raw[j + 1].x - raw[j].x) * w, raw[j].y + (raw[j + 1].y - raw[j].y) * w };
        }
        const int r = (int) std::lround (std::clamp (smooth, 0.0, 1.0) * 24.0);
        if (r > 0)
            for (int pass = 0; pass < 3; ++pass)
            {
                const Path in = out;
                for (int i = 1; i < pathPoints - 1; ++i)              // the two ends stay where they were drawn
                {
                    Pt s; int n = 0;
                    for (int k = -r; k <= r; ++k) { const auto& q = in[(size_t) std::clamp (i + k, 0, pathPoints - 1)]; s.x += q.x; s.y += q.y; ++n; }
                    out[(size_t) i] = { s.x / n, s.y / n };
                }
            }
        return out;
    }

    // ---- the bouncing ball. Time is counted in "trips": the time a throw takes to cross the pad once.
    struct Ball
    {
        Pt p { 0.5, 0.5 }, v { 1, 0 };
        double total = 0;            // trips since the throw
        int64_t steps = 0;
        static constexpr double step = 1.0 / 512.0, maxSpeed = 32.0;

        void throwFrom (Pt start, double angleDegrees)
        {
            p = start;
            const double a = angleDegrees * pi / 180.0;
            v = { std::cos (a), std::sin (a) };
            total = 0; steps = 0;
        }

        void advance (double trips, double gravity, double bounciness, double accel) { advanceTo (total + trips, gravity, bounciness, accel); }

        // gravity -1..1 (down is positive), bounciness 0..1, accel -1..1 (speed doubles or halves every trip at the ends)
        // runs whole steps up to a point in time, so the path is the same whatever the audio block size
        void advanceTo (double trips, double gravity, double bounciness, double accel)
        {
            total = trips;
            const auto target = (int64_t) std::floor (total / step + 1e-9);
            const double g = gravity * 4.0, grow = std::pow (2.0, accel * step);
            int guard = 0;
            while (steps < target && guard++ < 200000)
            {
                ++steps;
                v.y -= g * step;
                v.x *= grow; v.y *= grow;
                const double sp = std::hypot (v.x, v.y);
                if (sp > maxSpeed) { v.x *= maxSpeed / sp; v.y *= maxSpeed / sp; }
                p.x += v.x * step; p.y += v.y * step;
                for (int k = 0; k < 4; ++k)              // walls: bounce back, losing some energy
                {
                    bool hit = false;
                    if (p.x < 0) { p.x = -p.x; v.x = -v.x * bounciness; hit = true; }
                    if (p.x > 1) { p.x = 2 - p.x; v.x = -v.x * bounciness; hit = true; }
                    if (p.y < 0) { p.y = -p.y; v.y = -v.y * bounciness; hit = true; }
                    if (p.y > 1) { p.y = 2 - p.y; v.y = -v.y * bounciness; hit = true; }
                    if (! hit) break;
                }
                p.x = std::clamp (p.x, 0.0, 1.0); p.y = std::clamp (p.y, 0.0, 1.0);
                // settled on the floor (or the ceiling): stop the tiny endless hops
                if (g != 0 && std::abs (v.y) < 0.02 && (p.y < 0.002 || p.y > 0.998)) v.y = 0;
            }
        }
    };
}
