#include "CommandSystem.h"
#include "SafeFileIO.h"
#include "SceneSerializer.h"
#include "SceneWriteLock.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
#define VERIFY(condition) do { if (!(condition)) throw std::runtime_error( \
    std::string("SceneSafetyTests line ") + std::to_string(__LINE__) + ": " #condition); } while (false)

namespace {
struct TempRoot {
    fs::path path;
    explicit TempRoot(const fs::path& root) : path(root) { fs::create_directories(path / "commands"); fs::create_directories(path / "scenes"); }
    ~TempRoot() { std::error_code ignored; fs::remove_all(path, ignored); }
};
void write(const fs::path& path, const std::string& value) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) throw std::runtime_error("Cannot create test fixture");
    file << value;
    if (!file) throw std::runtime_error("Cannot write test fixture");
}
std::string read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}
Scene populated(const std::string& name) {
    Scene scene;
    SceneObject object;
    object.name = name;
    scene.add(object);
    return scene;
}
} // namespace

int main(int argc, char** argv) {
    try {
        VERIFY(argc >= 2);
        const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
        TempRoot temp(fs::temp_directory_path() / ("ge_m0_safety_" + std::to_string(suffix)));
        fs::copy_file(fs::path(argv[1]) / "cube.txt", temp.path / "commands/cube.txt");
        const fs::path file = temp.path / "scenes/main.scene";
        std::string error;
        const std::string v2 = "GameEngineScene 2\nobject 1 \"Legacy\" \"cube\" 0 0 0 0 0 0 1 1 1 0.3 0.4 0.5 1\n";
        const std::string blankV3 = "GameEngineScene 3\n";
        Scene scene = populated("Untouched");
        // Valid v2, v3 and empty scenes; invalid loads are transactional.
        VERIFY(SceneSerializer::LoadText(scene, v2, error));
        VERIFY(scene.objects().size() == 1 && scene.find("Legacy") != nullptr);
        VERIFY(SceneSerializer::LoadText(scene, blankV3, error));
        VERIFY(scene.objects().empty());
        Scene empty;
        VERIFY(SceneSerializer::Save(empty, file, error));
        VERIFY(SceneSerializer::Load(scene, file, error));
        VERIFY(scene.objects().empty());
        VERIFY(SceneSerializer::Save(populated("Alice"), file, error));
        const std::string beforeInvalidLoad = read(file);
        Scene retained = populated("MustSurvive");
        const std::string broken[] = {
            "", "GameEngineScene 777\n", "GameEngineScene 3\n<<<<<<< HEAD\n=======\n>>>>>>> main\n",
            "GameEngineScene 3\nobject 2 \"bad\"\n", "GameEngineScene 2\nnot-an-object\n"
        };
        for (const auto& input : broken) {
            write(file, input);
            VERIFY(!SceneSerializer::Load(retained, file, error));
            VERIFY(retained.find("MustSurvive") != nullptr && retained.objects().size() == 1);
            VERIFY(!SceneSerializer::Save(populated("ShouldNotReplace"), file, error));
            VERIFY(read(file) == input);
        }
        write(file, beforeInvalidLoad);
        Scene existing;
        VERIFY(SceneSerializer::Load(existing, file, error));
        VERIFY(existing.find("Alice") != nullptr);

        // Failed serialization cannot touch valid disk bytes.
        Scene invalid = populated("BadFloat");
        invalid.find("BadFloat")->position.x = std::numeric_limits<float>::infinity();
        VERIFY(!SceneSerializer::Save(invalid, file, error));
        VERIFY(read(file) == beforeInvalidLoad);
        VERIFY(!SceneSerializer::Save(Scene{}, file, error)); // Empty-over-populated blocked.
        VERIFY(read(file) == beforeInvalidLoad);
        VERIFY(SceneSerializer::Save(Scene{}, temp.path / "scenes/new-empty.scene", error));

        // Normal replacement keeps a distinct, verified recovery copy.
        VERIFY(SceneSerializer::Save(populated("Bob"), file, error));
        const fs::path backup1 = temp.path / "scenes/.backups/main.scene.bak.2";
        VERIFY(fs::exists(backup1) && read(backup1) == beforeInvalidLoad);
        VERIFY(!writeNewTextAtomically(backup1, "overwritten", error));
        VERIFY(read(backup1) == beforeInvalidLoad);
        Scene restored = populated("Unrelated");
        VERIFY(SceneSerializer::LoadBackup(restored, file, backup1, error));
        VERIFY(restored.find("Alice") != nullptr && restored.find("Unrelated") == nullptr);
        VERIFY(!SceneSerializer::LoadBackup(restored, file, temp.path / "scenes/new-empty.scene", error));
        VERIFY(read(file) != read(backup1));
        VERIFY(SceneSerializer::Save(restored, temp.path / "scenes/recovered.scene", error));
        VERIFY(read(file) != read(temp.path / "scenes/recovered.scene"));

        // An OS lock held by another instance blocks a concurrent save.
        // Lock files are intentionally never unlinked (avoids inode split-lock).
        const auto safeBefore = read(file);
        {
            SceneWriteLock held;
            VERIFY(held.acquire(file, error));
            VERIFY(!SceneSerializer::Save(populated("BlockedByLock"), file, error));
            VERIFY(read(file) == safeBefore);
        }
        VERIFY(fs::exists(fs::path(file.string() + ".save-lock")));
        VERIFY(!SceneSerializer::Save(populated("MissingParent"), temp.path / "missing/nonexistent.scene", error));
        VERIFY(read(file) == safeBefore);

        // Baseline compare prevents Ctrl+S overwriting a concurrent valid edit.
        Scene active;
        CommandSystem commands(active, temp.path / "commands");
        VERIFY(commands.execute("load"));
        VERIFY(commands.execute("add cube"));
        VERIFY(SceneSerializer::Save(populated("ExternalEdit"), file, error));
        const auto externalContent = read(file);
        VERIFY(!commands.execute("save"));
        VERIFY(commands.sceneLoadBlocked());
        VERIFY(commands.sceneDirty());
        VERIFY(read(file) == externalContent);
        VERIFY(commands.execute("save recovery"));
        VERIFY(read(file) == externalContent);
        VERIFY(commands.execute("load"));
        VERIFY(!commands.sceneLoadBlocked());
        // A different process can corrupt main.scene *after* a successful load.
        const auto workingBytes = read(file);
        const std::string conflict = "GameEngineScene 3\n<<<<<<< ours\n=======\n>>>>>>> theirs\n";
        write(file, conflict);
        VERIFY(!commands.execute("save"));
        VERIFY(commands.sceneLoadBlocked());
        VERIFY(read(file) == conflict);
        VERIFY(!commands.execute("load"));
        VERIFY(read(file) == conflict);
        // Simulate deliberate external repair; the engine never repairs it implicitly.
        write(file, workingBytes);
        VERIFY(commands.execute("load"));
        VERIFY(!commands.sceneLoadBlocked());

        // Explicit backup recovery is memory-only, and defaults to Save As.
        VERIFY(commands.execute("recover 2"));
        VERIFY(active.find("Alice") != nullptr);
        VERIFY(commands.sceneLoadBlocked());
        VERIFY(!commands.execute("save"));
        VERIFY(commands.execute("save recovered-from-backup"));
        VERIFY(read(file) == workingBytes);
        VERIFY(!commands.execute("recover ../bad"));
        VERIFY(!commands.execute("recover 999999"));

        // File-size gate refuses an oversized scene without changing current state.
        const fs::path tooLarge = temp.path / "scenes/oversized.scene";
        write(tooLarge, std::string(16u * 1024u * 1024u + 1u, 'X'));
        VERIFY(!SceneSerializer::Load(active, tooLarge, error));
        VERIFY(active.find("Alice") != nullptr);

        // The shared writer refuses a non-existent directory and doesn't leave a temp file behind.
        VERIFY(!writeTextAtomically(temp.path / "missing" / "x.txt", "content", error));
        for (const auto& entry : fs::directory_iterator(temp.path / "scenes")) {
            VERIFY(entry.path().filename().string().find(".gameengine-stage-") == std::string::npos);
        }

        std::cout << "PASS: scene formats v2/v3, rollback on malformed input, protected writes,"
                  << " backup/recovery, stale revision and interrupted saves.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
