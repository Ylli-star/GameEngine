#include "ContentHash.h"
#include "SafeFileIO.h"
#include "SceneSerializer.h"
#include "SceneWriteLock.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#ifndef _WIN32
#  include <sys/stat.h>
#endif

namespace fs = std::filesystem;
#define REQUIRE(x) do { if (!(x)) throw std::runtime_error(std::string("M0FinalSaveTests:") + std::to_string(__LINE__) + ": " #x); } while(false)
namespace {
struct Workspace {
    fs::path dir;
    Workspace() {
        dir = fs::temp_directory_path() / ("gameengine-final-m0-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(dir / "scenes");
    }
    ~Workspace() { std::error_code ec; fs::remove_all(dir, ec); }
};
Scene makeScene(const std::string& name) {
    Scene s; SceneObject obj; obj.name=name; s.add(obj); return s;
}
std::string read(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    REQUIRE(static_cast<bool>(stream));
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}
void write(const fs::path& file, const std::string& bytes) {
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    REQUIRE(static_cast<bool>(stream));
    stream << bytes; stream.close(); REQUIRE(static_cast<bool>(stream));
}
}
int main() {
    try {
        REQUIRE(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        REQUIRE(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        REQUIRE(sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
                "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
        Workspace tmp;
        const auto path = tmp.dir / "scenes/main.scene";
        const auto other = tmp.dir / "scenes/other.scene";
        std::string error;
        REQUIRE(SceneSerializer::Save(makeScene("Original"), path, error));
        const std::string before = read(path);
        std::optional<std::string> original;
        FileRevision revision;
        REQUIRE(readFileRevision(path, 16u*1024u*1024u, original, revision, error));
        REQUIRE(original && *original == before && revision.sha256 == sha256Hex(before));

        // Two engine instances cannot own the same scene lock concurrently.
        {
            SceneWriteLock first;
            SceneWriteLock second;
            REQUIRE(first.acquire(path, error));
            REQUIRE(!second.acquire(path, error));
            // No GLOBAL project lock: unrelated scenes can be saved concurrently.
            REQUIRE(SceneSerializer::Save(makeScene("Other"), other, error));
            REQUIRE(!SceneSerializer::Save(makeScene("Blocked"), path, error));
            REQUIRE(read(path) == before);
        }
        REQUIRE(SceneSerializer::Save(makeScene("AfterLock"), path, error));
#ifndef _WIN32
        REQUIRE(chmod(path.c_str(), 0600) == 0);
        REQUIRE(SceneSerializer::Save(makeScene("PrivateScene"), path, error));
        struct stat privateInfo{};
        REQUIRE(stat(path.c_str(), &privateInfo) == 0);
        REQUIRE((privateInfo.st_mode & 0777) == 0600);
        struct stat backupInfo{};
        REQUIRE(stat((tmp.dir / "scenes/.backups").c_str(), &backupInfo) == 0);
        REQUIRE((backupInfo.st_mode & 0777) == 0700);
#endif

        // A valid external change immediately BEFORE atomic exchange must be
        // detected; retain it separately without attempting unsafe rollback.
        const auto externalFile = tmp.dir / "scenes/external.scene";
        REQUIRE(SceneSerializer::Save(makeScene("External"), externalFile, error));
        const std::string external = read(externalFile);
        original.reset();
        REQUIRE(readFileRevision(path, 16u*1024u*1024u, original, revision, error));
        AtomicWriteFaultHooks beforePublish;
        beforePublish.beforePublish = [&] { write(path, external); };
        const auto precommit = SceneSerializer::SaveDetailed(makeScene("Editor"), path,
                                                              &original, &revision, error, &beforePublish);
        REQUIRE(precommit == AtomicWriteOutcome::ConflictPublished);
        Scene publishedByEngine;
        REQUIRE(SceneSerializer::Load(publishedByEngine, path, error));
        REQUIRE(publishedByEngine.find("Editor") != nullptr);
        REQUIRE(read(fs::path(path.string() + ".external-conflict.1")) == external);
        Scene protectedDraft;
        REQUIRE(SceneSerializer::Load(protectedDraft,
            fs::path(path.string() + ".working-conflict.1"), error));
        REQUIRE(protectedDraft.find("Editor") != nullptr);
        std::cout << "PASS: external write before commit preserved without unsafe rollback\n";

        // If preserving conflict copies succeeds but directory sync fails,
        // do not claim durable preservation; report uncertainty.
        const auto rollbackFile = tmp.dir / "scenes/rollback.scene";
        REQUIRE(SceneSerializer::Save(makeScene("RollbackOriginal"), rollbackFile, error));
        std::optional<std::string> rollbackBaseline;
        FileRevision rollbackRevision;
        REQUIRE(readFileRevision(rollbackFile, 16u*1024u*1024u,
                                 rollbackBaseline, rollbackRevision, error));
        AtomicWriteFaultHooks rollbackFault;
        rollbackFault.beforePublish = [&] { write(rollbackFile, external); };
        rollbackFault.directorySyncFault = AtomicWriteFaultHooks::DirectorySyncFault::FlushFailure;
        const auto rollbackOutcome = SceneSerializer::SaveDetailed(makeScene("Editor"),
            rollbackFile, &rollbackBaseline, &rollbackRevision, error, &rollbackFault);
        REQUIRE(rollbackOutcome == AtomicWriteOutcome::PublishedDurabilityUncertain);
        REQUIRE(read(fs::path(rollbackFile.string() + ".external-conflict.1")) == external);
        std::cout << "PASS: conflict-copy directory fsync failure remains uncertain\n";

        // A non-cooperative writer can also change the published NEW inode.
        // The editor must never report this as a successful save.
        original.reset();
        REQUIRE(readFileRevision(path, 16u*1024u*1024u, original, revision, error));
        const auto duringFile = tmp.dir / "scenes/during.scene";
        REQUIRE(SceneSerializer::Save(makeScene("DuringCommit"), duringFile, error));
        const auto during = read(duringFile);
        AtomicWriteFaultHooks duringCommit;
        duringCommit.afterPublish = [&] { write(path, during); };
        const auto postcommit = SceneSerializer::SaveDetailed(makeScene("Editor"), path,
                                                               &original, &revision, error, &duringCommit);
        REQUIRE(postcommit == AtomicWriteOutcome::ConflictPublished);
        REQUIRE(read(path) == during);  // external version remains visible
        REQUIRE(fs::exists(fs::path(path.string() + ".external-conflict.1")));
        REQUIRE(SceneSerializer::Load(protectedDraft,
            fs::path(path.string() + ".working-conflict.2"), error));
        REQUIRE(protectedDraft.find("Editor") != nullptr);
        std::cout << "PASS: external write after publication reported as conflict\n";

        // An operation can have completed the rename, but fail syncing the
        // directory. Its result must NEVER be misclassified as NotPublished.
        for (const auto fault : {AtomicWriteFaultHooks::DirectorySyncFault::OpenFailure,
                                 AtomicWriteFaultHooks::DirectorySyncFault::FlushFailure}) {
            original.reset();
            REQUIRE(readFileRevision(path, 16u*1024u*1024u, original, revision, error));
            AtomicWriteFaultHooks syncFault;
            syncFault.directorySyncFault = fault;
            const auto result = SceneSerializer::SaveDetailed(makeScene("Uncertain"), path,
                                                                &original, &revision, error, &syncFault);
            REQUIRE(result == AtomicWriteOutcome::PublishedDurabilityUncertain);
            Scene visible;
            REQUIRE(SceneSerializer::Load(visible, path, error));
            REQUIRE(visible.find("Uncertain") != nullptr); // rename actually happened
        }
        std::cout << "PASS: post-publish open/fsync failures are durability-uncertain\n";

        // Verify that backups are tied to a GUID, and that valid-but-modified
        // content, truncation and mismatched manifests are not recovered.
        const fs::path scene2 = tmp.dir / "scenes/backup.scene";
        REQUIRE(SceneSerializer::Save(makeScene("Before"), scene2, error));
        REQUIRE(SceneSerializer::Save(makeScene("After"), scene2, error));
        const fs::path backup = tmp.dir / "scenes/.backups/backup.scene.bak.1";
        const fs::path manifest = fs::path(backup.string() + ".manifest");
        const fs::path guid = fs::path(scene2.string() + ".scene-guid");
        REQUIRE(fs::exists(backup) && fs::exists(manifest) && fs::exists(guid));
        Scene recovered = makeScene("Untouched");
        const std::string diskBeforeRecovery = read(scene2);
        REQUIRE(SceneSerializer::LoadBackup(recovered, scene2, backup, error));
        REQUIRE(recovered.find("Before") != nullptr);
        REQUIRE(read(scene2) == diskBeforeRecovery);
        const auto backupOriginal = read(backup);
        const auto manifestOriginal = read(manifest);
        const auto guidOriginal = read(guid);
        write(backup, during);  // well-formed, but wrong backup content
        REQUIRE(!SceneSerializer::LoadBackup(recovered, scene2, backup, error));
        REQUIRE(recovered.find("Before") != nullptr);
        write(backup, backupOriginal.substr(0, backupOriginal.size() / 2));
        REQUIRE(!SceneSerializer::LoadBackup(recovered, scene2, backup, error));
        REQUIRE(!SceneSerializer::LoadBackup(recovered, scene2, backup, error, true));
        write(backup, backupOriginal);
        write(manifest, manifestOriginal.substr(0, manifestOriginal.size() - 8));
        REQUIRE(!SceneSerializer::LoadBackup(recovered, scene2, backup, error));
        write(manifest, manifestOriginal);
        std::string changedGuid = guidOriginal;
        changedGuid[changedGuid.find('\n') + 1] = changedGuid[changedGuid.find('\n') + 1] == 'a' ? 'b' : 'a';
        write(guid, changedGuid);
        REQUIRE(!SceneSerializer::LoadBackup(recovered, scene2, backup, error));
        write(guid, guidOriginal);
        REQUIRE(SceneSerializer::LoadBackup(recovered, scene2, backup, error));
        REQUIRE(read(scene2) == diskBeforeRecovery);
        std::cout << "PASS: checksum/identity validation and in-memory-only recovery\n";

        // A failed write against corrupt input preserves bytes and can recover.
        const std::string invalid = "GameEngineScene 3\n<<<<<<< ours\n=======\n>>>>>>> theirs\n";
        write(scene2, invalid);
        REQUIRE(!SceneSerializer::Save(makeScene("CouldLoseData"), scene2, error));
        REQUIRE(read(scene2) == invalid);
        REQUIRE(SceneSerializer::LoadBackup(recovered, scene2, backup, error));
        REQUIRE(read(scene2) == invalid);
        const fs::path exported = tmp.dir / "scenes/exported.scene";
        REQUIRE(SceneSerializer::Save(recovered, exported, error));
        REQUIRE(read(scene2) == invalid);

        // Legacy v2/v3 loading is still supported without scene schema changes.
        const auto legacy = tmp.dir / "scenes/legacy.scene";
        write(legacy, "GameEngineScene 2\nobject 1 \"Legacy\" \"cube\" 0 0 0 0 0 0 1 1 1 0.2 0.3 0.4 1\n");
        Scene loaded;
        REQUIRE(SceneSerializer::Load(loaded, legacy, error));
        REQUIRE(loaded.find("Legacy") != nullptr);
        const auto legacyBackup = tmp.dir / "scenes/.backups/legacy.scene.bak.1";
        write(legacyBackup, read(legacy));
        REQUIRE(!SceneSerializer::LoadBackup(loaded, legacy, legacyBackup, error));
        REQUIRE(SceneSerializer::LoadBackup(loaded, legacy, legacyBackup, error, true));
        REQUIRE(loaded.find("Legacy") != nullptr);
        REQUIRE(SceneSerializer::LoadText(loaded, "GameEngineScene 3\n", error));
        REQUIRE(loaded.objects().empty());
        REQUIRE(!SceneSerializer::LoadText(loaded, invalid, error));
        REQUIRE(loaded.objects().empty());
        std::cout << "PASS: v2/v3 compatibility, merge-conflict refusal, no implicit overwrite\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
