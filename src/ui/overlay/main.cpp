// SteamVR Tracking Calibrator - OVRAS-style in-headset dashboard overlay.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <openvr.h>
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "svt/config/profile.hpp"
#include "svt/config/profile_store.hpp"
#include "svt/config/gain_input_config.hpp"

using Microsoft::WRL::ComPtr;
using namespace svt;

namespace {
constexpr int kWidth = 1280;
constexpr int kHeight = 900;
constexpr const char* kOverlayKey = "svt.tracking-calibrator.dashboard";
std::ofstream g_log;
std::atomic<bool> g_stopRequested{false};

struct GainHoldState {
    enum class Phase { Idle, PressPending, Holding };
    ImGuiID itemId = 0;
    int direction = 0;
    Phase phase = Phase::Idle;
    double startTime = 0.0;
    double releaseSeenTime = 0.0;
    bool hasReleaseSeen = false;
    double tickAccumulator = 0.0;
};

std::unordered_map<const double*, GainHoldState> g_gainHolds;

long long growthUnitMultiplier(double heldSeconds, const GainInputConfig& config) {
    const double exponent = std::min(60.0, std::max(0.0, config.growthExponent * std::max(0.0, heldSeconds)));
    const double value = std::exp(exponent);
    if (!std::isfinite(value) || value >= 1.0e12) return 1000000000000LL;
    return std::max(1LL, static_cast<long long>(std::llround(value)));
}

// Button-driven edits always live on the initialStep grid. This also snaps
// legacy accumulated decimals to the nearest grid point on the first click.
double roundedButtonValue(long long units, double initialStep) {
    const double value = static_cast<double>(units) * initialStep;
    return std::clamp(std::round(value * 1.0e6) / 1.0e6, -100.0, 100.0);
}

bool addGainUnits(double& gain, int direction, long long units, const GainInputConfig& config) {
    const long long maxUnits = static_cast<long long>(std::floor(100.0 / config.initialStep + 1.0e-9));
    long long current = std::clamp(static_cast<long long>(std::llround(gain / config.initialStep)), -maxUnits, maxUnits);
    long long next = current;
    if (direction > 0) {
        next = units >= maxUnits - current ? maxUnits : current + units;
    } else {
        next = units >= current + maxUnits ? -maxUnits : current - units;
    }
    const double result = roundedButtonValue(next, config.initialStep);
    if (result == gain) return false;
    gain = result;
    return true;
}

bool normalizeGainsToGrid(Profile& profile, double initialStep) {
    bool changed = false;
    for (DeviceProfile* d : {&profile.hmd, &profile.leftController, &profile.rightController}) {
        for (double* gain : {&d->transform.gain.x, &d->transform.gain.y, &d->transform.gain.z}) {
            const long long maxUnits = static_cast<long long>(std::floor(100.0 / initialStep + 1.0e-9));
            const long long units = std::clamp(static_cast<long long>(std::llround(*gain / initialStep)), -maxUnits, maxUnits);
            const double clean = roundedButtonValue(units, initialStep);
            if (clean != *gain) {
                *gain = clean;
                changed = true;
            }
        }
    }
    return changed;
}

BOOL WINAPI consoleControl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT || type == CTRL_SHUTDOWN_EVENT) {
        g_stopRequested = true;
        return TRUE;
    }
    return FALSE;
}

void logLine(const std::string& s) {
    if (g_log) { g_log << s << '\n'; g_log.flush(); }
    std::cout << s << '\n';
}

void addInputEvents(vr::VROverlayHandle_t overlay, ImGuiIO& io) {
    vr::VREvent_t ev{};
    static int movesLogged = 0;
    while (vr::VROverlay()->PollNextOverlayEvent(overlay, &ev, sizeof(ev))) {
        switch (ev.eventType) {
        case vr::VREvent_MouseMove:
        {
            // SetOverlayMouseScale(kWidth,kHeight): SteamVR normally reports
            // GL-space pixel coordinates (origin bottom-left). Be tolerant of
            // runtimes that report normalised 0..1 coordinates instead.
            const float rawX = ev.data.mouse.x;
            const float rawY = ev.data.mouse.y;
            const bool pixels = rawX > 1.5f || rawY > 1.5f;
            const float x = pixels ? rawX : rawX * kWidth;
            const float y = pixels ? (kHeight - rawY) : (1.0f - rawY) * kHeight;
            if (movesLogged < 6) {
                logLine("input MouseMove raw=(" + std::to_string(rawX) + "," + std::to_string(rawY) + ") -> (" + std::to_string(x) + "," + std::to_string(y) + ")");
                ++movesLogged;
            }
            io.AddMousePosEvent(x, y);
            break;
        }
        case vr::VREvent_MouseButtonDown:
            logLine("input MouseButtonDown button=" + std::to_string(ev.data.mouse.button) + " at (" + std::to_string(ev.data.mouse.x) + "," + std::to_string(ev.data.mouse.y) + ")");
            if (ev.data.mouse.button == vr::VRMouseButton_Left) io.AddMouseButtonEvent(0, true);
            break;
        case vr::VREvent_MouseButtonUp:
            logLine("input MouseButtonUp button=" + std::to_string(ev.data.mouse.button));
            if (ev.data.mouse.button == vr::VRMouseButton_Left) io.AddMouseButtonEvent(0, false);
            break;
        case vr::VREvent_ScrollDiscrete:
        case vr::VREvent_ScrollSmooth:
            io.AddMouseWheelEvent(ev.data.scroll.xdelta, ev.data.scroll.ydelta);
            break;
        case vr::VREvent_MouseLeave:
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            break;
        default: break;
        }
    }
}

const char* roleTitle(DeviceRole r) {
    switch (r) {
    case DeviceRole::HeadMountedDisplay: return "头显 HMD";
    case DeviceRole::LeftController: return "左手柄 Left";
    case DeviceRole::RightController: return "右手柄 Right";
    }
    return "";
}

DeviceProfile& device(Profile& p, DeviceRole r) {
    if (r == DeviceRole::HeadMountedDisplay) return p.hmd;
    if (r == DeviceRole::LeftController) return p.leftController;
    return p.rightController;
}

bool editGain(const char* label, double& value, bool& changed, const GainInputConfig& config) {
    bool localChanged = false;
    ImGui::PushID(label);
    double v = value;
    const float height = ImGui::GetFrameHeight();
    const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
    // No built-in step buttons: typing still works, while the custom -/+
    // buttons below implement single click 0.005 and accelerated hold.
    ImGui::SetNextItemWidth(std::max(60.0f, 220.0f - 2.0f * (height + spacing)));
    if (ImGui::InputDouble("##value", &v, 0.0, 0.0, "%.3f")) {
        value = std::clamp(v, -100.0, 100.0);
        changed = true;
        localChanged = true;
        g_gainHolds.erase(&value);
    }
    struct Press {
        bool active = false;
        bool activated = false;
        bool clicked = false;
        ImGuiID id = 0;
    };
    auto drawButton = [&](const char* caption) {
        ImGui::SameLine(0, spacing);
        Press p;
        p.clicked = ImGui::Button(caption, ImVec2(height, height));
        p.active = ImGui::IsItemActive();
        p.activated = ImGui::IsItemActivated();
        p.id = ImGui::GetItemID();
        if (ImGui::IsItemHovered() || p.active) {
            ImGui::SetTooltip("按下立即加 %.4f 并立刻反馈；同一轮抖动/重复触发会合并，松开稳定 %.0f ms 才结束这一轮。\n按住 %.0f ms 后进入加速；步长始终是初始步进的整数倍。\n当前配置：初始步进 %.4f，增长指数 %.5f/s，约 10 秒 1.000→10.000",
                              config.initialStep, config.debounceSeconds * 1000.0, config.holdStartDelaySeconds * 1000.0,
                              config.initialStep, config.growthExponent);
        }
        return p;
    };
    const Press minus = drawButton("-");
    const Press plus = drawButton("+");
    ImGui::SameLine(0, spacing);
    ImGui::TextUnformatted(label);

    GainHoldState& hold = g_gainHolds[&value];
    const double now = ImGui::GetTime();
    auto applyUnits = [&](int direction, long long units) {
        if (addGainUnits(value, direction, units, config)) {
            changed = true;
            localChanged = true;
        }
    };
    // Leading-edge feedback: a genuinely new press adds one initialStep
    // immediately. A reactivation of the same button during the gesture (for
    // example noisy trigger contact) resumes it and never adds another click.
    if (minus.activated || plus.activated) {
        const Press& pressed = minus.activated ? minus : plus;
        const int direction = minus.activated ? -1 : 1;
        if ((hold.phase == GainHoldState::Phase::PressPending || hold.phase == GainHoldState::Phase::Holding) &&
            hold.itemId == pressed.id && hold.direction == direction) {
            hold.hasReleaseSeen = false;
        } else {
            hold = GainHoldState{};
            hold.itemId = pressed.id;
            hold.direction = direction;
            hold.phase = GainHoldState::Phase::PressPending;
            hold.startTime = now;
            applyUnits(direction, 1);
        }
    }

    if (hold.phase == GainHoldState::Phase::Idle) {
        // Extremely short taps can be activated+released within one ImGui frame;
        // Button's return value covers those. Normal taps go through pending.
        if (minus.clicked || plus.clicked) {
            applyUnits(plus.clicked ? 1 : -1, 1);
        }
    } else {
        const bool active = hold.itemId == plus.id ? plus.active : hold.itemId == minus.id ? minus.active : false;
        if (hold.phase == GainHoldState::Phase::PressPending) {
            if (active) {
                hold.hasReleaseSeen = false;
                if (now - hold.startTime >= config.holdStartDelaySeconds) {
                    hold.phase = GainHoldState::Phase::Holding;
                    hold.tickAccumulator = 0.0;
                }
            } else {
                if (!hold.hasReleaseSeen) {
                    hold.hasReleaseSeen = true;
                    hold.releaseSeenTime = now;
                }
                if (now - hold.releaseSeenTime >= config.debounceSeconds) {
                    hold.phase = GainHoldState::Phase::Idle;
                }
            }
        } else { // Holding
            if (active) {
                hold.hasReleaseSeen = false;
                hold.tickAccumulator += ImGui::GetIO().DeltaTime * kGainHoldTickRate;
                while (hold.tickAccumulator >= 1.0) {
                    const double heldSeconds = std::max(0.0, now - hold.startTime);
                    applyUnits(hold.direction, growthUnitMultiplier(heldSeconds, config));
                    hold.tickAccumulator -= 1.0;
                }
            } else {
                if (!hold.hasReleaseSeen) {
                    hold.hasReleaseSeen = true;
                    hold.releaseSeenTime = now;
                }
                if (now - hold.releaseSeenTime >= config.debounceSeconds) {
                    hold.phase = GainHoldState::Phase::Idle;
                }
            }
        }
    }
    ImGui::PopID();
    return localChanged;
}

bool drawDevicePage(Profile& p, const GainInputConfig& gainConfig) {
    bool changed = false;
    if (ImGui::BeginTabBar("devices")) {
        for (DeviceRole role : {DeviceRole::HeadMountedDisplay, DeviceRole::LeftController, DeviceRole::RightController}) {
            if (ImGui::BeginTabItem(roleTitle(role))) {
                DeviceProfile& d = device(p, role);
                ImGui::TextDisabled("位移增益：1.0 为原样；10.0 表示真实移动 1 cm，游戏收到 10 cm。");
                ImGui::TextDisabled("改倍率从当前位置连续生效，不会把设备瞬移；只缩放位置，旋转保持原样。");
                ImGui::Spacing();
                if (ImGui::Checkbox("此设备应用倍率/偏移（关闭=本设备保持原样）", &d.transform.enabled)) changed = true;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("这是单个设备的开关，不是总开关。关闭后忽略本页的倍率和固定偏移；\n若全局勾选了“同步左右手柄”，头显的额外位移仍会同步给手柄。");
                ImGui::Spacing();
                ImGui::SeparatorText("增益倍率");
                ImGui::TextDisabled("加减按钮：单击 +/− %.4f；去抖 %.0f ms；按住 %.0f ms 后指数加速，步长始终为 %.4f 的整数倍（默认约10秒 1→10）。",
                                    gainConfig.initialStep, gainConfig.debounceSeconds * 1000.0, gainConfig.holdStartDelaySeconds * 1000.0,
                                    gainConfig.initialStep);
                changed |= editGain("左右 X 轴倍率", d.transform.gain.x, changed, gainConfig);
                changed |= editGain("上下 Y 轴倍率（下为负方向）", d.transform.gain.y, changed, gainConfig);
                changed |= editGain("前后 Z 轴倍率", d.transform.gain.z, changed, gainConfig);
                ImGui::Spacing();
                ImGui::SeparatorText("固定偏移（厘米，在放大之后叠加）");
                auto inputCm = [&](const char* label, double& valueMeters) {
                    double cm = valueMeters * 100.0;
                    ImGui::SetNextItemWidth(220.0f);
                    if (ImGui::InputDouble(label, &cm, 0.25, 2.5, "%.2f")) {
                        valueMeters = std::clamp(cm, -10000.0, 10000.0) / 100.0;
                        changed = true;
                    }
                };
                inputCm("X 偏移（厘米）", d.transform.offset.x);
                inputCm("Y 偏移（厘米，正数向上）", d.transform.offset.y);
                inputCm("Z 偏移（厘米）", d.transform.offset.z);
                ImGui::Spacing();
                if (ImGui::Button("此设备倍率恢复 1×、偏移清零")) {
                    d.transform.gain = AxisGain{};
                    d.transform.offset = Vec3{};
                    d.transform.enabled = true;
                    changed = true;
                }
                ImGui::Spacing();
                ImGui::TextWrapped("参考点：首次收到有效姿态时自动记录。调倍率不会改变当前位置，之后的新移动按新倍率计算。"
                                   "点“重新校准零点”会把当前姿态重新作为零点并清除之前的倍率偏移。"
                                   "固定偏移是额外的静态平移；勾选同步后，头显的额外位移（含头显偏移）会等量加到手柄，保持手与头的相对位置。");
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
    return changed;
}

// Reuse the icon embedded in the executable as the Dashboard thumbnail.
bool loadEmbeddedIconRgba(std::vector<unsigned char>& rgba) {
    HICON icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101), IMAGE_ICON, 256, 256, LR_DEFAULTCOLOR));
    if (!icon) return false;
    ICONINFO info{};
    if (!GetIconInfo(icon, &info)) {
        DestroyIcon(icon);
        return false;
    }
    BITMAP bitmap{};
    bool ok = info.hbmColor && GetObjectW(info.hbmColor, sizeof(bitmap), &bitmap) == sizeof(bitmap) &&
              bitmap.bmWidth == 256 && bitmap.bmHeight == 256;
    HDC dc = ok ? CreateCompatibleDC(nullptr) : nullptr;
    HGDIOBJ old = dc ? SelectObject(dc, info.hbmColor) : nullptr;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = 256;
    bmi.bmiHeader.biHeight = -256; // top-down rows
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    rgba.assign(256 * 256 * 4, 0);
    ok = ok && GetDIBits(dc, info.hbmColor, 0, 256, rgba.data(), &bmi, DIB_RGB_COLORS) == 256;
    if (old) SelectObject(dc, old);
    if (dc) DeleteDC(dc);
    if (info.hbmColor) DeleteObject(info.hbmColor);
    if (info.hbmMask) DeleteObject(info.hbmMask);
    DestroyIcon(icon);
    if (!ok) return false;
    // GetDIBits returns BGRA; IVROverlay::SetOverlayRaw expects RGBA bytes.
    for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) std::swap(rgba[i], rgba[i + 2]);
    return true;
}

} // namespace

int main() {
    const std::filesystem::path configPath = defaultConfigPath();
    std::error_code ec;
    if (configPath.has_parent_path()) std::filesystem::create_directories(configPath.parent_path(), ec);
    g_log.open(configPath.parent_path() / "overlay.log", std::ios::out | std::ios::trunc);
    logLine("SteamVR Tracking Calibrator overlay starting");
    logLine("Config: " + configPath.string());

    Profile profile;
    if (std::filesystem::exists(configPath)) {
        ProfileStore store(configPath);
        store.reloadIfChanged();
        if (!store.lastError().empty()) {
            logLine("Profile load error (using defaults until saved): " + store.lastError());
        } else {
            profile = store.profile();
        }
    } else {
        std::string why;
        if (!saveProfileFile(configPath, profile, &why)) logLine("Cannot create default profile: " + why);
    }

    const std::filesystem::path gainInputPath = configPath.parent_path() / "gain_input.json";
    GainInputConfig gainConfig;
    std::string gainConfigError;
    if (!std::filesystem::exists(gainInputPath)) {
        std::string why;
        if (!writeDefaultGainInput(gainInputPath, &why)) gainConfigError = why;
        else logLine("Created default gain input config: " + gainInputPath.string());
    }
    if (gainConfigError.empty()) {
        std::string why;
        if (loadGainInput(gainInputPath, gainConfig, &why)) {
            logLine("Gain input config: initialStep=" + std::to_string(gainConfig.initialStep) +
                    " growthExponent=" + std::to_string(gainConfig.growthExponent));
        } else {
            gainConfigError = why;
            logLine("Gain input config invalid, using defaults: " + why);
        }
    }
    // One-time cleanup of values left by older continuous-accumulation builds
    // (for example 1.1318071634) so the visible/saved gains live on initialStep.
    if (gainConfigError.empty() && normalizeGainsToGrid(profile, gainConfig.initialStep)) {
        std::string why;
        if (ProfileStore(configPath).save(profile, &why)) logLine("Normalized saved gains to the initialStep grid");
        else logLine("Cannot save normalized gains: " + why);
    }
    std::filesystem::file_time_type gainConfigTime{};
    {
        std::error_code timeEc;
        gainConfigTime = std::filesystem::last_write_time(gainInputPath, timeEc);
    }
    auto reloadGainInput = [&]() {
        std::error_code timeEc;
        const auto nowTime = std::filesystem::last_write_time(gainInputPath, timeEc);
        if (!timeEc && nowTime != gainConfigTime) {
            gainConfigTime = nowTime;
            GainInputConfig candidate;
            std::string why;
            if (loadGainInput(gainInputPath, candidate, &why)) {
                gainConfig = candidate;
                gainConfigError.clear();
                logLine("Reloaded gain_input.json: initialStep=" + std::to_string(gainConfig.initialStep) +
                        " growthExponent=" + std::to_string(gainConfig.growthExponent));
            } else {
                gainConfigError = why;
                logLine("Ignored invalid gain_input.json edit (kept last valid settings): " + why);
            }
        }
    };

    vr::EVRInitError vrErr = vr::VRInitError_None;
    vr::IVRSystem* system = vr::VR_Init(&vrErr, vr::VRApplication_Overlay);
    if (vrErr != vr::VRInitError_None || system == nullptr) {
        logLine(std::string("OpenVR init failed: ") + vr::VR_GetVRInitErrorAsEnglishDescription(vrErr));
        logLine("Start SteamVR first, then run this program again.");
        return 2;
    }
    vr::IVROverlay* overlays = vr::VROverlay();
    if (!overlays) {
        logLine("VROverlay unavailable");
        vr::VR_Shutdown();
        return 3;
    }

    vr::VROverlayHandle_t mainHandle = vr::k_ulOverlayHandleInvalid;
    vr::VROverlayHandle_t thumbHandle = vr::k_ulOverlayHandleInvalid;
    SetConsoleCtrlHandler(consoleControl, TRUE);
    // Remove overlays left registered by a force-killed previous process.
    // Otherwise SteamVR reserves the key and can keep rendering a dead panel
    // that no longer receives pointer input.
    const std::filesystem::path keysFile = configPath.parent_path() / "overlay_keys.txt";
    std::vector<std::string> oldKeys{kOverlayKey};
    {
        std::ifstream in(keysFile);
        std::string key;
        while (std::getline(in, key)) {
            if (!key.empty() && std::find(oldKeys.begin(), oldKeys.end(), key) == oldKeys.end()) oldKeys.push_back(key);
        }
    }
    for (const auto& key : oldKeys) {
        vr::VROverlayHandle_t stale = vr::k_ulOverlayHandleInvalid;
        if (overlays->FindOverlay(key.c_str(), &stale) == vr::VROverlayError_None) {
            const auto destroyed = overlays->DestroyOverlay(stale);
            logLine("cleanup stale overlay " + key + " result=" + std::to_string(static_cast<int>(destroyed)));
            Sleep(150);
        }
    }
    std::string activeKey = kOverlayKey;
    auto oe = overlays->CreateDashboardOverlay(activeKey.c_str(), "SteamVR Tracking Calibrator", &mainHandle, &thumbHandle);
    if (oe == vr::VROverlayError_KeyInUse) {
        // SteamVR can briefly (or after a force-kill) keep the old overlay key
        // registered. Use a process-unique dashboard key for this run so the
        // user does not have to restart SteamVR to reopen the settings panel.
        activeKey = std::string(kOverlayKey) + "." + std::to_string(GetCurrentProcessId());
        logLine("Original dashboard key is still in use; retrying with " + activeKey);
        oe = overlays->CreateDashboardOverlay(activeKey.c_str(), "SteamVR Tracking Calibrator", &mainHandle, &thumbHandle);
    }
    if (oe != vr::VROverlayError_None) {
        logLine("CreateDashboardOverlay failed: " + std::to_string(static_cast<int>(oe)));
        vr::VR_Shutdown();
        return 4;
    }
    {
        std::ofstream keys(keysFile, std::ios::app);
        if (keys) keys << activeKey << '\n';
    }
    overlays->SetOverlayInputMethod(mainHandle, vr::VROverlayInputMethod_Mouse);
    vr::HmdVector2_t mouseScale{static_cast<float>(kWidth), static_cast<float>(kHeight)};
    overlays->SetOverlayMouseScale(mainHandle, &mouseScale);
    overlays->SetOverlayWidthInMeters(mainHandle, 2.2f);

    // Thumbnail generated from the icon embedded in this executable. Keep the
    // procedural fallback so a stripped resource build still gets a thumbnail.
    {
        std::vector<unsigned char> pixels;
        if (loadEmbeddedIconRgba(pixels)) {
            logLine("Loaded embedded application icon for Dashboard thumbnail");
        } else {
            logLine("Embedded icon unavailable; using procedural thumbnail fallback");
            pixels.assign(256 * 256 * 4, 0);
            for (int y = 0; y < 256; ++y) {
                for (int x = 0; x < 256; ++x) {
                    const int i = (y * 256 + x) * 4;
                    const bool border = x < 8 || y < 8 || x >= 248 || y >= 248;
                    const bool bar = (x > 42 && x < 214 && y > 115 && y < 141);
                    const bool arrow = (bar && x > 150 && x < 190 && std::abs(y - 128) < (190 - x));
                    if (border || arrow) { pixels[i] = 255; pixels[i + 1] = 187; pixels[i + 2] = 84; pixels[i + 3] = 255; }
                    else { pixels[i] = 11; pixels[i + 1] = 24; pixels[i + 2] = 40; pixels[i + 3] = 255; }
                }
            }
        }
        overlays->SetOverlayRaw(thumbHandle, pixels.data(), 256, 256, 4);
    }

    ComPtr<ID3D11Device> device11;
    ComPtr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL gotLevel{};
    const D3D_FEATURE_LEVEL wanted[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                   wanted, 2, D3D11_SDK_VERSION, &device11, &gotLevel, &context);
    if (FAILED(hr)) {
        logLine("D3D11CreateDevice failed: " + std::to_string(static_cast<long>(hr)));
        vr::VR_Shutdown();
        return 5;
    }
    ComPtr<ID3D11Texture2D> target;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = kWidth; td.Height = kHeight; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    hr = device11->CreateTexture2D(&td, nullptr, &target);
    if (FAILED(hr)) {
        logLine("CreateTexture2D failed"); vr::VR_Shutdown(); return 6;
    }
    ComPtr<ID3D11RenderTargetView> rtv;
    hr = device11->CreateRenderTargetView(target.Get(), nullptr, &rtv);
    if (FAILED(hr)) {
        logLine("CreateRenderTargetView failed"); vr::VR_Shutdown(); return 7;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2(static_cast<float>(kWidth), static_cast<float>(kHeight));
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    // Brand palette taken from the application icon: midnight navy glass,
    // teal/cyan highlights and a warm amber accent for primary actions.
    style.WindowRounding = 14.0f;
    style.FrameRounding = 7.0f;
    style.GrabRounding = 7.0f;
    style.TabRounding = 8.0f;
    style.FrameBorderSize = 1.0f;
    style.Colors[ImGuiCol_Text] = ImVec4(0.90f, 0.96f, 0.98f, 1.0f);
    style.Colors[ImGuiCol_TextDisabled] = ImVec4(0.48f, 0.63f, 0.71f, 1.0f);
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.035f, 0.060f, 0.105f, 0.995f);
    style.Colors[ImGuiCol_ChildBg] = ImVec4(0.045f, 0.085f, 0.135f, 0.96f);
    style.Colors[ImGuiCol_PopupBg] = ImVec4(0.035f, 0.070f, 0.115f, 0.98f);
    style.Colors[ImGuiCol_Border] = ImVec4(0.14f, 0.35f, 0.42f, 0.72f);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(0.070f, 0.135f, 0.195f, 1.0f);
    style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.10f, 0.23f, 0.30f, 1.0f);
    style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.11f, 0.30f, 0.37f, 1.0f);
    style.Colors[ImGuiCol_Tab] = ImVec4(0.065f, 0.14f, 0.20f, 1.0f);
    style.Colors[ImGuiCol_TabHovered] = ImVec4(0.10f, 0.38f, 0.42f, 1.0f);
    style.Colors[ImGuiCol_TabSelected] = ImVec4(0.07f, 0.47f, 0.49f, 1.0f);
    style.Colors[ImGuiCol_Button] = ImVec4(0.07f, 0.35f, 0.40f, 1.0f);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.10f, 0.51f, 0.52f, 1.0f);
    style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.07f, 0.69f, 0.62f, 1.0f);
    style.Colors[ImGuiCol_CheckMark] = ImVec4(1.0f, 0.73f, 0.33f, 1.0f);
    style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.22f, 0.78f, 0.76f, 1.0f);
    style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(1.0f, 0.73f, 0.33f, 1.0f);
    style.Colors[ImGuiCol_Separator] = ImVec4(0.13f, 0.34f, 0.41f, 1.0f);
    style.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0.03f, 0.055f, 0.095f, 0.75f);
    style.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.12f, 0.42f, 0.46f, 0.90f);
    style.ScaleAllSizes(1.25f);
    // Chinese glyphs for the UI; Windows' installed fonts are used read-only.
    const char* cjkFonts[] = {"C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/simhei.ttf"};
    ImFont* cjk = nullptr;
    for (const char* fontPath : cjkFonts) {
        if (std::filesystem::exists(fontPath)) {
            cjk = io.Fonts->AddFontFromFileTTF(fontPath, 24.0f, nullptr, io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
            if (cjk) break;
        }
    }
    if (!cjk) {
        io.Fonts->AddFontDefault();
        logLine("No Chinese system font found; UI will fall back to the default font.");
    }
    if (!ImGui_ImplDX11_Init(device11.Get(), context.Get())) {
        logLine("ImGui_ImplDX11_Init failed"); vr::VR_Shutdown(); return 8;
    }
    logLine("Overlay initialized; opening SteamVR dashboard");
    overlays->ShowDashboard(activeKey.c_str());

    std::string status = gainConfigError.empty() ? "配置已保存" : "gain_input.json 无效，正在使用默认步进设置";
    bool keepRunning = true;
    auto lastFrame = std::chrono::steady_clock::now();
    while (keepRunning && !g_stopRequested.load()) {
        addInputEvents(mainHandle, io);
        const auto now = std::chrono::steady_clock::now();
        io.DeltaTime = std::max(1.0f / 240.0f, std::chrono::duration<float>(now - lastFrame).count());
        lastFrame = now;
        ImGui_ImplDX11_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("SteamVR Tracking Calibrator", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
        reloadGainInput();
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(ImVec2(0, 0), ImVec2(io.DisplaySize.x, 6.0f), IM_COL32(45, 212, 191, 255));
        drawList->AddRectFilled(ImVec2(0, 0), ImVec2(220.0f, 6.0f), IM_COL32(255, 187, 84, 255));
        ImGui::TextColored(ImVec4(1.0f, 0.73f, 0.33f, 1.0f), "SteamVR 追踪位移校准");
        ImGui::SameLine();
        ImGui::TextDisabled("  SteamVR Tracking Calibrator v0.6");
        bool changed = false;
        if (ImGui::Checkbox("启用位移倍率（总开关）", &profile.enabled)) { changed = true; status = profile.enabled ? "已启用，修改已实时保存" : "已停用；追踪恢复原样"; }
        ImGui::SameLine();
        ImGui::TextColored(profile.enabled ? ImVec4(0.45f, 0.95f, 0.55f, 1) : ImVec4(0.65f, 0.68f, 0.75f, 1),
                           profile.enabled ? "● 已启用" : "○ 未启用（默认安全）");
        ImGui::SameLine(0, 25);
        if (ImGui::Button("重新校准零点")) {
            ++profile.calibrationGeneration;
            changed = true;
            status = "零点代数已更新；运行中的层/代理会在下一帧以当前姿态作为新零点";
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("适合先让游戏/HMD/手柄处在想要的姿态，再点这里。");
        ImGui::Spacing();
        if (ImGui::Checkbox("同步左右手柄（跟随头显位移）", &profile.syncControllersToHmd)) {
            changed = true;
            status = profile.syncControllersToHmd ? "已开启：头显的额外位移会同步加到左右手柄" : "已关闭手柄同步；左右手柄只按各自设置处理";
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("开启后：头显因倍率/偏移产生的额外位移，会等量加到左右手柄，\n使手柄相对头显的位置保持不变；手柄自己的倍率/偏移仍独立生效。");
        ImGui::SameLine();
        ImGui::TextDisabled(profile.syncControllersToHmd ? "● 左手柄、右手柄将随头显额外位移同步平移" : "○ 各设备独立");
        ImGui::Spacing();
        ImGui::Separator();
        changed |= drawDevicePage(profile, gainConfig);
        if (changed) {
            std::string why;
            if (ProfileStore(configPath).save(profile, &why)) {
                if (status.rfind("零点", 0) != 0 && status.rfind("已启用", 0) != 0 && status != "已停用；追踪恢复原样" && status.rfind("已开启", 0) != 0 && status.rfind("已关闭手柄", 0) != 0) status = "配置已保存；倍率修改不会跳动当前位置";
            } else {
                status = "保存失败: " + why;
                logLine(status);
            }
        }
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.55f, 0.9f, 0.72f, 1.0f), "%s", status.c_str());
        ImGui::TextDisabled("配置文件: %s", configPath.string().c_str());
        if (gainConfigError.empty()) {
            ImGui::TextDisabled("加减步进配置: %s  | initialStep=%.4f  growthExponent=%.5f/s（改文件自动重载）", gainInputPath.string().c_str(),
                                gainConfig.initialStep, gainConfig.growthExponent);
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "gain_input.json 无效：%s（保留上次有效值）", gainConfigError.c_str());
        }
        ImGui::TextDisabled("仅修改头显/左右手柄的交互相对于运行时的位置；不改旋转，不改 SteamVR 原始硬件追踪。");
        ImGui::End();

        ImGui::Render();
        const float clear[4] = {0.035f, 0.043f, 0.07f, 1.0f};
        context->ClearRenderTargetView(rtv.Get(), clear);
        ID3D11RenderTargetView* targetView = rtv.Get();
        context->OMSetRenderTargets(1, &targetView, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        context->Flush();
        vr::Texture_t vrTex{};
        vrTex.handle = static_cast<void*>(target.Get());
        vrTex.eType = vr::TextureType_DirectX;
        vrTex.eColorSpace = vr::ColorSpace_Gamma;
        auto setRes = overlays->SetOverlayTexture(mainHandle, &vrTex);
        if (setRes != vr::VROverlayError_None) {
            logLine("SetOverlayTexture failed: " + std::to_string(static_cast<int>(setRes)));
            keepRunning = false;
        }
        Sleep(8);
    }

    ImGui_ImplDX11_Shutdown();
    ImGui::DestroyContext();
    overlays->DestroyOverlay(mainHandle);
    vr::VR_Shutdown();
    SetConsoleCtrlHandler(consoleControl, FALSE);
    logLine("Overlay stopped");
    return 0;
}
