#include "EditorApp.h"
#include "SceneSerializer.h"
#include "SafeFileIO.h"
#include "CommandFormatting.h"
#include "TextEditorSafety.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <backends/imgui_impl_glfw.h>
#include <backends/imgui_impl_opengl3.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <iomanip>
#include <limits>
#include <utility>
#include <sstream>
#include <locale>
#include <cmath>
#include <chrono>
#include <future>
#include <stdexcept>
#include <vector>

namespace {
std::string quoteName(const std::string& name) { return CommandFormatting::quotedName(name); }
std::string vecCommand(const char* command, const std::string& name, Vec3 v) {
    return CommandFormatting::vector(command, name, v);
}
}

EditorApp::EditorApp(GLFWwindow* window, std::filesystem::path projectRoot)
    : window_(window),
      projectRoot_(std::move(projectRoot)),
      commands_(scene_, projectRoot_ / "commands"),
      renderer_(std::make_unique<Renderer>()) {}

EditorApp::~EditorApp() {
    if (cameraGesture_ != CameraGesture::None) releaseCameraCapture();
    if (imguiOpenGLInitialized_) ImGui_ImplOpenGL3_Shutdown();
    if (imguiGlfwInitialized_) ImGui_ImplGlfw_Shutdown();
    if (imguiContextCreated_) ImGui::DestroyContext();
    renderer_.reset(); // OpenGL context must still exist here.
}

void EditorApp::setEditorTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.ChildRounding = 0.0f;
    style.FrameRounding = 3.0f;
    style.TabRounding = 3.0f;
    style.WindowPadding = ImVec2(10.0f, 9.0f);
    style.ItemSpacing = ImVec2(8.0f, 7.0f);
    auto& c = style.Colors;
    c[ImGuiCol_WindowBg]       = ImVec4(0.105f, 0.118f, 0.148f, 1.0f);
    c[ImGuiCol_ChildBg]        = ImVec4(0.085f, 0.098f, 0.124f, 1.0f);
    c[ImGuiCol_MenuBarBg]      = ImVec4(0.085f, 0.096f, 0.124f, 1.0f);
    c[ImGuiCol_TitleBg]        = ImVec4(0.080f, 0.089f, 0.115f, 1.0f);
    c[ImGuiCol_TitleBgActive]  = ImVec4(0.100f, 0.115f, 0.149f, 1.0f);
    c[ImGuiCol_Tab]            = ImVec4(0.115f, 0.137f, 0.185f, 1.0f);
    c[ImGuiCol_TabSelected]    = ImVec4(0.165f, 0.214f, 0.320f, 1.0f);
    c[ImGuiCol_FrameBg]        = ImVec4(0.145f, 0.165f, 0.207f, 1.0f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.205f, 0.248f, 0.329f, 1.0f);
    c[ImGuiCol_HeaderHovered]  = ImVec4(0.200f, 0.280f, 0.405f, 1.0f);
    c[ImGuiCol_HeaderActive]   = ImVec4(0.180f, 0.320f, 0.550f, 1.0f);
    c[ImGuiCol_Button]         = ImVec4(0.169f, 0.328f, 0.542f, 1.0f);
    c[ImGuiCol_ButtonHovered]  = ImVec4(0.219f, 0.420f, 0.659f, 1.0f);
    c[ImGuiCol_CheckMark]      = ImVec4(0.350f, 0.650f, 1.000f, 1.0f);
    c[ImGuiCol_DockingPreview] = ImVec4(0.210f, 0.485f, 0.850f, 0.7f);
}

void EditorApp::initialize() {
    const auto scenePath = projectRoot_ / "scenes" / "main.scene";
    std::error_code fileError;
    const auto fileStatus = std::filesystem::symlink_status(scenePath, fileError);
    if (!fileError && fileStatus.type() != std::filesystem::file_type::not_found) {
        if (!std::filesystem::is_regular_file(scenePath, fileError) || fileError) {
            commands_.reportSceneLoadFailure("main.scene exists but is not a readable regular file.");
            showSceneLoadError_ = true;
        } else {
            std::string error;
            FileRevision loadedRevision;
            std::optional<std::string> loadedBytes;
            if (SceneSerializer::Load(scene_, scenePath, error, &loadedRevision, &loadedBytes)) {
                commands_.markSceneSaved(loadedRevision, std::move(loadedBytes));
                commands_.log(LogLevel::Success, "[STARTUP] Loaded main.scene.");
            } else {
                commands_.reportSceneLoadFailure(error);
                showSceneLoadError_ = true;
            }
        }
    } else if (fileError && fileError != std::errc::no_such_file_or_directory) {
        commands_.reportSceneLoadFailure("Cannot inspect main.scene: " + fileError.message());
        showSceneLoadError_ = true;
    }
    renderer_->initialize();
    IMGUI_CHECKVERSION();
    if (!ImGui::CreateContext()) throw std::runtime_error("Cannot create ImGui context");
    imguiContextCreated_ = true;
    ImGuiIO& io = ImGui::GetIO();
    // The viewport uses arrow keys to move selected objects. Enabling Dear ImGui
    // keyboard navigation would ALSO move its nav focus through Play/Stop/etc.
    // Keep the key events for our shortcuts, but disable widget arrow navigation.
    io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.IniFilename = nullptr; // Start with our VS Code-like dock layout each run.
    setEditorTheme();
    if (!ImGui_ImplGlfw_InitForOpenGL(window_, true)) throw std::runtime_error("Cannot initialize ImGui GLFW backend");
    imguiGlfwInitialized_ = true;
    if (!ImGui_ImplOpenGL3_Init("#version 330"))
        throw std::runtime_error("Cannot initialize ImGui OpenGL backend");
    imguiOpenGLInitialized_ = true;
}

void EditorApp::run() {
    double previousFrame = glfwGetTime();
    while (!finished_) {
        glfwPollEvents();
        if (cameraGesture_ != CameraGesture::None) {
            const int button = cameraGesture_ == CameraGesture::Orbit
                ? GLFW_MOUSE_BUTTON_RIGHT : GLFW_MOUSE_BUTTON_MIDDLE;
            if (glfwGetMouseButton(window_, button) != GLFW_PRESS ||
                !glfwGetWindowAttrib(window_, GLFW_FOCUSED)) releaseCameraCapture();
        }
        if (glfwWindowShouldClose(window_)) {
            glfwSetWindowShouldClose(window_, GLFW_FALSE);
            exitRequested_ = true;
        }
        if (commands_.closeRequested()) exitRequested_ = true;
        const double now = glfwGetTime();
        lastFrameDelta_ = std::clamp(now - previousFrame, 0.0, 0.1);
        previousFrame = now;
        runtime_.tick(lastFrameDelta_);
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        if (cameraGesture_ != CameraGesture::None) {
            // GLFW_CURSOR_DISABLED reports an UNBOUNDED VIRTUAL cursor so the
            // camera can rotate forever. ImGui must not interpret that virtual
            // motion as a mouse moving over the toolbar/dock panels. Keep only
            // the editor's UI pointer anchored at the grab-hand position.
            // The camera still reads relative GLFW motion below.
            ImGui::GetIO().AddMousePosEvent(grabIconScreenX_, grabIconScreenY_);
        }
        ImGui::NewFrame();

        // Avoid capturing F5 from text editors or active ImGui text controls.
        if (!ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive()) {
            if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
                if (ImGui::GetIO().KeyShift) stopPlay();
                else startPlay(preferredRunMode_);
            }
        }

        drawMenu();
        drawStatusBar(); // Reserve the bottom 24 px BEFORE DockSpaceOverViewport.
        drawDockspace();
        drawExplorer();
        drawHierarchy();
        drawViewport();
        drawInspector();
        drawTerminal();
        drawVersionControl();
        if (editorOpen_) drawTextEditor();
        drawPendingFileSwitchDialog();
        // Show once for each new conflict/recovery reason. Acknowledging a
        // persistent conflict must not reopen the modal every frame.
        if (!commands_.sceneLoadBlocked()) {
            lastDisplayedRecoveryReason_.clear();
            recoveryCopySaved_ = false;
        }
        if (commands_.sceneLoadBlocked() &&
            commands_.sceneLoadFailure() != lastDisplayedRecoveryReason_) {
            lastDisplayedRecoveryReason_ = commands_.sceneLoadFailure();
            recoveryCopySaved_ = false;
            showSceneLoadError_ = true;
        }
        if (showSceneLoadError_) ImGui::OpenPopup("Scene Recovery Required");
        if (ImGui::BeginPopupModal("Scene Recovery Required", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("The loaded scene is unsafe to overwrite (failed load, concurrent edit, or uncertain commit).");
            ImGui::TextWrapped("Your in-memory scene is retained. Normal Save to main.scene remains blocked.");
            ImGui::TextWrapped("%s", commands_.sceneLoadFailure().c_str());
            ImGui::Separator();
            ImGui::InputText("Save As scene name", recoveryCopyName_.data(), recoveryCopyName_.size());
            if (ImGui::Button("Save my working copy")) {
                const std::string name(recoveryCopyName_.data());
                const auto candidate = projectRoot_ / "scenes" / (name + ".scene");
                std::error_code existsError;
                const bool alreadyExists = std::filesystem::exists(candidate, existsError);
                const bool legal = !name.empty() && name.size() <= 64 &&
                    std::all_of(name.begin(), name.end(), [](unsigned char c) {
                        return std::isalnum(c) || c == '_' || c == '-';
                    });
                if (!legal || existsError || alreadyExists) {
                    commands_.log(LogLevel::Error, "[RECOVERY] Choose a new simple scene name; existing files are not replaced.");
                } else {
                    recoveryCopySaved_ = commands_.execute("save " + name);
                }
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!recoveryCopySaved_);
            if (ImGui::Button("Reload external scene")) {
                if (commands_.execute("load")) {
                    showSceneLoadError_ = false;
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::EndDisabled();
            if (!recoveryCopySaved_) ImGui::TextDisabled("Save a working copy before reloading the external scene.");
            ImGui::Separator();
            if (ImGui::Button("Dismiss (Keep Protected)")) {
                showSceneLoadError_ = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        drawExitDialog();

        ImGui::Render();
        int displayWidth = 0, displayHeight = 0;
        glfwGetFramebufferSize(window_, &displayWidth, &displayHeight);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, displayWidth, displayHeight);
        glClearColor(0.065f, 0.075f, 0.100f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window_);
    }
}

void EditorApp::drawMenu() {
    if (!ImGui::BeginMainMenuBar()) return;
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Open square.txt")) requestOpenTextFile(projectRoot_ / "commands" / "square.txt");
        if (ImGui::MenuItem("Save Scene", "Ctrl+S", false, !runtime_.isPlaying())) {
            commitPendingInspectorEdit(); commitPendingLightScalarEdit(); commands_.execute("save");
        }
        if (ImGui::MenuItem("Load Scene", nullptr, false, !runtime_.isPlaying())) {
            commitPendingInspectorEdit(); commitPendingLightScalarEdit(); commands_.execute("load");
        }
        if (ImGui::MenuItem("Exit")) {
            commitPendingInspectorEdit(); commitPendingLightScalarEdit(); exitRequested_ = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Scene")) {
        ImGui::BeginDisabled(runtime_.isPlaying());
        if (ImGui::MenuItem("Add Cube")) commands_.execute("add cube");
        if (ImGui::MenuItem("Add Sphere")) commands_.execute("add sphere");
        if (ImGui::MenuItem("Add Plane")) commands_.execute("add plane");
        ImGui::SeparatorText("3D Primitives");
        for (const char* type : {"cylinder", "cone", "capsule", "torus", "pyramid", "quad"}) {
            if (ImGui::MenuItem(type)) commands_.execute(std::string("add ") + type);
        }
        if (ImGui::MenuItem("Add Light")) commands_.execute("add light");
        ImGui::Separator();
        if (ImGui::MenuItem("Copy Selected")) commands_.copySelected();
        if (ImGui::MenuItem("Paste Object")) commands_.pasteClipboard();
        if (ImGui::MenuItem("Duplicate Selected")) commands_.execute("duplicate");
        if (ImGui::MenuItem("Focus Selected (F)")) {
            if (const auto* o = scene_.selected()) renderer_->focusOn(o->position);
        }
        if (ImGui::MenuItem("Undo")) commands_.execute("undo");
        if (ImGui::MenuItem("Redo")) commands_.execute("redo");
        if (ImGui::MenuItem("Clear Scene")) commands_.execute("clear");
        ImGui::EndDisabled();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Run")) {
        if (ImGui::MenuItem("Play", "F5", false, !runtime_.isPlaying())) startPlay(preferredRunMode_);
        if (ImGui::MenuItem("Test Debug", nullptr, false, !runtime_.isPlaying())) startPlay(RuntimeSession::Mode::Debug);
        if (ImGui::MenuItem("Test Release", nullptr, false, !runtime_.isPlaying())) startPlay(RuntimeSession::Mode::Release);
        if (ImGui::MenuItem("Pause / Resume", nullptr, false, runtime_.isPlaying())) runtime_.setPaused(!runtime_.isPaused());
        if (ImGui::MenuItem("Stop", "Shift+F5", false, runtime_.isPlaying())) stopPlay();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Version Control")) {
        if (ImGui::MenuItem("Initialize Git", nullptr, false, !runtime_.isPlaying())) commands_.execute("vc init");
        if (ImGui::MenuItem("Status")) commands_.execute("vc status");
        if (ImGui::MenuItem("History")) commands_.execute("vc log");
        if (ImGui::MenuItem("Branches")) commands_.execute("vc branches");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (ImGui::MenuItem("Reset Layout")) resetDockLayout_ = true;
        if (ImGui::MenuItem("Reset Camera")) renderer_->resetCamera();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        if (ImGui::MenuItem("Terminal Commands")) commands_.execute("help");
        ImGui::EndMenu();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("  GameEngine  /  OpenGL 3.3");
    ImGui::EndMainMenuBar();
}

void EditorApp::commitPendingInspectorEdit() {
    if (!inspectorEditId_) return;
    if (auto* object = scene_.findId(inspectorEditId_)) {
        Vec3* member = nullptr;
        if (inspectorEditAction_ == "move") member = &object->position;
        else if (inspectorEditAction_ == "rotate") member = &object->rotation;
        else if (inspectorEditAction_ == "scale") member = &object->scale;
        else if (inspectorEditAction_ == "color") member = &object->color;
        if (member) {
            const Vec3 finished = *member;
            if (finished.x != inspectorEditBefore_.x || finished.y != inspectorEditBefore_.y || finished.z != inspectorEditBefore_.z) {
                *member = inspectorEditBefore_;
                commands_.execute(vecCommand(inspectorEditAction_.c_str(), object->name, finished));
            }
        }
    }
    inspectorEditId_ = 0;
    inspectorEditAction_.clear();
}

void EditorApp::startPlay(RuntimeSession::Mode mode) {
    if (runtime_.isPlaying() || mode == RuntimeSession::Mode::Edit) return;
    commitPendingInspectorEdit();
    commitPendingLightScalarEdit();
    if (!runtime_.start(scene_, mode)) return;
    preferredRunMode_ = mode;
    commands_.setRuntimeReadOnly(true);
    keyboardObjectMode_ = true;
    focusViewportNextFrame_ = true;
    inspectorEditId_ = 0;
    commands_.log(LogLevel::Info, mode == RuntimeSession::Mode::Debug
        ? "[RUN] Debug Test started. Diagnostics enabled; scene changes are temporary."
        : "[RUN] Release Test started. Minimal diagnostics; scene changes are temporary.");
    commands_.log(LogLevel::Info, "[TIP] Viewport: WASD / Arrows move selected object, Q/E vertical, Shift faster. Stop restores scene.");
}

void EditorApp::commitPendingLightScalarEdit() {
    if (!scalarEditId_) return;
    if (auto* object = scene_.findId(scalarEditId_)) {
        float* field = scalarEditField_ == "intensity" ? &object->intensity :
                       scalarEditField_ == "range" ? &object->range : nullptr;
        if (field && *field != scalarEditBefore_) {
            const float finished = *field;
            *field = scalarEditBefore_;
            commands_.execute(CommandFormatting::lightScalar(object->name, scalarEditField_, finished));
        }
    }
    scalarEditId_ = 0;
    scalarEditField_.clear();
}

void EditorApp::editLightScalar(const char* label, const char* field, SceneObject& object,
                                float SceneObject::*member, float minimum, float maximum) {
    float current = object.*member;
    const bool changed = ImGui::SliderFloat(label, &current, minimum, maximum, "%.2f");
    if (ImGui::IsItemActivated()) {
        commitPendingInspectorEdit();
        commitPendingLightScalarEdit();
        scalarEditId_ = object.id;
        scalarEditField_ = field;
        scalarEditBefore_ = object.*member;
    }
    if (changed) object.*member = current; // Live preview, not a command per frame.
    if (ImGui::IsItemDeactivatedAfterEdit() && scalarEditId_ == object.id && scalarEditField_ == field)
        commitPendingLightScalarEdit();
}

void EditorApp::stopPlay() {
    if (!runtime_.stop(scene_)) return;
    commands_.setRuntimeReadOnly(false);
    keyboardObjectMode_ = scene_.selected() != nullptr;
    inspectorEditId_ = 0;
    focusViewportNextFrame_ = true;
    commands_.log(LogLevel::Success, "[STOP] Test ended. Scene restored to its pre-Play state.");
}

void EditorApp::drawPlayToolbar() {
    const bool playing = runtime_.isPlaying();
    ImGui::BeginDisabled(playing);
    if (ImGui::Button("Play  [F5]")) startPlay(preferredRunMode_);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!playing);
    if (ImGui::Button("Stop  [Shift+F5]")) stopPlay();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(playing);
    if (ImGui::Button("Debug Test")) startPlay(RuntimeSession::Mode::Debug);
    ImGui::SameLine();
    if (ImGui::Button("Release Test")) startPlay(RuntimeSession::Mode::Release);
    ImGui::EndDisabled();
    if (playing) {
        ImGui::SameLine();
        if (ImGui::SmallButton(runtime_.isPaused() ? "Resume" : "Pause"))
            runtime_.setPaused(!runtime_.isPaused());
        if (runtime_.isPaused()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Step")) runtime_.requestSingleStep();
        }
        ImGui::SameLine();
        const auto* modeName = runtime_.mode() == RuntimeSession::Mode::Debug ? "DEBUG" : "RELEASE";
        ImGui::TextColored(ImVec4(0.41f, 0.92f, 0.54f, 1.0f), "PLAY %s%s", modeName, runtime_.isPaused() ? " (PAUSED)" : "");
    } else {
        ImGui::SameLine();
        ImGui::TextDisabled("Next: %s", preferredRunMode_ == RuntimeSession::Mode::Debug ? "Debug" : "Release");
    }
}

void EditorApp::drawDockspace() {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImGuiID dockspace = ImHashStr("GameEngineMainDockspace");
    if (!resetDockLayout_) {
        ImGui::DockSpaceOverViewport(dockspace, viewport);
        return;
    }
    resetDockLayout_ = false;

    ImGui::DockBuilderRemoveNode(dockspace);
    ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace, viewport->Size);

    ImGuiID main = dockspace;
    ImGuiID left = ImGui::DockBuilderSplitNode(main, ImGuiDir_Left, 0.225f, nullptr, &main);
    ImGuiID right = ImGui::DockBuilderSplitNode(main, ImGuiDir_Right, 0.225f, nullptr, &main);
    ImGuiID bottom = ImGui::DockBuilderSplitNode(main, ImGuiDir_Down, 0.33f, nullptr, &main);
    ImGuiID versionSide = ImGui::DockBuilderSplitNode(bottom, ImGuiDir_Right, 0.37f, nullptr, &bottom);
    ImGuiID leftBottom = ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, 0.38f, nullptr, &left);

    ImGui::DockBuilderDockWindow("Explorer", left);
    ImGui::DockBuilderDockWindow("Hierarchy", leftBottom);
    ImGui::DockBuilderDockWindow("Viewport", main);
    ImGui::DockBuilderDockWindow("Inspector", right);
    ImGui::DockBuilderDockWindow("Terminal", bottom);
    ImGui::DockBuilderDockWindow("Version Control", versionSide);
    ImGui::DockBuilderFinish(dockspace);
    ImGui::DockSpaceOverViewport(dockspace, viewport);
}

void EditorApp::requestOpenTextFile(const std::filesystem::path& file) {
    // Even a re-click on the SAME file must not silently discard unsaved edits.
    if (TextEditorSafety::requiresConfirmation(editorBufferDirty_)) {
        pendingOpenFile_ = file;
        editorOpen_ = true;
        return;
    }
    openTextFile(file);
}

void EditorApp::drawPendingFileSwitchDialog() {
    if (pendingOpenFile_.empty()) return;
    ImGui::OpenPopup("Unsaved Text Changes");
    if (!ImGui::BeginPopupModal("Unsaved Text Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextWrapped("Current text editor has unsaved changes. What should happen before opening %s?",
                       pendingOpenFile_.filename().string().c_str());
    if (ImGui::Button("Save and Open")) {
        if (saveOpenTextFile()) {
            const auto next = std::move(pendingOpenFile_);
            pendingOpenFile_.clear();
            openTextFile(next);
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Discard and Open")) {
        const auto next = std::move(pendingOpenFile_);
        pendingOpenFile_.clear();
        editorBufferDirty_ = false;
        openTextFile(next);
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        pendingOpenFile_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EditorApp::openTextFile(const std::filesystem::path& file) {
    // Internal reload may only happen with a clean buffer. User-initiated
    // switches must first pass through requestOpenTextFile().
    if (editorBufferDirty_) return;
    constexpr auto maxEditableBytes = TextEditorSafety::maxEditableBytes;
    std::error_code ec;
    const auto bytes = std::filesystem::file_size(file, ec);
    if (ec) {
        editorMessage_ = "Cannot inspect file size: " + ec.message();
        commands_.log(LogLevel::Error, editorMessage_);
        return;
    }
    const auto timestamp = std::filesystem::last_write_time(file, ec);
    if (ec) {
        editorMessage_ = "Cannot inspect modification time: " + ec.message();
        commands_.log(LogLevel::Error, editorMessage_);
        return;
    }
    if (TextEditorSafety::exceedsEditableLimit(bytes)) {
        openedFile_ = file;
        openedFileWriteTime_ = timestamp;
        editorBufferDirty_ = false;
        editorFileTooLarge_ = true;
        editorOpen_ = true;
        editorBuffer_.assign(16384, '\0');
        editorMessage_ = "File exceeds 8 MiB: preview unavailable (read-only).";
        commands_.log(LogLevel::Warning, editorMessage_);
        return; // No full-file allocation or read was attempted.
    }
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        editorMessage_ = "Cannot open: " + file.filename().string();
        commands_.log(LogLevel::Error, editorMessage_);
        return;
    }
    std::string content;
    content.reserve(static_cast<std::size_t>(bytes));
    std::array<char, 65536> block{};
    while (stream) {
        stream.read(block.data(), static_cast<std::streamsize>(block.size()));
        const auto read = stream.gcount();
        if (read > 0) {
            if (content.size() + static_cast<std::size_t>(read) > maxEditableBytes) {
                editorMessage_ = "File grew beyond 8 MiB while reading. Open cancelled.";
                commands_.log(LogLevel::Error, editorMessage_);
                return;
            }
            content.append(block.data(), static_cast<std::size_t>(read));
        }
    }
    if (stream.bad()) {
        editorMessage_ = "Error reading file. Previous buffer retained.";
        commands_.log(LogLevel::Error, editorMessage_);
        return;
    }
    std::vector<char> newBuffer(std::max<std::size_t>(16384, content.size() + 1 + 65536), '\0');
    std::memcpy(newBuffer.data(), content.data(), content.size());
    editorBuffer_ = std::move(newBuffer);
    openedFile_ = file;
    openedFileWriteTime_ = timestamp;
    editorBufferDirty_ = false;
    editorOpen_ = true;
    editorFileTooLarge_ = false;
    editorMessage_.clear();
}

void EditorApp::drawExplorer() {
    ImGui::Begin("Explorer");
    ImGui::TextDisabled("GAME PROJECT");
    ImGui::Separator();

    if (ImGui::TreeNodeEx("commands", ImGuiTreeNodeFlags_DefaultOpen)) {
        // Refresh the directory once per second, not on every render frame.
        if (glfwGetTime() >= nextExplorerRefresh_) {
            nextExplorerRefresh_ = glfwGetTime() + 1.0;
            const auto folder = projectRoot_ / "commands";
            std::vector<std::filesystem::path> scripts;
            std::error_code ec;
            std::filesystem::directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied, ec);
            const std::filesystem::directory_iterator end;
            while (!ec && it != end) {
                std::error_code fileEc;
                if (it->is_regular_file(fileEc) && !fileEc && it->path().extension() == ".txt")
                    scripts.push_back(it->path());
                it.increment(ec);
            }
            if (ec) commands_.log(LogLevel::Warning, "Cannot scan commands: " + ec.message());
            else {
                std::sort(scripts.begin(), scripts.end());
                scriptsCache_ = std::move(scripts);
            }
        }
        for (const auto& script : scriptsCache_) {
            if (ImGui::Selectable(script.filename().string().c_str(), editorOpen_ && openedFile_ == script)) {
                requestOpenTextFile(script);
            }
        }
        ImGui::TreePop();
    }
    if (ImGui::TreeNodeEx("scenes", ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto sceneFile = projectRoot_ / "scenes" / "main.scene";
        if (ImGui::Selectable("main.scene", editorOpen_ && openedFile_ == sceneFile)) requestOpenTextFile(sceneFile);
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("shaders")) {
        ImGui::TextDisabled("Shaders embedded in Renderer.cpp");
        ImGui::TreePop();
    }
    ImGui::BulletText("src/");
    ImGui::BulletText("include/");
    ImGui::End();
}

void EditorApp::drawHierarchy() {
    ImGui::Begin("Hierarchy");
    bool openRenamePopup = false;
    if (ImGui::TreeNodeEx("Scene (main.scene)", ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto& objects = std::as_const(scene_).objects();
        if (objects.empty()) ImGui::TextDisabled("(No objects. Try: add cube)");
        // Only build widgets for visible rows; stable ID is independent of
        // renames. A stack buffer avoids allocating thousands of labels/frame.
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(objects.size()));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto& object = objects[static_cast<std::size_t>(i)];
                char label[320];
                std::snprintf(label, sizeof(label), "[%s] %s", object.type.c_str(), object.name.c_str());
                ImGui::PushID(i);
                if (ImGui::Selectable(label, scene_.selectedIndex() == i)) activateSelection(object.id);
                if (!runtime_.isPlaying() && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    renamingId_ = object.id;
                    renameInput_.fill('\0');
                    std::snprintf(renameInput_.data(), renameInput_.size(), "%s", object.name.c_str());
                    focusViewportNextFrame_ = false;
                    openRenamePopup = true;
                }
                ImGui::PopID();
            }
        }
        ImGui::TreePop();
    }
    if (openRenamePopup) ImGui::OpenPopup("Rename Object");
    if (ImGui::BeginPopupModal("Rename Object", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Name", renameInput_.data(), renameInput_.size());
        if (ImGui::Button("Rename") && !runtime_.isPlaying()) {
            if (const auto* object = std::as_const(scene_).findId(renamingId_))
                commands_.execute("rename " + quoteName(object->name) + " " + quoteName(renameInput_.data()));
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::End();
}

void EditorApp::drawViewport() {
    if (focusViewportNextFrame_) {
        ImGui::SetNextWindowFocus();
        focusViewportNextFrame_ = false;
    }
    ImGui::Begin("Viewport", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    drawPlayToolbar();
    ImGui::Separator();
    ImGui::TextDisabled("SCENE | Select: LMB | Orbit: RMB drag | Pan: MMB drag | Fly: RMB+WASDQE | Zoom: Wheel");
    ImGui::SameLine();
    ImGui::TextDisabled("Objects: %zu | Draw calls: %zu | FPS: %.0f",
        std::as_const(scene_).objects().size(),
        static_cast<std::size_t>(2 + std::count_if(std::as_const(scene_).objects().begin(), std::as_const(scene_).objects().end(),
            [](const SceneObject& o){ return o.visible; })) + (std::as_const(scene_).selected() ? 1u : 0u),
        ImGui::GetIO().Framerate);
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.30f, 0.65f, 1.0f, 1.0f), "Perspective");
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset Camera")) renderer_->resetCamera();
    ImGui::Separator();

    const ImVec2 available = ImGui::GetContentRegionAvail();
    if (available.x >= 1.0f && available.y >= 1.0f) {
        const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
        const int imageWidth = static_cast<int>(available.x * std::max(scale.x, 1.0f));
        const int imageHeight = static_cast<int>(available.y * std::max(scale.y, 1.0f));
        renderer_->render(scene_, imageWidth, imageHeight);
        ImGui::Image(static_cast<ImTextureID>(renderer_->texture()), available, ImVec2(0, 1), ImVec2(1, 0));
        const bool imageHovered = ImGui::IsItemHovered();
        const ImVec2 imageMax = ImGui::GetItemRectMax();
        const ImVec2 imageMin = ImGui::GetItemRectMin();
        if (runtime_.mode() == RuntimeSession::Mode::Debug) {
            auto* overlay = ImGui::GetWindowDrawList();
            const ImVec2 pos(imageMin.x + 12.0f, imageMin.y + 12.0f);
            overlay->AddRectFilled(pos, ImVec2(pos.x + 250.f, pos.y + 80.f), IM_COL32(9, 17, 27, 215), 4.0f);
            overlay->AddText(ImVec2(pos.x + 8.f, pos.y + 6.f), IM_COL32(111, 237, 157, 255), "DEBUG PLAY MODE");
            char line[160];
            std::snprintf(line, sizeof(line), "Time: %.2f s  Steps: %llu", runtime_.elapsedSeconds(),
                          static_cast<unsigned long long>(runtime_.simulationSteps()));
            overlay->AddText(ImVec2(pos.x + 8.f, pos.y + 24.f), IM_COL32(222, 231, 240, 255), line);
            std::snprintf(line, sizeof(line), "Frames: %llu  FPS: %.0f",
                          static_cast<unsigned long long>(runtime_.simulatedFrames()), ImGui::GetIO().Framerate);
            overlay->AddText(ImVec2(pos.x + 8.f, pos.y + 42.f), IM_COL32(222, 231, 240, 255), line);
            std::snprintf(line, sizeof(line), "Objects: %zu", std::as_const(scene_).objects().size());
            overlay->AddText(ImVec2(pos.x + 8.f, pos.y + 60.f), IM_COL32(222, 231, 240, 255), line);
        }

        // Draw an orientation gizmo as a camera-rotated overlay (doesn't use grid depth).
        if (available.x > 140 && available.y > 130) {
            const ImVec2 center(imageMax.x - 62.0f, imageMax.y - available.y + 55.0f);
            auto* draw = ImGui::GetWindowDrawList();
            draw->AddCircleFilled(center, 43.0f, IM_COL32(17, 23, 34, 210), 24);
            const auto axes = renderer_->orientationAxes();
            std::array<int, 3> order{0, 1, 2};
            std::sort(order.begin(), order.end(), [&](int a, int b) { return axes[a].z < axes[b].z; });
            const ImU32 colors[] = {IM_COL32(239, 83, 78, 255), IM_COL32(96, 220, 118, 255), IM_COL32(73, 158, 255, 255)};
            const char* letters[] = {"X", "Y", "Z"};
            for (int axis : order) {
                const ImVec2 tip(center.x + axes[axis].x * 27.f, center.y + axes[axis].y * 27.f);
                draw->AddLine(center, tip, colors[axis], 2.5f);
                draw->AddCircleFilled(tip, 10.5f, colors[axis]);
                const ImVec2 size = ImGui::CalcTextSize(letters[axis]);
                draw->AddText(ImVec2(tip.x - size.x * 0.5f, tip.y - size.y * 0.5f), IM_COL32(15, 19, 27, 255), letters[axis]);
            }
        }
        handleCameraNavigation(imageHovered, available.y);
        if (imageHovered && cameraGesture_ == CameraGesture::None) {
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                const ImVec2 upperLeft = ImGui::GetItemRectMin();
                const ImVec2 mouse = ImGui::GetMousePos();
                const std::uint64_t hit = renderer_->pick(scene_,
                    (mouse.x - upperLeft.x) * std::max(scale.x, 1.0f),
                    (mouse.y - upperLeft.y) * std::max(scale.y, 1.0f),
                    imageWidth, imageHeight);
                // An empty-world click during Play must not lose the controlled entity.
                if (hit != 0 || !runtime_.isPlaying()) activateSelection(hit);
            }
            renderer_->zoom(ImGui::GetIO().MouseWheel);
        }
        // Ctrl+Z/V/S work even with no selected object (or after Esc).
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            // During navigation WASD controls the camera, not a selected object.
            if (cameraGesture_ == CameraGesture::None) handleViewportShortcuts();
        }
    }
    ImGui::End();
}

void EditorApp::releaseCameraCapture() {
    if (cameraGesture_ == CameraGesture::None) return;
    if (glfwRawMouseMotionSupported() && glfwGetInputMode(window_, GLFW_RAW_MOUSE_MOTION) == GLFW_TRUE)
        glfwSetInputMode(window_, GLFW_RAW_MOUSE_MOTION, GLFW_FALSE);
    // GLFW automatically restores the last visible desktop cursor position
    // when leaving DISABLED mode. Do NOT manually warp it: that can cause a
    // visible jump on Windows/HiDPI and is unnecessary.
    glfwSetInputMode(window_, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    if (imguiContextCreated_) {
        ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
    }
    cameraGesture_ = CameraGesture::None;
}

void EditorApp::handleCameraNavigation(bool imageHovered, float viewportHeight) {
    const bool wantOrbit = glfwGetMouseButton(window_, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
    const bool wantPan = glfwGetMouseButton(window_, GLFW_MOUSE_BUTTON_MIDDLE) == GLFW_PRESS;
    if (cameraGesture_ == CameraGesture::None && imageHovered &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
        // Disabled cursor creates unlimited virtual mouse delta (no window edge clamp).
        // It also hides the pointer while dragging, and we restore its anchor on release.
        glfwGetCursorPos(window_, &cursorAnchorX_, &cursorAnchorY_);
        cursorPreviousX_ = cursorAnchorX_;
        cursorPreviousY_ = cursorAnchorY_;
        grabIconScreenX_ = ImGui::GetMousePos().x;
        grabIconScreenY_ = ImGui::GetMousePos().y;
        // GLFW_CURSOR_HIDDEN is NOT sufficient: it leaves the physical pointer
        // free. DISABLED grabs the cursor and uses virtual motion for camera.
        glfwSetInputMode(window_, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
        if (glfwGetInputMode(window_, GLFW_CURSOR) != GLFW_CURSOR_DISABLED) {
            commands_.log(LogLevel::Error, "[CAMERA] Could not lock the cursor; camera drag cancelled.");
            return;
        }
        cameraGesture_ = wantOrbit ? CameraGesture::Orbit : CameraGesture::Pan;
        // ImGui must not change the OS cursor while GLFW owns capture.
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        if (glfwRawMouseMotionSupported())
            glfwSetInputMode(window_, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
    }
    if (cameraGesture_ != CameraGesture::None) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_None);
        const bool stillPressed = cameraGesture_ == CameraGesture::Orbit ? wantOrbit : wantPan;
        if (!stillPressed || !glfwGetWindowAttrib(window_, GLFW_FOCUSED)) {
            releaseCameraCapture();
            return;
        }
        double x = 0, y = 0;
        glfwGetCursorPos(window_, &x, &y);
        // Guard against huge jumps on focus changes, virtual screen transitions.
        const float dx = static_cast<float>(std::clamp(x - cursorPreviousX_, -150.0, 150.0));
        const float dy = static_cast<float>(std::clamp(y - cursorPreviousY_, -150.0, 150.0));
        cursorPreviousX_ = x;
        cursorPreviousY_ = y;
        if (cameraGesture_ == CameraGesture::Orbit) renderer_->orbit(dx, dy);
        else renderer_->pan(dx, dy, viewportHeight);
        if (cameraGesture_ == CameraGesture::Orbit) {
            const auto key = [this](int code) { return glfwGetKey(window_, code) == GLFW_PRESS; };
            Vec3 direction{};
            if (key(GLFW_KEY_A)) direction.x -= 1.f;
            if (key(GLFW_KEY_D)) direction.x += 1.f;
            if (key(GLFW_KEY_W)) direction.z += 1.f;
            if (key(GLFW_KEY_S)) direction.z -= 1.f;
            if (key(GLFW_KEY_E)) direction.y += 1.f;
            if (key(GLFW_KEY_Q)) direction.y -= 1.f;
            const float speed = key(GLFW_KEY_LEFT_SHIFT) || key(GLFW_KEY_RIGHT_SHIFT) ? 14.f : 5.f;
            renderer_->fly(direction, speed * static_cast<float>(std::clamp(lastFrameDelta_,0.0,0.1)));
        }
        // Draw an anchored grab-hand glyph. The real OS cursor stays grabbed
        // inside the GLFW window; only its virtual delta controls the camera.
        // GLFW restores the original visible pointer position on release.
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 anchor(grabIconScreenX_, grabIconScreenY_);
        draw->AddCircleFilled(anchor, 20.f, IM_COL32(23, 29, 40, 220), 24);
        const ImU32 hand = IM_COL32(240, 198, 124, 255);
        draw->AddRectFilled(ImVec2(anchor.x-7,anchor.y-1),ImVec2(anchor.x+9,anchor.y+11),hand,4.f);
        for (int finger=0;finger<4;++finger) {
            const float x=anchor.x-7.f+static_cast<float>(finger)*4.f;
            draw->AddRectFilled(ImVec2(x,anchor.y-12.f),ImVec2(x+3.5f,anchor.y+3.f),hand,2.f);
        }
        draw->AddLine(ImVec2(anchor.x-10,anchor.y+2),ImVec2(anchor.x-6,anchor.y+9),hand,4.f);
        draw->AddText(ImVec2(anchor.x+25,anchor.y-7),IM_COL32(255,217,130,255),
            cameraGesture_ == CameraGesture::Orbit ? "ORBIT / FLY" : "PAN");
    } else if (imageHovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
}

void EditorApp::drawInspector() {
    ImGui::Begin("Inspector");
    const SceneObject* object = scene_.selected();
    if (!object) {
        ImGui::TextDisabled("Select an object in Hierarchy or click it in the 3D viewport.");
        ImGui::End();
        return;
    }
    const std::string name = object->name;
    if (runtime_.isPlaying()) ImGui::TextDisabled("Runtime inspector (read-only)");
    ImGui::BeginDisabled(runtime_.isPlaying());
    ImGui::Text("%s", name.c_str());
    ImGui::SameLine();
    bool visible = object->visible;
    if (ImGui::Checkbox("Active", &visible))
        commands_.execute("visible " + quoteName(name) + (visible ? " true" : " false"));
    ImGui::Separator();
    if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
        auto& editable = *scene_.findId(object->id);
        editVectorControl("Position", "move", editable, &SceneObject::position, 0.05f, 0.f, 0.f);
        editVectorControl("Rotation", "rotate", editable, &SceneObject::rotation, 1.0f, 0.f, 0.f);
        editVectorControl("Scale", "scale", editable, &SceneObject::scale, 0.02f, 0.01f, 100000.0f);
    }
    if (object->type == "light" && ImGui::CollapsingHeader("Light Component", ImGuiTreeNodeFlags_DefaultOpen)) {
        int kind = object->lightKind == "directional" ? 1 : 0;
        if (ImGui::Combo("Light Kind", &kind, "Point\0Directional\0"))
            commands_.execute("light " + quoteName(name) + " kind " + (kind ? "directional" : "point"));
        auto& editableLight = *scene_.findId(object->id);
        editLightScalar("Intensity", "intensity", editableLight, &SceneObject::intensity, 0.0f, 20.0f);
        if (kind == 0) {
            editLightScalar("Range", "range", editableLight, &SceneObject::range, 0.1f, 1000.0f);
        }
        auto& editable = *scene_.findId(object->id);
        editVectorControl("Light Color", "color", editable, &SceneObject::color, 0.f, 0.f, 1.f, true);
        ImGui::TextDisabled("Up to 8 visible lights affect the viewport.");
    }
    if (object->type != "light" && ImGui::CollapsingHeader("Mesh Renderer", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextDisabled("Mesh: %s", object->type.c_str());
        auto& editable = *scene_.findId(object->id);
        editVectorControl("Color", "color", editable, &SceneObject::color, 0.f, 0.f, 1.f, true);
    }
    ImGui::Spacing();
    if (ImGui::Button("Duplicate")) commands_.execute("duplicate " + quoteName(name));
    ImGui::SameLine();
    if (ImGui::Button("Delete Object")) commands_.execute("delete " + quoteName(name));
    ImGui::EndDisabled();
    if (!ImGui::IsAnyItemActive()) {
        commitPendingInspectorEdit();
        commitPendingLightScalarEdit();
    }
    ImGui::End();
}

void EditorApp::drawVersionControl() {
    // Poll completed reads without blocking the frame. The worker owns its own
    // VersionControl instance and never touches ImGui/Scene/editor objects.
    if (gitReadTask_.valid() &&
        gitReadTask_.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
        try {
            auto result = gitReadTask_.get();
            gitPanelOutput_ = result.first ? result.second : "[GIT ERROR] " + result.second;
        } catch (const std::exception& e) {
            gitPanelOutput_ = std::string("[GIT ERROR] ") + e.what();
        }
    }
    auto requestRead = [this](int action) {
        if (gitReadTask_.valid()) return;
        gitPanelOutput_ = "[GIT] Reading...";
        const auto root = projectRoot_;
        gitReadTask_ = std::async(std::launch::async, [root, action]() {
            VersionControl vc(root);
            std::string output;
            bool success = action == 0 ? vc.status(output) :
                           action == 1 ? vc.history(output) : vc.branches(output);
            return std::make_pair(success, output);
        });
    };
    ImGui::Begin("Version Control");
    ImGui::TextUnformatted("GIT  |  LOCAL SNAPSHOTS + TEAM BRANCHES");
    ImGui::TextDisabled("Git stores project files, not individual keystrokes. Ctrl+Z remains local undo.");
    ImGui::Separator();
    const bool playing = runtime_.isPlaying();
    ImGui::BeginDisabled(playing);
    if (ImGui::Button("Initialize Git")) commands_.execute("vc init");
    ImGui::EndDisabled();
    ImGui::SameLine();
    // Read-only queries are safe during Play and no longer freeze the viewport.
    ImGui::BeginDisabled(gitReadTask_.valid());
    if (ImGui::Button("Refresh Status")) requestRead(0);
    ImGui::SameLine();
    if (ImGui::Button("History")) requestRead(1);
    ImGui::SameLine();
    if (ImGui::Button("Branches")) requestRead(2);
    ImGui::EndDisabled();
    ImGui::BeginDisabled(playing);
    ImGui::TextUnformatted("Snapshot description:");
    ImGui::SetNextItemWidth(370.0f);
    ImGui::InputText("##gitmessage", gitMessage_.data(), gitMessage_.size());
    ImGui::SameLine();
    if (ImGui::Button("Save Scene + Snapshot")) {
        if (editorBufferDirty_) commands_.log(LogLevel::Error,
            "[GIT] Save or Revert the open text editor buffer before snapshot.");
        else if (commands_.execute("save") && commands_.execute("vc snapshot " + quoteName(gitMessage_.data()))) {
            gitMessage_.fill('\0');
            commands_.versionControl().history(gitPanelOutput_);
        }
    }
    ImGui::InputTextWithHint("##revision", "Commit hash (from History)", gitRevision_.data(), gitRevision_.size());
    ImGui::SameLine();
    if (ImGui::Button("Restore Scene from Commit")) ImGui::OpenPopup("Restore Historical Scene?");
    if (ImGui::BeginPopupModal("Restore Historical Scene?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("Restore ONLY main.scene into the editor from this commit?\n"
                           "Current unsaved scene changes must be saved first.\n"
                           "The Git commit history will not be changed.");
        if (ImGui::Button("Confirm Restore")) {
            if (editorBufferDirty_) commands_.log(LogLevel::Error, "[GIT] Save text edits first.");
            else commands_.execute("vc restore " + std::string(gitRevision_.data()));
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::EndDisabled();
    ImGui::Separator();
    ImGui::TextDisabled("Teams: configure Git remote via VS Code / Git CLI, then push/pull.");
    ImGui::TextDisabled("Terminal: vc branch feature/name | vc switch feature/name | vc log");
    ImGui::BeginChild("##gitoutput", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::TextUnformatted(gitPanelOutput_.c_str());
    ImGui::EndChild();
    ImGui::End();
}

void EditorApp::drawTerminal() {
    ImGui::Begin("Terminal");
    if (ImGui::SmallButton("Clear Output")) commands_.execute("cls");
    ImGui::SameLine();
    ImGui::TextDisabled("Up/Down: history | Tab: complete | help: commands | undo/redo");
    ImGui::Separator();

    const float commandHeight = ImGui::GetFrameHeightWithSpacing() + 8.0f;
    ImGui::BeginChild("Log", ImVec2(0, -commandHeight), false, ImGuiWindowFlags_HorizontalScrollbar);
    const auto& logs = commands_.lines();
    for (const auto& line : logs) {
        ImVec4 color = ImVec4(0.85f, 0.88f, 0.94f, 1.0f);
        if (line.level == LogLevel::Success) color = ImVec4(0.40f, 0.92f, 0.56f, 1.0f);
        if (line.level == LogLevel::Error) color = ImVec4(1.00f, 0.46f, 0.43f, 1.0f);
        if (line.level == LogLevel::Warning) color = ImVec4(1.00f, 0.82f, 0.38f, 1.0f);
        ImGui::TextColored(color, "%s", line.message.c_str());
    }
    if (lastLogCount_ != logs.size()) {
        ImGui::SetScrollHereY(1.0f);
        lastLogCount_ = logs.size();
    }
    ImGui::EndChild();
    ImGui::TextUnformatted("GameEngine >");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    const auto flags = ImGuiInputTextFlags_EnterReturnsTrue |
        ImGuiInputTextFlags_CallbackHistory | ImGuiInputTextFlags_CallbackCompletion;
    if (ImGui::InputText("##terminal", commandInput_.data(), commandInput_.size(), flags,
                         &EditorApp::terminalCallback, this)) {
        const std::string entered = commandInput_.data();
        if (!entered.empty()) {
            commandHistory_.push_back(entered);
            if (commandHistory_.size() > 100) commandHistory_.erase(commandHistory_.begin());
            std::istringstream stream(entered);
            std::string verb, subverb;
            stream >> verb >> subverb;
            std::transform(verb.begin(), verb.end(), verb.begin(), [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
            std::transform(subverb.begin(), subverb.end(), subverb.begin(), [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
            const bool blocksDirtyBuffer = verb == "vc" &&
                (subverb == "snapshot" || subverb == "switch" || subverb == "branch-from");
            bool ok = false;
            if (editorBufferDirty_ && blocksDirtyBuffer) {
                commands_.log(LogLevel::Error, "[GIT] Save or Revert your pending text edits first.");
            } else ok = commands_.execute(entered);
            if (ok && verb == "select" && scene_.selected()) {
                keyboardObjectMode_ = true;
                focusViewportNextFrame_ = true;
                ImGui::ClearActiveID(); // Return focus to the 3D viewport after typing 'select'.
            } else if (ok && verb == "select") {
                keyboardObjectMode_ = false;
            }
        }
        historyIndex_ = -1;
        historyDraft_.clear();
        commandInput_.fill('\0');
        if (!focusViewportNextFrame_) ImGui::SetKeyboardFocusHere(-1);
    }
    ImGui::End();
}

bool EditorApp::saveOpenTextFile() {
    if (editorFileTooLarge_) {
        editorMessage_ = "Oversized text file cannot be edited or saved here.";
        return false;
    }
    if (openedFile_.extension() != ".txt") {
        editorMessage_ = ".scene files are read-only here. Use terminal save/load.";
        return false;
    }
    std::error_code ec;
    const auto onDiskTime = std::filesystem::last_write_time(openedFile_, ec);
    if (ec || onDiskTime != openedFileWriteTime_) {
        editorMessage_ = "File changed externally. Reopen/reconcile it before saving.";
        commands_.log(LogLevel::Error, editorMessage_);
        return false;
    }
    std::string error;
    if (!writeTextAtomically(openedFile_, editorBuffer_.data(), error)) {
        editorMessage_ = error;
        commands_.log(LogLevel::Error, error);
        return false;
    }
    openedFileWriteTime_ = std::filesystem::last_write_time(openedFile_, ec);
    editorBufferDirty_ = false;
    editorMessage_ = "Saved. Run 'add " + openedFile_.stem().string() + "' to create an object.";
    commands_.log(LogLevel::Success, "Saved: " + openedFile_.filename().string());
    return true;
}

void EditorApp::drawExitDialog() {
    if (!exitRequested_) return;
    if (runtime_.isPlaying()) stopPlay();
    if (!commands_.sceneDirty() && !editorBufferDirty_) {
        finished_ = true;
        return;
    }
    ImGui::OpenPopup("Unsaved Changes");
    if (ImGui::BeginPopupModal("Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("You have unsaved scene or text changes. Save before exiting?");
        if (ImGui::Button("Save & Exit")) {
            const bool textOk = !editorBufferDirty_ || saveOpenTextFile();
            const bool sceneOk = !commands_.sceneDirty() || commands_.execute("save");
            if (textOk && sceneOk) { finished_ = true; exitRequested_ = false; ImGui::CloseCurrentPopup(); }
        }
        ImGui::SameLine();
        if (ImGui::Button("Discard & Exit")) {
            finished_ = true;
            exitRequested_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            commands_.cancelCloseRequest();
            exitRequested_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void EditorApp::drawTextEditor() {
    if (!editorOpen_) return;
    if (!editorBufferDirty_) {
        std::error_code ec;
        const auto timestamp = std::filesystem::last_write_time(openedFile_, ec);
        if (!ec && timestamp != openedFileWriteTime_) openTextFile(openedFile_);
    }
    ImGui::SetNextWindowSize(ImVec2(620, 450), ImGuiCond_FirstUseEver);
    const std::string title = "Text Editor - " + openedFile_.filename().string();
    if (ImGui::Begin(title.c_str(), &editorOpen_)) {
        ImGui::TextDisabled("%s", openedFile_.string().c_str());
        ImGui::SameLine();
        const bool isScene = openedFile_.extension() == ".scene";
        ImGui::BeginDisabled(runtime_.isPlaying() || isScene || editorFileTooLarge_);
        if (ImGui::Button("Save")) saveOpenTextFile();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Revert from Disk")) {
            editorBufferDirty_ = false;
            openTextFile(openedFile_);
        }
        if (isScene) ImGui::TextDisabled("Read-only scene preview. Use save/load in Terminal.");
        if (editorBufferDirty_) ImGui::TextColored(ImVec4(1.f, .75f, .3f, 1.f), "Unsaved text changes");
        if (!editorMessage_.empty()) ImGui::TextWrapped("%s", editorMessage_.c_str());
        ImGui::Separator();
        const auto flags = ImGuiInputTextFlags_AllowTabInput |
            ((runtime_.isPlaying() || isScene || editorFileTooLarge_) ? ImGuiInputTextFlags_ReadOnly : 0);
        if (ImGui::InputTextMultiline("##textfile", editorBuffer_.data(), editorBuffer_.size(),
            ImVec2(-FLT_MIN, -FLT_MIN), flags)) editorBufferDirty_ = true;
    }
    ImGui::End();
    if (!editorOpen_ && editorBufferDirty_) {
        editorOpen_ = true;
        commands_.log(LogLevel::Warning, "Save or Revert text edits before closing the editor.");
    }
}

void EditorApp::drawStatusBar() {
    const float height = 24.0f;
    const auto flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                       ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.105f, 0.305f, 0.545f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 3));
    // A viewport sidebar reduces WorkSize. A floating window here would overlap
    // the bottom of docked panels and make their final controls inaccessible.
    if (ImGui::BeginViewportSideBar("##StatusBar", ImGui::GetMainViewport(), ImGuiDir_Down, height, flags)) {
        ImGui::Text("GameEngine | C++17 / OpenGL 3.3");
        ImGui::SameLine();
        ImGui::Text("    Objects: %zu%s", std::as_const(scene_).objects().size(),
            commands_.sceneLoadBlocked() ? "  ! SCENE LOAD ERROR / MAIN SAVE BLOCKED" :
            (commands_.sceneDirty() ? "  * UNSAVED" : ""));
        ImGui::SameLine();
        ImGui::Text("    FPS: %.0f", ImGui::GetIO().Framerate);
        ImGui::SameLine();
        ImGui::Text("    Mode: %s", !runtime_.isPlaying() ? "EDIT" :
            (runtime_.mode() == RuntimeSession::Mode::Debug ? "PLAY DEBUG" : "PLAY RELEASE"));
        ImGui::SameLine();
        const auto* selected = scene_.selected();
        ImGui::Text("    Selected: %s", selected ? selected->name.c_str() : "None");
        ImGui::SameLine();
        ImGui::Text("    Keyboard: %s", keyboardObjectMode_ ? "viewport (when focused)" : "editor");
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void EditorApp::activateSelection(std::uint64_t id) {
    // Changing selection must not discard a live Inspector preview.
    commitPendingInspectorEdit();
    commitPendingLightScalarEdit();
    const auto* before = std::as_const(scene_).selected();
    if ((before ? before->id : 0) == id) return; // No repeated TIP spam.
    if (!commands_.selectObject(id)) return;
    keyboardObjectMode_ = scene_.selected() != nullptr;
    focusViewportNextFrame_ = true;
    commandInput_.fill('\0'); // Selection displays fresh, context-specific help.
}

void EditorApp::handlePlayMovement() {
    if (runtime_.stepsThisFrame() == 0) return;
    const auto held = [](ImGuiKey key) { return ImGui::IsKeyDown(key); };
    Vec3 movement{};
    if (held(ImGuiKey_A) || held(ImGuiKey_LeftArrow)) movement.x -= 1.0f;
    if (held(ImGuiKey_D) || held(ImGuiKey_RightArrow)) movement.x += 1.0f;
    if (held(ImGuiKey_W) || held(ImGuiKey_UpArrow)) movement.z -= 1.0f;
    if (held(ImGuiKey_S) || held(ImGuiKey_DownArrow)) movement.z += 1.0f;
    if (held(ImGuiKey_E) || held(ImGuiKey_PageUp)) movement.y += 1.0f;
    if (held(ImGuiKey_Q) || held(ImGuiKey_PageDown)) movement.y -= 1.0f;
    const float length = std::sqrt(movement.x * movement.x + movement.y * movement.y + movement.z * movement.z);
    if (length <= 0.0f) return;
    const float speed = ImGui::GetIO().KeyShift ? 9.0f : 3.0f;
    // Input is sampled once per render frame and applied for the exact number
    // of fixed updates accumulated by RuntimeSession this frame.
    const float simulationDelta = static_cast<float>(
        runtime_.fixedStepSeconds() * static_cast<double>(runtime_.stepsThisFrame()));
    const float distance = speed * simulationDelta / length;
    runtime_.moveSelected(scene_, {movement.x * distance, movement.y * distance, movement.z * distance});
}

void EditorApp::handleViewportShortcuts() {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || ImGui::IsAnyItemActive() || io.KeySuper) return;
    if (io.KeyAlt && !io.KeyCtrl) {
        Vec3 direction{};
        if (ImGui::IsKeyDown(ImGuiKey_A)) direction.x -= 1.f;
        if (ImGui::IsKeyDown(ImGuiKey_D)) direction.x += 1.f;
        if (ImGui::IsKeyDown(ImGuiKey_W)) direction.z += 1.f;
        if (ImGui::IsKeyDown(ImGuiKey_S)) direction.z -= 1.f;
        if (ImGui::IsKeyDown(ImGuiKey_Q)) direction.y -= 1.f;
        if (ImGui::IsKeyDown(ImGuiKey_E)) direction.y += 1.f;
        renderer_->fly(direction, 5.f * static_cast<float>(std::clamp(lastFrameDelta_,0.0,0.1)));
        return;
    }
    if (io.KeyAlt) return;
    if (runtime_.isPlaying()) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { stopPlay(); return; }
        if (ImGui::IsKeyPressed(ImGuiKey_F, false) && scene_.selected())
            renderer_->focusOn(scene_.selected()->position);
        if (!io.KeyCtrl && !io.KeyAlt && !io.KeySuper) handlePlayMovement();
        return; // Editor shortcuts must never modify the original scene while running.
    }
    const bool ctrl = io.KeyCtrl;
    const bool shift = io.KeyShift;
    const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, false); };
    if (ctrl) {
        if (pressed(ImGuiKey_C)) commands_.copySelected();
        else if (pressed(ImGuiKey_V)) commands_.pasteClipboard();
        else if (pressed(ImGuiKey_D)) commands_.execute("duplicate");
        else if (pressed(ImGuiKey_Z)) commands_.execute(shift ? "redo" : "undo");
        else if (pressed(ImGuiKey_Y)) commands_.execute("redo");
        else if (pressed(ImGuiKey_S)) commands_.execute("save");
        return; // Ctrl+arrow should remain available for future camera/navigation actions.
    }
    if (pressed(ImGuiKey_Escape)) {
        activateSelection(0);
        return;
    }
    if (!scene_.selected()) return;
    if (pressed(ImGuiKey_Delete)) { commands_.execute("delete"); return; }
    if (pressed(ImGuiKey_F)) {
        renderer_->focusOn(scene_.selected()->position);
        return;
    }
    const float step = shift ? 1.0f : 0.25f;
    if (pressed(ImGuiKey_LeftArrow)) commands_.nudgeSelected({-step, 0, 0});
    else if (pressed(ImGuiKey_RightArrow)) commands_.nudgeSelected({step, 0, 0});
    else if (pressed(ImGuiKey_UpArrow)) commands_.nudgeSelected({0, 0, -step});
    else if (pressed(ImGuiKey_DownArrow)) commands_.nudgeSelected({0, 0, step});
    else if (pressed(ImGuiKey_PageUp)) commands_.nudgeSelected({0, step, 0});
    else if (pressed(ImGuiKey_PageDown)) commands_.nudgeSelected({0, -step, 0});
}

void EditorApp::editVectorControl(const char* label, const char* action, SceneObject& object,
                                  Vec3 SceneObject::*member, float speed, float minimum, float maximum, bool isColor) {
    Vec3& stored = object.*member;
    Vec3 editable = stored;
    if (isColor) {
        // ColorEdit3 may use nested popup controls. Begin a staged edit on the
        // first modification, preview values live, and commit once on release.
        const bool changed = ImGui::ColorEdit3(label, &editable.x);
        if ((changed || ImGui::IsItemActivated()) &&
            (inspectorEditId_ != object.id || inspectorEditAction_ != action)) {
            commitPendingInspectorEdit();
            commitPendingLightScalarEdit();
            inspectorEditId_ = object.id;
            inspectorEditAction_ = action;
            inspectorEditBefore_ = stored;
        }
        if (changed) stored = editable;
        if (ImGui::IsItemDeactivatedAfterEdit() && inspectorEditId_ == object.id && inspectorEditAction_ == action)
            commitPendingInspectorEdit();
        return;
    }
    ImGui::TextUnformatted(label);
    ImGui::PushID(label);
    const float width = std::max(35.0f, (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2.0f) / 3.0f);
    const char* axis[] = {"X", "Y", "Z"};
    for (int i = 0; i < 3; ++i) {
        if (i) ImGui::SameLine();
        ImGui::PushID(i);
        ImGui::TextUnformatted(axis[i]);
        ImGui::SameLine(0, 3.0f);
        ImGui::SetNextItemWidth(width - ImGui::CalcTextSize(axis[i]).x - 3.0f);
        float& value = i == 0 ? editable.x : (i == 1 ? editable.y : editable.z);
        const bool changed = ImGui::DragFloat("##value", &value, speed, minimum, maximum);
        if (ImGui::IsItemActivated()) {
            // Tab from X to Y creates an Undo for X before Y starts editing.
            commitPendingInspectorEdit();
            commitPendingLightScalarEdit();
            inspectorEditId_ = object.id;
            inspectorEditAction_ = action;
            inspectorEditBefore_ = stored;
        }
        if (changed) {
            if (i == 0) stored.x = value;
            else if (i == 1) stored.y = value;
            else stored.z = value;
        }
        if (ImGui::IsItemDeactivatedAfterEdit() && inspectorEditId_ == object.id && inspectorEditAction_ == action)
            commitPendingInspectorEdit();
        ImGui::PopID();
    }
    ImGui::PopID();
}

int EditorApp::terminalCallback(ImGuiInputTextCallbackData* data) {
    auto* self = static_cast<EditorApp*>(data->UserData);
    return self->handleTerminalKey(data);
}

int EditorApp::handleTerminalKey(ImGuiInputTextCallbackData* data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
        if (commandHistory_.empty()) return 0;
        if (data->EventKey == ImGuiKey_UpArrow) {
            if (historyIndex_ == -1) {
                historyDraft_ = std::string(data->Buf);
                historyIndex_ = static_cast<int>(commandHistory_.size()) - 1;
            } else if (historyIndex_ > 0) --historyIndex_;
        } else if (data->EventKey == ImGuiKey_DownArrow) {
            // At the draft, Down must leave the user's current input untouched.
            if (historyIndex_ == -1) return 0;
            ++historyIndex_;
            if (historyIndex_ >= static_cast<int>(commandHistory_.size())) historyIndex_ = -1;
        }
        const std::string value = historyIndex_ == -1 ? historyDraft_ : commandHistory_[historyIndex_];
        data->DeleteChars(0, data->BufTextLen);
        data->InsertChars(0, value.c_str());
    } else if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
        const std::string input(data->Buf);
        // Complete only the command verb; quoted arguments are left alone.
        if (input.find_first_of(" \t") != std::string::npos) return 0;
        std::vector<std::string> matches;
        for (const auto& name : commands_.commandNames())
            if (name.compare(0, input.size(), input) == 0) matches.push_back(name);
        if (matches.size() == 1) {
            data->DeleteChars(0, data->BufTextLen);
            data->InsertChars(0, (matches.front() + " ").c_str());
        } else if (matches.size() > 1) {
            std::string options = "Matches:";
            for (const auto& match : matches) options += " " + match;
            commands_.log(LogLevel::Info, options);
        }
    }
    return 0;
}
