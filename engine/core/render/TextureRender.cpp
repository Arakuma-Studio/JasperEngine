// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TextureRender.h"
#include "Engine.h"
#include "Log.h"
#include "render/SystemRender.h"
#include "texture/TextureData.h"

#include <algorithm>
#include <mutex>
#include <set>

using namespace jasperengine;

TextureRender::TextureRender(){
 }

TextureRender::TextureRender(const TextureRender& rhs) = default;

TextureRender& TextureRender::operator=(const TextureRender& rhs) = default;

TextureRender::~TextureRender(){
    //Cannot destroy because its a handle
}

bool TextureRender::createTexture(
                const std::string& label, int width, int height,
                ColorFormat colorFormat, TextureType type, int numFaces, void* data[], size_t size[], 
                TextureFilter minFilter, TextureFilter magFilter, TextureWrap wrapU, TextureWrap wrapV){
    if (Engine::isViewLoaded() && !isCreated())
        return backend.createTexture(label, width, height, colorFormat, type, numFaces, data, size, minFilter, magFilter, wrapU, wrapV);
    else
        return false;
}

size_t TextureRender::levelsOverLimit(int width, int height, int limit){
    size_t levels = 0;
    while (limit > 0 && std::max(mipDimension(width, (int)levels), mipDimension(height, (int)levels)) > limit)
        levels++;
    return levels;
}

bool TextureRender::firstOverLimit(const std::string& label, int width, int height, bool refused){
    static std::mutex mutex;
    static std::set<std::string> told;
    std::lock_guard<std::mutex> lock(mutex);
    return told.insert(label + "|" + std::to_string(width) + "x" + std::to_string(height) + (refused ? "|refused" : "")).second;
}

bool TextureRender::createTextureLevels(const std::string& label, TextureType type, GpuTextureFormat format,
                                        int width, int height, int numFaces, std::span<const TextureLevel> levels,
                                        TextureFilter minFilter, TextureFilter magFilter, TextureWrap wrapU, TextureWrap wrapV,
                                        bool regionUpdates){
    if (!Engine::isViewLoaded() || isCreated())
        return false;
    // a texture larger than the device takes (a phone's 4096) starts at its first mip that fits: as
    // it is, the graphics API refuses it and what draws with it is black
    const RenderFeatures& features = SystemRender::getDeviceFeatures();
    const int limit = type == TextureType::TEXTURE_CUBE ? features.maxTextureSizeCube : features.maxTextureSize2D;
    if (const size_t dropped = levelsOverLimit(width, height, limit); dropped > 0){
        const bool refused = dropped >= levels.size();
        const bool tell = firstOverLimit(label, width, height, refused);
        if (refused){
            if (tell) Log::error("Texture '%s': %i x %i is larger than this device's limit of %i and it has no smaller mip to use instead: "
                                 "lower its Max Size or generate its mip maps", label.c_str(), width, height, limit);
            return false;
        }
        const int fullWidth = width, fullHeight = height;
        width = mipDimension(width, (int)dropped);
        height = mipDimension(height, (int)dropped);
        levels = levels.subspan(dropped);
        if (tell) Log::warn("Texture '%s': %i x %i is larger than this device's limit of %i, so it is drawn at %i x %i",
                            label.c_str(), fullWidth, fullHeight, limit, width, height);
    }
    if (!backend.createTextureLevels(label, type, format, width, height, numFaces, levels, minFilter, magFilter, wrapU, wrapV, regionUpdates))
        return false;
    gpuFormat = format;
    levelCount = (int)levels.size();
    gpuBytes = 0;
    for (const TextureLevel& level : levels)
        gpuBytes += level.size;
    return true;
}

bool TextureRender::createTexture3D(const std::string& label, int width, int height, int depth, const void* data, size_t size,
                                    TextureFilter filter, TextureWrap wrap){
    return backend.createTexture3D(label, width, height, depth, data, size, filter, wrap);
}

bool TextureRender::createTextureCubeWithMips(
                const std::string& label, int width,
                ColorFormat colorFormat, int numMipmaps, void* data[], size_t size[],
                TextureFilter minFilter, TextureFilter magFilter, TextureWrap wrapU, TextureWrap wrapV){
    if (Engine::isViewLoaded() && !isCreated())
        return backend.createTextureCubeWithMips(label, width, colorFormat, numMipmaps, data, size, minFilter, magFilter, wrapU, wrapV);
    else
        return false;
}

bool TextureRender::createFramebufferTexture(
                TextureType type, bool depth, bool shadowMap, int width, int height,
                TextureFilter minFilter, TextureFilter magFilter, TextureWrap wrapU, TextureWrap wrapV,
                ColorFormat colorFormat, int sampleCount, bool depthStencil, bool resolve, int numMipmaps){
    if (Engine::isViewLoaded() && !isCreated())
        return backend.createFramebufferTexture(type, depth, shadowMap, width, height, minFilter, magFilter, wrapU, wrapV, colorFormat,
                                                sampleCount, depthStencil, resolve, numMipmaps);
    else
        return false;
}

bool TextureRender::createDynamicTexture(const std::string& label, int width, int height){
    return Engine::isViewLoaded() && !isCreated() &&
        backend.createDynamicTexture(label, width, height);
}

bool TextureRender::createDynamicTexture(const std::string& label, int width, int height,
                                         ColorFormat format, TextureFilter filter, TextureWrap wrap){
    return Engine::isViewLoaded() && !isCreated() &&
        backend.createDynamicTexture(label, width, height, format, filter, wrap);
}

bool TextureRender::createDynamicColorTexture(const std::string& label, int width, int height){
    return Engine::isViewLoaded() && !isCreated() &&
        backend.createDynamicColorTexture(label, width, height);
}

bool TextureRender::createDynamicMapTexture(const std::string& label, int width, int height,
                                            TextureFilter minFilter, TextureFilter magFilter, TextureWrap wrapU, TextureWrap wrapV){
    if (!Engine::isViewLoaded() || !backend.createDynamicMapTexture(label, width, height, minFilter, magFilter, wrapU, wrapV))
        return false;
    // in place of what was there (a file's mip chain): level 0 only from now on
    levelCount = 1;
    return true;
}

bool TextureRender::isDynamicMap() const{
    return backend.isDynamicMap();
}

bool TextureRender::takesRegions() const{
    return backend.takesRegions();
}

ColorFormat TextureRender::getUploadFormat() const{
    return backend.getUploadFormat();
}

bool TextureRender::updateRegions(std::span<const TextureRegion> regions, const void* data, size_t size){
    return backend.updateRegions(regions, data, size);
}

bool TextureRender::updateTexture(const void* data, size_t size){
    return backend.updateTexture(data, size);
}

bool TextureRender::isUpdatedThisFrame() const{
    return backend.isUpdatedThisFrame();
}

uint64_t TextureRender::getRepeatedUpdateCount(){
    return SokolTexture::getRepeatedUpdateCount();
}

bool TextureRender::createAliasView(const TextureRender& source, const char* label){
    return backend.createAliasView(source.backend, label);
}

void TextureRender::destroyTexture(){
    backend.destroyTexture();
    transparent = false;
    gpuFormat = GpuTextureFormat::RGBA8;
    levelCount = 1;
    gpuBytes = 0;
}

void TextureRender::setTransparent(bool transparent){
    this->transparent = transparent;
}

bool TextureRender::isTransparent() const{
    return transparent;
}

GpuTextureFormat TextureRender::getGpuFormat() const{
    return gpuFormat;
}

int TextureRender::getLevelCount() const{
    return levelCount;
}

uint64_t TextureRender::getGpuBytes() const{
    return gpuBytes;
}

uint32_t TextureRender::getGLHandler() const{
    return backend.getGLHandler();
}

const void* TextureRender::getMetalHandler() const{
    return backend.getMetalHandler();
}

const void* TextureRender::getD3D11Handler() const{
    return backend.getD3D11Handler();
}

const void* TextureRender::getVulkanHandler() const{
    return backend.getVulkanHandler();
}

const void* TextureRender::getVulkanImageHandler() const{
    return backend.getVulkanImageHandler();
}

uint32_t TextureRender::getViewId() const{
    return backend.getViewId();
}

uint32_t TextureRender::getSamplingKey() const{
    return backend.getSamplingKey();
}

int TextureRender::getWidth() const{
    return backend.getWidth();
}

int TextureRender::getHeight() const{
    return backend.getHeight();
}

bool TextureRender::isViewValid(uint32_t viewId){
    return SokolTexture::isViewValid(viewId);
}

bool TextureRender::isCreated(){
    return backend.isCreated();
}
