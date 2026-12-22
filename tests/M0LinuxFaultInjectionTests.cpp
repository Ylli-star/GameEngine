// Linux-only adversarial test of a directory fsync failure AFTER a successful
// rename. The fsync interposer is local to this test executable and is never
// included in the engine. No external LD_PRELOAD or production test hooks.
#include "SafeFileIO.h"
#include "CommandSystem.h"
#include "SceneSerializer.h"

#include <cerrno>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace fs = std::filesystem;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(std::string("M0LinuxFaultInjectionTests:") + std::to_string(__LINE__) + " failed: " #x); } while(false)

namespace {
std::string guardedDirectory;
bool failDirectoryFlush = false;
int directoryFailures = 0;
std::string fdName(int fd) {
    const std::string link = "/proc/self/fd/" + std::to_string(fd);
    char buffer[4096];
    const ssize_t n = readlink(link.c_str(), buffer, sizeof(buffer)-1);
    if (n < 0) return {};
    buffer[n] = '\0';
    return std::string(buffer);
}
struct TempDirectory {
    fs::path root;
    TempDirectory() {
        const auto t = std::chrono::steady_clock::now().time_since_epoch().count();
        root = fs::temp_directory_path() / ("ge_m0_dirfsync_" + std::to_string(t));
        fs::create_directories(root / "scenes");
    }
    ~TempDirectory(){ std::error_code ec; fs::remove_all(root,ec); }
};
Scene makeScene(const std::string& name) {
    Scene s; SceneObject o; o.name = name; s.add(o); return s;
}
}

extern "C" int fsync(int fd) {
    struct stat st{};
    if (failDirectoryFlush && fstat(fd, &st) == 0 && S_ISDIR(st.st_mode) && fdName(fd) == guardedDirectory) {
        ++directoryFailures;
        errno = EIO;
        return -1;
    }
    return static_cast<int>(syscall(SYS_fsync, fd));
}

int main() {
    try {
        TempDirectory temp;
        const fs::path scenePath = temp.root / "scenes/main.scene";
        std::string error;
        CHECK(SceneSerializer::Save(makeScene("Old"), scenePath, error));
        // Prime the scene GUID sidecar before injecting a directory fsync fault
        // so it targets the actual SCENE commit, not first-time identity setup.
        CHECK(SceneSerializer::Save(makeScene("Prepared"), scenePath, error));
        guardedDirectory = fs::canonical(temp.root / "scenes").string();
        failDirectoryFlush = true;
        const bool saved = SceneSerializer::Save(makeScene("New"), scenePath, error);
        failDirectoryFlush = false;
        CHECK(!saved);
        CHECK(directoryFailures == 1);
        CHECK(error.find("replacement completed") != std::string::npos);
        CHECK(error.find("durability is uncertain") != std::string::npos);
        Scene actual;
        CHECK(SceneSerializer::Load(actual, scenePath, error));
        CHECK(actual.find("New") != nullptr);  // rename DID succeed
        CHECK(fs::exists(temp.root / "scenes/.backups/main.scene.bak.1"));
        CHECK(fs::exists(scenePath.string() + ".save-lock")); // inert inode, kernel lock released
        // The console/controller layer must not mark a post-rename failure
        // as a clean saved scene merely because the replacement is visible.
        fs::create_directories(temp.root / "commands");
        Scene active;
        CommandSystem commands(active, temp.root / "commands");
        CHECK(commands.execute("load"));
        CHECK(commands.execute("move New 2 0 0"));
        failDirectoryFlush = true;
        CHECK(!commands.execute("save"));
        failDirectoryFlush = false;
        CHECK(directoryFailures == 2);
        CHECK(commands.sceneLoadBlocked());
        CHECK(commands.sceneDirty());
        CHECK(commands.execute("load"));
        CHECK(!commands.sceneLoadBlocked());
        CHECK(fs::exists(scenePath.string() + ".save-lock")); // inert inode, kernel lock released
        std::cout << "PASS: post-rename fsync failure explicitly reports published-but-uncertain state;"
                     " the on-disk scene was not falsely assumed rolled back\n";
        return 0;
    } catch (const std::exception& e) {
        failDirectoryFlush = false;
        std::cerr << e.what() << '\n';
        return 1;
    }
}
