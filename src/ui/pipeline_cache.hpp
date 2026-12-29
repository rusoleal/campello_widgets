#pragma once
// Where the compiled pipelines of an app's device are kept between runs
// (campello_gpu's Device::setPipelineCacheDirectory()).

#include <campello_gpu/device.hpp>

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace systems::leal::campello_widgets::detail
{
    // Windows: %LOCALAPPDATA%\<executable name>\pipelines
    // Linux:   $XDG_CACHE_HOME (or ~/.cache)/<executable name>/pipelines
    // Elsewhere empty: Metal's system keeps them itself, Android passes its
    // activity's folder.
    inline std::filesystem::path pipelineCacheFolder()
    {
        std::filesystem::path base, name;
#if defined(_WIN32)
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        name = std::filesystem::path(exe).stem();
        if (const wchar_t* data = _wgetenv(L"LOCALAPPDATA")) base = data;
#elif defined(__linux__) && !defined(__ANDROID__)
        std::error_code ignored;
        name = std::filesystem::read_symlink("/proc/self/exe", ignored).filename();
        if (const char* cache = std::getenv("XDG_CACHE_HOME"); cache != nullptr && *cache != '\0') {
            base = cache;
        } else if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
            base = std::filesystem::path(home) / ".cache";
        }
#endif
        return base.empty() || name.empty() ? std::filesystem::path() : base / name / "pipelines";
    }

    // Right after the device is made, before its first pipeline. The app may
    // set another folder, or none (""), on the device later.
    inline void keepPipelines(const std::shared_ptr<campello_gpu::Device>& device,
                              const std::filesystem::path& folder = pipelineCacheFolder())
    {
        if (!device || folder.empty()) return;
        try {
            device->setPipelineCacheDirectory(folder.string());
        } catch (const std::system_error&) {
            // A path this system's narrow encoding can't write: nothing is kept.
        }
    }
}
