// Manual probe: syntax-valid modification to an older backup is not detected
// without independent integrity metadata. NOT an ordinary passing CI test.
#include "SceneSerializer.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
namespace fs = std::filesystem;
static Scene named(const char* name) { Scene s; SceneObject o; o.name=name; s.add(o); return s; }
int main() {
    const auto t=std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root=fs::temp_directory_path()/("ge_m0_tamper_"+std::to_string(t));
    fs::create_directories(root/"scenes");
    const fs::path scene=root/"scenes/main.scene";
    std::string err;
    if(!SceneSerializer::Save(named("Historical"),scene,err) ||
       !SceneSerializer::Save(named("Current"),scene,err)) { std::cerr<<err; return 1; }
    const fs::path backup=root/"scenes/.backups/main.scene.bak.1";
    // A separate process can rewrite the 'immutable' backup into another
    // syntactically valid scene (the engine itself never overwrites it).
    std::ofstream out(backup,std::ios::trunc|std::ios::binary);
    out<<"GameEngineScene 3\n";
    out.close();
    Scene recovered=named("KeepInMemory");
    const bool accepted=SceneSerializer::LoadBackup(recovered,scene,backup,err);
    std::cout<<"Tampered-but-valid backup accepted: "<<accepted<<"\n";
    std::cout<<"Recovered object count: "<<recovered.objects().size()<<"\n";
    std::error_code ec; fs::remove_all(root,ec);
    return (accepted && recovered.objects().empty())?0:2;
}
