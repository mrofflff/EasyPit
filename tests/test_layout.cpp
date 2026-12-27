// Offline tests for src/layout: the place, size and background of the fuel bar and the tyre menu.

#include "layout.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>

using namespace pitmod::layout;

namespace
{
    int g_failed = 0, g_checks = 0;
#define CHECK(cond)                                                                    \
    do                                                                                 \
    {                                                                                  \
        ++g_checks;                                                                    \
        if (!(cond))                                                                   \
        {                                                                              \
            ++g_failed;                                                                \
            std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
        }                                                                              \
    } while (0)

    constexpr Size kScreens[] = {{1920, 1080}, {2560, 1440}, {3840, 2160}, {5120, 1440}, {1280, 720}, {1440, 1600}};
    constexpr Size kSizes[] = {{720, 198}, {344, 202}, {1440, 480}, {33, 777}};

    bool near(float a, float b, float by) { return std::fabs(a - b) <= by; }
    bool on_screen(const Rect &r, Size s) { return r.x >= 0 && r.y >= 0 && r.x + r.w <= s.w + 0.01f && r.y + r.h <= s.h + 0.01f; }

    OldPlace bar(float bottom = 300) { OldPlace o; o.bottom = bottom; return o; }
    OldPlace menu(float bottom = 140) { OldPlace o; o.right = true; o.margin = 24; o.bottom = bottom; return o; }

    // Nothing moved: exactly the place from before v0.18.0, also with a gap from the old sliders.
    void old_place()
    {
        for (const Size s : kScreens)
            for (const Size z : {kSizes[0], kSizes[1]})
                for (float bottom : {0.0f, 140.0f, 300.0f, 450.0f})
                {
                    const Rect b = place({}, bar(bottom), z, s), m = place({}, menu(bottom), z, s);
                    CHECK(b.x == (s.w - z.w) * 0.5f && b.y == s.h - bottom - z.h);
                    CHECK(m.x == s.w - 24 - z.w && m.y == s.h - bottom - z.h);
                }
        CHECK(place({}, bar(2000), kSizes[0], kScreens[0]).y == 0);      // the slider went up to 2000: was off the screen
    }

    // From the old rule to a stored place: the first drag starts where the element is.
    void migrate()
    {
        for (const Size s : kScreens)
            for (float bottom : {0.0f, 140.0f, 300.0f, 450.0f})
                for (const OldPlace &old : {bar(bottom), menu(bottom)})
                {
                    const Size z = kSizes[1];
                    const Rect before = place({}, old, z, s);
                    Element e;
                    move_to(e, before, s);
                    CHECK(e.moved());
                    const Rect after = place(e, bar(999), z, s);         // the old rule no longer counts
                    CHECK(near(after.x, before.x, 0.51f) && near(after.y, before.y, 0.51f));
                }
    }

    void drag_everywhere()
    {
        for (const Size s : kScreens)
            for (const Size z : kSizes)
                for (float x : {-5000.0f, -1.0f, 0.0f, 17.0f, 600.0f, 1500.0f, 99999.0f})
                    for (float y : {-5000.0f, 0.0f, 233.0f, 900.0f, 99999.0f})
                    {
                        Element e;
                        move_to(e, {x, y, z.w, z.h}, s);
                        CHECK(e.x >= 0 && e.x <= 1 && e.y >= 0 && e.y <= 1);
                        const Rect r = place(e, {}, z, s), want = clamp({x, y, z.w, z.h}, s);
                        CHECK(near(r.x, want.x, 0.51f) && near(r.y, want.y, 0.51f) && r.w == z.w && r.h == z.h);
                        if (z.w <= s.w && z.h <= s.h)
                            CHECK(on_screen(r, s));
                        Element again = e;                               // putting it where it is moves nothing
                        move_to(again, r, s);
                        const Rect r2 = place(again, {}, z, s);
                        CHECK(near(r2.x, r.x, 0.01f) && near(r2.y, r.y, 0.01f));
                        for (const Size other : kScreens)                // another resolution, or the panel in a headset
                            if (z.w <= other.w && z.h <= other.h)
                                CHECK(on_screen(place(e, {}, z, other), other));
                    }
    }

    void corners_stay_corners()
    {
        for (const Size s : kScreens)
        {
            const Size z = kSizes[1];
            Element e;
            e.x = e.y = 1;
            const Rect r = place(e, {}, z, s);
            CHECK(r.x + r.w == s.w && r.y + r.h == s.h);
            e.x = e.y = 0;
            CHECK(place(e, {}, z, s).x == 0 && place(e, {}, z, s).y == 0);
            e.x = e.y = 0.5f;
            CHECK(near(place(e, {}, z, s).x, (s.w - z.w) / 2, 0.51f));
        }
    }

    void too_big()
    {
        const Rect r = clamp({50, 50, 2000, 100}, {1000, 500});
        CHECK(r.x == -500 && r.y == 50);
        Element e;
        move_to(e, {50, 50, 2000, 100}, {1000, 500});
        CHECK(e.x == 0.5f && e.moved());
        CHECK(fit_scale(2, {720, 240}, {1920, 1080}) == 2);
        CHECK(near(fit_scale(2, {720, 240}, {1280, 720}), 1280.0f / 720, 0.001f));
        CHECK(fit_scale(1, {720, 240}, {640, 480}) == 1 && fit_scale(0.5f, {720, 240}, {640, 480}) == 0.5f);   // never smaller than asked
        CHECK(fit_scale(1.5f, {0, 0}, {640, 480}) == 1.5f);
    }

    void from_the_ini()
    {
        const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
        CHECK(checked({}, 0.88f) == Element{});
        const Element good{0.25f, 1.0f, 1.5f, 0.0f};
        CHECK(checked(good, 0.9f) == good);
        for (float bad : {nan, inf, -inf, -0.2f, 1.2f, 500.0f})
        {
            CHECK(!checked({bad, 0.5f, 1, 0.5f}, 0.9f).moved() && !checked({0.5f, bad, 1, 0.5f}, 0.9f).moved());
            CHECK(checked({0.5f, 0.5f, 1, bad}, 0.88f).alpha == 0.88f);
        }
        CHECK(checked({0, 0, nan, 1}, 1).scale == 1 && checked({0, 0, 0, 1}, 1).scale == 1 && checked({0, 0, -3, 1}, 1).scale == 1);
        CHECK(checked({0, 0, 0.1f, 1}, 1).scale == kMinScale && checked({0, 0, 9, 1}, 1).scale == kMaxScale);
        CHECK(checked({0, 0, 1, 1}, 1).moved());
    }

    void grid()
    {
        CHECK(!Grid{}.on);
        for (const Size s : kScreens)
            for (const Size z : {kSizes[0], kSizes[1]})
                for (int px : {kMinGrid, 40, 77, kMaxGrid})
                {
                    const Grid on{true, px};
                    const float space_x = s.w - z.w, space_y = s.h - z.h, reach = static_cast<float>(px) * 0.5f - 0.1f;
                    CHECK(snap({123, 45, z.w, z.h}, s, {false, px}).x == 123 && snap({123, 45, z.w, z.h}, s, {false, px}).y == 45);
                    // Close to the middle: exactly the middle, and it stays there with another size of the element.
                    if (reach < space_x * 0.5f && reach < space_y * 0.5f)
                        for (float off : {-reach, 0.0f, reach})
                        {
                            Element e;
                            move_to(e, snap({space_x * 0.5f + off, space_y * 0.5f - off, z.w, z.h}, s, on), s);
                            CHECK(e.x == 0.5f && e.y == 0.5f);
                            const Rect r = place(e, bar(), {z.w + 11, z.h}, s);
                            CHECK(centred(r, s).x && centred(r, s).y);
                        }
                    // Against an edge: all the way. Anywhere: on the screen, and on a line or at an edge.
                    const Rect corner = snap({-50, 99999, z.w, z.h}, s, on);
                    CHECK(corner.x == 0 && corner.y == space_y);
                    for (float x = 3; x < space_x; x += 41)
                    {
                        const Rect r = snap({x, 10, z.w, z.h}, s, on);
                        const float lines = (r.x + z.w * 0.5f - s.w * 0.5f) / static_cast<float>(px);
                        CHECK(on_screen(r, s) && (near(lines, std::round(lines), 0.001f) || r.x == 0 || r.x == space_x));
                    }
                }
        CHECK(snap({5, 5, 3000, 100}, {1920, 1080}, {true, 40}).x == -540);        // too big: centred
        CHECK(!centred({0, 490, 344, 100}, {1920, 1080}).x && centred({0, 490, 344, 100}, {1920, 1080}).y);
        CHECK(grid_line_step(10) == 20 && grid_line_step(15) == 30 && grid_line_step(20) == 20 && grid_line_step(40) == 40);
    }

    void sliding()
    {
        const Size s{1920, 1080};
        const Rect right{1552, 700, 344, 202}, left{0, 700, 344, 202}, middle{700, 100, 344, 202};
        for (const Rect &r : {right, left, middle})
            CHECK(slide(r, s, 1).dx == 0 && slide(r, s, 1).alpha == 1 && slide(r, s, 7).alpha == 1);
        CHECK(slide(right, s, 0).dx == 344 + 24 + 4 && slide(right, s, 0).alpha == 0.35f);     // as before v0.18.0
        CHECK(left.x + left.w + slide(left, s, 0).dx < 0);
        CHECK(near(slide(middle, s, 0).dx, -38.4f, 0.01f) && slide(middle, s, 0).alpha == 0);
    }
}

int main()
{
    old_place();
    migrate();
    drag_everywhere();
    corners_stay_corners();
    too_big();
    from_the_ini();
    grid();
    sliding();
    std::printf("layout: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
