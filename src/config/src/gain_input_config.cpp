#include "svt/config/gain_input_config.hpp"

#include <cmath>
#include <fstream>
#include <iterator>
#include <utility>

#include <nlohmann/json.hpp>

namespace svt {

const char* defaultGainInputText() {
    return "{\n"
           "  \"initialStep\": 0.005,\n"
           "  \"growthExponent\": 0.19198,\n"
           "  \"holdStartDelaySeconds\": 0.18,\n"
           "  \"debounceSeconds\": 0.10,\n"
           "  \"description\": \"The first press adds initialStep immediately. Short contact dropouts and repeated activations within the same press are coalesced; a stable release for debounceSeconds ends the gesture. Hold starts after holdStartDelaySeconds; every 1/60 s adds initialStep * round(exp(growthExponent * heldSeconds)), always an integer multiple of initialStep. Defaults give about 10 s from 1.000 to 10.000. Edit this file; the overlay reloads it automatically.\"\n"
           "}\n";
}

bool parseGainInput(std::string_view text, GainInputConfig& out, std::string* error) {
    auto fail = [&](std::string why) {
        if (error) *error = std::move(why);
        return false;
    };
    try {
        const auto root = nlohmann::json::parse(text.begin(), text.end());
        if (!root.is_object() || !root.contains("initialStep") || !root.contains("growthExponent")) {
            return fail("需要 JSON 对象，且包含 initialStep 与 growthExponent");
        }
        if (!root.at("initialStep").is_number() || !root.at("growthExponent").is_number()) {
            return fail("initialStep 与 growthExponent 必须是数字");
        }
        const double step = root.at("initialStep").get<double>();
        const double growth = root.at("growthExponent").get<double>();
        if (!std::isfinite(step) || step <= 0.0 || step > 10.0) return fail("initialStep 必须在 (0, 10] 范围内");
        if (!std::isfinite(growth) || growth < 0.0 || growth > 10.0) return fail("growthExponent 必须在 [0, 10] 范围内");
        double holdDelay = out.holdStartDelaySeconds;
        double debounce = out.debounceSeconds;
        if (root.contains("holdStartDelaySeconds")) {
            if (!root.at("holdStartDelaySeconds").is_number()) return fail("holdStartDelaySeconds 必须是数字");
            holdDelay = root.at("holdStartDelaySeconds").get<double>();
        }
        if (root.contains("debounceSeconds")) {
            if (!root.at("debounceSeconds").is_number()) return fail("debounceSeconds 必须是数字");
            debounce = root.at("debounceSeconds").get<double>();
        }
        if (!std::isfinite(holdDelay) || holdDelay < 0.0 || holdDelay > 2.0) return fail("holdStartDelaySeconds 必须在 [0, 2] 范围内");
        if (!std::isfinite(debounce) || debounce < 0.0 || debounce > 2.0) return fail("debounceSeconds 必须在 [0, 2] 范围内");
        out.initialStep = step;
        out.growthExponent = growth;
        out.holdStartDelaySeconds = holdDelay;
        out.debounceSeconds = debounce;
        if (error) error->clear();
        return true;
    } catch (const std::exception& e) {
        return fail(std::string("JSON 解析失败: ") + e.what());
    }
}

bool writeDefaultGainInput(const std::filesystem::path& path, std::string* error) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        if (error) *error = "无法创建 " + path.string();
        return false;
    }
    out << defaultGainInputText();
    return static_cast<bool>(out);
}

bool loadGainInput(const std::filesystem::path& path, GainInputConfig& out, std::string* error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) *error = "无法读取 " + path.string();
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return parseGainInput(text, out, error);
}

} // namespace svt
