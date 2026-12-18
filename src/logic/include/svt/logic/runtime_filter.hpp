#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <mutex>

#include "svt/logic/pose_transform.hpp"
#include "svt/config/profile_store.hpp"

namespace svt {

// Process-local application of the shared profile. Runtime modules instantiate
// exactly one of these.
//
// Zeroing: the first tracked pose for an active device (and the first pose
// after the overlay increments calibrationGeneration) becomes the new local
// reference/anchor. reported = anchor + gain * (raw - reference) + offset.
//
// Live gain edits are continuous: changing any gain re-anchors that device at
// its last reported coordinate, so clicking + never teleports the HMD/hand.
// Future movement uses the new gain. Offset edits still deliberately add the
// offset delta. Turning the master or a device off passes raw through.
//
// When Profile::syncControllersToHmd is true, the HMD's artificial
// translational delta (filtered - raw, including its fixed offset) is added to
// both controllers. Their relative physical offset to the HMD is preserved.
class RuntimeFilter {
  public:
    explicit RuntimeFilter(std::filesystem::path configPath = defaultConfigPath())
        : m_store(std::move(configPath)) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_store.reloadIfChanged();
    }

    void poll(bool force = false) {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto now = std::chrono::steady_clock::now();
        if (!force && now - m_lastPoll < std::chrono::milliseconds(50)) {
            return;
        }
        m_lastPoll = now;
        m_store.reloadIfChanged();
    }

    Pose filter(DeviceRole role, const Pose& raw) {
        std::lock_guard<std::mutex> lock(m_mutex);
        const Profile& profile = m_store.profile();
        if (!profile.enabled) {
            resetAll();
            return raw;
        }
        if (!raw.positionTracked) {
            return raw;
        }

        const std::size_t index = static_cast<std::size_t>(role);
        Pose own = applyOwn(raw, m_state[index], deviceFor(profile, role).transform, profile.calibrationGeneration);
        if (role == DeviceRole::HeadMountedDisplay) {
            m_hmdSyncPosition = own.position - raw.position;
            m_hmdSyncVelocity = own.linearVelocity - raw.linearVelocity;
            m_hmdSyncGeneration = profile.calibrationGeneration;
            return own;
        }
        if (profile.syncControllersToHmd && m_hmdSyncGeneration == profile.calibrationGeneration) {
            own.position = own.position + m_hmdSyncPosition;
            own.linearVelocity = own.linearVelocity + m_hmdSyncVelocity;
        }
        return own;
    }

    bool enabled() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_store.profile().enabled;
    }

    Profile snapshot() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_store.profile();
    }

    std::filesystem::path path() const { return m_store.path(); }

  private:
    struct DeviceState {
        bool initialized = false;
        bool haveLast = false;
        int generation = -1;
        Vec3 reference;
        Vec3 anchor;
        AxisGain appliedGain;
        Vec3 appliedOffset;
        Vec3 lastRaw;
        Vec3 lastOwnPosition;
    };

    static const DeviceProfile& deviceFor(const Profile& p, DeviceRole role) {
        switch (role) {
        case DeviceRole::HeadMountedDisplay: return p.hmd;
        case DeviceRole::LeftController: return p.leftController;
        case DeviceRole::RightController: return p.rightController;
        }
        return p.hmd;
    }

    static bool sameGain(const AxisGain& a, const AxisGain& b) {
        return a.x == b.x && a.y == b.y && a.z == b.z;
    }

    void resetAll() {
        for (DeviceState& state : m_state) state = DeviceState{};
        m_hmdSyncPosition = {};
        m_hmdSyncVelocity = {};
        m_hmdSyncGeneration = -1;
    }

    static Pose applyOwn(const Pose& raw, DeviceState& state, const DeviceTransform& transform, int generation) {
        if (!transform.enabled) {
            state = DeviceState{};
            return raw;
        }
        const bool continuing = state.initialized && state.generation == generation;
        if (!continuing) {
            state = DeviceState{};
            state.initialized = true;
            state.generation = generation;
            state.reference = raw.position;
            state.anchor = raw.position;
            state.appliedGain = transform.gain;
            state.appliedOffset = transform.offset;
        } else if (!sameGain(transform.gain, state.appliedGain) && state.haveLast) {
            // Keep the last reported coordinate continuous. The old fixed
            // offset is baked into the new anchor; a simultaneous offset edit
            // still contributes exactly (newOffset - oldOffset).
            state.reference = state.lastRaw;
            state.anchor = state.lastOwnPosition - state.appliedOffset;
        }

        DeviceTransform effective = transform;
        effective.enabled = true;
        effective.reference = state.reference;
        effective.anchor = state.anchor;
        const Pose result = applyTransform(raw, effective);

        state.appliedGain = transform.gain;
        state.appliedOffset = transform.offset;
        state.lastRaw = raw.position;
        state.lastOwnPosition = result.position;
        state.haveLast = true;
        return result;
    }

    mutable std::mutex m_mutex;
    ProfileStore m_store;
    std::array<DeviceState, 3> m_state{};
    Vec3 m_hmdSyncPosition;
    Vec3 m_hmdSyncVelocity;
    int m_hmdSyncGeneration = -1;
    std::chrono::steady_clock::time_point m_lastPoll{};
};

} // namespace svt
