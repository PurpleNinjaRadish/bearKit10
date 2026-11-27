#pragma once

#include <string>
#include <vector>

#include "libslic3r/PrintConfig.hpp"

namespace Slic3r {

// Converts print, filament and printer profiles written by other slicers into Orca presets:
//  - PrusaSlicer / SuperSlicer: a single exported config (.ini) or a config bundle (.ini with
//    [print:Name], [filament:Name] and [printer:Name] sections; "inherits" between sections of the
//    same bundle is resolved, abstract "*name*" sections are not output).
//  - Cura: a profile archive (.curaprofile) or a single container file (.inst.cfg / .cfg).
// Keys are renamed to Orca's, enum values are mapped, and G-code placeholders that Orca names
// differently are rewritten. Anything Orca cannot represent is reported in `skipped`, never guessed.
struct ForeignPreset
{
    enum class Type { Print, Filament, Printer };

    Type                     type;
    std::string              name;
    DynamicPrintConfig       config;
    std::vector<std::string> skipped; // source keys with no Orca equivalent or an invalid value
};

// Files this module reads, judged by extension.
bool is_foreign_profile_file(const std::string& path);

// Throws Slic3r::RuntimeError when the file cannot be read or holds no profile.
std::vector<ForeignPreset> read_foreign_profile(const std::string& path);

std::vector<ForeignPreset> read_prusaslicer_ini(const std::string& text, const std::string& fallback_name);
// `files` are the container files of one Cura profile (one for .inst.cfg, several in a .curaprofile).
std::vector<ForeignPreset> read_cura_profile(const std::vector<std::string>& files, const std::string& fallback_name);

// Rewrites PrusaSlicer / Cura G-code placeholders to Orca's names.
std::string convert_gcode_placeholders(const std::string& gcode);

// Writes each preset as an Orca user preset JSON into `dir` and returns the file paths, ready
// for PresetBundle::import_presets().
std::vector<std::string> write_foreign_presets(const std::vector<ForeignPreset>& presets, const std::string& dir);

} // namespace Slic3r
