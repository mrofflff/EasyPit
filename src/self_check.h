// EasyPit: the self-check for game builds that are not in the table (v0.46.0). Small game patches often leave the code the mod uses
// as it was; then the mod can keep working without a port. For each feature the code it uses is looked for in the running game:
//   1. at the addresses of the known builds (the nearest one first: the one with the most checks in place),
//   2. else by its bytes (each 24-byte check must be found exactly once in the game's code; shorter ones only next to one that was found),
// then every expected byte is compared again where it was found, the data it needs is found again through that code (the pointer slots
// that hold the hooked functions, the objects the getters load), and a feature passes only if all of it holds.
//
// Safety rule: a feature that changes the stop (crew hook, pit button, the pit menu hook, the saved setups the mod writes) passes only if
// every function it hooks or calls is byte-identical, as a whole function (.pdata entry), to the same function of a known build. Any
// different byte, and it fails. Read-only features need their checks only (and are checked again on live data, build_guard::live).
//
// Pure: works on any image laid out as the loader does (the running game, or an exe file in the tests). No log, no globals.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "build_guard.h"
#include "game_build.h"

namespace pitmod::self_check
{
    using build_guard::Feature;
    using build_guard::kFeatures;

    struct Image
    {
        const uint8_t *p = nullptr;     // image base (rva 0)
        size_t size = 0;                // SizeOfImage
        uint64_t ptr_base = 0;          // what an absolute pointer to rva 0 holds: the load address (the image base in a file)
    };

    struct FeatureResult
    {
        bool pass = false;
        bool moved = false;                                  // found by its bytes away from the known build's addresses
        const game_build::Addresses *base = nullptr;         // the known build whose code it matched (pass) or was compared to (fail)
        char why[200] = "";                                  // one line, for the log and the Settings tab
    };

    struct Result
    {
        bool done = false;
        bool scanned = false;                                // a search of the game's code was needed
        const game_build::Addresses *nearest = nullptr;
        game_build::Addresses table = {};                    // where things are in this build, for the features that passed
        FeatureResult f[kFeatures];
        int passed = 0;
        // For the tests and the log: where each of the nearest table's 22 checks was found (crew 0..3, pit menu 4..10, saved 11..14,
        // read-only 15..21); 0 = in place.
        bool located[22] = {};
        int64_t delta[22] = {};
        int found_by_search = 0;
    };

    class Checker
    {
    public:
        // bases: the known tables (nullptr entries are skipped). The image must stay readable until done.
        void start(const Image &image, const game_build::Addresses *const *bases, size_t n);
        // Goes on with the search of the code, at most about `budget` bytes. True once the result is complete.
        bool step(size_t budget);
        void run() { while (!step(SIZE_MAX)) {} }
        bool done() const { return m_result.done; }
        const Result &result() const { return m_result; }

        struct Pattern { const uint8_t *bytes; uint8_t size; int hits; uint32_t first; };
        struct Span { uint32_t from, to; };

    private:
        void evaluate(bool scanned);

        Image m_image;
        std::vector<const game_build::Addresses *> m_bases;
        std::vector<Pattern> m_patterns;
        std::vector<Span> m_code, m_data;
        size_t m_span = 0, m_at = 0;
        Result m_result;
    };

    // The running game (the exe's own image in this process).
    Image running_game();
}
