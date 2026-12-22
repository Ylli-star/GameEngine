#include "PrimitiveMesh.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
constexpr float PI = 3.14159265358979323846f;
void vertex(PrimitiveMesh& mesh, float x, float y, float z, float nx, float ny, float nz) {
    mesh.vertices.insert(mesh.vertices.end(), {x, y, z, nx, ny, nz});
}
std::uint32_t count(const PrimitiveMesh& m) { return static_cast<std::uint32_t>(m.vertices.size() / 6u); }
void quad(PrimitiveMesh& m, std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
    m.indices.insert(m.indices.end(), {a, b, c, a, c, d});
}
void face(PrimitiveMesh& m, const float a[3], const float b[3], const float c[3]) {
    const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
    const float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
    float nx = uy*vz-uz*vy, ny = uz*vx-ux*vz, nz = ux*vy-uy*vx;
    const float length = std::sqrt(nx*nx + ny*ny + nz*nz);
    if (length <= 1e-8f) throw std::runtime_error("Degenerate procedural face");
    nx/=length; ny/=length; nz/=length;
    const auto index = count(m);
    vertex(m,a[0],a[1],a[2],nx,ny,nz);
    vertex(m,b[0],b[1],b[2],nx,ny,nz);
    vertex(m,c[0],c[1],c[2],nx,ny,nz);
    m.indices.insert(m.indices.end(), {index,index+1,index+2});
}
void disk(PrimitiveMesh& m, float y, bool top, int segments, float radius) {
    const auto center = count(m);
    vertex(m,0,y,0,0,top?1.f:-1.f,0);
    for (int i=0;i<=segments;++i) {
        const float a=2.f*PI*static_cast<float>(i)/static_cast<float>(segments);
        vertex(m,radius*std::cos(a),y,radius*std::sin(a),0,top?1.f:-1.f,0);
    }
    for (int i=0;i<segments;++i) {
        const auto p=center+1u+static_cast<std::uint32_t>(i);
        if (top) m.indices.insert(m.indices.end(),{center,p+1,p});
        else m.indices.insert(m.indices.end(),{center,p,p+1});
    }
}
void rings(PrimitiveMesh& m, int rows, int cols) {
    for (int row=0;row<rows;++row) {
        for (int col=0;col<cols-1;++col) {
            const auto a=static_cast<std::uint32_t>(row*cols+col);
            quad(m,a,a+1u,a+static_cast<std::uint32_t>(cols)+1u,a+static_cast<std::uint32_t>(cols));
        }
    }
}
PrimitiveMesh cube() {
    PrimitiveMesh m;
    const float corners[8][3]={{-.5f,-.5f,-.5f},{.5f,-.5f,-.5f},{.5f,.5f,-.5f},{-.5f,.5f,-.5f},
                               {-.5f,-.5f,.5f},{.5f,-.5f,.5f},{.5f,.5f,.5f},{-.5f,.5f,.5f}};
    const int f[6][4]={{4,5,6,7},{1,0,3,2},{5,1,2,6},{0,4,7,3},{7,6,2,3},{0,1,5,4}};
    for (const auto& q:f) {
        const auto base=count(m);
        // Face vertices duplicated intentionally so each side gets a hard normal.
        const float* a=corners[q[0]], *b=corners[q[1]], *c=corners[q[2]];
        const float ux=b[0]-a[0],uy=b[1]-a[1],uz=b[2]-a[2];
        const float vx=c[0]-a[0],vy=c[1]-a[1],vz=c[2]-a[2];
        const float nx=uy*vz-uz*vy,ny=uz*vx-ux*vz,nz=ux*vy-uy*vx;
        for (int j:q) vertex(m,corners[j][0],corners[j][1],corners[j][2],nx,ny,nz);
        quad(m,base,base+1,base+2,base+3);
    }
    return m;
}
PrimitiveMesh sphere() {
    PrimitiveMesh m;
    constexpr int rows=24,cols=32;
    for (int r=0;r<=rows;++r) {
        const float t=PI*static_cast<float>(r)/static_cast<float>(rows);
        for (int c=0;c<=cols;++c) {
            const float p=2.f*PI*static_cast<float>(c)/static_cast<float>(cols);
            const float x=std::sin(t)*std::cos(p),y=std::cos(t),z=std::sin(t)*std::sin(p);
            vertex(m,x*.5f,y*.5f,z*.5f,x,y,z);
        }
    }
    rings(m,rows,cols+1);
    return m;
}
PrimitiveMesh plane() {
    PrimitiveMesh m;
    vertex(m,-.5f,0,-.5f,0,1,0);vertex(m,-.5f,0,.5f,0,1,0);
    vertex(m,.5f,0,.5f,0,1,0);vertex(m,.5f,0,-.5f,0,1,0);
    quad(m,0,1,2,3);return m;
}
PrimitiveMesh quadXY() {
    PrimitiveMesh m;
    vertex(m,-.5f,-.5f,0,0,0,1);
    vertex(m,.5f,-.5f,0,0,0,1);
    vertex(m,.5f,.5f,0,0,0,1);
    vertex(m,-.5f,.5f,0,0,0,1);
    quad(m,0,1,2,3);
    return m;
}
PrimitiveMesh cylinder() {
    PrimitiveMesh m;
    constexpr int segments=32;
    for (int row=0;row<2;++row) {
        const float y = row==0?.5f:-.5f;
        for (int i=0;i<=segments;++i) {
            const float a=2.f*PI*static_cast<float>(i)/static_cast<float>(segments);
            const float x=std::cos(a), z=std::sin(a);
            vertex(m,x*.5f,y,z*.5f,x,0,z);
        }
    }
    rings(m,1,segments+1);
    disk(m,.5f,true,segments,.5f);disk(m,-.5f,false,segments,.5f);
    return m;
}
PrimitiveMesh cone() {
    PrimitiveMesh m;
    constexpr int segments=32;
    for (int row=0;row<2;++row) {
        for (int i=0;i<=segments;++i) {
            const float a=2.f*PI*static_cast<float>(i)/static_cast<float>(segments);
            const float x=std::cos(a),z=std::sin(a);
            const float nx=x*2.f/std::sqrt(5.f),nz=z*2.f/std::sqrt(5.f);
            vertex(m,row==0?0.f:x*.5f,row==0?.5f:-.5f,row==0?0.f:z*.5f,nx,1.f/std::sqrt(5.f),nz);
        }
    }
    for (int i=0;i<segments;++i) {
        const auto top=static_cast<std::uint32_t>(i);
        const auto low=static_cast<std::uint32_t>(segments+1+i);
        m.indices.insert(m.indices.end(), {top,low+1,low});
    }
    disk(m,-.5f,false,segments,.5f);
    return m;
}
PrimitiveMesh capsule() {
    PrimitiveMesh m;
    constexpr int segments=32, hemisphere=12;
    constexpr float radius=.35f, halfStem=.15f;
    // Upper hemisphere, stem side, lower hemisphere; all normals are explicit.
    const int totalRows=hemisphere*2+1;
    for (int row=0;row<=totalRows;++row) {
        float angle,center;
        if (row<=hemisphere) { angle=PI*.5f*static_cast<float>(row)/static_cast<float>(hemisphere); center=halfStem; }
        else { angle=PI*.5f + PI*.5f*static_cast<float>(row-hemisphere-1)/static_cast<float>(hemisphere); center=-halfStem; }
        for (int col=0;col<=segments;++col) {
            const float a=2.f*PI*static_cast<float>(col)/static_cast<float>(segments);
            const float nx=std::sin(angle)*std::cos(a),ny=std::cos(angle),nz=std::sin(angle)*std::sin(a);
            vertex(m,radius*nx,center+radius*ny,radius*nz,nx,ny,nz);
        }
    }
    rings(m,totalRows,segments+1);
    return m;
}
PrimitiveMesh torus() {
    PrimitiveMesh m;
    constexpr int segments=48,tube=20;
    constexpr float major=.34f,minor=.14f;
    for (int r=0;r<=segments;++r) {
        const float a=2.f*PI*static_cast<float>(r)/static_cast<float>(segments);
        for (int c=0;c<=tube;++c) {
            const float b=2.f*PI*static_cast<float>(c)/static_cast<float>(tube);
            const float nx=std::cos(a)*std::cos(b),ny=std::sin(b),nz=std::sin(a)*std::cos(b);
            const float radius=major+minor*std::cos(b);
            vertex(m,radius*std::cos(a),minor*std::sin(b),radius*std::sin(a),nx,ny,nz);
        }
    }
    rings(m,segments,tube+1);return m;
}
PrimitiveMesh pyramid() {
    PrimitiveMesh m;
    const float top[3]={0,.5f,0};
    const float a[3]={-.5f,-.5f,-.5f}, b[3]={.5f,-.5f,-.5f};
    const float c[3]={.5f,-.5f,.5f},d[3]={-.5f,-.5f,.5f};
    face(m,a,top,b); face(m,b,top,c);face(m,c,top,d);face(m,d,top,a);
    face(m,a,b,c);face(m,a,c,d);
    return m;
}
} // namespace

bool isPrimitiveType(const std::string& type) {
    return type=="cube" || type=="sphere" || type=="plane" || type=="cylinder" ||
           type=="cone" || type=="capsule" || type=="torus" || type=="pyramid" || type=="quad";
}
PrimitiveMesh buildPrimitiveMesh(const std::string& type) {
    if (type=="cube") return cube();
    if (type=="sphere") return sphere();
    if (type=="plane") return plane();
    if (type=="quad") return quadXY();
    if (type=="cylinder") return cylinder();
    if (type=="cone") return cone();
    if (type=="capsule") return capsule();
    if (type=="torus") return torus();
    if (type=="pyramid") return pyramid();
    throw std::invalid_argument("Unknown primitive: " + type);
}
