#include "CommandSystem.h"
#include "RuntimeSession.h"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

#define CHECK(condition) do { if (!(condition)) throw std::runtime_error(\
    std::string("Failed at line ") + std::to_string(__LINE__) + ": " #condition); } while (false)

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    try {
        Scene scene;
        CommandSystem cmd(scene, argv[1]);
        RuntimeSession runtime;
        CHECK(!runtime.isPlaying());
        CHECK(!runtime.stop(scene));
        CHECK(!runtime.start(scene, RuntimeSession::Mode::Edit));

        CHECK(cmd.execute("add cube"));
        CHECK(cmd.execute("move Cube 5 0 0"));
        const auto originalId = scene.selected()->id;
        const std::size_t originalCount = scene.objects().size();

        CHECK(runtime.start(scene, RuntimeSession::Mode::Debug));
        CHECK(runtime.isPlaying());
        CHECK(runtime.mode() == RuntimeSession::Mode::Debug);
        CHECK(!runtime.start(scene, RuntimeSession::Mode::Release));
        cmd.setRuntimeReadOnly(true);
        CHECK(!cmd.execute("add cube"));
        CHECK(!cmd.execute("move Cube 3 4 5"));
        CHECK(!cmd.execute("save"));
        CHECK(!cmd.execute("load"));
        CHECK(!cmd.execute("undo"));
        CHECK(!cmd.execute("paste"));
        CHECK(!cmd.loadObject("cube"));
        CHECK(!cmd.nudgeSelected({1, 0, 0}));
        CHECK(cmd.execute("list objects"));
        CHECK(cmd.execute("select Cube"));
        CHECK(runtime.moveSelected(scene, {3.0f, 2.0f, 0.0f}));
        CHECK(scene.selected()->position.x == 8.0f);
        CHECK(scene.selected()->position.y == 2.0f);
        runtime.tick(0.5); // tick clamps long frames
        CHECK(std::abs(runtime.elapsedSeconds() - 0.1) < 0.00001);
        CHECK(runtime.simulatedFrames() == 1);
        runtime.setPaused(true);
        runtime.tick(0.05);
        CHECK(!runtime.moveSelected(scene, {10, 0, 0}));
        CHECK(scene.selected()->position.x == 8.0f);
        CHECK(runtime.simulatedFrames() == 1);
        runtime.setPaused(false);
        runtime.tick(0.03);
        CHECK(runtime.simulatedFrames() == 2);
        CHECK(!runtime.moveSelected(scene, {200000, 0, 0}));

        CHECK(runtime.stop(scene));
        cmd.setRuntimeReadOnly(false);
        CHECK(!runtime.isPlaying());
        CHECK(scene.objects().size() == originalCount);
        CHECK(scene.selected() && scene.selected()->id == originalId);
        CHECK(scene.selected()->position.x == 5.0f && scene.selected()->position.y == 0.0f);
        CHECK(!runtime.stop(scene));
        // Undo history is not polluted by temporary runtime edits.
        CHECK(cmd.execute("undo"));
        CHECK(scene.selected()->position.x == 0.0f);
        CHECK(cmd.execute("redo"));
        CHECK(scene.selected()->position.x == 5.0f);

        CHECK(runtime.start(scene, RuntimeSession::Mode::Release));
        CHECK(runtime.mode() == RuntimeSession::Mode::Release);
        cmd.setRuntimeReadOnly(true);
        CHECK(runtime.moveSelected(scene, {-4.0f, 0.0f, 0.0f}));
        CHECK(scene.selected()->position.x == 1.0f);
        CHECK(runtime.stop(scene));
        cmd.setRuntimeReadOnly(false);
        CHECK(scene.selected()->position.x == 5.0f);

        std::cout << "PASS: Debug/Release play, pause/tick, isolated scene, command locks, undo preservation.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
