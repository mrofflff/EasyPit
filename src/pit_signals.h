// EasyPit: what the game itself knows about the way into the pits. Read only.
//
// mPitMode only says DRIVING_INTO_PITS at a fixed line, seconds after the car has left the track. The game's code keeps, for each car,
// the path of the track it is on (main track, pit lane, a pit spot), and its HUD uses that for the distance to the pit entry. Found by
// reading AMS2AVX.exe 1.7.0.25 (dev notes v1.1.5), confirmed on the road in test PL1 (dev notes v1.1.6): the path changes where the car turns
// off the track onto the pit road.
//
// It changes nothing, hooks nothing and calls no game function. Every read is guarded, and nothing is read unless the game is 1.7.0.25, 1.7.1.0 or 1.7.1.1
// and the code the offsets come from is there, byte for byte.
//
// Both builds (pit_signals.cpp): read() and PitRoad, which opens the Auto damage box (v1.1.6). Dev build only (pit_signal_log.cpp): the
// logger SignalLog, off by default. Tests: tests/test_pit_signals.cpp, read() against a fake game image.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pitmod::pit_signals
{
    // Two copies of the same data, from two different places in the car's physics: A = car +0x2B20 (the one the HUD uses), B = car +0x2A20.
    enum Signal : int
    {
        a_valid, a_main, a_pit_lane, a_pit_spot, a_special, a_999, a_node158, a_node58, a_node4c, a_path,
        b_valid, b_main, b_pit_lane, b_pit_spot, b_special, b_999, b_node158, b_node58, b_node4c, b_path,
        state,          // car +0x2C24, what mPitMode is made from: 0 in the box, 1 driving out, 2 driving in, 3 garage, 12 racing, ...
        in_pits,        // car +0x12A0 bit 4
        too_fast,       // car +0x45E8 bit 1: the HUD's speeding warning
        limiter,        // car +0x254D: the HUD's "limiter on"
        signal_count
    };
    const char *signal_name(int s);

    struct Values
    {
        bool ok = false;
        int v[signal_count] = {};
        int segment = -1;               // of copy A; moves all the time; on the pit road it counts up from its start
    };

    // The pit road of this track, from the game's track map, walked the way the HUD does it (0xA84E60).
    struct Road
    {
        bool ok = false;
        int nodes = 0;                  // of the whole map
        int line = -1, other = -1;      // the node the walk starts from, and the one it stops at if it comes by
        int branch = 0;                 // the path's id at the line
        int steps = 0;                  // nodes walked back to the start of the road
        float length = 0;               // metres from the start of the road to the line
        float line_at[3] = {}, start_at[3] = {};
    };

    // The whole track map: every node's path id (0 = the main track, 999 and up = other parts of the track, Road::branch = the pit road, the
    // others are pit spots), the node before it (-1: none) and its place.
    struct Node
    {
        int id = 0, previous = -1;
        float at[3] = {};
    };
    struct Map
    {
        bool ok = false;
        int line = -1, branch = 0;      // as in Road
        std::vector<Node> nodes;
    };

    // Why this map can't be used to tell the pit road, nullptr: nothing wrong with it (v1.1.9). For tracks that were not set up well.
    const char *map_fault(const Map &m);

    // Is the car on the pit road, by its place? (v1.1.8) For tracks where the game's path stays "main track" until the pit line (Fontana ovals,
    // test PL3). Only the last kZoneM of the road before the line count, and only where it runs well apart from the track: at Fontana the map's
    // pit road starts 1464 m before the line, there only 9 m beside the middle of the track, where a car that runs low on the banking drives.
    class RoadMap
    {
    public:
        static constexpr float kZoneM = 400;
        static constexpr float kApartM = 16;                // the road's middle to the track's middle
        static constexpr float kNearM = 8;                  // the car to the road's middle
        static constexpr float kNearerM = 6;                // than to the track's middle: with kApartM at least 11 m from the track's middle
        static constexpr float kLineOffM = 50;              // the map's pit line and the place where the pit mode really changes
        static constexpr uint64_t kOnTrackMs = 1000;        // a pit entry comes after this long without a pit mode; leaving the session flaps faster
        struct Near
        {
            bool on = false;
            float road = -1, track = -1, to_line = -1;      // metres; -1: not close to that part of the road
        };
        void set(const Map &m);                             // not ok, or a map_fault: never on
        // Every read while driving. At a pit entry the car must be at the map's pit line; if not, the map is wrong: off from then on, and
        // true, once.
        bool wrong_at_entry(uint64_t ms, unsigned pit_mode, float x, float z);
        Near look(float x, float z) const;
        float length() const { return m_length; }           // metres before the line where the usable part starts; 0: none

    private:
        struct Piece { float ax, az, bx, bz, to_line; };    // to_line: of b, the end nearer to the line
        std::vector<Piece> m_road, m_track;
        float m_length = 0;
        float m_line_x = 0, m_line_z = 0;
        uint64_t m_no_mode_since = 0;                       // 0: in a pit mode, or not known
    };

    bool verify(const uint8_t *image, size_t image_size);
    Values read(const uint8_t *base);
    Road read_road(const uint8_t *base);
    Map read_map(const uint8_t *base);
    std::string read_paths(const uint8_t *base);        // for the log: every path of the track map, its nodes and both ends
    std::string text(const Road &r);
    std::string csv(const Map &m);                      // for the offline replay (tests/test_pit_signals.cpp)

    // The running game: false / not ok if it is another version, or after kMaxFaults unreadable addresses.
    constexpr int kMaxFaults = 5;
    bool live_ready();
    Values live();
    Road live_road();
    Map live_map();
    std::string live_paths();

    // Is the car on the way into the pits? (v1.1.6, v1.1.7) On from the turn onto the pit road, at any speed, with or without a request. Off at
    // the first of: the car stops in the box; it leaves the pit lane (mPitMode back to NONE); it is back on the main track. Passing the own pit
    // box does not end it (v1.1.9): who drives too far can still switch the repairs and then back up. Afterwards the exit road can't start it
    // again: the segments of the pit road count up, and only those before the pit line are the way in. The line's segment comes from the
    // track map (Road::steps) and is corrected at each pit entry.
    // by_map (v1.1.8): RoadMap says the car is on the pit road. On the main track's path that counts as the way in too.
    class PitRoad
    {
    public:
        static constexpr uint64_t kSettleMs = 300;          // a change counts once it has lasted this long
        static constexpr uint64_t kUnknownMs = 1000;        // no path for this long: start again
        static constexpr int kLineOff = 4;                  // the map's line and the real one: as good as the same
        // pit_mode: mPitMode. Not while paused. Without the path (another game version) only the pit line is left.
        bool update(uint64_t ms, const Values &v, unsigned pit_mode, bool by_map);
        bool early() const { return m_on; }                 // on because of the path, not only because of the pit line
        bool early_by_map() const { return m_on && m_from_map; }    // ... and it was the map that said so
        void set_line(int segment) { m_line = segment; }    // -1: not known, then nothing opens before the first pit entry
        void reset() { *this = PitRoad{}; }                 // another session, a restart

    private:
        enum class Place { unknown, track, way_in, way_out, spot, other };
        Place place(const Values &v, bool by_map) const;
        void start_again();                                 // keeps what was learned about this track

        Place m_place = Place::unknown;
        uint64_t m_since_ms = 0, m_known_ms = 0;
        unsigned m_mode = 99;
        bool m_armed = false, m_on = false, m_from_map = false;
        bool m_lane_seen = false;                           // DRIVING_INTO_PITS, and the path has been the pit lane's or a pit spot's
        bool m_left = false;                                // ... and is the main track's again
        int m_line = -1;                                    // the pit road's segment at the pit line
    };

    struct Moment
    {
        uint64_t ms = 0;
        unsigned pit_mode = 0, pit_schedule = 0;    // shared memory
        float lap_distance = 0, speed = 0;          // m, m/s
        float x = 0, z = 0;                         // the car's place in the world
    };

    class SignalLog
    {
    public:
        static constexpr uint64_t kEveryMs = 100;
        static constexpr uint64_t kLookBackMs = 60000;      // the summary only tells changes this close to the pit entry
        static constexpr int kMaxPerSignal = 300;           // a value that never settles is not written any more
        static constexpr size_t kMaxLines = 4000;           // per session

        bool due(uint64_t ms, unsigned pit_mode) const;     // is it time to read the game again?
        std::vector<std::string> update(const Moment &m, const Values &v);
        void reset();                                       // session over / box unticked

    private:
        struct Track
        {
            uint64_t changed_ms = 0;
            double changed_at = 0;                          // metres driven by then
            int from = 0, changes = 0;
            bool changed = false;
        };
        struct Stay                                         // on the pit lane's path, per copy
        {
            bool on = false, pit_mode_seen = false;
            uint64_t since_ms = 0;
            double since_at = 0;
            float lap_distance = 0;
        };
        std::string where(const Moment &m) const;
        void summary(const Moment &m, const Values &v, std::vector<std::string> *out) const;
        void line(std::vector<std::string> *out, std::string s);

        bool m_known = false;
        uint64_t m_ms = 0;
        unsigned m_mode = 0;
        double m_driven = 0;                                // metres, from the speed: the lap distance starts again at the line
        Values m_last;
        Track m_track[signal_count];
        Stay m_stay[2];
        size_t m_lines = 0;
    };
}
