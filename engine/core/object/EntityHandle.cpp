// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "EntityHandle.h"

using namespace jasperengine;

EntityHandle::EntityHandle(Scene* scene){
    this->scene = scene;
    this->entity = scene->createEntity();
    this->entityOwned = true;
    this->sceneLifetime = scene->getLifetime();
    this->sceneUnloads = scene->getUnloadCount();
}

EntityHandle::EntityHandle(Scene* scene, Entity entity){
    this->scene = scene;
    this->entity = entity;
    this->entityOwned = false;
    if (scene){
        this->sceneLifetime = scene->getLifetime();
        this->sceneUnloads = scene->getUnloadCount();
    }
}

// The entity goes with its owning handle, unless the scene went first: it destroyed the
// entity with the others, and its pointer is dangling.
EntityHandle::~EntityHandle(){
    if (ownsLiveEntity())
        scene->destroyEntity(entity);
}

bool EntityHandle::ownsLiveEntity() const{
    return entityOwned && hasLiveScene() && scene->isEntityCreated(entity);
}

// A copy is stamped with its scene's unload count of now, not the one its source was made at: a
// handle reaches Lua as a copy (a pushed value), and one the engine, the editor or a test holds in
// C++ across a Play stop (the editor plays the same Scene again; an HTML UI document's handle) is
// pushed to the next Play's scripts, which must find it live. A handle a script kept is the copy
// made when it was pushed, and Lua never copies it again, so it stays stale (hasLoadedScene)
uint32_t EntityHandle::unloadsForCopy() const{
    return hasLiveScene() ? scene->getUnloadCount() : sceneUnloads;
}

// Copies are non-owning observers: at most one handle may own an entity, otherwise the
// owned entity would be destroyed (and its sub-resources cleared) more than once. Use a
// move when you want to transfer ownership.
EntityHandle::EntityHandle(const EntityHandle& rhs){
    scene = rhs.scene;
    entity = rhs.entity;
    entityOwned = false;
    sceneLifetime = rhs.sceneLifetime;
    sceneUnloads = rhs.unloadsForCopy();
}

EntityHandle& EntityHandle::operator=(const EntityHandle& rhs){
    if (this != &rhs){
        scene = rhs.scene;
        entity = rhs.entity;
        entityOwned = false;
        sceneLifetime = rhs.sceneLifetime;
        sceneUnloads = rhs.unloadsForCopy();
    }

    return *this;
}

// Moves transfer ownership: the source is left as a non-owning observer (of the same scene)
// so only the destination destroys the entity.
EntityHandle::EntityHandle(EntityHandle&& rhs) noexcept{
    scene = rhs.scene;
    entity = rhs.entity;
    entityOwned = rhs.entityOwned;
    sceneLifetime = rhs.sceneLifetime;
    sceneUnloads = rhs.unloadsForCopy();
    rhs.entityOwned = false;
}

EntityHandle& EntityHandle::operator=(EntityHandle&& rhs) noexcept{
    if (this != &rhs){
        scene = rhs.scene;
        entity = rhs.entity;
        entityOwned = rhs.entityOwned;
        sceneLifetime = rhs.sceneLifetime;
        sceneUnloads = rhs.unloadsForCopy();
        rhs.entityOwned = false;
    }

    return *this;
}

Scene* EntityHandle::getScene() const{
    return hasLiveScene() ? scene : nullptr;
}

Entity EntityHandle::getEntity() const{
    return entity;
}

bool EntityHandle::hasLiveScene() const{
    return scene && !sceneLifetime.expired();
}

bool EntityHandle::hasLoadedScene() const{
    return hasLiveScene() && scene->getUnloadCount() == sceneUnloads;
}

Scene* EntityHandle::getLoadedScene() const{
    return hasLoadedScene() ? scene : nullptr;
}

bool EntityHandle::existsInLoadedScene() const{
    return hasLoadedScene() && entity != NULL_ENTITY && scene->isEntityCreated(entity);
}

bool EntityHandle::exists() const{
    return hasLiveScene() && entity != NULL_ENTITY && scene->isEntityCreated(entity);
}

EntityHandle::operator bool() const{
    return exists();
}

void EntityHandle::setName(const std::string& name){
    scene->setEntityName(entity, name);
}

std::string EntityHandle::getName() const{
    return scene->getEntityName(entity);
}

void EntityHandle::setActive(bool active){
    scene->setEntityActive(entity, active);
}

bool EntityHandle::isActive() const{
    return scene->isEntityActive(entity);
}

bool EntityHandle::isActiveInHierarchy() const{
    return scene->isEntityActiveInHierarchy(entity);
}

void EntityHandle::setTag(const std::string& tag){
    // Unity refuses a tag missing from Project Settings > Tags and Layers
    if (!TagManager::isTagDefined(tag)){
        Log::error("Tag: %s is not defined.", tag.c_str());
        return;
    }
    scene->setEntityTag(entity, tag);
}

std::string EntityHandle::getTag() const{
    return scene->getEntityTag(entity);
}

bool EntityHandle::compareTag(const std::string& tag) const{
    if (!TagManager::isTagDefined(tag)){
        Log::error("Tag: %s is not defined.", tag.c_str());
        return false;
    }
    return scene->getEntityTag(entity) == tag;
}

void EntityHandle::setLayer(int layer){
    if (layer < 0 || layer >= MAX_LAYERS){
        Log::error("A GameObject can only be in one layer. The layer needs to be in the range [0...31]");
        return;
    }
    scene->setEntityLayer(entity, layer);
}

int EntityHandle::getLayer() const{
    return scene->getEntityLayer(entity);
}

bool EntityHandle::isEntityOwned() const{
    return entityOwned;
}

void EntityHandle::rebind(Scene* scene, Entity entity){
    this->scene = scene;
    this->entity = entity;
    sceneLifetime = scene ? scene->getLifetime() : std::weak_ptr<char>();
    sceneUnloads = scene ? scene->getUnloadCount() : 0;
}

void EntityHandle::setEntityOwned(bool entityOwned){
    this->entityOwned = entityOwned;
}