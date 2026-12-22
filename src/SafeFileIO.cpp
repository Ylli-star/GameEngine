#include "SafeFileIO.h"

#include <chrono>
#include <optional>
#include <algorithm>
#include <cstring>
#include <atomic>
#include <cstdint>
#include <fstream>
#include <system_error>
#ifdef _WIN32
#  define NOMINMAX
#  include <windows.h>
#else
#  include <cerrno>
#  include <fcntl.h>
#  include <unistd.h>
#  include <sys/stat.h>
#  if defined(__linux__)
#    include <sys/syscall.h>
#    include <linux/fs.h>
#  elif defined(__APPLE__)
#    include <stdio.h>
#  endif
#endif

namespace fs = std::filesystem;
namespace {
struct StagingDirectory {
    fs::path directory;
    ~StagingDirectory() {
        if (!directory.empty()) {
            std::error_code ec;
            fs::remove_all(directory, ec);
        }
    }
};

bool flushStagedFile(const fs::path& staged, std::string& error) {
#ifdef _WIN32
    HANDLE file = CreateFileW(staged.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) { error = "Cannot reopen staged file for flush."; return false; }
    const bool ok = FlushFileBuffers(file) != 0;
    CloseHandle(file);
    if (!ok) error = "FlushFileBuffers failed for staged file.";
    return ok;
#else
    const int file = open(staged.c_str(), O_RDONLY | O_CLOEXEC);
    if (file < 0) { error = "Cannot reopen staged file for fsync."; return false; }
    const bool ok = fsync(file) == 0;
    close(file);
    if (!ok) error = "fsync failed for staged file.";
    return ok;
#endif
}

// Both paths must be on the same filesystem. Never fall back to an
// unconditional rename for an existing scene: that would lose an external edit.
bool exchangePaths(const fs::path& left, const fs::path& right, std::string& error) {
#ifdef _WIN32
    (void)left; (void)right;
    error = "Windows uses ReplaceFileW with a displaced-file backup.";
    return false;
#elif defined(__linux__)
    const int rc = static_cast<int>(syscall(SYS_renameat2, AT_FDCWD, left.c_str(),
                                          AT_FDCWD, right.c_str(), RENAME_EXCHANGE));
    if (rc == 0) return true;
    error = "Atomic exchange failed: " + std::to_string(errno);
    return false;
#elif defined(__APPLE__)
    if (renamex_np(left.c_str(), right.c_str(), RENAME_SWAP) == 0) return true;
    error = "Atomic exchange failed: " + std::to_string(errno);
    return false;
#else
    (void)left; (void)right;
    error = "This platform lacks a verified atomic file-exchange API; refusing an unsafe overwrite.";
    return false;
#endif
}

// Preserve the displaced external version outside the transient staging dir.
// Use an exclusive hard-link creation so that an existing conflict is NEVER
// overwritten, even if the directory contains other saved conflicts.
bool preserveConflict(const fs::path& displaced, const fs::path& target, std::string& error) {
    for (unsigned n=1; n<=100000; ++n) {
        fs::path candidate = target;
        candidate += ".external-conflict." + std::to_string(n);
        std::error_code ec;
        fs::create_hard_link(displaced, candidate, ec);
        if (!ec) { error += " Displaced version preserved: " + candidate.string(); return true; }
        if (ec != std::errc::file_exists) {
            error += " WARNING: Could not preserve displaced external version: " + ec.message();
            return false;
        }
    }
    error += " WARNING: No free external-conflict slot.";
    return false;
}

// A conflicted edit remains recoverable even if the editor subsequently
// exits. Never overwrite an earlier conflict copy; failures are explicit.
bool preserveEditorDraft(const fs::path& destination, const std::string& bytes,
                         std::string& error) {
    for (unsigned n = 1; n <= 100000; ++n) {
        fs::path candidate = destination;
        candidate += ".working-conflict." + std::to_string(n);
        std::error_code ec;
        if (fs::exists(candidate, ec)) continue;
        if (ec) { error += " Cannot inspect working-copy slot: " + ec.message(); return false; }
        std::string writeError;
        if (!writeNewTextAtomically(candidate, bytes, writeError)) {
            error += " WARNING: cannot publish working conflict copy: " + writeError;
            return false;
        }
        error += " Editor version preserved: " + candidate.string();
        return true;
    }
    error += " WARNING: no free working-conflict slot.";
    return false;
}

AtomicWriteOutcome syncPublishedDirectory(const fs::path& destination, std::string& error,
                                         const AtomicWriteFaultHooks* hooks = nullptr) {
    if (hooks && hooks->directorySyncFault == AtomicWriteFaultHooks::DirectorySyncFault::OpenFailure) {
        error = "Replacement completed, but destination directory could not be opened for fsync (injected).";
        return AtomicWriteOutcome::PublishedDurabilityUncertain;
    }
    if (hooks && hooks->directorySyncFault == AtomicWriteFaultHooks::DirectorySyncFault::FlushFailure) {
        error = "Replacement completed, but directory fsync failed (injected); durability uncertain.";
        return AtomicWriteOutcome::PublishedDurabilityUncertain;
    }
#ifdef _WIN32
    (void)destination; (void)error;
    return AtomicWriteOutcome::Published; // Windows uses WRITE_THROUGH when applicable.
#else
    const fs::path parent = destination.parent_path().empty() ? fs::path(".") : destination.parent_path();
    const int directoryFd = open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directoryFd < 0) {
        error = "Replacement completed, but destination directory could not be opened for fsync.";
        return AtomicWriteOutcome::PublishedDurabilityUncertain;
    }
    const int result = fsync(directoryFd);
    close(directoryFd);
    if (result != 0) {
        error = "Replacement completed, but directory fsync failed; durability is uncertain.";
        return AtomicWriteOutcome::PublishedDurabilityUncertain;
    }
    return AtomicWriteOutcome::Published;
#endif
}

AtomicWriteOutcome replaceFile(const fs::path&, const fs::path&, bool, std::string&);

AtomicWriteOutcome replaceConditionally(const fs::path& staged, const fs::path& destination,
                                      const std::optional<std::string>& expected,
                                      const FileRevision& expectedRevision,
                                      const std::string& newBytes, std::string& error,
                                      const AtomicWriteFaultHooks* hooks) {
    if (hooks && hooks->beforePublish) hooks->beforePublish();
    if (!expected) return replaceFile(staged, destination, false, error);
#ifdef _WIN32
    fs::path displaced = staged.parent_path() / "displaced";
    if (!ReplaceFileW(destination.c_str(), staged.c_str(), displaced.c_str(),
                      0, nullptr, nullptr)) {
        error = "ReplaceFileW reported a failure (Windows error " +
                std::to_string(GetLastError()) + "). Publication may be partial or uncertain; "
                "inspect the destination and staging before retrying.";
        // On Windows some ReplaceFileW failures can leave files moved or
        // renamed. Never classify such a result as definitely NotPublished.
        return AtomicWriteOutcome::PublishedDurabilityUncertain;
    }
#else
    if (!exchangePaths(staged, destination, error)) return AtomicWriteOutcome::NotPublished;
    const fs::path displaced = staged;
#endif
    if (hooks && hooks->afterPublish) hooks->afterPublish();
    std::optional<std::string> displacedBytes;
    FileRevision displacedRevision;
    std::string readError;
    if (!readFileRevision(displaced, 16u * 1024u * 1024u, displacedBytes, displacedRevision, readError) ||
        !displacedBytes || *displacedBytes != *expected || displacedRevision != expectedRevision) {
        // No automatic rollback: comparing the destination followed by a
        // second rename/exchange has its own TOCTOU window. A non-cooperating
        // writer may change the destination between those operations, so
        // rollback could overwrite an even newer external version.
        // Keep the destination as-is and preserve both displaced and editor
        // versions under distinct, non-overwriting conflict filenames.
        error = "Concurrent external modification detected AT publish; "
                "automatic rollback is unsafe. Resolve the preserved versions manually.";
        if (hooks && hooks->beforeConflictResolution) hooks->beforeConflictResolution();
        const bool externalSaved = preserveConflict(displaced, destination, error);
        const bool editorSaved = preserveEditorDraft(destination, newBytes, error);
        if (!externalSaved || !editorSaved) {
            error += " WARNING: one or more conflict copies could not be committed; "
                     "keep the editor open and inspect the retained staging directory.";
            return AtomicWriteOutcome::ConflictPublished;
        }
        // The hard-link name for the displaced version is a directory entry;
        // sync it before reporting that both conflict copies were preserved.
        std::string conflictSyncError;
        if (syncPublishedDirectory(destination, conflictSyncError, hooks) !=
            AtomicWriteOutcome::Published) {
            error += " Conflict-copy directory durability uncertain: " + conflictSyncError;
            return AtomicWriteOutcome::PublishedDurabilityUncertain;
        }
        return AtomicWriteOutcome::ConflictPublished;
    }
    // A non-cooperating editor may have modified the NEW destination after
    // exchange (the afterPublish test hook reproduces exactly this case).
    // Never mark it clean if what is now visible is not what we wrote.
    std::optional<std::string> currentlyPublished;
    FileRevision publishedRevision;
    std::string currentError;
    if (!readFileRevision(destination, 16u * 1024u * 1024u,
                          currentlyPublished, publishedRevision, currentError) ||
        !currentlyPublished || *currentlyPublished != newBytes) {
        error = "[CONFLICT] Destination was externally modified during publication.";
        preserveConflict(displaced, destination, error);
        preserveEditorDraft(destination, newBytes, error);
        return AtomicWriteOutcome::ConflictPublished;
    }
    return syncPublishedDirectory(destination, error, hooks);
}

AtomicWriteOutcome replaceFile(const fs::path& staged, const fs::path& destination,
                 bool replaceExisting, std::string& error) {
#ifdef _WIN32
    const DWORD flags = MOVEFILE_WRITE_THROUGH |
        (replaceExisting ? MOVEFILE_REPLACE_EXISTING : DWORD{0});
    if (!MoveFileExW(staged.c_str(), destination.c_str(), flags)) {
        error = "Atomic scene/text replacement failed (Win32 error " + std::to_string(GetLastError()) + ").";
        return AtomicWriteOutcome::NotPublished;
    }
#else
    std::error_code ec;
    if (replaceExisting) {
        fs::rename(staged, destination, ec);
    } else {
        // link(2) is an atomic publish-if-absent on the same filesystem.
        fs::create_hard_link(staged, destination, ec);
        if (!ec) {
            std::error_code ignored;
            fs::remove(staged, ignored);
        }
    }
    if (ec) { error = "Atomic replacement/creation failed: " + ec.message(); return AtomicWriteOutcome::NotPublished; }
#endif
    return syncPublishedDirectory(destination, error);
}
} // namespace

bool readTextIfPresent(const fs::path& path, std::size_t limit,
                       std::optional<std::string>& content, std::string& error) {
    content.reset();
    std::error_code ec;
    const fs::file_status status = fs::symlink_status(path, ec);
    if (ec == std::errc::no_such_file_or_directory || status.type() == fs::file_type::not_found) return true;
    if (ec) { error = "Cannot inspect file: " + ec.message(); return false; }
    if (!fs::is_regular_file(status)) { error = "Refusing symlink or non-regular file: " + path.string(); return false; }
    const std::uintmax_t length = fs::file_size(path, ec);
    if (ec) { error = "Cannot inspect file size: " + ec.message(); return false; }
    if (length > limit) { error = "File exceeds allowed size."; return false; }
    std::ifstream input(path, std::ios::binary);
    if (!input) { error = "Cannot open file: " + path.string(); return false; }
    std::string bytes;
    bytes.reserve(static_cast<std::size_t>(length));
    char block[65536];
    while (input) {
        input.read(block, sizeof(block));
        const auto count = input.gcount();
        if (count > 0) {
            if (static_cast<std::size_t>(count) > limit - bytes.size()) {
                error = "File grew beyond allowed size while reading.";
                return false;
            }
            bytes.append(block, static_cast<std::size_t>(count));
        }
    }
    if (input.bad()) { error = "I/O error while reading file."; return false; }
    content = std::move(bytes);
    return true;
}

namespace {
AtomicWriteOutcome writeInternal(const fs::path& path, const std::string& contents,
                                 bool replaceExisting, std::string& error,
                                 const std::optional<std::string>* expected = nullptr,
                                 const FileRevision* expectedRevision = nullptr,
                                 const AtomicWriteFaultHooks* hooks = nullptr) {
    error.clear();
    const fs::path parent = path.parent_path().empty() ? fs::path(".") : path.parent_path();
    std::error_code ec;
    if (!fs::is_directory(parent, ec) || ec) {
        error = "Destination parent is missing or not a directory.";
        return AtomicWriteOutcome::NotPublished;
    }
    StagingDirectory stage;
    static std::atomic<std::uint64_t> sequence{0};
    const auto serial = sequence.fetch_add(1, std::memory_order_relaxed);
    const auto clock = std::chrono::steady_clock::now().time_since_epoch().count();
    for (unsigned int attempt = 0; attempt < 32; ++attempt) {
        const std::string name = ".gameengine-stage-" + std::to_string(clock) + "-" +
            std::to_string(serial) + "-" + std::to_string(attempt);
        const fs::path candidate = parent / name;
        if (fs::create_directory(candidate, ec)) {
            stage.directory = candidate;
#ifndef _WIN32
            if (chmod(stage.directory.c_str(), 0700) != 0) {
                error = "Cannot secure staging directory permissions.";
                return AtomicWriteOutcome::NotPublished;
            }
#endif
            break;
        }
        if (ec && ec != std::errc::file_exists) {
            error = "Cannot create staging directory: " + ec.message();
            return AtomicWriteOutcome::NotPublished;
        }
        ec.clear();
    }
    if (stage.directory.empty()) { error = "Cannot create unique staging directory."; return AtomicWriteOutcome::NotPublished; }
    const fs::path temporary = stage.directory / "data";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) { error = "Cannot open staged file."; return AtomicWriteOutcome::NotPublished; }
        output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        output.flush();
        output.close();
        if (!output) { error = "Staged write failed; original left untouched."; return AtomicWriteOutcome::NotPublished; }
    }
    if (!flushStagedFile(temporary, error)) return AtomicWriteOutcome::NotPublished;
#ifndef _WIN32
    // POSIX exchange replaces the INODE; it does not copy its permissions.
    // Preserve the prior mode/owner/group when replacing a scene. Never publish
    // a weaker-permission scene merely because the staging file was new.
    if (replaceExisting) {
        struct stat previous{};
        if (lstat(path.c_str(), &previous) == 0) {
            if (!S_ISREG(previous.st_mode)) {
                error = "Refusing to replace a non-regular destination.";
                return AtomicWriteOutcome::NotPublished;
            }
            struct stat stagedInfo{};
            if (stat(temporary.c_str(), &stagedInfo) != 0) {
                error = "Cannot inspect staged file metadata.";
                return AtomicWriteOutcome::NotPublished;
            }
            if ((previous.st_uid != stagedInfo.st_uid || previous.st_gid != stagedInfo.st_gid) &&
                chown(temporary.c_str(), previous.st_uid, previous.st_gid) != 0) {
                error = "Cannot preserve scene owner/group; refusing replacement.";
                return AtomicWriteOutcome::NotPublished;
            }
            if (chmod(temporary.c_str(), previous.st_mode & 0777) != 0) {
                error = "Cannot preserve scene permissions; refusing replacement.";
                return AtomicWriteOutcome::NotPublished;
            }
        } else if (errno != ENOENT) {
            error = "Cannot inspect destination permissions before replacement.";
            return AtomicWriteOutcome::NotPublished;
        }
    }
#endif
    const auto outcome = expected && expectedRevision
        ? replaceConditionally(temporary, path, *expected, *expectedRevision, contents, error, hooks)
        : replaceFile(temporary, path, replaceExisting, error);
    if (outcome == AtomicWriteOutcome::PublishedDurabilityUncertain) {
        // Windows ReplaceFileW can fail after creating its backup. Do not
        // destroy an uncertain displaced version while unwinding the stage.
        std::error_code backupEc;
        if (fs::exists(stage.directory / "displaced", backupEc) && !backupEc) {
            error += " Displaced version retained in staging: " + stage.directory.string();
            stage.directory.clear();
        }
    }
    if (outcome == AtomicWriteOutcome::ConflictRestored &&
        error.find("Editor version preserved:") == std::string::npos) {
        error += " Editor draft retained in staging folder: " + stage.directory.string();
        stage.directory.clear();
    }
    if (outcome == AtomicWriteOutcome::ConflictPublished &&
        error.find("Displaced version preserved:") == std::string::npos) {
        error += " Emergency displaced copy retained inside staging folder: " + stage.directory.string();
        stage.directory.clear(); // Do not delete the ONLY surviving displaced version.
    }
    return outcome;
}
} // namespace

AtomicWriteOutcome writeTextAtomicallyWithOutcome(const fs::path& path,
                                                    const std::string& contents,
                                                    std::string& error) {
    return writeInternal(path, contents, true, error);
}

bool writeTextAtomically(const fs::path& path, const std::string& contents, std::string& error) {
    return writeTextAtomicallyWithOutcome(path, contents, error) == AtomicWriteOutcome::Published;
}

bool writeNewTextAtomically(const fs::path& path, const std::string& contents, std::string& error) {
    return writeInternal(path, contents, false, error) == AtomicWriteOutcome::Published;
}

AtomicWriteOutcome writeTextConditionally(const fs::path& path, const std::string& contents,
                                          const std::optional<std::string>& expected,
                                          const FileRevision& expectedRevision,
                                          std::string& error,
                                          const AtomicWriteFaultHooks* hooks) {
    return writeInternal(path, contents, true, error, &expected, &expectedRevision, hooks);
}

// Stable file snapshots: keep the handle open while inspecting metadata and
// reading bytes, rather than fstat(path) and opening a potentially different file.
#include "ContentHash.h"
namespace {
#ifdef _WIN32
bool fillRevision(HANDLE file, FileRevision& revision) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return false;
    revision.exists = true;
    revision.identityA = info.dwVolumeSerialNumber;
    revision.identityB = (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32u) | info.nFileIndexLow;
    revision.size = (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32u) | info.nFileSizeLow;
    revision.modifiedA = (static_cast<std::uint64_t>(info.ftLastWriteTime.dwHighDateTime) << 32u) |
                          info.ftLastWriteTime.dwLowDateTime;
    revision.modifiedB = 0;
    return true;
}
#else
bool fillRevision(int fd, FileRevision& revision) {
    struct stat info{};
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0) return false;
    revision.exists = true;
    revision.identityA = static_cast<std::uint64_t>(info.st_dev);
    revision.identityB = static_cast<std::uint64_t>(info.st_ino);
    revision.size = static_cast<std::uint64_t>(info.st_size);
#  if defined(__APPLE__)
    revision.modifiedA = static_cast<std::uint64_t>(info.st_mtimespec.tv_sec);
    revision.modifiedB = static_cast<std::uint64_t>(info.st_mtimespec.tv_nsec);
#  else
    revision.modifiedA = static_cast<std::uint64_t>(info.st_mtim.tv_sec);
    revision.modifiedB = static_cast<std::uint64_t>(info.st_mtim.tv_nsec);
#  endif
    return true;
}
#endif
}

bool readFileRevision(const fs::path& path, std::size_t limit,
                      std::optional<std::string>& content, FileRevision& revision,
                      std::string& error) {
    content.reset(); revision = {}; error.clear();
#ifdef _WIN32
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
         FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND) return true;
        error = "Unable to open scene file snapshot (Windows error " + std::to_string(GetLastError()) + ").";
        return false;
    }
    FileRevision first;
    if (!fillRevision(file, first) || first.size > limit) {
        error = "Scene file is redirected, not regular or exceeds size limit."; CloseHandle(file); return false;
    }
    std::string bytes;
    bytes.reserve(static_cast<std::size_t>(first.size));
    char block[65536];
    for (;;) {
        DWORD got=0;
        if (!ReadFile(file, block, sizeof(block), &got, nullptr)) {
            error = "Cannot fully read scene snapshot (ReadFile failed)."; CloseHandle(file); return false;
        }
        if (got == 0) break;
        if (got > limit - bytes.size()) { error = "Scene grew beyond size limit."; CloseHandle(file); return false; }
        bytes.append(block, got);
    }
    FileRevision after;
    const bool okay = fillRevision(file, after);
    CloseHandle(file);
#else
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        if (errno == ENOENT) return true;
        error = "Unable to open scene snapshot: " + std::string(std::strerror(errno)); return false;
    }
    FileRevision first;
    if (!fillRevision(fd, first) || first.size > limit) {
        error = "Scene file is not regular or exceeds size limit."; close(fd); return false;
    }
    std::string bytes;
    bytes.reserve(static_cast<std::size_t>(first.size));
    char block[65536];
    for (;;) {
        const ssize_t got = read(fd, block, sizeof(block));
        if (got == 0) break;
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) { error = "Cannot fully read scene snapshot."; close(fd); return false; }
        if (static_cast<std::size_t>(got) > limit - bytes.size()) {
            error = "Scene grew beyond size limit."; close(fd); return false;
        }
        bytes.append(block, static_cast<std::size_t>(got));
    }
    FileRevision after;
    const bool okay = fillRevision(fd, after);
    close(fd);
#endif
    if (!okay || first != after || bytes.size() != first.size) {
        error = "Scene changed while reading; retry load after resolving concurrent writes.";
        return false;
    }
    revision = first;
    revision.sha256 = sha256Hex(bytes);
    content = std::move(bytes);
    return true;
}
