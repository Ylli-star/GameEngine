#pragma once
#include "Scene.h"
#include "SafeFileIO.h"
#include <filesystem>
#include <optional>
#include <string>

// Versioned scene format with quoted strings; transactional loading.
class SceneSerializer {
public:
    static bool Save(const Scene& scene, const std::filesystem::path& file, std::string& error);
    // Refuse saves if the existing file differs from the last successful load/save.
    // std::nullopt means the caller observed a missing file.
    static bool SaveIfUnchanged(const Scene& scene, const std::filesystem::path& file,
                                const std::optional<std::string>& expectedBytes, std::string& error);
    static AtomicWriteOutcome SaveDetailed(const Scene& scene, const std::filesystem::path& file,
                                            const std::optional<std::string>* expectedBytes,
                                            const FileRevision* expectedRevision, std::string& error,
                                            const AtomicWriteFaultHooks* hooks = nullptr,
                                            std::string* committedBytes = nullptr);
    // Recover an older scene from a verified backup INTO MEMORY only.
    // Saving the recovery requires an explicit separate filename.
    static bool LoadBackup(Scene& scene, const std::filesystem::path& originalFile,
                           const std::filesystem::path& backupFile, std::string& error,
                           bool allowUnverifiedLegacy = false);
    static bool Load(Scene& scene, const std::filesystem::path& file, std::string& error,
                     FileRevision* revision = nullptr,
                     std::optional<std::string>* loadedBytes = nullptr);
    static bool LoadText(Scene& scene, const std::string& data, std::string& error);
};
