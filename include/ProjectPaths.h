#pragma once
#include <filesystem>
#include <optional>

// Resolve resources relative to the executable/current working directory at runtime.
// Throws with a helpful error if the project is not discoverable.
std::filesystem::path locateProjectRoot(
    const std::filesystem::path& executable,
    const std::filesystem::path& workingDirectory,
    std::optional<std::filesystem::path> overrideRoot = std::nullopt);
