#pragma once
#include "Scene.h"
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class ISceneCommand {
public:
    virtual ~ISceneCommand() = default;
    virtual bool Execute(Scene& scene, std::string& response) = 0;
    virtual void Undo(Scene& scene) = 0;
    virtual void Redo(Scene& scene) = 0;
};

// Store only changed entities (and order when membership changes).
// The full copy exists briefly during Execute for safe failure rollback, not in history.
class SceneEditCommand final : public ISceneCommand {
public:
    using Action = std::function<bool(Scene&, std::string&)>;
    explicit SceneEditCommand(Action action, std::string coalesceKey = {})
        : action_(std::move(action)), coalesceKey_(std::move(coalesceKey)) {}
    bool Execute(Scene& scene, std::string& response) override;
    void Undo(Scene& scene) override { apply(scene, false); }
    void Redo(Scene& scene) override { apply(scene, true); }
    bool tryCoalesce(const SceneEditCommand& newer);
    // A command with identical before/after values must not consume Undo.
    bool hasEffect() const;
private:
    struct EntityChange {
        std::uint64_t id = 0;
        std::optional<SceneObject> before, after;
    };
    void apply(Scene& scene, bool forward) const;
    Action action_;
    std::string coalesceKey_;
    std::chrono::steady_clock::time_point created_{};
    std::uint64_t beforeSelected_ = 0, afterSelected_ = 0;
    std::vector<EntityChange> changes_;
    std::vector<std::uint64_t> beforeOrder_, afterOrder_;
    bool structural_ = false;
};

// Append-only edit: avoids copying and diffing the entire scene for every add,
// duplicate or paste. Undo/redo still preserve the same stable entity ID.
class SceneAddCommand final : public ISceneCommand {
public:
    SceneAddCommand(SceneObject object, std::string prefix, std::string suffix)
        : object_(std::move(object)), prefix_(std::move(prefix)), suffix_(std::move(suffix)) {}
    bool Execute(Scene& scene, std::string& response) override;
    void Undo(Scene& scene) override;
    void Redo(Scene& scene) override;
private:
    SceneObject object_;
    std::string prefix_, suffix_;
    std::uint64_t beforeSelection_ = 0;
};

class UndoHistory {
public:
    bool Execute(Scene& scene, std::unique_ptr<ISceneCommand> command, std::string& response);
    bool Undo(Scene& scene);
    bool Redo(Scene& scene);
    void clear() { undo_.clear(); redo_.clear(); }
private:
    static constexpr std::size_t maxEntries_ = 100;
    std::vector<std::unique_ptr<ISceneCommand>> undo_;
    std::vector<std::unique_ptr<ISceneCommand>> redo_;
};
