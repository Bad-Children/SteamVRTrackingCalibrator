#include "svt/logic/pose_transform.hpp"

#include <cmath>

namespace svt {
namespace {

Vec3 multiply(const Vec3& value, const AxisGain& gain) noexcept {
    return {value.x * gain.x, value.y * gain.y, value.z * gain.z};
}

Vec3 add(const Vec3& lhs, const Vec3& rhs) noexcept {
    return {lhs.x + rhs.x, lhs.y + rhs.y, lhs.z + rhs.z};
}

} // namespace

Pose applyTransform(const Pose& raw, const DeviceTransform& transform) noexcept {
    if (!transform.enabled || !raw.positionTracked) {
        return raw;
    }

    const Vec3 displacement = raw.position - transform.reference;
    const Vec3 scaled = multiply(displacement, transform.gain);
    const Vec3 adjusted = add(add(transform.anchor, scaled), transform.offset);

    Pose result = raw;
    result.position = adjusted;
    // Velocity is derivative of position: the same per-axis gain applies.
    result.linearVelocity = multiply(raw.linearVelocity, transform.gain);
    return result;
}

void captureReference(DeviceTransform& transform, const Vec3& rawPosition) noexcept {
    transform.reference = rawPosition;
}

} // namespace svt
