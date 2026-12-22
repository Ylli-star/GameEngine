#include "Scene.h"
#include "SceneSerializer.h"
#include "CommandSystem.h"
#include "VersionControl.h"

#include <filesystem>
#include <cstdlib>
#include <iostream>
#include <fstream>
#include <string>
#include <cmath>

namespace fs = std::filesystem;
void check(bool result, const char* reason) {
    if (!result) { std::cerr << "FAIL: " << reason << '\n'; std::exit(1); }
}
void setupGitIdentity() {
#ifdef _WIN32
    _putenv_s("GIT_AUTHOR_NAME", "GameEngine Test");
    _putenv_s("GIT_AUTHOR_EMAIL", "gameengine-test@localhost.invalid");
    _putenv_s("GIT_COMMITTER_NAME", "GameEngine Test");
    _putenv_s("GIT_COMMITTER_EMAIL", "gameengine-test@localhost.invalid");
#else
    setenv("GIT_AUTHOR_NAME", "GameEngine Test", 1);
    setenv("GIT_AUTHOR_EMAIL", "gameengine-test@localhost.invalid", 1);
    setenv("GIT_COMMITTER_NAME", "GameEngine Test", 1);
    setenv("GIT_COMMITTER_EMAIL", "gameengine-test@localhost.invalid", 1);
#endif
}
int main(int argc, char** argv) {
    check(argc >= 2, "must pass commands directory");
    const auto root = fs::temp_directory_path() / "ge_light_git_test_fixture";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "commands");
    fs::create_directories(root / "scenes");
    fs::copy_file(fs::path(argv[1]) / "light.txt", root / "commands" / "light.txt");
    fs::copy_file(fs::path(argv[1]) / "cube.txt", root / "commands" / "cube.txt");
    { std::ofstream ignored(root / ".gitignore"); ignored << "*.tmp\n"; }
    Scene scene;
    CommandSystem commands(scene, root / "commands");
    check(commands.execute("add light"), "create light from .txt");
    check(scene.selected() && scene.selected()->type == "light", "light object type");
    check(scene.selected()->lightKind == "point", "light kind loaded");
    check(std::abs(scene.selected()->intensity - 4.f) < 0.001f, "light intensity loaded");
    check(commands.execute("light Light intensity 3.5"), "change light intensity");
    check(commands.execute("light Light kind directional"), "change light kind");
    check(commands.execute("undo"), "undo light kind");
    check(scene.selected()->lightKind == "point", "undo restores light kind");
    check(commands.execute("redo"), "redo light kind");
    check(commands.execute("save"), "save light with scene v3");
    Scene restored;
    std::string message;
    check(SceneSerializer::Load(restored, root / "scenes/main.scene", message), "load scene v3");
    check(restored.find("Light") && restored.find("Light")->lightKind == "directional", "light kind round trip");
    check(std::abs(restored.find("Light")->intensity - 3.5f) < 0.001f, "intensity round trip");
    check(commands.execute("add cube"), "add cube after light");
    check(commands.execute("save"), "save for Git");

    VersionControl vc(root);
    check(vc.available(), "Git must be installed and available in PATH");
    setupGitIdentity();
    check(vc.initialize(message), "git init");
    check(vc.initialized(), "repository recognized");
    check(vc.snapshot("First saved scene", message), "first snapshot");
    std::string history;
    check(vc.history(history), "git log");
    check(history.find("First saved scene") != std::string::npos, "log contains snapshot");
    const std::string first = history.substr(0, history.find(' '));
    check(first.size() >= 7, "hash from Git history");
    check(vc.createBranch("feature/light-tuning", message), "create team branch");
    check(vc.switchBranch("feature/light-tuning", message), "switch to team branch");

    check(commands.execute("light Light intensity 9"), "change intensity again");
    check(commands.execute("save"), "save changed light");
    check(vc.snapshot("Change brightness", message), "second snapshot");
    Scene past;
    check(vc.readSceneAtRevision(first, past, message), "read old historical scene");
    check(past.find("Light") && std::abs(past.find("Light")->intensity - 3.5f) < 0.001f,
          "historical scene has old intensity");
    check(commands.execute("vc log"), "version history through terminal registry");
    check(commands.execute("vc restore " + first), "restore historical scene via terminal");
    check(scene.find("Light") && std::abs(scene.find("Light")->intensity - 3.5f) < 0.001f,
          "restored light intensity via command registry");
    check(commands.execute("undo"), "undo history restore");
    check(scene.find("Light") && std::abs(scene.find("Light")->intensity - 9.f) < 0.001f,
          "undo restores live editing state");
    std::string state;
    check(vc.status(state) && state == "Working tree clean.", "Git clean after snapshot");
    check(!vc.readSceneAtRevision("--bad:ref", past, message), "reject unsafe revision syntax");
    check(!vc.createBranch("--bad", message), "reject invalid branch names");
    check(vc.branchFromRevision(first, "restore/older-version", message), "open whole historical project in new branch");
    Scene oldWorking;
    check(SceneSerializer::Load(oldWorking, root / "scenes/main.scene", message), "load historic branch file");
    check(oldWorking.find("Light") && std::abs(oldWorking.find("Light")->intensity - 3.5f) < 0.001f,
          "historical branch contains old committed scene");
    fs::remove_all(root, ec);
    check(!ec, "remove test fixture");
    std::cout << "LightingGitTests: all checks passed\n";
    return 0;
}
