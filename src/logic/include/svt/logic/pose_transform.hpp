#pragma once

#include <cstdint>

namespace svt {

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    constexpr Vec3 operator+(const Vec3& rhs) const noexcept { return {x + rhs.x, y + rhs.y, z + rhs.z}; }
    constexpr Vec3 operator-(const Vec3& rhs) const noexcept { return {x - rhs.x, y - rhs.y, z - rhs.z}; }
};

struct Quat {
    // Same components as XrQuaternionf / OpenVR's HmdQuaternion_t.
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 1.0;
};

struct Pose {
    Vec3 position;
    Quat orientation;
    Vec3 linearVelocity;
    Vec3 angularVelocity;
    bool positionTracked = false;
    bool orientationTracked = false;
};

enum class DeviceRole : std::uint8_t {
    HeadMountedDisplay = 0,
    LeftController = 1,
    RightController = 2,
};

// Per-axis displacement gain. 1.0 is pass-through; 10.0 maps a 1 cm change
// in the physical reference space to a 10 cm change reported to the game.
struct AxisGain {
    double x = 1.0;
    double y = 1.0;
    double z = 1.0;
};

// Calibration model for one tracked device:
//
//   reported.position = anchor + gain * (raw.position - reference) + offset
//
// reference is the physical pose captured at calibration time. anchor is the
// position reported for that same physical pose and therefore also provides
// static baseline correction. Offsets are applied after gain.
//
// Orientation is passed through unchanged. A future angular calibration can
// be added independently without changing this translational contract.
struct DeviceTransform {
    Vec3 reference;
    Vec3 anchor;
    AxisGain gain;
    Vec3 offset;
    bool enabled = true;
};

// Returns a pose that is safe to hand to a game. Translation and linear
// velocity are scaled consistently; orientation, angular velocity and the
// tracking flags are preserved. Untracked positions stay zero-like: the
// function does not invent tracking for an invalid pose.
Pose applyTransform(const Pose& raw, const DeviceTransform& transform) noexcept;

// Capture the current physical pose as the new zero-displacement reference.
// The reported anchor is left untouched, so moving the physical device to
// this pose maps it to the existing anchor.
void captureReference(DeviceTransform& transform, const Vec3& rawPosition) noexcept;

} // namespace svt
