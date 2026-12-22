#pragma once

#include "Scene.h"
#include <filesystem>
#include <string>
#include <vector>

// Thin, argument-safe wrapper around the real Git executable. No shell commands.
// Local operations only: remote push/pull remain in Git CLI / VS Code, avoiding
// a synchronous network operation on the editor's render thread.
class VersionControl {
public:
    explicit VersionControl(std::filesystem::path projectRoot);
    bool available() const;
    bool initialized() const; // Require this project to be the repository root.
    bool initialize(std::string& message) const;
    bool status(std::string& output) const;
    bool history(std::string& output) const;
    bool branches(std::string& output) const;
    bool snapshot(const std::string& description, std::string& message) const;
    bool createBranch(const std::string& name, std::string& message) const;
    bool switchBranch(const std::string& name, std::string& message) const;
    bool branchFromRevision(const std::string& revision, const std::string& branch, std::string& message) const;
    bool readSceneAtRevision(const std::string& revision, Scene& destination, std::string& message) const;
    bool readSceneAtBranch(const std::string& branch, Scene& destination, std::string& message) const;

private:
    struct Result { int exitCode = -1; std::string output; };
    Result git(const std::vector<std::string>& args) const;
    bool requireRepository(std::string& message) const;
    std::filesystem::path projectRoot_;
};
