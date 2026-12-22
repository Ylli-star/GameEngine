#include "CommandSystem.h"
#include "SceneSerializer.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
namespace fs = std::filesystem;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + " " #x); } while(false)
static std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    CHECK(in.good());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
int main() {
    const auto root = fs::temp_directory_path() / ("m0-save-as-" +
          std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root / "scenes");
    fs::create_directories(root / "commands");
    try {
        std::string error;
        Scene saved;
        SceneObject o; o.name = "OtherDeveloper"; saved.add(o);
        const auto destination = root / "scenes/recovery.scene";
        CHECK(SceneSerializer::Save(saved, destination, error));
        const auto before = read(destination);
        Scene working; SceneObject mine; mine.name = "MyUnsavedData"; working.add(mine);
        CommandSystem commands(working, root / "commands");
        commands.reportSceneLoadFailure("main.scene failed to load");
        CHECK(!commands.execute("save recovery"));
        CHECK(read(destination) == before);
        CHECK(working.find("MyUnsavedData") != nullptr);
        CHECK(commands.sceneLoadBlocked());
        CHECK(commands.execute("save new-recovery"));
        Scene exported;
        CHECK(SceneSerializer::Load(exported, root / "scenes/new-recovery.scene", error));
        CHECK(exported.find("MyUnsavedData") != nullptr);
        std::error_code ec; fs::remove_all(root, ec);
        std::cout << "PASS: recovery Save As never overwrites existing scene\n";
        return 0;
    } catch(const std::exception& e) {
        std::error_code ec; fs::remove_all(root, ec);
        std::cerr << e.what() << '\n'; return 1;
    }
}
