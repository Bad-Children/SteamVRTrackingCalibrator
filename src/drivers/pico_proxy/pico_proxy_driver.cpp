// SteamVR-side PICO driver wrapper.
//
// vrserver loads THIS DLL through the normal external_drivers mechanism. We
// load PICO Connect's untouched driver_pico.dll from its original install
// directory and hand it a proxied IVRDriverContext. Its normal
// IVRServerDriverHost::TrackedDevicePoseUpdated calls therefore arrive here
// first. Only HMD/left/right controller translation and linear velocity are
// filtered; every other call (input, haptics, properties, hand tracking,
// video, audio, ...) is forwarded synchronously unchanged.

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#define OPENVR_BUILD_STATIC
#include <openvr_driver.h>

#include "svt/config/profile_store.hpp"
#include "svt/logic/runtime_filter.hpp"

#ifndef SVT_PICO_DEFAULT_ORIGINAL_DLL
#define SVT_PICO_DEFAULT_ORIGINAL_DLL "D:/Program Files/PICO Connect/openvr_driver/bin/win64/driver_pico.dll"
#endif

namespace {

std::mutex g_logMutex;

bool traceEnabled() {
    wchar_t buf[16];
    const DWORD n = GetEnvironmentVariableW(L"SVT_PICO_PROXY_TRACE", buf, static_cast<DWORD>(std::size(buf)));
    return n > 0 && !(n == 1 && buf[0] == L'0');
}

std::filesystem::path logPath() {
    wchar_t buf[32768];
    const DWORD n = GetEnvironmentVariableW(L"SVT_PICO_PROXY_LOG", buf, static_cast<DWORD>(std::size(buf)));
    if (n > 0 && n < std::size(buf)) return std::filesystem::path(buf);
    try {
        return svt::defaultConfigPath().parent_path() / "pico_proxy_driver.log";
    } catch (...) {
        return std::filesystem::path("pico_proxy_driver.log");
    }
}

void logLine(const std::string& text) {
    try {
        std::lock_guard<std::mutex> lock(g_logMutex);
        static std::ofstream log{logPath(), std::ios::app};
        if (!log) return;
        SYSTEMTIME t{};
        GetLocalTime(&t);
        char ts[32];
        std::snprintf(ts, sizeof(ts), "%02u:%02u:%02u.%03u ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
        log << ts << text << '\n';
        log.flush();
    } catch (...) {
    }
}

std::wstring originalDriverPath(std::filesystem::path& dependencyDirectory) {
    wchar_t buf[32768];
    const DWORD n = GetEnvironmentVariableW(L"SVT_PICO_ORIGINAL_DRIVER", buf, static_cast<DWORD>(std::size(buf)));
    if (n > 0 && n < std::size(buf)) {
        const std::filesystem::path selected(buf);
        dependencyDirectory = selected.parent_path();
        return selected.wstring();
    }
    // Windows cannot reliably load two modules with the same basename
    // (driver_pico.dll) into one process. setup_pico_proxy.ps1 creates a
    // project-local symbolic link with a distinct basename that resolves to
    // PICO's untouched DLL, so PICO updates are followed automatically.
    HMODULE self = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&originalDriverPath), &self)) {
        wchar_t modulePath[32768];
        const DWORD length = GetModuleFileNameW(self, modulePath, static_cast<DWORD>(std::size(modulePath)));
        if (length > 0 && length < std::size(modulePath)) {
            const auto alias = std::filesystem::path(std::wstring(modulePath, length)).parent_path() /
                               L"driver_pico_original.dll";
            if (GetFileAttributesW(alias.c_str()) != INVALID_FILE_ATTRIBUTES) {
                // Development: alias is a symlink to PICO's DLL, so canonical
                // resolves to the genuine install bin directory containing
                // ps_*.dll. Installed fallback: alias is a copied file beside
                // the installer-copied dependency DLLs in our runtime bin.
                std::error_code ec;
                const auto resolved = std::filesystem::weakly_canonical(alias, ec);
                dependencyDirectory = (ec ? alias : resolved).parent_path();
                return alias.wstring();
            }
        }
    }
    const wchar_t* fallback = L"" SVT_PICO_DEFAULT_ORIGINAL_DLL;
    dependencyDirectory = std::filesystem::path(fallback).parent_path();
    return std::wstring(fallback);
}

std::string narrowAscii(const wchar_t* w) {
    if (!w) return {};
    std::string out;
    for (; *w; ++w) out.push_back(*w >= 0 && *w < 128 ? static_cast<char>(*w) : '?');
    return out;
}

std::string lowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

class ProviderProxy;
class DeviceProxy;

class FakeDriverContext final : public vr::IVRDriverContext {
  public:
    explicit FakeDriverContext(ProviderProxy* owner) : m_owner(owner) {}
    void* GetGenericInterface(const char* version, vr::EVRInitError* error = nullptr) override;
    vr::DriverHandle_t GetDriverHandle() override;

  private:
    ProviderProxy* m_owner;
};

class DeviceProxy final : public vr::ITrackedDeviceServerDriver {
  public:
    DeviceProxy(ProviderProxy* owner, const char* serial, vr::ETrackedDeviceClass cls, vr::ITrackedDeviceServerDriver* real);
    vr::EVRInitError Activate(uint32_t objectId) override;
    void Deactivate() override;
    void EnterStandby() override;
    void* GetComponent(const char* componentNameAndVersion) override;
    void DebugRequest(const char* request, char* responseBuffer, uint32_t responseBufferSize) override;
    vr::DriverPose_t GetPose() override;

    ProviderProxy* m_owner;
    std::string m_serial;
    vr::ETrackedDeviceClass m_deviceClass;
    vr::ITrackedDeviceServerDriver* m_real;
    std::atomic<int> m_index{-1};
    std::atomic<int> m_role{-1}; // -1 other/unknown, 0 HMD, 1 left, 2 right
};

class ServerHostProxy final : public vr::IVRServerDriverHost {
  public:
    explicit ServerHostProxy(ProviderProxy* owner) : m_owner(owner) {}
    bool TrackedDeviceAdded(const char* serial, vr::ETrackedDeviceClass cls, vr::ITrackedDeviceServerDriver* driver) override;
    void TrackedDevicePoseUpdated(uint32_t whichDevice, const vr::DriverPose_t& newPose, uint32_t poseStructSize) override;
    void VsyncEvent(double offset) override;
    void VendorSpecificEvent(uint32_t whichDevice, vr::EVREventType eventType, const vr::VREvent_Data_t& eventData,
                             double eventTimeOffset) override;
    bool IsExiting() override;
    bool PollNextEvent(vr::VREvent_t* event, uint32_t cbEvent) override;
    void GetRawTrackedDevicePoses(float predictedSecondsFromNow, vr::TrackedDevicePose_t* poses, uint32_t count) override;
    void RequestRestart(const char* localizedReason, const char* executableToStart, const char* arguments,
                        const char* workingDirectory) override;
    uint32_t GetFrameTimings(vr::Compositor_FrameTiming* timing, uint32_t frames) override;
    void SetDisplayEyeToHead(uint32_t whichDevice, const vr::HmdMatrix34_t& eyeToHeadLeft,
                             const vr::HmdMatrix34_t& eyeToHeadRight) override;
    void SetDisplayProjectionRaw(uint32_t whichDevice, const vr::HmdRect2_t& eyeLeft, const vr::HmdRect2_t& eyeRight) override;
    void SetRecommendedRenderTargetSize(uint32_t whichDevice, uint32_t width, uint32_t height) override;

  private:
    ProviderProxy* m_owner;
};

class ProviderProxy final : public vr::IServerTrackedDeviceProvider {
  public:
    explicit ProviderProxy(vr::IServerTrackedDeviceProvider* real)
        : m_real(real), m_context(this), m_host(this), m_trace(traceEnabled()) {}

    vr::EVRInitError Init(vr::IVRDriverContext* realContext) override;
    void Cleanup() override;
    const char* const* GetInterfaceVersions() override;
    void RunFrame() override;
    bool ShouldBlockStandbyMode() override;
    void EnterStandby() override;
    void LeaveStandby() override;

    DeviceProxy* addDevice(const char* serial, vr::ETrackedDeviceClass cls, vr::ITrackedDeviceServerDriver* real);
    DeviceProxy* findDevice(uint32_t index);
    void bindIndex(uint32_t index, DeviceProxy* device);
    void unbindIndex(uint32_t index, DeviceProxy* device);
    int detectRole(DeviceProxy* device, uint32_t index);
    vr::IVRDriverContext* realContext() const { return m_realContext; }
    vr::IVRServerDriverHost* realHost() const { return m_realHost; }

    vr::IServerTrackedDeviceProvider* m_real;
    vr::IVRDriverContext* m_realContext = nullptr;
    vr::IVRServerDriverHost* m_realHost = nullptr;
    FakeDriverContext m_context;
    ServerHostProxy m_host;
    svt::RuntimeFilter m_filter;
    std::mutex m_mutex;
    std::vector<std::unique_ptr<DeviceProxy>> m_devices;
    std::unordered_map<uint32_t, DeviceProxy*> m_byIndex;
    int m_nextControllerFallback = 0;
    std::array<std::atomic<int>, 3> m_loggedPoses{};
    std::array<std::atomic<unsigned long long>, 3> m_lastPoseLogTick{};
    const bool m_trace;
};

void* FakeDriverContext::GetGenericInterface(const char* version, vr::EVRInitError* error) {
    if (!version) {
        if (error) *error = vr::VRInitError_Init_InterfaceNotFound;
        return nullptr;
    }
    if (std::strcmp(version, vr::IVRServerDriverHost_Version) == 0) {
        logLine(std::string("backend requested ") + version + " -> proxy host");
        if (error) *error = vr::VRInitError_None;
        return &m_owner->m_host;
    }
    if (error) *error = vr::VRInitError_None;
    void* result = m_owner->m_realContext ? m_owner->m_realContext->GetGenericInterface(version, error) : nullptr;
    logLine(std::string("backend requested ") + version + " -> forwarded " + (result ? "non-null" : "null"));
    return result;
}

vr::DriverHandle_t FakeDriverContext::GetDriverHandle() {
    return m_owner->m_realContext ? m_owner->m_realContext->GetDriverHandle() : vr::k_ulInvalidDriverHandle;
}

DeviceProxy::DeviceProxy(ProviderProxy* owner, const char* serial, vr::ETrackedDeviceClass cls,
                         vr::ITrackedDeviceServerDriver* real)
    : m_owner(owner), m_serial(serial ? serial : ""), m_deviceClass(cls), m_real(real), m_role(cls == vr::TrackedDeviceClass_HMD ? 0 : -1) {}

vr::EVRInitError DeviceProxy::Activate(uint32_t objectId) {
    m_index.store(static_cast<int>(objectId));
    logLine("activate driver-owned device index=" + std::to_string(objectId) + " class=" +
            std::to_string(static_cast<int>(m_deviceClass)) + " serial=" + m_serial);
    const vr::EVRInitError result = m_real ? m_real->Activate(objectId) : vr::VRInitError_Init_InterfaceNotFound;
    if (m_deviceClass == vr::TrackedDeviceClass_HMD) {
        m_owner->bindIndex(objectId, this);
    } else if (m_deviceClass == vr::TrackedDeviceClass_Controller) {
        const int role = m_owner->detectRole(this, objectId);
        if (role >= 0) {
            m_role.store(role);
            m_owner->bindIndex(objectId, this);
            logLine("controller role index=" + std::to_string(objectId) + " role=" +
                    (role == 1 ? std::string("left") : role == 2 ? std::string("right") : std::string("other")));
        }
    }
    return result;
}

void DeviceProxy::Deactivate() {
    const int id = m_index.load();
    if (id >= 0) m_owner->unbindIndex(static_cast<uint32_t>(id), this);
    m_index.store(-1);
    if (m_real) m_real->Deactivate();
}
void DeviceProxy::EnterStandby() {
    if (m_real) m_real->EnterStandby();
}
void* DeviceProxy::GetComponent(const char* name) {
    return m_real ? m_real->GetComponent(name) : nullptr;
}
void DeviceProxy::DebugRequest(const char* request, char* responseBuffer, uint32_t responseBufferSize) {
    if (m_real) m_real->DebugRequest(request, responseBuffer, responseBufferSize);
}
vr::DriverPose_t DeviceProxy::GetPose() {
    return m_real ? m_real->GetPose() : vr::DriverPose_t{};
}

bool ServerHostProxy::TrackedDeviceAdded(const char* serial, vr::ETrackedDeviceClass cls, vr::ITrackedDeviceServerDriver* driver) {
    if (!driver || !m_owner->realHost()) {
        return m_owner->realHost() && m_owner->realHost()->TrackedDeviceAdded(serial, cls, driver);
    }
    DeviceProxy* proxy = m_owner->addDevice(serial, cls, driver);
    const bool accepted = m_owner->realHost()->TrackedDeviceAdded(serial, cls, proxy);
    logLine(std::string("TrackedDeviceAdded serial=") + (serial ? serial : "") + " class=" +
            std::to_string(static_cast<int>(cls)) + " accepted=" + (accepted ? "true" : "false"));
    return accepted;
}

void ServerHostProxy::TrackedDevicePoseUpdated(uint32_t whichDevice, const vr::DriverPose_t& newPose, uint32_t poseStructSize) {
    vr::IVRServerDriverHost* host = m_owner->realHost();
    if (!host) return;
    DeviceProxy* device = m_owner->findDevice(whichDevice);
    const int role = device ? device->m_role.load() : -1;
    if (role < 0) {
        host->TrackedDevicePoseUpdated(whichDevice, newPose, poseStructSize);
        return;
    }
    if (poseStructSize < sizeof(vr::DriverPose_t)) {
        logLine("pose struct smaller than expected; pass-through");
        host->TrackedDevicePoseUpdated(whichDevice, newPose, poseStructSize);
        return;
    }

    vr::DriverPose_t transformed = newPose;
    if (newPose.poseIsValid && newPose.deviceIsConnected) {
        svt::Pose raw;
        raw.position = {newPose.vecPosition[0], newPose.vecPosition[1], newPose.vecPosition[2]};
        raw.linearVelocity = {newPose.vecVelocity[0], newPose.vecVelocity[1], newPose.vecVelocity[2]};
        raw.angularVelocity = {newPose.vecAngularVelocity[0], newPose.vecAngularVelocity[1], newPose.vecAngularVelocity[2]};
        raw.orientation = {newPose.qRotation.x, newPose.qRotation.y, newPose.qRotation.z, newPose.qRotation.w};
        raw.positionTracked = true;
        raw.orientationTracked = true;
        m_owner->m_filter.poll();
        const svt::Pose out = m_owner->m_filter.filter(static_cast<svt::DeviceRole>(role), raw);
        transformed.vecPosition[0] = out.position.x;
        transformed.vecPosition[1] = out.position.y;
        transformed.vecPosition[2] = out.position.z;
        transformed.vecVelocity[0] = out.linearVelocity.x;
        transformed.vecVelocity[1] = out.linearVelocity.y;
        transformed.vecVelocity[2] = out.linearVelocity.z;
        const unsigned long long nowTick = GetTickCount64();
        const int logIndex = m_owner->m_loggedPoses[role].fetch_add(1, std::memory_order_relaxed);
        if (logIndex < 3 || (m_owner->m_trace &&
                             nowTick - m_owner->m_lastPoseLogTick[role].load(std::memory_order_relaxed) >= 1000)) {
            const unsigned long long previous = m_owner->m_lastPoseLogTick[role].exchange(nowTick, std::memory_order_relaxed);
            if (logIndex < 3 || (m_owner->m_trace && nowTick - previous >= 1000)) {
                logLine("pose index=" + std::to_string(whichDevice) + " role=" + std::to_string(role) + " raw=(" +
                        std::to_string(raw.position.x) + "," + std::to_string(raw.position.y) + "," +
                        std::to_string(raw.position.z) + ") out=(" + std::to_string(out.position.x) + "," +
                        std::to_string(out.position.y) + "," + std::to_string(out.position.z) + ")");
            }
        }
    }
    host->TrackedDevicePoseUpdated(whichDevice, transformed, poseStructSize);
}

void ServerHostProxy::VsyncEvent(double offset) {
    if (m_owner->realHost()) m_owner->realHost()->VsyncEvent(offset);
}
void ServerHostProxy::VendorSpecificEvent(uint32_t whichDevice, vr::EVREventType eventType, const vr::VREvent_Data_t& data,
                                         double eventTimeOffset) {
    if (m_owner->realHost()) m_owner->realHost()->VendorSpecificEvent(whichDevice, eventType, data, eventTimeOffset);
}
bool ServerHostProxy::IsExiting() {
    return m_owner->realHost() && m_owner->realHost()->IsExiting();
}
bool ServerHostProxy::PollNextEvent(vr::VREvent_t* event, uint32_t cbEvent) {
    return m_owner->realHost() && m_owner->realHost()->PollNextEvent(event, cbEvent);
}
void ServerHostProxy::GetRawTrackedDevicePoses(float predictedSecondsFromNow, vr::TrackedDevicePose_t* poses, uint32_t count) {
    if (m_owner->realHost()) m_owner->realHost()->GetRawTrackedDevicePoses(predictedSecondsFromNow, poses, count);
}
void ServerHostProxy::RequestRestart(const char* reason, const char* exe, const char* args, const char* cwd) {
    if (m_owner->realHost()) m_owner->realHost()->RequestRestart(reason, exe, args, cwd);
}
uint32_t ServerHostProxy::GetFrameTimings(vr::Compositor_FrameTiming* timing, uint32_t frames) {
    return m_owner->realHost() ? m_owner->realHost()->GetFrameTimings(timing, frames) : 0;
}
void ServerHostProxy::SetDisplayEyeToHead(uint32_t whichDevice, const vr::HmdMatrix34_t& left, const vr::HmdMatrix34_t& right) {
    if (m_owner->realHost()) m_owner->realHost()->SetDisplayEyeToHead(whichDevice, left, right);
}
void ServerHostProxy::SetDisplayProjectionRaw(uint32_t whichDevice, const vr::HmdRect2_t& left, const vr::HmdRect2_t& right) {
    if (m_owner->realHost()) m_owner->realHost()->SetDisplayProjectionRaw(whichDevice, left, right);
}
void ServerHostProxy::SetRecommendedRenderTargetSize(uint32_t whichDevice, uint32_t width, uint32_t height) {
    if (m_owner->realHost()) m_owner->realHost()->SetRecommendedRenderTargetSize(whichDevice, width, height);
}

vr::EVRInitError ProviderProxy::Init(vr::IVRDriverContext* realContext) {
    if (!realContext || !m_real) return vr::VRInitError_Init_InterfaceNotFound;
    m_realContext = realContext;
    vr::EVRInitError err = vr::VRInitError_None;
    m_realHost = static_cast<vr::IVRServerDriverHost*>(realContext->GetGenericInterface(vr::IVRServerDriverHost_Version, &err));
    if (!m_realHost) {
        logLine("real SteamVR driver host unavailable error=" + std::to_string(static_cast<int>(err)));
        return vr::VRInitError_Init_InterfaceNotFound;
    }
    logLine("provider Init: forwarding wrapped driver context to original PICO driver");
    const vr::EVRInitError result = m_real->Init(&m_context);
    logLine(std::string("provider Init returned ") + std::to_string(static_cast<int>(result)));
    return result;
}
void ProviderProxy::Cleanup() {
    logLine("provider Cleanup");
    if (m_real) m_real->Cleanup();
}
const char* const* ProviderProxy::GetInterfaceVersions() {
    return m_real ? m_real->GetInterfaceVersions() : nullptr;
}
void ProviderProxy::RunFrame() {
    if (m_real) m_real->RunFrame();
}
bool ProviderProxy::ShouldBlockStandbyMode() {
    return m_real && m_real->ShouldBlockStandbyMode();
}
void ProviderProxy::EnterStandby() {
    if (m_real) m_real->EnterStandby();
}
void ProviderProxy::LeaveStandby() {
    if (m_real) m_real->LeaveStandby();
}

DeviceProxy* ProviderProxy::addDevice(const char* serial, vr::ETrackedDeviceClass cls, vr::ITrackedDeviceServerDriver* real) {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto device = std::make_unique<DeviceProxy>(this, serial, cls, real);
    DeviceProxy* ptr = device.get();
    m_devices.push_back(std::move(device));
    return ptr;
}
DeviceProxy* ProviderProxy::findDevice(uint32_t index) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_byIndex.find(index);
    return it == m_byIndex.end() ? nullptr : it->second;
}
void ProviderProxy::bindIndex(uint32_t index, DeviceProxy* device) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_byIndex[index] = device;
}
void ProviderProxy::unbindIndex(uint32_t index, DeviceProxy* device) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_byIndex.find(index);
    if (it != m_byIndex.end() && it->second == device) m_byIndex.erase(it);
}
int ProviderProxy::detectRole(DeviceProxy* device, uint32_t index) {
    vr::IVRProperties* props = nullptr;
    if (m_realContext) {
        vr::EVRInitError err = vr::VRInitError_None;
        props = static_cast<vr::IVRProperties*>(m_realContext->GetGenericInterface(vr::IVRProperties_Version, &err));
    }
    if (props) {
        const vr::PropertyContainerHandle_t container = props->TrackedDeviceToPropertyContainer(index);
        int32_t hint = vr::TrackedControllerRole_Invalid;
        vr::PropertyRead_t read{};
        read.prop = vr::Prop_ControllerRoleHint_Int32;
        read.pvBuffer = &hint;
        read.unBufferSize = sizeof(hint);
        const vr::ETrackedPropertyError readError = props->ReadPropertyBatch(container, &read, 1);
        if (readError == vr::TrackedProp_Success && read.eError == vr::TrackedProp_Success) {
            if (hint == vr::TrackedControllerRole_LeftHand) return 1;
            if (hint == vr::TrackedControllerRole_RightHand) return 2;
        }
        logLine("role property unavailable index=" + std::to_string(index) + " batchError=" +
                std::to_string(static_cast<int>(readError)) + " itemError=" + std::to_string(static_cast<int>(read.eError)) +
                " hint=" + std::to_string(hint));
    }
    const std::string serial = lowerAscii(device->m_serial);
    if (serial.find("left") != std::string::npos) return 1;
    if (serial.find("right") != std::string::npos) return 2;
    // Last-resort fallback for PICO's paired controllers when a SteamVR build
    // does not expose properties at Activate time. PICO registers left first.
    const int order = m_nextControllerFallback++;
    logLine("role property and serial inconclusive; controller registration order=" + std::to_string(order) +
            " serial=" + device->m_serial);
    return order == 0 ? 1 : order == 1 ? 2 : -1;
}

std::mutex g_factoryMutex;
HMODULE g_originalModule = nullptr;
ProviderProxy* g_wrappedProvider = nullptr;

} // namespace

extern "C" void* __cdecl HmdDriverFactory(const char* interfaceName, int* returnCode) {
    try {
        if (returnCode) *returnCode = vr::VRInitError_Init_InterfaceNotFound;
        if (!interfaceName) return nullptr;
        const bool isServerProvider = std::strcmp(interfaceName, vr::IServerTrackedDeviceProvider_Version) == 0;
        std::lock_guard<std::mutex> lock(g_factoryMutex);
        using Factory = void* (__cdecl*)(const char*, int*);
        Factory factory = nullptr;
        if (!g_originalModule) {
            std::filesystem::path dependencyDirectory;
            const std::filesystem::path original = originalDriverPath(dependencyDirectory);
            logLine("HmdDriverFactory loading original PICO driver: " + original.string());
            // Keep PICO's dependencies (ps_*.dll, parfait.dll, ...) resolvable
            // from the genuine install directory even though the backend is
            // loaded through our project-local alias.
            const auto added = AddDllDirectory(dependencyDirectory.c_str());
            DWORD loadFlags = LOAD_WITH_ALTERED_SEARCH_PATH;
            if (added) {
                loadFlags = LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_USER_DIRS | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;
            }
            g_originalModule = LoadLibraryExW(original.c_str(), nullptr, loadFlags);
            if (!g_originalModule) {
                const DWORD lastError = GetLastError();
                logLine("LoadLibraryExW failed error=" + std::to_string(lastError));
                return nullptr;
            }
        }
        factory = reinterpret_cast<Factory>(GetProcAddress(g_originalModule, "HmdDriverFactory"));
        if (!factory) {
            logLine("original driver has no HmdDriverFactory export");
            return nullptr;
        }
        if (g_wrappedProvider && isServerProvider) {
            if (returnCode) *returnCode = vr::VRInitError_None;
            return g_wrappedProvider;
        }
        int originalCode = vr::VRInitError_Init_InterfaceNotFound;
        void* originalObject = factory(interfaceName, &originalCode);
        if (!originalObject) {
            logLine(std::string("original HmdDriverFactory returned null for ") + interfaceName + " code=" +
                    std::to_string(originalCode));
            if (returnCode) *returnCode = originalCode;
            return nullptr;
        }
        if (!isServerProvider) {
            // PICO Connect also asks its driver for IVRWatchdogProvider_001
            // (used to wake/start SteamVR). This is not a pose provider: hand
            // the original object through untouched.
            logLine(std::string("HmdDriverFactory forwarded non-server interface ") + interfaceName + " non-null");
            return originalObject;
        }
        g_wrappedProvider = new ProviderProxy(static_cast<vr::IServerTrackedDeviceProvider*>(originalObject));
        if (returnCode) *returnCode = vr::VRInitError_None;
        logLine("original PICO provider loaded; returning wrapper provider");
        return g_wrappedProvider;
    } catch (const std::exception& e) {
        logLine(std::string("HmdDriverFactory exception: ") + e.what());
        if (returnCode) *returnCode = -1;
        return nullptr;
    } catch (...) {
        logLine("HmdDriverFactory unknown exception");
        if (returnCode) *returnCode = -1;
        return nullptr;
    }
}
