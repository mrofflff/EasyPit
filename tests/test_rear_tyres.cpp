// Offline tests for src/rear_tyres: the pressures learned from the crew.

#include "rear_tyres.h"

#include <cmath>
#include <cstdio>
#include <limits>

using pitmod::RearShare;
using pitmod::RearTyres;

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
}

int main()
{
    RearTyres k;
    const auto soft = [&](const char *car, int compound, float front) { const auto l = k.of(car); const auto *s = RearTyres::find(l, compound, front); return s ? s->rear : 0.0f; };
    CHECK(soft("Porsche 963", 4, 0.7322f) == 0.766f && soft("Porsche 963", 1, 0.61f) == 0.630f && soft("Porsche 963", 2, 0.61f) == 0);
    CHECK(soft("Porsche 963", 4, 0.745f) == 0 && soft("Porsche 963 ", 4, 0.732f) == 0 && k.of("").empty());
    for (int c : {1, 2, 4})
        CHECK(soft("BMW M8 GTE", c, 0.745f) == 0.795f);

    CHECK(!k.learn("Porsche 963", {4, 0.7319f, 0.7662f}));                 // the same within the log's rounding
    CHECK(k.learn("Porsche 963", {2, 0.7f, 0.71f}) && !k.learn("Porsche 963", {2, 0.7f, 0.71f}));
    CHECK(k.learn("Porsche 963", {2, 0.7f, 0.75f}) && soft("Porsche 963", 2, 0.7f) == 0.75f && k.of("Porsche 963").size() == 3);   // the newest counts
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (const RearShare &bad : {RearShare{0, 0.7f, 0.7f}, RearShare{4, 0, 0.7f}, RearShare{4, 0.7f, 1.2f}, RearShare{4, nan, 0.7f}, RearShare{4, 0.7f, nan}, RearShare{-1, 0.7f, 0.7f}})
        CHECK(!k.learn("New", bad));
    CHECK(!k.learn("", {4, 0.7f, 0.7f}) && !k.learn("a\nb", {4, 0.7f, 0.7f}) && k.of("New").empty());

    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
