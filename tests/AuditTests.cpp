#include "CommandFormatting.h"
#include "CommandSystem.h"
#include "NameValidation.h"
#include "SceneSerializer.h"
#include "TransformValidation.h"
#include "TextEditorSafety.h"
#include "VersionControl.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <atomic>
#include <utility>

namespace fs = std::filesystem;
#define VERIFY(cond) do { if (!(cond)) throw std::runtime_error(std::string("Line ") + std::to_string(__LINE__) + ": " #cond); } while (false)
namespace {
void write(const fs::path& file, const std::string& content) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("Cannot write test fixture");
    out << content;
}
std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
bool exactly(float a, float b) {
    return std::memcmp(&a, &b, sizeof(float)) == 0;
}
void identity() {
#ifdef _WIN32
    _putenv_s("GIT_AUTHOR_NAME", "GameEngine Audit");
    _putenv_s("GIT_AUTHOR_EMAIL", "audit@localhost.invalid");
    _putenv_s("GIT_COMMITTER_NAME", "GameEngine Audit");
    _putenv_s("GIT_COMMITTER_EMAIL", "audit@localhost.invalid");
#else
    setenv("GIT_AUTHOR_NAME", "GameEngine Audit", 1);
    setenv("GIT_AUTHOR_EMAIL", "audit@localhost.invalid", 1);
    setenv("GIT_COMMITTER_NAME", "GameEngine Audit", 1);
    setenv("GIT_COMMITTER_EMAIL", "audit@localhost.invalid", 1);
#endif
}
}
int main(int argc, char** argv) {
    try {
        VERIFY(argc >= 2);
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto root = fs::temp_directory_path() / ("ge_m10_audit_" + std::to_string(stamp));
        fs::create_directories(root / "commands");
        fs::create_directories(root / "scenes");
        fs::copy_file(fs::path(argv[1]) / "cube.txt", root / "commands/cube.txt");
        write(root / ".gitignore", "*.tmp\n");
        const auto mainFile = root / "scenes/main.scene";

        // A: failed startup-style load and failed runtime load must protect main.scene.
        write(mainFile, "GameEngineScene 3\n<<<<<<< HEAD\n=======\n>>>>>>> branch\n");
        const auto corrupt = read(mainFile);
        Scene active;
        active.add(SceneObject{});
        std::string error;
        VERIFY(!SceneSerializer::Load(active, mainFile, error));
        VERIFY(active.objects().size() == 1);
        CommandSystem command(active, root / "commands");
        command.reportSceneLoadFailure(error);
        VERIFY(command.sceneDirty() && command.sceneLoadBlocked());
        VERIFY(!command.execute("save"));
        VERIFY(!command.execute("save Main")); // Windows case-insensitive alias.
        VERIFY(read(mainFile) == corrupt);
        VERIFY(command.execute("save recovery"));
        VERIFY(fs::exists(root / "scenes/recovery.scene"));
        VERIFY(!command.execute("vc snapshot \"unsafe\""));
        VERIFY(!command.execute("load"));
        VERIFY(!command.execute("save"));
        VERIFY(read(mainFile) == corrupt);
        std::string repairError;
        // Repair is deliberate and external: NEVER bypass M0's refusal to
        // overwrite invalid main.scene through SceneSerializer::Save.
        VERIFY(!SceneSerializer::Save(active, mainFile, repairError));
        VERIFY(SceneSerializer::Save(active, root / "scenes/repaired.scene", repairError));
        fs::copy_file(root / "scenes/repaired.scene", mainFile, fs::copy_options::overwrite_existing);
        VERIFY(command.execute("load"));
        VERIFY(!command.sceneLoadBlocked() && !command.sceneDirty());
        VERIFY(command.execute("add cube"));
        VERIFY(command.execute("save backup"));
        VERIFY(command.sceneDirty()); // Saving another file did not save main.
        VERIFY(command.execute("save"));
        VERIFY(!command.sceneDirty());
        Scene alternate;
        alternate.add(SceneObject{});
        VERIFY(SceneSerializer::Save(alternate, root / "scenes/alternate.scene", error));
        VERIFY(command.execute("load alternate"));
        VERIFY(command.sceneDirty()); // Loading another file is an unsaved edit to main.
        VERIFY(command.execute("load"));
        VERIFY(!command.sceneDirty());

        // G: same-file selection must confirm; 8 MiB limit checked before read.
        VERIFY(TextEditorSafety::requiresConfirmation(true));
        VERIFY(!TextEditorSafety::requiresConfirmation(false));
        VERIFY(!TextEditorSafety::exceedsEditableLimit(8ull * 1024ull * 1024ull));
        VERIFY(TextEditorSafety::exceedsEditableLimit(8ull * 1024ull * 1024ull + 1));

        // B: incremental naming, reuse of the lowest free suffix, stable IDs.
        Scene lots;
        auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 2000; ++i) lots.add(SceneObject{});
        const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        VERIFY(std::as_const(lots).objects().size() == 2000);
        VERIFY(std::as_const(lots).find("Cube (1999)") != nullptr);
        VERIFY(lots.remove("Cube (1)"));
        lots.add(SceneObject{});
        VERIFY(std::as_const(lots).find("Cube (1)") != nullptr);
        VERIFY(lots.rename("Cube (1)", "Different"));
        VERIFY(lots.uniqueName("Cube") == "Cube (1)");
        VERIFY(lots.uniqueName("Cube") == "Cube (1)");
        lots.add(SceneObject{});
        VERIFY(std::as_const(lots).find("Cube (1)") != nullptr);
        VERIFY(lots.remove("Cube"));
        lots.add(SceneObject{});
        VERIFY(std::as_const(lots).find("Cube") != nullptr);
        std::cout << "Direct Scene::add 2000 objects: " << elapsed << " s\n";

        Scene scene;
        CommandSystem cmd(scene, root / "commands");
        start = std::chrono::steady_clock::now();
        for (int i = 0; i < 1200; ++i) VERIFY(cmd.execute("add cube"));
        std::cout << "Command add 1200 objects: "
                  << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()
                  << " s\n";
        VERIFY(std::as_const(scene).objects().size() == 1200);
        VERIFY(cmd.execute("duplicate Cube"));
        VERIFY(cmd.execute("copy Cube"));
        VERIFY(cmd.execute("paste"));
        VERIFY(cmd.execute("undo"));
        VERIFY(cmd.execute("redo"));
        VERIFY(std::as_const(scene).objects().size() == 1202);

        // C: formatting commands and serialization exactly round-trip binary32.
        std::mt19937 rng(11991);
        std::uniform_real_distribution<float> coordinates(-9999.f, 9999.f);
        std::uniform_real_distribution<float> normalized(0.001f, 0.999f);
        Scene precise;
        SceneObject object;
        object.name = "FloatTest";
        object.position = {3.f, 4.f, 5.f};
        precise.add(object);
        CommandSystem formatCmd(precise, root / "commands");
        for (int i = 0; i < 400; ++i) {
            const Vec3 position{coordinates(rng), coordinates(rng), coordinates(rng)};
            VERIFY(formatCmd.execute(CommandFormatting::vector("move", "FloatTest", position)));
            const auto* stored = std::as_const(precise).find("FloatTest");
            VERIFY(stored && exactly(position.x, stored->position.x) && exactly(position.y, stored->position.y) && exactly(position.z, stored->position.z));
            const Vec3 color{normalized(rng), normalized(rng), normalized(rng)};
            VERIFY(formatCmd.execute(CommandFormatting::vector("color", "FloatTest", color)));
            stored = std::as_const(precise).find("FloatTest");
            VERIFY(exactly(color.x, stored->color.x) && exactly(color.y, stored->color.y) && exactly(color.z, stored->color.z));
            VERIFY(SceneSerializer::Save(precise, root / "scenes/precision.scene", error));
            Scene loaded;
            VERIFY(SceneSerializer::Load(loaded, root / "scenes/precision.scene", error));
            const auto* restored = std::as_const(loaded).find("FloatTest");
            VERIFY(restored && exactly(position.x, restored->position.x) && exactly(color.z, restored->color.z));
        }

        // Accumulated floating-point edits must keep their exact stored value
        // through the scene serializer, not silently round intermediate states.
        Scene accumulated;
        CommandSystem nudges(accumulated, root / "commands");
        VERIFY(nudges.execute("add cube"));
        for (int i = 0; i < 1000; ++i) VERIFY(nudges.nudgeSelected({0.1f, 0.0f, 0.0f}));
        const float accumulatedX = std::as_const(accumulated).selected()->position.x;
        VERIFY(nudges.execute("save accumulated"));
        Scene accumulatedLoaded;
        VERIFY(SceneSerializer::Load(accumulatedLoaded, root / "scenes/accumulated.scene", error));
        VERIFY(exactly(accumulatedX, std::as_const(accumulatedLoaded).selected()->position.x));
        // Light scalar uses the same lossless float formatting as the Inspector.
        fs::copy_file(fs::path(argv[1]) / "light.txt", root / "commands/light.txt");
        Scene lighting;
        CommandSystem lights(lighting, root / "commands");
        VERIFY(lights.execute("add light"));
        const float desiredIntensity = std::nextafter(1.0f, 2.0f);
        VERIFY(lights.execute(CommandFormatting::lightScalar("Light", "intensity", desiredIntensity)));
        VERIFY(exactly(desiredIntensity, std::as_const(lighting).find("Light")->intensity));

        // D: truncation must not split UTF-8 code points at 128-byte boundary.
        const std::string name = std::string(124, 'a') + "\xC3\xAB" + "Z";
        VERIFY(NameValidation::validUtf8(name));
        Scene utf8;
        SceneObject unicode; unicode.name = name;
        utf8.add(unicode);
        utf8.add(unicode);
        VERIFY(NameValidation::validUtf8(std::as_const(utf8).objects()[1].name));
        VERIFY(std::as_const(utf8).objects()[1].name.size() <= 128);
        VERIFY(!NameValidation::validUtf8(std::string("abc\xC3")));
        VERIFY(!formatCmd.execute("rename FloatTest \"broken\xC3\""));

        // E: unquoted 'none' stays a keyword, while quoted is a literal name.
        Scene named;
        CommandSystem selects(named, root / "commands");
        VERIFY(selects.execute("add cube"));
        VERIFY(selects.execute("rename Cube none"));
        VERIFY(selects.execute("select none"));
        VERIFY(std::as_const(named).selected() == nullptr);
        VERIFY(selects.execute("select \"none\""));
        VERIFY(std::as_const(named).selected() && std::as_const(named).selected()->name == "none");

        // F: out-of-range numbers differ from invalid syntax; near-zero scale rejected.
        VERIFY(!selects.execute("move 100001 0 0"));
        VERIFY(selects.lines().back().message.find("out of range") != std::string::npos);
        VERIFY(!selects.execute("move hello 0 0"));
        VERIFY(selects.lines().back().message.find("Invalid numeric") != std::string::npos);
        VERIFY(!selects.execute("scale 1e-30 1 1"));
        VERIFY(!selects.execute("scale -0.00001 1 1"));
        VERIFY(selects.execute("scale -1 1 1"));
        const std::string v2invalid = "GameEngineScene 2\nobject 1 \"Cube\" \"cube\" 0 0 0 0 0 0 1e-30 1 1 0.3 0.4 0.5 1\n";
        Scene protectedScene;
        protectedScene.add(SceneObject{});
        VERIFY(!SceneSerializer::LoadText(protectedScene, v2invalid, error));
        VERIFY(protectedScene.objects().size() == 1);

        // I/A: actual Git, broken historical scene must reject branch switching.
        identity();
        VersionControl vc(root);
        VERIFY(vc.available());
        VERIFY(vc.initialize(error));
        VERIFY(vc.snapshot("Base", error));
        std::string branches;
        VERIFY(vc.branches(branches));
        const auto star = branches.find('*');
        VERIFY(star != std::string::npos);
        const auto newline = branches.find('\n', star);
        const std::string primary = branches.substr(star + 2, newline == std::string::npos ? std::string::npos : newline - star - 2);
        VERIFY(!primary.empty());
        VERIFY(vc.createBranch("feature/bad-scene", error));
        VERIFY(vc.switchBranch("feature/bad-scene", error));
        write(mainFile, "GameEngineScene 3\n<<<<<<< broken\n");
        VERIFY(vc.snapshot("Broken scene", error));
        std::string history;
        VERIFY(vc.history(history));
        const std::string badRevision = history.substr(0, history.find(' '));
        VERIFY(vc.switchBranch(primary, error));
        Scene fromMain;
        CommandSystem guard(fromMain, root / "commands");
        VERIFY(guard.execute("load"));
        VERIFY(!guard.execute("vc switch feature/bad-scene"));
        VERIFY(!guard.execute("vc branch-from " + badRevision + " restore/bad"));
        VERIFY(!guard.sceneLoadBlocked());
        VERIFY(vc.branches(branches));
        VERIFY(branches.find("* " + primary) != std::string::npos);
        VERIFY(branches.find("restore/bad") == std::string::npos);

        // Concurrent read-only commands and a snapshot must not create index.lock conflicts.
#ifdef __linux__
        const auto fdCount = []() {
            const fs::path procFds("/proc/self/fd");
            if (!fs::exists(procFds)) return std::size_t{0};
            return static_cast<std::size_t>(std::distance(fs::directory_iterator(procFds), fs::directory_iterator{}));
        };
        const auto openFdsBefore = fdCount();
#endif
        std::atomic<int> failures{0};
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t) {
            threads.emplace_back([&] {
                for (int i = 0; i < 10; ++i) {
                    std::string output;
                    if (!vc.status(output)) failures.fetch_add(1);
                    if (!vc.history(output)) failures.fetch_add(1);
                }
            });
        }
        write(root / "README.txt", "concurrent snapshot");
        VERIFY(vc.snapshot("Concurrent changes", error));
        for (auto& thread : threads) thread.join();
        VERIFY(failures == 0);
#ifdef __linux__
        const auto openFdsAfter = fdCount();
        if (openFdsBefore != 0) VERIFY(openFdsAfter <= openFdsBefore + 1);
#endif

        fs::remove_all(root);
        std::cout << "AuditTests: all checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "AuditTests: " << e.what() << '\n';
        return 1;
    }
}
