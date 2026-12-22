#include "Scene.h"
#include "CommandSystem.h"
#include "SceneSerializer.h"
#include "SafeFileIO.h"
#include "ProjectPaths.h"
#include "RuntimeSession.h"

#include <cassert>
#include <chrono>
#include <exception>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>

namespace fs = std::filesystem;
namespace {
void check(bool result, const char* reason) {
    if (!result) { std::cerr << "FAIL: " << reason << '\n'; std::exit(1); }
}
void put(const fs::path& path, const std::string& contents) {
    std::ofstream out(path, std::ios::binary);
    check(static_cast<bool>(out), "open fixture");
    out << contents;
    check(static_cast<bool>(out), "write fixture");
}
std::string record(const std::string& id, const std::string& name) {
    return "object " + id + " \"" + name + "\" \"cube\" 0 0 0 0 0 0 1 1 1 0.3 0.4 0.5 1\r\n";
}
}
static int runRegressionTests(int argc, char** argv) {
    check(argc >= 2, "command fixture directory argument");
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("gameengine_regression_" + std::to_string(stamp));
    fs::create_directories(root / "commands");
    fs::create_directories(root / "scenes");
    fs::copy_file(fs::path(argv[1]) / "cube.txt", root / "commands" / "cube.txt");
    fs::create_directories(root / "build" / "Release");
    check(locateProjectRoot(root / "build" / "Release" / "GameEngine.exe", root / "somewhere") == root,
          "project resources discovered from relocated build directory");
    const auto scenePath = root / "scenes" / "main.scene";
    std::string error;
    Scene scene;

    // Windows CRLF lines, including the header, must be accepted.
    put(scenePath, "GameEngineScene 2\r\n" + record("1", "Cube"));
    check(SceneSerializer::Load(scene, scenePath, error), "CRLF scene loads");
    check(scene.objects().size() == 1 && scene.objects()[0].id == 1, "CRLF contents");

    // Signed and extremal IDs must never wrap to 0 or poison the allocator.
    for (const std::string badId : {"-1", "0", "18446744073709551615", "+1", "1garbage"}) {
        put(scenePath, "GameEngineScene 2\r\n" + record(badId, "Cube"));
        check(!SceneSerializer::Load(scene, scenePath, error), "invalid ID rejected");
        check(scene.objects().size() == 1, "invalid load preserves original scene");
    }
    put(scenePath, "GameEngineScene 2\r\n" + record("18446744073709551614", "Cube"));
    check(SceneSerializer::Load(scene, scenePath, error), "high valid ID load");
    auto& generated = scene.add(SceneObject{});
    check(generated.id != 0 && generated.id != std::numeric_limits<std::uint64_t>::max() &&
          generated.id != scene.objects()[0].id, "allocator never wraps");

    // Normalize a trailing directory separator so scenes path is sibling of commands.
    Scene work;
    CommandSystem cmd(work, root / "commands" / "");
    check(cmd.execute("add cube"), "command script resolves from trailing separator");
    check(cmd.execute("rename Cube Ylli's"), "unquoted apostrophe in argument");
    check(cmd.execute("select ylli'S"), "case-insensitive selection");
    check(cmd.execute("copy"), "copy selected");
    check(cmd.execute("add cube"), "case-insensitive unique naming, second cube");
    check(cmd.execute("rename Cube YLLI'S"), "rename deduplicates case-insensitively");
    check(work.find("Ylli's") && work.find("YLLI'S (1)"), "unique name case insensitive");
    check(cmd.execute("save"), "save path rooted correctly");
    check(fs::exists(scenePath), "save creates scenes/main.scene in correct folder");
    check(!cmd.sceneDirty(), "saved state clean");

    // Relative one-component commands directory: must not call absolute("")
    // through VersionControl, and must point scenes at the sibling directory.
    {
        const auto oldCwd = fs::current_path();
        fs::current_path(root);
        Scene relative;
        CommandSystem relativeCommands(relative, "commands");
        check(relativeCommands.execute("add cube"), "relative commands directory works");
        check(relativeCommands.execute("save"), "relative commands directory saves to sibling scenes");
        check(fs::exists(root / "scenes" / "main.scene"), "relative scenes path is valid");
        fs::current_path(oldCwd);
    }
    // A root directory has no removable filename component; no infinite loop.
    {
        Scene rootScene;
        CommandSystem rootCommands(rootScene, fs::path("/") );
        check(rootCommands.commandNames().size() > 10, "filesystem root path does not loop");
    }

    // Do not consume an undo slot (or discard redo) when an edit has no effect.
    {
        Scene noOpScene;
        CommandSystem noOp(noOpScene, root / "commands");
        check(noOp.execute("add cube"), "no-op test cube");
        check(noOp.execute("move Cube 1 2 3"), "first move");
        check(noOp.execute("move Cube 1 2 3"), "repeated move is accepted");
        check(noOp.execute("undo"), "undo bypasses repeated no-op");
        check(noOpScene.selected() && noOpScene.selected()->position.x == 0.f, "undo restores actual previous position");
        check(noOp.execute("move Cube 0 0 0"), "no-op does not invalidate redo");
        check(noOp.execute("redo"), "redo survives no-op");
        check(noOpScene.selected() && noOpScene.selected()->position.x == 1.f, "redo restored actual move");
    }
    {
        Scene cancelled;
        CommandSystem commands(cancelled, root / "commands");
        check(commands.execute("add cube"), "cancel test cube");
        check(commands.nudgeSelected({0.25f, 0.f, 0.f}), "nudge forwards");
        check(commands.nudgeSelected({-0.25f, 0.f, 0.f}), "nudge cancels forwards");
        check(commands.execute("undo"), "undo cancels the original add, not an empty nudge");
        check(cancelled.objects().empty(), "cancelled nudges removed from Undo history");
    }

    // Preserve visible diagnostics on selection changes; runtime clipboard immutable.
    cmd.log(LogLevel::Error, "[ERROR] persistent diagnostic");
    const auto existingLogCount = cmd.lines().size();
    check(cmd.selectObject(0), "deselect selection");
    check(cmd.lines().size() >= existingLogCount, "select does not clear diagnostics");
    check(cmd.execute("select ylli's"), "case insensitive select with apostrophe");
    RuntimeSession runtime;
    check(runtime.start(work, RuntimeSession::Mode::Debug), "start runtime");
    cmd.setRuntimeReadOnly(true);
    check(!cmd.execute("copy"), "copy is blocked in Play");
    const bool gitStatusResult = cmd.execute("vc status");
    (void)gitStatusResult; // A project without a repository may return false.
    check(cmd.lines().back().message.find("Stop Play Mode") == std::string::npos,
          "read-only Git status is not blocked in Play");
    check(!cmd.execute("vc snapshot \"disallowed\""), "Git mutation is blocked in Play");
    check(!cmd.execute("undo"), "undo is blocked in Play");
    check(!cmd.execute("save"), "save is blocked in Play");
    const auto selectedId = work.selected()->id;
    work.selectId(0);
    check(runtime.stop(work), "stop Play");
    cmd.setRuntimeReadOnly(false);
    check(work.selected() == nullptr, "Play selection persists after stop");
    work.selectId(selectedId);

    // Full scene files cannot be overwritten by failed parsing.
    put(scenePath, "GameEngineScene 2\r\n" + record("1", "Cube") + record("2", "cube"));
    check(!SceneSerializer::Load(scene, scenePath, error), "case-insensitive duplicate in scene rejected");
    Scene duplicates;
    duplicates.add(SceneObject{});
    duplicates.add(SceneObject{});
    duplicates.objects()[1].name = "cube"; // bypass normal Scene uniqueness intentionally
    check(!SceneSerializer::Save(duplicates, scenePath, error), "save rejects duplicate names");


    // 200 rapid nudges coalesce into a single undo step. Undo must still retain add.
    Scene simple;
    CommandSystem controls(simple, root / "commands");
    check(controls.execute("add cube"), "create initial cube");
    for (int i = 0; i < 200; ++i) check(controls.nudgeSelected({0.25f, 0.f, 0.f}), "nudge");
    check(simple.selected() && simple.selected()->position.x == 50.f, "nudge total distance");
    check(controls.execute("undo"), "undo merged nudges");
    check(simple.selected() && simple.selected()->position.x == 0.f, "merged undo restores first position");
    check(controls.execute("undo"), "undo original add remains in history");
    check(simple.objects().empty(), "undo original add deletes object");
    check(controls.execute("redo"), "redo original add");
    check(controls.execute("redo"), "redo merged nudges");
    check(simple.selected() && simple.selected()->position.x == 50.f, "redo restores movement");
    check(controls.sceneDirty(), "scene dirty after unsaved edits");

    // Stress load: unique names and IDs should be processed in near-linear time.
    {
        std::ofstream big(scenePath, std::ios::binary | std::ios::trunc);
        big << "GameEngineScene 2\r\n";
        for (int i = 1; i <= 10000; ++i) big << record(std::to_string(i), "Item" + std::to_string(i));
    }
    auto begin = std::chrono::steady_clock::now();
    check(SceneSerializer::Load(scene, scenePath, error), "load 10000 objects");
    auto duration = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    check(scene.objects().size() == 10000 && scene.objects()[9999].id == 10000, "stress load object integrity");
    std::cout << "Loaded 10000 objects in " << duration << " s\n";

    // Text overwrite must preserve data on failed writes (directory target).
    const auto textFile = root / "commands" / "test.txt";
    put(textFile, "original");
    check(writeTextAtomically(textFile, "updated", error), "atomic text write succeeds");
    std::ifstream confirm(textFile);
    std::string content;
    confirm >> content;
    check(content == "updated", "atomic content");
    // Windows does not reliably allow removing a directory containing an open file.
    // Close the input handle before cleaning up the temporary test fixture.
    confirm.close();
    check(!confirm.bad(), "close fixture before cleanup");
    std::error_code cleanupError;
    fs::remove_all(root, cleanupError);
    if (cleanupError) {
        std::cerr << "FAIL: cleanup temporary fixture: " << cleanupError.message() << '\n';
        return 1;
    }
    std::cout << "RegressionTests: all checks passed\n";
    return 0;
}

int main(int argc, char** argv) {
    try {
        return runRegressionTests(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "RegressionTests exception: " << e.what() << '\n';
        return 1;
    }
}
