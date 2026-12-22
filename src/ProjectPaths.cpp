#include "ProjectPaths.h"
#include <stdexcept>
#include <vector>

std::filesystem::path locateProjectRoot(
    const std::filesystem::path& executable,
    const std::filesystem::path& workingDirectory,
    std::optional<std::filesystem::path> overrideRoot) {
    std::vector<std::filesystem::path> candidates;
    if (overrideRoot && !overrideRoot->empty()) candidates.push_back(*overrideRoot);
    if (!workingDirectory.empty()) candidates.push_back(workingDirectory);
    const auto absExecutable = executable.is_absolute() ? executable : workingDirectory / executable;
    auto folder = absExecutable.lexically_normal().parent_path();
    for (int i = 0; i < 5 && !folder.empty(); ++i) {
        candidates.push_back(folder);
        const auto parent = folder.parent_path();
        if (parent == folder) break;
        folder = parent;
    }
    for (const auto& root : candidates) {
        if (root.empty()) continue;
        std::error_code ec;
        if (std::filesystem::is_regular_file(root / "commands" / "cube.txt", ec) && !ec &&
            std::filesystem::is_directory(root / "scenes", ec) && !ec) return root;
    }
    throw std::runtime_error(
        "GameEngine project root not found. Start from the project folder or set GAMEENGINE_PROJECT_ROOT.");
}
