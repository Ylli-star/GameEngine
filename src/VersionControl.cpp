#include "VersionControl.h"
#include "SceneSerializer.h"
#include <algorithm>
#include <cctype>
#include <system_error>
#include <utility>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <memory>
#ifdef _WIN32
#  define NOMINMAX
#  include <windows.h>
#else
#  include <spawn.h>
#  include <fcntl.h>
#  include <sys/wait.h>
#  include <unistd.h>
extern char **environ;
#endif

namespace {
constexpr std::size_t maxOutput = 16 * 1024 * 1024 + 1;
// A single lock protects all Git subprocesses, and outer multi-command
// transactions (add+commit / switch). It is shared by asynchronous panel reads.
std::recursive_mutex& processMutex() {
    static std::recursive_mutex mutex;
    return mutex;
}
bool readOnly(const std::vector<std::string>& args) {
    if (args.empty()) return false;
    const auto& first = args.front();
    return first == "--version" || first == "status" || first == "log" ||
        first == "show" || first == "rev-parse" ||
        (first == "branch" && args.size() > 1 && args[1] == "--list") ||
        (first == "diff" && args.size() > 1 && args[1] == "--cached");
}

std::string trimOutput(std::string value) {
    while (!value.empty() && (value.back() == '\r' || value.back() == '\n')) value.pop_back();
    return value;
}
bool safeBranch(const std::string& name) {
    if (name.empty() || name.size() > 80 || name.front() == '-' || name.front() == '/' ||
        name.back() == '/' || name.back() == '.' || name.find("..") != std::string::npos ||
        name.find("@{") != std::string::npos || name.find("//") != std::string::npos ||
        name.find(".lock") != std::string::npos) return false;
    return std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '-' || c == '_' || c == '/' || c == '.';
    });
}
bool safeRevision(const std::string& hash) {
    return hash.size() >= 7 && hash.size() <= 64 &&
        std::all_of(hash.begin(), hash.end(), [](unsigned char c){ return std::isxdigit(c) != 0; });
}
#ifdef _WIN32
std::wstring toWide(const std::string& text) {
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(),
                                          static_cast<int>(text.size()), nullptr, 0);
    if (count == 0) return {};
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), static_cast<int>(text.size()),
                        result.data(), count);
    return result;
}
std::wstring quoteWindows(const std::wstring& text) {
    std::wstring result = L"\"";
    std::size_t slashes = 0;
    for (wchar_t ch : text) {
        if (ch == L'\\') { ++slashes; continue; }
        if (ch == L'"') { result.append(slashes * 2 + 1, L'\\'); result += L'"'; }
        else { result.append(slashes, L'\\'); result += ch; }
        slashes = 0;
    }
    result.append(slashes * 2, L'\\');
    return result + L'"';
}
#endif
}

VersionControl::VersionControl(std::filesystem::path projectRoot)
    : projectRoot_(std::filesystem::absolute(std::move(projectRoot)).lexically_normal()) {}

VersionControl::Result VersionControl::git(const std::vector<std::string>& args) const {
    std::lock_guard<std::recursive_mutex> guard(processMutex());
    Result result;
#ifdef _WIN32
    struct Handle {
        HANDLE handle = nullptr;
        ~Handle() { if (handle && handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
        Handle() = default;
        explicit Handle(HANDLE value) : handle(value) {}
        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;
    };
    SECURITY_ATTRIBUTES attrs{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE rawRead = nullptr, rawWrite = nullptr;
    if (!CreatePipe(&rawRead, &rawWrite, &attrs, 0)) {
        result.output = "CreatePipe failed."; return result;
    }
    Handle readPipe(rawRead), writePipe(rawWrite);
    if (!SetHandleInformation(readPipe.handle, HANDLE_FLAG_INHERIT, 0)) {
        result.output = "Cannot protect Git read handle."; return result;
    }
    Handle nullInput(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &attrs, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (nullInput.handle == INVALID_HANDLE_VALUE) {
        result.output = "Cannot open Git stdin."; return result;
    }
    std::wstring cmd = L"git.exe";
    if (readOnly(args)) cmd += L" --no-optional-locks";
    for (const auto& arg : args) {
        const std::wstring wide = toWide(arg);
        if (wide.empty() && !arg.empty()) { result.output = "Invalid UTF-8 Git argument."; return result; }
        cmd += L" " + quoteWindows(wide);
    }
    std::vector<wchar_t> commandLine(cmd.begin(), cmd.end());
    commandLine.push_back(L'\0');

    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if (bytes == 0) { result.output = "Git handle list sizing failed."; return result; }
    std::vector<unsigned char> attributeBytes(bytes);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeBytes.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &bytes)) {
        result.output = "Git handle list initialization failed."; return result;
    }
    // Attributes are manually scoped because DeleteProcThreadAttributeList does
    // not accept a Windows HANDLE and must run on every return path.
    struct AttributeGuard {
        LPPROC_THREAD_ATTRIBUTE_LIST list;
        ~AttributeGuard() { DeleteProcThreadAttributeList(list); }
    } attributeGuard{attributes};
    HANDLE inherited[] = {writePipe.handle, nullInput.handle};
    if (!UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                    inherited, sizeof(inherited), nullptr, nullptr)) {
        result.output = "Git handle whitelist failed."; return result;
    }
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = nullInput.handle;
    startup.StartupInfo.hStdOutput = writePipe.handle;
    startup.StartupInfo.hStdError = writePipe.handle;
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION rawProcess{};
    const std::wstring cwd = projectRoot_.wstring();
    const BOOL started = CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, cwd.c_str(),
        &startup.StartupInfo, &rawProcess);
    if (!started) { result.output = "Git executable not found or process creation failed (Windows)."; return result; }
    Handle process(rawProcess.hProcess), thread(rawProcess.hThread);
    // The parent must release its writer immediately, or ReadFile may never see EOF.
    CloseHandle(writePipe.handle);
    writePipe.handle = nullptr;
    char buffer[4096];
    DWORD count = 0;
    bool readError = false;
    for (;;) {
        if (!ReadFile(readPipe.handle, buffer, sizeof(buffer), &count, nullptr)) {
            if (GetLastError() != ERROR_BROKEN_PIPE) readError = true;
            break;
        }
        if (count == 0) break;
        if (result.output.size() < maxOutput)
            result.output.append(buffer, std::min<std::size_t>(count, maxOutput - result.output.size()));
    }
    if (WaitForSingleObject(process.handle, INFINITE) != WAIT_OBJECT_0) {
        result.output += "\nWaiting for Git failed."; return result;
    }
    DWORD exitCode = 1;
    if (!GetExitCodeProcess(process.handle, &exitCode) || readError) {
        result.output += "\nGit output read or exit-code query failed."; return result;
    }
    result.exitCode = static_cast<int>(exitCode);
#else
    std::vector<std::string> arguments{"git"};
    if (readOnly(args)) arguments.emplace_back("--no-optional-locks");
    arguments.emplace_back("-C");
    arguments.push_back(projectRoot_.string());
    arguments.insert(arguments.end(), args.begin(), args.end());
    std::vector<char*> argv;
    argv.reserve(arguments.size() + 1);
    for (auto& arg : arguments) argv.push_back(arg.data());
    argv.push_back(nullptr);
    struct Pipe {
        int readEnd = -1, writeEnd = -1;
        ~Pipe() {
            if (readEnd >= 0) close(readEnd);
            if (writeEnd >= 0) close(writeEnd);
        }
    } pipes;
    int fds[2];
    if (pipe(fds) != 0) { result.output = "pipe failed"; return result; }
    pipes.readEnd = fds[0];
    pipes.writeEnd = fds[1];
    if (fcntl(pipes.readEnd, F_SETFD, FD_CLOEXEC) == -1 ||
        fcntl(pipes.writeEnd, F_SETFD, FD_CLOEXEC) == -1) {
        result.output = "Cannot mark Git pipes close-on-exec."; return result;
    }
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) {
        result.output = "spawn actions init failed"; return result;
    }
    struct ActionsGuard {
        posix_spawn_file_actions_t* actions;
        ~ActionsGuard() { posix_spawn_file_actions_destroy(actions); }
    } actionsGuard{&actions};
    if (posix_spawn_file_actions_adddup2(&actions, pipes.writeEnd, STDOUT_FILENO) != 0 ||
        posix_spawn_file_actions_adddup2(&actions, pipes.writeEnd, STDERR_FILENO) != 0 ||
        posix_spawn_file_actions_addclose(&actions, pipes.readEnd) != 0 ||
        posix_spawn_file_actions_addclose(&actions, pipes.writeEnd) != 0) {
        result.output = "Cannot configure Git child descriptors."; return result;
    }
    pid_t pid = 0;
    const int spawned = posix_spawnp(&pid, "git", &actions, nullptr, argv.data(), environ);
    close(pipes.writeEnd);
    pipes.writeEnd = -1;
    if (spawned != 0) {
        result.output = std::string("Cannot start Git: ") + std::strerror(spawned);
        return result;
    }
    char buffer[4096];
    bool readError = false;
    for (;;) {
        const ssize_t count = read(pipes.readEnd, buffer, sizeof(buffer));
        if (count == 0) break;
        if (count < 0) {
            if (errno == EINTR) continue;
            readError = true;
            break;
        }
        if (result.output.size() < maxOutput)
            result.output.append(buffer, std::min<std::size_t>(static_cast<std::size_t>(count), maxOutput - result.output.size()));
    }
    close(pipes.readEnd);
    pipes.readEnd = -1;
    int status = 0;
    pid_t waited;
    do { waited = waitpid(pid, &status, 0); } while (waited == -1 && errno == EINTR);
    if (waited < 0 || readError) { result.output += "\nReading Git output or waiting for process failed."; return result; }
    if (WIFEXITED(status)) result.exitCode = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) result.exitCode = 128 + WTERMSIG(status);
#endif
    return result;
}

bool VersionControl::available() const { return git({"--version"}).exitCode == 0; }
bool VersionControl::initialized() const {
    auto result = git({"rev-parse", "--show-toplevel"});
    if (result.exitCode != 0) return false;
    std::error_code error;
    const auto root = std::filesystem::weakly_canonical(trimOutput(result.output), error);
    if (error) return false;
    return root == std::filesystem::weakly_canonical(projectRoot_, error) && !error;
}
bool VersionControl::requireRepository(std::string& message) const {
    if (initialized()) return true;
#ifdef _WIN32
    message = "No Git repository here. Run: vc init (Git for Windows required).";
#else
    message = "No Git repository here. Run: vc init (Git must be installed).";
#endif
    return false;
}
bool VersionControl::initialize(std::string& message) const {
    std::lock_guard<std::recursive_mutex> transaction(processMutex());
    if (initialized()) { message = "Git repository already initialized."; return true; }
    auto result = git({"init"});
    message = trimOutput(result.output);
    return result.exitCode == 0;
}
bool VersionControl::status(std::string& output) const {
    if (!requireRepository(output)) return false;
    const auto result = git({"status", "--short", "--untracked-files=normal"});
    output = result.exitCode == 0 ? (result.output.empty() ? "Working tree clean." : trimOutput(result.output))
                                  : trimOutput(result.output);
    return result.exitCode == 0;
}
bool VersionControl::history(std::string& output) const {
    if (!requireRepository(output)) return false;
    auto result = git({"log", "-12", "--pretty=format:%h %s"});
    output = trimOutput(result.output);
    if (result.exitCode != 0) output = "No commits yet (or Git log failed): " + output;
    return result.exitCode == 0;
}
bool VersionControl::branches(std::string& output) const {
    if (!requireRepository(output)) return false;
    auto result = git({"branch", "--list"});
    output = result.exitCode == 0 ? trimOutput(result.output) : trimOutput(result.output);
    if (output.empty() && result.exitCode == 0) output = "No branches yet. Create an initial snapshot.";
    return result.exitCode == 0;
}
bool VersionControl::snapshot(const std::string& description, std::string& message) const {
    std::lock_guard<std::recursive_mutex> transaction(processMutex());
    if (!requireRepository(message)) return false;
    if (description.empty() || description.size() > 140 ||
        std::any_of(description.begin(), description.end(), [](unsigned char c){ return c < 32 || c == 127; })) {
        message = "Snapshot message must be 1-140 printable characters.";
        return false;
    }
    // Respect .gitignore; DO NOT use a shell. Review staged changes before sharing remotely.
    auto added = git({"add", "-A", "--", "."});
    if (added.exitCode != 0) { message = "Git add: " + trimOutput(added.output); return false; }
    auto diff = git({"diff", "--cached", "--quiet"});
    if (diff.exitCode == 0) { message = "No changes to snapshot."; return false; }
    if (diff.exitCode != 1) { message = "Cannot inspect staged changes: " + trimOutput(diff.output); return false; }
    auto committed = git({"commit", "-m", description});
    message = committed.exitCode == 0 ? "Snapshot created: " + description : "Git commit failed: " + trimOutput(committed.output);
    return committed.exitCode == 0;
}
bool VersionControl::createBranch(const std::string& name, std::string& message) const {
    std::lock_guard<std::recursive_mutex> transaction(processMutex());
    if (!requireRepository(message)) return false;
    if (!safeBranch(name)) { message = "Invalid branch name (use letters, digits, /, -, _, .)."; return false; }
    auto result = git({"branch", "--", name});
    message = result.exitCode == 0 ? "Branch created: " + name : trimOutput(result.output);
    return result.exitCode == 0;
}
bool VersionControl::switchBranch(const std::string& name, std::string& message) const {
    std::lock_guard<std::recursive_mutex> transaction(processMutex());
    if (!requireRepository(message)) return false;
    if (!safeBranch(name)) { message = "Invalid branch name."; return false; }
    std::string state;
    if (!status(state)) { message = state; return false; }
    if (state != "Working tree clean.") { message = "Commit or discard all working-tree changes before switching branches."; return false; }
    auto result = git({"switch", "--", name});
    message = result.exitCode == 0 ? "Switched to branch " + name : trimOutput(result.output);
    return result.exitCode == 0;
}
bool VersionControl::branchFromRevision(const std::string& revision, const std::string& branch,
                                        std::string& message) const {
    std::lock_guard<std::recursive_mutex> transaction(processMutex());
    if (!requireRepository(message)) return false;
    if (!safeRevision(revision) || !safeBranch(branch)) {
        message = "Usage: vc branch-from <commitHash> <newBranch> (safe hex hash and branch name).";
        return false;
    }
    std::string state;
    if (!status(state)) { message = state; return false; }
    if (state != "Working tree clean.") {
        message = "Commit all changes before opening a historical project branch.";
        return false;
    }
    const auto result = git({"switch", "-c", branch, revision});
    message = result.exitCode == 0 ? "Opened historical project at " + revision + " on branch " + branch +
                                   ". Rebuild the editor if source files changed." : trimOutput(result.output);
    return result.exitCode == 0;
}
bool VersionControl::readSceneAtRevision(const std::string& revision, Scene& destination, std::string& message) const {
    if (!requireRepository(message)) return false;
    if (!safeRevision(revision)) { message = "Use a 7-64 digit hexadecimal commit hash from vc log."; return false; }
    auto result = git({"show", revision + ":scenes/main.scene"});
    if (result.exitCode != 0 || result.output.size() >= maxOutput) {
        message = "Cannot read historical scene: " + trimOutput(result.output);
        return false;
    }
    // Parse the committed contents in memory; never touch the user's files.
    if (!SceneSerializer::LoadText(destination, result.output, message)) return false;
    message = "Loaded snapshot " + revision + " into editor (use save + vc snapshot to keep it).";
    return true;
}

bool VersionControl::readSceneAtBranch(const std::string& branch, Scene& destination,
                                       std::string& message) const {
    if (!requireRepository(message)) return false;
    if (!safeBranch(branch)) { message = "Invalid branch name."; return false; }
    const auto result = git({"show", branch + ":scenes/main.scene"});
    if (result.exitCode != 0 || result.output.size() >= maxOutput) {
        message = "Cannot preflight main.scene on branch '" + branch + "': " + trimOutput(result.output);
        return false;
    }
    if (!SceneSerializer::LoadText(destination, result.output, message)) {
        message = "Branch main.scene is invalid: " + message;
        return false;
    }
    return true;
}
