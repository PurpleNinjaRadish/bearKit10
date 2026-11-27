#include "ForeignProfiles.hpp"

#include <algorithm>
#include <fstream>
#include <functional>
#include <map>
#include <regex>
#include <set>
#include <sstream>

#include <boost/algorithm/string.hpp>
#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>

#include "libslic3r/Exception.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/miniz_extension.hpp"

namespace Slic3r {

namespace {

using Type    = ForeignPreset::Type;
using KeyMap  = std::map<std::string, std::string>;
// Ordered key/value pairs of one INI section.
using Section = std::vector<std::pair<std::string, std::string>>;

// Source key -> Orca key, for keys PrusaSlicer names differently. Keys absent here are tried
// under their own name, which covers the many options both slicers share.
const KeyMap& prusa_keys()
{
    static const KeyMap map = {
        // print
        {"first_layer_height", "initial_layer_print_height"},
        {"perimeters", "wall_loops"},
        {"top_solid_layers", "top_shell_layers"},
        {"bottom_solid_layers", "bottom_shell_layers"},
        {"top_solid_min_thickness", "top_shell_thickness"},
        {"bottom_solid_min_thickness", "bottom_shell_thickness"},
        {"fill_density", "sparse_infill_density"},
        {"fill_pattern", "sparse_infill_pattern"},
        {"top_fill_pattern", "top_surface_pattern"},
        {"bottom_fill_pattern", "bottom_surface_pattern"},
        {"fill_angle", "infill_direction"},
        {"infill_overlap", "infill_wall_overlap"},
        {"perimeter_speed", "inner_wall_speed"},
        {"external_perimeter_speed", "outer_wall_speed"},
        {"infill_speed", "sparse_infill_speed"},
        {"solid_infill_speed", "internal_solid_infill_speed"},
        {"top_solid_infill_speed", "top_surface_speed"},
        {"support_material_speed", "support_speed"},
        {"support_material_interface_speed", "support_interface_speed"},
        {"gap_fill_speed", "gap_infill_speed"},
        {"first_layer_speed", "initial_layer_speed"},
        {"first_layer_infill_speed", "initial_layer_infill_speed"},
        {"perimeter_acceleration", "inner_wall_acceleration"},
        {"external_perimeter_acceleration", "outer_wall_acceleration"},
        {"infill_acceleration", "sparse_infill_acceleration"},
        {"solid_infill_acceleration", "internal_solid_infill_acceleration"},
        {"top_solid_infill_acceleration", "top_surface_acceleration"},
        {"first_layer_acceleration", "initial_layer_acceleration"},
        {"extrusion_width", "line_width"},
        {"first_layer_extrusion_width", "initial_layer_line_width"},
        {"perimeter_extrusion_width", "inner_wall_line_width"},
        {"external_perimeter_extrusion_width", "outer_wall_line_width"},
        {"infill_extrusion_width", "sparse_infill_line_width"},
        {"solid_infill_extrusion_width", "internal_solid_infill_line_width"},
        {"top_infill_extrusion_width", "top_surface_line_width"},
        {"support_material_extrusion_width", "support_line_width"},
        {"support_material", "enable_support"},
        {"support_material_threshold", "support_threshold_angle"},
        {"support_material_contact_distance", "support_top_z_distance"},
        {"support_material_bottom_contact_distance", "support_bottom_z_distance"},
        {"support_material_interface_layers", "support_interface_top_layers"},
        {"support_material_bottom_interface_layers", "support_interface_bottom_layers"},
        {"support_material_spacing", "support_base_pattern_spacing"},
        {"support_material_interface_spacing", "support_interface_spacing"},
        {"support_material_buildplate_only", "support_on_build_plate_only"},
        {"support_material_style", "support_style"},
        {"support_material_xy_spacing", "support_object_xy_distance"},
        {"support_material_angle", "support_angle"},
        {"skirts", "skirt_loops"},
        {"thin_walls", "detect_thin_wall"},
        {"overhangs", "detect_overhang_wall"},
        {"spiral_vase", "spiral_mode"},
        {"avoid_crossing_perimeters", "reduce_crossing_wall"},
        {"wipe_tower", "enable_prime_tower"},
        {"wipe_tower_width", "prime_tower_width"},
        {"elefant_foot_compensation", "elefoot_compensation"},
        {"xy_size_compensation", "xy_contour_compensation"},
        {"fuzzy_skin_point_dist", "fuzzy_skin_point_distance"},
        {"ironing_flowrate", "ironing_flow"},
        {"gcode_resolution", "resolution"},
        {"bridge_flow_ratio", "bridge_flow"},
        {"external_perimeters_first", "is_infill_first"}, // dropped below: different meaning
        {"output_filename_format", "filename_format"},
        // filament
        {"temperature", "nozzle_temperature"},
        {"first_layer_temperature", "nozzle_temperature_initial_layer"},
        {"extrusion_multiplier", "filament_flow_ratio"},
        {"min_fan_speed", "fan_min_speed"},
        {"max_fan_speed", "fan_max_speed"},
        {"bridge_fan_speed", "overhang_fan_speed"},
        {"disable_fan_first_layers", "close_fan_the_first_x_layers"},
        {"fan_below_layer_time", "fan_cooling_layer_time"},
        {"slowdown_below_layer_time", "slow_down_layer_time"},
        {"min_print_speed", "slow_down_min_speed"},
        {"filament_retract_length", "filament_retraction_length"},
        {"filament_retract_speed", "filament_retraction_speed"},
        {"filament_retract_lift", "filament_z_hop"},
        {"filament_retract_before_travel", "filament_retraction_minimum_travel"},
        {"start_filament_gcode", "filament_start_gcode"},
        {"end_filament_gcode", "filament_end_gcode"},
        {"filament_soluble", "filament_soluble"},
        // printer
        {"bed_shape", "printable_area"},
        {"max_print_height", "printable_height"},
        {"retract_length", "retraction_length"},
        {"retract_speed", "retraction_speed"},
        {"retract_lift", "z_hop"},
        {"retract_before_travel", "retraction_minimum_travel"},
        {"retract_layer_change", "retract_when_changing_layer"},
        {"start_gcode", "machine_start_gcode"},
        {"end_gcode", "machine_end_gcode"},
        {"before_layer_gcode", "before_layer_change_gcode"},
        {"layer_gcode", "layer_change_gcode"},
        {"toolchange_gcode", "change_filament_gcode"},
        {"machine_max_feedrate_x", "machine_max_speed_x"},
        {"machine_max_feedrate_y", "machine_max_speed_y"},
        {"machine_max_feedrate_z", "machine_max_speed_z"},
        {"machine_max_feedrate_e", "machine_max_speed_e"},
    };
    return map;
}

// Keys never carried over: preset bookkeeping, and PrusaSlicer conditions written against
// PrusaSlicer's own presets that would make the imported preset incompatible with everything.
bool is_ignored_key(const std::string& key)
{
    static const std::set<std::string> ignored = {
        "inherits", "compatible_printers", "compatible_printers_condition", "compatible_prints",
        "compatible_prints_condition", "print_settings_id", "filament_settings_id", "printer_settings_id",
        "printer_model", "printer_variant", "printer_vendor", "default_print_profile", "default_filament_profile",
        "external_perimeters_first", "renamed_from", "alias", "print_host", "printhost_apikey", "printhost_cafile",
        "printhost_password", "printhost_user", "physical_printer_settings_id", "version", "setting_id",
        "filament_vendor", "bed_custom_texture", "bed_custom_model", "thumbnails_format",
    };
    return ignored.count(key) > 0;
}

std::string map_enum_value(const std::string& orca_key, std::string value)
{
    if (orca_key == "sparse_infill_pattern" || orca_key == "top_surface_pattern" || orca_key == "bottom_surface_pattern") {
        static const KeyMap fill = {{"stars", "tri-hexagon"}, {"monotoniclines", "monotonicline"}, {"lines", "line"},
                                    {"trihexagon", "tri-hexagon"}, {"cubicsubdiv", "adaptivecubic"},
                                    {"quarter_cubic", "quartercubic"}, {"cross", "crosshatch"}, {"cross_3d", "crosshatch"},
                                    {"tetrahedral", "triangles"}};
        if (auto it = fill.find(value); it != fill.end())
            value = it->second;
    } else if (orca_key == "seam_position") {
        static const KeyMap seam = {{"rear", "back"}, {"shortest", "nearest"}, {"sharpest_corner", "aligned"}, {"back", "back"}};
        if (auto it = seam.find(value); it != seam.end())
            value = it->second;
    }
    return value;
}

std::set<std::string> options_of(Type type)
{
    const std::vector<std::string>& v = type == Type::Print    ? Preset::print_options() :
                                        type == Type::Filament ? Preset::filament_options() :
                                                                 Preset::printer_options();
    std::set<std::string> s(v.begin(), v.end());
    if (type == Type::Printer)
        for (const std::string& k : Preset::machine_limits_options())
            s.insert(k);
    return s;
}

bool is_number(const std::string& s)
{
    if (s.empty())
        return false;
    char* end = nullptr;
    std::strtod(s.c_str(), &end);
    return end != nullptr && *end == '\0';
}

// Sets `orca_key` from `value` if the key belongs to `type` and the value parses.
bool set_value(ForeignPreset& p, const std::set<std::string>& allowed, const std::string& orca_key, std::string value)
{
    if (allowed.count(orca_key) == 0 || print_config_def.get(orca_key) == nullptr)
        return false;
    if (boost::icontains(orca_key, "gcode"))
        value = convert_gcode_placeholders(value);
    value = map_enum_value(orca_key, value);
    ConfigSubstitutionContext ctx(ForwardCompatibilitySubstitutionRule::Disable);
    try {
        return p.config.set_deserialize_nothrow(orca_key, value, ctx) && ctx.empty();
    } catch (const std::exception&) {
        return false;
    }
}

// PrusaSlicer allows some speeds as a percentage of another speed; Orca wants mm/s.
void resolve_percent_speeds(std::map<std::string, std::string>& kv)
{
    static const std::vector<std::pair<std::string, std::string>> rel = {
        {"external_perimeter_speed", "perimeter_speed"},
        {"solid_infill_speed", "infill_speed"},
        {"top_solid_infill_speed", "solid_infill_speed"},
        {"support_material_interface_speed", "support_material_speed"},
        {"first_layer_speed", "perimeter_speed"},
        {"first_layer_infill_speed", "infill_speed"},
    };
    for (const auto& [key, base] : rel) {
        auto it = kv.find(key);
        auto b  = kv.find(base);
        if (it == kv.end() || b == kv.end() || !boost::ends_with(it->second, "%") || !is_number(b->second))
            continue;
        const std::string pct = it->second.substr(0, it->second.size() - 1);
        if (is_number(pct)) {
            std::ostringstream ss;
            ss << std::stod(b->second) * std::stod(pct) / 100.;
            it->second = ss.str();
        }
    }
}

ForeignPreset convert_prusa_section(Type type, const std::string& name, std::map<std::string, std::string> kv)
{
    ForeignPreset p{type, name, {}, {}};
    const auto allowed = options_of(type);
    resolve_percent_speeds(kv);

    for (const auto& [key, value] : kv) {
        if (is_ignored_key(key))
            continue;
        std::string orca_key = key;
        if (auto it = prusa_keys().find(key); it != prusa_keys().end())
            orca_key = it->second;
        bool ok = false;
        if (key == "ironing") {
            if (value == "0")
                ok = set_value(p, allowed, "ironing_type", "no ironing");
            else
                ok = true; // the type is set from ironing_type
        } else if (key == "ironing_type") {
            ok = kv.count("ironing") && kv.at("ironing") == "0" ? true : set_value(p, allowed, "ironing_type", value);
        } else if (key == "support_material_auto") {
            const bool organic = kv.count("support_material_style") && kv.at("support_material_style") == "organic";
            ok = set_value(p, allowed, "support_type",
                           std::string(organic ? "tree" : "normal") + (value == "1" ? "(auto)" : "(manual)"));
        } else if (key == "bed_temperature" || key == "first_layer_bed_temperature") {
            const std::string suffix = key == "bed_temperature" ? "" : "_initial_layer";
            ok = set_value(p, allowed, "hot_plate_temp" + suffix, value);
            set_value(p, allowed, "textured_plate_temp" + suffix, value);
        } else if (key == "machine_limits_usage") {
            ok = set_value(p, allowed, "emit_machine_limits_to_gcode", value == "emit_to_gcode" ? "1" : "0");
        } else if (value.empty() || (boost::ends_with(key, "extrusion_width") && (value == "0" || value == "0%"))) {
            ok = true; // "0" is PrusaSlicer's "automatic", which is Orca's default too
        } else {
            ok = set_value(p, allowed, orca_key, value);
        }
        if (!ok)
            p.skipped.push_back(key);
    }
    return p;
}

std::string trim(const std::string& s) { return boost::trim_copy(s); }

// Parses INI text into named sections; keys before any section go to section "".
std::vector<std::pair<std::string, Section>> parse_ini(const std::string& text)
{
    std::vector<std::pair<std::string, Section>> out;
    out.emplace_back("", Section{});
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const std::string t = trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';')
            continue;
        if (t.front() == '[' && t.back() == ']') {
            out.emplace_back(t.substr(1, t.size() - 2), Section{});
            continue;
        }
        const size_t eq = t.find('=');
        if (eq == std::string::npos)
            continue;
        out.back().second.emplace_back(trim(t.substr(0, eq)), trim(t.substr(eq + 1)));
    }
    return out;
}

std::map<std::string, std::string> to_map(const Section& s)
{
    std::map<std::string, std::string> m;
    for (const auto& kv : s)
        m[kv.first] = kv.second;
    return m;
}

std::string read_file(const std::string& path)
{
    boost::nowide::ifstream f(path, std::ios::binary);
    if (!f)
        throw Slic3r::RuntimeError("Cannot open " + path);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

} // namespace

bool is_foreign_profile_file(const std::string& path)
{
    return boost::iends_with(path, ".ini") || boost::iends_with(path, ".curaprofile") || boost::iends_with(path, ".inst.cfg") ||
           boost::iends_with(path, ".cfg");
}

std::string convert_gcode_placeholders(const std::string& gcode)
{
    // Only inside [...] and {...}, so words in G-code comments are left alone.
    static const std::vector<std::pair<std::regex, std::string>> renames = {
        {std::regex(R"(\bfirst_layer_temperature\b)"), "nozzle_temperature_initial_layer"},
        {std::regex(R"(\bfirst_layer_bed_temperature\b(?!\s*\[))"), "bed_temperature_initial_layer_single"},
        {std::regex(R"(\bfirst_layer_bed_temperature\b)"), "bed_temperature_initial_layer"},
        {std::regex(R"(\btemperature\b)"), "nozzle_temperature"},
        {std::regex(R"(\bmaterial_print_temperature_layer_0\b)"), "nozzle_temperature_initial_layer[0]"},
        {std::regex(R"(\bmaterial_print_temperature\b)"), "nozzle_temperature[0]"},
        {std::regex(R"(\bmaterial_bed_temperature_layer_0\b)"), "bed_temperature_initial_layer_single"},
        {std::regex(R"(\bmaterial_bed_temperature\b)"), "bed_temperature[0]"},
        {std::regex(R"(\bmaterial_standby_temperature\b)"), "nozzle_temperature[0]"},
        {std::regex(R"(\bbuild_volume_temperature\b)"), "chamber_temperature[0]"},
    };
    static const std::regex token(R"(\[[^\[\]\n]*\]|\{[^{}\n]*\})");
    std::string out;
    auto        last = gcode.cbegin();
    for (std::sregex_iterator it(gcode.begin(), gcode.end(), token), end; it != end; ++it) {
        out.append(last, (*it)[0].first);
        std::string t = it->str();
        for (const auto& [re, to] : renames)
            t = std::regex_replace(t, re, to);
        out += t;
        last = (*it)[0].second;
    }
    out.append(last, gcode.cend());
    return out;
}

std::vector<ForeignPreset> read_prusaslicer_ini(const std::string& text, const std::string& fallback_name)
{
    const auto sections = parse_ini(text);
    std::vector<ForeignPreset> out;

    // A plain exported config: everything in the unnamed section, split by preset type.
    if (sections.size() == 1 || !sections.front().second.empty()) {
        auto kv = to_map(sections.front().second);
        for (Type t : {Type::Print, Type::Filament, Type::Printer}) {
            ForeignPreset p = convert_prusa_section(t, fallback_name, kv);
            if (p.config.keys().size() > 0)
                out.push_back(std::move(p));
        }
        // Report each unused key once, on the first preset.
        if (!out.empty()) {
            std::set<std::string> used_somewhere, skipped_everywhere;
            for (auto& p : out)
                for (auto& k : p.skipped)
                    skipped_everywhere.insert(k);
            for (auto& p : out)
                p.skipped.clear();
            for (const auto& [key, value] : kv) {
                std::string orca_key = prusa_keys().count(key) ? prusa_keys().at(key) : key;
                for (auto& p : out)
                    if (p.config.has(orca_key))
                        used_somewhere.insert(key);
            }
            for (const auto& k : skipped_everywhere)
                if (!used_somewhere.count(k))
                    out.front().skipped.push_back(k);
        }
        return out;
    }

    // A config bundle: "[type:Name]" sections, with "inherits" resolved inside the bundle.
    std::map<std::string, Section> by_id;
    for (const auto& [id, s] : sections)
        by_id[id] = s;
    std::function<std::map<std::string, std::string>(const std::string&, int)> resolve =
        [&](const std::string& id, int depth) -> std::map<std::string, std::string> {
        std::map<std::string, std::string> kv;
        auto                               it = by_id.find(id);
        if (it == by_id.end() || depth > 16)
            return kv;
        const auto own = to_map(it->second);
        if (auto inh = own.find("inherits"); inh != own.end()) {
            const std::string prefix = id.substr(0, id.find(':') + 1);
            std::vector<std::string> parents;
            boost::split(parents, inh->second, boost::is_any_of(";"));
            for (std::string parent : parents) {
                boost::trim_if(parent, boost::is_any_of(" \""));
                for (const auto& [k, v] : resolve(prefix + parent, depth + 1))
                    kv[k] = v;
            }
        }
        for (const auto& [k, v] : own)
            kv[k] = v;
        return kv;
    };

    for (const auto& [id, s] : sections) {
        const size_t colon = id.find(':');
        if (colon == std::string::npos)
            continue;
        const std::string kind = id.substr(0, colon);
        const std::string name = trim(id.substr(colon + 1));
        if (name.empty() || name.front() == '*')
            continue;
        Type t;
        if (kind == "print")
            t = Type::Print;
        else if (kind == "filament")
            t = Type::Filament;
        else if (kind == "printer")
            t = Type::Printer;
        else
            continue; // sla_print, sla_material, physical_printer ...
        ForeignPreset p = convert_prusa_section(t, name, resolve(id, 0));
        if (p.config.keys().size() > 0)
            out.push_back(std::move(p));
    }
    return out;
}

std::vector<ForeignPreset> read_cura_profile(const std::vector<std::string>& files, const std::string& fallback_name)
{
    static const KeyMap cura = {
        {"layer_height", "layer_height"},
        {"layer_height_0", "initial_layer_print_height"},
        {"line_width", "line_width"},
        {"wall_line_count", "wall_loops"},
        {"top_layers", "top_shell_layers"},
        {"bottom_layers", "bottom_shell_layers"},
        {"top_thickness", "top_shell_thickness"},
        {"bottom_thickness", "bottom_shell_thickness"},
        {"infill_sparse_density", "sparse_infill_density"},
        {"infill_pattern", "sparse_infill_pattern"},
        {"top_bottom_pattern", "top_surface_pattern"},
        {"speed_wall_0", "outer_wall_speed"},
        {"speed_wall_x", "inner_wall_speed"},
        {"speed_infill", "sparse_infill_speed"},
        {"speed_topbottom", "top_surface_speed"},
        {"speed_support", "support_speed"},
        {"speed_travel", "travel_speed"},
        {"speed_layer_0", "initial_layer_speed"},
        {"acceleration_print", "default_acceleration"},
        {"acceleration_travel", "travel_acceleration"},
        {"support_enable", "enable_support"},
        {"support_angle", "support_threshold_angle"},
        {"support_z_distance", "support_top_z_distance"},
        {"support_bottom_distance", "support_bottom_z_distance"},
        {"support_xy_distance", "support_object_xy_distance"},
        {"brim_width", "brim_width"},
        {"skirt_line_count", "skirt_loops"},
        {"skirt_gap", "skirt_distance"},
        {"z_seam_type", "seam_position"},
        {"magic_spiralize", "spiral_mode"},
        {"magic_fuzzy_skin_enabled", "fuzzy_skin"},
        {"travel_avoid_other_parts", "reduce_crossing_wall"},
        {"prime_tower_enable", "enable_prime_tower"},
        {"raft_base_thickness", ""},
        // filament
        {"material_print_temperature", "nozzle_temperature"},
        {"material_print_temperature_layer_0", "nozzle_temperature_initial_layer"},
        {"material_initial_print_temperature", "nozzle_temperature_initial_layer"},
        {"material_diameter", "filament_diameter"},
        {"cool_fan_speed_min", "fan_min_speed"},
        {"cool_fan_speed_max", "fan_max_speed"},
        {"cool_fan_full_layer", "full_fan_speed_layer"},
        {"cool_min_layer_time", "slow_down_layer_time"},
        {"cool_min_speed", "slow_down_min_speed"},
        {"retraction_amount", "filament_retraction_length"},
        {"retraction_speed", "filament_retraction_speed"},
        {"retraction_hop", "filament_z_hop"},
        {"build_volume_temperature", "chamber_temperature"},
        // printer
        {"machine_height", "printable_height"},
        {"machine_start_gcode", "machine_start_gcode"},
        {"machine_end_gcode", "machine_end_gcode"},
        {"machine_nozzle_size", "nozzle_diameter"},
    };

    std::map<std::string, std::string> kv;
    std::string                        name;
    for (const std::string& file : files) {
        for (const auto& [section, entries] : parse_ini(file)) {
            for (const auto& [k, v] : entries) {
                if (section == "general" && k == "name" && name.empty())
                    name = v;
                else if (section == "values")
                    kv[k] = v;
            }
        }
    }
    if (kv.empty())
        return {};
    if (name.empty())
        name = fallback_name;

    std::vector<ForeignPreset> out;
    for (Type t : {Type::Print, Type::Filament, Type::Printer}) {
        ForeignPreset p{t, name, {}, {}};
        const auto    allowed = options_of(t);
        for (auto [key, value] : kv) {
            // Cura stores multi-line values indented on continuation lines; formulas start with '='.
            if (value.empty() || value[0] == '=')
                continue;
            if (value == "True" || value == "true")
                value = "1";
            else if (value == "False" || value == "false")
                value = "0";
            if (key == "material_flow" && is_number(value)) {
                std::ostringstream ss;
                ss << std::stod(value) / 100.;
                set_value(p, allowed, "filament_flow_ratio", ss.str());
                continue;
            }
            if (key == "material_bed_temperature" || key == "material_bed_temperature_layer_0") {
                const std::string suffix = key == "material_bed_temperature" ? "" : "_initial_layer";
                set_value(p, allowed, "hot_plate_temp" + suffix, value);
                set_value(p, allowed, "textured_plate_temp" + suffix, value);
                continue;
            }
            if (key == "adhesion_type") {
                if (value == "brim")
                    set_value(p, allowed, "brim_type", "outer_only");
                else if (value == "none" || value == "skirt")
                    set_value(p, allowed, "brim_type", "no_brim");
                else if (value == "raft")
                    set_value(p, allowed, "raft_layers", "3");
                continue;
            }
            if (key == "support_structure") {
                set_value(p, allowed, "support_type", value == "tree" ? "tree(auto)" : "normal(auto)");
                continue;
            }
            if (key == "ironing_enabled") {
                set_value(p, allowed, "ironing_type", value == "1" ? "top" : "no ironing");
                continue;
            }
            if (key == "magic_fuzzy_skin_enabled")
                value = value == "1" ? "external" : "none";
            if (key == "infill_sparse_density" && is_number(value))
                value += "%";
            auto it = cura.find(key);
            if (it == cura.end() || it->second.empty()) {
                if (t == Type::Print)
                    p.skipped.push_back(key);
                continue;
            }
            if (!set_value(p, allowed, it->second, value) && allowed.count(it->second))
                p.skipped.push_back(key);
        }
        if (p.config.keys().size() > 0)
            out.push_back(std::move(p));
    }
    // Cura keeps machine settings out of quality profiles; skipped keys of other types are only
    // noise there, so report them once.
    return out;
}

std::vector<ForeignPreset> read_foreign_profile(const std::string& path)
{
    const std::string fallback = boost::filesystem::path(path).stem().string();
    std::vector<ForeignPreset> out;
    if (boost::iends_with(path, ".curaprofile")) {
        mz_zip_archive zip;
        mz_zip_zero_struct(&zip);
        if (!open_zip_reader(&zip, path))
            throw Slic3r::RuntimeError("Cannot open Cura profile archive " + path);
        std::vector<std::string> files;
        for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
            size_t size = 0;
            void*  data = mz_zip_reader_extract_to_heap(&zip, i, &size, 0);
            if (data != nullptr) {
                files.emplace_back(static_cast<const char*>(data), size);
                mz_free(data);
            }
        }
        close_zip_reader(&zip);
        out = read_cura_profile(files, fallback);
    } else {
        const std::string text = read_file(path);
        if (text.find("[values]") != std::string::npos && text.find("[general]") != std::string::npos)
            out = read_cura_profile({text}, boost::ireplace_last_copy(fallback, ".inst", ""));
        else
            out = read_prusaslicer_ini(text, fallback);
    }
    if (out.empty())
        throw Slic3r::RuntimeError("No print, filament or printer settings were found in " + path);
    return out;
}

std::vector<std::string> write_foreign_presets(const std::vector<ForeignPreset>& presets, const std::string& dir)
{
    std::vector<std::string> files;
    boost::filesystem::create_directories(dir);
    int n = 0;
    for (const ForeignPreset& p : presets) {
        DynamicPrintConfig cfg = p.config;
        const char*        id  = p.type == Type::Print ? "print_settings_id" : p.type == Type::Filament ? "filament_settings_id" : "printer_settings_id";
        if (p.type == Type::Filament)
            cfg.set_key_value(id, new ConfigOptionStrings({p.name}));
        else
            cfg.set_key_value(id, new ConfigOptionString(p.name));
        const char* suffix = p.type == Type::Print ? "process" : p.type == Type::Filament ? "filament" : "machine";
        const std::string file = (boost::filesystem::path(dir) / ("import_" + std::to_string(n++) + "_" + suffix + ".json")).string();
        cfg.save_to_json(file, p.name, "User", "1.0.0.0");
        files.push_back(file);
    }
    return files;
}

} // namespace Slic3r
