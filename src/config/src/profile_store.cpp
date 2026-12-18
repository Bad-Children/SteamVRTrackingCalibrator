#include "svt/config/profile_store.hpp"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <system_error>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace svt {
namespace {

int64_t stampOf(const std::filesystem::path& path) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(path, ec);
    if (ec) {
        return -1;
    }
    return static_cast<int64_t>(t.time_since_epoch().count());
}

} // namespace

std::filesystem::path defaultConfigPath() {
    if (const char* overridePath = std::getenv("SVT_CONFIG_PATH"); overridePath != nullptr && *overridePath != '\0') {
        return std::filesystem::path(overridePath);
    }
#ifdef _WIN32
    // Installed release copies must carry their runtime data with them instead
    // of pointing back to the developer's build/Release/data. Resolve relative
    // to the module containing this code: Overlay EXE -> <root>/data; PICO
    // wrapper DLL in pico_proxy_driver/bin/win64 -> three levels up -> <root>/data.
    static int moduleAnchor = 0;
    HMODULE self = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&moduleAnchor), &self)) {
        wchar_t moduleName[32768];
        const DWORD length = GetModuleFileNameW(self, moduleName, static_cast<DWORD>(std::size(moduleName)));
        if (length > 0 && length < std::size(moduleName)) {
            std::filesystem::path dir = std::filesystem::path(std::wstring(moduleName, length)).parent_path();
            if (dir.filename() == L"win64" && dir.parent_path().filename() == L"bin" &&
                dir.parent_path().parent_path().filename() == L"pico_proxy_driver") {
                return dir.parent_path().parent_path().parent_path() / "data" / "active_profile.json";
            }
            return dir / "data" / "active_profile.json";
        }
    }
#ifdef SVT_DEFAULT_CONFIG_PATH
    // Development builds keep runtime data under build/Release/data. A later
    // packaging build may override SVT_DATA_DIR when a real install path is chosen.
    return std::filesystem::path(SVT_DEFAULT_CONFIG_PATH);
#else
    return std::filesystem::path("active_profile.json");
#endif
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg != nullptr && *xdg != '\0') {
        return std::filesystem::path(xdg) / "SteamVRTrackingCalibrator" / "active_profile.json";
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        return std::filesystem::path(home) / ".config" / "SteamVRTrackingCalibrator" / "active_profile.json";
    }
    return std::filesystem::path("active_profile.json");
#endif
}

bool saveProfileFile(const std::filesystem::path& path, const Profile& profile, std::string* error) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            if (error) *error = "cannot create config directory: " + ec.message();
            return false;
        }
    }
    const std::filesystem::path tmp = path.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            if (error) *error = "cannot open temporary profile file for writing";
            return false;
        }
        const std::string text = serializeProfile(profile);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out) {
            if (error) *error = "writing profile failed";
            return false;
        }
    }
    // Windows' std::filesystem::rename does not replace an existing target.
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        if (error) *error = "cannot install profile: " + ec.message();
        return false;
    }
    if (error) error->clear();
    return true;
}

ProfileStore::ProfileStore(std::filesystem::path path) : m_path(std::move(path)) {}

bool ProfileStore::reloadIfChanged() {
    const int64_t stamp = stampOf(m_path);
    if (stamp < 0) {
        if (!m_loaded) {
            m_loaded = true;
            m_stamp = -1;
            m_profile = Profile{};
            m_error = "profile file does not exist; using safe defaults";
        }
        return false;
    }
    if (m_loaded && stamp == m_stamp) {
        return false;
    }
    m_loaded = true;
    m_stamp = stamp;
    std::ifstream in(m_path, std::ios::binary);
    if (!in) {
        m_error = "cannot open profile file";
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string why;
    auto parsed = parseProfile(text, &why);
    if (!parsed) {
        m_error = why;
        return false;
    }
    m_profile = std::move(*parsed);
    m_error.clear();
    return true;
}

bool ProfileStore::save(const Profile& profile, std::string* error) {
    Profile validated = profile;
    validated.schemaVersion = kProfileSchemaVersion;
    // Round-trip through the validating parser before touching the live file.
    std::string why;
    if (!parseProfile(serializeProfile(validated), &why)) {
        if (error) *error = why;
        m_error = std::move(why);
        return false;
    }
    std::string saveError;
    if (!saveProfileFile(m_path, validated, &saveError)) {
        if (error) *error = saveError;
        m_error = std::move(saveError);
        return false;
    }
    m_profile = std::move(validated);
    m_stamp = stampOf(m_path);
    m_loaded = true;
    m_error.clear();
    return true;
}

} // namespace svt
