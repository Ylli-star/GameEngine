#include "Scene.h"
#include "NameValidation.h"
#include "TransformValidation.h"
#include <stdexcept>

#include <algorithm>
#include <limits>
#include <string_view>
#include <utility>

void Scene::rebuildIndex() const {
    if (indexValid_) return;
    nameIndex_.clear();
    idIndex_.clear();
    suffixHints_.clear();
    for (std::size_t i = 0; i < objects_.size(); ++i) {
        nameIndex_.emplace(NameValidation::fold(objects_[i].name), i);
        idIndex_.insert(objects_[i].id);
    }
    indexValid_ = true;
}

void Scene::addIndex(const SceneObject& object, std::size_t position) {
    if (!indexValid_) return;
    nameIndex_.emplace(NameValidation::fold(object.name), position);
    idIndex_.insert(object.id);
}

void Scene::removeIndex(const SceneObject& object) {
    if (!indexValid_) return;
    if (const auto it = nameIndex_.find(std::string_view(object.name)); it != nameIndex_.end())
        nameIndex_.erase(it);
    idIndex_.erase(object.id);
    // A deleted suffix can now be reused. Resetting hints does not invalidate
    // the O(1) membership cache and preserves the historical lowest-free suffix.
    suffixHints_.clear();
}

std::string Scene::makeUniqueName(const std::string& requested, std::uint64_t excludeId,
                                  std::uint64_t* usedSuffix) const {
    if (usedSuffix) *usedSuffix = 0;
    rebuildIndex();
    if (!NameValidation::validUtf8(requested)) throw std::invalid_argument("Object name is not valid UTF-8.");
    const std::string base = NameValidation::truncate(requested.empty() ? "Object" : requested, 128);
    const auto exists = [this, excludeId](const std::string& candidate) {
        const auto it = nameIndex_.find(std::string_view(candidate));
        return it != nameIndex_.end() && objects_[it->second].id != excludeId;
    };
    if (!exists(base)) return base;
    const std::string folded = NameValidation::fold(base);
    std::uint64_t suffix = 1;
    const auto hint = suffixHints_.find(folded);
    if (hint != suffixHints_.end()) suffix = hint->second;
    for (;; ++suffix) {
        const std::string suffixText = " (" + std::to_string(suffix) + ")";
        if (suffixText.size() >= 128) throw std::overflow_error("Exhausted object name suffixes.");
        const std::string candidate = NameValidation::truncate(base, 128 - suffixText.size()) + suffixText;
        if (!exists(candidate)) {
            if (usedSuffix) *usedSuffix = suffix;
            return candidate;
        }
    }
}

std::string Scene::uniqueName(const std::string& requested, std::uint64_t excludeId) const {
    // Query-only: must not reserve a suffix or change the next add's result.
    return makeUniqueName(requested, excludeId, nullptr);
}

SceneObject& Scene::add(SceneObject object) {
    if (!TransformValidation::validScale(object.scale)) throw std::invalid_argument("Invalid object scale.");
    rebuildIndex();
    const std::string originalBase = NameValidation::truncate(object.name.empty() ? "Object" : object.name, 128);
    std::uint64_t usedSuffix = 0;
    object.name = makeUniqueName(object.name, 0, &usedSuffix);
    constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
    if (object.id == 0 || object.id == maximum || idIndex_.count(object.id) != 0) {
        while (nextId_ == 0 || nextId_ == maximum || idIndex_.count(nextId_) != 0)
            nextId_ = (nextId_ >= maximum - 1) ? 1 : nextId_ + 1;
        object.id = nextId_;
        nextId_ = (nextId_ >= maximum - 1) ? 1 : nextId_ + 1;
    } else if (object.id >= nextId_) {
        nextId_ = object.id >= maximum - 1 ? 1 : object.id + 1;
    }
    // Prepare lookup keys before vector mutation. If an allocation in either
    // index fails, roll the append back rather than leaving a half-indexed scene.
    const std::string foldedName = NameValidation::fold(object.name);
    const std::string foldedBase = usedSuffix != 0 ? NameValidation::fold(originalBase) : std::string{};
    const std::uint64_t id = object.id;
    const int previousSelection = selectedIndex_;
    objects_.push_back(std::move(object));
    try {
        nameIndex_.emplace(foldedName, objects_.size() - 1);
        idIndex_.insert(id);
        if (usedSuffix != 0) suffixHints_[foldedBase] = usedSuffix + 1;
        selectedIndex_ = static_cast<int>(objects_.size()) - 1;
    } catch (...) {
        nameIndex_.erase(foldedName);
        idIndex_.erase(id);
        if (usedSuffix != 0) suffixHints_.erase(foldedBase);
        objects_.pop_back();
        selectedIndex_ = previousSelection;
        indexValid_ = false; // Rebuild lazily after any partial index mutation.
        throw;
    }
    return objects_.back();
}

bool Scene::rename(const std::string& oldName, const std::string& requestedName) {
    if (!NameValidation::validName(requestedName)) return false;
    rebuildIndex();
    SceneObject* object = find(oldName);
    if (!object) return false;
    const std::uint64_t id = object->id;
    const std::string replacement = uniqueName(requestedName, id);
    if (object->name == replacement) return true;
    removeIndex(*object);
    object->name = replacement;
    const auto index = static_cast<std::size_t>(object - objects_.data());
    addIndex(*object, index);
    return true;
}

bool Scene::remove(const std::string& name) {
    rebuildIndex();
    const auto it = nameIndex_.find(std::string_view(name));
    if (it == nameIndex_.end()) return false;
    const std::size_t i = it->second;
    removeIndex(objects_[i]);
    objects_.erase(objects_.begin() + static_cast<std::ptrdiff_t>(i));
    // Erase shifts all following indices; rebuilding once is safer than a
    // potentially stale index after a structural edit.
    indexValid_ = false;
    if (objects_.empty()) selectedIndex_ = -1;
    else if (selectedIndex_ == static_cast<int>(i))
        selectedIndex_ = static_cast<int>(i < objects_.size() ? i : objects_.size() - 1);
    else if (selectedIndex_ > static_cast<int>(i)) --selectedIndex_;
    return true;
}

void Scene::clear() {
    objects_.clear();
    selectedIndex_ = -1;
    nameIndex_.clear();
    idIndex_.clear();
    suffixHints_.clear();
    indexValid_ = true;
}

void Scene::replaceLoadedObjects(std::vector<SceneObject> objects) {
    objects_ = std::move(objects);
    selectedIndex_ = objects_.empty() ? -1 : 0;
    nextId_ = 1;
    constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
    for (const auto& object : objects_) {
        if (object.id >= nextId_)
            nextId_ = object.id >= maximum - 1 ? 1 : object.id + 1;
    }
    indexValid_ = false;
    rebuildIndex();
}

SceneObject* Scene::find(const std::string& name) {
    rebuildIndex();
    const auto it = nameIndex_.find(std::string_view(name));
    if (it == nameIndex_.end()) return nullptr;
    indexValid_ = false; // Caller receives mutable pointer and may edit the name.
    return &objects_[it->second];
}
const SceneObject* Scene::find(const std::string& name) const {
    rebuildIndex();
    const auto it = nameIndex_.find(std::string_view(name));
    return it == nameIndex_.end() ? nullptr : &objects_[it->second];
}
SceneObject* Scene::findId(std::uint64_t id) {
    // ID lookup is rarely used in bulk compared with name generation; keep the
    // original stable pointer semantics without indexing vectors by stale offsets.
    for (auto& object : objects_) if (object.id == id) {
        indexValid_ = false;
        return &object;
    }
    return nullptr;
}
const SceneObject* Scene::findId(std::uint64_t id) const {
    for (const auto& object : objects_) if (object.id == id) return &object;
    return nullptr;
}
SceneObject* Scene::selected() {
    if (selectedIndex_ < 0 || selectedIndex_ >= static_cast<int>(objects_.size())) return nullptr;
    indexValid_ = false;
    return &objects_[static_cast<std::size_t>(selectedIndex_)];
}
const SceneObject* Scene::selected() const {
    if (selectedIndex_ < 0 || selectedIndex_ >= static_cast<int>(objects_.size())) return nullptr;
    return &objects_[static_cast<std::size_t>(selectedIndex_)];
}
void Scene::select(int index) {
    selectedIndex_ = (index >= 0 && index < static_cast<int>(objects_.size())) ? index : -1;
}
void Scene::selectId(std::uint64_t id) {
    for (std::size_t i = 0; i < objects_.size(); ++i) {
        if (objects_[i].id == id) { selectedIndex_ = static_cast<int>(i); return; }
    }
    selectedIndex_ = -1;
}
