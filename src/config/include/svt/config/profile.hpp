#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "svt/logic/pose_transform.hpp"

namespace svt {

inline constexpr int kProfileSchemaVersion = 1;

struct DeviceProfile {
    DeviceTransform transform;
};

struct Profile {
    int schemaVersion = kProfileSchemaVersion;
    std::string name = "default";
    // Master switch. It is deliberately OFF by default: installing the tools
    // must never change tracking until a user enables a profile.
    bool enabled = false;
    // Incremented by the overlay's "recalibrate zero" button. Each runtime
    // module captures the current physical pose as the new local reference
    // on the next tracked frame after it observes a new generation.
    int calibrationGeneration = 1;
    // When enabled, the artificial translation applied to the HMD is added to
    // both controllers, preserving their physical offset relative to the HMD.
    bool syncControllersToHmd = false;
    DeviceProfile hmd;
    DeviceProfile leftController;
    DeviceProfile rightController;
};

// JSON persistence for the pure-C++ core. File I/O and per-application
// profiles belong to the platform/control layer, not this library.
std::string serializeProfile(const Profile& profile);
std::optional<Profile> parseProfile(std::string_view json, std::string* error = nullptr);

} // namespace svt
