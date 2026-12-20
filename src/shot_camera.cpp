#include "shot_camera.h"

#include <imgui.h>      // must come before reshade.hpp so the ImGui wrappers are enabled
#include <reshade.hpp>

#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <vector>

#include "log.h"
#include "pit_shots.h"

namespace
{
    namespace api = reshade::api;
    namespace fs = std::filesystem;

    constexpr int kSlots = 4;
    constexpr uint64_t kWaitFrames = 3;         // until a copy is fetched
    constexpr size_t kMaxQueue = 8;             // pictures in memory, 8 MB each
    constexpr uint64_t kKeepFrames = 600;       // the copies on the graphics card are given back after so many frames without a picture

    struct Slot
    {
        api::resource copy = {};
        uint32_t width = 0, height = 0;
        api::format format = api::format::unknown;
        bool busy = false;
        uint64_t frame = 0;
        std::wstring path;
    };
    struct Picture
    {
        std::wstring path;
        uint32_t width = 0, height = 0, pitch = 0;
        api::format format = api::format::unknown;
        std::vector<uint8_t> pixels;
    };

    // Render thread.
    Slot g_slots[kSlots];
    api::device *g_device = nullptr;
    uint64_t g_frame = 0, g_last_used = 0;
    std::deque<std::wstring> g_wanted;
    std::wstring g_folder;
    int g_taken = 0, g_missed = 0;
    double g_longest_ms = 0;
    bool g_told_format = false, g_told_full = false, g_ending = false;

    // Shared with the writing thread.
    std::mutex g_mutex;
    std::deque<Picture> g_queue;
    bool g_writing = false, g_clean = false;
    uint64_t g_bytes = 0;

    std::string narrow(const std::wstring &w)   // our own names are plain letters
    {
        std::string s;
        for (const wchar_t c : w)
            s += c < 128 ? static_cast<char>(c) : '?';
        return s;
    }

    uint64_t folder_bytes(const fs::path &folder)
    {
        uint64_t n = 0;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        {
            std::error_code e;
            if (it->is_regular_file(e))
                n += it->file_size(e);
        }
        return n;
    }

    // To 24 bit blue, green, red, as the JPG writer wants it.
    void to_bgr(const Picture &p, std::vector<uint8_t> &out)
    {
        out.resize(static_cast<size_t>(p.width) * 3 * p.height);
        uint8_t *to = out.data();
        for (uint32_t y = 0; y < p.height; ++y)
        {
            const uint8_t *from = p.pixels.data() + static_cast<size_t>(y) * p.pitch;
            for (uint32_t x = 0; x < p.width; ++x, from += 4, to += 3)
            {
                uint32_t v;
                std::memcpy(&v, from, 4);
                switch (p.format)
                {
                case api::format::r8g8b8a8_unorm:
                    to[0] = from[2], to[1] = from[1], to[2] = from[0];
                    break;
                case api::format::r10g10b10a2_unorm:
                    to[0] = static_cast<uint8_t>(v >> 22), to[1] = static_cast<uint8_t>(v >> 12), to[2] = static_cast<uint8_t>(v >> 2);
                    break;
                default:        // b8g8r8a8
                    to[0] = from[0], to[1] = from[1], to[2] = from[2];
                    break;
                }
            }
        }
    }

    bool save_jpg(const Picture &p)
    {
        using Microsoft::WRL::ComPtr;
        std::vector<uint8_t> bgr;
        to_bgr(p, bgr);
        ComPtr<IWICImagingFactory> f;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> frame;
        ComPtr<IPropertyBag2> bag;
        WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) ||
            FAILED(f->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(p.path.c_str(), GENERIC_WRITE)) ||
            FAILED(f->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc)) || FAILED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
            FAILED(enc->CreateNewFrame(&frame, &bag)))
            return false;
        wchar_t name[] = L"ImageQuality";
        PROPBAG2 option = {};
        option.pstrName = name;
        VARIANT value = {};
        value.vt = VT_R4;
        value.fltVal = 0.8f;
        bag->Write(1, &option, &value);
        return SUCCEEDED(frame->Initialize(bag.Get())) && SUCCEEDED(frame->SetSize(p.width, p.height)) && SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
            IsEqualGUID(fmt, GUID_WICPixelFormat24bppBGR) && SUCCEEDED(frame->WritePixels(p.height, p.width * 3, static_cast<UINT>(bgr.size()), bgr.data())) &&
            SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
    }

    // Pictures of the oldest stops. A folder with anything else in it stays, with that in it.
    void make_room()
    {
        const fs::path all = fs::path(pitmod::log::module_dir()) / L"EasyPit_shots";
        std::vector<pitmod::ShotFolder> folders;
        std::error_code ec;
        for (fs::directory_iterator it(all, ec), end; !ec && it != end; it.increment(ec))
        {
            std::error_code e;
            if (it->is_directory(e) && !it->is_symlink(e) && (GetFileAttributesW(it->path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) == 0)
                folders.push_back({narrow(it->path().filename().wstring()), folder_bytes(it->path())});
        }
        if (ec)
            return;
        for (const std::string &name : pitmod::shots_to_delete(std::move(folders), pitmod::shot_camera::kKeepStops, pitmod::shot_camera::kRoomBytes))
        {
            const fs::path folder = all / name;
            std::vector<fs::path> files;
            std::error_code e;
            for (fs::directory_iterator it(folder, e), end; !e && it != end; it.increment(e))
            {
                std::error_code e2;
                if (it->is_regular_file(e2) && pitmod::is_shot_file(narrow(it->path().filename().wstring())))
                    files.push_back(it->path());
            }
            int n = 0;
            for (const fs::path &f : files)
                n += fs::remove(f, e) ? 1 : 0;
            const bool gone = RemoveDirectoryW(folder.c_str()) != 0;            // only if it is empty
            pitmod::log::line("Picture: deleted %d old pictures of %s to make room%s", n, name.c_str(), gone ? "" : " (the folder itself stays)");
        }
        const uint64_t bytes = folder_bytes(all);
        std::lock_guard<std::mutex> lock(g_mutex);
        g_bytes = bytes;
    }

    void write_all()
    {
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        for (;;)
        {
            Picture p;
            bool clean = false;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (!g_queue.empty())
                {
                    p = std::move(g_queue.front());
                    g_queue.pop_front();
                }
                else if (g_clean)
                {
                    clean = true;
                    g_clean = false;
                }
                else
                {
                    g_writing = false;
                    break;
                }
            }
            if (clean)
            {
                make_room();
                continue;
            }
            const bool ok = save_jpg(p);
            std::error_code ec;
            uint64_t size = ok ? static_cast<uint64_t>(fs::file_size(p.path, ec)) : 0;
            if (ec)
                size = 0;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                g_bytes += size;
            }
            pitmod::log::line("Picture: %s %s (%llu KB)", narrow(fs::path(p.path).filename().wstring()).c_str(), ok ? "saved" : "could NOT be saved",
                static_cast<unsigned long long>(size / 1024));
        }
        if (com)
            CoUninitialize();
    }

    // Holds on to our module while it runs, so that it can't be unloaded under the thread. Nobody waits for the thread: that would hang
    // when the game closes.
    DWORD WINAPI writer(void *module)
    {
        write_all();
        FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
    }

    void start_writer()         // with g_mutex locked
    {
        if (g_writing)
            return;
        HMODULE module = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&writer), &module))
            return;
        const HANDLE thread = CreateThread(nullptr, 0, &writer, module, CREATE_SUSPENDED, nullptr);
        if (thread == nullptr)
        {
            FreeLibrary(module);
            return;
        }
        g_writing = true;
        SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL);
        ResumeThread(thread);
        CloseHandle(thread);
    }

    void hand_over(Picture &&p)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_queue.push_back(std::move(p));
        start_writer();
    }

    void give_back()
    {
        for (Slot &s : g_slots)
        {
            if (s.copy != 0 && g_device != nullptr)
                g_device->destroy_resource(s.copy);
            s = Slot{};
        }
        g_device = nullptr;
    }

    void fetch(Slot &s)
    {
        api::subresource_data data = {};
        if (g_device->map_texture_region(s.copy, 0, nullptr, api::map_access::read_only, &data))
        {
            Picture p;
            p.path = std::move(s.path);
            p.width = s.width;
            p.height = s.height;
            p.pitch = data.row_pitch;
            p.format = s.format;
            // The last row may end before its full length.
            const size_t size = static_cast<size_t>(data.row_pitch) * (s.height - 1) + static_cast<size_t>(s.width) * 4;
            const auto *from = static_cast<const uint8_t *>(data.data);
            p.pixels.assign(from, from + size);
            g_device->unmap_texture_region(s.copy, 0);
            hand_over(std::move(p));
            ++g_taken;
        }
        else
            ++g_missed;
        s.busy = false;
    }

    bool copy_now(api::effect_runtime *runtime, Slot &s)
    {
        const api::resource screen = runtime->get_current_back_buffer();
        const api::resource_desc desc = g_device->get_resource_desc(screen);
        const api::format format = api::format_to_default_typed(desc.texture.format, 0);
        if (g_device->get_api() != api::device_api::d3d11 || desc.texture.samples > 1 ||
            (format != api::format::r8g8b8a8_unorm && format != api::format::b8g8r8a8_unorm && format != api::format::r10g10b10a2_unorm))
        {
            if (!g_told_format)
                pitmod::log::line("Picture: not possible with this kind of screen (format %u, samples %u)", static_cast<unsigned>(desc.texture.format),
                    static_cast<unsigned>(desc.texture.samples));
            g_told_format = true;
            return false;
        }
        if (s.copy != 0 && (s.width != desc.texture.width || s.height != desc.texture.height || s.format != format))
        {
            g_device->destroy_resource(s.copy);
            s.copy = {};
        }
        if (s.copy == 0 && !g_device->create_resource(api::resource_desc(desc.texture.width, desc.texture.height, 1, 1, format, 1,
                api::memory_heap::gpu_to_cpu, api::resource_usage::copy_dest), nullptr, api::resource_usage::copy_dest, &s.copy))
        {
            s.copy = {};
            return false;
        }
        s.width = desc.texture.width;
        s.height = desc.texture.height;
        s.format = format;
        runtime->get_command_queue()->get_immediate_command_list()->copy_texture_region(screen, 0, nullptr, s.copy, 0, nullptr);
        s.frame = g_frame;
        s.busy = true;
        return true;
    }

    void tell_end()
    {
        g_ending = false;
        pitmod::log::line("Picture: end of this stop, %d taken, %d missed, the game waited at most %.1f ms for them in one frame", g_taken, g_missed, g_longest_ms);
        std::lock_guard<std::mutex> lock(g_mutex);
        g_clean = true;
        start_writer();
    }
}

bool pitmod::shot_camera::begin(const std::string &folder)
{
    if (g_ending)
        tell_end();
    const fs::path all = fs::path(log::module_dir()) / L"EasyPit_shots";
    const uint64_t bytes = folder_bytes(all);
    g_folder.clear();
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_bytes = bytes;
    }
    if (bytes >= kMaxBytes)
    {
        log::line("Picture: none of this stop, EasyPit_shots is full (%llu MB)", static_cast<unsigned long long>(bytes / 1024 / 1024));
        return false;
    }
    std::error_code ec;
    fs::create_directories(all / folder, ec);
    if (ec)
    {
        log::line("Picture: the folder %s could not be made (error %d)", folder.c_str(), ec.value());
        return false;
    }
    g_folder = (all / folder).wstring();
    g_taken = g_missed = 0;
    g_longest_ms = 0;
    g_told_format = g_told_full = false;
    log::line("Picture: this stop goes to EasyPit_shots\\%s (%llu MB in there so far)", folder.c_str(), static_cast<unsigned long long>(bytes / 1024 / 1024));
    return true;
}

void pitmod::shot_camera::take(const std::string &file)
{
    if (g_folder.empty())
        return;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_bytes >= kMaxBytes)
        {
            if (!g_told_full)
                log::line("Picture: no more, EasyPit_shots is full");
            g_told_full = true;
            return;
        }
    }
    g_wanted.push_back(g_folder + L"\\" + std::wstring(file.begin(), file.end()));
}

void pitmod::shot_camera::end()
{
    g_ending = !g_folder.empty();
    g_folder.clear();
}

void pitmod::shot_camera::on_present(api::effect_runtime *runtime)
{
    ++g_frame;
    if (g_wanted.empty() && g_device == nullptr)
    {
        if (g_ending)
            tell_end();
        return;
    }
    LARGE_INTEGER from, to, per_second;
    QueryPerformanceCounter(&from);
    if (g_device != nullptr && g_device != runtime->get_device())
        for (Slot &s : g_slots)
            s = Slot{};                     // went with the old device
    g_device = runtime->get_device();

    size_t waiting = 0;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        waiting = g_queue.size();
    }
    bool did = false;
    for (Slot &s : g_slots)                 // one per frame
        if (s.busy && g_frame >= s.frame + kWaitFrames && waiting < kMaxQueue)
        {
            fetch(s);
            did = true;
            break;
        }
    if (!g_wanted.empty())
    {
        Slot *free = nullptr;
        for (Slot &s : g_slots)
            if (!s.busy)
                free = &s;
        if (free != nullptr)
        {
            free->path = g_wanted.front();
            if (!copy_now(runtime, *free))
                ++g_missed;
            did = true;
        }
        else
            ++g_missed;                     // better none than one of a later moment
        g_wanted.pop_front();
    }
    if (did)
    {
        g_last_used = g_frame;
        QueryPerformanceCounter(&to);
        QueryPerformanceFrequency(&per_second);
        g_longest_ms = std::max(g_longest_ms, 1000.0 * static_cast<double>(to.QuadPart - from.QuadPart) / static_cast<double>(per_second.QuadPart));
        return;
    }
    if (g_ending && std::none_of(std::begin(g_slots), std::end(g_slots), [](const Slot &s) { return s.busy; }))
        tell_end();
    if (g_frame >= g_last_used + kKeepFrames)
        give_back();
}

void pitmod::shot_camera::on_destroy(api::effect_runtime *runtime)
{
    if (g_device != nullptr && runtime->get_device() == g_device)
        give_back();
}
