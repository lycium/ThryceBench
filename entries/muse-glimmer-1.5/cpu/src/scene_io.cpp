#include "scene_io.h"
#include <fstream>
#include <sstream>
#include <iomanip>

namespace {
std::string f(float v){ std::ostringstream o; o<<std::setprecision(6)<<v; return o.str(); }
std::string v3(Vec3 v){ return f(v.x)+" "+f(v.y)+" "+f(v.z); }
} // namespace

bool saveScene(const std::string& path, const Scene& s){
    std::ofstream o(path); if(!o) return false;
    o<<"THRYCE1\nname "<<s.name<<"\nssaa "<<s.ssaa<<" depth "<<s.maxDepth<<"\n";
    o<<"camera "<<v3(s.camera.pos)<<" "<<f(s.camera.yaw)<<" "<<f(s.camera.pitch)<<" "<<f(s.camera.fov)<<"\n";
    o<<"sky "<<v3(s.sky.zenith)<<" | "<<v3(s.sky.horizon)<<" | "<<v3(s.sky.ground)<<" | "<<v3(s.sky.sunColor)<<" | "<<v3(s.sky.sunDir)
     <<" "<<f(s.sky.sunSize)<<" "<<f(s.sky.cloudCover)<<" "<<f(s.sky.cloudDensity)<<" "<<v3(s.sky.cloudColor)<<" "<<v3(s.sky.cloudShadow)
     <<" "<<f(s.sky.hazeDensity)<<" "<<v3(s.sky.hazeColor)<<" "<<f(s.sky.seed)<<"\n";
    o<<"terrain "<<f(s.terrain.amplitude)<<" "<<f(s.terrain.frequency)<<" "<<f(s.terrain.lacunarity)<<" "<<f(s.terrain.gain)
     <<" "<<s.terrain.octaves<<" "<<f(s.terrain.ridgeMix)<<" "<<f(s.terrain.baseHeight)<<" "<<f(s.terrain.seed)<<" "<<f(s.terrain.waterLevel)<<"\n";
    for(auto& m: s.materials)
        o<<"material "<<v3(m.color)<<" "<<v3(m.color2)<<" "<<(int)m.tex<<" "<<f(m.diffuse)<<" "<<f(m.specular)<<" "<<f(m.shininess)
         <<" "<<f(m.reflectivity)<<" "<<f(m.ior)<<" "<<f(m.texScale)<<" "<<f(m.seed)<<" "<<f(m.bump)<<"\n";
    for(auto& p: s.prims){
        if(p.isCSG) o<<"prim csg "<<(int)p.csgOp<<" "<<p.csgA<<" "<<p.csgB<<" "<<p.material<<"\n";
        else o<<"prim "<<(int)p.type<<" "<<v3(p.center)<<" "<<v3(p.size)<<" "<<f(p.rotY)<<" "<<p.material<<" "<<(p.water?1:0)<<"\n";
    }
    for(auto& L: s.lights)
        o<<"light "<<(L.isDirectional?1:0)<<" "<<v3(L.dir)<<" "<<v3(L.pos)<<" "<<v3(L.color)<<" "<<f(L.intensity)<<"\n";
    return true;
}

bool loadScene(const std::string& path, Scene& s){
    std::ifstream in(path); if(!in) return false;
    std::string line; if(!std::getline(in,line) || line!="THRYCE1") return false;
    Scene out;
    while(std::getline(in,line)){
        std::istringstream is(line); std::string key; if(!(is>>key)) continue;
        if(key=="name"){ std::getline(is, out.name); if(!out.name.empty()&&out.name[0]==' ') out.name.erase(0,1); }
        else if(key=="ssaa"){ is>>out.ssaa>>key>>out.maxDepth; }
        else if(key=="camera"){ is>>out.camera.pos.x>>out.camera.pos.y>>out.camera.pos.z>>out.camera.yaw>>out.camera.pitch>>out.camera.fov; }
        else if(key=="sky"){
            is>>out.sky.zenith.x>>out.sky.zenith.y>>out.sky.zenith.z; std::string sep; is>>sep;
            is>>out.sky.horizon.x>>out.sky.horizon.y>>out.sky.horizon.z; is>>sep;
            is>>out.sky.ground.x>>out.sky.ground.y>>out.sky.ground.z; is>>sep;
            is>>out.sky.sunColor.x>>out.sky.sunColor.y>>out.sky.sunColor.z; is>>sep;
            is>>out.sky.sunDir.x>>out.sky.sunDir.y>>out.sky.sunDir.z;
            is>>out.sky.sunSize>>out.sky.cloudCover>>out.sky.cloudDensity;
            is>>out.sky.cloudColor.x>>out.sky.cloudColor.y>>out.sky.cloudColor.z;
            is>>out.sky.cloudShadow.x>>out.sky.cloudShadow.y>>out.sky.cloudShadow.z;
            is>>out.sky.hazeDensity>>out.sky.hazeColor.x>>out.sky.hazeColor.y>>out.sky.hazeColor.z>>out.sky.seed;
        }
        else if(key=="terrain"){
            is>>out.terrain.amplitude>>out.terrain.frequency>>out.terrain.lacunarity>>out.terrain.gain
              >>out.terrain.octaves>>out.terrain.ridgeMix>>out.terrain.baseHeight>>out.terrain.seed>>out.terrain.waterLevel;
        }
        else if(key=="material"){
            Material m; int t=0;
            is>>m.color.x>>m.color.y>>m.color.z>>m.color2.x>>m.color2.y>>m.color2.z>>t
              >>m.diffuse>>m.specular>>m.shininess>>m.reflectivity>>m.ior>>m.texScale>>m.seed>>m.bump;
            m.tex=(TexType)t; out.materials.push_back(m);
        }
        else if(key=="prim"){
            std::string sub; is>>sub;
            if(sub=="csg"){ Prim p; p.isCSG=true; int op=0; is>>op>>p.csgA>>p.csgB>>p.material; p.csgOp=(CSGOp)op; out.prims.push_back(p); }
            else {
                int t=0; Prim p; is>>t>>p.center.x>>p.center.y>>p.center.z>>p.size.x>>p.size.y>>p.size.z>>p.rotY>>p.material;
                int w=0; is>>w; p.water=(w!=0); p.type=(PrimType)t; out.prims.push_back(p);
            }
        }
        else if(key=="light"){
            Light L; int d=0; is>>d>>L.dir.x>>L.dir.y>>L.dir.z>>L.pos.x>>L.pos.y>>L.pos.z>>L.color.x>>L.color.y>>L.color.z>>L.intensity;
            L.isDirectional=(d!=0); out.lights.push_back(L);
        }
    }
    if(out.materials.empty()) return false;
    s=out; return true;
}
