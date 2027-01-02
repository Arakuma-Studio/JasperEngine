// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// S41's web test project (docs/specs/S41-pixel-perfect-camera.md AC13, R16): a 2D scene whose main
// camera has a Pixel Perfect Camera at 320 x 180, with a sprite at a half-pixel position. Once the
// layout is made it logs the pixel ratio and the base resolution; the gate
// (WEB_PROJECT=pixel-perfect tools/build.sh web, GATE=pixel-perfect tools/build.sh web-gate) runs it
// at a device pixel ratio of 3 and checks that the canvas backing store is its CSS size times the
// ratio and that the browser draws it pixelated, so the integer scale is over physical pixels.
//
// The first frames have no Pixel Perfect Camera, and a canvas at its CSS size: Screen.uiScale and
// Screen.dpi are of the canvas's pixels in both views, so the logical size stays the same, and a
// square of 72 points under Constant Physical Size is 96 CSS pixels wide at every ratio
// (GATE=pixel-perfect-ratio-1 runs the same build at a ratio of 1). ?canvas_only keeps the first view.
//
// GATE=pixel-perfect-keyboard and pixel-perfect-keyboard-ratio-1 open an on-screen keyboard over
// 40 % of the canvas: Screen.keyboardArea covers that share at both ratios, and still does once the
// component is off and the canvas has its CSS size again.

#include "JasperEngine.h"

#include <cmath>
#include <cstdlib>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

using namespace jasperengine;

Scene scene;
Camera sceneCamera(&scene);
Sprite hero(&scene);
Scene hud;
Camera hudCamera(&hud);
Image inch(&hud);

namespace {

    std::vector<uint8_t> heroPixels;
    std::vector<uint8_t> redPixels;
    bool logged = false;
    int frame = 0;
    int logicalWidth = 0;

    // CSS pixels of one canvas pixel, as the page has them
    double cssPerPixel(){
#ifdef __EMSCRIPTEN__
        return EM_ASM_DOUBLE({
            const canvas = document.querySelector("canvas");
            return canvas.getBoundingClientRect().width / canvas.width;
        });
#else
        return 1.0;
#endif
    }

    bool canvasOnly(){
#ifdef __EMSCRIPTEN__
        return EM_ASM_INT({ return location.search.indexOf("canvas_only") >= 0 ? 1 : 0; }) != 0;
#else
        return false;
#endif
    }

    int logScale(const char* view){
        const int logical = (int)std::lround(Screen::getWidth() / Screen::getUIScale());
        Log::print("[gate] screen_scale %s uiScale %.2f dpi %.0f", view, Screen::getUIScale(), Screen::getDpi());
        Log::print("[gate] physical_size %s 72 points are %.0f css px", view, inch.getWidth() * hud.getCanvasScale().scaleFactor * cssPerPixel());
        return logical;
    }

}

JASPERENGINE_INIT void init(){
    Engine::setCanvasSize(320, 180);
    Engine::setScene(&scene);
    scene.setBackgroundColor(0.10f, 0.11f, 0.14f);
    Engine::onUpdate.add("keyboardGate", [](){
        static int frames = 0;
        const Rect keyboard = Screen::getKeyboardAreaPixels();
        if (!logged || keyboard.getHeight() <= 0.0f || ++frames > 10) return;
        const float percent = 100.0f / System::instance().getScreenHeight();
        if (frames == 1 || frames == 10)
            Log::print("[gate] keyboard %s from %.0f %% over %.0f %%", frames == 1 ? "pixel_perfect" : "canvas",
                       keyboard.getY() * percent, keyboard.getHeight() * percent);
        if (frames == 1) PixelPerfectCamera(&scene, sceneCamera.getEntity()).setEnabled(false);
    });

    sceneCamera.setType(CameraType::CAMERA_ORTHO);
    sceneCamera.activate();

    // a red square of one inch in the middle, in UI units of one point
    hudCamera.setType(CameraType::CAMERA_UI);
    hudCamera.activate();
    CanvasScalerSettings physical;
    physical.mode = UIScaleMode::ConstantPhysicalSize;
    physical.physicalUnit = PhysicalUnit::Points;
    hud.setCanvasScaler(physical);
    hud.setCanvasScalerUseProjectDefault(false);
    redPixels = {230, 30, 30, 255};
    inch.setTexture("pixel-perfect|red", TextureData(1, 1, 4, ColorFormat::RGBA, 4, redPixels.data()));
    inch.setSize(72, 72);
    inch.setAnchorPreset(AnchorPreset::CENTER);
    Engine::addSceneLayer(&hud);

    // a 16 x 16 checker: any resampling of the image would blend its texels
    heroPixels.resize(16 * 16 * 4);
    for (int y = 0; y < 16; y++){
        for (int x = 0; x < 16; x++){
            uint8_t* p = &heroPixels[(size_t)(y * 16 + x) * 4];
            const bool light = ((x + y) & 1) == 0;
            p[0] = light ? 240 : 40;
            p[1] = light ? 200 : 60;
            p[2] = light ? 80 : 160;
            p[3] = 255;
        }
    }
    hero.setTexture("pixel-perfect|hero", TextureData(16, 16, 16 * 16 * 4, ColorFormat::RGBA, 4, heroPixels.data()));
    hero.setSize(16, 16);
    hero.setPosition(100.5f, 60.25f, 0.0f);

    Engine::onUpdate.add("pixelPerfectGate", [](){
        if (logged) return;
        frame++;
        if (frame < 10) return;
        if (frame == 10){
            logicalWidth = logScale("canvas");
            if (canvasOnly()){
                logged = true;
                return;
            }
            PixelPerfectCamera pixelPerfect(&scene, sceneCamera.getEntity());
            pixelPerfect.setReferenceResolution(Vector2(320.0f, 180.0f));
        }
        // (the canvas takes the new size on the next frame)
        if (frame < 15) return;
        PixelPerfectCamera camera(&scene, sceneCamera.getEntity());
        if (camera.getPixelRatio() < 1) return;
        const Vector2 base = camera.getBaseResolution();
        logged = true;
        Log::print("[gate] pixel_perfect k %d base %dx%d", camera.getPixelRatio(), (int)base.x, (int)base.y);
        const int logical = logScale("pixel_perfect");
        Log::print("[gate] screen_scale logical size %s", std::abs(logical - logicalWidth) <= 1 ? "kept" : "changed");
    });
}
