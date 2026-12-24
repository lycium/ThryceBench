#include "renderer.h"
#include "dither.h"
#include "png.h"
#include "presets.h"
#include "scene_io.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <vector>
#include <string>
#include <filesystem>

namespace {
using Clock = std::chrono::high_resolution_clock;
double msSince(Clock::time_point a, Clock::time_point b){
    return std::chrono::duration<double,std::milli>(b-a).count();
}
double median(std::vector<double> v){
    if(v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    size_t n=v.size();
    return (n%2)? v[n/2] : 0.5*(v[n/2-1]+v[n/2]);
}
struct TimedResult { bool ok=false; double rt=0, dither=0; };

TimedResult renderOnce(const Scene& s, int w, int h, const std::string& outPath){
    std::vector<float> buf;
    auto t0=Clock::now(); renderScene(s,w,h,buf); auto t1=Clock::now();
    std::vector<uint16_t> dith((size_t)w*h);
    ditherRGB565(buf.data(), w, h, dith.data());
    std::vector<uint8_t> rgb((size_t)w*h*3);
    expandRGB565(dith.data(), w, h, rgb.data());
    auto t2=Clock::now();
    bool ok=true;
    if(!outPath.empty()) ok=writePNG(outPath, rgb.data(), w, h);
    return {ok, msSince(t0,t1), msSince(t1,t2)};
}
void animateCamera(Scene& s, double time){
    s.animTime=(float)time;
    // Turntable around target (0,1,0)
    Vec3 target{0,1,0};
    Vec3 off=s.camera.pos-target;
    float ang=(float)(time*0.25);
    float c=std::cos(ang), sn=std::sin(ang);
    Vec3 rot{c*off.x+sn*off.z, off.y, -sn*off.x+c*off.z};
    s.camera.pos=target+rot;
    s.camera.yaw += (float)(time*0.25);
    s.camera.pitch += (float)(std::sin(time*0.3)*0.02);
}

int runHeadless(int preset, int w, int h, const std::string& out, int frames, double fps, int ssaaOverride){
    if(preset<0||preset>7){ std::fprintf(stderr,"--preset must be 0..7\n"); return 1; }
    if(w<=0||h<=0){ std::fprintf(stderr,"invalid dimensions\n"); return 1; }
    Scene base=makePreset(preset);
    if(ssaaOverride>0) base.ssaa=ssaaOverride;
    if(fps<=0) fps=24.0;
    // Warm-up (discard)
    { Scene warm=base; warm.animTime=0; renderOnce(warm,w,h,""); }
    std::vector<double> rts, dithers;
    if(frames>0){
        std::filesystem::create_directories(out);
        for(int i=0;i<frames;i++){
            Scene s=base; animateCamera(s, (double)i/fps);
            char name[32]; std::snprintf(name,sizeof(name),"%04d.png",i);
            auto r=renderOnce(s,w,h,(std::filesystem::path(out)/name).string());
            if(!r.ok){ std::fprintf(stderr,"failed to write frame %d\n",i); return 1; }
            rts.push_back(r.rt); dithers.push_back(r.dither);
        }
    } else {
        if(out.empty()){ std::fprintf(stderr,"--out required\n"); return 1; }
        for(int i=0;i<3;i++){
            Scene s=base; s.animTime=0;
            auto r=renderOnce(s,w,h,out);
            if(!r.ok){ std::fprintf(stderr,"failed to write %s\n",out.c_str()); return 1; }
            rts.push_back(r.rt); dithers.push_back(r.dither);
        }
    }
    std::printf("RT: %.2f ms | Dither: %.2f ms\n", median(rts), median(dithers));
    std::fflush(stdout);
    return 0;
}
} // namespace

#ifndef THRYCE_NO_GUI
#include <GLFW/glfw3.h>
#include <GL/gl.h>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl2.h"

namespace {
void glfwError(int code, const char* desc){ std::fprintf(stderr,"GLFW error %d: %s\n",code,desc); }
bool g_dragging=false; double g_lastX=0, g_lastY=0;
double g_scrollAccum=0;
void mouseButton(GLFWwindow* win, int button, int action, int){
    if(button==GLFW_MOUSE_BUTTON_LEFT && action==GLFW_PRESS){
        double x,y; glfwGetCursorPos(win,&x,&y); g_lastX=x; g_lastY=y; g_dragging=true;
    } else if(button==GLFW_MOUSE_BUTTON_LEFT && action==GLFW_RELEASE) g_dragging=false;
}
void mouseMove(GLFWwindow* win, double x, double y){
    if(!g_dragging) return;
    // handled in loop via stored deltas through globals below
    (void)win; (void)x; (void)y;
}
void scrollCb(GLFWwindow* win, double, double yoff){
    (void)win; g_scrollAccum += yoff;
}
} // namespace

int runGUI(){
    glfwSetErrorCallback(glfwError);
    if(!glfwInit()){ std::fprintf(stderr,"GLFW init failed\n"); return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,2);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,1);
    GLFWwindow* win=glfwCreateWindow(1280,720,"Thryce - Bryce-style Ray Tracer",nullptr,nullptr);
    if(!win){ glfwTerminate(); return 1; }
    glfwMakeContextCurrent(win);
    glfwSwapInterval(1);
    glfwSetMouseButtonCallback(win, mouseButton);
    glfwSetCursorPosCallback(win, mouseMove);
    glfwSetScrollCallback(win, scrollCb);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsClassic();
    ImGui_ImplGlfw_InitForOpenGL(win,true);
    ImGui_ImplOpenGL2_Init();

    Scene scene=makePreset(0);
    int viewW=640, viewH=360;
    bool dirty=true, playing=false;
    int selPrim=-1, selMat=0;
    char savePath[256]="scene.thryce";
    char loadPath[256]="scene.thryce";
    std::vector<float> buf; std::vector<uint16_t> dith; std::vector<uint8_t> rgb;
    GLuint tex=0; bool texInit=false;
    double lastTime=glfwGetTime();

    auto doRender=[&](){
        scene.ssaa=std::max(1,scene.ssaa);
        renderScene(scene, viewW, viewH, buf);
        dith.assign((size_t)viewW*viewH,0);
        ditherRGB565(buf.data(), viewW, viewH, dith.data());
        rgb.assign((size_t)viewW*viewH*3,0);
        expandRGB565(dith.data(), viewW, viewH, rgb.data());
        if(!texInit){
            glGenTextures(1,&tex); texInit=true;
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        }
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, viewW, viewH, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        dirty=false;
    };

    while(!glfwWindowShouldClose(win)){
        double now=glfwGetTime(); float dt=(float)(now-lastTime); lastTime=now;
        if(playing){ scene.animTime+=dt; dirty=true; }
        // Camera movement
        float speed=6.0f*dt;
        Vec3 fwd{std::sin(scene.camera.yaw)*std::cos(scene.camera.pitch), std::sin(scene.camera.pitch), -std::cos(scene.camera.yaw)*std::cos(scene.camera.pitch)};
        Vec3 right=normalize(cross(fwd, Vec3{0,1,0}));
        if(glfwGetKey(win,GLFW_KEY_W)==GLFW_PRESS) scene.camera.pos+=fwd*speed;
        if(glfwGetKey(win,GLFW_KEY_S)==GLFW_PRESS) scene.camera.pos-=fwd*speed;
        if(glfwGetKey(win,GLFW_KEY_A)==GLFW_PRESS) scene.camera.pos-=right*speed;
        if(glfwGetKey(win,GLFW_KEY_D)==GLFW_PRESS) scene.camera.pos+=right*speed;
        if(glfwGetKey(win,GLFW_KEY_Q)==GLFW_PRESS) scene.camera.pos.y-=speed;
        if(glfwGetKey(win,GLFW_KEY_E)==GLFW_PRESS) scene.camera.pos.y+=speed;
        if(g_scrollAccum!=0.0){ scene.camera.pos+=fwd*(float)(g_scrollAccum*0.5f); g_scrollAccum=0; dirty=true; }
        if(g_dragging && !ImGui::IsAnyItemActive()){
            double x,y; glfwGetCursorPos(win,&x,&y);
            scene.camera.yaw += (float)((x-g_lastX)*0.005); scene.camera.pitch += (float)((y-g_lastY)*0.005);
            scene.camera.pitch=clampf(scene.camera.pitch,-1.4f,1.4f);
            g_lastX=x; g_lastY=y; dirty=true;
        }
        (void)dirty; doRender(); // real-time: re-render every frame so edits show immediately

        glfwPollEvents();
        ImGui_ImplOpenGL2_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGui::Begin("Thryce");
        ImGui::Text("Bryce-style Whitted ray tracer - WASD move, drag look, wheel dolly");
        ImGui::Separator(); ImGui::Text("Presets");
        for(int i=0;i<8;i++) if(ImGui::Button(presetName(i))){ scene=makePreset(i); selPrim=-1; dirty=true; }
        ImGui::Separator(); ImGui::Text("Render");
        ImGui::SliderInt("Width",&viewW,160,1920); ImGui::SliderInt("Height",&viewH,120,1080);
        ImGui::SliderInt("SSAA",&scene.ssaa,1,4); ImGui::SliderInt("Max depth",&scene.maxDepth,1,6);
        if(ImGui::Button("Render now")) dirty=true;
        ImGui::Checkbox("Play animation",&playing);
        ImGui::SliderFloat("Anim time",&scene.animTime,0.0f,60.0f);
        ImGui::Separator(); ImGui::Text("Camera");
        ImGui::SliderFloat3("Position",&scene.camera.pos.x,-20,20);
        ImGui::SliderFloat("Yaw",&scene.camera.yaw,-3.14f,3.14f);
        ImGui::SliderFloat("Pitch",&scene.camera.pitch,-1.4f,1.4f);
        ImGui::SliderFloat("FOV",&scene.camera.fov,30.0f,90.0f);
        ImGui::Separator(); ImGui::Text("Terrain (Musgrave)");
        ImGui::SliderFloat("Amplitude",&scene.terrain.amplitude,0.0f,12.0f);
        ImGui::SliderFloat("Frequency",&scene.terrain.frequency,0.01f,0.15f);
        ImGui::SliderFloat("Lacunarity",&scene.terrain.lacunarity,1.5f,3.0f);
        ImGui::SliderFloat("Gain",&scene.terrain.gain,0.3f,0.8f);
        ImGui::SliderInt("Octaves",&scene.terrain.octaves,1,8);
        ImGui::SliderFloat("Ridge mix",&scene.terrain.ridgeMix,0.0f,1.0f);
        ImGui::SliderFloat("Water level",&scene.terrain.waterLevel,0.0f,3.0f);
        ImGui::Separator(); ImGui::Text("Sky");
        ImGui::ColorEdit3("Zenith",&scene.sky.zenith.x);
        ImGui::ColorEdit3("Horizon",&scene.sky.horizon.x);
        ImGui::ColorEdit3("Sun color",&scene.sky.sunColor.x);
        ImGui::SliderFloat3("Sun dir",&scene.sky.sunDir.x,-1,1);
        ImGui::SliderFloat("Cloud cover",&scene.sky.cloudCover,0.0f,1.0f);
        ImGui::SliderFloat("Haze density",&scene.sky.hazeDensity,0.0f,0.05f);
        ImGui::ColorEdit3("Haze color",&scene.sky.hazeColor.x);
        ImGui::Separator(); ImGui::Text("Objects");
        for(int i=0;i<(int)scene.prims.size();i++){
            char label[64]; std::snprintf(label,sizeof(label),"Prim %d %s",i, scene.prims[i].isCSG?"CSG":(scene.prims[i].type==PrimType::Terrain?"Terrain":scene.prims[i].type==PrimType::Plane?"Plane":"Solid"));
            if(ImGui::Selectable(label, selPrim==i)) selPrim=i;
        }
        if(selPrim>=0 && selPrim<(int)scene.prims.size() && !scene.prims[selPrim].isCSG){
            auto& p=scene.prims[selPrim];
            ImGui::SliderFloat3("Center",&p.center.x,-15,15);
            ImGui::SliderFloat3("Size",&p.size.x,0.1f,6.0f);
            ImGui::SliderFloat("Rot Y",&p.rotY,-3.14f,3.14f);
            ImGui::SliderInt("Material",&p.material,0,std::max(0,(int)scene.materials.size()-1));
            ImGui::Checkbox("Water",&p.water);
            if(ImGui::Button("Delete prim")){ scene.prims.erase(scene.prims.begin()+selPrim); selPrim=-1; dirty=true; }
        }
        if(ImGui::Button("Add sphere")){ Prim p; p.type=PrimType::Sphere; p.center={0,1.5f,-5}; p.size={1,1,1}; scene.prims.push_back(p); dirty=true; }
        ImGui::SameLine(); if(ImGui::Button("Add box")){ Prim p; p.type=PrimType::Box; p.center={0,1.5f,-5}; p.size={1,1,1}; scene.prims.push_back(p); dirty=true; }
        ImGui::SameLine(); if(ImGui::Button("Add cylinder")){ Prim p; p.type=PrimType::Cylinder; p.center={0,1.5f,-5}; p.size={0.6f,2.0f,1}; scene.prims.push_back(p); dirty=true; }
        if(ImGui::Button("Add torus")){ Prim p; p.type=PrimType::Torus; p.center={0,1.5f,-5}; p.size={1.2f,0.35f,1}; scene.prims.push_back(p); dirty=true; }
        ImGui::SameLine(); if(ImGui::Button("Add cone")){ Prim p; p.type=PrimType::Cone; p.center={0,1.5f,-5}; p.size={0.8f,2.0f,1}; scene.prims.push_back(p); dirty=true; }
        if(scene.prims.size()>=2){
            int n=(int)scene.prims.size();
            if(ImGui::Button("CSG Union (last 2)")){ Prim p; p.isCSG=true; p.csgOp=CSGOp::Union; p.csgA=n-2; p.csgB=n-1; scene.prims.push_back(p); dirty=true; }
            ImGui::SameLine(); if(ImGui::Button("CSG Subtract")){ Prim p; p.isCSG=true; p.csgOp=CSGOp::Subtract; p.csgA=n-2; p.csgB=n-1; scene.prims.push_back(p); dirty=true; }
            ImGui::SameLine(); if(ImGui::Button("CSG Intersect")){ Prim p; p.isCSG=true; p.csgOp=CSGOp::Intersect; p.csgA=n-2; p.csgB=n-1; scene.prims.push_back(p); dirty=true; }
        }
        ImGui::Separator(); ImGui::Text("Materials");
        for(int i=0;i<(int)scene.materials.size();i++)
            if(ImGui::Selectable((std::string("Material ")+std::to_string(i)).c_str(), selMat==i)) selMat=i;
        if(selMat>=0 && selMat<(int)scene.materials.size()){
            auto& m=scene.materials[selMat];
            ImGui::ColorEdit3("Color",&m.color.x); ImGui::ColorEdit3("Color2",&m.color2.x);
            ImGui::SliderFloat("Diffuse",&m.diffuse,0.0f,1.0f);
            ImGui::SliderFloat("Specular",&m.specular,0.0f,1.0f);
            ImGui::SliderFloat("Shininess",&m.shininess,1.0f,256.0f);
            ImGui::SliderFloat("Reflectivity",&m.reflectivity,0.0f,1.0f);
            ImGui::SliderFloat("IOR (0=opaque)",&m.ior,0.0f,2.5f);
            ImGui::SliderFloat("Tex scale",&m.texScale,0.05f,4.0f);
            ImGui::SliderFloat("Bump",&m.bump,0.0f,1.0f);
            const char* texNames[]={"Solid","Checker","Marble","Granite","Wood","Brick","Gradient","Noise3D","Stripes"};
            int ti=(int)m.tex; if(ImGui::Combo("Texture",&ti,texNames,9)) m.tex=(TexType)ti;
        }
        ImGui::Separator(); ImGui::Text("Scene file");
        ImGui::InputText("Save path",savePath,sizeof(savePath));
        if(ImGui::Button("Save")){ saveScene(savePath,scene); dirty=true; }
        ImGui::InputText("Load path",loadPath,sizeof(loadPath));
        if(ImGui::Button("Load")){ Scene loaded; if(loadScene(loadPath,loaded)){ scene=loaded; dirty=true; } }
        ImGui::End();

        ImGui::Begin("Viewport");
        if(texInit) ImGui::Image((ImTextureID)(intptr_t)tex, ImVec2((float)viewW,(float)viewH));
        ImGui::End();
        ImGui::Render();
        int dw,dh; glfwGetFramebufferSize(win,&dw,&dh);
        glViewport(0,0,dw,dh);
        glClearColor(0.1f,0.1f,0.12f,1.0f); glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(win);
    }
    ImGui_ImplOpenGL2_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(win);
    glfwTerminate();
    return 0;
}
#endif

int main(int argc, char** argv){
    bool headless=false; int preset=0, w=640, h=360, frames=0, ssaaOverride=0;
    double fps=24.0; std::string out="output.png";
    for(int i=1;i<argc;i++){
        std::string a=argv[i];
        auto next=[&]()->std::string{ return (i+1<argc)? argv[++i] : std::string{}; };
        if(a=="--headless") headless=true;
        else if(a=="--preset") preset=std::stoi(next());
        else if(a=="--width") w=std::stoi(next());
        else if(a=="--height") h=std::stoi(next());
        else if(a=="--out") out=next();
        else if(a=="--frames") frames=std::stoi(next());
        else if(a=="--fps") fps=std::stod(next());
        else if(a=="--ssaa") ssaaOverride=std::stoi(next());
        else if(a=="--help"||a=="-h"){
            std::printf("Usage: thryce --headless --preset <0..7> --width <W> --height <H> --out <path.png> [--frames <N> --fps <F> --out <dir>] [--ssaa <1..4>]\n");
            return 0;
        } else { std::fprintf(stderr,"unknown argument: %s\n",a.c_str()); return 1; }
    }
    if(headless) return runHeadless(preset,w,h,out,frames,fps,ssaaOverride);
#ifdef THRYCE_NO_GUI
    std::fprintf(stderr,"GUI not built; use --headless\n"); return 1;
#else
    return runGUI();
#endif
}
