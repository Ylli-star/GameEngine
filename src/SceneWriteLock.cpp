#include "SceneWriteLock.h"
#ifdef _WIN32
#  define NOMINMAX
#  include <windows.h>
#else
#  include <cerrno>
#  include <cstring>
#  include <fcntl.h>
#  include <sys/file.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

SceneWriteLock::~SceneWriteLock() {
#ifdef _WIN32
    if (handle_) {
        OVERLAPPED overlapped{};
        UnlockFileEx(static_cast<HANDLE>(handle_), 0, 1, 0, &overlapped);
        CloseHandle(static_cast<HANDLE>(handle_));
    }
#else
    if (fd_ >= 0) { flock(fd_, LOCK_UN); close(fd_); }
#endif
}

bool SceneWriteLock::acquire(const std::filesystem::path& sceneFile, std::string& error) {
#ifdef _WIN32
    if (handle_ != nullptr) {
#else
    if (fd_ >= 0) {
#endif
        error = "SceneWriteLock already holds a scene lock; release it before acquiring another.";
        return false;
    }
    auto lockPath = sceneFile;
    lockPath += ".save-lock";
#ifdef _WIN32
    HANDLE file = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE,
                 FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                 FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "Cannot open per-file save lock (Windows error " + std::to_string(GetLastError()) + ").";
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
        error = "Refusing non-regular or redirected save-lock file.";
        CloseHandle(file);
        return false;
    }
    OVERLAPPED overlapped{};
    if (!LockFileEx(file, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                    0, 1, 0, &overlapped)) {
        error = "Another engine instance is writing this scene (Windows error " +
                std::to_string(GetLastError()) + ").";
        CloseHandle(file);
        return false;
    }
    handle_ = file;
#else
    const int fd = open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) { error = "Cannot open per-file save lock: " + std::string(std::strerror(errno)); return false; }
    struct stat info{};
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) {
        error = "Refusing non-regular save-lock file."; close(fd); return false;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        error = "Another engine instance is writing this scene."; close(fd); return false;
    }
    fd_ = fd;
#endif
    return true;
}
