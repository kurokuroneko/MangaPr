// SPDX-License-Identifier: AGPL-3.0-only
#include "driver_data.hpp"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <winspool.h>
#include <array>

namespace mp {
namespace {
string toUtf8(const wstring &value) {
    int n = WideCharToMultiByte(CP_UTF8, 0, value.data(), int(value.size()), nullptr, 0, nullptr,
                                nullptr);
    string text(n, '\0');
    if (n)
        WideCharToMultiByte(CP_UTF8, 0, value.data(), int(value.size()), text.data(), n, nullptr,
                            nullptr);
    return text;
}
[[noreturn]] void unavailable() {
    throw Failure("Windows 无法读取打印机，请检查打印服务、设备连接或权限，也可手动填写。",
                  "printer_unavailable", 3);
}

// Level 4 lists installed queues, including connected shared printers, without
// browsing the network or opening a driver for every printer.
vector<wstring> installed() {
    const DWORD flags = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
    vector<BYTE> bytes;
    DWORD needed = 0, count = 0;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (EnumPrintersW(flags, nullptr, 4, bytes.data(), DWORD(bytes.size()), &needed, &count)) {
            vector<wstring> names;
            auto data = reinterpret_cast<const PRINTER_INFO_4W *>(bytes.data());
            for (DWORD i = 0; i < count; ++i)
                if (data[i].pPrinterName && *data[i].pPrinterName)
                    names.emplace_back(data[i].pPrinterName);
            return names;
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || !needed || needed > 32 * 1024 * 1024)
            unavailable();
        bytes.resize(needed);
    }
    unavailable();
}

struct Queue {
    HANDLE handle = nullptr;
    wstring name, port;
    explicit Queue(wstring installedName) : name(std::move(installedName)) {
        if (!OpenPrinterW(name.data(), &handle, nullptr))
            unavailable();
    }
    Queue(const Queue &) = delete;
    ~Queue() { ClosePrinter(handle); }
    void loadPort() {
        DWORD bytes = 0;
        GetPrinterW(handle, 5, nullptr, 0, &bytes);
        if (!bytes || bytes > 1024 * 1024)
            unavailable();
        vector<BYTE> buf(bytes);
        if (!GetPrinterW(handle, 5, buf.data(), bytes, &bytes))
            unavailable();
        auto info = reinterpret_cast<const PRINTER_INFO_5W *>(buf.data());
        if (info->pPortName)
            port = info->pPortName;
    }
    int query(WORD key, LPWSTR buffer = nullptr) const {
        return DeviceCapabilitiesW(name.c_str(), port.c_str(), key, buffer, nullptr);
    }
    template <class T> vector<T> list(WORD key) const {
        // DeviceCapabilities has no output-length parameter. Allow room for
        // driver list changes between the count and retrieval calls.
        constexpr int limit = 65536;
        int count = query(key);
        if (count <= 0 || count > limit)
            return {};
        vector<T> data(limit);
        int n = query(key, reinterpret_cast<LPWSTR>(data.data()));
        if (n <= 0 || n > limit)
            return {};
        data.resize(n);
        return data;
    }
    // Ask GDI for a temporary information context; never change queue defaults.
    J margins(Size requested) {
        auto n = DocumentPropertiesW(nullptr, handle, name.data(), nullptr, nullptr, 0);
        if (n < int(sizeof(DEVMODEW)) || n > 1024 * 1024)
            return nullptr;
        vector<BYTE> buf(n);
        auto mode = reinterpret_cast<DEVMODEW *>(buf.data());
        if (DocumentPropertiesW(nullptr, handle, name.data(), mode, nullptr, DM_OUT_BUFFER) != IDOK)
            return nullptr;
        auto forms = list<POINT>(DC_PAPERSIZE);
        auto ids = list<WORD>(DC_PAPERS);
        auto w = lround(min(requested.w, requested.h) * 10),
             h = lround(max(requested.w, requested.h) * 10);
        mode->dmFields &= ~(DM_PAPERWIDTH | DM_PAPERLENGTH | DM_PAPERSIZE | DM_FORMNAME);
        mode->dmFields |= DM_ORIENTATION;
        mode->dmOrientation = requested.w > requested.h ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
        mode->dmPaperSize = 0;
        if (forms.size() == ids.size())
            for (size_t i = 0; i < forms.size(); ++i)
                if (forms[i].x == w && forms[i].y == h) {
                    mode->dmPaperSize = ids[i];
                    break;
                }
        if (mode->dmPaperSize)
            mode->dmFields |= DM_PAPERSIZE;
        else {
            mode->dmFields |= DM_PAPERWIDTH | DM_PAPERLENGTH;
            mode->dmPaperWidth = short(w);
            mode->dmPaperLength = short(h);
        }
        if (DocumentPropertiesW(nullptr, handle, name.data(), mode, mode,
                                DM_IN_BUFFER | DM_OUT_BUFFER) != IDOK)
            return nullptr;
        auto dc = CreateICW(L"WINSPOOL", name.c_str(), nullptr, mode);
        if (!dc)
            return nullptr;
        const int x = GetDeviceCaps(dc, LOGPIXELSX), y = GetDeviceCaps(dc, LOGPIXELSY);
        const int pw = GetDeviceCaps(dc, PHYSICALWIDTH), ph = GetDeviceCaps(dc, PHYSICALHEIGHT);
        const int l = GetDeviceCaps(dc, PHYSICALOFFSETX), t = GetDeviceCaps(dc, PHYSICALOFFSETY);
        const int aw = GetDeviceCaps(dc, HORZRES), ah = GetDeviceCaps(dc, VERTRES);
        DeleteDC(dc);
        if (x <= 0 || y <= 0 || aw <= 0 || ah <= 0 || l < 0 || t < 0 || pw < l + aw ||
            ph < t + ah || abs(25.4 * pw / x - requested.w) > .5 ||
            abs(25.4 * ph / y - requested.h) > .5)
            return nullptr;
        auto mm = [](int px, int dpi) { return round(px * 2540. / dpi) / 100; };
        return {mm(l, x), mm(t, y), mm(pw - l - aw, x), mm(ph - t - ah, y)};
    }
    DriverData read() const {
        DriverData data;
        data.duplex = query(DC_DUPLEX);
        data.color = query(DC_COLORDEVICE);
        int extent = query(DC_MAXEXTENT);
        if (extent > 0)
            data.maximum = {LOWORD(extent), HIWORD(extent)};
        for (auto point : list<POINT>(DC_PAPERSIZE))
            data.forms.emplace_back(point.x, point.y);
        for (const auto &name : list<array<wchar_t, 64>>(DC_MEDIATYPENAMES))
            data.media.push_back(
                toUtf8(wstring(name.begin(), find(name.begin(), name.end(), L'\0'))));
        for (auto kind : list<DWORD>(DC_MEDIATYPES)) {
            if (kind == DMMEDIA_STANDARD)
                data.standard = true;
            if (data.media.empty() && kind == DMMEDIA_GLOSSY)
                data.media.push_back("光面纸");
        }
        return data;
    }
};
} // namespace
} // namespace mp
#endif

namespace mp {
J queryPrinters(const J &request) {
    require(request.value("allow_printer_access", false), "printer access requires consent");
#ifdef _WIN32
    auto names = installed();
    if (!request.contains("device")) {
        J devices = arr();
        for (const auto &name : names)
            devices.push_back(toUtf8(name));
        return {{"devices", devices}};
    }
    // Never pass arbitrary UNC paths or printer server names to OpenPrinter.
    auto device = str(request, "device");
    for (const auto &name : names)
        if (toUtf8(name) == device) {
            Queue queue(name);
            queue.loadPort();
            auto result = queue.read().result(schema()["papers_mm"]);
            if (request.contains("paper")) {
                auto paper = dimensions(request["paper"]);
                auto area = queue.margins(paper);
                if (!area.is_null()) {
                    result["margins_mm"] = area;
                    result["paper_mm"] = paper.json();
                }
            }
            return result;
        }
    throw Failure("所选打印机已不在 Windows 打印机列表中，请重新授权并选择。", "printer_not_found",
                  3);
#else
    throw Failure("仅 Windows 支持从打印机驱动读取，请手动填写。", "unsupported_platform", 3);
#endif
}
} // namespace mp
