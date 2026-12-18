#include "svt/config/profile.hpp"

#include <cmath>
#include <limits>
#include <utility>

#include <nlohmann/json.hpp>

namespace svt {
namespace {

using nlohmann::json;

constexpr double kMaxAbsGain = 100.0;
constexpr double kMaxAbsMeters = 100.0;

bool finiteInRange(double value, double bound) noexcept {
    return std::isfinite(value) && std::abs(value) <= bound;
}

json vecToJson(const Vec3& v) { return json::array({v.x, v.y, v.z}); }
json gainToJson(const AxisGain& g) { return json::array({g.x, g.y, g.z}); }

bool readVec(const json& value, const char* key, Vec3& out, std::string& why) {
    if (!value.contains(key)) {
        return true; // optional; defaults stay in place
    }
    const auto& a = value.at(key);
    if (!a.is_array() || a.size() != 3) {
        why = std::string(key) + " must be an array of 3 finite numbers";
        return false;
    }
    for (std::size_t i = 0; i < 3; ++i) {
        if (!a.at(i).is_number()) {
            why = std::string(key) + " must contain only numbers";
            return false;
        }
    }
    const double x = a.at(0).get<double>(), y = a.at(1).get<double>(), z = a.at(2).get<double>();
    if (!finiteInRange(x, kMaxAbsMeters) || !finiteInRange(y, kMaxAbsMeters) || !finiteInRange(z, kMaxAbsMeters)) {
        why = std::string(key) + " component is non-finite or outside the supported range";
        return false;
    }
    out = {x, y, z};
    return true;
}

bool readGain(const json& value, const char* key, AxisGain& out, std::string& why) {
    if (!value.contains(key)) {
        return true;
    }
    const auto& a = value.at(key);
    if (!a.is_array() || a.size() != 3) {
        why = std::string(key) + " must be an array of 3 finite numbers";
        return false;
    }
    for (std::size_t i = 0; i < 3; ++i) {
        if (!a.at(i).is_number()) {
            why = std::string(key) + " must contain only numbers";
            return false;
        }
    }
    const double x = a.at(0).get<double>(), y = a.at(1).get<double>(), z = a.at(2).get<double>();
    if (!finiteInRange(x, kMaxAbsGain) || !finiteInRange(y, kMaxAbsGain) || !finiteInRange(z, kMaxAbsGain)) {
        why = std::string(key) + " component is non-finite or exceeds the supported +/-100 range";
        return false;
    }
    out = {x, y, z};
    return true;
}

bool readDevice(const json& value, const char* key, DeviceProfile& out, std::string& why) {
    if (!value.contains(key)) {
        return true;
    }
    const auto& obj = value.at(key);
    if (!obj.is_object()) {
        why = std::string(key) + " must be an object";
        return false;
    }
    if (obj.contains("enabled")) {
        if (!obj.at("enabled").is_boolean()) {
            why = std::string(key) + ".enabled must be boolean";
            return false;
        }
        out.transform.enabled = obj.at("enabled").get<bool>();
    }
    return readVec(obj, "reference", out.transform.reference, why)
        && readVec(obj, "anchor", out.transform.anchor, why)
        && readGain(obj, "gain", out.transform.gain, why)
        && readVec(obj, "offset", out.transform.offset, why);
}

json deviceToJson(const DeviceProfile& d) {
    return json{
        {"enabled", d.transform.enabled},
        {"reference", vecToJson(d.transform.reference)},
        {"anchor", vecToJson(d.transform.anchor)},
        {"gain", gainToJson(d.transform.gain)},
        {"offset", vecToJson(d.transform.offset)},
    };
}

} // namespace

std::string serializeProfile(const Profile& profile) {
    const json root{
        {"schemaVersion", profile.schemaVersion},
        {"name", profile.name},
        {"enabled", profile.enabled},
        {"calibrationGeneration", profile.calibrationGeneration},
        {"syncControllersToHmd", profile.syncControllersToHmd},
        {"devices", {
            {"hmd", deviceToJson(profile.hmd)},
            {"leftController", deviceToJson(profile.leftController)},
            {"rightController", deviceToJson(profile.rightController)},
        }},
    };
    return root.dump(2) + "\n";
}

std::optional<Profile> parseProfile(std::string_view text, std::string* error) {
    auto fail = [&](std::string why) -> std::optional<Profile> {
        if (error != nullptr) {
            *error = std::move(why);
        }
        return std::nullopt;
    };
    try {
        const json root = json::parse(text.begin(), text.end());
        if (!root.is_object()) {
            return fail("profile root must be a JSON object");
        }
        Profile out;
        if (root.contains("schemaVersion")) {
            if (!root.at("schemaVersion").is_number_integer()) {
                return fail("schemaVersion must be integer");
            }
            out.schemaVersion = root.at("schemaVersion").get<int>();
        }
        if (out.schemaVersion != kProfileSchemaVersion) {
            return fail("unsupported profile schemaVersion");
        }
        if (root.contains("name")) {
            if (!root.at("name").is_string()) {
                return fail("name must be a string");
            }
            out.name = root.at("name").get<std::string>();
        }
        if (root.contains("enabled")) {
            if (!root.at("enabled").is_boolean()) {
                return fail("enabled must be boolean");
            }
            out.enabled = root.at("enabled").get<bool>();
        }
        if (root.contains("calibrationGeneration")) {
            if (!root.at("calibrationGeneration").is_number_integer()) {
                return fail("calibrationGeneration must be integer");
            }
            out.calibrationGeneration = root.at("calibrationGeneration").get<int>();
            if (out.calibrationGeneration < 0) {
                return fail("calibrationGeneration must be non-negative");
            }
        }
        if (root.contains("syncControllersToHmd")) {
            if (!root.at("syncControllersToHmd").is_boolean()) {
                return fail("syncControllersToHmd must be boolean");
            }
            out.syncControllersToHmd = root.at("syncControllersToHmd").get<bool>();
        }
        if (root.contains("devices")) {
            const auto& d = root.at("devices");
            if (!d.is_object()) {
                return fail("devices must be an object");
            }
            std::string why;
            if (!readDevice(d, "hmd", out.hmd, why)
                || !readDevice(d, "leftController", out.leftController, why)
                || !readDevice(d, "rightController", out.rightController, why)) {
                return fail(std::move(why));
            }
        }
        if (error != nullptr) {
            error->clear();
        }
        return out;
    } catch (const std::exception& ex) {
        return fail(std::string("invalid profile JSON: ") + ex.what());
    }
}

} // namespace svt
