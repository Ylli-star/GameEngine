#include "RuntimeSession.h"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <iostream>

#define CHECK(condition) do { if (!(condition)) throw std::runtime_error(\
    std::string("Failed at line ") + std::to_string(__LINE__) + ": " #condition); } while (false)

int main() {
    try {
        constexpr double step = RuntimeSession::fixedStepSeconds();
        RuntimeSession session;
        Scene scene;
        SceneObject object;
        object.name = "Player";
        scene.add(object);
        const auto original = scene.selected()->position;

        session.tick(1.0); // No work in edit mode.
        CHECK(session.simulationSteps() == 0);
        CHECK(!session.requestSingleStep());
        CHECK(session.start(scene, RuntimeSession::Mode::Debug));
        CHECK(session.stepsThisFrame() == 0);
        CHECK(session.simulationSteps() == 0);

        // Two half-steps equal exactly one fixed simulation step.
        session.tick(step / 2);
        CHECK(session.stepsThisFrame() == 0);
        session.tick(step / 2);
        CHECK(session.stepsThisFrame() == 1);
        CHECK(session.simulationSteps() == 1);
        CHECK(session.interpolationAlpha() >= 0.0 && session.interpolationAlpha() < 0.000001);

        session.tick(std::numeric_limits<double>::quiet_NaN());
        CHECK(session.stepsThisFrame() == 0);
        session.tick(std::numeric_limits<double>::infinity());
        CHECK(session.stepsThisFrame() == 0);
        session.tick(-100.0);
        CHECK(session.stepsThisFrame() == 0);

        // A long stall is bounded to 100 ms = six simulation steps at 60 Hz.
        session.tick(10.0);
        CHECK(session.stepsThisFrame() == 6);
        CHECK(session.simulationSteps() == 7);

        session.setPaused(true);
        const double beforePause = session.elapsedSeconds();
        session.tick(10.0); // Paused time never accumulates.
        CHECK(session.stepsThisFrame() == 0);
        CHECK(session.simulationSteps() == 7);
        CHECK(std::abs(session.elapsedSeconds() - beforePause) < 1e-12);
        CHECK(!session.moveSelected(scene, {1.0f, 0.0f, 0.0f}));

        CHECK(session.requestSingleStep());
        session.tick(5.0); // Steps once, independent of wall-clock delta.
        CHECK(session.stepsThisFrame() == 1);
        CHECK(session.simulationSteps() == 8);
        CHECK(std::abs(session.elapsedSeconds() - beforePause - step) < 1e-12);
        CHECK(session.moveSelected(scene, {1.0f, 0.0f, 0.0f}));
        session.tick(0.1); // Step request consumed; no repeated steps.
        CHECK(session.stepsThisFrame() == 0);
        CHECK(!session.moveSelected(scene, {1.0f, 0.0f, 0.0f}));
        CHECK(session.simulationSteps() == 8);

        CHECK(session.requestSingleStep());
        session.setPaused(false); // Resume discards pending paused-step and time debt.
        session.tick(step / 4);
        CHECK(session.stepsThisFrame() == 0);
        session.tick(step * 3 / 4);
        CHECK(session.stepsThisFrame() == 1);
        CHECK(session.simulationSteps() == 9);
        CHECK(session.stop(scene));
        CHECK(session.simulationSteps() == 0);
        CHECK(session.stepsThisFrame() == 0);
        CHECK(std::abs(scene.selected()->position.x - original.x) < 1e-6f);

        // Multiple rendering frame rates should produce the same number of
        // fixed updates during one second of valid unpaused play.
        auto simulate = [&](int renderingHz) {
            RuntimeSession runtime;
            CHECK(runtime.start(scene, RuntimeSession::Mode::Release));
            for (int i = 0; i < renderingHz; ++i) {
                runtime.tick(1.0 / static_cast<double>(renderingHz));
            }
            CHECK(std::abs(runtime.elapsedSeconds() - 1.0) < 1e-10);
            const auto count = runtime.simulationSteps();
            CHECK(runtime.stop(scene));
            return count;
        };
        CHECK(simulate(30) == 60);
        CHECK(simulate(60) == 60);
        CHECK(simulate(120) == 60);
        CHECK(simulate(144) == 60);

        // User-visible Play movement must depend on simulated time rather than
        // the frequency with which the editor renders its viewport.
        auto travel = [](int renderingHz) {
            Scene movingScene;
            SceneObject movingObject;
            movingScene.add(movingObject);
            RuntimeSession runtime;
            CHECK(runtime.start(movingScene, RuntimeSession::Mode::Debug));
            for (int i = 0; i < renderingHz; ++i) {
                runtime.tick(1.0 / static_cast<double>(renderingHz));
                const float distance = static_cast<float>(
                    3.0 * RuntimeSession::fixedStepSeconds() *
                    static_cast<double>(runtime.stepsThisFrame()));
                if (distance > 0.0f)
                    CHECK(runtime.moveSelected(movingScene, {distance, 0.0f, 0.0f}));
            }
            const float result = movingScene.selected()->position.x;
            CHECK(runtime.stop(movingScene));
            CHECK(movingScene.selected()->position.x == 0.0f);
            return result;
        };
        CHECK(std::abs(travel(30) - 3.0f) < 0.0001f);
        CHECK(std::abs(travel(144) - 3.0f) < 0.0001f);

        std::cout << "PASS: fixed 60 Hz updates, frame-step, pause/resume, invalid deltas and scene restore.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
