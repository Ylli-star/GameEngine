#pragma once
#include <filesystem>
#include <string>

// Per-scene advisory OS lock, released by kernel when the process exits.
// Lock file remains in place to prevent a split-lock inode race on POSIX.
class SceneWriteLock {
public:
    SceneWriteLock() = default;
    SceneWriteLock(const SceneWriteLock&) = delete;
    SceneWriteLock& operator=(const SceneWriteLock&) = delete;
    ~SceneWriteLock();
    bool acquire(const std::filesystem::path& sceneFile, std::string& error);
private:
#ifdef _WIN32
    void* handle_ = nullptr;
#else
    int fd_ = -1;
#endif
};
