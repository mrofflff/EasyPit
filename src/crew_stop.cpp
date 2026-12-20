#include "crew_stop.h"

#include <algorithm>
#include <cmath>
#include <utility>

using pitmod::CrewStop;

namespace
{
    constexpr int kKind = 2, kTyres = 3, kQuestions = 24, kShare = 25, kBegin = 28, kDone = 29, kLift = 30, kTyreOn = 31, kCompound = 32, kOtherTyre = 33, kFuel = 36;
    constexpr uint32_t kBody = 1u << 8;   // the repairs without a wheel that were seen in a stop: #6 and #8, both done with one #37
    constexpr uint32_t kWheelRepairs = 0xFu << 4;   // #14 (suspension), per wheel: yes only in stops with damage (v0.48.0)
    // #24, #0, #4, #5 and #13: asked before every stop. #24 is the first one, so a #3 after it can't have been missed. #6 to #12 are not
    // asked when the pit setup has the body repairs off.
    constexpr uint32_t kAllQuestions = (1u << kQuestions) | (1u << 0) | (1u << 4) | (1u << 5) | (1u << 13);
}

// Questions about damage. Two kinds were seen in a stop and can be followed until they are done; the rest only says "not this time".
void CrewStop::answer(const Request &r)
{
    uint32_t wheel = r.wheel >= 0 && r.wheel < 4 ? 1u << r.wheel : 0;
    if (r.number == kQuestions)           // the first one of every stop, also if the crew never ended the last one
    {
        m_next_heard = 0;
        m_next_tyres = -1;
        m_next_asked = false;
        m_next_repairs = m_next_repaired = m_next_other = 0;
    }
    if (r.number >= 0 && r.number < 32)
        m_next_heard |= 1u << r.number;
    switch (r.number)
    {
    case kTyres:                          // right after it, only if tyres are changed
        m_next_tyres = r.answer;
        m_next_asked = true;
        m_next_repairs = m_next_repaired = m_next_other = 0;
        break;
    case 4: case 5: case 7: case 9: case 10: case 11: case 12: case 13:
        if (r.yes)
            m_next_other |= 1u << r.number;
        break;
    case 6: case 8: if (r.yes) m_next_repairs |= kBody; break;
    case 37: m_next_repaired |= kBody; break;
    case 14: if (r.yes) m_next_repairs |= wheel << 4; break;
    case 34: m_next_repaired |= wheel << 4; break;
    case 15: if (r.yes) m_next_repairs |= wheel; break;
    case 35: m_next_repaired |= wheel; break;
    default: break;
    }
}

float CrewStop::before(const Request &r)
{
    run_clock(r.ms, m_fuel_at != 0 ? 100 : 400);
    if (r.number == kFuel && m_running)
    {
        m_fuel_at = r.ms;
        // The count was ended, but the crew still fuels: it did not take it. The stop ends as before v0.37.0.
        if (m_crew_ends && m_clock > m_ended_at + kFlowMs)
        {
            m_crew_ends = false;
            m_count_failed = true;
        }
        if (m_pressed)
        {
            m_kept_out += std::max(r.value, 0.0f);
            return 0.0f;
        }
        m_added += r.value;
    }
    else if (r.number == kLift && m_running)
    {
        if (m_released)
            return 0.0f;
        // Only while it goes up: at the top the crew asks for the same height 40 times a second until its tyres, and that is no way up
        // (v0.35.0; before, the way down came out at its limit of 3 s in a car the crew had jacked up itself).
        if (m_work_from == 0 && m_on == 0 && m_compound == 0 && (r.value > m_crew_lift || (m_up_from == 0 && r.value >= m_crew_lift)))
        {
            m_up_from = m_up_from == 0 ? m_clock : m_up_from;
            m_up_to = m_clock;
        }
        m_jacked = true;
        const bool down = r.value < m_crew_lift;
#if PITMOD_DEV
        if (down && m_down_from == 0 && m_fitted_at != 0 && !m_pressed)
            m_down_from = m_clock;
#endif
        m_crew_lift = r.value;
        if ((ours() || holds()) && !never())
        {
            // The crew is as far as we are: not slower than it, its "stop done" comes next. When the crew finishes the stop itself
            // (count_ended), not before it alone would let the car go.
            if (down && m_ready_at != 0 && !m_held && (!finishing() || !too_soon()))
                m_lift = std::min(m_lift, r.value);
            return m_lift;                                  // ours: the crew's own jack comes later
        }
        m_lift = r.value;
    }
    else if (r.number == kDone && m_running && m_crew_ends && keep_back(r))
        m_crew_done_kept = true;                            // from now on the mod ends the stop at the usual time
    return r.value;
}

void CrewStop::run_clock(uint64_t now_ms, uint64_t longest)
{
    if (m_running)
    {
        // While fuel runs the crew asks something 40 times a second; before that there are gaps of up to 0.3 s. Anything longer
        // is a pause and counts as one step, so the tyres can only seem to take longer, never shorter.
        const uint64_t passed = now_ms - m_last_at;
        m_clock += passed <= longest ? passed : 25;
        m_last_at = now_ms;
    }
}

CrewStop::Extra CrewStop::after(const Request &r)
{
    Extra e;
    answer(r);
    if (r.number == kBegin)
    {
        const bool none = !m_next_asked && m_request_none && (m_next_heard & kAllQuestions) == kAllQuestions;
        const bool request_none = m_request_none;
        const int tyres = none ? 0 : m_next_tyres;
        const uint32_t repairs = m_next_repairs, repaired = m_next_repaired, other = m_next_other;
        Car car = std::move(m_car);
        const bool wait_go = m_wait_go;
        *this = CrewStop{};
        m_car = std::move(car);
        m_wait_go = wait_go;
        m_request_none = request_none;
        m_no_tyres = none;
        m_running = true;
        m_began_at = m_last_at = r.ms;
        m_tyres = tyres >= 0 && tyres <= 3 ? tyres : -1;
        m_repairs = repairs;
        m_repaired = repaired;
        m_other = other;
        return e;
    }
    if (!m_running)
        return e;
    // How the crew fits its tyres, also when the mod was first and it only does so for itself.
    if (r.number == kKind && r.wheel == 0)
        m_front_kind = r.answer;
    else if (r.number == kKind && r.wheel == 2)
        m_rear_kind = r.answer;
    else if (r.number == kShare && r.wheel == 0)
        m_front_share = r.share;
    else if (r.number == kShare && r.wheel == 1)
        m_front_right = r.share;
    else if (r.number == kShare && r.wheel == 2)
        m_rear_share = r.share;
    else if (r.number == kShare && r.wheel == 3 && r.share == m_rear_share && m_front_kind == m_rear_kind && (m_front_right == 0 || m_front_right == m_front_share))
    {
        e.share = {m_rear_kind, m_front_share, m_rear_share};
        e.learned = RearTyres::valid(e.share);
    }
    if (m_released)
        return e;           // from here on the questions are for the next stop
    // Asked again during the stop: counts for this one too.
    m_repairs |= m_next_repairs;
    m_repaired |= m_next_repaired;
    m_other |= m_next_other;
    if (r.number == kTyres && r.answer != m_tyres)
        m_tyres = r.answer >= 0 && r.answer <= 3 && m_tyres >= 0 ? m_tyres | r.answer : -1;

    const int wheel = r.wheel >= 0 && r.wheel < 4 ? 1 << r.wheel : 0;
    if (r.number == kCompound || r.number == kOtherTyre)
    {
        m_compound |= wheel;
        if (m_no_tyres)                                     // it does change tyres: no longer clear which
            m_tyres = -1;
    }
    else if (r.number == kTyreOn)
    {
        m_on |= wheel & m_compound;
        m_fitted_at = m_clock;
#if PITMOD_DEV
        m_down_from = 0;                                    // a tyre after a step down: the way down still to come
#endif
        if ((m_on & 0x3) == 0x3 && m_front_at == 0)
            m_front_at = m_clock;
    }
    else if (r.number == kDone)
    {
#if PITMOD_DEV
        // A clean stop of the crew alone: tyres, no press, every repair done, no other work, and the way down seen after the last tyre.
        if (!m_pressed && m_tyres > 0 && m_fitted_at != 0 && m_down_from >= m_fitted_at && repairs_done() &&
            (m_on & needed()) == needed())
        {
            m_measured.wait_s = static_cast<float>(m_down_from - m_fitted_at) / 1000.0f;
            m_measured.gap_s = static_cast<float>(m_clock - m_fitted_at) / 1000.0f;
            m_measured.tyres = m_tyres;
            m_has_measured = true;
        }
#endif
        m_crew_ended = m_pressed && !m_released && m_crew_ends;
        m_running = false;                                  // the crew ended it; after our own end we wait for the next #28
        return e;
    }

    all_done();
    // The crew fitted every tyre itself after a press: from now on the car comes down when the crew alone would let it (wait_for_go).
    if (m_wait_go && m_pressed && !m_released && !m_held && !ours() && m_fitted_at != 0 && m_ready_at != 0 && m_lift > 0 && !never())
        m_held = true;
    if (!m_pressed || (r.number != kFuel && !(r.number == kLift && (ours() || holds() || m_crew_ends))))
        return e;
    Extra w = work(r.ms);
    w.learned = e.learned;
    w.share = e.share;
    return w;
}

CrewStop::Extra CrewStop::tick(uint64_t now_ms)
{
    run_clock(now_ms, 250);                                 // the first call comes when the crew has been silent for 0.1 s
    all_done();
    if (!working())
        return {};
    return work(now_ms);
}

// All from the car's pit setup and the game's tyre times; the crew has not shown anything yet.
bool CrewStop::can_fit_all() const
{
    const float *s = m_car.setup;
    const auto ok = [](float t) { return std::isfinite(t) && t >= 1.0f && t <= kLongestTyreS; };
    return m_tyres == 3 && m_on == 0 && m_compound == 0 && m_other == 0 && ok(m_car.front_s) && ok(m_car.rear_s) &&
        RearTyres::valid({1, s[0], s[2]}) && RearTyres::valid({1, s[1], s[3]});
}

void CrewStop::front_fitted(bool ok, int compound)
{
    if (!ok)
    {
        if (m_work_from != 0)
            m_lift = 0;
        m_work_from = m_all_at = 0;                         // the crew starts after its count, as without the mod
        return;
    }
    m_front_ours = true;
    m_front_kind = compound;
    m_front_share = m_car.setup[0];
    m_front_right = m_car.setup[1];
    m_front_at = m_fitted_at = m_clock;
    m_on |= 0x3;
}

CrewStop::Extra CrewStop::work(uint64_t now_ms)
{
    Extra e;
    if (m_released)
        return e;
    const bool own = m_work_from != 0 && m_clock >= m_work_from + static_cast<uint64_t>(m_car.front_s * 1000.0f) + own_front_ms();
    const bool all = m_all_at != 0 && m_clock >= m_all_at && m_other == 0;
    if ((own || all) && m_on == 0 && m_compound == 0)
    {
        e.front_tyres = true;
        e.front_share = m_car.setup[0];
        e.front_right = m_car.setup[1];
        return e;
    }
    if (m_work_from != 0 && !never() && !tyres_done() && m_clock >= m_work_from && m_lift < kRaised)
    {
        const uint64_t passed = m_raised_at == 0 ? 0 : std::min<uint64_t>(now_ms - m_raised_at, 50);
        m_raised_at = now_ms;
        if (passed == 0)
            return e;
        m_lift = std::min(kRaised, m_lift + kRaisePerSecond * static_cast<float>(passed) / 1000.0f);
        e.lift = true;
        e.lift_to = m_lift;
        return e;
    }
    if (rear_due())
    {
        e.rear_tyres = true;
        e.rear_compound = m_front_kind;
        e.rear_share = rear_share();
        e.rear_right = rear_share(true);
        return e;
    }
    if (*holding() != '\0')
        return e;
    all_done();
    if (m_top == 0)
        m_top = m_lift;
    uint64_t go = go_at(m_ready_at);
    if (finishing())
    {
        if (m_clock < go + kCrewEndMs)
            return e;                                       // the crew lets the car down and asks for "stop done" itself
        if (m_late_from == 0)
            m_late_from = m_clock;                          // it did not: the mod ends the stop, the way down as long as usual
        go = m_late_from + static_cast<uint64_t>(down_s() * 1000.0f + 0.5f);
    }
    const float left = static_cast<float>(go > m_clock ? go - m_clock : 0) / 1000.0f;
    const float to = std::min(m_lift, m_top * std::min(1.0f, left / down_s()));
    if (to < m_lift)
    {
        m_lift = to;
        e.lift = true;
        e.lift_to = m_lift;
    }
    if (left > 0)
        return e;
    e.done = true;
    m_released = true;
    return e;
}

void CrewStop::all_done()
{
    if (m_running && m_pressed && m_ready_at == 0 && *holding() == '\0')
        m_ready_at = m_clock;
}

float CrewStop::down_s() const
{
    const bool seen = m_up_from != 0 && m_up_to >= m_up_from + 100 && m_clock >= m_up_to + 100;     // and not still going up
    return seen ? static_cast<float>(std::min<uint64_t>(m_up_to - m_up_from + 25, 3000)) / 1000.0f : m_car.jack;
}

uint64_t CrewStop::go_at(uint64_t ready) const
{
    const auto ms = [](float s) { return static_cast<uint64_t>(s * 1000.0f + 0.5f); };
    const bool up = m_lift > 0 || m_top > 0;
    const uint64_t fuel = up ? ready + ms(m_car.fuel_wait + down_s()) : m_pressed_at + kFuelOffMs;
    return std::max(fuel, m_fitted_at != 0 ? m_fitted_at + ms(m_car.wait + down_s()) : 0);
}

namespace
{
    // Measured with the driver's own crew (dev notes v0.18.8 to v0.18.17, crew notes), per kind of crew.
    struct Kind
    {
        float front, rear, v18;
        float s;
        const char *name;
    };
    constexpr Kind kKinds[] = {
        {6.2f, 6.5f, 3.0f, 1.0f, "GTE / modern GT"},      // BMW M8 GTE 0.32, Ferrari 296 GT3 1.0
        {6.2f, 6.5f, 0.0f, 0.2f, "LMDh"},                 // Porsche 963 0.2
        {8.2f, 8.9f, 4.0f, 0.6f, "GT1"},                  // Porsche 911 GT1 0.6, McLaren F1 GTR 0.12, Mercedes CLK LM 0.1
        {14.4f, 16.6f, 4.0f, 0.26f, "Group C"},           // Sauber Mercedes C9
    };

    const Kind *find_kind(float front, float rear, float v18)
    {
        for (const Kind &k : kKinds)
            if (CrewStop::is(front, k.front) && CrewStop::is(rear, k.rear) && CrewStop::is(v18, k.v18))
                return &k;
        return nullptr;
    }
}

float CrewStop::wait_s(float front, float rear, float v18, bool all)
{
    if (const Kind *k = find_kind(front, rear, v18))
        return k->s;
    if (all && is(v18, 3.0f))
        return kCartWaitS;
    if (all && is(v18, 4.0f))
        return kClassicWaitS;
    if (all && (is(v18, 3.5f) || is(v18, 2.0f) || is(v18, 8.0f)))
        return kLongWaitS;
    if (all && is(v18, 1.5f))
        return kWaitS;                      // Formula Ultimate: 0.25 s
    if (open_wheel(v18))
        return kOpenWaitS;                  // Formula V8 and IndyCar: 0.8 s
    return kUnknownWaitS;
}

const char *CrewStop::crew_kind(float front, float rear, float v18, bool all)
{
    if (const Kind *k = find_kind(front, rear, v18))
        return k->name;
    if (all && is(v18, 3.0f))
        return "CART";
    if (all && is(v18, 4.0f))
        return "Formula Classic";
    if (all && is(v18, 3.5f))
        return "Formula Classic Gen4 / HiTech";
    if (all && (is(v18, 2.0f) || is(v18, 8.0f)))
        return "older racer, all at once";
    if (all && is(v18, 1.5f))
        return "Formula Ultimate";
    if (open_wheel(v18))
        return "open wheel";
    return "unknown";
}

bool CrewStop::rear_due() const
{
    return m_tyres == 3 && (m_on & 0x3) == 0x3 && (m_on & 0xC) == 0 && (m_compound & 0xC) == 0 && !m_rear_failed && *rear_problem() == '\0' &&
        m_clock >= m_front_at + (m_all_at != 0 && m_front_ours ? 0 : static_cast<uint64_t>(m_car.rear_s * 1000.0f) + kRearExtraMs);
}

const char *CrewStop::rear_problem() const
{
    const auto ok = [](float s) { return std::isfinite(s) && s >= 1.0f && s <= kLongestTyreS; };
    if (!ok(m_car.front_s) || !ok(m_car.rear_s))
        return "the tyre times of this car are not known";
    const uint64_t front = static_cast<uint64_t>(m_car.front_s * 1000.0f);
    if (!m_front_ours && (m_front_at < front + kFrontFromMs || m_front_at > front + kFrontToMs))
        return "the front tyres did not come at the usual time";
    return rear_share() <= 0 || rear_share(true) <= 0 ? "the rear pressure for this car and tyre is not known yet" : "";
}

float CrewStop::rear_share(bool right) const
{
    const float *s = m_car.setup;
    const auto same = [](float a, float b) { return std::fabs(a - b) <= RearTyres::kSame; };
    const float front_right = m_front_right != 0 ? m_front_right : m_front_share;
    if (RearTyres::valid({m_front_kind, s[0], s[2]}) && RearTyres::valid({m_front_kind, s[1], s[3]}) && same(s[0], m_front_share) && same(s[1], front_right))
        return s[right ? 3 : 2];
    if (!same(front_right, m_front_share))
        return 0.0f;                                        // what was learned is for cars with the same left and right
    const RearShare *learned = RearTyres::find(m_car.rear, m_front_kind, m_front_share);
    return learned == nullptr ? 0.0f : learned->rear;
}

void CrewStop::rear_fitted(bool ok)
{
    m_rear_ours = ok;
    m_rear_failed = !ok;
    if (ok)
    {
        m_on |= 0xC;
        m_fitted_at = m_clock;
    }
}

bool CrewStop::too_soon() const
{
    return m_pressed && !m_released && m_ready_at != 0 && m_clock < go_at(m_ready_at);
}

bool CrewStop::keep_back(const Request &r) const
{
    if (m_running && r.number == kDone && (holds() || (m_crew_ends && !never() && too_soon())))
        return true;                                        // too soon: the mod asks for it itself when the crew alone would be done
    return m_running && (r.number == kTyreOn || r.number == kCompound || r.number == kOtherTyre) &&
        (r.wheel >= 2 ? m_rear_ours : r.wheel >= 0 && m_front_ours);
}

float CrewStop::left_s() const
{
    if (!m_running || !m_pressed || m_released || never() || !repairs_done())
        return -1;
    if (tyres_done())
    {
        const uint64_t go = go_at(m_ready_at != 0 ? m_ready_at : m_clock);
        return static_cast<float>(go > m_clock ? go - m_clock : 0) / 1000.0f;
    }
    if (m_tyres != 3 || ((m_on | m_compound) & 0xC) != 0)
        return -1;
    if (m_all_at != 0 && m_on == 0 && m_compound == 0)
        return static_cast<float>(m_all_at > m_clock ? m_all_at - m_clock : 0) / 1000.0f + m_car.wait + down_s();
    uint64_t end = m_all_at != 0 && m_front_ours ? 0 : static_cast<uint64_t>(m_car.rear_s * 1000.0f) + kRearExtraMs;
    if ((m_on & 0x3) == 0x3)
        end += m_front_at;
    else if (m_work_from != 0 && m_on == 0 && m_compound == 0)
        end += m_work_from + static_cast<uint64_t>(m_car.front_s * 1000.0f) + own_front_ms();
    else
        return -1;                                          // the crew does the front tyres: when they come is not known well enough
    return static_cast<float>(end > m_clock ? end - m_clock : 0) / 1000.0f + m_car.wait + down_s();
}

bool CrewStop::never() const
{
    const bool rear = !tyres_done() && (m_tyres == 2 || m_rear_failed || (m_front_at != 0 && *rear_problem() != '\0'));
    return m_tyres < 0 || m_other != 0 || rear;
}

bool CrewStop::can_press(uint64_t now_ms) const { return m_running && !m_pressed && flowing(now_ms) && now_ms >= m_began_at + kEarliestMs; }

bool CrewStop::repair_stop() const
{
    return m_running && (m_other != 0 || (m_repairs & kWheelRepairs) != 0);
}

bool CrewStop::fuel_done(uint64_t now_ms) const
{
    if (m_pressed)
        return true;
    if (m_fuel_at != 0)
        return !flowing(now_ms);
    // No fuel yet. Tyres that are all on came long after the fuel would have started (the crew waits ~1.2 s, tyres take seconds).
    return (m_tyres > 0 && tyres_done()) || now_ms >= m_began_at + kNoFuelMs;
}

void CrewStop::repair_tick(uint64_t now_ms, bool playing)
{
    if (!playing)
    {
        m_playing_since = 0;
        if (m_repair_from != 0 && now_ms > m_repair_last)
            m_repair_from += now_ms - m_repair_last;        // the counter stands still
        m_repair_last = now_ms;
        return;
    }
    m_repair_last = now_ms;
    m_playing_since = m_playing_since != 0 ? m_playing_since : now_ms;
    if (m_repair_from == 0 && m_running && !m_released && repair_stop() && tyres_done() && fuel_done(now_ms) && now_ms >= m_playing_since + kFlowMs)
        m_repair_from = now_ms;
}

float CrewStop::repair_s(uint64_t now_ms) const
{
    if (!repairing())
        return -1.0f;
    return static_cast<float>(now_ms > m_repair_from ? now_ms - m_repair_from : 0) / 1000.0f;
}

bool CrewStop::repair_pressed() const
{
    return repair_stop() && !m_released && (m_refused_ms != 0 || (m_pressed && m_repair_from != 0));
}

bool CrewStop::repair_message(uint64_t now_ms) const
{
    if (!repair_pressed())
        return false;
    if (m_repair_from == 0)
        return true;                                        // no counter yet
    const uint64_t from = std::max(m_repair_from, m_refused_ms != 0 ? m_refused_ms : m_press_ms);
    return now_ms < from + kRepairMessageMs;
}

const char *CrewStop::press(uint64_t now_ms)
{
    const char *why = press_now(now_ms);
    // v0.48.0: refused on a repair stop where no fuel comes any more: REPAIRING blinks. The stop goes on as before.
    if (*why != '\0' && repair_stop() && !m_released && (repairing() || (!m_pressed && fuel_done(now_ms))))
        m_refused_ms = now_ms != 0 ? now_ms : 1;
    return why;
}

const char *CrewStop::press_now(uint64_t now_ms)
{
    if (!m_running)
        return "the crew is not at work";
    if (m_pressed)
        return "already pressed in this stop";
    if (now_ms < m_began_at + kEarliestMs)
        return "the stop has only just begun";
    if (!flowing(now_ms))
        return "no fuel is going in";
    m_pressed = true;
    m_pressed_at = m_clock;
    m_press_ms = now_ms;
    if (can_fit_all() && !m_jacked)
        m_work_from = m_clock + kJackAfterMs;
    else if (can_fit_all() && m_car.together)
        m_all_at = static_cast<uint64_t>(m_car.rear_s * 1000.0f) + m_car.together_ms;
    return "";
}

const char *CrewStop::holding() const
{
    if (m_tyres < 0)
        return "not clear which tyres are changed";
    if (!tyres_done())
        return "tyres";
    if (m_other != 0)
        return "a repair the mod can't follow";
    return repairs_done() ? "" : "repairs";
}
