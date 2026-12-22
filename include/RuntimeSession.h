#pragma once

#include "Scene.h"

#include <cstdint>
#include <optional>

// A temporary, isolated play-mode copy of the current scene.
// All runtime transform edits are discarded when Stop is pressed.
// This is not a physics engine or a platform/compiler Debug/Release switch.
class RuntimeSession {
public:
    enum class Mode { Edit, Debug, Release };

    bool start(const Scene& scene, Mode mode);
    bool stop(Scene& scene);
    // Editor/render frames are variable, but simulation updates use a fixed 60 Hz
    // step. tick() schedules the updates for this render frame; callers may
    // apply stepsThisFrame() updates before drawing the world.
    void tick(double deltaSeconds);
    void setPaused(bool paused);
    // Request precisely one simulation step while paused (processed next tick).
    bool requestSingleStep();
    static constexpr double fixedStepSeconds() noexcept { return 1.0 / 60.0; }
    std::uint32_t stepsThisFrame() const noexcept { return stepsThisFrame_; }
    std::uint64_t simulationSteps() const noexcept { return simulationSteps_; }
    double interpolationAlpha() const noexcept { return accumulator_ / fixedStepSeconds(); }
    bool moveSelected(Scene& scene, Vec3 delta);

    bool isPlaying() const { return mode_ != Mode::Edit; }
    bool isPaused() const { return paused_; }
    Mode mode() const { return mode_; }
    double elapsedSeconds() const { return elapsedSeconds_; }
    std::uint64_t simulatedFrames() const { return frames_; }

private:
    std::optional<Scene> originalScene_;
    Mode mode_ = Mode::Edit;
    bool paused_ = false;
    double elapsedSeconds_ = 0.0;
    std::uint64_t frames_ = 0; // Historical number of render ticks (kept for API compatibility).
    std::uint64_t simulationSteps_ = 0;
    std::uint32_t stepsThisFrame_ = 0;
    double accumulator_ = 0.0;
    bool stepRequested_ = false;
};
