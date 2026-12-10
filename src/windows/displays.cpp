// Displays on Windows (FULLSCREEN_DISPLAYS_PROPOSAL.md): the monitors
// (EnumDisplayMonitors), their names and whether they are a laptop's panel
// (QueryDisplayConfig), ids from each monitor's EDID, and changes from a
// hidden window that hears WM_DISPLAYCHANGE and work-area changes.

#include "windows/displays_win32.hpp"
#include "ui/displays_platform.hpp"

#include <campello_widgets/ui/displays.hpp>

#include <shellscalingapi.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <vector>

namespace systems::leal::campello_widgets
{
    namespace
    {
        std::string utf8(const wchar_t* text)
        {
            if (!text || !*text) return {};
            const int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
            if (n <= 1) return {};
            std::string out(static_cast<size_t>(n - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), n, nullptr, nullptr);
            return out;
        }

        /// What QueryDisplayConfig says about the monitor a GDI device shows on.
        struct Target
        {
            std::wstring  gdi_name;   ///< "\\.\DISPLAY1": MONITORINFOEX::szDevice
            std::wstring  friendly;   ///< "DELL U2720Q"
            std::wstring  device_path;
            std::uint32_t vendor   = 0;
            std::uint32_t product  = 0;
            std::uint32_t target   = 0;  ///< the connector's target id
            bool          internal = false;
        };

        std::vector<Target> targets()
        {
            std::vector<Target> out;
            UINT32 path_count = 0, mode_count = 0;
            if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS)
                return out;
            std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
            std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
            if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(),
                                   nullptr) != ERROR_SUCCESS)
                return out;
            paths.resize(path_count);
            for (const auto& path : paths)
            {
                DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
                source.header.type      = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
                source.header.size      = sizeof source;
                source.header.adapterId = path.sourceInfo.adapterId;
                source.header.id        = path.sourceInfo.id;
                DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
                target.header.type      = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
                target.header.size      = sizeof target;
                target.header.adapterId = path.targetInfo.adapterId;
                target.header.id        = path.targetInfo.id;
                if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS ||
                    DisplayConfigGetDeviceInfo(&target.header) != ERROR_SUCCESS)
                    continue;
                Target t;
                t.gdi_name    = source.viewGdiDeviceName;
                t.friendly    = target.monitorFriendlyDeviceName;
                t.device_path = target.monitorDevicePath;
                t.target      = path.targetInfo.id;
                if (target.flags.edidIdsValid)
                {
                    t.vendor  = target.edidManufactureId;
                    t.product = target.edidProductCodeId;
                }
                const auto tech = target.outputTechnology;
                t.internal = tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL ||
                             tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED ||
                             tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED;
                // Mirrored displays share a source: the first target names it.
                const bool seen = std::any_of(out.begin(), out.end(),
                                              [&](const Target& o) { return o.gdi_name == t.gdi_name; });
                if (!seen) out.push_back(std::move(t));
            }
            return out;
        }

        /// The monitor's EDID, from its device's registry key. A device path
        /// "\\?\DISPLAY#DEL40B4#5&2c3f&0&UID4353#{guid}" is the device
        /// instance "DISPLAY\DEL40B4\5&2c3f&0&UID4353".
        std::vector<BYTE> edid(const std::wstring& device_path)
        {
            std::wstring instance = device_path;
            if (instance.rfind(L"\\\\?\\", 0) == 0) instance.erase(0, 4);
            if (const auto guid = instance.rfind(L"#{"); guid != std::wstring::npos) instance.erase(guid);
            std::replace(instance.begin(), instance.end(), L'#', L'\\');
            if (instance.empty()) return {};
            const std::wstring key = L"SYSTEM\\CurrentControlSet\\Enum\\" + instance + L"\\Device Parameters";
            DWORD size = 0;
            if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"EDID", RRF_RT_REG_BINARY, nullptr, nullptr, &size) !=
                    ERROR_SUCCESS ||
                size < 128)
                return {};
            std::vector<BYTE> bytes(size);
            if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"EDID", RRF_RT_REG_BINARY, nullptr, bytes.data(),
                             &size) != ERROR_SUCCESS)
                return {};
            return bytes;
        }

        struct Monitor
        {
            HMONITOR       handle = nullptr;
            MONITORINFOEXW info{};
        };

        BOOL CALLBACK collectMonitor(HMONITOR handle, HDC, LPRECT, LPARAM data)
        {
            auto* monitors = reinterpret_cast<std::vector<Monitor>*>(data);
            Monitor m;
            m.handle          = handle;
            m.info.cbSize     = sizeof m.info;
            if (GetMonitorInfoW(handle, &m.info)) monitors->push_back(m);
            return TRUE;
        }

        /// Every monitor with its DisplayInfo, the primary first.
        std::vector<std::pair<Monitor, DisplayInfo>> monitors()
        {
            std::vector<Monitor> handles;
            EnumDisplayMonitors(nullptr, nullptr, collectMonitor, reinterpret_cast<LPARAM>(&handles));
            const auto all_targets = targets();

            std::vector<std::pair<Monitor, DisplayInfo>> out;
            for (const auto& m : handles)
            {
                DisplayInfo d;
                const Target* target = nullptr;
                for (const auto& t : all_targets)
                    if (t.gdi_name == m.info.szDevice) target = &t;

                // The id as on macOS: the EDID's vendor, product and serial
                // (bytes 8-15), so the same display keeps it on any port.
                std::uint32_t vendor = target ? target->vendor : 0;
                std::uint32_t product = target ? target->product : 0;
                std::uint32_t serial = 0;
                if (target)
                {
                    const auto e = edid(target->device_path);
                    if (e.size() >= 16)
                    {
                        vendor  = static_cast<std::uint32_t>(e[8] << 8 | e[9]);
                        product = static_cast<std::uint32_t>(e[10] | e[11] << 8);
                        serial  = static_cast<std::uint32_t>(e[12] | e[13] << 8 | e[14] << 16) |
                                  static_cast<std::uint32_t>(e[15]) << 24;
                    }
                }
                const std::uint32_t unit = target ? target->target : static_cast<std::uint32_t>(out.size());
                d.id = detail::hardwareDisplayId("win", vendor, product, serial, unit);
                d.name = target && !target->friendly.empty() ? utf8(target->friendly.c_str())
                                                              : utf8(m.info.szDevice);
                d.built_in = target && target->internal;
                d.primary  = (m.info.dwFlags & MONITORINFOF_PRIMARY) != 0;

                UINT dpi_x = 96, dpi_y = 96;
                if (FAILED(GetDpiForMonitor(m.handle, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y)) || dpi_x == 0) dpi_x = 96;
                d.device_pixel_ratio = static_cast<float>(dpi_x) / 96.0f;
                // Logical: the desktop's physical pixels over this display's
                // own scale ((0, 0) is the primary's top-left already).
                const float s = d.device_pixel_ratio;
                const auto logical = [s](const RECT& r) {
                    return Rect::fromLTWH(static_cast<float>(r.left) / s, static_cast<float>(r.top) / s,
                                          static_cast<float>(r.right - r.left) / s,
                                          static_cast<float>(r.bottom - r.top) / s);
                };
                d.bounds    = logical(m.info.rcMonitor);
                d.work_area = logical(m.info.rcWork);

                DEVMODEW mode{};
                mode.dmSize = sizeof mode;
                if (EnumDisplaySettingsW(m.info.szDevice, ENUM_CURRENT_SETTINGS, &mode))
                {
                    d.pixel_width  = mode.dmPelsWidth;
                    d.pixel_height = mode.dmPelsHeight;
                    if (mode.dmDisplayFrequency > 1) d.refresh_hz = static_cast<float>(mode.dmDisplayFrequency);
                }
                else
                {
                    d.pixel_width  = static_cast<uint32_t>(m.info.rcMonitor.right - m.info.rcMonitor.left);
                    d.pixel_height = static_cast<uint32_t>(m.info.rcMonitor.bottom - m.info.rcMonitor.top);
                }
                out.emplace_back(m, std::move(d));
            }
            std::stable_partition(out.begin(), out.end(), [](const auto& p) { return p.second.primary; });
            return out;
        }

        // --- Changes ---------------------------------------------------------

        constexpr UINT_PTR kSettleTimer = 1;
        constexpr UINT     kSettleMs    = 250;  // one notice per burst (a monitor waking sends several)

        std::function<void()>& changed()
        {
            static std::function<void()> callback;
            return callback;
        }

        LRESULT CALLBACK watchProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
        {
            switch (msg)
            {
            case WM_DISPLAYCHANGE:
            case WM_DPICHANGED:
                SetTimer(hwnd, kSettleTimer, kSettleMs, nullptr);
                return 0;
            case WM_SETTINGCHANGE:
                if (wparam == SPI_SETWORKAREA) SetTimer(hwnd, kSettleTimer, kSettleMs, nullptr);
                break;
            case WM_TIMER:
                if (wparam == kSettleTimer)
                {
                    KillTimer(hwnd, kSettleTimer);
                    if (auto& callback = changed()) callback();
                    return 0;
                }
                break;
            default: break;
            }
            return DefWindowProcW(hwnd, msg, wparam, lparam);
        }
    } // namespace

    std::vector<DisplayInfo> detail::platformDisplays()
    {
        std::vector<DisplayInfo> out;
        for (auto& [monitor, info] : monitors()) out.push_back(std::move(info));
        return out;
    }

    void detail::platformWatchDisplays(std::function<void()> on_changed)
    {
        changed() = std::move(on_changed);
        static HWND watcher = nullptr;
        if (watcher) return;
        WNDCLASSW wc{};
        wc.lpfnWndProc   = watchProc;
        wc.hInstance     = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"CampelloWidgetsDisplays";
        RegisterClassW(&wc);
        // A hidden top-level window: message-only windows get no broadcasts
        // (WM_DISPLAYCHANGE, WM_SETTINGCHANGE).
        watcher = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                                  wc.hInstance, nullptr);
    }

    std::optional<win32::MonitorRects> win32::monitorForDisplay(const std::string& id)
    {
        if (id.empty()) return std::nullopt;
        for (auto& [monitor, info] : monitors())
        {
            if (info.id != id) continue;
            MonitorRects r;
            r.monitor   = monitor.handle;
            r.bounds    = monitor.info.rcMonitor;
            r.work_area = monitor.info.rcWork;
            return r;
        }
        return std::nullopt;
    }

    std::string win32::displayIdForMonitor(HMONITOR handle)
    {
        for (auto& [monitor, info] : monitors())
            if (monitor.handle == handle) return info.id;
        return {};
    }
} // namespace systems::leal::campello_widgets
