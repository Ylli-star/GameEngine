#include "SceneWriteLock.h"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
namespace fs = std::filesystem;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + " " #x); } while(false)
int main() {
    const auto root = fs::temp_directory_path() / ("m0-lock-reuse-" +
          std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    try {
        std::string error;
        {
            SceneWriteLock held;
            CHECK(held.acquire(root / "a.scene", error));
            CHECK(!held.acquire(root / "b.scene", error));
            SceneWriteLock independent;
            CHECK(independent.acquire(root / "b.scene", error));
        }
        std::error_code ec; fs::remove_all(root, ec);
        std::cout << "PASS: lock object refuses double-acquire without leaking its original lock\n";
        return 0;
    } catch (const std::exception& e) {
        std::error_code ec; fs::remove_all(root, ec);
        std::cerr << e.what() << '\n'; return 1;
    }
}
