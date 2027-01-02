#include "preset_store.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <map>
#include <mutex>
#include <sstream>

namespace newb_presets {

namespace {

std::mutex& storeMutex() {
    static std::mutex m;
    return m;
}

std::string trim(const std::string& s) {
    const size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    const size_t last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

std::string makeSectionName(const std::string& pluginKey, int slot) {
    return pluginKey + ".Custom" + std::to_string(slot);
}

using AllSections = std::map<std::string, std::map<std::string, std::string>>;

AllSections readAllSectionsLocked(const std::filesystem::path& filePath) {
    AllSections sections;
    std::ifstream in(filePath);
    if (!in.is_open()) return sections;

    std::string currentSection;
    std::string line;
    while (std::getline(in, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';') continue;
        if (t.front() == '[' && t.back() == ']' && t.size() > 2) {
            currentSection = trim(t.substr(1, t.size() - 2));
            continue;
        }
        if (currentSection.empty()) continue;
        const size_t eq = t.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        std::string key = trim(t.substr(0, eq));
        std::string val = trim(t.substr(eq + 1));
        if (!key.empty()) {
            sections[currentSection][key] = val;
        }
    }
    return sections;
}

bool writeAllSectionsLocked(const std::filesystem::path& filePath, const AllSections& sections) {
    std::error_code ec;
    if (filePath.has_parent_path()) {
        std::filesystem::create_directories(filePath.parent_path(), ec);
        if (ec) return false;
    }

    const std::filesystem::path tmpPath = filePath.string() + ".tmp";
    {
        std::ofstream out(tmpPath, std::ios::out | std::ios::trunc);
        if (!out.is_open()) return false;
        out << "# Newb Editor Tools User Custom Presets\n";
        for (const auto& [secName, kv] : sections) {
            if (kv.empty()) continue;
            out << "\n[" << secName << "]\n";
            for (const auto& [k, v] : kv) {
                out << k << "=" << v << "\n";
            }
        }
        out.flush();
        if (!out.good()) return false;
    }

    std::filesystem::rename(tmpPath, filePath, ec);
    if (ec) {
        // On Windows, rename over an existing file can fail; replace cleanly
        std::error_code rmEc;
        std::filesystem::remove(filePath, rmEc);
        ec.clear();
        std::filesystem::rename(tmpPath, filePath, ec);
        if (ec) {
            // Final fallback: direct overwrite
            std::filesystem::remove(tmpPath, rmEc);
            std::ofstream out(filePath, std::ios::out | std::ios::trunc);
            if (!out.is_open()) return false;
            out << "# Newb Editor Tools User Custom Presets\n";
            for (const auto& [secName, kv] : sections) {
                if (kv.empty()) continue;
                out << "\n[" << secName << "]\n";
                for (const auto& [k, v] : kv) {
                    out << k << "=" << v << "\n";
                }
            }
            out.flush();
            return out.good();
        }
    }
    return true;
}

} // namespace

std::string defaultPresetFilePath() {
#if defined(__APPLE__)
    const char* home = std::getenv("HOME");
    if (home && home[0] != '\0') {
        return (std::filesystem::path(home) / "Library" / "Application Support" /
                "Newb Editor Tools" / "presets.cfg").string();
    }
    return "/tmp/newb_editor_tools_presets.cfg";
#elif defined(_WIN32) || defined(_WIN64)
    const char* appData = std::getenv("APPDATA");
    if (appData && appData[0] != '\0') {
        return (std::filesystem::path(appData) / "Newb Editor Tools" / "presets.cfg").string();
    }
    const char* userProfile = std::getenv("USERPROFILE");
    if (userProfile && userProfile[0] != '\0') {
        return (std::filesystem::path(userProfile) / "AppData" / "Roaming" /
                "Newb Editor Tools" / "presets.cfg").string();
    }
    return "newb_editor_tools_presets.cfg";
#else
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0] != '\0') {
        return (std::filesystem::path(xdg) / "newb-editor-tools" / "presets.cfg").string();
    }
    const char* home = std::getenv("HOME");
    if (home && home[0] != '\0') {
        return (std::filesystem::path(home) / ".config" / "newb-editor-tools" / "presets.cfg").string();
    }
    return "/tmp/newb_editor_tools_presets.cfg";
#endif
}

bool saveCustomPreset(
    const std::string& pluginKey,
    int slot,
    const PresetMap& values,
    const std::string& customPathOverride
) {
    if (pluginKey.empty() || slot < 1 || slot > 3) return false;
    const std::filesystem::path filePath =
        customPathOverride.empty() ? std::filesystem::path(defaultPresetFilePath())
                                   : std::filesystem::path(customPathOverride);

    std::lock_guard<std::mutex> lock(storeMutex());
    AllSections sections = readAllSectionsLocked(filePath);
    const std::string secName = makeSectionName(pluginKey, slot);
    auto& target = sections[secName];
    target.clear();
    for (const auto& [k, v] : values) {
        if (!k.empty()) target[k] = v;
    }
    return writeAllSectionsLocked(filePath, sections);
}

bool loadCustomPreset(
    const std::string& pluginKey,
    int slot,
    PresetMap& outValues,
    const std::string& customPathOverride
) {
    outValues.clear();
    if (pluginKey.empty() || slot < 1 || slot > 3) return false;
    const std::filesystem::path filePath =
        customPathOverride.empty() ? std::filesystem::path(defaultPresetFilePath())
                                   : std::filesystem::path(customPathOverride);

    std::lock_guard<std::mutex> lock(storeMutex());
    AllSections sections = readAllSectionsLocked(filePath);
    const std::string secName = makeSectionName(pluginKey, slot);
    auto it = sections.find(secName);
    if (it == sections.end() || it->second.empty()) return false;
    for (const auto& [k, v] : it->second) {
        outValues[k] = v;
    }
    return true;
}

bool hasCustomPreset(
    const std::string& pluginKey,
    int slot,
    const std::string& customPathOverride
) {
    PresetMap tmp;
    return loadCustomPreset(pluginKey, slot, tmp, customPathOverride);
}

std::string sanitizeXmlSafeName(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        if (c == '&') {
            out.push_back('+');
        } else if (c == '<' || c == '>' || c == '"' || c == '\'' || c == '[' || c == ']' || c == '\r' || c == '\n') {
            continue;
        } else {
            out.push_back(c);
        }
    }
    return trim(out);
}

bool saveNamedPreset(
    const std::string& pluginKey,
    const std::string& templateName,
    const PresetMap& values,
    const std::string& customPathOverride
) {
    const std::string safeName = sanitizeXmlSafeName(templateName);
    if (pluginKey.empty() || safeName.empty()) return false;
    const std::filesystem::path filePath =
        customPathOverride.empty() ? std::filesystem::path(defaultPresetFilePath())
                                   : std::filesystem::path(customPathOverride);

    std::lock_guard<std::mutex> lock(storeMutex());
    AllSections sections = readAllSectionsLocked(filePath);
    const std::string secName = pluginKey + ".Template." + safeName;
    auto& target = sections[secName];
    target.clear();
    for (const auto& [k, v] : values) {
        if (!k.empty()) target[k] = v;
    }
    return writeAllSectionsLocked(filePath, sections);
}

bool loadNamedPreset(
    const std::string& pluginKey,
    const std::string& templateName,
    PresetMap& outValues,
    const std::string& customPathOverride
) {
    outValues.clear();
    const std::string safeName = sanitizeXmlSafeName(templateName);
    if (pluginKey.empty() || safeName.empty()) return false;
    const std::filesystem::path filePath =
        customPathOverride.empty() ? std::filesystem::path(defaultPresetFilePath())
                                   : std::filesystem::path(customPathOverride);

    std::lock_guard<std::mutex> lock(storeMutex());
    AllSections sections = readAllSectionsLocked(filePath);
    const std::string secName = pluginKey + ".Template." + safeName;
    auto it = sections.find(secName);
    if (it == sections.end() || it->second.empty()) return false;
    for (const auto& [k, v] : it->second) outValues[k] = v;
    return true;
}

bool deleteNamedPreset(
    const std::string& pluginKey,
    const std::string& templateName,
    const std::string& customPathOverride
) {
    const std::string safeName = sanitizeXmlSafeName(templateName);
    if (pluginKey.empty() || safeName.empty()) return false;
    const std::filesystem::path filePath =
        customPathOverride.empty() ? std::filesystem::path(defaultPresetFilePath())
                                   : std::filesystem::path(customPathOverride);

    std::lock_guard<std::mutex> lock(storeMutex());
    AllSections sections = readAllSectionsLocked(filePath);
    const std::string secName = pluginKey + ".Template." + safeName;
    if (sections.erase(secName) == 0) return true;
    return writeAllSectionsLocked(filePath, sections);
}

bool saveUserSocial(
    const std::string& pluginKey,
    const std::string& displayName,
    const PresetMap& values,
    const std::string& customPathOverride
) {
    const std::string safeName = sanitizeXmlSafeName(displayName);
    if (pluginKey.empty() || safeName.empty()) return false;
    const std::filesystem::path filePath =
        customPathOverride.empty() ? std::filesystem::path(defaultPresetFilePath())
                                   : std::filesystem::path(customPathOverride);

    std::lock_guard<std::mutex> lock(storeMutex());
    AllSections sections = readAllSectionsLocked(filePath);
    const std::string secName = pluginKey + ".UserSocial." + safeName;
    auto& target = sections[secName];
    target.clear();
    for (const auto& [k, v] : values) {
        if (!k.empty()) target[k] = v;
    }
    target["_displayName"] = safeName;
    return writeAllSectionsLocked(filePath, sections);
}

bool loadUserSocial(
    const std::string& pluginKey,
    const std::string& displayName,
    PresetMap& outValues,
    const std::string& customPathOverride
) {
    outValues.clear();
    const std::string safeName = sanitizeXmlSafeName(displayName);
    if (pluginKey.empty() || safeName.empty()) return false;
    const std::filesystem::path filePath =
        customPathOverride.empty() ? std::filesystem::path(defaultPresetFilePath())
                                   : std::filesystem::path(customPathOverride);

    std::lock_guard<std::mutex> lock(storeMutex());
    AllSections sections = readAllSectionsLocked(filePath);
    const std::string secName = pluginKey + ".UserSocial." + safeName;
    auto it = sections.find(secName);
    if (it == sections.end() || it->second.empty()) return false;
    for (const auto& [k, v] : it->second) outValues[k] = v;
    return true;
}

bool deleteUserSocial(
    const std::string& pluginKey,
    const std::string& displayName,
    const std::string& customPathOverride
) {
    const std::string safeName = sanitizeXmlSafeName(displayName);
    if (pluginKey.empty() || safeName.empty()) return false;
    const std::filesystem::path filePath =
        customPathOverride.empty() ? std::filesystem::path(defaultPresetFilePath())
                                   : std::filesystem::path(customPathOverride);

    std::lock_guard<std::mutex> lock(storeMutex());
    AllSections sections = readAllSectionsLocked(filePath);
    const std::string secName = pluginKey + ".UserSocial." + safeName;
    if (sections.erase(secName) == 0) return true;
    return writeAllSectionsLocked(filePath, sections);
}

std::vector<std::string> listUserSocials(
    const std::string& pluginKey,
    const std::string& customPathOverride
) {
    std::vector<std::string> result;
    if (pluginKey.empty()) return result;
    const std::filesystem::path filePath =
        customPathOverride.empty() ? std::filesystem::path(defaultPresetFilePath())
                                   : std::filesystem::path(customPathOverride);

    std::lock_guard<std::mutex> lock(storeMutex());
    AllSections sections = readAllSectionsLocked(filePath);
    const std::string prefix = pluginKey + ".UserSocial.";
    for (const auto& [secName, kv] : sections) {
        if (secName.rfind(prefix, 0) == 0) {
            auto it = kv.find("_displayName");
            std::string name = (it != kv.end() && !it->second.empty())
                ? sanitizeXmlSafeName(it->second)
                : sanitizeXmlSafeName(secName.substr(prefix.size()));
            if (!name.empty()) result.push_back(name);
        }
    }
    return result;
}

std::string formatInt(int value) {
    return std::to_string(value);
}

std::string formatDouble(double value) {
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss << std::setprecision(9) << value;
    return oss.str();
}

std::string formatRGB(double r, double g, double b) {
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss << std::setprecision(9) << r << "," << g << "," << b;
    return oss.str();
}

bool getInt(const PresetMap& map, const std::string& key, int& outVal) {
    auto it = map.find(key);
    if (it == map.end()) return false;
    std::istringstream iss(it->second);
    iss.imbue(std::locale::classic());
    int v = 0;
    if (!(iss >> v)) return false;
    outVal = v;
    return true;
}

bool getDouble(const PresetMap& map, const std::string& key, double& outVal) {
    auto it = map.find(key);
    if (it == map.end()) return false;
    std::istringstream iss(it->second);
    iss.imbue(std::locale::classic());
    double v = 0.0;
    if (!(iss >> v)) return false;
    outVal = v;
    return true;
}

bool getRGB(const PresetMap& map, const std::string& key, double& outR, double& outG, double& outB) {
    auto it = map.find(key);
    if (it == map.end()) return false;
    std::istringstream iss(it->second);
    iss.imbue(std::locale::classic());
    double r = 0.0, g = 0.0, b = 0.0;
    char c1 = 0, c2 = 0;
    if (!(iss >> r >> c1 >> g >> c2 >> b) || c1 != ',' || c2 != ',') return false;
    outR = r;
    outG = g;
    outB = b;
    return true;
}

} // namespace newb_presets
