#pragma once

#include "CommandSystem.h"
#include "Renderer.h"
#include "Scene.h"
#include "RuntimeSession.h"

#include <GLFW/glfw3.h>

#include <array>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <cstdint>

struct ImGuiInputTextCallbackData;

class EditorApp {
public:
    EditorApp(GLFWwindow* window, std::filesystem::path projectRoot);
    ~EditorApp();
    EditorApp(const EditorApp&) = delete;
    EditorApp& operator=(const EditorApp&) = delete;

    void initialize();
    void run();

private:
    void drawMenu();
    void drawDockspace();
    void drawPlayToolbar();
    void startPlay(RuntimeSession::Mode mode);
    void stopPlay();
    void handlePlayMovement(); // Uses RuntimeSession fixed steps, not render-frame delta.
    void commitPendingInspectorEdit();
    void commitPendingLightScalarEdit();
    void editLightScalar(const char* label, const char* field, SceneObject& object,
                         float SceneObject::*member, float minimum, float maximum);
    void drawExplorer();
    void drawHierarchy();
    void drawViewport();
    void drawInspector();
    void drawVersionControl();
    void drawTerminal();
    void drawTextEditor();
    void drawStatusBar();
    void drawExitDialog();
    bool saveOpenTextFile();
    void activateSelection(std::uint64_t id);
    void handleViewportShortcuts();
    void handleCameraNavigation(bool imageHovered, float viewportHeight);
    void releaseCameraCapture();
    void editVectorControl(const char* label, const char* action, SceneObject& object,
                           Vec3 SceneObject::*member, float speed, float minimum, float maximum, bool isColor = false);
    void openTextFile(const std::filesystem::path& file);
    void requestOpenTextFile(const std::filesystem::path& file);
    void drawPendingFileSwitchDialog();
    void setEditorTheme();
    static int terminalCallback(ImGuiInputTextCallbackData* data);
    int handleTerminalKey(ImGuiInputTextCallbackData* data);

    GLFWwindow* window_ = nullptr;
    enum class CameraGesture { None, Orbit, Pan };
    CameraGesture cameraGesture_ = CameraGesture::None;
    double cursorAnchorX_ = 0.0, cursorAnchorY_ = 0.0;
    double cursorPreviousX_ = 0.0, cursorPreviousY_ = 0.0;
    float grabIconScreenX_ = 0.0f, grabIconScreenY_ = 0.0f;
    std::filesystem::path projectRoot_;
    Scene scene_;
    CommandSystem commands_;
    RuntimeSession runtime_;
    RuntimeSession::Mode preferredRunMode_ = RuntimeSession::Mode::Debug;
    double lastFrameDelta_ = 0.0;
    std::unique_ptr<Renderer> renderer_;
    std::array<char, 256> commandInput_{};
    std::array<char, 144> gitMessage_{};
    std::array<char, 65> gitRevision_{};
    std::string gitPanelOutput_ = "Git keeps project history, branches, and team changes. Click Refresh.";
    std::future<std::pair<bool, std::string>> gitReadTask_; // Read-only Git query off the renderer thread.
    std::vector<std::filesystem::path> scriptsCache_;
    double nextExplorerRefresh_ = 0.0;
    std::vector<std::string> commandHistory_;
    int historyIndex_ = -1;
    std::string historyDraft_;
    std::array<char, 129> renameInput_{};
    std::uint64_t renamingId_ = 0;
    // Files like main.scene with many objects may exceed 16 KB.
    std::vector<char> editorBuffer_ = std::vector<char>(16384, '\0');
    bool editorFileTooLarge_ = false;
    std::filesystem::path openedFile_;
    std::filesystem::path pendingOpenFile_;
    std::filesystem::file_time_type openedFileWriteTime_{};
    bool editorBufferDirty_ = false;
    bool exitRequested_ = false;
    bool finished_ = false;
    std::string editorMessage_;
    bool editorOpen_ = false;
    bool imguiContextCreated_ = false;
    bool imguiGlfwInitialized_ = false;
    bool imguiOpenGLInitialized_ = false;
    bool showSceneLoadError_ = false;
    std::string lastDisplayedRecoveryReason_;
    bool recoveryCopySaved_ = false;
    std::array<char, 65> recoveryCopyName_ = {{'r','e','c','o','v','e','r','y','-','c','o','p','y','\0'}};
    bool resetDockLayout_ = true;
    bool focusViewportNextFrame_ = false;
    bool keyboardObjectMode_ = false;
    std::uint64_t inspectorEditId_ = 0;
    std::string inspectorEditAction_;
    Vec3 inspectorEditBefore_{};
    std::uint64_t scalarEditId_ = 0;
    std::string scalarEditField_;
    float scalarEditBefore_ = 0.0f;
    std::size_t lastLogCount_ = 0;
};
