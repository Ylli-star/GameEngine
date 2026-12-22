// Manual Linux-only adversarial reproduction, deliberately NOT registered as
// an ordinary passing regression test: it demonstrates an UNRESOLVED race.
// Build with: g++ -std=c++17 -I include tests/manual/M0LinuxExternalWriterRaceProbe.cpp
//            /path/to/libGameEngineCore.a -pthread -o /tmp/m0_race_probe
// No production instrumentation is required: a local fsync wrapper acts as a
// non-cooperating external editor in the gap before the scene rename.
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
namespace {
std::string sceneFolder;
std::string scenePath;
std::string externallyEditedBytes;
bool mutateAtPrecommit = false;
int interventions = 0;
std::string fdPath(int fd) {
    char buffer[4096];
    const std::string link = "/proc/self/fd/" + std::to_string(fd);
    const ssize_t size = readlink(link.c_str(), buffer, sizeof(buffer) - 1);
    if (size < 0) return {};
    buffer[size] = '\0';
    return buffer;
}
Scene named(std::string name) {
    Scene s; SceneObject o; o.name = std::move(name); s.add(o); return s;
}
std::string readSceneBytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}
}
extern "C" int fsync(int fd) {
    struct stat st{};
    if (mutateAtPrecommit && fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
        const std::string path = fdPath(fd);
        if (path.rfind(sceneFolder + "/.gameengine-stage-", 0) == 0) {
            mutateAtPrecommit = false;
            std::ofstream external(scenePath, std::ios::binary | std::ios::trunc);
            external << externallyEditedBytes;
            external.close();
            if (!external) std::abort();
            ++interventions;
        }
    }
    return static_cast<int>(syscall(SYS_fsync, fd));
}
int main() {
    const auto token = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("ge_m0_external_race_" + std::to_string(token));
    std::string error;
    try {
        fs::create_directories(root / "scenes");
        const fs::path target = root / "scenes/main.scene";
        if (!SceneSerializer::Save(named("Initial"), target, error)) throw std::runtime_error(error);
        sceneFolder = fs::canonical(root / "scenes").string();
        scenePath = target.string();
        const std::string expected = readSceneBytes(target);
        externallyEditedBytes = "GameEngineScene 3\nobject 11 \"ExternalEdit\" \"cube\" 0 0 0 0 0 0 1 1 1 0.4 0.5 0.6 1 \"point\" 1 10\n";
        mutateAtPrecommit = true;
        const bool success = SceneSerializer::SaveIfUnchanged(named("LocalSave"), target, expected, error);
        mutateAtPrecommit = false;
        Scene actual;
        if (!SceneSerializer::Load(actual, target, error)) throw std::runtime_error(error);
        std::cout << "External edits injected at precommit: " << interventions << "\n";
        std::cout << "Save reported success: " << success << "\n";
        std::cout << "ExternalEdit survived: " << (actual.find("ExternalEdit") != nullptr) << "\n";
        std::cout << "LocalSave won: " << (actual.find("LocalSave") != nullptr) << "\n";
        const bool observed = interventions == 1 && success && actual.find("ExternalEdit") == nullptr && actual.find("LocalSave") != nullptr;
        std::cout << (observed ? "CONFIRMED UNRESOLVED RACE: external write was overwritten\n"
                               : "Race not reproduced (inspect result)\n");
        std::error_code ec;
        fs::remove_all(root,ec);
        return observed ? 0 : 2;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        std::error_code ec;
        fs::remove_all(root,ec);
        return 1;
    }
}
