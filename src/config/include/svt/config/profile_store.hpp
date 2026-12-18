#pragma once

#include <filesystem>
#include <string>

#include "svt/config/profile.hpp"

namespace svt {

// The shared live profile. The overlay writes it; runtime modules poll it.
// SVT_CONFIG_PATH overrides the installed default for development/tests.
std::filesystem::path defaultConfigPath();

bool saveProfileFile(const std::filesystem::path& path, const Profile& profile, std::string* error = nullptr);

// Small polling wrapper around parseProfile/saveProfileFile. A partially
// written or invalid file never replaces the last valid in-memory profile.
class ProfileStore {
  public:
    explicit ProfileStore(std::filesystem::path path = defaultConfigPath());

    bool reloadIfChanged();
    bool save(const Profile& profile, std::string* error = nullptr);

    const Profile& profile() const noexcept { return m_profile; }
    const std::filesystem::path& path() const noexcept { return m_path; }
    const std::string& lastError() const noexcept { return m_error; }
    bool loadedOnce() const noexcept { return m_loaded; }

  private:
    std::filesystem::path m_path;
    Profile m_profile;
    std::string m_error;
    std::int64_t m_stamp = -1;
    bool m_loaded = false;
};

} // namespace svt
