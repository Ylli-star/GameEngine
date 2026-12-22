#include "CommandSystem.h"
#include "SceneSerializer.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

#define CHECK(cond) do { if (!(cond)) throw std::runtime_error("Test failure at line " + std::to_string(__LINE__) + ": " #cond); } while (false)

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    try {
        const auto commandsDir = std::filesystem::path(argv[1]);
        const auto tempRoot = std::filesystem::temp_directory_path() / "gameengine_milestone2_tests";
        std::filesystem::remove_all(tempRoot);
        std::filesystem::create_directories(tempRoot / "commands");
        std::filesystem::create_directories(tempRoot / "scenes");
        std::filesystem::copy_file(commandsDir / "cube.txt", tempRoot / "commands" / "cube.txt");
        std::filesystem::copy_file(commandsDir / "square.txt", tempRoot / "commands" / "square.txt");
        std::filesystem::copy_file(commandsDir / "sphere.txt", tempRoot / "commands" / "sphere.txt");
        std::filesystem::copy_file(commandsDir / "plane.txt", tempRoot / "commands" / "plane.txt");
        Scene scene;
        CommandSystem cmd(scene, tempRoot / "commands");

        CHECK(cmd.execute("ADD cube")); // case insensitive verbs
        CHECK(scene.objects().size() == 1);
        CHECK(scene.find("Cube") != nullptr);
        CHECK(scene.find("Cube")->position.y == 0.f);
        CHECK(scene.find("Cube")->rotation.y == 0.f);
        const auto firstId = scene.find("Cube")->id;
        CHECK(firstId != 0);
        CHECK(cmd.execute("add cube 1 2 3"));
        CHECK(scene.find("Cube (1)") != nullptr);
        CHECK(scene.find("Cube (1)")->position.x == 1.f);
        CHECK(scene.find("Cube (1)")->position.y == 2.f);
        CHECK(scene.find("Cube (1)")->id != firstId);
        CHECK(cmd.execute("add cube"));
        CHECK(scene.find("Cube (2)") != nullptr);
        CHECK(cmd.execute("move \"Cube (1)\" -2 3 4"));
        CHECK(scene.find("Cube (1)")->position.x == -2.f);
        CHECK(cmd.execute("undo"));
        CHECK(scene.find("Cube (1)")->position.x == 1.f);
        CHECK(cmd.execute("redo"));
        CHECK(scene.find("Cube (1)")->position.x == -2.f);
        CHECK(cmd.execute("rotate Cube 0 90 0"));
        CHECK(scene.find("Cube")->rotation.y == 90.f);
        CHECK(cmd.execute("color Cube 0.1 0.2 0.3"));
        CHECK(std::fabs(scene.find("Cube")->color.z - 0.3f) < 0.0001f);
        CHECK(cmd.execute("visible Cube false"));
        CHECK(!scene.find("Cube")->visible);
        CHECK(!cmd.execute("scale Cube 1 0 1"));
        CHECK(!cmd.execute("delete X"));
        CHECK(!cmd.execute("move X 0 0 0"));
        CHECK(!cmd.execute("add ../private"));
        CHECK(!cmd.execute("add nonexistent"));
        CHECK(!cmd.execute("color Cube 1 2 3"));
        CHECK(!cmd.execute("rename \"Cube\" \"unclosed"));
        CHECK(cmd.execute("duplicate \"Cube (1)\""));
        CHECK(scene.find("Cube (1) (1)") != nullptr);
        CHECK(cmd.execute("rename \"Cube (1) (1)\" \"My New Cube\""));
        CHECK(scene.find("My New Cube") != nullptr);
        CHECK(cmd.execute("move 'My New Cube' 2 1 0"));
        CHECK(scene.find("My New Cube")->position.x == 2.f);

        // Object selection, internal clipboard and relative keyboard-style movement.
        CHECK(cmd.execute("select 'Cube (1)'"));
        CHECK(scene.selected() != nullptr && scene.selected()->name == "Cube (1)");
        const auto savedPosition = scene.selected()->position;
        CHECK(cmd.execute("nudge -0.25 0 0.25"));
        CHECK(std::fabs(scene.selected()->position.x - (savedPosition.x - 0.25f)) < 0.00001f);
        CHECK(cmd.execute("undo"));
        CHECK(scene.selected()->position.x == savedPosition.x);
        CHECK(cmd.execute("redo"));
        CHECK(cmd.execute("copy"));
        CHECK(cmd.hasClipboard());
        CHECK(cmd.execute("paste"));
        CHECK(scene.find("Cube (1) (1)") != nullptr);
        // Copied transform remains independent when original moves.
        const auto pastedPosition = scene.selected()->position;
        CHECK(cmd.execute("move 'Cube (1)' 4 4 4"));
        CHECK(scene.selected()->position.x == pastedPosition.x);
        CHECK(cmd.execute("undo"));
        CHECK(cmd.execute("undo")); // undo paste
        CHECK(scene.find("Cube (1) (1)") == nullptr);
        CHECK(cmd.execute("redo"));
        CHECK(scene.find("Cube (1) (1)") != nullptr);
        CHECK(cmd.execute("select none"));
        CHECK(scene.selected() == nullptr);
        CHECK(!cmd.execute("copy"));
        CHECK(!cmd.execute("nudge 1 0 0"));
        CHECK(!cmd.execute("select 'no such object'"));
        CHECK(cmd.execute("add sphere"));
        CHECK(scene.selected()->type == "sphere");
        CHECK(cmd.execute("add plane"));
        CHECK(scene.selected()->type == "plane");
        CHECK(cmd.execute("delete")); // delete selected plane
        CHECK(scene.find("Plane") == nullptr);
        CHECK(cmd.execute("undo"));
        CHECK(scene.find("Plane") != nullptr);
        CHECK(cmd.execute("duplicate")); // duplicate selected plane
        CHECK(scene.find("Plane (1)") != nullptr);
        CHECK(!cmd.execute("nudge 100001 0 0"));

        CHECK(cmd.execute("save"));
        CHECK(std::filesystem::exists(tempRoot / "scenes" / "main.scene"));
        // A failed save must leave the previously saved scene untouched.
        const auto savedBytes = std::filesystem::file_size(tempRoot / "scenes" / "main.scene");
        const auto validX = scene.find("Cube")->position.x;
        scene.find("Cube")->position.x = std::numeric_limits<float>::infinity();
        CHECK(!cmd.execute("save"));
        CHECK(std::filesystem::file_size(tempRoot / "scenes" / "main.scene") == savedBytes);
        scene.find("Cube")->position.x = validX;
        // Quoted names with embedded quotes must be represented safely in contextual tips.
        CHECK(cmd.execute("rename Sphere 'Sphere \"Special\"'"));
        CHECK(cmd.execute("select 'Sphere \"Special\"'"));
        CHECK(!cmd.lines().empty());
        CHECK(cmd.execute("undo"));
        CHECK(cmd.execute("delete Cube"));
        CHECK(scene.find("Cube") == nullptr);
        CHECK(cmd.execute("load"));
        CHECK(scene.find("Cube") != nullptr);
        CHECK(scene.find("Cube")->id == firstId);
        CHECK(!scene.find("Cube")->visible);
        CHECK(scene.find("My New Cube") != nullptr);
        CHECK(cmd.execute("undo")); // undo load restores state before load
        CHECK(scene.find("Cube") == nullptr);
        CHECK(cmd.execute("redo"));
        CHECK(scene.find("Cube") != nullptr);

        CHECK(cmd.execute("clear"));
        CHECK(scene.objects().empty());
        CHECK(cmd.execute("undo"));
        CHECK(!scene.objects().empty());
        CHECK(cmd.execute("redo"));
        CHECK(scene.objects().empty());
        CHECK(cmd.execute("list objects"));
        CHECK(cmd.execute("cls"));
        CHECK(cmd.lines().empty());

        {
            std::ofstream invalid(tempRoot / "commands" / "broken.txt");
            invalid << "name = Broken\nposition = 1,not_a_number,3\n";
        }
        CHECK(!cmd.execute("add broken"));
        CHECK(scene.objects().empty());
        {
            std::ofstream invalid(tempRoot / "scenes" / "broken.scene");
            invalid << "GameEngineScene 2\nobject 1 \"Broken\" \"cube\" 1 a 3\n";
        }
        CHECK(!cmd.execute("load broken"));
        CHECK(scene.objects().empty());
        std::filesystem::remove_all(tempRoot);
        std::cout << "PASS: unique names, defaults, quoted arguments, command registry, "
                     "undo/redo, and transactional save/load.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
