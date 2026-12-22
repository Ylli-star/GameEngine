#include "SafeFileIO.h"
#include "SceneSerializer.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(std::string("M0IndependentReviewTests:") + std::to_string(__LINE__) + " failed: " #x); } while(false)

namespace {
struct TempDirectory {
    fs::path path;
    explicit TempDirectory() {
        const auto count = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / ("ge_m0_independent_" + std::to_string(count));
        fs::create_directories(path / "scenes");
    }
    ~TempDirectory() { std::error_code ec; fs::remove_all(path, ec); }
};
Scene withObject(const std::string& name) {
    Scene scene;
    SceneObject object;
    object.name = name;
    scene.add(object);
    return scene;
}
std::string readAll(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("Could not read test file");
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}
void writeAll(const fs::path& path, const std::string& contents) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) throw std::runtime_error("Could not create test file");
    stream << contents;
    stream.close();
    if (!stream) throw std::runtime_error("Could not write test file");
}
}

int main() {
    try {
        TempDirectory temp;
        std::string error;
        const fs::path scenePath = temp.path / "scenes" / "main.scene";
        CHECK(SceneSerializer::Save(withObject("Original"), scenePath, error));
        const std::string original = readAll(scenePath);
        CHECK(SceneSerializer::Save(withObject("Next"), scenePath, error));
        const fs::path backup = temp.path / "scenes/.backups/main.scene.bak.1";
        CHECK(fs::exists(backup));
        CHECK(readAll(backup) == original);
        Scene recovered = withObject("Retained");
        CHECK(SceneSerializer::LoadBackup(recovered, scenePath, backup, error));
        CHECK(recovered.find("Original") != nullptr);
        CHECK(readAll(scenePath) != original);

        // Saving an older v2 scene must preserve its exact original bytes in
        // backup history even though the current writer emits the v3 format.
        const fs::path legacyPath = temp.path / "scenes/legacy.scene";
        const std::string legacyV2 =
            "GameEngineScene 2\nobject 1 \"Legacy\" \"cube\" 0 0 0 0 0 0 1 1 1 0.2 0.4 0.6 1\n";
        writeAll(legacyPath, legacyV2);
        Scene legacy;
        CHECK(SceneSerializer::Load(legacy, legacyPath, error));
        CHECK(legacy.find("Legacy") != nullptr);
        CHECK(SceneSerializer::Save(legacy, legacyPath, error));
        CHECK(readAll(temp.path / "scenes/.backups/legacy.scene.bak.1") == legacyV2);
        CHECK(readAll(legacyPath).rfind("GameEngineScene 3\n", 0) == 0);

        // If the original becomes invalid, neither a direct Save nor a recovery
        // load is permitted to overwrite the disk bytes behind the user's back.
        const std::string conflict = "GameEngineScene 3\n<<<<<<< ours\n=======\n>>>>>>> theirs\n";
        writeAll(scenePath, conflict);
        CHECK(!SceneSerializer::Save(withObject("MustNotOverwrite"), scenePath, error));
        CHECK(readAll(scenePath) == conflict);
        CHECK(SceneSerializer::LoadBackup(recovered, scenePath, backup, error));
        CHECK(recovered.find("Original") != nullptr);
        CHECK(readAll(scenePath) == conflict);

        // A damaged historical backup must not replace a valid in-memory
        // scene. The test intentionally corrupts a TEMPORARY backup fixture.
        writeAll(backup, "GameEngineScene 3\n<<<<<<< conflict\n");
        CHECK(!SceneSerializer::LoadBackup(recovered, scenePath, backup, error));
        CHECK(recovered.find("Original") != nullptr);

        // A backup directory symlink must not redirect recovery outside the
        // real scene backup store. Some Windows accounts cannot create symlinks;
        // in those environments the case is explicitly skipped.
        const fs::path other = temp.path / "outsider";
        fs::create_directories(other);
        writeAll(other / "main.scene.bak.1", original);
        const fs::path redirectedScene = temp.path / "scenes" / "redirected.scene";
        const fs::path redirectedBackup = temp.path / "scenes/.backups/redirected.scene.bak.1";
        // Move the genuine backup folder out of the way so the redirect
        // precisely reproduces the issue without modifying historical files.
        fs::rename(temp.path / "scenes/.backups", temp.path / "real-backups");
        writeAll(other / "redirected.scene.bak.1", original);
        std::error_code linkError;
        fs::create_directory_symlink(other, temp.path / "scenes/.backups", linkError);
        if (!linkError) {
            const Scene snapshot = recovered;
            CHECK(!SceneSerializer::LoadBackup(recovered, redirectedScene, redirectedBackup, error));
            CHECK(recovered.objects().size() == snapshot.objects().size());
            CHECK(recovered.find("Original") != nullptr);
            std::optional<std::string> content;
            CHECK(!readTextIfPresent(redirectedBackup.parent_path(), 1024, content, error));
            std::cout << "PASS: redirected .backups folder rejected\n";
        } else {
            std::cout << "SKIP: directory symlink not permitted: " << linkError.message() << "\n";
        }
        std::cout << "PASS: backup immutability, corrupt-scene refusal, and in-memory-only recovery\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
