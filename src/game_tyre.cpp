#include "game_tyre.h"

#include "build_guard.h"
#include "game_build.h"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <cwchar>

namespace
{
    using namespace pitmod;
    using namespace pitmod::game_tyre;

    // Where the functions are in this game build (game_build.h; dev notes, Steps 5 and 6, and "Port to 1.7.0.24"). The pit request is
    // looked up the way the game does it (its step function and 0xA7B50 in 1.6.9.96): drivers +0xF40 -> the player's car, whose id is at
    // +0x15E0; strategies +0x2B80 = number of the one in use; entry function (drivers, car id, strategy), the pit request at entry +0x108.
    const game_build::Addresses &A() { return game_build::current(); }
    constexpr size_t kEntryRequest = 0x108, kReqFuel = 0x1C, kReqChange = 0x40, kReqTyre = 0x42;

    // Saved pit setups (dev notes, 2026-12-12): profile = [profiles_fn() + 0x968], the list at profile + saved_list (+0x16E50 in 1.6.9.96).
    constexpr size_t kProfile = 0x968;
    constexpr size_t kListStride = 0, kListFirst = 0x20, kListCount = 0x48;            // list
    constexpr size_t kBlockData = 8, kBlockNext = 0x18, kBlockCount = 0x2C;            // its blocks
    constexpr size_t kSetupName = 0x10, kSetupData = 0x18;                             // a setup; the name is UTF-16, the rest ends at +0x4A
    // Unused bytes between the values (from the copy functions 0x6D7960 and 0x120690): the game does not copy them, so they can
    // hold anything.
    bool is_filler(size_t i) { return i == 0x1A - kSetupData || i == 0x1B - kSetupData || i == 0x2F - kSetupData; }

    // Pit menu object.
    constexpr size_t kMgrTyreItem = 0x48;   // -> ChangeTires item
    constexpr size_t kMgrFuelItem = 0x58;   // -> RefuelCar item
    constexpr size_t kMgrFuelText = 0x60;   // -> RefuelCarDesc item, which the fuel function also updates
    constexpr size_t kItemName = 0x30;      // -> "ChangeTires"
    constexpr size_t kItemValue = 0x18C;

    template <class T>
    T at(const void *p, size_t off)
    {
        T v;
        std::memcpy(&v, static_cast<const uint8_t *>(p) + off, sizeof(v));
        return v;
    }

    enum class Look { ok, not_ready, wrong_object, fault };

    // A fault is also told to the build guard, which switches that feature off (build_guard.h).
    int filter(unsigned long code, build_guard::Feature f = build_guard::Feature::tyre_set)
    {
        if (code != EXCEPTION_ACCESS_VIOLATION)
            return EXCEPTION_CONTINUE_SEARCH;
        build_guard::fault(f);
        return EXCEPTION_EXECUTE_HANDLER;
    }

    // __try needs functions without C++ objects that have destructors.
    Look look(void *manager, int *value)
    {
        __try
        {
            const auto *item = at<const uint8_t *>(manager, kMgrTyreItem);
            if (item == nullptr)
                return Look::not_ready;
            const char *name = at<const char *>(item, kItemName);
            if (name == nullptr || std::memcmp(name, "ChangeTires", 12) != 0)
                return Look::wrong_object;
            *value = at<int>(item, kItemValue);
            if (*value < 0 || *value > 8)
                return Look::wrong_object;
            return Look::ok;
        }
        __except (filter(GetExceptionCode()))
        {
            return Look::fault;
        }
    }

    Look look_fuel(void *manager, int *value)
    {
        __try
        {
            const auto *item = at<const uint8_t *>(manager, kMgrFuelItem);
            const auto *text = at<const uint8_t *>(manager, kMgrFuelText);
            if (item == nullptr || text == nullptr)
                return Look::not_ready;
            const char *name = at<const char *>(item, kItemName), *text_name = at<const char *>(text, kItemName);
            if (name == nullptr || text_name == nullptr || std::memcmp(name, "RefuelCar", 10) != 0 || std::memcmp(text_name, "RefuelCarDesc", 14) != 0)
                return Look::wrong_object;
            *value = at<int>(item, kItemValue);
            return *value < 0 || *value > 2000 ? Look::wrong_object : Look::ok;
        }
        __except (filter(GetExceptionCode()))
        {
            return Look::fault;
        }
    }

    bool call_fuel_request(const Functions &fn, float *litres)
    {
        __try
        {
            *litres = fn.fuel_request();
            return true;
        }
        __except (filter(GetExceptionCode()))
        {
            return false;
        }
    }

    bool call_fuel_step(const Functions &fn, void *manager, int step)
    {
        __try
        {
            fn.fuel_step(manager, step);
            return true;
        }
        __except (filter(GetExceptionCode()))
        {
            return false;
        }
    }

    bool call_mask(const Functions &fn, uint32_t *mask)
    {
        __try
        {
            *mask = fn.mask(0, 0);
            return true;
        }
        __except (filter(GetExceptionCode()))
        {
            return false;
        }
    }

    bool call_request(const Functions &fn, int *tyre)
    {
        __try
        {
            *tyre = fn.request();
            return true;
        }
        __except (filter(GetExceptionCode()))
        {
            return false;
        }
    }

    bool call_step(const Functions &fn, void *manager, int step)
    {
        __try
        {
            fn.step(manager, step);
            return true;
        }
        __except (filter(GetExceptionCode()))
        {
            return false;
        }
    }

    bool call_saved(const Functions &fn, SavedList *list)
    {
        __try
        {
            return fn.saved(list) && list->count >= 0 && list->count <= SavedList::kMax;
        }
        __except (filter(GetExceptionCode(), build_guard::Feature::saved_setups))
        {
            return false;
        }
    }

    bool call_remove_saved(const Functions &fn, const wchar_t *name)
    {
        __try
        {
            return fn.remove_saved(name);
        }
        __except (filter(GetExceptionCode(), build_guard::Feature::saved_setups))
        {
            return false;
        }
    }

    bool call_restore_saved(const Functions &fn, const wchar_t *name, const uint8_t *data)
    {
        __try
        {
            return fn.restore_saved(name, data);
        }
        __except (filter(GetExceptionCode(), build_guard::Feature::saved_setups))
        {
            return false;
        }
    }

    void to_ascii(const wchar_t *from, char *to)   // both SavedList::kNameMax long
    {
        size_t k = 0;
        for (; from[k] != 0; ++k)
            to[k] = from[k] < 0x80 ? static_cast<char>(from[k]) : '?';
        to[k] = '\0';
    }

    int find(const SavedList &list, const wchar_t *name)
    {
        for (int i = 0; i < list.count; ++i)
            if (std::wcscmp(list.names[i], name) == 0)
                return i;
        return -1;
    }

    // How many setups of `a` have other contents in `b`; `first` is one of them. The order may differ: the game moves a setup it
    // saves again to the end.
    int changed(const SavedList &a, const SavedList &b, int *first)
    {
        int n = 0;
        for (int i = 0; i < a.count; ++i)
        {
            const int j = find(b, a.names[i]);
            if (j >= 0 && std::memcmp(a.data[i], b.data[j], SavedList::kDataSize) != 0 && n++ == 0)
                *first = i;
        }
        return n;
    }

    bool same_names(const SavedList &a, const SavedList &b)
    {
        if (a.count != b.count)
            return false;
        for (int i = 0; i < a.count; ++i)
            if (find(b, a.names[i]) < 0 || find(a, b.names[i]) < 0)
                return false;
        return true;
    }

    // The one setup that is in `after` but not in `before`; -1 if that is not exactly what changed.
    int added(const SavedList &before, const SavedList &after)
    {
        if (after.count != before.count + 1)
            return -1;
        for (int i = 0; i < before.count; ++i)
            if (find(after, before.names[i]) < 0)
                return -1;
        int found = -1;
        for (int i = 0; i < after.count; ++i)
            if (find(before, after.names[i]) < 0)
            {
                if (found >= 0)
                    return -1;
                found = i;
            }
        return found;
    }

    uint8_t *g_base = nullptr;

    uint8_t *profile()
    {
        auto *profiles = static_cast<uint8_t *>(reinterpret_cast<void *(*)()>(g_base + A().profiles_fn)());
        return profiles == nullptr ? nullptr : at<uint8_t *>(profiles, kProfile);
    }

    // Reads the list; where[]: the setups in the game's memory.
    bool walk_saved(const uint8_t *p, SavedList *list, uint8_t *(&where)[SavedList::kMax])
    {
        if (p == nullptr)
            return false;
        p += A().saved_list;
        const uint32_t stride = at<uint32_t>(p, kListStride), count = at<uint32_t>(p, kListCount);
        if (count > SavedList::kMax || stride < kSetupData + SavedList::kDataSize || stride > 0x200)
            return false;
        uint32_t n = 0;
        for (const uint8_t *block = count == 0 ? nullptr : at<const uint8_t *>(p, kListFirst); block != nullptr && n < count; block = at<const uint8_t *>(block, kBlockNext))
        {
            const uint32_t in_block = at<uint32_t>(block, kBlockCount);
            auto *data = at<uint8_t *>(block, kBlockData);
            for (uint32_t i = 0; i < in_block; ++i, ++n)
            {
                if (n >= count)
                    return false;
                uint8_t *setup = data + static_cast<size_t>(stride) * i;
                where[n] = setup;
                const auto *name = at<const wchar_t *>(setup, kSetupName);
                for (size_t k = 0; k < SavedList::kDataSize; ++k)
                    list->data[n][k] = is_filler(k) ? 0 : setup[kSetupData + k];
                size_t k = 0;
                for (; name != nullptr && name[k] != 0; ++k)
                {
                    if (k + 1 >= SavedList::kNameMax)
                        return false;
                    list->names[n][k] = name[k];
                }
                list->names[n][k] = 0;
            }
        }
        list->count = static_cast<int>(n);
        return n == count;
    }

    bool game_saved(SavedList *list)
    {
        const bool ok = read_saved(profile(), list);
        // Unverified game version: the list must read and its names be text (does nothing on a known build).
        bool text = ok;
        for (int i = 0; ok && i < list->count; ++i)
            for (size_t k = 0; list->names[i][k] != 0; ++k)
                text = text && list->names[i][k] >= 0x20;
        build_guard::live(build_guard::Feature::saved_setups, text, ok ? (text ? "saved setup names readable" : "a saved setup name is not text") : "the saved setups list could not be read");
        return ok;
    }

    bool game_restore_saved(const wchar_t *name, const uint8_t *data) { return restore_saved(profile(), name, data); }

    // The game's function takes its own string type, of which it only reads the text pointer at +0.
    bool game_remove_saved(const wchar_t *name)
    {
        uint8_t *p = profile();
        return p != nullptr && reinterpret_cast<bool (*)(void *, const wchar_t *const *)>(g_base + A().remove_fn)(p, &name);
    }

    // The player's car and its pit record.
    const uint8_t *pit_entry(const uint8_t **player)
    {
        void *drivers = reinterpret_cast<void *(*)()>(g_base + A().drivers_fn)();
        const auto *car = at<const uint8_t *>(drivers, 0xF40);
        *player = car;
        if (car == nullptr)
            return nullptr;
        const void *strategies = reinterpret_cast<void *(*)()>(g_base + A().strategy_fn)();
        return reinterpret_cast<const uint8_t *(*)(void *, int, int)>(g_base + A().entry_fn)(drivers, at<int>(car, 0x15E0), at<int>(strategies, 0x2B80));
    }

    const uint8_t *pit_request()
    {
        const uint8_t *car = nullptr, *entry = pit_entry(&car);
        return entry == nullptr ? nullptr : entry + kEntryRequest;
    }

    int game_request()
    {
        const uint8_t *request = pit_request();
        return request == nullptr ? -1 : tyre_from_request(request[kReqChange], request[kReqTyre]);
    }

    float game_fuel_request()
    {
        const uint8_t *request = pit_request();
        return request == nullptr ? -1.0f : at<float>(request, kReqFuel);
    }

    using UpdateFn = void (*)(void *);
    Setter g_setter;
    Functions g_fn;
    std::atomic<UpdateFn> g_original{nullptr};
    void **g_slot = nullptr;
    bool g_installed = false, g_saved_known = false;
    std::atomic<void (*)(uint64_t)> g_after_update{nullptr};

    void hooked_update(void *manager)
    {
        g_original.load(std::memory_order_acquire)(manager);
        g_setter.on_update(manager, g_fn, GetTickCount64(), GetCurrentThreadId());
        if (const auto fn = g_after_update.load(std::memory_order_acquire))
            fn(GetTickCount64());
    }
}

const char *pitmod::game_tyre::tyre_name(int id)
{
    static const char *const names[] = {"None", "Hard", "Medium", "Soft", "Intermediate", "Wet", "Extreme", "Auto"};
    return id >= 0 && id < 8 ? names[id] : id == tyre_keep ? "the same tyre" : "?";
}

int pitmod::game_tyre::tyre_from_request(uint8_t change, uint8_t tyre_bit)
{
    if (change == 0)
        return tyre_none;
    for (int id = tyre_hard; id <= tyre_auto; ++id)
        if (tyre_bit == (1u << (id - 1)))
            return id;
    return tyre_none;
}

int pitmod::game_tyre::to_game(Compound c)
{
    switch (c)
    {
    case Compound::medium: return tyre_medium;
    case Compound::hard: return tyre_hard;
    case Compound::soft: return tyre_soft;
    case Compound::inter: return tyre_inter;
    case Compound::wet: return tyre_wet;
    case Compound::extreme: return tyre_extreme;
    }
    return -1;
}

bool pitmod::game_tyre::allowed(uint32_t game_mask, int id)
{
    if (id == tyre_none || id == tyre_auto)
        return true;
    return id >= tyre_hard && id <= tyre_extreme && (game_mask & (1u << (id - 1))) != 0;
}

uint32_t pitmod::game_tyre::mask_to_menu(uint32_t game_mask)
{
    uint32_t m = 0;
    for (int i = 0; i < kCompoundCount; ++i)
        if (allowed(game_mask, to_game(static_cast<Compound>(i))))
            m |= compound_bit(static_cast<Compound>(i));
    return m;
}

void Setter::allow(uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_allowed = true;
    m_allowed_at = now_ms;
}

void Setter::disallow()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_allowed && !m_s.mask_known && m_s.status == Status::idle)
        return;
    m_allowed = m_refresh = m_applied = m_remember = m_have_at_open = false;
    ++m_request;
    const uint32_t rev = m_s.revision;
    const Saved saved = m_s.saved;
    m_s = Snapshot{};
    m_s.saved = saved;
    m_s.revision = rev + 1;
}

void Setter::request_refresh()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_refresh = true;
}

void Setter::request_set(int id, uint64_t now_ms, int litres)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_request;
    m_s.target = id;
    m_s.before = m_s.after = -1;
    m_s.reapplied = 0;
    m_s.error = "";
    m_s.status = Status::pending;
    m_s.fuel_status = litres < 0 ? Status::idle : Status::pending;
    m_s.fuel_target = litres < 0 ? -1 : litres;
    m_s.fuel_before = m_s.fuel_after = -1;
    m_s.fuel_error = "";
    m_fuel_calls = 0;
    ++m_s.revision;
    m_applied = false;
    m_requested_at = now_ms;
    if (m_faulted)
        finish(Status::failed, "switched off after an error");
}

void Setter::finish(Status s, const char *error)
{
    m_s.status = s;
    m_s.error = error;
    ++m_s.revision;
    if (s == Status::failed && m_s.fuel_status == Status::pending)
        finish_fuel(Status::failed, "the tyre was not set");
}

void Setter::finish_fuel(Status s, const char *error)
{
    m_s.fuel_status = s;
    m_s.fuel_error = error;
    ++m_s.revision;
}

void Setter::fault(const char *error)
{
    m_faulted = true;
    m_refresh = false;
    finish(Status::failed, error);
}

void Setter::set_cleanup(Cleanup c)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_cleanup = c;
}

bool Setter::cleanup_works()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return !m_clean_faulted;
}

void Setter::menu_opened()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_remember = true;
    m_have_at_open = false;
}

void Setter::menu_closed()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_remember = m_have_at_open = false;
}

// Calls the game's tyre or fuel function and, right after it, removes the saved setup the call added (Cleanup::remove). Our lock
// is released during the calls. A problem with the list never makes the tyre or fuel change fail; it stops the clean-up.
bool Setter::step_and_clean(std::unique_lock<std::mutex> &lock, void *manager, const Functions &fn, bool fuel, int value, int target)
{
    const Cleanup mode = m_clean_faulted || fn.saved == nullptr || fn.remove_saved == nullptr ? Cleanup::off : m_cleanup;
    const bool use_open = mode == Cleanup::protect && m_have_at_open;
    const SavedList at_open = m_at_open;
    lock.unlock();
    SavedList before, after, end;
    const bool know_before = mode != Cleanup::off && call_saved(fn, &before);
    bool earlier = false;
    if (know_before && use_open)
    {
        int unused = 0;
        earlier = !same_names(at_open, before) || changed(at_open, before, &unused) > 0;
        before = at_open;
    }

    bool ok = true;
    if (fuel)
    {
        // The game ignores a step that leaves its menu value the same, even if the pit request has another amount (its menu has
        // not been opened yet). Then go one litre away first.
        if (value == target)
            ok = call_fuel_step(fn, manager, target > 0 ? -1 : 1) && look_fuel(manager, &value) == Look::ok;
        ok = ok && call_fuel_step(fn, manager, target - value) && look_fuel(manager, &value) == Look::ok;
    }
    else
        ok = call_step(fn, manager, target - value) && look(manager, &value) == Look::ok;

    Saved r;
    for (int i = 0, n = 0; know_before && i < before.count; ++i)
    {
        char name[SavedList::kNameMax] = "";
        to_ascii(before.names[i], name);
        n += std::snprintf(r.list + n, sizeof(r.list) - static_cast<size_t>(n), "%s\"%s\"", i > 0 ? ", " : "", name);
        if (n >= static_cast<int>(sizeof(r.list)))
            break;
    }
    bool bad = false;
    if (mode != Cleanup::off)
    {
        const bool know_after = ok && know_before && call_saved(fn, &after);
        if (!ok)
            r.error = "the change failed, list left alone";
        else if (!know_after)
        {
            r.error = "the saved pit setups could not be read";
            bad = true;
        }
        else
        {
            r.before = before.count;
            r.after = r.now = after.count;
            const int i = added(before, after);
            int c = 0;
            const int changes = changed(before, after, &c);
            const bool removing = mode == Cleanup::remove || mode == Cleanup::protect;
            if (i >= 0)
                to_ascii(after.names[i], r.added);
            if (changes > 0)
                to_ascii(before.names[c], r.changed);
            if (i < 0 && after.count != before.count)
                r.error = "the saved pit setups changed in an unexpected way, left alone";
            else if (changes > 1)
                r.error = "more than one saved pit setup changed, left alone";
            else if (i >= 0 && removing)
            {
                if (after.data[i][0] != 0 || after.names[i][0] == 0)
                    r.error = "the new one is a default setup, left alone";
                else
                {
                    r.removed = call_remove_saved(fn, after.names[i]);
                    const bool know_end = call_saved(fn, &end);
                    r.now = know_end ? end.count : -1;
                    if (!r.removed || !know_end || !same_names(before, end))
                    {
                        r.error = "the list is not as it was before";
                        bad = true;
                    }
                }
            }
            if (changes == 1 && mode == Cleanup::protect && fn.restore_saved != nullptr && r.error[0] == '\0')
            {
                r.restored = call_restore_saved(fn, before.names[c], before.data[c]) && call_saved(fn, &end) && same_names(before, end) &&
                    changed(before, end, &c) == 0;
                if (!r.restored)
                {
                    r.error = "the changed setup could not be put back";
                    bad = true;
                }
            }
        }
    }
    lock.lock();
    if (mode != Cleanup::off)
    {
        r.calls = m_s.saved.calls + 1;
        r.earlier = earlier;
        m_s.saved = r;
        ++m_s.revision;
        m_clean_faulted = m_clean_faulted || bad;
    }
    return ok;
}

Snapshot Setter::poll(uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_s.status == Status::pending && now_ms > m_requested_at + kAnswerMs)
        finish(Status::failed, m_applied ? "the game stopped answering"
            : m_s.thread_id == 0 ? "the game's pit menu is not running" : "the car has no pit request yet");
    if (m_s.status == Status::ok && m_s.fuel_status == Status::pending && now_ms > m_fuel_started_at + kAnswerMs)
        finish_fuel(Status::failed, "no answer from the game's pit menu");
    return m_s;
}

void Setter::on_update(void *manager, const Functions &fn, uint64_t now_ms, uint32_t thread_id)
{
    std::unique_lock<std::mutex> lock(m_mutex);
    if (m_faulted || !m_allowed || now_ms > m_allowed_at + kAllowMs)
        return;
    if (m_remember)
    {
        m_remember = false;
        if (m_cleanup == Cleanup::protect && !m_clean_faulted && fn.saved != nullptr)
        {
            SavedList list;
            lock.unlock();
            const bool ok = call_saved(fn, &list);
            lock.lock();
            m_at_open = list;
            m_have_at_open = ok && m_allowed;
        }
    }
    const bool setting = m_s.status == Status::pending;
    if (!setting && !m_refresh)
    {
        // The fuel comes after the tyre has settled: the tyre change makes the pit setup the fuel has to go into.
        if (m_s.status == Status::ok && m_s.fuel_status == Status::pending)
            update_fuel(lock, manager, fn, now_ms);
        return;
    }
    const uint32_t request = m_request;

    m_s.thread_id = thread_id;
    int value = -1;
    const Look l = look(manager, &value);
    if (l == Look::not_ready)
        return;   // keep the request; poll() gives up after kAnswerMs
    if (l != Look::ok)
    {
        fault(l == Look::fault ? "could not read the game's pit menu" : "the game's pit menu looks different");
        return;
    }

    int requested = -1;
    lock.unlock();
    const bool request_ok = call_request(fn, &requested);
    lock.lock();
    if (!request_ok)
    {
        fault("the game's pit request could not be read");
        return;
    }
    if (requested < 0 || request != m_request)
        return;   // no pit request record yet, or a newer request came in

    // The list is read once per request, not while watching the value settle.
    if (!m_applied || m_refresh)
    {
        m_refresh = false;
        uint32_t mask = 0;
        lock.unlock();
        const bool ok = call_mask(fn, &mask);
        lock.lock();
        if (!ok)
        {
            fault("the game's tyre list could not be read");
            return;
        }
        if (request != m_request)
            return;   // a newer request came in, or the session ended
        if (!m_s.mask_known || m_s.mask != mask || m_s.current != requested)
            ++m_s.revision;
        m_s.mask_known = true;
        m_s.mask = mask;
        m_s.current = requested;
    }
    if (!setting || m_s.status != Status::pending)
        return;

    if (m_s.target == tyre_keep)
        m_s.target = requested;   // read just now, so a change in the game's own menu is kept

    if (m_applied && value == m_s.target && requested == m_s.target)
    {
        m_s.after = m_s.current = requested;
        if (now_ms >= m_applied_at + kSettleMs)
        {
            m_fuel_started_at = now_ms;
            finish(Status::ok, "");
        }
        return;
    }
    if (m_applied && m_s.reapplied >= kMaxReapply)
    {
        m_s.after = m_s.current = requested;
        finish(Status::failed, "the game did not keep the tyre");
        return;
    }
    if (!allowed(m_s.mask, m_s.target))
    {
        finish(Status::failed, "this car does not have that tyre");
        return;
    }

    if (m_applied)
        ++m_s.reapplied;
    else
        m_s.before = requested;
    m_applied = true;
    m_applied_at = now_ms;

    // One call, straight to the target: the game only walks on when the tyre it lands on is not allowed. A call with
    // step 0 still makes the game write its pit request, so it is made even if the menu already shows the tyre.
    if (!step_and_clean(lock, manager, fn, false, value, m_s.target))
    {
        fault("the game's tyre change failed");
        return;
    }
    // The next update checks that the pit request really has the tyre.
}

// A fuel problem never switches the tyre part off. Only the fuel part stays off after a fault.
void Setter::update_fuel(std::unique_lock<std::mutex> &lock, void *manager, const Functions &fn, uint64_t now_ms)
{
    if (m_fuel_faulted || fn.fuel_step == nullptr || fn.fuel_request == nullptr)
    {
        finish_fuel(Status::failed, "switched off after an error");
        return;
    }
    const uint32_t request = m_request;
    int value = -1;
    const Look l = look_fuel(manager, &value);
    if (l == Look::not_ready)
        return;   // poll() gives up after kAnswerMs
    float litres = -1;
    lock.unlock();
    const bool read = l == Look::ok && call_fuel_request(fn, &litres);
    lock.lock();
    if (request != m_request || m_s.fuel_status != Status::pending)
        return;
    if (!read)
    {
        m_fuel_faulted = true;
        finish_fuel(Status::failed, l == Look::wrong_object ? "the game's refuelling setting looks different" : "the game's refuelling setting could not be read");
        return;
    }
    if (!(litres >= 0))
        return;   // no pit request record

    const int target = m_s.fuel_target;
    if (m_fuel_calls == 0)
        m_s.fuel_before = litres;
    m_s.fuel_after = litres;
    const bool there = litres > static_cast<float>(target) - 0.5f && litres < static_cast<float>(target) + 0.5f;
    if (there && (m_fuel_calls == 0 || now_ms >= m_fuel_applied_at + kSettleMs))
    {
        finish_fuel(Status::ok, "");
        return;
    }
    if (there)
        return;
    if (m_fuel_calls > kMaxReapply)
    {
        finish_fuel(Status::failed, "the game did not keep the fuel amount");
        return;
    }
    ++m_fuel_calls;
    m_fuel_applied_at = now_ms;

    if (!step_and_clean(lock, manager, fn, true, value, target))
    {
        m_fuel_faulted = true;
        if (request == m_request)
            finish_fuel(Status::failed, "the game's refuelling change failed");
    }
}

bool pitmod::game_tyre::verify(const uint8_t *image, size_t image_size, uint64_t ptr_base, const char **why)
{
    *why = "not the game version this was made for";
    const game_build::Addresses &a = A();
    if (!a.known() || a.update_slot + 8 > image_size)
        return false;
    for (const game_build::Check &c : a.tyre_checks)
        if (c.size == 0 || c.rva + c.size > image_size || !build_guard::same_bytes(image + c.rva, c.bytes, c.size))
            return false;
    const uint64_t original = ptr_base + a.update_fn;   // the slot must still hold the game's own function
    if (!build_guard::same_bytes(image + a.update_slot, &original, sizeof(original)))
    {
        *why = "the pit menu function is not where it should be (changed by something else?)";
        return false;
    }
    *why = "";
    return true;
}

bool pitmod::game_tyre::verify_saved(const uint8_t *image, size_t image_size)
{
    if (!A().known())
        return false;
    for (const game_build::Check &c : A().saved_checks)
        if (c.size == 0 || c.rva + c.size > image_size || !build_guard::same_bytes(image + c.rva, c.bytes, c.size))
            return false;
    return true;
}

bool pitmod::game_tyre::read_saved(uint8_t *profile, SavedList *list)
{
    uint8_t *where[SavedList::kMax];
    return walk_saved(profile, list, where);
}

bool pitmod::game_tyre::restore_saved(uint8_t *profile, const wchar_t *name, const uint8_t *data)
{
    SavedList list;
    uint8_t *where[SavedList::kMax];
    if (!walk_saved(profile, &list, where))
        return false;
    const int i = find(list, name);
    if (i < 0)
        return false;
    for (size_t k = 0; k < SavedList::kDataSize; ++k)
        if (!is_filler(k))
            where[i][kSetupData + k] = data[k];
    return true;
}

bool pitmod::game_tyre::swap_slot(void **slot, void *expected, void *replacement)
{
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old))
        return false;
    const bool ok = InterlockedCompareExchangePointer(slot, replacement, expected) == expected;
    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(*slot), old, &ignored);
    return ok;
}

bool pitmod::game_tyre::install(const char **why)
{
    *why = "";
    if (g_installed)
        return true;
    if (!build_guard::allows(build_guard::Feature::tyre_set))
    {
        *why = "not available on this game version (build guard)";
        return false;
    }
    auto *base = reinterpret_cast<uint8_t *>(GetModuleHandleW(nullptr));
    g_base = base;
    const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
    if (!verify(base, nt->OptionalHeader.SizeOfImage, reinterpret_cast<uint64_t>(base), why))
        return false;
    g_fn.step = reinterpret_cast<void (*)(void *, int)>(base + A().step_fn);
    g_fn.mask = reinterpret_cast<uint32_t (*)(int, uint8_t)>(base + A().mask_fn);
    g_fn.request = &game_request;
    g_fn.fuel_step = reinterpret_cast<void (*)(void *, int)>(base + A().fuel_step_fn);
    g_fn.fuel_request = &game_fuel_request;
    g_saved_known = build_guard::allows(build_guard::Feature::saved_setups) && verify_saved(base, nt->OptionalHeader.SizeOfImage);
    g_fn.saved = g_saved_known ? &game_saved : nullptr;
    g_fn.remove_saved = g_saved_known ? &game_remove_saved : nullptr;
    g_fn.restore_saved = g_saved_known ? &game_restore_saved : nullptr;
    g_original.store(reinterpret_cast<UpdateFn>(base + A().update_fn), std::memory_order_release);
    g_slot = reinterpret_cast<void **>(base + A().update_slot);
    g_installed = swap_slot(g_slot, base + A().update_fn, reinterpret_cast<void *>(&hooked_update));
    if (!g_installed)
        *why = "could not connect to the pit menu";
    return g_installed;
}

void pitmod::game_tyre::uninstall()
{
    if (!g_installed)
        return;
    swap_slot(g_slot, reinterpret_cast<void *>(&hooked_update), reinterpret_cast<void *>(g_original.load()));
    g_installed = false;
}

bool pitmod::game_tyre::installed() { return g_installed; }
void pitmod::game_tyre::set_after_update(void (*fn)(uint64_t now_ms)) { g_after_update = fn; }
bool pitmod::game_tyre::saved_known() { return g_saved_known; }
Setter &pitmod::game_tyre::setter() { return g_setter; }
