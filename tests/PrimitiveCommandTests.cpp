#include "CommandSystem.h"
#include "PrimitiveMesh.h"
#include "SceneSerializer.h"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

#define CHECK(condition) do { if (!(condition)) throw std::runtime_error(\
    std::string("Failed at line ") + std::to_string(__LINE__) + ": " #condition); } while (false)

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "ge_milestone8_tests";
    try {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
        std::filesystem::create_directories(root / "commands");
        std::filesystem::create_directories(root / "scenes");
        for (const char* type : {"cube", "sphere", "plane", "quad", "cylinder", "cone", "capsule", "torus", "pyramid", "light"}) {
            const std::string name(type);
            std::filesystem::copy_file(std::filesystem::path(argv[1]) / (name+".txt"),
                                       root / "commands" / (name+".txt"));
            if (name != "light") {
                CHECK(isPrimitiveType(name));
                auto mesh = buildPrimitiveMesh(name);
                CHECK(mesh.vertices.size() >= 18 && mesh.vertices.size() % 6 == 0);
                CHECK(mesh.indices.size() >= 3 && mesh.indices.size() % 3 == 0);
                for (auto index : mesh.indices) CHECK(index < mesh.vertices.size()/6);
                for (float component : mesh.vertices) CHECK(std::isfinite(component));
                for (std::size_t i = 0; i < mesh.vertices.size(); i += 6) {
                    const float x=mesh.vertices[i+3], y=mesh.vertices[i+4], z=mesh.vertices[i+5];
                    CHECK(std::abs(x*x+y*y+z*z - 1.f) < .001f);
                }
            }
        }
        CHECK(!isPrimitiveType("light"));
        Scene scene;
        CommandSystem cmd(scene,root / "commands");
        for (const char* name : {"cube", "sphere", "plane", "quad", "cylinder", "cone", "capsule", "torus", "pyramid", "light"}) {
            CHECK(cmd.execute(std::string("add ")+name));
        }
        CHECK(scene.objects().size()==10);
        CHECK(cmd.execute("select Cylinder"));
        const auto cylinderId=scene.selected()->id;
        CHECK(cmd.execute("move 1 2 3"));
        CHECK(scene.findId(cylinderId)->position.x == 1);
        CHECK(cmd.execute("rotate 12 30 45"));
        CHECK(scene.findId(cylinderId)->rotation.y == 30);
        CHECK(cmd.execute("scale .75 2 .75"));
        CHECK(scene.findId(cylinderId)->scale.y == 2);
        CHECK(cmd.execute("color .5 .6 .7"));
        CHECK(scene.findId(cylinderId)->color.x == .5f);
        CHECK(cmd.execute("visible false"));
        CHECK(!scene.findId(cylinderId)->visible);
        CHECK(cmd.execute("visible true"));
        CHECK(cmd.execute("rename CylinderNew"));
        CHECK(scene.findId(cylinderId)->name == "CylinderNew");
        CHECK(cmd.execute("move sphere 7 8 9"));  // Explicit, case-insensitive, NOT selected.
        CHECK(scene.selected() && scene.selected()->id == cylinderId);
        CHECK(scene.findId(cylinderId)->position.x == 1);
        CHECK(scene.find("Sphere")->position.x == 7);
        CHECK(!cmd.execute("move Missing 1 2 3"));
        CHECK(scene.findId(cylinderId)->position.x == 1);
        CHECK(scene.find("Sphere")->position.x == 7);
        CHECK(cmd.execute("nudge Sphere 1 0 0"));
        CHECK(scene.find("Sphere")->position.x == 8);
        CHECK(cmd.execute("nudge 1 0 0"));
        CHECK(scene.findId(cylinderId)->position.x == 2);
        CHECK(cmd.execute("copy Sphere"));
        CHECK(cmd.execute("paste"));
        CHECK(scene.find("Sphere (1)") != nullptr);
        CHECK(cmd.execute("select Light"));
        CHECK(cmd.execute("light intensity 6"));
        CHECK(scene.find("Light")->intensity == 6);
        CHECK(cmd.execute("light Light kind directional"));
        CHECK(scene.find("Light")->lightKind == "directional");
        CHECK(!cmd.execute("light CylinderNew intensity 2"));
        CHECK(cmd.execute("select none"));
        CHECK(!cmd.execute("move 3 2 1"));
        CHECK(!cmd.execute("rename X"));
        CHECK(!cmd.execute("visible false"));
        CHECK(!cmd.execute("light intensity 1"));
        CHECK(cmd.execute("color Torus .1 .2 .3"));
        CHECK(scene.find("Torus")->color.y == .2f);
        CHECK(cmd.execute("rename Torus 'Ring shape'"));
        CHECK(scene.find("Ring shape") != nullptr);
        CHECK(cmd.execute("save"));
        Scene loaded;
        std::string error;
        CHECK(SceneSerializer::Load(loaded,root / "scenes" / "main.scene",error));
        CHECK(loaded.objects().size() == scene.objects().size());
        CHECK(loaded.find("Ring shape")->type == "torus");
        CHECK(loaded.find("Capsule")->type == "capsule");
        CHECK(loaded.find("Light")->lightKind == "directional");
        cmd.setRuntimeReadOnly(true);
        CHECK(!cmd.execute("move Sphere 0 0 0"));
        CHECK(!cmd.execute("move 0 0 0"));
        CHECK(!cmd.execute("copy Sphere"));
        cmd.setRuntimeReadOnly(false);
        CHECK(cmd.execute("select Pyramid"));
        CHECK(cmd.execute("delete"));
        CHECK(!scene.find("Pyramid"));
        CHECK(cmd.execute("undo"));
        CHECK(scene.find("Pyramid") != nullptr);
        CHECK(cmd.execute("select Cube"));
        CHECK(cmd.execute("rename Ylli's"));
        CHECK(scene.find("Ylli's") != nullptr);
        CHECK(cmd.execute("MOVE sPhErE 4 5 6"));
        CHECK(scene.find("Sphere")->position.x == 4.f);
        CHECK(scene.selected() && scene.selected()->name == "Ylli's");
        std::filesystem::remove_all(root,ec);
        std::cout << "PASS: primitive meshes, selected commands, explicit targets, save/load, undo and Play guards\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        std::error_code ec;
        std::filesystem::remove_all(root,ec);
        return 1;
    }
}
