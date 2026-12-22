#include "EditorApp.h"
#include "ProjectPaths.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <exception>
#include <iostream>
#include <filesystem>
#include <optional>
#include <cstdlib>
#include <stdexcept>

int main(int argc, char** argv) {
    glfwSetErrorCallback([](int code, const char* message) {
        std::cerr << "GLFW error " << code << ": " << message << '\n';
    });
    if (!glfwInit()) {
        std::cerr << "Unable to initialize GLFW.\n";
        return 1;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif
    GLFWwindow* window = glfwCreateWindow(1500, 900, "GameEngine - OpenGL Editor", nullptr, nullptr);
    if (!window) {
        std::cerr << "Unable to create OpenGL 3.3 window.\n";
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    const int version = gladLoadGL(reinterpret_cast<GLADloadfunc>(glfwGetProcAddress));
    if (version == 0 || GLAD_VERSION_MAJOR(version) < 3 ||
        (GLAD_VERSION_MAJOR(version) == 3 && GLAD_VERSION_MINOR(version) < 3)) {
        std::cerr << "OpenGL 3.3 loader initialization failed.\n";
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    int result = 0;
    try {
        std::error_code cwdError;
        const auto cwd = std::filesystem::current_path(cwdError);
        if (cwdError) throw std::runtime_error("Cannot determine current directory.");
        const char* envRoot = std::getenv("GAMEENGINE_PROJECT_ROOT");
        // argv[0] is permitted to be null/empty (embedded process launchers).
        const std::filesystem::path executable =
            (argc > 0 && argv && argv[0] && argv[0][0]) ? std::filesystem::path(argv[0]) : std::filesystem::path{};
        const auto root = locateProjectRoot(executable, cwd,
            envRoot ? std::optional<std::filesystem::path>(envRoot) : std::nullopt);
        EditorApp app(window, root);
        app.initialize();
        app.run();
    } catch (const std::exception& error) {
        std::cerr << "GameEngine error: " << error.what() << '\n';
        result = 1;
    }
    glfwDestroyWindow(window);
    glfwTerminate();
    return result;
}
