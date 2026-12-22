#include "UndoHistory.h"
#include <algorithm>
#include <chrono>
#include <unordered_map>
#include <utility>

namespace {
bool equalVec(Vec3 a, Vec3 b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}
bool equalObject(const SceneObject& a, const SceneObject& b) {
    return a.id == b.id && a.name == b.name && a.type == b.type && a.visible == b.visible &&
           equalVec(a.position, b.position) && equalVec(a.rotation, b.rotation) &&
           equalVec(a.scale, b.scale) && equalVec(a.color, b.color) &&
        a.lightKind == b.lightKind && a.intensity == b.intensity && a.range == b.range;
}
std::uint64_t selectedId(const Scene& scene) {
    return std::as_const(scene).selected() ? std::as_const(scene).selected()->id : 0;
}
}

bool SceneEditCommand::Execute(Scene& scene, std::string& response) {
    Scene before = scene;
    try {
        if (!action_(scene, response)) { scene = std::move(before); return false; }
        beforeSelected_ = selectedId(before);
        afterSelected_ = selectedId(scene);
        std::unordered_map<std::uint64_t, const SceneObject*> oldObjects;
        std::unordered_map<std::uint64_t, const SceneObject*> newObjects;
        oldObjects.reserve(std::as_const(before).objects().size());
        newObjects.reserve(std::as_const(scene).objects().size());
        for (const auto& object : std::as_const(before).objects()) oldObjects[object.id] = &object;
        for (const auto& object : std::as_const(scene).objects()) newObjects[object.id] = &object;
        structural_ = oldObjects.size() != newObjects.size();
        for (const auto& object : std::as_const(before).objects()) {
            const auto it = newObjects.find(object.id);
            if (it == newObjects.end()) {
                structural_ = true;
                changes_.push_back({object.id, object, std::nullopt});
            } else if (!equalObject(object, *it->second)) {
                changes_.push_back({object.id, object, *it->second});
            }
        }
        for (const auto& object : std::as_const(scene).objects()) {
            if (oldObjects.find(object.id) == oldObjects.end()) {
                structural_ = true;
                changes_.push_back({object.id, std::nullopt, object});
            }
        }
        if (!structural_) {
            for (std::size_t i = 0; i < std::as_const(before).objects().size(); ++i) {
                if (std::as_const(before).objects()[i].id != std::as_const(scene).objects()[i].id) {
                    structural_ = true;
                    break;
                }
            }
        }
        if (structural_) {
            beforeOrder_.reserve(std::as_const(before).objects().size());
            afterOrder_.reserve(std::as_const(scene).objects().size());
            for (const auto& object : std::as_const(before).objects()) beforeOrder_.push_back(object.id);
            for (const auto& object : std::as_const(scene).objects()) afterOrder_.push_back(object.id);
        }
        created_ = std::chrono::steady_clock::now();
        return true;
    } catch (...) { scene = std::move(before); throw; }
}

void SceneEditCommand::apply(Scene& scene, bool forward) const {
    if (!structural_) {
        for (const auto& change : changes_) {
            if (auto* object = scene.findId(change.id)) {
                const auto& state = forward ? change.after : change.before;
                if (state) *object = *state;
            }
        }
        scene.selectId(forward ? afterSelected_ : beforeSelected_);
        return;
    }
    std::unordered_map<std::uint64_t, SceneObject> objects;
    objects.reserve(std::as_const(scene).objects().size() + changes_.size());
    for (const auto& o : std::as_const(scene).objects()) objects.emplace(o.id, o);
    for (const auto& change : changes_) {
        const auto& state = forward ? change.after : change.before;
        if (state) objects[change.id] = *state;
        else objects.erase(change.id);
    }
    const auto& order = forward ? afterOrder_ : beforeOrder_;
    std::vector<SceneObject> reordered;
    reordered.reserve(order.size());
    for (auto id : order) {
        const auto it = objects.find(id);
        if (it != objects.end()) reordered.push_back(std::move(it->second));
    }
    scene.replaceLoadedObjects(std::move(reordered));
    scene.selectId(forward ? afterSelected_ : beforeSelected_);
}

bool SceneEditCommand::hasEffect() const {
    if (structural_) return true;
    for (const auto& change : changes_) {
        if (!change.before || !change.after || !equalObject(*change.before, *change.after)) return true;
    }
    return false;
}

bool SceneEditCommand::tryCoalesce(const SceneEditCommand& newer) {
    if (coalesceKey_.empty() || coalesceKey_ != newer.coalesceKey_ || structural_ || newer.structural_ ||
        changes_.size() != 1 || newer.changes_.size() != 1 ||
        changes_[0].id != newer.changes_[0].id ||
        newer.created_ < created_ || newer.created_ - created_ > std::chrono::milliseconds(350)) return false;
    changes_[0].after = newer.changes_[0].after;
    afterSelected_ = newer.afterSelected_;
    created_ = newer.created_;
    return true;
}

bool SceneAddCommand::Execute(Scene& scene, std::string& response) {
    if (std::as_const(scene).objects().size() >= 10000) {
        response = "Maximum scene object count (10000).";
        return false;
    }
    beforeSelection_ = std::as_const(scene).selected() ? std::as_const(scene).selected()->id : 0;
    object_ = scene.add(object_);
    response = prefix_ + object_.name + suffix_;
    return true;
}

void SceneAddCommand::Undo(Scene& scene) {
    scene.remove(object_.name);
    scene.selectId(beforeSelection_);
}

void SceneAddCommand::Redo(Scene& scene) {
    object_ = scene.add(object_);
}

bool UndoHistory::Execute(Scene& scene, std::unique_ptr<ISceneCommand> command, std::string& response) {
    if (!command->Execute(scene, response)) return false;
    auto* next = dynamic_cast<SceneEditCommand*>(command.get());
    // Keep redo intact if an edit had no effect on the scene.
    if (next && !next->hasEffect()) return true;
    redo_.clear();
    if (!undo_.empty()) {
        auto* last = dynamic_cast<SceneEditCommand*>(undo_.back().get());
        if (last && next && last->tryCoalesce(*next)) {
            // Two opposite nudges can cancel completely inside the coalesce window.
            if (!last->hasEffect()) undo_.pop_back();
            return true;
        }
    }
    if (undo_.size() >= maxEntries_) undo_.erase(undo_.begin());
    undo_.push_back(std::move(command));
    return true;
}

bool UndoHistory::Undo(Scene& scene) {
    if (undo_.empty()) return false;
    auto command = std::move(undo_.back());
    undo_.pop_back();
    command->Undo(scene);
    redo_.push_back(std::move(command));
    return true;
}

bool UndoHistory::Redo(Scene& scene) {
    if (redo_.empty()) return false;
    auto command = std::move(redo_.back());
    redo_.pop_back();
    command->Redo(scene);
    undo_.push_back(std::move(command));
    return true;
}
