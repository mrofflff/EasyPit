// Loads fuel model samples from tools/recording_to_csv output (tests and the preview tool).
#pragma once

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "fuel_model.h"

// The recorded races (tests/data) are not in the public copy: a test that needs one skips it with a note when it is missing.
inline bool recording_missing(const std::string &path)
{
    if (std::ifstream(path).good())
        return false;
    std::printf("  (skipped: %s is not here, the recorded races are not public)\n", path.substr(path.find_last_of("/\\") + 1).c_str());
    return true;
}

inline std::vector<pitmod::FuelModel::Sample> load_recording(const std::string &path)
{
    std::vector<pitmod::FuelModel::Sample> out;
    std::ifstream in(path);
    std::string line, cell;
    std::getline(in, line);
    std::map<std::string, size_t> col;
    {
        std::istringstream h(line);
        for (size_t i = 0; std::getline(h, cell, ','); ++i)
            col[cell] = i;
    }
    while (std::getline(in, line))
    {
        std::vector<double> v;
        std::istringstream r(line);
        while (std::getline(r, cell, ','))
            v.push_back(std::atof(cell.c_str()));
        auto f = [&](const char *k) { return static_cast<float>(v[col.at(k)]); };
        auto u = [&](const char *k) { return static_cast<uint32_t>(v[col.at(k)]); };
        pitmod::FuelModel::Sample s;
        s.ms = static_cast<uint64_t>(v[col.at("ms")]);
        s.playing = u("game") == 2;
        s.session = u("session");
        s.race_state = u("race");
        s.pit_mode = u("pit");
        s.flag = u("flag");
        s.yellow_state = static_cast<int>(f("yellow"));
        s.laps = u("laps");
        s.lap_dist = f("lap_dist");
        s.track_len = f("track_len");
        s.fuel = f("fuel");
        s.capacity = f("capacity");
        s.time_left = f("time_left");
        s.duration = f("duration");
        s.add_laps = static_cast<int>(f("add_laps"));
        s.laps_in_event = u("laps_in_event");
        s.leader_laps = u("leader_laps");
        s.leader_dist = f("leader_dist");
        s.leader_last_lap = f("leader_last");
        out.push_back(s);
    }
    return out;
}
