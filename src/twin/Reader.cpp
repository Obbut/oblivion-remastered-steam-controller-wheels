// Valve 2026 controller and Steam Deck collections. The only output is a one-shot trackpad click.
// No mode changes, virtual input or persistent controller settings.
// Under Proton the Deck is opened as a Linux device, because Steam hides it from Windows device lists.
#include "twin/Touch.h"
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <memory>
#include <string>
#include <vector>
#include <mutex>
#include <condition_variable>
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
struct Click
{
    unsigned device{}, side{};
    ULONGLONG time{};
    Edge edge{};
};
struct Inbox
{
    std::mutex guard;
    std::deque<Input> queue;
    std::deque<Click> clicks;
    std::condition_variable wake;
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
    DWORD length{}, outputLength{};
    bool warned = false, deck = false, direct = false;
    bool deckClick(unsigned side, Edge edge)
    {
        std::array<unsigned char, 65> report{};
        if (!makeDeckClick(report, side, edge))
            return false;
        HANDLE out = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                 OPEN_EXISTING, 0, nullptr);
        if (out == INVALID_HANDLE_VALUE)
            return false;
        DWORD sent = 0;
        const bool ok = direct ? WriteFile(out, report.data(), static_cast<DWORD>(report.size()), &sent, nullptr) &&
                                     sent == report.size()
                               : HidD_SetFeature(out, report.data(), static_cast<ULONG>(report.size())) != FALSE;
        CloseHandle(out);
        return ok;
    }
    void click(unsigned side, Edge edge)
    {
        // Run only on the reader thread. A separate handle keeps input usable if output is denied.
        if (warned)
            return;
        std::array<unsigned char, 64> report{};
        bool ok = deck && deckClick(side, edge);
        if (!deck && outputLength && makeClick(std::span(report).first(outputLength), side, edge))
        {
            HANDLE out = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                     OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (out != INVALID_HANDLE_VALUE)
            {
                OVERLAPPED tx{};
                tx.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                if (tx.hEvent)
                {
                    DWORD sent = 0;
                    ok = WriteFile(out, report.data(), outputLength, &sent, &tx) != FALSE;
                    if (!ok && GetLastError() == ERROR_IO_PENDING)
                    {
                        if (WaitForSingleObject(tx.hEvent, 25) != WAIT_OBJECT_0)
                            CancelIoEx(out, &tx);
                        ok = GetOverlappedResult(out, &tx, &sent, TRUE) != FALSE;
                    }
                    ok = ok && sent == outputLength;
                    CloseHandle(tx.hEvent);
                }
                CloseHandle(out);
            }
        }
        if (!ok)
        {
            warned = true;
#ifdef TWIN_PROBE
            std::printf("Haptics failed on %u, error %lu\n", index, GetLastError());
#else
            logger::warn("Twin Wheels: pad haptics unavailable on device {}. Pressure selection stays enabled.", index);
#endif
        }
    }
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
        if (!HidD_GetAttributes(file, &a) || a.VendorID != 0x28de ||
            (a.ProductID != 0x1205 && (a.ProductID < 0x1302 || a.ProductID > 0x1305)))
            return false;
        deck = a.ProductID == 0x1205;
        PHIDP_PREPARSED_DATA pp = nullptr;
        if (!HidD_GetPreparsedData(file, &pp))
            return false;
        HIDP_CAPS caps{};
        auto result = HidP_GetCaps(pp, &caps);
        // Confirm this collection advertises report 0x82 with three payload bytes.
        if (result == HIDP_STATUS_SUCCESS && caps.OutputReportByteLength >= 4 &&
            caps.OutputReportByteLength <= 64 && caps.NumberOutputValueCaps)
        {
            USHORT count = caps.NumberOutputValueCaps;
            std::vector<HIDP_VALUE_CAPS> values(count);
            if (HidP_GetValueCaps(HidP_Output, values.data(), &count, pp) == HIDP_STATUS_SUCCESS)
                for (auto &v : values)
                    if (v.ReportID == 0x82 && v.BitSize == 8 && v.ReportCount == 3)
                        outputLength = caps.OutputReportByteLength;
        }
        HidD_FreePreparsedData(pp);
        if (result != HIDP_STATUS_SUCCESS || caps.InputReportByteLength < 30 ||
            caps.InputReportByteLength > buffer.size() || (deck && caps.InputReportByteLength != 65))
            return false;
        path = name;
        length = caps.InputReportByteLength;
        io.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        return io.hEvent != nullptr;
    }
    bool attachDirect(const std::wstring &node)
    {
        file = CreateFileW(node.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;
        deck = direct = true;
        path = node;
        length = 64;
        io.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        return io.hEvent != nullptr;
    }
    bool pump()
    {
        // Linux leaves out the zero report ID that Windows puts in front.
        const DWORD skip = direct ? 1 : 0;
        for (int i = 0; i < 64; i++)
        {
            DWORD received = 0;
            if (!pending)
            {
                ResetEvent(io.hEvent);
                if (!ReadFile(file, buffer.data() + skip, length, &received, &io))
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
            if (!received)
                return false;
            Input input{{}, GetTickCount64(), index, deck};
            const std::span<const unsigned char> report(buffer.data(), received + skip);
            if (!(deck ? decodeDeck(report, input.sample) : decode(report, input.sample)))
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
void add(Readers &readers, std::unique_ptr<Reader> reader)
{
    static unsigned serial = 0;
    reader->index = ++serial;
#ifdef TWIN_PROBE
    std::printf("Collection %u, input %lu, click output %lu\n", reader->index, reader->length, reader->outputLength);
#else
    logger::info("Twin Wheels: trackpads connected as device {} ({})", reader->index,
                 reader->deck ? "Steam Deck" : "Steam Controller");
#endif
    readers.push_back(std::move(reader));
}
bool underWine()
{
    static const bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    return wine;
}
void scanLinux(Readers &readers)
{
    if (std::any_of(readers.begin(), readers.end(), [](const auto &r) { return r->direct; }))
        return;
    for (int i = 0; i < 32; i++)
    {
        const auto node = L"hidraw" + std::to_wstring(i);
        HANDLE file = CreateFileW((L"\\\\?\\unix\\sys\\class\\hidraw\\" + node + L"\\device\\uevent").c_str(),
                                  GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            continue;
        std::array<char, 1024> text{};
        DWORD size = 0;
        const bool ok = ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &size, nullptr) != FALSE;
        CloseHandle(file);
        if (!ok || !isDeckNode({text.data(), size}))
            continue;
        auto reader = std::make_unique<Reader>();
        if (reader->attachDirect(L"\\\\?\\unix\\dev\\" + node))
            return add(readers, std::move(reader));
    }
}
void scan(Readers &readers)
{
    if (underWine())
        scanLinux(readers);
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
        // The Deck's own keyboard and mouse are interfaces 0 and 1.
        const bool deck = !underWine() && path.find(L"pid_1205") != path.npos && path.find(L"mi_02") != path.npos;
        if (!deck && path.find(L"pid_130") == path.npos && path.find(L"pid&130") == path.npos)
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
        add(readers, std::move(reader));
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
void requestClick(unsigned device, unsigned side, Edge edge)
{
    auto &box = inbox();
    std::scoped_lock lock(box.guard);
    box.clicks.push_back({device, side, GetTickCount64(), edge});
    box.wake.notify_one();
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
            Click click;
            {
                auto &box = inbox();
                std::unique_lock lock(box.guard);
                box.wake.wait_for(lock, std::chrono::milliseconds(readers.empty() ? 250 : 2),
                                  [&]{ return !box.clicks.empty(); });
                if (!box.clicks.empty())
                {
                    click = box.clicks.front();
                    box.clicks.pop_front();
                }
            }
            if (click.device && GetTickCount64() - click.time <= 50)
                for (auto &reader : readers)
                    if (reader->index == click.device)
                        reader->click(click.side, click.edge);
        }
    }).detach();
}
} // namespace twin
#ifdef TWIN_PROBE
int main(int count, char **)
{
    twin::start();
    unsigned frames = 0, contacts[2]{}, clicks[2]{};
    unsigned peak[2]{}, maxX[2]{}, maxY[2]{}, unclicked[2]{}, clicked[2]{~0u, ~0u};
    bool pulsed = count < 2;
    auto end = GetTickCount64() + 4000;
    while (GetTickCount64() < end)
    {
        twin::Input input;
        while (twin::pop(input))
        {
            ++frames;
            if (!pulsed && input.device)
            {
                twin::requestClick(input.device, 0, twin::Edge::Press);
                twin::requestClick(input.device, 1, twin::Edge::Press);
                pulsed = true;
            }
            for (int i = 0; i < 2; ++i)
            {
                contacts[i] += input.sample[i].down;
                clicks[i] += input.sample[i].click;
                auto p = input.sample[i];
                peak[i] = std::max(peak[i], p.pressure);
                (p.click ? clicked[i] : unclicked[i]) =
                    p.click ? std::min(clicked[i], p.pressure) : std::max(unclicked[i], p.pressure);
                maxX[i] = std::max(maxX[i], unsigned(std::abs(p.x)));
                maxY[i] = std::max(maxY[i], unsigned(std::abs(p.y)));
            }
        }
        Sleep(10);
    }
    std::printf("Peak pressure %u/%u X %u/%u Y %u/%u    ", peak[0], peak[1], maxX[0], maxX[1], maxY[0], maxY[1]);
    std::printf("Highest without click %u/%u, lowest with click %d/%d    ", unclicked[0], unclicked[1], int(clicked[0]),
                int(clicked[1]));
    std::printf("Frames %u, contacts L/R %u/%u, clicks L/R %u/%u\n", frames, contacts[0], contacts[1], clicks[0],
                clicks[1]);
}
#endif
