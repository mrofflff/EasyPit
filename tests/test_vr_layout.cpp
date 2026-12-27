// Offline tests for src/vr_layout: the places of the boxes in the headset.

#include "vr_layout.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>

using namespace pitmod::vr_layout;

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

    bool near(float a, float b, float by = 0.0005f) { return std::fabs(a - b) <= by; }

    void defaults_and_ini()
    {
        const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
        for (int i = 0; i < kBoxes; ++i)
        {
            CHECK(checked(standard(i), i) == standard(i));
            CHECK(standard().at[i] == standard(i));
            CHECK(checked({nan, inf, nan, -inf}, i) == standard(i));
            const Place big = checked({9, 9, 9, 9}, i), low = checked({-9, -9, -9, -9}, i);
            CHECK(near(big.right, kKeptRight) && near(big.up, kKeptUp) && near(big.depth, kMaxDepth) && near(big.size, kKeptBig));
            CHECK(near(low.right, -kKeptRight) && near(low.up, kKeptDown) && near(low.depth, kKeptNear) && near(low.size, kKeptSmall));
            CHECK(extent(i).w > 0 && extent(i).h > 0);
        }
        CHECK(centred(standard(bar)));
        // The boxes do not cover each other by default.
        const auto left = [](int i) { return standard(i).right - extent(i).w / 2; };
        const auto right = [](int i) { return standard(i).right + extent(i).w / 2; };
        CHECK(right(menu) < left(bar));
        CHECK(right(bar) < left(damage));
    }

    void old_menu()
    {
        const Place p = from_old_menu(-25, 0, 85);      // the default of v0.49.3 to v1.1.10
        CHECK(near(p.depth, 0.85f) && near(p.size, 1.0f));
        CHECK(near(p.right * p.depth, -0.25f) && near(p.up * p.depth, -0.1225f));
        const Place far_away = from_old_menu(0, 0, 170);
        CHECK(near(far_away.size, 0.5f));               // twice as far looked half as big
        const Place odd = from_old_menu(100, -100, 30);
        CHECK(checked(odd, menu) == odd);
        // Every place the old sliders allowed (x and y -100 to 100 / 50 cm, 30 to 200 cm away) lands where it was, just as wide.
        for (int x = -100; x <= 100; x += 20)
            for (int y = -100; y <= 50; y += 25)
                for (int z = 30; z <= 200; z += 10)
                {
                    const Place o = from_old_menu(x, y, z);
                    CHECK(near(o.right * o.depth, static_cast<float>(x) / 100.0f, 0.002f) && near(o.up * o.depth, static_cast<float>(y) / 100.0f - 0.1225f, 0.002f));
                    CHECK(near(o.depth, static_cast<float>(z) / 100.0f) && near(o.size * o.depth, 0.85f, 0.002f));
                }
        CHECK(checked(old_bar(), bar) == old_bar());
    }

    void grid()
    {
        CHECK(near(snap(0.123f, 5), 0.10f));
        CHECK(near(snap(0.126f, 5), 0.15f));
        CHECK(near(snap(-0.024f, 5), 0.0f));
        CHECK(near(snap(0.123f, 0), 0.123f));
        CHECK(near(snap(0.853f, 1), 0.85f));
    }

    void facing_the_eyes()
    {
        for (const float right : {-0.75f, -0.3f, 0.0f, 0.4f})
            for (const float up : {-0.5f, 0.0f, 0.4f})
                for (const float depth : {0.4f, 1.0f, 2.0f})
                {
                    const Place p{right, up, depth, 1.5f};
                    const Pose q = pose(p);
                    const auto dot = [&](int a, int b) { return q.m[0][a] * q.m[0][b] + q.m[1][a] * q.m[1][b] + q.m[2][a] * q.m[2][b]; };
                    for (int a = 0; a < 3; ++a)
                        for (int b = 0; b < 3; ++b)
                            CHECK(near(dot(a, b), a == b ? 1.0f : 0.0f));
                    // Right-handed: right x up = front.
                    CHECK(near(q.m[1][0] * q.m[2][1] - q.m[2][0] * q.m[1][1], q.m[0][2]));
                    CHECK(near(q.m[1][0], 0));                              // level
                    CHECK(q.m[1][1] > 0 && q.m[2][2] > 0 && q.m[0][0] > 0); // the right way up, its front to the driver
                    CHECK(near(q.m[0][3], right * depth) && near(q.m[1][3], up * depth) && near(q.m[2][3], -depth));
                    CHECK(near(q.grow, depth * 1.5f));                      // looks equally big at any depth
                    // The box's middle is at the place, also when it is not in the picture's middle.
                    const Pose o = pose(p, 0.1f, -0.2f);
                    for (int i = 0; i < 3; ++i)
                        CHECK(near(o.m[i][3] + (o.m[i][0] * 0.1f + o.m[i][1] * -0.2f) * o.grow, q.m[i][3]));
                }
        const Pose ahead = pose({0, 0, 1, 1});
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                CHECK(near(ahead.m[i][j], i == j ? 1.0f : 0.0f));
    }
}

int main()
{
    defaults_and_ini();
    old_menu();
    grid();
    facing_the_eyes();
    std::printf("vr_layout: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
