#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace svt {

// Editable settings for the overlay's custom -/+ gain controls. Defaults are
// chosen so one leading click adds 0.005 and holding for about 10 seconds
// takes a gain from 1.0 to 10.0 while keeping every value on the initialStep
// grid. The user-edited file lives at build/Release/data/gain_input.json.
struct GainInputConfig {
    double initialStep = 0.005;
    double growthExponent = 0.19198;
    // The first press acts immediately as one click. A stable release for
    // debounceSeconds ends the gesture; holding past holdStartDelaySeconds
    // starts the exponential integer-multiple repeat.
    double holdStartDelaySeconds = 0.18;
    double debounceSeconds = 0.10;
};

constexpr double kGainHoldTickRate = 60.0;

const char* defaultGainInputText();
bool parseGainInput(std::string_view text, GainInputConfig& out, std::string* error = nullptr);
bool writeDefaultGainInput(const std::filesystem::path& path, std::string* error = nullptr);
bool loadGainInput(const std::filesystem::path& path, GainInputConfig& out, std::string* error = nullptr);

} // namespace svt
