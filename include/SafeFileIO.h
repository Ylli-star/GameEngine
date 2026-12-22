#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

// Reads bounded file content, distinguishes a missing file from a damaged or
// inaccessible one, and refuses symlinks / non-regular files.
bool readTextIfPresent(const std::filesystem::path& path, std::size_t limit,
                       std::optional<std::string>& content, std::string& error);

// Revision of a single open file handle, captured on load. SHA-256 protects
// content comparison; identity/size/time detect replacement and metadata edits.
struct FileRevision {
    bool exists = false;
    std::uint64_t identityA = 0;
    std::uint64_t identityB = 0;
    std::uint64_t size = 0;
    std::uint64_t modifiedA = 0;
    std::uint64_t modifiedB = 0;
    std::string sha256;
    bool operator==(const FileRevision& other) const {
        return exists == other.exists && (!exists || (
            identityA == other.identityA && identityB == other.identityB &&
            size == other.size && modifiedA == other.modifiedA &&
            modifiedB == other.modifiedB && sha256 == other.sha256));
    }
    bool operator!=(const FileRevision& other) const { return !(*this == other); }
};

// Snapshot from the SAME OS handle, detecting writes during the read.
bool readFileRevision(const std::filesystem::path& path, std::size_t limit,
                      std::optional<std::string>& content, FileRevision& revision,
                      std::string& error);

// Distinguishes a failure before publish from a completed replacement whose
// directory durability could not be confirmed. In the latter case, the file
// may already contain the new data: callers must not assume rollback.
enum class AtomicWriteOutcome {
    NotPublished,
    Published,
    PublishedDurabilityUncertain,
    ConflictRestored,  // legacy outcome; retained for API compatibility, no automatic rollback
    ConflictPublished  // both versions retained; destination may have changed
};

AtomicWriteOutcome writeTextAtomicallyWithOutcome(const std::filesystem::path& path,
                                                    const std::string& contents,
                                                    std::string& error);

// Writes in a unique, private staging directory adjacent to the destination,
// flushes the staged file, then replaces the destination atomically where the
// platform supports it. The original is not opened with truncation.
bool writeTextAtomically(const std::filesystem::path& path,
                         const std::string& contents, std::string& error);

// Atomically publishes a new file, failing if the destination already exists.
// Used for immutable scene backups (never overwrites older revisions).
bool writeNewTextAtomically(const std::filesystem::path& path,
                            const std::string& contents, std::string& error);

// Deterministic fault injection. The editor never supplies these callbacks;
// tests use them to reproduce external editors writing at commit boundaries.
struct AtomicWriteFaultHooks {
    enum class DirectorySyncFault { None, OpenFailure, FlushFailure };
    std::function<void()> beforePublish;
    std::function<void()> afterPublish;
    // Test-only: external writer runs after conflict was detected and immediately
    // before the prior implementation would attempt rollback.
    std::function<void()> beforeConflictResolution;
    DirectorySyncFault directorySyncFault = DirectorySyncFault::None;
};

// Compare-and-publish for an existing scene. On Linux/macOS this uses atomic
// exchange and verifies the displaced version; on Windows ReplaceFileW supplies
// the displaced version. An uncooperative external writer cannot be locked out:
// conflicts are returned explicitly, never silently treated as a successful save.
AtomicWriteOutcome writeTextConditionally(const std::filesystem::path& path,
                                          const std::string& contents,
                                          const std::optional<std::string>& expected,
                                          const FileRevision& expectedRevision,
                                          std::string& error,
                                          const AtomicWriteFaultHooks* hooks = nullptr);
