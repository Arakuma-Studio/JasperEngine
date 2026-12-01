// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "vfx/VfxTitleSource.h"

#include "texture/Texture.h"

#if JASPERENGINE_TITLE_ART
#include "io/FileData.h"
#include "render/TextureRender.h"
#include "titleanim/TitleAnimDataIO.h"
#include "titleanim/TitleAnimPlayer.h"
#include "titleanim/TitleAnimTypes.h"
#include "util/TitleArtBakeInfo.h"

#include <algorithm>
#include <map>
#include <vector>
#endif

using namespace jasperengine;

#if JASPERENGINE_TITLE_ART

namespace ta = jasperengine::titleanim;

namespace {

    bool vfxTitleFileExists(const std::string& path){
        if (path.empty())
            return false;
        FileData* file = FileData::newFile(path.c_str());
        const bool exists = file != nullptr && file->length() > 0;
        delete file;
        return exists;
    }

    // a texture whose GPU image exists now (loading it on the first ask)
    bool vfxTitleTextureReady(Texture& texture){
        TextureRender* render = texture.getRender();
        return render && render->isCreated();
    }

}

// What TitleArtSystem keeps for a Baked title (TitleArtSystem::resolve and loadAnimations), held
// without a component: the bake, the animations' library and their flipbook pages
struct vfx::VfxTitleSource::Impl {
    std::string path;
    TitleArtBakeInfo bake;
    bool hasFrame = false;
    Texture bakeTexture;
    float bakeAspect = 1.0f;
    ta::TitleAnimPlayer player;
    std::map<std::string, std::vector<Texture>> flipbookPages;
    double liveRest[(size_t)ta::TitleField::Count] = {};
};

bool vfx::VfxTitleSource::isBuilt(){
    return true;
}

vfx::VfxTitleSource::VfxTitleSource(): impl(std::make_unique<Impl>()){
}

vfx::VfxTitleSource::~VfxTitleSource() = default;

std::unique_ptr<vfx::VfxTitleSource> vfx::VfxTitleSource::create(const std::string& titlePath, std::string* error){
    if (titlePath.empty()){
        if (error)
            *error = "no title is set";
        return nullptr;
    }
    std::unique_ptr<VfxTitleSource> source(new VfxTitleSource());
    Impl& d = *source->impl;
    d.path = titlePath;

    // the bake: the sidecar's main output, else the default PNG beside the title
    std::string bakePath;
    std::string sidecarError;
    if (TitleArtBakeInfo::load(titleArtSidecarPath(titlePath), d.bake, sidecarError)){
        const TitleArtBakeOutput* main = d.bake.output("main");
        if (!main)
            main = d.bake.firstOutput("all");
        if (!main && !d.bake.outputs.empty())
            main = &d.bake.outputs.front();
        if (main){
            bakePath = titleArtSiblingPath(titlePath, main->file);
            if (main->width > 0 && main->height > 0)
                d.bakeAspect = (float)main->width / (float)main->height;
        }
        d.hasFrame = !d.bake.frame.empty();
        if (d.hasFrame)
            d.bakeAspect = (float)d.bake.frame.width / (float)d.bake.frame.height;
    }else{
        const std::string fallback = titleArtSiblingPath(titlePath, titleArtDefaultBakeFile(titlePath));
        if (vfxTitleFileExists(fallback))
            bakePath = fallback;
    }
    if (bakePath.empty()){
        if (error)
            *error = titlePath + " has no bake (" + titleArtDefaultBakeFile(titlePath) + "): bake it in the Title Designer";
        return nullptr;
    }
    d.bakeTexture.setPath(bakePath);

    // the animations its bake wrote: title tracks and flipbooks (a title without them shows its still)
    auto library = std::make_shared<ta::TitleAnimLibrary>();
    ta::TitleAnimData data;
    std::string animError;
    if (ta::loadAnimData(ta::titleAnimDataPath(titlePath), data, nullptr, &animError)){
        library->defaultName = data.defaultName;
        for (ta::TitleAnimDataEntry& entry : data.animations){
            if (!entry.compiled.flipbook.empty()){
                std::vector<Texture>& pages = d.flipbookPages[entry.compiled.id];
                for (const ta::FlipbookPage& page : entry.compiled.flipbook.pages){
                    Texture texture;
                    texture.setPath(titleArtSiblingPath(titlePath, page.file));
                    pages.push_back(std::move(texture));
                }
            }
            library->animations.push_back(std::move(entry.compiled));
        }
    }
    d.player.setLibrary(std::move(library));
    d.liveRest[(size_t)ta::TitleField::TintColor] = 1.0;
    return source;
}

bool vfx::VfxTitleSource::frameAt(const std::string& animation, double time, VfxTitleFrame& out){
    Impl& d = *impl;
    out = VfxTitleFrame();
    out.aspect = d.bakeAspect;

    const ta::TitleAnimLibrary* library = d.player.library().get();
    const std::string& name = !animation.empty() ? animation : (library ? library->defaultName : animation);
    if (library && !name.empty() && library->find(name) && d.player.sample(name, std::max(0.0, time))){
        ta::TitlePoseSummary pose;
        d.player.summary(d.liveRest, pose);
        out.scale = Vector2((float)(pose.scale * pose.stretch[0]), (float)(pose.scale * pose.stretch[1]));
        out.rotation = (float)pose.rotation;
        out.opacity = (float)std::min(1.0, std::max(0.0, pose.opacity));

        int next = -1;
        float blend = 0.0f;
        const int frame = d.player.flipbookFrame(&next, &blend);
        const ta::PlayingAnimation* base = d.player.baseAnimation();
        if (frame >= 0 && base && base->animation){
            const ta::CompiledFlipbook& flipbook = base->animation->flipbook;
            auto pages = d.flipbookPages.find(base->animation->id);
            const ta::FlipbookFrame& f = flipbook.frames[(size_t)frame];
            if (pages != d.flipbookPages.end() && f.page >= 0 && (size_t)f.page < pages->second.size() &&
                    (size_t)f.page < flipbook.pages.size()){
                Texture& page = pages->second[(size_t)f.page];
                // until the page is on the GPU the still shows (as a Title Art Renderer does)
                if (vfxTitleTextureReady(page)){
                    const ta::FlipbookPage& info = flipbook.pages[(size_t)f.page];
                    const float pw = (float)std::max(1, info.width);
                    const float ph = (float)std::max(1, info.height);
                    out.texture = &page;
                    out.uvRect = Vector4((float)f.x / pw, (float)f.y / ph, (float)flipbook.pixelWidth / pw, (float)flipbook.pixelHeight / ph);
                    if (flipbook.frameWidth > 0 && flipbook.frameHeight > 0)
                        out.aspect = (float)flipbook.frameWidth / (float)flipbook.frameHeight;
                    return true;
                }
            }
        }
    }
    if (!vfxTitleTextureReady(d.bakeTexture))
        return false;
    out.texture = &d.bakeTexture;
    if (!d.hasFrame && d.bakeTexture.getHeight() > 0)
        out.aspect = (float)d.bakeTexture.getWidth() / (float)d.bakeTexture.getHeight();
    return true;
}

#else

struct vfx::VfxTitleSource::Impl {
};

bool vfx::VfxTitleSource::isBuilt(){
    return false;
}

vfx::VfxTitleSource::VfxTitleSource(): impl(std::make_unique<Impl>()){
}

vfx::VfxTitleSource::~VfxTitleSource() = default;

std::unique_ptr<vfx::VfxTitleSource> vfx::VfxTitleSource::create(const std::string& titlePath, std::string* error){
    if (error)
        *error = "this player has no titleart module: the Lettering of " + titlePath + " is not drawn";
    return nullptr;
}

bool vfx::VfxTitleSource::frameAt(const std::string& animation, double time, VfxTitleFrame& out){
    (void)animation;
    (void)time;
    out = VfxTitleFrame();
    return false;
}

#endif
