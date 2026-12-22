#include "CommandSystem.h"
#include "SceneSerializer.h"
#include "PrimitiveMesh.h"
#include "NameValidation.h"
#include "TransformValidation.h"
#include "SafeFileIO.h"

#include <algorithm>
#include <charconv>
#include <string_view>
#include <cctype>
#include <cmath>
#include <fstream>
#include <limits>
#include <locale>
#include <sstream>
#include <utility>

namespace {
std::string trim(const std::string& str) {
    const auto first = str.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    const auto last = str.find_last_not_of(" \t\r\n");
    return str.substr(first, last - first + 1);
}
std::string lowercase(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool validFilename(const std::string& s) {
    return !s.empty() && s.size() <= 64 && std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '_' || c == '-';
    });
}
bool validName(const std::string& s) {
    return NameValidation::validName(s);
}
enum class NumberResult { Valid, Syntax, OutOfRange };
NumberResult parseNumberResult(const std::string& input, float& value) {
    double parsed = 0.0;
    const auto result = std::from_chars(input.data(), input.data() + input.size(),
                                        parsed, std::chars_format::general);
    if (result.ec == std::errc::result_out_of_range) return NumberResult::OutOfRange;
    if (result.ec != std::errc{} || result.ptr != input.data() + input.size()) return NumberResult::Syntax;
    if (!std::isfinite(parsed) || std::abs(parsed) > 100000.0) return NumberResult::OutOfRange;
    value = static_cast<float>(parsed);
    if (!std::isfinite(value)) return NumberResult::OutOfRange;
    return NumberResult::Valid;
}
bool parseNumber(const std::string& input, float& value) {
    return parseNumberResult(input, value) == NumberResult::Valid;
}
NumberResult readVecResult(const std::vector<std::string>& args, std::size_t start, Vec3& v) {
    if (args.size() != start + 3) return NumberResult::Syntax;
    NumberResult result = NumberResult::Valid;
    float* values[] = {&v.x, &v.y, &v.z};
    for (std::size_t i = 0; i < 3; ++i) {
        const auto part = parseNumberResult(args[start + i], *values[i]);
        if (part == NumberResult::OutOfRange) return part;
        if (part == NumberResult::Syntax) result = part;
    }
    return result;
}
bool parseVec3(std::string text, Vec3& value) {
    std::replace(text.begin(), text.end(), ',', ' ');
    std::istringstream stream(text);
    std::string a, b, c, extra;
    if (!(stream >> a >> b >> c) || (stream >> extra)) return false;
    return parseNumber(a, value.x) && parseNumber(b, value.y) && parseNumber(c, value.z);
}
bool validColor(Vec3 v) {
    return v.x >= 0 && v.x <= 1 && v.y >= 0 && v.y <= 1 && v.z >= 0 && v.z <= 1;
}
// Handles quotes and spaces in names: move "Cube (1)" 2 0 0.
bool tokenize(const std::string& input, std::vector<std::string>& output,
              std::vector<bool>* quotedTokens = nullptr) {
    std::string token;
    bool quoted = false, inToken = false;
    char quote = 0;
    bool tokenWasQuoted = false;
    for (std::size_t i = 0; i < input.size(); ++i) {
        char c = input[i];
        if (quoted) {
            if (c == quote) { quoted = false; continue; }
            if (c == '\\' && i + 1 < input.size() && (input[i + 1] == quote || input[i + 1] == '\\')) {
                token += input[++i]; continue;
            }
            token += c;
        } else if ((c == '"' || c == '\'') && !inToken) {
            quoted = true;
            quote = c;
            inToken = true;
            tokenWasQuoted = true;
        } else if (std::isspace(static_cast<unsigned char>(c))) {
            if (inToken) { output.push_back(token); if (quotedTokens) quotedTokens->push_back(tokenWasQuoted); token.clear(); inToken = false; tokenWasQuoted = false; }
        } else {
            token += c;
            inToken = true;
        }
    }
    if (quoted) return false;
    if (inToken) { output.push_back(token); if (quotedTokens) quotedTokens->push_back(tokenWasQuoted); }
    return true;
}
std::filesystem::path normalizedDirectory(std::filesystem::path directory) {
    // First anchor relative one-component paths ("commands") to the working
    // directory. std::filesystem::absolute("") is not a valid project root.
    directory = std::filesystem::absolute(std::move(directory)).lexically_normal();
    // The filesystem root is its own parent on some platforms. Do not loop.
    while (!directory.empty() && directory.filename().empty()) {
        const auto parent = directory.parent_path();
        if (parent.empty() || parent == directory) break;
        directory = parent;
    }
    return directory;
}
}

CommandSystem::CommandSystem(Scene& scene, std::filesystem::path commandsDirectory)
    : scene_(scene), commandsDirectory_(normalizedDirectory(std::move(commandsDirectory))),
      scenesDirectory_(commandsDirectory_.parent_path() / "scenes"),
      versionControl_(commandsDirectory_.parent_path()) {
    registerCommands();
    markSceneSaved();
    log(LogLevel::Success, "GameEngine initialized successfully.");
    log(LogLevel::Info, "Type 'help' to see commands.");
}

void CommandSystem::markSceneSaved() {
    std::optional<std::string> content;
    FileRevision revision;
    std::string readError;
    if (!readFileRevision(scenesDirectory_ / "main.scene", 16u * 1024u * 1024u,
                          content, revision, readError)) {
        reportSceneLoadFailure("Unable to record main.scene baseline: " + readError);
        return;
    }
    markSceneSaved(revision, std::move(content));
}
void CommandSystem::markSceneSaved(const FileRevision& revision, std::optional<std::string> loadedBytes) {
    savedMainFileBytes_ = std::move(loadedBytes);
    savedMainRevision_ = revision;
    lastSavedObjects_ = std::as_const(scene_).objects();
}
void CommandSystem::reportSceneLoadFailure(std::string error) {
    sceneLoadFailure_ = std::move(error);
    log(LogLevel::Error, "[SCENE RECOVERY] main.scene could not load: " + sceneLoadFailure_ +
        ". Original file is protected. Repair it and run 'load', or save to a different name.");
}

bool CommandSystem::sceneDirty() const {
    if (sceneLoadBlocked()) return true;
    const auto& objects = std::as_const(scene_).objects();
    if (objects.size() != lastSavedObjects_.size()) return true;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const auto& a = objects[i];
        const auto& b = lastSavedObjects_[i];
        const auto sameVec = [](Vec3 x, Vec3 y) { return x.x == y.x && x.y == y.y && x.z == y.z; };
        if (a.id != b.id || a.name != b.name || a.type != b.type || a.visible != b.visible ||
            !sameVec(a.position, b.position) || !sameVec(a.rotation, b.rotation) ||
            !sameVec(a.scale, b.scale) || !sameVec(a.color, b.color) ||
            a.lightKind != b.lightKind || a.intensity != b.intensity || a.range != b.range) return true;
    }
    return false;
}

void CommandSystem::log(LogLevel level, std::string message) {
    lines_.push_back({level, std::move(message)});
    if (lines_.size() > 1000) lines_.erase(lines_.begin(), lines_.begin() + 200);
}
bool CommandSystem::error(std::string message) { log(LogLevel::Error, "[ERROR] " + message); return false; }
std::vector<std::string> CommandSystem::commandNames() const {
    std::vector<std::string> names;
    for (const auto& pair : registry_) names.push_back(pair.first);
    return names;
}
bool CommandSystem::change(Change action, std::string coalesceKey) {
    if (runtimeReadOnly_) return error("Stop Play Mode before editing the scene.");
    const auto beforeSelection = std::as_const(scene_).selected() ? std::as_const(scene_).selected()->id : 0;
    std::string response;
    if (!history_.Execute(scene_, std::make_unique<SceneEditCommand>(std::move(action), std::move(coalesceKey)), response))
        return error(response.empty() ? "Command could not be applied." : response);
    log(LogLevel::Success, "[SUCCESS] " + response);
    if (const auto* current = std::as_const(scene_).selected()) {
        if (current->id != beforeSelection) selectionTips();
    }
    return true;
}

bool CommandSystem::appendObject(SceneObject object, std::string prefix, std::string suffix) {
    if (runtimeReadOnly_) return error("Stop Play Mode before adding objects.");
    std::string response;
    const auto beforeSelection = std::as_const(scene_).selected() ? std::as_const(scene_).selected()->id : 0;
    if (!history_.Execute(scene_, std::make_unique<SceneAddCommand>(
            std::move(object), std::move(prefix), std::move(suffix)), response))
        return error(response);
    log(LogLevel::Success, "[SUCCESS] " + response);
    if (std::as_const(scene_).selected() && std::as_const(scene_).selected()->id != beforeSelection) selectionTips();
    return true;
}

bool CommandSystem::resolveTarget(const Arguments& args, std::size_t tailCount,
                                  std::uint64_t& id, std::size_t& start, const std::string& usage) {
    if (args.size() == tailCount) {
        const auto* selected = std::as_const(scene_).selected();
        if (!selected) return error("No object selected. Usage: " + usage);
        id = selected->id;
        start = 0;
        return true;
    }
    if (args.size() == tailCount + 1) {
        const auto* object = std::as_const(scene_).find(args.front());
        if (!object) return error("Object '" + args.front() + "' not found.");
        id = object->id;
        start = 1;
        return true;
    }
    return error("Usage: " + usage);
}

bool CommandSystem::loadObject(const std::string& scriptName, std::optional<Vec3> positionOverride) {
    if (runtimeReadOnly_) return error("Stop Play Mode before adding objects.");
    if (!validFilename(scriptName)) return error("Invalid script name.");
    const auto path = commandsDirectory_ / (scriptName + ".txt");
    std::error_code fileError;
    const auto bytes = std::filesystem::file_size(path, fileError);
    if (!fileError && bytes > 65536) return error("Object script too large (max 64 KB).");
    std::ifstream input(path);
    if (!input) return error("Cannot open commands/" + scriptName + ".txt");

    SceneObject object;
    object.name = scriptName;
    std::string line;
    unsigned lineNumber = 0;
    while (std::getline(input, line)) {
        ++lineNumber;
        const std::string clean = trim(line);
        if (clean.empty() || clean[0] == '#' || clean.rfind("//", 0) == 0) continue;
        const auto equal = clean.find('=');
        if (equal == std::string::npos) return error("Invalid line " + std::to_string(lineNumber) + " in " + scriptName + ".txt");
        const std::string key = lowercase(trim(clean.substr(0, equal)));
        const std::string value = trim(clean.substr(equal + 1));
        if (key == "name") {
            if (!validName(value)) return error("Invalid name at line " + std::to_string(lineNumber));
            object.name = value;
        } else if (key == "type") {
            const auto type = lowercase(value);
            if (!isPrimitiveType(type) && type != "light")
                return error("Unsupported geometry type at line " + std::to_string(lineNumber) + ").");
            object.type = type;
        } else if (key == "visible") {
            const auto v = lowercase(value);
            if (v != "true" && v != "false") return error("Invalid visible at line " + std::to_string(lineNumber));
            object.visible = v == "true";
        } else if (key == "light_kind") {
            const auto kind = lowercase(value);
            if (kind != "point" && kind != "directional") return error("light_kind must be point or directional.");
            object.lightKind = kind;
        } else if (key == "intensity" || key == "range") {
            float number = 0.0f;
            if (!parseNumber(value, number)) return error("Invalid light value at line " + std::to_string(lineNumber));
            if (key == "intensity") object.intensity = number;
            else object.range = number;
        } else if (key == "position" || key == "rotation" || key == "scale" || key == "color") {
            Vec3 result;
            if (!parseVec3(value, result)) return error("Invalid " + key + " at line " + std::to_string(lineNumber));
            if (key == "position") object.position = result;
            if (key == "rotation") object.rotation = result;
            if (key == "scale") object.scale = result;
            if (key == "color") object.color = result;
        } else return error("Unknown field '" + key + "' at line " + std::to_string(lineNumber));
    }
    if (!input.eof() && input.fail()) return error("Reading script failed.");
    if (!TransformValidation::validScale(object.scale)) return error("Scale magnitude must be at least 0.0001 for every axis.");
    if (!validColor(object.color)) return error("Color values must be between 0 and 1.");
    if (object.intensity < 0.f || object.intensity > 20.f || object.range < 0.1f || object.range > 1000.f)
        return error("Light intensity must be 0..20 and range 0.1..1000.");
    if (positionOverride) object.position = *positionOverride;
    return appendObject(std::move(object), "", " created.");
}

bool CommandSystem::selectObject(std::uint64_t id, bool showTips) {
    if (id != 0 && !scene_.findId(id)) return error("Object id not found.");
    scene_.selectId(id);
    if (showTips) selectionTips(); // Preserve diagnostics; `cls` clears explicitly.
    return true;
}

void CommandSystem::selectionTips() {
    const auto* selected = std::as_const(scene_).selected();
    if (!selected) {
        log(LogLevel::Info, "[TIP] No selection. Use: select <name> | add cube | help");
        return;
    }
    log(LogLevel::Info, "[SELECTED] " + selected->name + " (id=" + std::to_string(selected->id) + ")");
    if (runtimeReadOnly_) {
        log(LogLevel::Info, "[PLAY] Click viewport. WASD/Arrows: X/Z | Q/E: down/up | Shift: faster");
        log(LogLevel::Info, "[PLAY] Runtime changes are temporary. Press Stop to restore the edited scene.");
        return;
    }
    log(LogLevel::Info, "[TIP] Click viewport to focus. Arrows: move X/Z | PgUp/PgDn: move Y | Shift: faster");
    log(LogLevel::Info, "[TIP] Ctrl+C copy | Ctrl+V paste | Ctrl+D duplicate | Delete remove | F frame");
    log(LogLevel::Info, "[TIP] move x y z | rotate x y z  (optional: [name] before values)");
    log(LogLevel::Info, "[TIP] scale x y z | color r g b | rename <newName> | delete");
    log(LogLevel::Info, "[TIP] undo | redo | save | select none | vc status | vc snapshot \"message\"");
}

bool CommandSystem::copySelected() {
    if (runtimeReadOnly_) return error("Stop Play Mode before copying objects.");
    const auto* selected = std::as_const(scene_).selected();
    if (!selected) return error("Select an object before copying.");
    clipboard_ = *selected;
    log(LogLevel::Success, "[SUCCESS] Copied '" + selected->name + "' to internal object clipboard.");
    return true;
}

bool CommandSystem::pasteClipboard() {
    if (runtimeReadOnly_) return error("Stop Play Mode before pasting objects.");
    if (!clipboard_) return error("Object clipboard is empty. Select an object and copy it first.");
    SceneObject copy = *clipboard_;
    copy.id = 0;
    // New entity keeps its copied transform, and receives a distinct name/ID.
    return appendObject(std::move(copy), "Pasted as '", "'.");
}

bool CommandSystem::nudgeSelected(Vec3 delta) {
    const auto* object = std::as_const(scene_).selected();
    if (!object) return error("No object selected. Usage: nudge [name] dx dy dz");
    return nudgeObject(object->id, delta);
}

bool CommandSystem::nudgeObject(std::uint64_t id, Vec3 delta) {
    if (runtimeReadOnly_) return error("Stop Play Mode before using editor nudge.");
    if (!std::isfinite(delta.x) || !std::isfinite(delta.y) || !std::isfinite(delta.z))
        return error("Nudge must use finite values.");
    return change([id, delta](Scene& scene, std::string& response) {
        auto* object = scene.findId(id);
        if (!object) { response = "Object no longer exists."; return false; }
        const auto old = object->position;
        const Vec3 next{old.x + delta.x, old.y + delta.y, old.z + delta.z};
        if (!std::isfinite(next.x) || !std::isfinite(next.y) || !std::isfinite(next.z) ||
            std::abs(next.x) > 100000.f || std::abs(next.y) > 100000.f || std::abs(next.z) > 100000.f) {
            response = "Position out of range (+/-100000).";
            return false;
        }
        object->position = next;
        response = "Moved '" + object->name + "'.";
        return true;
    }, "nudge:" + std::to_string(id));
}

void CommandSystem::registerCommands() {
    registry_["help"] = [this](const auto& args) {
        if (!args.empty()) return error("Usage: help");
        log(LogLevel::Info, "add cube|sphere|plane|quad|cylinder|cone|capsule|torus|pyramid|light [x y z] | list objects");
        log(LogLevel::Info, "move/rotate/scale/color [name] x y z | visible [name] true|false");
        log(LogLevel::Info, "select <name|none> | copy [name] | paste | nudge [name] dx dy dz | rename [old] <new>");
        log(LogLevel::Info, "light [name] kind|intensity|range <value> | delete [name] | duplicate [name]");
        log(LogLevel::Info, "vc init|status|log|snapshot <message>|branches|branch <name>|switch <name>|restore <hash>|branch-from <hash> <newBranch>");
        log(LogLevel::Info, "undo | redo | save [scene] | load [scene] | recover <number> | recover-unverified <number> | clear | cls | exit");
        log(LogLevel::Info, "Shortcuts (editor): arrows, PgUp/PgDn, Ctrl+C/V/D, Ctrl+Z/Y/S, Delete, F, Esc");
        log(LogLevel::Info, "Run: Play/F5, Stop/Shift+F5, Debug Test or Release Test. Runtime: WASD, arrows, Q/E.");
        return true;
    };
    registry_["add"] = [this](const auto& args) {
        Vec3 overridePosition;
        if (args.size() == 1) return loadObject(args[0]);
        if (args.size() == 4) {
            const auto parsed = readVecResult(args, 1, overridePosition);
            if (parsed == NumberResult::OutOfRange) return error("Position out of range (+/-100000).");
            if (parsed == NumberResult::Valid) return loadObject(args[0], overridePosition);
        }
        return error("Usage: add <script> [x y z]");
    };
    registry_["select"] = [this](const auto& args) {
        if (args.size() != 1) return error("Usage: select <name|none> (quote names with spaces)");
        if (lowercase(args[0]) == "none") return selectObject(0);
        const auto* object = std::as_const(scene_).find(args[0]);
        if (!object) return error("Object '" + args[0] + "' not found.");
        return selectObject(object->id);
    };
    registry_["copy"] = [this](const auto& args) {
        if (args.empty()) return copySelected();
        if (args.size() != 1) return error("Usage: copy [name]");
        if (runtimeReadOnly_) return error("Stop Play Mode before copying objects.");
        const auto* object = std::as_const(scene_).find(args[0]);
        if (!object) return error("Object '" + args[0] + "' not found.");
        clipboard_ = *object;
        log(LogLevel::Success, "[SUCCESS] Copied '" + object->name + "'.");
        return true;
    };
    registry_["paste"] = [this](const auto& args) {
        if (!args.empty()) return error("Usage: paste");
        return pasteClipboard();
    };
    registry_["nudge"] = [this](const auto& args) {
        std::uint64_t id = 0;
        std::size_t start = 0;
        if (!resolveTarget(args, 3, id, start, "nudge [name] dx dy dz")) return false;
        Vec3 delta;
        const auto parsed = readVecResult(args, start, delta);
        if (parsed == NumberResult::OutOfRange) return error("Numeric value out of range (+/-100000).");
        if (parsed != NumberResult::Valid) return error("Invalid numeric value. Usage: nudge [name] dx dy dz");
        return nudgeObject(id, delta);
    };
    registry_["list"] = [this](const auto& args) {
        if (args.size() != 1 || lowercase(args[0]) != "objects") return error("Usage: list objects");
        if (std::as_const(scene_).objects().empty()) log(LogLevel::Info, "Scene is empty.");
        for (const auto& o : std::as_const(scene_).objects()) log(LogLevel::Info, "- " + o.name + " (" + o.type + ", id=" + std::to_string(o.id) + ")");
        return true;
    };
    registry_["delete"] = [this](const auto& args) {
        if (args.size() > 1 || (args.empty() && !std::as_const(scene_).selected())) return error("Usage: delete [name] (or select first)");
        const std::string name = args.empty() ? std::as_const(scene_).selected()->name : args[0];
        return change([name](Scene& s, std::string& response) {
            if (!s.remove(name)) { response = "Object '" + name + "' not found."; return false; }
            response = "Deleted '" + name + "'."; return true;
        });
    };
    registry_["duplicate"] = [this](const auto& args) {
        if (args.size() > 1 || (args.empty() && !std::as_const(scene_).selected())) return error("Usage: duplicate [name] (or select first)");
        const std::string name = args.empty() ? std::as_const(scene_).selected()->name : args[0];
        const auto* original = std::as_const(scene_).find(name);
        if (!original) return error("Object '" + name + "' not found.");
        SceneObject copy = *original;
        copy.id = 0;
        return appendObject(std::move(copy), "Duplicated as '", "'.");
    };
    registry_["rename"] = [this](const auto& args) {
        std::uint64_t id = 0;
        std::size_t start = 0;
        if (!resolveTarget(args, 1, id, start, "rename [oldName] <newName>")) return false;
        if (!validName(args[start])) return error("Invalid new object name.");
        return change([id, replacement=args[start]](Scene& scene, std::string& response) {
            const auto* current = scene.findId(id);
            if (!current) { response = "Object no longer exists."; return false; }
            const std::string old = current->name;
            if (!scene.rename(old, replacement)) { response = "Rename failed."; return false; }
            response = "Renamed to '" + scene.findId(id)->name + "'.";
            return true;
        });
    };
    for (const std::string action : {"move", "rotate", "scale", "color"}) {
        registry_[action] = [this, action](const auto& args) {
            std::uint64_t id = 0;
            std::size_t start = 0;
            if (!resolveTarget(args, 3, id, start, action + " [name] x y z")) return false;
            Vec3 value;
            const auto parsed = readVecResult(args, start, value);
            if (parsed == NumberResult::OutOfRange) return error("Numeric value out of range (+/-100000).");
            if (parsed != NumberResult::Valid) return error("Invalid numeric value. Usage: " + action + " [name] x y z");
            if (action == "scale" && !TransformValidation::validScale(value)) return error("Scale magnitude must be at least 0.0001 for every axis.");
            if (action == "color" && !validColor(value)) return error("Color values must be in [0, 1].");
            return change([id, action, value](Scene& scene, std::string& response) {
                auto* object = scene.findId(id);
                if (!object) { response = "Object no longer exists."; return false; }
                if (action == "move") object->position = value;
                else if (action == "rotate") object->rotation = value;
                else if (action == "scale") object->scale = value;
                else object->color = value;
                response = "Updated '" + object->name + "'.";
                return true;
            }, action == "color" ? "color:" + std::to_string(id) : "");
        };
    }
    registry_["visible"] = [this](const auto& args) {
        std::uint64_t id = 0;
        std::size_t start = 0;
        if (!resolveTarget(args, 1, id, start, "visible [name] true|false")) return false;
        const auto state = lowercase(args[start]);
        if (state != "true" && state != "false") return error("Usage: visible [name] true|false");
        return change([id, state](Scene& scene, std::string& response) {
            auto* object = scene.findId(id);
            if (!object) { response = "Object no longer exists."; return false; }
            object->visible = state == "true";
            response = "Updated visibility for '" + object->name + "'.";
            return true;
        });
    };
    registry_["light"] = [this](const auto& args) {
        std::uint64_t id = 0;
        std::size_t start = 0;
        if (!resolveTarget(args, 2, id, start, "light [name] kind|intensity|range <value>")) return false;
        if (scene_.findId(id)->type != "light") return error("Target is not a Light object.");
        const std::string field = lowercase(args[start]);
        const std::string value = lowercase(args[start+1]);
        float numeric = 0.0f;
        if (field == "kind") {
            if (value != "point" && value != "directional") return error("Light kind: point or directional.");
        } else if (field == "intensity" || field == "range") {
            if (!parseNumber(args[start+1], numeric) ||
                (field == "intensity" && (numeric < 0.f || numeric > 20.f)) ||
                (field == "range" && (numeric < 0.1f || numeric > 1000.f)))
                return error("Light intensity: 0..20; range: 0.1..1000.");
        } else return error("Light fields: kind, intensity, range.");
        return change([id, field, value, numeric](Scene& scene, std::string& response) {
            auto* object = scene.findId(id);
            if (!object || object->type != "light") { response = "Light no longer exists."; return false; }
            if (field == "kind") object->lightKind = value;
            else if (field == "intensity") object->intensity = numeric;
            else object->range = numeric;
            response = "Light '" + object->name + "' updated.";
            return true;
        }, "light:" + std::to_string(id) + ":" + field);
    };
    registry_["vc"] = [this](const auto& args) {
        if (args.empty()) return error("Usage: vc init|status|log|snapshot|branches|branch|switch|restore");
        const std::string action = lowercase(args[0]);
        std::string result;
        bool ok = false;
        if (action == "init" && args.size() == 1) ok = versionControl_.initialize(result);
        else if (action == "status" && args.size() == 1) ok = versionControl_.status(result);
        else if (action == "log" && args.size() == 1) ok = versionControl_.history(result);
        else if (action == "branches" && args.size() == 1) ok = versionControl_.branches(result);
        else if (action == "snapshot" && args.size() == 2) {
            if (sceneLoadBlocked()) return error("Fix the failed main.scene load before creating snapshots.");
            if (sceneDirty()) return error("Save the scene before creating a Git snapshot.");
            ok = versionControl_.snapshot(args[1], result);
        } else if (action == "branch" && args.size() == 2) ok = versionControl_.createBranch(args[1], result);
        else if (action == "switch" && args.size() == 2) {
            if (sceneDirty()) return error("Save scene and resolve any failed load before switching branches.");
            Scene candidate;
            if (!versionControl_.readSceneAtBranch(args[1], candidate, result)) return error(result);
            ok = versionControl_.switchBranch(args[1], result);
            if (ok) {
                Scene disk;
                std::string readError;
                if (!SceneSerializer::Load(disk, scenesDirectory_ / "main.scene", readError)) {
                    reportSceneLoadFailure("After Git switch: " + readError);
                    return false; // Branch changed; preserve in-memory scene, block future save.
                }
                scene_ = std::move(disk);
                sceneLoadFailure_.clear();
                history_.clear();
                markSceneSaved();
            }
        } else if (action == "branch-from" && args.size() == 3) {
            if (sceneDirty()) return error("Save scene and resolve any failed load before branching from history.");
            Scene candidate;
            if (!versionControl_.readSceneAtRevision(args[1], candidate, result)) return error(result);
            ok = versionControl_.branchFromRevision(args[1], args[2], result);
            if (ok) {
                Scene disk;
                std::string readError;
                if (!SceneSerializer::Load(disk, scenesDirectory_ / "main.scene", readError)) {
                    reportSceneLoadFailure("After Git branch-from: " + readError);
                    return false;
                }
                scene_ = std::move(disk);
                sceneLoadFailure_.clear();
                history_.clear();
                markSceneSaved();
            }
        } else if (action == "restore" && args.size() == 2) {
            if (sceneDirty()) return error("Save scene before restoring a historical version.");
            const std::string hash = args[1];
            return change([this, hash](Scene& s, std::string& response) {
                return versionControl_.readSceneAtRevision(hash, s, response);
            });
        } else return error("Usage: vc init|status|log|snapshot \"message\"|branches|branch <name>|switch <name>|restore <hash>");
        if (!ok) return error(result);
        log(LogLevel::Success, "[GIT] " + result);
        return true;
    };
    // Explicit recovery loads a validated .backups/main.scene.bak.N into memory.
    // The original main.scene remains protected until the user repairs/reloads
    // it; use 'save recovery' to export the recovered content safely.
    registry_["recover"] = [this](const auto& args) {
        if (runtimeReadOnly_) return error("Stop Play Mode before recovery.");
        if (args.size() != 1 || args[0].empty() ||
            !std::all_of(args[0].begin(), args[0].end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
            return error("Usage: recover <backup-number> (see scenes/.backups)");
        const auto source = scenesDirectory_ / "main.scene";
        const auto backup = scenesDirectory_ / ".backups" / ("main.scene.bak." + args[0]);
        Scene candidate;
        std::string readError;
        if (!SceneSerializer::LoadBackup(candidate, source, backup, readError)) return error(readError);
        scene_ = std::move(candidate);
        history_.clear();
        reportSceneLoadFailure("Recovered backup " + args[0] + " into memory. Original main.scene was not modified. Use 'save recovery' first.");
        return true;
    };
    registry_["recover-unverified"] = [this](const auto& args) {
        if (runtimeReadOnly_) return error("Stop Play Mode before recovery.");
        if (args.size() != 1 || args[0].empty() ||
            !std::all_of(args[0].begin(), args[0].end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
            return error("Usage: recover-unverified <backup-number> (ONLY for legacy backups with no manifest)");
        const auto source = scenesDirectory_ / "main.scene";
        const auto backup = scenesDirectory_ / ".backups" / ("main.scene.bak." + args[0]);
        Scene candidate;
        std::string readError;
        if (!SceneSerializer::LoadBackup(candidate, source, backup, readError, true)) return error(readError);
        log(LogLevel::Warning, "[RECOVERY] Loading UNVERIFIED legacy backup; SHA-256 provenance unavailable. Inspect it before use.");
        scene_ = std::move(candidate);
        history_.clear();
        reportSceneLoadFailure("Recovered UNVERIFIED legacy backup " + args[0] + " into memory. Original main.scene was not modified. Use 'save recovery' first.");
        return true;
    };
    registry_["clear"] = [this](const auto& args) {
        if (!args.empty()) return error("Usage: clear");
        return change([](Scene& s, std::string& response) {
            s.clear(); response = "Scene cleared."; return true;
        });
    };
    registry_["undo"] = [this](const auto& args) {
        if (runtimeReadOnly_) return error("Stop Play Mode before undo.");
        if (!args.empty()) return error("Usage: undo");
        if (!history_.Undo(scene_)) return error("Nothing to undo.");
        log(LogLevel::Success, "[SUCCESS] Undo."); return true;
    };
    registry_["redo"] = [this](const auto& args) {
        if (runtimeReadOnly_) return error("Stop Play Mode before redo.");
        if (!args.empty()) return error("Usage: redo");
        if (!history_.Redo(scene_)) return error("Nothing to redo.");
        log(LogLevel::Success, "[SUCCESS] Redo."); return true;
    };
    const auto scenePath = [this](const std::vector<std::string>& args, std::filesystem::path& path) {
        if (args.size() > 1) return false;
        const auto name = args.empty() ? std::string("main") : args[0];
        if (!validFilename(name)) return false;
        path = scenesDirectory_ / (name + ".scene");
        return true;
    };
    registry_["save"] = [this, scenePath](const auto& args) {
        if (runtimeReadOnly_) return error("Stop Play Mode before saving.");
        std::filesystem::path path;
        if (!scenePath(args, path)) return error("Usage: save [sceneName]");
        if (sceneLoadBlocked() && NameValidation::equalFolded(path.filename().string(), "main.scene"))
            return error("main.scene has a failed load and is protected: " + sceneLoadFailure_ +
                ". Fix the file and run load, or save a recovery copy with 'save recovery'.");
        std::error_code ec;
        std::filesystem::create_directories(scenesDirectory_, ec);
        if (ec) return error("Cannot create scenes directory.");
        std::string message;
        const bool mainScene = NameValidation::equalFolded(path.filename().string(), "main.scene");
        std::string committedBytes;
        // During recovery, Save As must be create-only, including when a
        // competing program creates the chosen filename after the GUI checks.
        // Normal named-scene saves retain their existing behavior.
        const std::optional<std::string> missingScene;
        const FileRevision missingRevision;
        const auto outcome = mainScene
            ? SceneSerializer::SaveDetailed(scene_, path, &savedMainFileBytes_, &savedMainRevision_,
                                            message, nullptr, &committedBytes)
            : sceneLoadBlocked()
                ? SceneSerializer::SaveDetailed(scene_, path, &missingScene,
                                                &missingRevision, message)
                : SceneSerializer::SaveDetailed(scene_, path, nullptr, nullptr, message);
        const bool saved = outcome == AtomicWriteOutcome::Published;
        if (!saved) {
            // Conflict at the publish boundary and uncertain durability are
            // not ordinary failed saves: prohibit Ctrl+S retry until reload.
            if (mainScene && (outcome == AtomicWriteOutcome::PublishedDurabilityUncertain ||
                              outcome == AtomicWriteOutcome::ConflictRestored ||
                              outcome == AtomicWriteOutcome::ConflictPublished)) {
                reportSceneLoadFailure(message);
            }
            if (mainScene) {
                if (message.find("Scene changed externally") != std::string::npos ||
                    message.find("Scene changed on disk") != std::string::npos) {
                    reportSceneLoadFailure(message);
                }
                std::optional<std::string> current;
                std::string inspectError;
                if (!readTextIfPresent(path, 16u * 1024u * 1024u, current, inspectError) ||
                    current != savedMainFileBytes_) {
                    reportSceneLoadFailure("Main scene changed or became inaccessible since loading. " +
                        (inspectError.empty() ? message : inspectError));
                }
            }
            return error(message);
        }
        // The editor tracks main.scene as its working scene. Saving a copy
        // must not claim that main.scene has been persisted.
        if (!sceneLoadBlocked() && mainScene) {
            // Re-read after a successful publish. Never adopt an external
            // version as the clean baseline for our different in-memory scene.
            std::optional<std::string> visible;
            FileRevision visibleRevision;
            std::string readError;
            if (!readFileRevision(path, 16u*1024u*1024u, visible, visibleRevision, readError) ||
                !visible || *visible != committedBytes) {
                reportSceneLoadFailure("Scene changed immediately after publication; keep your working copy and resolve the conflict.");
                return error("Post-save verification detected an external change.");
            }
            markSceneSaved(visibleRevision, std::move(visible));
        }
        log(LogLevel::Success, "[SUCCESS] Saved " + path.filename().string());
        return true;
    };
    registry_["load"] = [this, scenePath](const auto& args) {
        std::filesystem::path path;
        if (!scenePath(args, path)) return error("Usage: load [sceneName]");
        // Parse into a detached candidate FIRST. A failed read does not alter
        // the current scene, Undo state, or saved baseline.
        Scene candidate;
        std::string readError;
        FileRevision loadedRevision;
        std::optional<std::string> loadedBytes;
        if (!SceneSerializer::Load(candidate, path, readError, &loadedRevision, &loadedBytes)) {
            if (NameValidation::equalFolded(path.filename().string(), "main.scene")) reportSceneLoadFailure(readError);
            else error(readError);
            return false;
        }
        const bool result = change([candidate = std::move(candidate), filename = path.filename().string()]
                                   (Scene& s, std::string& response) mutable {
            s = std::move(candidate);
            response = "Loaded " + filename;
            return true;
        });
        if (result) {
            if (NameValidation::equalFolded(path.filename().string(), "main.scene")) {
                sceneLoadFailure_.clear();
                markSceneSaved(loadedRevision, std::move(loadedBytes));
            }
        }
        return result;
    };
    registry_["cls"] = [this](const auto& args) {
        if (!args.empty()) return error("Usage: cls");
        clearLog(); return true;
    };
    registry_["exit"] = [this](const auto& args) {
        if (!args.empty()) return error("Usage: exit");
        closeRequested_ = true; return true;
    };
}

bool CommandSystem::execute(const std::string& line) {
    const std::string command = trim(line);
    if (command.empty()) return true;
    log(LogLevel::Info, "GameEngine > " + command);
    Arguments tokens;
    std::vector<bool> quotedTokens;
    if (!tokenize(command, tokens, &quotedTokens)) return error("Unclosed quote in command.");
    if (tokens.empty()) return true;
    const auto action = lowercase(tokens.front());
    // Preserve `select none` as deselect, but `select "none"` is a literal name.
    if (action == "select" && tokens.size() == 2 && quotedTokens[1] && lowercase(tokens[1]) == "none") {
        const auto* named = std::as_const(scene_).find(tokens[1]);
        if (!named) return error("Object '" + tokens[1] + "' not found.");
        return selectObject(named->id);
    }
    // Commands that write to the scene or to disk are unavailable in play mode.
    // Runtime movement goes directly through RuntimeSession (temporary scene state).
    if (runtimeReadOnly_) {
        // Git read-only queries remain useful while testing the game.
        if (action == "vc" && tokens.size() == 2) {
            const std::string subcommand = lowercase(tokens[1]);
            if (subcommand == "status" || subcommand == "log" || subcommand == "branches") {
                tokens.erase(tokens.begin());
                return registry_.at("vc")(tokens);
            }
        }
        static constexpr const char* blocked[] = {
            "add", "delete", "duplicate", "rename", "move", "rotate", "scale",
            "color", "visible", "clear", "undo", "redo", "save", "load", "recover", "paste", "nudge", "light", "vc"
        };
        for (const char* verb : blocked) {
            if (action == verb) return error("Stop Play Mode before using '" + action + "'.");
        }
    }
    const auto it = registry_.find(action);
    if (it == registry_.end()) return error("Unknown command '" + action + "'. Type 'help'.");
    tokens.erase(tokens.begin());
    return it->second(tokens);
}
