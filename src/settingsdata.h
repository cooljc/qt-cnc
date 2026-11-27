#pragma once

#include <utility>
#include <vector>

// Static Grbl settings data converted from OpenBuilds CONTROL
// (see tools/gen_settingsdata.js). Used when the controller cannot describe
// its own settings (classic Grbl; grblHAL reports them with $ES/$ESH).
namespace SettingsData {

struct SettingInfo
{
    int number;
    const char *title;       // e.g. "Step pulse time, microseconds"
    const char *unit;        // e.g. "µs", may be empty
    const char *description; // plain text, may be empty
    const char *options;     // "0=Disable|1=Enable" for choice settings, else empty
};

struct MachineProfile
{
    const char *id;       // OpenBuilds machine id, e.g. "acro1010"
    const char *name;     // e.g. "OpenBuilds Acro 1010"
    const char *toolhead; // "router11", "laser", "plasma", "scribe"
    bool legacy;          // no longer offered in OpenBuilds' own menu
    std::vector<std::pair<int, const char *>> values;
};

const std::vector<SettingInfo> &knownSettings();
const std::vector<MachineProfile> &machineProfiles();

} // namespace SettingsData
