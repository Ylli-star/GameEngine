#pragma once

#include "Scene.h"
#include "UndoHistory.h"
#include "VersionControl.h"
#include "SafeFileIO.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

enum class LogLevel { Info, Success, Warning, Error };
struct ConsoleLine { LogLevel level; std::string message; };

class CommandSystem {
public:
    CommandSystem(Scene& scene, std::filesystem::path commandsDirectory);
    bool execute(const std::string& line);
    bool loadObject(const std::string& scriptName, std::optional<Vec3> positionOverride = std::nullopt);
    void log(LogLevel level, std::string message);
    void clearLog() { lines_.clear(); }
    // Selection is a view-state change, not an undoable scene mutation.
    bool selectObject(std::uint64_t id, bool showTips = true);
    void selectionTips();
    bool copySelected();
    bool pasteClipboard();
    bool nudgeSelected(Vec3 delta);
    bool hasClipboard() const { return clipboard_.has_value(); }
    void setRuntimeReadOnly(bool value) { runtimeReadOnly_ = value; }
    bool runtimeReadOnly() const { return runtimeReadOnly_; }
    bool sceneDirty() const;
    void markSceneSaved();
    void markSceneSaved(const FileRevision& revision, std::optional<std::string> loadedBytes);
    // Blocks overwriting main.scene if it was present but could not be parsed.
    void reportSceneLoadFailure(std::string error);
    bool sceneLoadBlocked() const { return !sceneLoadFailure_.empty(); }
    const std::string& sceneLoadFailure() const { return sceneLoadFailure_; }
    bool closeRequested() const { return closeRequested_; }
    void cancelCloseRequest() { closeRequested_ = false; }
    const std::vector<ConsoleLine>& lines() const { return lines_; }
    std::vector<std::string> commandNames() const;
    VersionControl& versionControl() { return versionControl_; }
    const VersionControl& versionControl() const { return versionControl_; }

private:
    using Arguments = std::vector<std::string>;
    using Handler = std::function<bool(const Arguments&)>;
    using Change = SceneEditCommand::Action;
    void registerCommands();
    bool change(Change action, std::string coalesceKey = {});
    bool appendObject(SceneObject object, std::string prefix, std::string suffix);
    bool resolveTarget(const Arguments& args, std::size_t tailCount,
                       std::uint64_t& id, std::size_t& start, const std::string& usage);
    bool nudgeObject(std::uint64_t id, Vec3 delta);
    bool error(std::string message);
    Scene& scene_;
    std::filesystem::path commandsDirectory_;
    std::filesystem::path scenesDirectory_;
    std::vector<ConsoleLine> lines_;
    std::map<std::string, Handler> registry_;
    UndoHistory history_;
    VersionControl versionControl_;
    std::optional<SceneObject> clipboard_;
    std::vector<SceneObject> lastSavedObjects_;
    bool runtimeReadOnly_ = false;
    bool closeRequested_ = false;
    std::string sceneLoadFailure_;
    // Raw baseline prevents Ctrl+S from overwriting edits by external tools/Git.
    std::optional<std::string> savedMainFileBytes_;
    FileRevision savedMainRevision_;
};
