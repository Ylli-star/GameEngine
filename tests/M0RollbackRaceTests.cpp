#include "SceneSerializer.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
#define REQUIRE(x) do { if (!(x)) throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + " " #x); } while (false)

static Scene makeScene(const std::string& name) {
    Scene s;
    SceneObject o;
    o.name = name;
    s.add(o);
    return s;
}
static std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
static void write(const fs::path& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    REQUIRE(out.good());
    out << data;
    out.close();
    REQUIRE(out.good());
}
int main() {
    const fs::path root = fs::temp_directory_path() /
        ("gameengine_m0_rollback_race_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    try {
        std::string error;
        const auto path = root / "main.scene";
        REQUIRE(SceneSerializer::Save(makeScene("Base"), path, error));
        std::optional<std::string> expected;
        FileRevision revision;
        REQUIRE(readFileRevision(path, 16u*1024u*1024u, expected, revision, error));
        REQUIRE(expected.has_value());
        const auto externalFirst = [&] {
            const auto alternate = root / "external-first.scene";
            REQUIRE(SceneSerializer::Save(makeScene("ExternalFirst"), alternate, error));
            return read(alternate);
        }();
        const auto externalSecond = [&] {
            const auto alternate = root / "external-second.scene";
            REQUIRE(SceneSerializer::Save(makeScene("ExternalSecond"), alternate, error));
            return read(alternate);
        }();
        AtomicWriteFaultHooks hooks;
        hooks.beforePublish = [&] { write(path, externalFirst); };
        bool secondWasWritten = false;
        hooks.beforeConflictResolution = [&] {
            write(path, externalSecond);
            secondWasWritten = true;
        };
        const auto result = SceneSerializer::SaveDetailed(makeScene("Editor"), path,
                                       &expected, &revision, error, &hooks);
        REQUIRE(secondWasWritten);
        REQUIRE(result != AtomicWriteOutcome::Published);
        REQUIRE(result != AtomicWriteOutcome::ConflictRestored);
        REQUIRE(read(path) == externalSecond);
        Scene onDisk;
        REQUIRE(SceneSerializer::Load(onDisk, path, error));
        REQUIRE(onDisk.find("ExternalSecond") != nullptr);
        REQUIRE(read(fs::path(path.string() + ".external-conflict.1")) == externalFirst);
        Scene editorDraft;
        REQUIRE(SceneSerializer::Load(editorDraft,
            fs::path(path.string() + ".working-conflict.1"), error));
        REQUIRE(editorDraft.find("Editor") != nullptr);
        std::error_code ec;
        fs::remove_all(root, ec);
        std::cout << "PASS rollback race: external second write remains visible\n";
        return 0;
    } catch (const std::exception& e) {
        std::error_code ec;
        fs::remove_all(root, ec);
        std::cerr << e.what() << '\n';
        return 1;
    }
}
