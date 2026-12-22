#include "RuntimeSession.h"

#include <algorithm>
#include <cmath>

bool RuntimeSession::start(const Scene& scene, Mode mode) {
    if (isPlaying() || mode == Mode::Edit) return false;
    originalScene_ = scene; // Snapshot includes object IDs and the current selection.
    mode_ = mode;
    paused_ = false;
    elapsedSeconds_ = 0.0;
    frames_ = 0;
    simulationSteps_ = 0;
    stepsThisFrame_ = 0;
    accumulator_ = 0.0;
    stepRequested_ = false;
    return true;
}

bool RuntimeSession::stop(Scene& scene) {
    if (!isPlaying() || !originalScene_) return false;
    const auto selectedId = scene.selected() ? scene.selected()->id : 0;
    scene = std::move(*originalScene_);
    // Selection is editor view state; keep a Play-time selection when it still exists.
    scene.selectId(selectedId);
    originalScene_.reset();
    mode_ = Mode::Edit;
    paused_ = false;
    elapsedSeconds_ = 0.0;
    frames_ = 0;
    simulationSteps_ = 0;
    stepsThisFrame_ = 0;
    accumulator_ = 0.0;
    stepRequested_ = false;
    return true;
}

void RuntimeSession::setPaused(bool paused) {
    if (!isPlaying() || paused_ == paused) return;
    paused_ = paused;
    // Neither pause nor resume should run a fractional simulation update left
    // over from the last render frame, or create a delayed catch-up burst.
    accumulator_ = 0.0;
    stepRequested_ = false;
    stepsThisFrame_ = 0;
}

bool RuntimeSession::requestSingleStep() {
    if (!isPlaying() || !paused_) return false;
    stepRequested_ = true;
    return true;
}

void RuntimeSession::tick(double deltaSeconds) {
    stepsThisFrame_ = 0;
    if (!isPlaying()) return;
    if (paused_) {
        if (stepRequested_) {
            stepRequested_ = false;
            stepsThisFrame_ = 1;
            ++simulationSteps_;
            elapsedSeconds_ += fixedStepSeconds();
            ++frames_;
        }
        return;
    }
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0) return;
    // Cap catch-up after debugging, window dragging or a long stall. A 60 Hz
    // simulation can execute at most six updates for a single 100 ms frame.
    const double frameDelta = std::min(deltaSeconds, 0.1);
    elapsedSeconds_ += frameDelta;
    accumulator_ += frameDelta;
    while (accumulator_ + 1e-12 >= fixedStepSeconds()) {
        accumulator_ -= fixedStepSeconds();
        if (accumulator_ < 0.0) accumulator_ = 0.0; // Round-off at exact boundaries.
        ++simulationSteps_;
        ++stepsThisFrame_;
    }
    ++frames_;
}

bool RuntimeSession::moveSelected(Scene& scene, Vec3 delta) {
    if (!isPlaying() || (paused_ && stepsThisFrame_ == 0) || !scene.selected()) return false;
    const Vec3 before = scene.selected()->position;
    const Vec3 next{before.x + delta.x, before.y + delta.y, before.z + delta.z};
    const auto valid = [](float v) { return std::isfinite(v) && std::abs(v) <= 100000.0f; };
    if (!valid(next.x) || !valid(next.y) || !valid(next.z)) return false;
    scene.selected()->position = next;
    return true;
}
