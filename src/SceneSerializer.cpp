#include "SceneSerializer.h"
#include "PrimitiveMesh.h"
#include "NameValidation.h"
#include "TransformValidation.h"
#include "SafeFileIO.h"
#include "SceneWriteLock.h"
#include "ContentHash.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <unordered_set>
#include <charconv>
#include <cstdint>
#include <random>
#include <array>
#include <cctype>
#ifdef _WIN32
#  define NOMINMAX
#  include <windows.h>
#else
#  include <fcntl.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

namespace {
bool finiteVec(Vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) &&
        std::abs(v.x) <= 100000.f && std::abs(v.y) <= 100000.f && std::abs(v.z) <= 100000.f;
}
std::string foldName(std::string_view name) { return NameValidation::fold(name); }
bool parseId(const std::string& token, std::uint64_t& id) {
    if (token.empty() || token.front() == '-' || token.front() == '+') return false;
    const auto parsed = std::from_chars(token.data(), token.data() + token.size(), id);
    return parsed.ec == std::errc{} && parsed.ptr == token.data() + token.size() &&
           id != 0 && id != std::numeric_limits<std::uint64_t>::max();
}
bool valid(const SceneObject& o) {
    return o.id != 0 && o.id != std::numeric_limits<std::uint64_t>::max() && NameValidation::validName(o.name) && (isPrimitiveType(o.type) || o.type == "light") &&
        (o.lightKind == "point" || o.lightKind == "directional") &&
        std::isfinite(o.intensity) && o.intensity >= 0.0f && o.intensity <= 20.0f &&
        std::isfinite(o.range) && o.range >= 0.1f && o.range <= 1000.0f &&
        finiteVec(o.position) && finiteVec(o.rotation) && TransformValidation::validScale(o.scale) && finiteVec(o.color) &&
        o.color.x >= 0 && o.color.y >= 0 && o.color.z >= 0 &&
        o.color.x <= 1 && o.color.y <= 1 && o.color.z <= 1;
}
}

namespace {
constexpr std::size_t sceneLimit = 16u * 1024u * 1024u;
namespace fs = std::filesystem;

// The scene file keeps its v2/v3 format. A stable GUID lives in an adjacent
// sidecar, not inside the legacy scene. Legacy backups without a manifest are
// intentionally not auto-trusted; they can be inspected manually.
bool loadOrCreateGuid(const fs::path& file, std::string& guid, std::string& error) {
    fs::path sidecar = file;
    sidecar += ".scene-guid";
    std::optional<std::string> data;
    if (!readTextIfPresent(sidecar, 128, data, error)) return false;
    if (!data) {
        std::random_device random;
        std::string value(32, '0');
        constexpr char hex[] = "0123456789abcdef";
        for (char& c : value) c = hex[static_cast<unsigned>(random()) % 16u];
        const std::string created = "GameEngineSceneGuid 1\n" + value + "\n";
        if (!writeNewTextAtomically(sidecar, created, error)) return false;
        data = created;
    }
    const std::string prefix = "GameEngineSceneGuid 1\n";
    if (data->size() != prefix.size() + 33 || data->compare(0, prefix.size(), prefix) != 0 ||
        data->back() != '\n' || !std::all_of(data->begin()+static_cast<std::ptrdiff_t>(prefix.size()), data->end()-1,
          [](char c){ return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); })) {
        error = "Invalid scene identity sidecar; refusing backup/recovery.";
        return false;
    }
    guid = data->substr(prefix.size(), 32);
    return true;
}

std::string manifestText(const std::string& guid, const std::string& data) {
    return "GameEngineBackup 1\n" + guid + "\n" +
           std::to_string(data.size()) + "\n" + sha256Hex(data) + "\n";
}

bool verifyManifest(const fs::path& original, const fs::path& backup,
                    const std::string& bytes, std::string& error,
                    bool allowUnverifiedLegacy) {
    fs::path manifest = backup;
    manifest += ".manifest";
    std::optional<std::string> record;
    if (!readTextIfPresent(manifest, 1024, record, error)) return false;
    if (!record) {
        if (allowUnverifiedLegacy) return true; // caller expressly acknowledged missing SHA/GUID
        error = "Legacy backup has no checksum manifest. Use explicit unverified recovery after manual inspection.";
        return false;
    }
    fs::path guidPath = original;
    guidPath += ".scene-guid";
    std::optional<std::string> sidecar;
    if (!readTextIfPresent(guidPath, 128, sidecar, error) || !sidecar) {
        if (error.empty()) error = "Backup scene identity is missing.";
        return false;
    }
    const std::string prefix = "GameEngineSceneGuid 1\n";
    if (sidecar->size() != prefix.size()+33 || sidecar->compare(0,prefix.size(),prefix)!=0 ||
        sidecar->back()!='\n') { error = "Invalid scene identity."; return false; }
    const std::string guid = sidecar->substr(prefix.size(),32);
    if (*record != manifestText(guid, bytes)) {
        error = "Backup checksum, size or scene GUID mismatch. Recovery refused.";
        return false;
    }
    return true;
}

AtomicWriteOutcome saveScene(const Scene& scene, const fs::path& path,
               const std::optional<std::string>* expected,
               const FileRevision* expectedRevision, std::string& error,
               const AtomicWriteFaultHooks* hooks = nullptr,
               std::string* committedBytes = nullptr) {
    if (scene.objects().size() > 10000) { error = "Too many scene objects."; return AtomicWriteOutcome::NotPublished; }
    std::unordered_set<std::uint64_t> ids;
    std::unordered_set<std::string> names;
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::setprecision(std::numeric_limits<float>::max_digits10);
    output << "GameEngineScene 3\n";
    for (const auto& o : scene.objects()) {
        if (!valid(o) || !ids.insert(o.id).second || !names.insert(foldName(o.name)).second) {
            error = "Scene contains invalid or duplicated object: " + o.name;
            return AtomicWriteOutcome::NotPublished;
        }
        output << "object " << o.id << ' ' << std::quoted(o.name) << ' ' << std::quoted(o.type) << ' '
               << o.position.x << ' ' << o.position.y << ' ' << o.position.z << ' '
               << o.rotation.x << ' ' << o.rotation.y << ' ' << o.rotation.z << ' '
               << o.scale.x << ' ' << o.scale.y << ' ' << o.scale.z << ' '
               << o.color.x << ' ' << o.color.y << ' ' << o.color.z << ' ' << o.visible << ' '
               << std::quoted(o.lightKind) << ' ' << o.intensity << ' ' << o.range << '\n';
    }
    const std::string bytes = output.str();
    if (bytes.size() > sceneLimit) { error = "Serialized scene exceeds 16 MiB."; return AtomicWriteOutcome::NotPublished; }
    // Verify what will be committed before making ANY on-disk changes.
    Scene verified;
    if (!SceneSerializer::LoadText(verified, bytes, error)) {
        error = "Generated scene could not be parsed: " + error;
        return AtomicWriteOutcome::NotPublished;
    }
    // Per-file kernel lock. It stays in place as an inert file; after a crash
    // the OS releases the lock automatically, without stale-lock cleanup races.
    SceneWriteLock lock;
    if (!lock.acquire(path, error)) return AtomicWriteOutcome::NotPublished;
    std::error_code ec;

    std::optional<std::string> original;
    FileRevision originalRevision;
    if (!readFileRevision(path, sceneLimit, original, originalRevision, error))
        return AtomicWriteOutcome::NotPublished;
    if ((expected && original != *expected) ||
        (expectedRevision && originalRevision != *expectedRevision)) {
        error = "Scene changed externally since last load/save. Reload or save a separate recovery copy.";
        return AtomicWriteOutcome::NotPublished;
    }
    if (original) {
        // Hard-link aliases can have distinct .save-lock paths while sharing
        // the same inode. Atomic publication would break that aliasing, so
        // fail closed rather than claim per-file writer coordination.
        std::error_code aliasError;
        const auto links = fs::hard_link_count(path, aliasError);
        if (aliasError || links != 1) {
            error = "Refusing to replace scene with hard-link aliases or unknown link count.";
            return AtomicWriteOutcome::NotPublished;
        }
        Scene existing;
        if (!SceneSerializer::LoadText(existing, *original, error)) {
            error = "Refusing to overwrite damaged/unsupported scene. " + error;
            return AtomicWriteOutcome::NotPublished;
        }
        if (scene.objects().empty() && !existing.objects().empty()) {
            error = "Refusing to overwrite a populated scene with an empty scene. Use Save As for recovery.";
            return AtomicWriteOutcome::NotPublished;
        }
        // Tie every new backup to a persistent per-scene identity and SHA-256.
        std::string sceneGuid;
        if (!loadOrCreateGuid(path, sceneGuid, error)) return AtomicWriteOutcome::NotPublished;
        // Keep every prior version. Never silently overwrite backups.
        const fs::path backupFolder = path.parent_path() / ".backups";
        fs::create_directories(backupFolder, ec);
        if (ec) { error = "Cannot create scene backups directory: " + ec.message(); return AtomicWriteOutcome::NotPublished; }
        const auto backupStatus = fs::symlink_status(backupFolder, ec);
        if (ec || !fs::is_directory(backupStatus)) {
            error = "Scene backups location is not a real directory.";
            return AtomicWriteOutcome::NotPublished;
        }
#ifndef _WIN32
        // Recovery history is local, not a team-shared asset. Restrict the
        // directory so backup files do not widen access to private scenes.
        const int backupFd = open(backupFolder.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (backupFd < 0) {
            error = "Cannot open a non-redirected backup directory.";
            return AtomicWriteOutcome::NotPublished;
        }
        const bool modeOkay = fchmod(backupFd, 0700) == 0;
        close(backupFd);
        if (!modeOkay) {
            error = "Cannot secure scene backup directory permissions.";
            return AtomicWriteOutcome::NotPublished;
        }
#endif
        bool backedUp = false;
        for (unsigned int n = 1; n <= 100000; ++n) {
            fs::path backupName = path.filename();
            backupName += ".bak.";
            backupName += std::to_string(n);
            const fs::path backup = backupFolder / backupName;
            ec.clear();
            if (fs::exists(backup, ec)) continue;
            if (ec) { error = "Cannot inspect backup slot: " + ec.message(); return AtomicWriteOutcome::NotPublished; }
            // Only publish a *complete* backup; never replace any existing one.
            if (!writeNewTextAtomically(backup, *original, error)) return AtomicWriteOutcome::NotPublished;
            std::optional<std::string> verifiedBackup;
            if (!readTextIfPresent(backup, sceneLimit, verifiedBackup, error) || verifiedBackup != original) {
                if (error.empty()) error = "Backup verification failed. Original retained.";
                return AtomicWriteOutcome::NotPublished;
            }
            // Publish the companion manifest only after a complete backup.
            // An orphaned backup without a manifest is never trusted as valid.
            fs::path manifest = backup;
            manifest += ".manifest";
            if (!writeNewTextAtomically(manifest, manifestText(sceneGuid, *original), error))
                return AtomicWriteOutcome::NotPublished;
            backedUp = true;
            break;
        }
        if (!backedUp) { error = "No free scene backup slot."; return AtomicWriteOutcome::NotPublished; }
    }
    // A file may change during backup creation (e.g. by an external editor).
    // Never proceed if our source snapshot is no longer current.
    std::optional<std::string> latest;
    FileRevision latestRevision;
    if (!readFileRevision(path, sceneLimit, latest, latestRevision, error))
        return AtomicWriteOutcome::NotPublished;
    if (latest != original || latestRevision != originalRevision) {
        error = "Scene changed on disk during backup. Save cancelled.";
        return AtomicWriteOutcome::NotPublished;
    }
    const auto outcome = writeTextConditionally(path, bytes, original, originalRevision, error, hooks);
    if (outcome == AtomicWriteOutcome::PublishedDurabilityUncertain) {
        if (error.find("ReplaceFileW") != std::string::npos) {
            error = "Scene replacement may have partially changed filesystem state. "
                    "Do NOT retry automatically; inspect and reload the scene before further saving. " + error;
        } else {
            error = "Scene replacement completed, but filesystem durability is uncertain. "
                    "The file may already contain the new scene; reload and verify it before saving again. " + error;
        }
    }
    if (outcome == AtomicWriteOutcome::ConflictRestored ||
        outcome == AtomicWriteOutcome::ConflictPublished) {
        error = "[CONFLICT] " + error + " Reload the external version or save your changes to a new filename.";
    }
    if (outcome == AtomicWriteOutcome::Published && committedBytes)
        *committedBytes = bytes;
    return outcome;
}
} // namespace

bool SceneSerializer::Save(const Scene& scene, const fs::path& path, std::string& error) {
    return saveScene(scene, path, nullptr, nullptr, error) == AtomicWriteOutcome::Published;
}

bool SceneSerializer::SaveIfUnchanged(const Scene& scene, const fs::path& path,
                                     const std::optional<std::string>& expectedBytes, std::string& error) {
    return saveScene(scene, path, &expectedBytes, nullptr, error) == AtomicWriteOutcome::Published;
}

AtomicWriteOutcome SceneSerializer::SaveDetailed(const Scene& scene, const fs::path& file,
                                     const std::optional<std::string>* expectedBytes,
                                     const FileRevision* expectedRevision, std::string& error,
                                     const AtomicWriteFaultHooks* hooks,
                                     std::string* committedBytes) {
    return saveScene(scene, file, expectedBytes, expectedRevision, error, hooks, committedBytes);
}

bool SceneSerializer::Load(Scene& scene, const fs::path& path, std::string& error,
                           FileRevision* revision, std::optional<std::string>* loadedBytes) {
    std::optional<std::string> content;
    FileRevision snapshot;
    if (!readFileRevision(path, sceneLimit, content, snapshot, error)) return false;
    if (!content) { error = "Scene not found: " + path.string(); return false; }
    if (!LoadText(scene, *content, error)) return false;
    if (revision) *revision = snapshot;
    if (loadedBytes) *loadedBytes = std::move(content);
    return true;
}

bool SceneSerializer::LoadBackup(Scene& scene, const fs::path& original,
                                 const fs::path& backup, std::string& error,
                                 bool allowUnverifiedLegacy) {
    // Backups must be inside the original scene's adjacent .backups folder,
    // not an arbitrary user-controlled file outside the project.
    const fs::path expectedFolder = (original.parent_path() / ".backups").lexically_normal();
    const fs::path candidate = backup.lexically_normal();
    const std::string prefix = original.filename().string() + ".bak.";
    const std::string filename = candidate.filename().string();
    if (candidate.parent_path() != expectedFolder || filename.compare(0, prefix.size(), prefix) != 0 ||
        filename.size() == prefix.size() || !std::all_of(filename.begin() + static_cast<std::ptrdiff_t>(prefix.size()),
            filename.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
        error = "Not a recognized backup for this scene.";
        return false;
    }
    // Lexical containment alone is insufficient: a symlinked .backups directory
    // can redirect recovery outside the project's actual backup storage.
    std::error_code ec;
    const auto folderStatus = fs::symlink_status(expectedFolder, ec);
    if (ec || !fs::is_directory(folderStatus)) {
        error = "Backup directory is missing, inaccessible or redirected.";
        return false;
    }
    std::optional<std::string> backupBytes;
    FileRevision backupRevision;
    if (!readFileRevision(candidate, sceneLimit, backupBytes, backupRevision, error) || !backupBytes) {
        if (error.empty()) error = "Backup file is missing.";
        return false;
    }
    if (!verifyManifest(original, candidate, *backupBytes, error, allowUnverifiedLegacy)) return false;
    return LoadText(scene, *backupBytes, error);
}

bool SceneSerializer::LoadText(Scene& scene, const std::string& data, std::string& error) {
    if (data.size() > 16 * 1024 * 1024) { error = "Scene data exceeds 16 MB size limit."; return false; }
    std::istringstream file(data);
    file.imbue(std::locale::classic());
    std::string header;
    if (!std::getline(file, header)) { error = "Empty scene file."; return false; }
    if (!header.empty() && header.back() == '\r') header.pop_back();
    const bool version3 = header == "GameEngineScene 3";
    if (!version3 && header != "GameEngineScene 2") {
        error = "Unsupported scene file version (expected GameEngineScene 2 or 3).";
        return false;
    }
    std::vector<SceneObject> loadedObjects;
    loadedObjects.reserve(128);
    std::unordered_set<std::uint64_t> seenIds;
    std::unordered_set<std::string> seenNames;
    std::string line;
    std::size_t lineNo = 1;
    while (std::getline(file, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.front() == '#') continue;
        if (loadedObjects.size() >= 10000) { error = "Too many scene objects."; return false; }
        std::istringstream stream(line);
        stream.imbue(std::locale::classic());
        std::string keyword, extra, idToken;
        SceneObject o;
        int visible = 0;
        if (!(stream >> keyword) || keyword != "object" ||
            !(stream >> idToken) || !parseId(idToken, o.id) ||
            !(stream >> std::quoted(o.name) >> std::quoted(o.type)
              >> o.position.x >> o.position.y >> o.position.z
              >> o.rotation.x >> o.rotation.y >> o.rotation.z
              >> o.scale.x >> o.scale.y >> o.scale.z
              >> o.color.x >> o.color.y >> o.color.z >> visible) ||
            (version3 && !(stream >> std::quoted(o.lightKind) >> o.intensity >> o.range)) ||
            (stream >> extra) || (visible != 0 && visible != 1) || !valid(o) ||
            !seenIds.insert(o.id).second || !seenNames.insert(foldName(o.name)).second) {
            error = "Invalid scene data at line " + std::to_string(lineNo) + ".";
            return false;
        }
        o.visible = (visible == 1);
        loadedObjects.push_back(std::move(o));
    }
    if (file.bad()) { error = "Error while reading scene."; return false; }
    Scene loaded;
    loaded.replaceLoadedObjects(std::move(loadedObjects));
    scene = std::move(loaded);
    return true;
}
