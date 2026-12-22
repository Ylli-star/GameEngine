#include "SceneSerializer.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
namespace fs = std::filesystem;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + " " #x); } while(false)
static Scene make(const std::string& name) { Scene s; SceneObject o; o.name = name; s.add(o); return s; }
static std::string read(const fs::path& path) { std::ifstream f(path, std::ios::binary); CHECK(f.good()); return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()}; }
int main() {
    const auto root = fs::temp_directory_path() / ("m0-hardlink-alias-" +
          std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    try {
        std::string error;
        const auto main = root / "main.scene";
        const auto alias = root / "alias.scene";
        CHECK(SceneSerializer::Save(make("Original"), main, error));
        fs::create_hard_link(main, alias);
        const auto original = read(main);
        CHECK(!SceneSerializer::Save(make("New"), main, error));
        CHECK(read(main) == original);
        CHECK(read(alias) == original);
        std::error_code ec; fs::remove(alias, ec);
        CHECK(SceneSerializer::Save(make("New"), main, error));
        fs::remove_all(root, ec);
        std::cout << "PASS: refuse non-atomic hardlink alias changes\n";
        return 0;
    } catch(const std::exception& e) {
        std::error_code ec; fs::remove_all(root, ec);
        std::cerr << e.what() << '\n'; return 1;
    }
}
