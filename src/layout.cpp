#include "layout.h"

#include <algorithm>
#include <cmath>

namespace pitmod::layout
{
    namespace
    {
        bool in(float v, float lo, float hi) { return v >= lo && v <= hi; }   // false for NaN

        float clamp_axis(float at, float size, float screen)
        {
            const float space = screen - size;
            return space <= 0.0f ? space * 0.5f : std::clamp(at, 0.0f, space);
        }
        float fraction(float at, float size, float screen)
        {
            const float space = screen - size;
            return space <= 0.0f ? 0.5f : std::clamp(at / space, 0.0f, 1.0f);
        }
        float snap_axis(float at, float size, float screen, float px)
        {
            const float space = screen - size;
            if (!(at > 0.0f && at < space))
                return clamp_axis(at, size, screen);                        // at an edge, or too big
            return std::clamp(space * 0.5f + std::round((at - space * 0.5f) / px) * px, 0.0f, space);
        }
    }

    Element checked(Element e, float default_alpha)
    {
        if (!in(e.x, 0.0f, 1.0f) || !in(e.y, 0.0f, 1.0f))
            e.x = e.y = kNotMoved;
        e.scale = std::isfinite(e.scale) && e.scale > 0.0f ? std::clamp(e.scale, kMinScale, kMaxScale) : 1.0f;
        if (!in(e.alpha, 0.0f, 1.0f))
            e.alpha = default_alpha;
        return e;
    }

    float fit_scale(float scale, Size at_1, Size screen)
    {
        if (!(at_1.w > 0 && at_1.h > 0 && screen.w > 0 && screen.h > 0))
            return scale;
        // Scale 1 is never made smaller: that is how it always was.
        return std::min(scale, std::max(1.0f, std::min(screen.w / at_1.w, screen.h / at_1.h)));
    }

    Rect clamp(Rect r, Size screen)
    {
        r.x = clamp_axis(r.x, r.w, screen.w);
        r.y = clamp_axis(r.y, r.h, screen.h);
        return r;
    }

    Rect place(const Element &e, const OldPlace &old, Size size, Size screen)
    {
        Rect r{0, 0, size.w, size.h};
        if (e.moved())
        {
            // Whole pixels, so text stays sharp.
            r.x = std::round((screen.w - size.w) * e.x);
            r.y = std::round((screen.h - size.h) * e.y);
        }
        else
        {
            r.x = old.right ? screen.w - old.margin - size.w : (screen.w - size.w) * 0.5f;
            r.y = screen.h - old.bottom - size.h;
        }
        return clamp(r, screen);
    }

    void move_to(Element &e, Rect r, Size screen)
    {
        e.x = fraction(r.x, r.w, screen.w);
        e.y = fraction(r.y, r.h, screen.h);
    }

    Rect snap(Rect r, Size screen, const Grid &grid)
    {
        if (!grid.on || grid.px <= 0)
            return r;
        r.x = snap_axis(r.x, r.w, screen.w, static_cast<float>(grid.px));
        r.y = snap_axis(r.y, r.h, screen.h, static_cast<float>(grid.px));
        return r;
    }

    int grid_line_step(int px)
    {
        px = std::max(px, 1);
        return px * ((20 + px - 1) / px);
    }

    Centred centred(Rect r, Size screen)
    {
        return {std::fabs(r.x + r.w * 0.5f - screen.w * 0.5f) <= 0.51f, std::fabs(r.y + r.h * 0.5f - screen.h * 0.5f) <= 0.51f};
    }

    Slide slide(Rect r, Size screen, float shown)
    {
        shown = std::clamp(shown, 0.0f, 1.0f);
        const float u = 1.0f - shown, left = r.x, right = screen.w - r.x - r.w;
        const bool from_left = left < right;
        const float gap = std::min(left, right), direction = from_left ? -1.0f : 1.0f;
        if (gap <= std::max(screen.w * 0.03f, 40.0f))
            return {direction * u * (r.w + gap + 4.0f), 0.35f + 0.65f * shown};
        return {direction * u * screen.w * 0.02f, shown};
    }
}
