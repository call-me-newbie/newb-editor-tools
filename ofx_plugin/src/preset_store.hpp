#pragma once

#include <string>
#include <unordered_map>
#include <vector>

namespace newb_presets {

using PresetMap = std::unordered_map<std::string, std::string>;

// Returns the cross-platform user config file path for Newb Editor Tools presets:
//   macOS:   $HOME/Library/Application Support/Newb Editor Tools/presets.cfg
//   Windows: %APPDATA%\Newb Editor Tools\presets.cfg
//   Linux:   $XDG_CONFIG_HOME/newb-editor-tools/presets.cfg (or $HOME/.config/...)
std::string defaultPresetFilePath();

// Saves key/value parameters into [pluginKey.Custom<slot>] (slot in 1..3).
bool saveCustomPreset(
    const std::string& pluginKey,
    int slot,
    const PresetMap& values,
    const std::string& customPathOverride = ""
);

// Loads key/value parameters from [pluginKey.Custom<slot>] (slot in 1..3).
// Returns false if the slot has not been saved yet.
bool loadCustomPreset(
    const std::string& pluginKey,
    int slot,
    PresetMap& outValues,
    const std::string& customPathOverride = ""
);

// Returns true if [pluginKey.Custom<slot>] exists and has at least one saved key.
bool hasCustomPreset(
    const std::string& pluginKey,
    int slot,
    const std::string& customPathOverride = ""
);

// Named template overrides (e.g. saving user's own YouTube channel onto the "YouTube" template)
bool saveNamedPreset(
    const std::string& pluginKey,
    const std::string& templateName,
    const PresetMap& values,
    const std::string& customPathOverride = ""
);
bool loadNamedPreset(
    const std::string& pluginKey,
    const std::string& templateName,
    PresetMap& outValues,
    const std::string& customPathOverride = ""
);
bool deleteNamedPreset(
    const std::string& pluginKey,
    const std::string& templateName,
    const std::string& customPathOverride = ""
);

// User-added social templates permanently appended to the Template list (e.g. "Hi5")
std::string sanitizeXmlSafeName(const std::string& raw);
bool saveUserSocial(
    const std::string& pluginKey,
    const std::string& displayName,
    const PresetMap& values,
    const std::string& customPathOverride = ""
);
bool loadUserSocial(
    const std::string& pluginKey,
    const std::string& displayName,
    PresetMap& outValues,
    const std::string& customPathOverride = ""
);
bool deleteUserSocial(
    const std::string& pluginKey,
    const std::string& displayName,
    const std::string& customPathOverride = ""
);
std::vector<std::string> listUserSocials(
    const std::string& pluginKey,
    const std::string& customPathOverride = ""
);

// Locale-independent formatting and parsing helpers
std::string formatInt(int value);
std::string formatDouble(double value);
std::string formatRGB(double r, double g, double b);

bool getInt(const PresetMap& map, const std::string& key, int& outVal);
bool getDouble(const PresetMap& map, const std::string& key, double& outVal);
bool getRGB(const PresetMap& map, const std::string& key, double& outR, double& outG, double& outB);

} // namespace newb_presets
