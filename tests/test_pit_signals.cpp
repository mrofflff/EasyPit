// Offline tests for src/pit_signals (v1.1.5 / v1.1.6): when the car is on the pit road (PitRoad), the log of test PL1, and the reader against a
// fake game image and the installed game file (read only). That the notes are right was seen in test PL1.

#include "pit_signals.h"

#include "game_files.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace pitmod::pit_signals;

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

    using Lines = std::vector<std::string>;
    const std::string *find(const Lines &lines, const char *part)
    {
        for (const std::string &l : lines)
            if (l.find(part) != std::string::npos)
                return &l;
        return nullptr;
    }
    Values on_track()
    {
        Values v;
        v.ok = true;
        v.v[a_valid] = v.v[a_main] = v.v[b_valid] = v.v[b_main] = 1;
        v.v[state] = 12;
        return v;
    }
    // Drives on at 50 m/s for n reads of 100 ms.
    void drive(SignalLog &log, Moment &m, const Values &v, int n, Lines *out)
    {
        for (int i = 0; i < n; ++i)
        {
            m.ms += 100;
            m.lap_distance += 5;
            for (std::string &l : log.update(m, v))
                out->push_back(std::move(l));
        }
    }

    void a_pit_entry()
    {
        SignalLog log;
        Moment m;
        m.ms = 1000;
        m.speed = 50;
        m.lap_distance = 4000;
        Values v = on_track();
        Lines l = log.update(m, v);
        CHECK(l.size() == 1 && find(l, "start at 4000 m, 180 km/h, NONE") && find(l, "game state 12"));
        l.clear();
        drive(log, m, v, 10, &l);
        CHECK(l.empty());                                   // nothing changes, nothing is written
        v.v[a_main] = 0, v.v[a_pit_lane] = 1, v.v[a_path] = 1;
        drive(log, m, v, 1, &l);                            // lap distance 4055
        CHECK(l.size() == 1 && find(l, "at 4055 m") && find(l, "A main track 1 -> 0, A pit lane 0 -> 1, A path 0 -> 1"));
        drive(log, m, v, 19, &l);
        v.v[b_main] = 0, v.v[b_pit_lane] = 1;
        drive(log, m, v, 20, &l);
        CHECK(l.size() == 2);
        l.clear();
        v.v[state] = 2;
        m.pit_mode = 1;
        drive(log, m, v, 1, &l);                            // 40 reads after the first change
        const std::string *s = find(l, "PIT ENTRY at 4255 m, 180 km/h, DRIVING_INTO_PITS");
        CHECK(s != nullptr);
        if (s != nullptr)
        {
            CHECK(s->find("A pit lane 0 -> 1 4.0 s / 200 m before") != std::string::npos);
            CHECK(s->find("B pit lane 0 -> 1 2.0 s / 100 m before") != std::string::npos);
            CHECK(s->find("game state 12 -> 2 0.0 s / 0 m before") != std::string::npos);
            CHECK(s->find("A pit lane") < s->find("B pit lane") && s->find("B pit lane") < s->find("game state"));
        }
        // Out again: no false alarm, a pit mode was seen.
        l.clear();
        drive(log, m, v, 5, &l);
        m.pit_mode = 0;
        drive(log, m, v, 5, &l);
        v = on_track();
        drive(log, m, v, 5, &l);
        CHECK(find(l, "WITHOUT") == nullptr);
        CHECK(find(l, "pit mode DRIVING_INTO_PITS -> ") != nullptr);
    }

    void past_the_entry()
    {
        SignalLog log;
        Moment m;
        m.speed = 50;
        Values v = on_track();
        Lines l;
        drive(log, m, v, 3, &l);
        v.v[b_pit_lane] = 1;
        drive(log, m, v, 10, &l);
        v.v[b_pit_lane] = 0;
        l.clear();
        drive(log, m, v, 1, &l);
        CHECK(find(l, "B pit lane was 1 for 1.0 s / 50 m WITHOUT a pit entry, from 20 m to 70 m") != nullptr);
        CHECK(find(l, "A pit lane was") == nullptr);
    }

    void timing_and_limits()
    {
        SignalLog log;
        Moment m;
        Values v = on_track(), bad;
        CHECK(log.update(m, bad).empty() && log.due(0, 0));     // not readable: nothing, and not counted
        m.ms = 5000;
        CHECK(log.update(m, v).size() == 1);
        CHECK(!log.due(5099, 0) && log.due(5100, 0) && log.due(5001, 1));
        v.v[a_path] = 7;
        m.ms = 5050;
        CHECK(log.update(m, v).empty());                        // too soon; the change is seen by the next read
        m.ms = 5100;
        CHECK(log.update(m, v).size() == 1);
        // An old change is not in the summary.
        m.ms += SignalLog::kLookBackMs + 1000;
        m.pit_mode = 1;
        Lines l = log.update(m, v);
        CHECK(find(l, "PIT ENTRY") && find(l, "earliest first: none"));
        // A value that never settles.
        log.reset();
        m.pit_mode = 0;
        size_t n = 0;
        for (int i = 0; i < 1000; ++i)
        {
            v.v[a_path] = i;
            m.ms += 100;
            n += log.update(m, v).size();
        }
        CHECK(n == 1 + static_cast<size_t>(SignalLog::kMaxPerSignal));
        // All of them: the session's limit.
        log.reset();
        n = 0;
        for (int i = 0; i < 60000; ++i)
        {
            m.pit_mode = static_cast<unsigned>(i % 2);
            m.ms += 100;
            n += log.update(m, v).size();
        }
        CHECK(n == SignalLog::kMaxLines);
        for (int s = 0; s < signal_count; ++s)
            CHECK(std::strlen(signal_name(s)) > 3);
    }

    template <class T>
    void put(std::vector<uint8_t> &b, size_t off, T v) { std::memcpy(b.data() + off, &v, sizeof(v)); }

    void fake_game(const pitmod::game_build::Addresses &a, size_t track)
    {
        pitmod::game_build::select(&a);
        std::vector<uint8_t> image(0x29A0000), car(0x6000), nodes(0x160 * 10);
        CHECK(!verify(image.data(), image.size()));
        CHECK(!read(image.data()).ok);                          // no car
        put(image, a.drivers + 0xF40, car.data());
        CHECK(!read(image.data()).ok);                          // its physics are not there yet
        put(car, 0x19B0, uint8_t{1});
        put(car, 0x2BA0, uint8_t{1});
        put(car, 0x2BA4, uint8_t{1});
        put(car, 0x2B90, 3);
        put(car, 0x2B98, 42);
        put(car, 0x2AA0, uint8_t{1});
        put(car, 0x2AA1, uint8_t{1});
        put(car, 0x2AA8, uint8_t{1});
        put(car, 0x2C24, 12);
        put(car, 0x12A0, 0x10u);
        put(car, 0x45E8, 0x5u);                                 // other bits
        const Values v = read(image.data());
        CHECK(v.ok && v.v[a_valid] == 1 && v.v[a_main] == 0 && v.v[a_pit_lane] == 1 && v.v[a_pit_spot] == 0 && v.v[a_path] == 3 && v.segment == 42);
        CHECK(v.v[b_valid] == 1 && v.v[b_main] == 1 && v.v[b_pit_lane] == 0 && v.v[b_node4c] == 1 && v.v[state] == 12);
        CHECK(v.v[in_pits] == 1 && v.v[too_fast] == 0 && v.v[limiter] == 0);
        put(car, 0x45E8, 0x2u);
        put(car, 0x254D, uint8_t{1});
        CHECK(read(image.data()).v[too_fast] == 1 && read(image.data()).v[limiter] == 1);

        // The track: nodes 3 to 7 are the pit road (id 1), 10 m apart, the line at 7.
        CHECK(!read_road(image.data()).ok);
        put(image, track + 0x114, 10);
        put(image, track + 0x120, nodes.data());
        for (size_t i = 0; i < 4; ++i)
            put(image, track + 0xAA8 + 4 * i, -1);
        CHECK(!read_road(image.data()).ok);                     // a track without pits
        put(image, track + 0xAB0, 7);
        for (int i = 0; i < 10; ++i)
        {
            const size_t at = 0x160 * static_cast<size_t>(i);
            put(nodes, at, 10.0f * static_cast<float>(i));
            put(nodes, at + 0x54, i >= 3 ? 1 : 0);
            put(nodes, at + 0x68, i);
            if (i > 0)
                put(nodes, at + 0x120, nodes.data() + at - 0x160);
        }
        Road r = read_road(image.data());
        CHECK(r.ok && r.line == 7 && r.steps == 4 && r.length == 40.0f && r.start_at[0] == 30.0f && r.line_at[0] == 70.0f);
        CHECK(text(r).find("40 m from its start (x 30, z 0) to the pit line node 7") != std::string::npos);
        CHECK(read_paths(image.data()) == "id 0: 3 (x 0 z 0 to x 20 z 0), id 1: 7 (x 30 z 0 to x 90 z 0)");
        const Map m = read_map(image.data());
        CHECK(m.ok && m.line == 7 && m.branch == 1 && m.nodes.size() == 10);
        CHECK(m.nodes[0].previous == -1 && m.nodes[5].previous == 4 && m.nodes[2].id == 0 && m.nodes[3].id == 1 && m.nodes[5].at[0] == 50.0f);
        CHECK(csv(m).find("# line 7 branch 1\nindex,id,previous,x,y,z\n0,0,-1,0.00,0.00,0.00\n") == 0);
        put(nodes, 0x160 * 3 + 0x54, 1);                        // a ring that never ends: at most every node once
        put(nodes, 0x160 * 3 + 0x120, nodes.data() + 0x160 * 5);
        r = read_road(image.data());
        CHECK(r.ok && r.steps == 10);
        put(image, track + 0xAB0, 12);                          // outside the map
        CHECK(!read_road(image.data()).ok && !read_map(image.data()).ok);
    }

    // ---- PitRoad (v1.1.6, v1.1.7). Segments as in test PL1 (Spielberg): turn-in 82 to 91, pit line 141, own box 157, out of the pit lane 209.
    enum At { track, lane_in, lane_boxes, lane_after, lane_exit, spot, other_spot, special };
    Values at(At a)
    {
        Values v;
        v.ok = true;
        v.v[a_valid] = 1;
        v.v[a_main] = a == track, v.v[a_pit_lane] = a >= lane_in && a <= lane_exit, v.v[a_pit_spot] = a == spot || a == other_spot;
        v.v[a_path] = a == track ? 1 : a == spot ? 3 : a == other_spot ? 4 : a == special ? 1001 : 2;
        v.segment = a == lane_in ? 91 : a == lane_boxes ? 150 : a == lane_after ? 159 : a == lane_exit ? 210 : a == track ? 60 : 1;
        return v;
    }
    struct Drive
    {
        PitRoad road;
        uint64_t ms = 1000;
        explicit Drive(int line = 141) { road.set_line(line); }
        bool operator()(const Values &v, unsigned mode, unsigned for_ms)       // every 20 ms; what it says at the end
        {
            bool on = false;
            for (unsigned t = 0; t < for_ms; t += 20)
                on = road.update(ms += 20, v, mode, false);
            return on;
        }
        bool operator()(At a, unsigned mode, unsigned for_ms) { return (*this)(at(a), mode, for_ms); }
    };

    void road_with_a_stop()
    {
        Drive d;
        CHECK(!d(track, 0, 5000));                          // also past the entry, on the track
        CHECK(!d(lane_in, 0, 300) && d(lane_in, 0, 20) && d.road.early());     // onto the pit road: on after 0.3 s
        CHECK(d(lane_in, 0, 8000) && d(lane_boxes, 1, 4000));
        CHECK(d(spot, 1, 700) && d(lane_boxes, 1, 2000) && d(spot, 1, 700));   // the flicker never closes it
        CHECK(!d(spot, 2, 20) && !d(spot, 2, 20000));       // the car stops
        CHECK(!d(spot, 3, 3000) && !d(lane_after, 3, 15000) && !d(lane_exit, 0, 25000));  // the exit road: not again
        CHECK(!d(track, 0, 60000) && d(lane_in, 0, 400));   // the next lap
    }

    void road_drive_through()
    {
        // Fast, before any stop: PL1's flicker at 197 km/h. Past the box it stays, to the end of the pit lane.
        Drive d;
        d(track, 0, 1000);
        CHECK(d(lane_in, 0, 1000) && d(lane_boxes, 1, 1000));
        CHECK(d(spot, 1, 220) && d(lane_boxes, 1, 120) && d(spot, 1, 120) && d(lane_after, 1, 20000));
        CHECK(!d(lane_exit, 0, 20) && !d(lane_exit, 0, 11000) && !d(track, 0, 5000));
        CHECK(d(lane_in, 0, 400));                          // the next lap

        // Past the boxes without touching a pit spot's path: the same.
        Drive e;
        e(track, 0, 1000);
        CHECK(e(lane_in, 0, 1000) && e(lane_boxes, 1, 5000) && e(lane_after, 1, 3000));
        CHECK(!e(lane_exit, 0, 20) && !e(lane_exit, 0, 11000));

        // The same after a stop earlier in the session.
        Drive f;
        f(track, 0, 1000), f(lane_in, 0, 1000), f(spot, 1, 500), f(spot, 2, 5000), f(spot, 3, 1000), f(lane_after, 3, 5000), f(lane_exit, 0, 5000), f(track, 0, 5000);
        CHECK(f(lane_in, 0, 1000) && f(other_spot, 1, 200) && f(spot, 1, 500) && f(lane_after, 1, 20000) && !f(lane_exit, 0, 20));
    }

    // Too far, and back to the box in reverse (v1.1.9): it never goes away before the car stops in the box.
    void road_back_to_the_box()
    {
        Drive d;
        d(track, 0, 1000), d(lane_in, 0, 1000), d(lane_boxes, 1, 1000);
        const auto stays = [&d](At a, unsigned for_ms) {
            for (unsigned t = 0; t < for_ms; t += 20)
                CHECK(d(a, 1, 20));
        };
        stays(spot, 500), stays(lane_after, 10000);         // too far, and standing there
        stays(spot, 500), stays(lane_boxes, 3000);          // back, and too far back
        stays(lane_in, 1000), stays(lane_after, 1000), stays(spot, 500);
        CHECK(!d(spot, 2, 20) && !d(spot, 2, 1000) && !d(spot, 3, 1000));      // the car stops in the box
        CHECK(!d(lane_after, 3, 3000) && !d(lane_exit, 0, 5000));
    }

    // Still DRIVING_INTO_PITS, but back on the main track: the last fallback.
    void road_back_on_track()
    {
        Drive d;
        d(track, 0, 1000), d(lane_in, 0, 1000);
        CHECK(d(lane_after, 1, 1000) && d(track, 1, 200) && d(lane_after, 1, 200));     // over the edge only
        CHECK(d(track, 1, 300) && !d(track, 1, 20) && !d(track, 1, 5000) && !d(track, 0, 1000));
        CHECK(d(lane_in, 0, 400));                          // the next lap
        // A track whose path never leaves the main track: the pit line opens it and nothing but the pit mode closes it.
        Drive e;
        CHECK(!e(track, 0, 1000) && e(track, 1, 20000) && !e(track, 0, 20));
    }

    // Where the exit road joins the track: over its edge and back never opens it, whatever the time since the pit lane.
    void road_exit_merge()
    {
        Drive d;
        d(track, 0, 1000), d(lane_in, 0, 1000), d(lane_boxes, 1, 3000), d(lane_exit, 0, 8000);
        for (int i = 0; i < 5; ++i)
            CHECK(!d(track, 0, 1000) && !d(lane_exit, 0, 1000));
        CHECK(!d(track, 0, 60000) && !d(lane_exit, 0, 5000));
    }

    void road_flicker()
    {
        Drive d;
        d(track, 0, 1000);
        for (int i = 0; i < 10; ++i)
            CHECK(!d(lane_in, 0, 200) && !d(track, 0, 200));    // over the edge of the pit road only
        CHECK(d(lane_in, 0, 400));
        for (int i = 0; i < 10; ++i)
            CHECK(d(track, 0, 200) && d(lane_in, 0, 200));
        CHECK(d(special, 0, 2000) && d(lane_in, 0, 400));
    }

    void road_never()
    {
        Drive d;
        CHECK(!d(lane_in, 0, 5000));                        // starts on the way in: it has not turned into it
        CHECK(!d(spot, 4, 5000) && !d(lane_boxes, 5, 5000) && !d(lane_exit, 0, 5000));    // out of the garage
        d(track, 0, 1000);
        CHECK(!d(spot, 0, 5000));                           // put into a pit spot
        Drive u;                                            // the path can't be read: only the pit lane is left
        CHECK(!u(Values{}, 0, 5000) && u(Values{}, 1, 5000) && !u.road.early() && !u(Values{}, 0, 20));
    }

    // An oval: the track may be another path than "main", or the exit road may not end before the next entry.
    void road_other_tracks()
    {
        Drive d;
        CHECK(!d(special, 0, 5000) && d(lane_in, 0, 400));
        Drive e;
        e(lane_exit, 3, 5000);
        CHECK(!e(lane_exit, 0, 5000) && e(lane_in, 0, 400));
        // The line is not in the track map: nothing before the first entry, which teaches it.
        Drive f(-1);
        f(track, 0, 1000);
        CHECK(!f(lane_in, 0, 5000));
        Values line = at(lane_in);
        line.segment = 141;
        CHECK(f(line, 1, 20) && !f.road.early() && f(line, 1, 1000) && f(lane_boxes, 1, 1000) && !f(lane_exit, 0, 5000));
        CHECK(!f(track, 0, 5000) && !f(lane_exit, 0, 1000) && !f(track, 0, 1000) && f(lane_in, 0, 400));
        // The map's line is wrong (too far on): corrected at the first entry.
        Drive g(300);
        g(track, 0, 1000), g(lane_in, 0, 1000), g(line, 1, 1000), g(lane_exit, 0, 5000), g(track, 0, 1000);
        CHECK(!g(lane_exit, 0, 5000));
    }

    void road_unknown()
    {
        Drive d;
        d(track, 0, 1000), d(lane_in, 0, 1000);
        Values bad = at(lane_in);
        bad.v[a_valid] = 0;
        CHECK(d(Values{}, 0, 500) && d(lane_in, 0, 100) && d(bad, 0, 500) && d(lane_in, 0, 100));    // a short gap
        CHECK(!d(Values{}, 0, 1200) && !d(lane_in, 0, 2000));
        d(track, 0, 1000), d(lane_in, 0, 1000);
        d.ms += 60000;                                      // a pause on the pit road
        CHECK(d(lane_in, 0, 20));
        d(spot, 1, 200);
        d.ms += 60000;                                      // a pause next to the box
        CHECK(d(lane_boxes, 1, 1000) && d(Values{}, 1, 3000) && d(lane_after, 1, 1000));    // past the box, also without the path: stays
        d.road.reset();                                     // a restart
        CHECK(!d(lane_in, 0, 1000));
    }

    // ---- RoadMap (v1.1.8). A made-up oval straight in the shape of Fontana's map: the track along x at z 0 (23 m wide), the pit road 9 m beside
    // it from x 200, turning away between x 1500 and 1600 to 30 m, the line at x 1800.
    float road_z(float x) { return x < 1500 ? 9.0f : x < 1600 ? 9.0f + (x - 1500) * 0.21f : 30.0f; }
    Map oval()
    {
        Map m;
        for (int x = 0; x <= 2500; x += 10)
            m.nodes.push_back({0, static_cast<int>(m.nodes.size()) - 1, {static_cast<float>(x), 0, 0}});
        for (int x = 200; x <= 2200; x += 10)
        {
            if (x == 1800)
                m.line = static_cast<int>(m.nodes.size());
            m.nodes.push_back({1, x == 200 ? -1 : static_cast<int>(m.nodes.size()) - 1, {static_cast<float>(x), 0, road_z(static_cast<float>(x))}});
        }
        m.nodes.push_back({2, -1, {1900, 0, 34}});              // a pit spot: not the track
        m.branch = 1;
        m.ok = true;
        return m;
    }

    // A track that was not set up well (v1.1.9): the map is not used.
    void map_faults()
    {
        const auto fault = [](const Map &m) {
            RoadMap r;
            r.set(m);
            const char *f = map_fault(m);
            CHECK(f == nullptr || (r.length() == 0 && !r.look(1700, 30).on));
            return std::string(f != nullptr ? f : "");
        };
        const size_t line = static_cast<size_t>(oval().line);
        CHECK(fault(oval()).empty());
        CHECK(fault({}) == "it can't be read");
        Map m = oval();
        m.branch = 0;
        CHECK(fault(m) == "the pit line is not on a pit road");
        m = oval();
        m.line = 5;                                             // on the main track
        CHECK(fault(m) == "the pit line is not on a pit road");
        m = oval();
        m.nodes[line].previous = -1;
        CHECK(fault(m) == "no pit road leads to the pit line");
        m = oval();
        m.nodes[line - 100].previous = static_cast<int>(line) - 95;
        CHECK(fault(m) == "the pit road never ends");
        m = oval();
        for (size_t i = 0; i <= 40; ++i)                        // a pit lane that is a loop is fine
            m.nodes[line - 40 + i].at[2] += 200.0f * (1 - static_cast<float>(i) / 40);
        m.nodes[line - 40].previous = static_cast<int>(line);
        CHECK(fault(m).empty());
        m = oval();
        m.nodes[line - 20].at[2] += 500;
        CHECK(fault(m) == "the pit road has a gap");
        m = oval();
        for (size_t i = line - 160; i <= line; ++i)
            m.nodes[i].at[0] *= 9;
        CHECK(fault(m) == "the pit road is far too long");
        m = oval();
        for (Node &n : m.nodes)
            n.id = n.id == 0 ? 7 : n.id;
        CHECK(fault(m) == "it has no main track");

        // The pit line somewhere else than on the map: seen at the first entry.
        RoadMap r;
        r.set(oval());
        CHECK(!r.wrong_at_entry(1000, 0, 1500, 9) && !r.wrong_at_entry(5000, 0, 1790, 30) && !r.wrong_at_entry(5020, 1, 1810, 30) && r.length() > 0);
        CHECK(!r.wrong_at_entry(9000, 3, 2000, 30) && !r.wrong_at_entry(9020, 1, 2000, 30));         // not from the track
        CHECK(!r.wrong_at_entry(9040, 0, 2300, 30) && !r.wrong_at_entry(9060, 1, 2300, 30) && r.length() > 0);     // the end of a session flaps
        CHECK(!r.wrong_at_entry(9080, 0, 1600, 30) && r.wrong_at_entry(12000, 1, 1700, 30) && r.length() == 0 && !r.look(1700, 30).on);
        CHECK(!r.wrong_at_entry(12020, 0, 0, 0) && !r.wrong_at_entry(20000, 1, 0, 0));               // told once
    }

    void map_near()
    {
        RoadMap r;
        CHECK(!r.look(1700, 30).on && r.length() == 0);
        r.set(oval());
        CHECK(r.length() > 260 && r.length() < 263);                               // from x 1540, where it is 17.4 m from the track
        const RoadMap::Near n = r.look(1700, 28);
        CHECK(n.on && n.to_line == 100 && n.road == 2 && n.track == 28);
        CHECK(!r.look(500, 9).on && !r.look(1450, 9).on);       // next to the track, 1300 and 350 m before the line
        CHECK(!r.look(1700, 45).on);                            // too far on the other side
        CHECK(!r.look(1900, 30).on);                            // past the line
        for (float z = -12; z <= 11; z += 0.5f)                 // the whole width of the track, also the lowest lane
            for (float x = 0; x <= 2500; x += 5)
                CHECK(!r.look(x, z).on);
        Map bad = oval();
        bad.nodes[static_cast<size_t>(bad.line)].previous = 99999;
        r.set(bad);
        CHECK(r.length() == 0);
        bad = oval();
        bad.line = 99999;
        r.set(bad);
        CHECK(r.length() == 0);
        map_faults();
        r.set({});
        CHECK(!r.look(1700, 30).on);
    }

    // The game's path stays on the main track until the line, as at Fontana.
    void map_opens()
    {
        RoadMap r;
        r.set(oval());
        PitRoad road;
        road.set_line(141);
        uint64_t ms = 1000;
        const auto drive = [&](float from, float to, float (*z)(float), float speed, float *opened) {
            bool on = false;
            *opened = -1;
            for (float x = from; x < to; x += speed * 0.02f)
            {
                on = road.update(ms += 20, at(track), 0, r.look(x, z(x)).on);
                if (on && *opened < 0)
                    *opened = x;
            }
            return on;
        };
        float opened = 0;
        CHECK(!drive(0, 2500, [](float) { return 0.0f; }, 60, &opened) && opened < 0);
        CHECK(!drive(0, 2500, [](float) { return 10.5f; }, 60, &opened) && opened < 0);     // low all the way
        CHECK(drive(0, 1800, road_z, 40, &opened) && opened > 1540 && opened < 1600 && road.early() && road.early_by_map());
        Values line = at(lane_in);
        line.segment = 141;
        CHECK(road.update(ms += 20, line, 1, true) && road.early());            // the path takes over at the line
        for (int i = 0; i < 100; ++i)
            road.update(ms += 20, at(lane_exit), 0, false);
        CHECK(!road.update(ms += 20, at(lane_exit), 0, true));                  // the exit road's path: the map can't open it
        // Onto the pit road and back to the track: goes again, and the next lap opens it again.
        CHECK(drive(0, 1700, road_z, 40, &opened));
        CHECK(!drive(1700, 2500, [](float) { return 0.0f; }, 40, &opened));
        CHECK(drive(0, 1800, road_z, 40, &opened));
        // The path first (every other track): not called "by map".
        PitRoad p;
        p.set_line(141);
        for (int i = 0; i < 100; ++i)
            p.update(ms += 20, at(track), 0, false);
        for (int i = 0; i < 100; ++i)
            p.update(ms += 20, at(lane_in), 0, true);
        CHECK(p.early() && !p.early_by_map());
    }

    // test_pit_signals --replay <map.csv> <drive.csv>: a drive (ms,game,pit,sched,speed,x,y,z,lap,...) on a track map (written by the dev build).
    // The path isn't recorded, so it is taken as "main track" until the line: the map alone has to do it.
    int replay(const char *map_file, const char *drive_file)
    {
        Map m;
        std::ifstream in(map_file), rec(drive_file);
        std::string l;
        if (!std::getline(in, l) || std::sscanf(l.c_str(), "# line %d branch %d", &m.line, &m.branch) != 2)
            return 2;
        std::getline(in, l);
        while (std::getline(in, l))
        {
            Node n;
            int index = 0;
            if (std::sscanf(l.c_str(), "%d,%d,%d,%f,%f,%f", &index, &n.id, &n.previous, &n.at[0], &n.at[1], &n.at[2]) == 6)
                m.nodes.push_back(n);
        }
        m.ok = true;
        RoadMap r;
        r.set(m);
        std::printf("%s: usable from %.0f m before the line\n", drive_file, r.length());
        PitRoad road;
        road.set_line(141);
        bool was = false;
        unsigned mode_was = 99;
        std::getline(rec, l);
        while (std::getline(rec, l))
        {
            unsigned long long ms = 0;
            unsigned game = 0, mode = 0, schedule = 0;
            float speed = 0, x = 0, y = 0, z = 0, lap = 0;
            if (std::sscanf(l.c_str(), "%llu,%u,%u,%u,%f,%f,%f,%f,%f", &ms, &game, &mode, &schedule, &speed, &x, &y, &z, &lap) != 9 || game != 2)
                continue;
            Values v = at(mode == 0 ? track : lane_in);
            v.segment = 141;
            const RoadMap::Near n = r.look(x, z);
            const bool on = road.update(ms, v, mode, n.on);
            if (on != was)
                std::printf("  %7.1f s  %6.0f m  %s%s, %.0f m before the line (road %.1f, track %.1f)\n", static_cast<double>(ms) / 1000, lap, on ? "OPEN" : "CLOSE", on && road.early_by_map() ? " by map" : "", n.to_line, n.road, n.track);
            if (mode != mode_was)
                std::printf("  %7.1f s  %6.0f m  pit mode %u\n", static_cast<double>(ms) / 1000, lap, mode);
            was = on;
            mode_was = mode;
        }
        return 0;
    }

    // Lays out the installed exe as Windows would and checks the code bytes in it.
    void game_file()
    {
        int seen = 0;
        for (const test_game_files::GameFile &f : test_game_files::game_files())
        {
            if (f.addresses == nullptr)
                continue;
            std::ifstream in(f.path.c_str(), std::ios::binary);
            const std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(file.data() + reinterpret_cast<const IMAGE_DOS_HEADER *>(file.data())->e_lfanew);
            std::vector<uint8_t> image(nt->OptionalHeader.SizeOfImage);
            const IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
            for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
                std::memcpy(image.data() + s[i].VirtualAddress, file.data() + s[i].PointerToRawData, (std::min)(s[i].SizeOfRawData, s[i].Misc.VirtualSize));
            pitmod::game_build::select(f.addresses);
            const bool old = std::string(f.addresses->build) == "1.7.0.25", first = std::string(f.addresses->build) == "1.7.1.0", mine = old || first || std::string(f.addresses->build) == "1.7.1.1";
            CHECK(verify(image.data(), image.size()) == mine);
            if (mine)
            {
                ++seen;
                image[old ? 0x102C31E : first ? 0x102E30E : 0x102E32E] ^= 1;
                CHECK(!verify(image.data(), image.size()));     // one other byte: off
            }
        }
        std::printf("  %d game file(s) of 1.7.0.25, 1.7.1.0 and 1.7.1.1 checked\n", seen);
    }
}

int main(int argc, char **argv)
{
    if (argc == 4 && std::strcmp(argv[1], "--replay") == 0)
        return replay(argv[2], argv[3]);
    a_pit_entry();
    past_the_entry();
    timing_and_limits();
    road_with_a_stop();
    road_drive_through();
    road_back_to_the_box();
    road_back_on_track();
    road_exit_merge();
    road_flicker();
    road_never();
    road_other_tracks();
    road_unknown();
    map_near();
    map_opens();
    fake_game(pitmod::game_build::k17025, 0x27C0A40);
    fake_game(pitmod::game_build::k1710, 0x27C2A40);
    fake_game(pitmod::game_build::k1711, 0x27C2A40);
    game_file();
    std::printf("pit_signals: %d of %d checks passed\n", g_checks - g_failed, g_checks);
    return g_failed == 0 ? 0 : 1;
}
