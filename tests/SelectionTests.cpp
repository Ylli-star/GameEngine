#include "CommandSystem.h"
#include "SceneSerializer.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#define CHECK(condition) do { if (!(condition)) throw std::runtime_error(\
    std::string("Failed at line ") + std::to_string(__LINE__) + ": " #condition); } while (false)

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "gameengine_selection_tests";
    try {
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root / "commands");
        std::filesystem::create_directories(root / "scenes");
        for (const auto* script : {"cube.txt", "sphere.txt", "plane.txt"})
            std::filesystem::copy_file(std::filesystem::path(argv[1]) / script, root / "commands" / script);

        Scene scene;
        CommandSystem command(scene, root / "commands");
        CHECK(!command.execute("paste"));
        CHECK(!command.execute("select missing"));
        CHECK(command.execute("add sphere"));
        CHECK(command.execute("add plane"));
        CHECK(scene.objects().size() == 2);
        CHECK(scene.find("Sphere") && scene.find("Sphere")->type == "sphere");
        CHECK(scene.find("Plane") && scene.find("Plane")->type == "plane");
        CHECK(command.execute("select Sphere"));
        CHECK(scene.selected() && scene.selected()->name == "Sphere");
        CHECK(command.execute("nudge 0.25 0 0"));
        CHECK(scene.selected()->position.x == 0.25f);
        CHECK(command.execute("undo"));
        CHECK(scene.selected()->position.x == 0.f);
        CHECK(command.execute("redo"));
        CHECK(scene.selected()->position.x == 0.25f);
        CHECK(!command.execute("nudge 100001 0 0"));
        CHECK(scene.selected()->position.x == 0.25f);
        CHECK(command.execute("copy"));
        CHECK(command.execute("delete"));
        CHECK(!scene.find("Sphere"));
        CHECK(command.execute("paste"));
        CHECK(scene.find("Sphere") && scene.find("Sphere")->type == "sphere");
        CHECK(scene.selected()->position.x == 0.25f);
        CHECK(command.execute("save sceneA"));
        CHECK(command.execute("save sceneA")); // repeated save must overwrite safely
        CHECK(command.execute("clear"));
        CHECK(command.execute("load sceneA"));
        CHECK(scene.find("Sphere") && scene.find("Plane"));
        CHECK(!command.execute("select none missing"));
        CHECK(command.execute("select none"));
        CHECK(scene.selected() == nullptr);
        CHECK(!command.execute("copy"));

        SceneObject hugeName;
        hugeName.name = std::string(128, 'A');
        const auto firstName = scene.add(hugeName).name;
        const auto secondName = scene.add(hugeName).name;
        CHECK(firstName.size() == 128);
        CHECK(secondName != firstName);
        CHECK(secondName.size() <= 128);
        std::string reason;
        CHECK(SceneSerializer::Save(scene, root / "scenes" / "large.scene", reason));
        Scene restored;
        CHECK(SceneSerializer::Load(restored, root / "scenes" / "large.scene", reason));
        CHECK(restored.find(firstName) && restored.find(secondName));

        std::filesystem::remove_all(root);
        std::cout << "PASS: selection, clipboard lifetime, undo, reload, and unique-name bounds.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
        return 1;
    }
}
