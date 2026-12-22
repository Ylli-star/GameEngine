#ifdef __linux__
#include "SceneSerializer.h"
#include "SceneWriteLock.h"
#include <chrono>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;
#define REQUIRE(x) do { if (!(x)) throw std::runtime_error(std::string("M0LinuxCrashTests:") + std::to_string(__LINE__) + ": " #x); } while(false)
namespace {
struct Temp {
    fs::path root;
    Temp() {
        root = fs::temp_directory_path() / ("ge_m0_crash_" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(root / "scenes");
    }
    ~Temp(){ std::error_code ec; fs::remove_all(root, ec); }
};
Scene withObject(const std::string& name) {
    Scene s; SceneObject o; o.name=name; s.add(o); return s;
}
std::string read(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    REQUIRE(static_cast<bool>(f));
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
}
int main() {
    try {
        Temp temp;
        const auto main = temp.root / "scenes/main.scene";
        const auto other = temp.root / "scenes/other.scene";
        std::string error;
        REQUIRE(SceneSerializer::Save(withObject("Original"), main, error));
        const auto original = read(main);

        // Separate process, same file: OS coordination rejects the save.
        SceneWriteLock held;
        REQUIRE(held.acquire(main, error));
        pid_t pid = fork();
        REQUIRE(pid >= 0);
        if (pid == 0) {
            std::string childError;
            const bool blocked = !SceneSerializer::Save(withObject("Blocked"), main, childError);
            const bool independent = SceneSerializer::Save(withObject("Independent"), other, childError);
            _exit(blocked && independent ? 0 : 4);
        }
        int status = 0;
        REQUIRE(waitpid(pid, &status, 0) == pid);
        REQUIRE(WIFEXITED(status) && WEXITSTATUS(status) == 0);
        REQUIRE(read(main) == original);

        // Child is terminated AFTER staging and flush, BEFORE publish.
        // The original must survive and the kernel lock must be reclaimable.
        int ready[2];
        REQUIRE(pipe(ready) == 0);
        pid = fork();
        REQUIRE(pid >= 0);
        if (pid == 0) {
            close(ready[0]);
            std::string childError;
            AtomicWriteFaultHooks hooks;
            hooks.beforePublish = [&] {
                const char value='R';
                if (write(ready[1], &value, 1) != 1) _exit(6);
                for (;;) pause();
            };
            const auto result = SceneSerializer::SaveDetailed(withObject("Unpublished"), other,
                                                               nullptr, nullptr, childError, &hooks);
            _exit(result == AtomicWriteOutcome::NotPublished ? 0 : 7);
        }
        close(ready[1]);
        char marker=0;
        REQUIRE(::read(ready[0], &marker, 1) == 1 && marker == 'R');
        close(ready[0]);
        REQUIRE(kill(pid, SIGKILL) == 0);
        REQUIRE(waitpid(pid, &status, 0) == pid);
        REQUIRE(WIFSIGNALED(status));
        Scene visible;
        REQUIRE(SceneSerializer::Load(visible, other, error));
        REQUIRE(visible.find("Independent") != nullptr);
        REQUIRE(SceneSerializer::Save(withObject("AfterCrash"), other, error));
        // Staging orphan is NOT a committed scene. Manual cleanup can inspect it.
        REQUIRE(SceneSerializer::Load(visible, other, error));
        REQUIRE(visible.find("AfterCrash") != nullptr);
        std::cout << "PASS: process lock, independent scene, kill-before-publish, crash recovery\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
#else
int main() { return 0; }
#endif
