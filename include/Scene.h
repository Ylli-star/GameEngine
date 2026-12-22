#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include "NameValidation.h"
#include <unordered_map>
#include <unordered_set>

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct SceneObject {
    std::uint64_t id = 0; // Stable across rename and scene serialization.
    std::string name = "Cube";
    std::string type = "cube";
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 rotation{0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};
    Vec3 color{0.04f, 0.42f, 1.0f};
    bool visible = true;
    // Light component (used only when type == "light").
    std::string lightKind = "point"; // point or directional
    float intensity = 2.0f; // [0, 20]
    float range = 12.0f; // point-light radius, [0.1, 1000]
};

class Scene {
public:
    // Use rename() for names and keep IDs immutable. The legacy mutable object
    // API is retained for transforms/materials; objects() invalidates indices.
    SceneObject& add(SceneObject object);
    bool remove(const std::string& name);
    bool rename(const std::string& oldName, const std::string& requestedName);
    void clear();
    // For the serializer only: objects must already have validated unique names/IDs.
    void replaceLoadedObjects(std::vector<SceneObject> objects);

    SceneObject* find(const std::string& name);
    const SceneObject* find(const std::string& name) const;
    SceneObject* findId(std::uint64_t id);
    const SceneObject* findId(std::uint64_t id) const;
    SceneObject* selected();
    const SceneObject* selected() const;
    void select(int index);
    void selectId(std::uint64_t id);

    std::string uniqueName(const std::string& requested, std::uint64_t excludeId = 0) const;
    int selectedIndex() const { return selectedIndex_; }
    std::vector<SceneObject>& objects() { indexValid_ = false; return objects_; }
    const std::vector<SceneObject>& objects() const { return objects_; }

private:
    std::vector<SceneObject> objects_;
    int selectedIndex_ = -1;
    std::uint64_t nextId_ = 1;
    // Mutable objects() is retained for compatibility and explicitly invalidates
    // the caches. Internal mutation methods keep them in sync incrementally.
    mutable bool indexValid_ = true;
    mutable std::map<std::string, std::size_t, NameValidation::FoldedLess> nameIndex_;
    mutable std::unordered_set<std::uint64_t> idIndex_;
    mutable std::unordered_map<std::string, std::uint64_t> suffixHints_;
    void rebuildIndex() const;
    std::string makeUniqueName(const std::string& requested, std::uint64_t excludeId,
                               std::uint64_t* usedSuffix) const;
    void addIndex(const SceneObject& object, std::size_t position);
    void removeIndex(const SceneObject& object);

};
