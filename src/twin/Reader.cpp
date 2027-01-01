// Read only the Valve 2026 controller collections. No feature writes or mode changes.
#include "twin/Touch.h"
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <memory>
#include <string>
#include <vector>
#include <mutex>
#include <deque>
#include <thread>
#include <algorithm>
#include <cstdio>
#pragma comment(lib, "hid.lib")
#pragma comment(lib, "setupapi.lib")

namespace twin
{
namespace
{
struct Inbox
{
    std::mutex guard;
    std::deque<Input> queue;
};
// Process lifetime, like the OBSE frame callback. No static thread join under loader lock.
Inbox &inbox()
{
    static auto *box = new Inbox;
    return *box;
}
struct Reader
{
    HANDLE file = INVALID_HANDLE_VALUE;
    OVERLAPPED io{};
    std::wstring path;
    std::array<unsigned char, 1024> buffer{};
    DWORD length{};
    unsigned index{};
    bool pending = false;
#ifdef TWIN_PROBE
    bool reported = false;
#endif
    ~Reader()
    {
        if (file != INVALID_HANDLE_VALUE)
        {
            if (pending)
            {
                CancelIoEx(file, &io);
                DWORD ignored{};
                GetOverlappedResult(file, &io, &ignored, TRUE);
            }
            CloseHandle(file);
        }
        if (io.hEvent)
            CloseHandle(io.hEvent);
    }
    bool attach(const wchar_t *name)
    {
        file = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;
        HIDD_ATTRIBUTES a{sizeof(a)};
        if (!HidD_GetAttributes(file, &a) || a.VendorID != 0x28de || a.ProductID < 0x1302 || a.ProductID > 0x1305)
            return false;
        PHIDP_PREPARSED_DATA pp = nullptr;
        if (!HidD_GetPreparsedData(file, &pp))
            return false;
        HIDP_CAPS caps{};
        auto result = HidP_GetCaps(pp, &caps);
        HidD_FreePreparsedData(pp);
        if (result != HIDP_STATUS_SUCCESS || caps.InputReportByteLength < 30 ||
            caps.InputReportByteLength > buffer.size())
            return false;
        path = name;
        length = caps.InputReportByteLength;
        io.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        return io.hEvent != nullptr;
    }
    bool pump()
    {
        for (int i = 0; i < 64; i++)
        {
            DWORD received = 0;
            if (!pending)
            {
                ResetEvent(io.hEvent);
                if (!ReadFile(file, buffer.data(), length, &received, &io))
                {
                    if (GetLastError() != ERROR_IO_PENDING)
                        return false;
                    pending = true;
                    return true;
                }
            }
            else
            {
                if (!GetOverlappedResult(file, &io, &received, FALSE))
                {
                    if (GetLastError() == ERROR_IO_INCOMPLETE)
                        return true;
                    pending = false;
                    return false;
                }
                pending = false;
            }
            Input input{{}, GetTickCount64(), index};
            if (!decode({buffer.data(), received}, input.sample))
                continue;
#ifdef TWIN_PROBE
            if (!reported)
                std::printf("Stream %u, report 0x%02x, %lu bytes\n", index, buffer[0], received);
            reported = true;
#endif
            auto &box = inbox();
            std::scoped_lock lock(box.guard);
            if (box.queue.size() >= 256)
            {
                box.queue.clear();
                box.queue.push_back({});
            }
            box.queue.push_back(input);
        }
        return true;
    }
};
using Readers = std::vector<std::unique_ptr<Reader>>;
void scan(Readers &readers)
{
    static unsigned serial = 0;
    GUID hid{};
    HidD_GetHidGuid(&hid);
    auto devices = SetupDiGetClassDevsW(&hid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devices == INVALID_HANDLE_VALUE)
        return;
    SP_DEVICE_INTERFACE_DATA iface{sizeof(iface)};
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(devices, nullptr, &hid, i, &iface); i++)
    {
        alignas(SP_DEVICE_INTERFACE_DETAIL_DATA_W) unsigned char storage[4096]{};
        auto *detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W *>(storage);
        detail->cbSize = sizeof(*detail);
        if (!SetupDiGetDeviceInterfaceDetailW(devices, &iface, detail, sizeof(storage), nullptr, nullptr))
            continue;
        std::wstring path = detail->DevicePath;
        CharLowerBuffW(path.data(), static_cast<DWORD>(path.size()));
        if (std::any_of(readers.begin(), readers.end(), [&](const auto &r) { return path == r->path; }))
            continue;
        if (path.find(L"vid_28de") == path.npos && path.find(L"vid&000228de") == path.npos)
            continue;
        if (path.find(L"pid_130") == path.npos && path.find(L"pid&130") == path.npos)
            continue;
        if (path.find(L"pid_1304") != path.npos || path.find(L"pid_1305") != path.npos)
        {
            auto pos = path.find(L"mi_0");
            if (pos == path.npos || path[pos + 4] < '2' || path[pos + 4] > '5' || path.find(L"col03") == path.npos)
                continue;
        }
        auto reader = std::make_unique<Reader>();
        if (!reader->attach(path.c_str()))
            continue;
        reader->index = ++serial;
#ifdef TWIN_PROBE
        std::printf("Collection %u, input size %lu\n", reader->index, reader->length);
#endif
        readers.push_back(std::move(reader));
    }
    SetupDiDestroyDeviceInfoList(devices);
}
} // namespace
bool pop(Input &input)
{
    auto &box = inbox();
    std::scoped_lock lock(box.guard);
    if (box.queue.empty())
        return false;
    input = box.queue.front();
    box.queue.pop_front();
    return true;
}
void start()
{
    std::thread([] {
        Readers readers;
        ULONGLONG nextScan = 0;
        for (;;)
        {
            if (GetTickCount64() >= nextScan)
            {
                scan(readers);
                nextScan = GetTickCount64() + 3000;
            }
            std::erase_if(readers, [](auto &r) { return !r->pump(); });
            Sleep(readers.empty() ? 250 : 3);
        }
    }).detach();
}
} // namespace twin
#ifdef TWIN_PROBE
int main()
{
    twin::start();
    unsigned frames = 0, contacts[2]{}, clicks[2]{};
    unsigned peak[2]{}, maxX[2]{}, maxY[2]{};
    auto end = GetTickCount64() + 4000;
    while (GetTickCount64() < end)
    {
        twin::Input input;
        while (twin::pop(input))
        {
            ++frames;
            for (int i = 0; i < 2; ++i)
            {
                contacts[i] += input.sample[i].down;
                clicks[i] += input.sample[i].click;
                auto p = input.sample[i];
                peak[i] = std::max(peak[i], p.pressure);
                maxX[i] = std::max(maxX[i], unsigned(std::abs(p.x)));
                maxY[i] = std::max(maxY[i], unsigned(std::abs(p.y)));
            }
        }
        Sleep(10);
    }
    std::printf("Peak pressure %u/%u X %u/%u Y %u/%u    ", peak[0], peak[1], maxX[0], maxX[1], maxY[0], maxY[1]);
    std::printf("Frames %u, contacts L/R %u/%u, clicks L/R %u/%u\n", frames, contacts[0], contacts[1], clicks[0],
                clicks[1]);
}
#endif
