// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "input/InputRecorder.h"
#include <cmath>
#include "object/spline/Spline.h"
#include "object/spline/SplineAnimate.h"
#include "object/spline/SplineExtrude.h"
#include "object/spline/SplineInstantiate.h"
#include <unordered_map>
#include <unordered_set>
#include "LuaBinding.h"
#include "log/Logger.h"
#include "diag/HangWatchdog.h"
#include "LuaWatchdog.h"
#include "util/SubscriptionOwnerIndex.h"
#include "script/AsyncOwner.h"
#include "shader/ShaderManifest.h"
#include "asset/AssetMap.h"
#include "math/Vector3.h"
#include "math/Vector4.h"

#include "Log.h"
#include "memory/MemoryStats.h"
#include "debug/DebugOverlay.h"
#include "System.h"
#include "Engine.h"
#include "Scene.h"
#include "SceneManager.h"
#include "manager/ObjectManager.h"
#include "component/ScriptComponent.h"
#include "ScriptProperty.h"
#include "DataAsset.h"
#include "LuaReload.h"
#include "ScriptScheduler.h"
#include "ScriptEvent.h"
#include "LuaHooks.h"
#include "debug/EventTrace.h"
#include "ScriptMessages.h"
#include "util/FunctionSubscribe.h"
#include "util/CrashHook.h"
#include "ScriptRuntime.h"
#include "object/EntityHandle.h"
#include "object/GameObject.h"
#include "object/Mesh.h"
#include "object/Primitive.h"
#include "object/Lattice.h"
#include "object/Mirror.h"
#include "object/Model.h"
#include "object/MeshPolygon.h"
#include "object/Points.h"
#include "object/LineRenderer.h"
#include "object/TrailRenderer.h"
#include "object/ui/CanvasGroup.h"
#include "object/Sprite.h"
#include "object/Terrain.h"
#include "object/Tilemap.h"
#include "object/tilemap/Grid.h"
#include "object/tilemap/TilemapLayer.h"
#include "object/Light.h"
#include "object/Light2D.h"
#include "object/ShadowCaster2D.h"
#include "object/CapsuleShadowCaster.h"
#include "object/Camera.h"
#include "object/Bone.h"
#include "object/environment/Fog.h"
#include "object/FluidSimulation.h"
#include "object/environment/ReflectionProbe.h"
#include "object/environment/Skybox.h"
#include "object/sound/AudioSource.h"
#include "object/ui/RectTransform.h"
#include "object/ui/LayoutGroup.h"
#include "object/ui/Polygon.h"
#include "object/ui/Text.h"
#include "object/ui/Image.h"
#include "object/ui/Button.h"
#include "object/ui/Panel.h"
#include "object/ui/Scrollbar.h"
#include "object/ui/Progressbar.h"
#include "object/ui/InputField.h"
#include "object/ui/OnScreenControls.h"
#if JASPERENGINE_VOXEL
#include "object/voxel/VoxelVolume.h"
#endif
#if JASPERENGINE_HTMLUI
#include "object/ui/UIDocument.h"
#endif
#include "subsystem/UIDocumentSystem.h"
#ifdef JASPERENGINE_PHYSICS_2D
#include "object/physics/Rigidbody2D.h"
#include "object/physics/Joint2D.h"
#include "object/physics/CharacterController2D.h"
#endif
#ifdef JASPERENGINE_PHYSICS_3D
#include "object/physics/Rigidbody.h"
#include "object/physics/Joint3D.h"
#include "object/physics/ControllerColliderHit.h"
#include "object/physics/CharacterController.h"
#endif
#include "action/Action.h"
#include "action/Tween.h"
#include "action/AlphaTween.h"
#include "action/ColorTween.h"
#include "action/PositionTween.h"
#include "action/RotationTween.h"
#include "action/ScaleTween.h"
#include "action/Animation.h"
#include "object/ParticleSystem.h"
#include "action/SpriteAnimation.h"
#include "action/keyframe/KeyframeTracks.h"
#include "action/keyframe/MorphTracks.h"
#include "action/keyframe/LatticeTracks.h"
#include "action/keyframe/RotateTracks.h"
#include "action/keyframe/ScaleTracks.h"
#include "action/keyframe/TranslateTracks.h"

#include "lua.hpp"

#include "LuaBridge.h"
#include "LuaBridgeAddon.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <locale>
#include <mutex>
#include <set>
#include <thread>
#include <vector>
#include <memory>

#include "profiler/Profile.h"
#include "pixelart/HitStop.h"

#if defined(__linux__) && !defined(__ANDROID__)
#include <execinfo.h>
#include <unistd.h>
#endif

using namespace jasperengine;



lua_State *LuaBinding::luastate = NULL;
uint64_t LuaBinding::luastateGeneration = 0;

// modules the engine itself loads, anything after this is project code
static std::set<std::string> baselineLuaModules;
static unsigned int luaPreviewDepth = 0;
static int luaPreviewContextKey = LUA_NOREF;
static const char luaPreviewEnvironmentKey = 0;

// require() reads this registry table, package.loaded is only an alias to it
static void collectLoadedModuleNames(lua_State* L, std::set<std::string>& out){
    lua_getfield(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);

    lua_pushnil(L);
    while (lua_next(L, -2) != 0) {
        // lua_tostring on a number key would break the traversal
        if (lua_type(L, -2) == LUA_TSTRING) {
            out.insert(lua_tostring(L, -2));
        }
        lua_pop(L, 1);
    }

    lua_pop(L, 1);
}


// ---- the owner thread of the state (see LuaBinding::getLuaState)

namespace {
    std::atomic<std::thread::id> luaThread{};
    std::atomic<int> luaThreadCheck{static_cast<int>(LuaBinding::ThreadCheck::Report)};
    std::atomic<size_t> offThreadLuaUses{0};
    // luaL_newstate's allocator, which the checking one forwards to
    lua_Alloc baseLuaAlloc = nullptr;

    // the engine's global names, taken when the state is made
    std::mutex engineGlobalNamesMutex;
    std::vector<std::string> engineGlobalNames;

    void reportOffThreadLuaUse(){
        const size_t uses = offThreadLuaUses.fetch_add(1, std::memory_order_relaxed);
        const bool abortHere = luaThreadCheck.load(std::memory_order_relaxed) == static_cast<int>(LuaBinding::ThreadCheck::Abort);
        if (uses > 0 && !abortHere)
            return;
        std::fprintf(stderr, "[JasperEngine] the engine's Lua state was used from a thread other than its own "
                             "(Lua states are not thread-safe: run that work on the main thread)%s\n",
                             abortHere ? "; aborting (JASPER_LUA_THREAD_CHECK=abort)" : "");
#if defined(__linux__) && !defined(__ANDROID__)
        void* frames[64];
        const int count = backtrace(frames, 64);
        backtrace_symbols_fd(frames, count, STDERR_FILENO);
#endif
        std::fflush(stderr);
        if (abortHere){
            // not a SIGABRT a crash guard (callWithCrashGuard) or crash reporter would catch
            std::signal(SIGABRT, SIG_DFL);
            std::abort();
        }
    }

    // for uses that allocate nothing (a field read, a float's write): the allocator's check below
    // cannot see them
    void checkLuaThread(){
#ifndef NO_THREAD_SUPPORT
        if (std::this_thread::get_id() != luaThread.load(std::memory_order_relaxed))
            reportOffThreadLuaUse();
#endif
    }

    // the Lua heap in the memory stats (get_memory_stats, Jobs & Memory)
    memory::TrackedBytes& luaHeapBytes(){
        static auto* tracked = new memory::TrackedBytes("Lua.Heap", memory::Residency::Cpu);
        return *tracked;
    }

    void* threadCheckedLuaAlloc(void* ud, void* ptr, size_t osize, size_t nsize){
#ifndef NO_THREAD_SUPPORT
        if (std::this_thread::get_id() != luaThread.load(std::memory_order_relaxed))
            reportOffThreadLuaUse();
#endif
        void* result = baseLuaAlloc(ud, ptr, osize, nsize);
        // a new block's osize is its type tag, not a size
        const size_t oldSize = ptr ? osize : 0;
        if (nsize == 0 || result){
            if (nsize > oldSize)
                luaHeapBytes().add(nsize - oldSize, ptr ? 0 : 1);
            else if (oldSize > nsize)
                luaHeapBytes().subtract(oldSize - nsize, nsize == 0 ? 1 : 0);
        }
        return result;
    }

    std::vector<std::string> collectGlobalNames(lua_State* L){
        std::vector<std::string> names;
        lua_pushglobaltable(L);
        lua_pushnil(L);
        while (lua_next(L, -2) != 0) {
            if (lua_type(L, -2) == LUA_TSTRING) names.push_back(lua_tostring(L, -2));
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        std::sort(names.begin(), names.end());
        return names;
    }
}

// ---- a native crash a guard recovered inside a Lua call (CrashHook::runGuarded) unwound no pcall:
// the state is rolled back to where the guarded call began, or its C-call depth stays leaked and
// after a few such crashes every call fails with "C stack overflow" (#562)

namespace {
    struct GuardedLuaCall {
        lua_State* state;
        uint64_t generation;
        lua_Savepoint savepoint;
    };
    // the guarded calls in progress on the Lua thread, innermost last
    std::vector<GuardedLuaCall> guardedLuaCalls;

    // the call's place in guardedLuaCalls + 1, 0 off the Lua thread
    size_t enterGuardedLuaCall(){
        if (std::this_thread::get_id() != luaThread.load(std::memory_order_relaxed)) return 0;
        GuardedLuaCall call{LuaBinding::getLuaState(), LuaBinding::getLuaStateGeneration(), {}};
        if (call.state) lua_savepoint(call.state, &call.savepoint);
        guardedLuaCalls.push_back(call);
        return guardedLuaCalls.size();
    }

    void leaveGuardedLuaCall(size_t token, bool recovered){
        if (token == 0 || token > guardedLuaCalls.size()) return;
        const GuardedLuaCall call = guardedLuaCalls[token - 1];
        // also drops the calls a Lua error jumped out of without leaving them
        guardedLuaCalls.resize(token - 1);
        if (recovered && call.state && call.state == LuaBinding::getLuaState() &&
            call.generation == LuaBinding::getLuaStateGeneration())
            lua_rollback(call.state, &call.savepoint);
    }

    const CrashGuardListener guardedLuaCallListener{enterGuardedLuaCall, leaveGuardedLuaCall};
}

void LuaBinding::setThreadCheck(ThreadCheck mode){
    luaThreadCheck.store(static_cast<int>(mode), std::memory_order_relaxed);
}

LuaBinding::ThreadCheck LuaBinding::getThreadCheck(){
    return static_cast<ThreadCheck>(luaThreadCheck.load(std::memory_order_relaxed));
}

bool LuaBinding::isLuaThread(){
    return std::this_thread::get_id() == luaThread.load(std::memory_order_relaxed);
}

size_t LuaBinding::getOffThreadUseCount(){
    return offThreadLuaUses.load(std::memory_order_relaxed);
}

std::vector<std::string> LuaBinding::getEngineGlobalNames(){
    std::scoped_lock lock(engineGlobalNamesMutex);
    return engineGlobalNames;
}

LuaBinding::LuaBinding() {

}

LuaBinding::~LuaBinding() {

}


void LuaBinding::createLuaState(){
    LuaBinding::luastate = luaL_newstate();
    LuaBinding::luastateGeneration++;

    // the thread making the state owns it; from here on its allocations check the thread
    luaThread.store(std::this_thread::get_id(), std::memory_order_relaxed);
    // and is the main thread of the log (its listeners, Log.onMessageReceived)
    Log::setMainThread();
    const char* check = std::getenv("JASPER_LUA_THREAD_CHECK");
    if (check && std::strcmp(check, "abort") == 0)
        setThreadCheck(ThreadCheck::Abort);
    void* allocData = nullptr;
    lua_Alloc alloc = lua_getallocf(luastate, &allocData);
    if (alloc != threadCheckedLuaAlloc){
        baseLuaAlloc = alloc;
        lua_setallocf(luastate, threadCheckedLuaAlloc, allocData);
    }

    CrashHook::setGuardListener(&guardedLuaCallListener);

    registerClasses(luastate);
    configureProjectLuaLoader();
    registerHelpersFunctions(luastate);

    collectLoadedModuleNames(luastate, baselineLuaModules);
    // the clients of the shared Lua hook armed before this state existed (breakpoints)
    LuaHooks::stateCreated();

    std::vector<std::string> names = collectGlobalNames(luastate);
    std::scoped_lock lock(engineGlobalNamesMutex);
    engineGlobalNames = std::move(names);
}

namespace {
    // registry key of the weak table Material userdata -> drawn shader
    const char* const MATERIAL_SHADER_TABLE = "jasperengine.materialDrawnShader";

    void pushMaterialShaderTable(lua_State* L){
        if (lua_getfield(L, LUA_REGISTRYINDEX, MATERIAL_SHADER_TABLE) == LUA_TTABLE)
            return;
        lua_pop(L, 1);
        lua_newtable(L);
        lua_newtable(L);
        lua_pushstring(L, "k");
        lua_setfield(L, -2, "__mode");
        lua_setmetatable(L, -2);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, MATERIAL_SHADER_TABLE);
    }
}

void LuaBinding::setMaterialDrawnShader(lua_State* L, int index, const std::string& shader){
    index = lua_absindex(L, index);
    if (!lua_isuserdata(L, index))
        return;
    pushMaterialShaderTable(L);
    lua_pushvalue(L, index);
    if (shader.empty())
        lua_pushnil(L);
    else
        lua_pushstring(L, shader.c_str());
    lua_rawset(L, -3);
    lua_pop(L, 1);
}

std::string LuaBinding::getMaterialDrawnShader(lua_State* L, int index){
    index = lua_absindex(L, index);
    if (!lua_isuserdata(L, index))
        return std::string();
    pushMaterialShaderTable(L);
    lua_pushvalue(L, index);
    lua_rawget(L, -2);
    std::string shader = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
    lua_pop(L, 2);
    return shader;
}

Vector4 LuaBinding::getShaderParamValue(const std::string& shader, const std::string& name, const Vector3& value){
    float w = 0.0f;
    if (!shader.empty()){
        std::shared_ptr<const ShaderManifest> manifest = ShaderManifests::get(shader);
        const ShaderManifestProperty* property = manifest ? manifest->findProperty(name) : nullptr;
        if (property && (property->kind == ShaderPropertyKind::COLOR || property->kind == ShaderPropertyKind::HDRCOLOR))
            w = 1.0f;
    }
    return Vector4(value.x, value.y, value.z, w);
}

lua_State* LuaBinding::getLuaState(){
    return luastate;
}

uint64_t LuaBinding::getLuaStateGeneration(){
    return luastateGeneration;
}

int LuaBinding::createPreviewModuleCache(){
    lua_State* L = luastate;
    if (!L) return LUA_NOREF;
    checkLuaThread();
    lua_newtable(L);
    const int fresh = lua_gettop(L);
    lua_getfield(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);
    for (const std::string& name : baselineLuaModules){
        lua_pushlstring(L, name.data(), name.size());
        lua_rawget(L, -2);
        lua_setfield(L, fresh, name.c_str());
    }
    lua_pop(L, 1);
    return luaL_ref(L, LUA_REGISTRYINDEX);
}

LuaBinding::ScopedModuleCache::ScopedModuleCache(int moduleCacheRef){
    lua_State* L = LuaBinding::getLuaState();
    if (!L) return;
    checkLuaThread();
    lua_rawgeti(L, LUA_REGISTRYINDEX, moduleCacheRef);
    if (!lua_istable(L, -1)){
        lua_pop(L, 1);
        Log::error("A Lua preview module cache must be a live table from createPreviewModuleCache()");
        return;
    }
    const int next = lua_gettop(L);
    lua_getfield(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);
    previousRegistryRef = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_pushglobaltable(L);
    lua_pushliteral(L, "package");
    lua_rawget(L, -2);
    lua_remove(L, -2);
    previousPackageLoadedRef = LUA_NOREF;
    if (lua_istable(L, -1)){
        lua_pushliteral(L, "loaded");
        lua_rawget(L, -2);
        previousPackageLoadedRef = luaL_ref(L, LUA_REGISTRYINDEX);
        lua_pushliteral(L, "loaded");
        lua_pushvalue(L, next);
        lua_rawset(L, -3);
    }
    previousPackageRef = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_pushvalue(L, next);
    lua_setfield(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);
    lua_pop(L, 1);
    state = L;
    stateGeneration = LuaBinding::getLuaStateGeneration();
    previousPreviewContextKey = luaPreviewContextKey;
    luaPreviewContextKey = moduleCacheRef;
    ++luaPreviewDepth;
}

LuaBinding::ScopedModuleCache::~ScopedModuleCache(){
    if (!state) return;
    --luaPreviewDepth;
    luaPreviewContextKey = previousPreviewContextKey;
    if (state != LuaBinding::getLuaState() || stateGeneration != LuaBinding::getLuaStateGeneration()) return;
    checkLuaThread();
    auto pushRef = [&](int ref){
        if (ref == LUA_NOREF || ref == LUA_REFNIL) lua_pushnil(state);
        else lua_rawgeti(state, LUA_REGISTRYINDEX, ref);
    };
    pushRef(previousRegistryRef);
    lua_setfield(state, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);
    pushRef(previousPackageRef);
    if (lua_istable(state, -1)){
        lua_pushliteral(state, "loaded");
        pushRef(previousPackageLoadedRef);
        lua_rawset(state, -3);
    }
    lua_pushglobaltable(state);
    lua_pushliteral(state, "package");
    lua_pushvalue(state, -3);
    lua_rawset(state, -3);
    lua_pop(state, 2);
    luaL_unref(state, LUA_REGISTRYINDEX, previousRegistryRef);
    luaL_unref(state, LUA_REGISTRYINDEX, previousPackageRef);
    luaL_unref(state, LUA_REGISTRYINDEX, previousPackageLoadedRef);
}

bool LuaBinding::isPreviewContext(){
    return luaPreviewDepth != 0;
}

int LuaBinding::getPreviewContextKey(){
    return luaPreviewContextKey;
}

bool LuaBinding::pushPreviewEnvironment(lua_State* L){
    if (!L || !isPreviewContext()) return false;
    checkLuaThread();
    lua_rawgeti(L, LUA_REGISTRYINDEX, luaPreviewContextKey);
    const int cache = lua_gettop(L);
    lua_rawgetp(L, cache, &luaPreviewEnvironmentKey);
    if (lua_istable(L, -1)){
        lua_remove(L, cache);
        return true;
    }
    lua_pop(L, 1);
    lua_newtable(L);
    const int environment = lua_gettop(L);
    lua_pushglobaltable(L);
    const int globals = lua_gettop(L);
    // Engine bindings stay available, while project globals begin fresh for every sample.
    for (const std::string& name : getEngineGlobalNames()){
        lua_pushlstring(L, name.data(), name.size());
        lua_rawget(L, globals);
        lua_setfield(L, environment, name.c_str());
    }
    lua_pop(L, 1);
    auto copyTable = [L](int source){
        source = lua_absindex(L, source);
        lua_newtable(L);
        const int copy = lua_gettop(L);
        lua_pushnil(L);
        while (lua_next(L, source)){
            lua_pushvalue(L, -2);
            lua_pushvalue(L, -2);
            lua_rawset(L, copy);
            lua_pop(L, 1);
        }
    };
    lua_getfield(L, environment, "package");
    if (lua_istable(L, -1)){
        const int source = lua_gettop(L);
        copyTable(source);
        const int package = lua_gettop(L);
        for (const char* field : {"searchers", "preload"}){
            lua_getfield(L, source, field);
            if (lua_istable(L, -1)){
                copyTable(-1);
                lua_setfield(L, package, field);
            }
            lua_pop(L, 1);
        }
        lua_pushvalue(L, cache);
        lua_setfield(L, package, "loaded");
        lua_pushvalue(L, package);
        lua_setfield(L, environment, "package");
        lua_pushvalue(L, package);
        lua_setfield(L, cache, "package");
        lua_getfield(L, environment, "require");
        const lua_CFunction require = lua_tocfunction(L, -1);
        lua_pop(L, 1);
        if (require){
            // Lua's require closes over its package table, including the searcher list.
            lua_pushvalue(L, package);
            lua_pushcclosure(L, require, 1);
            lua_setfield(L, environment, "require");
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    // A copied math table would still share random/randomseed's mutable C upvalue.
    luaopen_math(L);
    lua_getfield(L, -1, "randomseed");
    lua_pushinteger(L, 0);
    lua_pushinteger(L, 0);
    lua_call(L, 2, 0);
    lua_pushvalue(L, -1);
    lua_setfield(L, environment, "math");
    lua_setfield(L, cache, "math");
    lua_pushvalue(L, environment);
    lua_setfield(L, environment, "_G");
    lua_pushvalue(L, environment);
    lua_setfield(L, cache, "_G");
    lua_pushvalue(L, environment);
    lua_rawsetp(L, cache, &luaPreviewEnvironmentKey);
    lua_remove(L, cache);
    return true;
}

lua_State* LuaBinding::mainThread(lua_State* L){
    if (!L) return nullptr;
    lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_MAINTHREAD);
    lua_State* main = lua_tothread(L, -1);
    lua_pop(L, 1);
    return main ? main : L;
}


std::string LuaBinding::getLuaStackErrorString(lua_State* L, int index) {
    if (lua_isstring(L, index)) {
        size_t len = 0;
        const char* str = lua_tolstring(L, index, &len);
        return str ? std::string(str, len) : std::string();
    }

    if (luaL_callmeta(L, index, "__tostring")) {
        if (lua_isstring(L, -1)) {
            std::string result = lua_tostring(L, -1);
            lua_pop(L, 1);
            return result;
        }
        lua_pop(L, 1);
    }

    return std::string("(") + luaL_typename(L, index) + " error value)";
}

#if JASPERENGINE_PROFILER
namespace {
    // A Lua call in the profiler: the outermost one in a "Lua" scope (the CPU chart's Scripts),
    // and with Deep Profile Lua every callback in a scope named by its chunk and line
    class LuaProfileScope {
    public:
        LuaProfileScope(lua_State* L, int function){
            if (!profiler::isEnabled())
                return;
            static profiler::ScopeSite luaSite{"Lua", __FILE__, (uint32_t)__LINE__};
            if (depth()++ == 0){
                const uint32_t id = luaSite.id.load(std::memory_order_relaxed);
                outer = profiler::beginScope(id ? id : profiler::registerSite(luaSite));
            }
            counted = true;
            if (profiler::isDeepLua() && lua_isfunction(L, function)){
                lua_Debug info;
                lua_pushvalue(L, function);
                if (lua_getinfo(L, ">S", &info)){
                    char name[160];
                    std::snprintf(name, sizeof(name), "Lua %s:%d", info.short_src, info.linedefined);
                    deep = profiler::beginScope(profiler::internName(name));
                }
            }
        }
        ~LuaProfileScope(){
            if (deep)
                profiler::endScope();
            if (counted && --depth() == 0 && outer)
                profiler::endScope();
        }
        LuaProfileScope(const LuaProfileScope&) = delete;
        LuaProfileScope& operator=(const LuaProfileScope&) = delete;
    private:
        bool counted = false;
        bool outer = false;
        bool deep = false;
        static int& depth(){
            thread_local int value = 0;
            return value;
        }
    };
}
#endif

int LuaBinding::pcallWithTraceback(lua_State* L, int nargs, int nresults){
    // a stall in here is a Lua phase: the hang watchdog names the function, and in editor Play
    // may interrupt it (script/LuaWatchdog.h)
    diag::PhaseScope phase("lua");
#if JASPERENGINE_PROFILER
    LuaProfileScope profile(L, lua_gettop(L) - nargs);
#endif
    //message handler goes below the function and its arguments
    int base = lua_gettop(L) - nargs;
    lua_pushcfunction(L, handleLuaError);
    lua_insert(L, base);

    int status = lua_pcall(L, nargs, nresults, base);
    lua_remove(L, base);

    return status;
}

void LuaBinding::luaCallback(int nargs, int nresults, int msgh){
    diag::PhaseScope phase("lua");
#if JASPERENGINE_PROFILER
    LuaProfileScope profile(luastate, lua_gettop(luastate) - nargs);
#endif
    int status = lua_pcall(luastate, nargs, nresults, msgh);
    if (status != 0){
        // an interrupted runaway function is logged like any error here
        LuaWatchdog::takeInterrupt();
        logLuaError("Lua Error: %s", getLuaStackErrorString(luastate, -1).c_str());
        lua_pop(luastate, 1);
    }
}

void LuaBinding::stackDump (lua_State *L) {
    int i = lua_gettop(L);
    Log::debug(" ----------------  Stack Dump ----------------" );
    while(  i   ) {
        int t = lua_type(L, i);
        switch (t) {
            case LUA_TSTRING:
                Log::debug("%d:`%s'", i, lua_tostring(L, i));
                break;
            case LUA_TBOOLEAN:
                Log::debug("%d: %s",i,lua_toboolean(L, i) ? "true" : "false");
                break;
            case LUA_TNUMBER:
                Log::debug("%d: %g",  i, lua_tonumber(L, i));
                break;
            default: Log::debug("%d: %s", i, lua_typename(L, t)); break;
        }
        i--;
    }
    Log::debug("--------------- Stack Dump Finished ---------------" );
}

void LuaBinding::configureProjectLuaLoader() {

    lua_State *L = luastate;

    // Replace the default searchers with the project asset loader.
    lua_getglobal(L, "package");
    if(lua_isnil(L, -1))
        luaL_error(L, "package table does not exist.");

    lua_getfield(L, -1, "searchers");
    if(lua_isnil(L, -1))
        luaL_error(L, "package.loaders table does not exist.");

    size_t numloaders = lua_rawlen(L, -1);

    for (int i = 0; i < numloaders; i++) {
        lua_pushnil(L);
        lua_rawseti(L, -2, i + 1);
    }
    lua_pushcfunction(L, moduleLoader);
    lua_rawseti(L, -2, 1);

    lua_pop(L, 1);
}

// ui-multitouch D4: a method named like an EventSystem callback (onPointerDown, onDrag...)
// subscribed to a UIComponent pointer event (x, y) is the old pattern: the engine does not
// also call it with a PointerEventData while that subscription lives
static void noteUIPointerSubscription(lua_State* L, int eventIndex, int selfIndex, const char* methodName, const char* tag) {
    ScriptMessage message;
    if (!methodName || !tag || !ScriptMessages::fromMethodName(methodName, message) || message < ScriptMessage::PointerDown) {
        return;
    }
    if (luabridge::isInstance<FunctionSubscribe<void(float,float)>>(L, eventIndex)) {
        auto event = luabridge::get<FunctionSubscribe<void(float,float)>*>(L, eventIndex);
        if (event && event.value()) {
            ScriptMessages::noteLegacySubscription(lua_topointer(L, selfIndex), methodName, event.value()->subscriptionProbe(tag));
        }
        return;
    }
    // ui-components: the selection callbacks share names with argument-less component events
    // (an InputField's onSubmit, a Panel's onMove): such a subscription is the old pattern too
    if (message >= ScriptMessage::Select && luabridge::isInstance<FunctionSubscribe<void()>>(L, eventIndex)) {
        auto event = luabridge::get<FunctionSubscribe<void()>*>(L, eventIndex);
        if (event && event.value()) {
            ScriptMessages::noteLegacySubscription(lua_topointer(L, selfIndex), methodName, event.value()->subscriptionProbe(tag));
        }
    }
}

namespace {
    // Engine.onUpdate and the other callbacks of every frame: RegisterEvent on one is not traced
    // (one line a frame per script is noise; script-debugging R13)
    bool isPerFrameEngineEvent(lua_State* L, int index) {
        if (!luabridge::isInstance<FunctionSubscribe<void()>>(L, index)) return false;
        auto event = luabridge::get<FunctionSubscribe<void()>*>(L, index);
        if (!event) return false;
        const FunctionSubscribe<void()>* value = event.value();
        return value == &Engine::onUpdate || value == &Engine::onFixedUpdate || value == &Engine::onPostUpdate ||
               value == &Engine::onDraw;
    }
}

// Common implementation for event registration
int LuaBinding::luaRegisterEventImpl(lua_State* L, int eventIndex, int selfIndex, const char* methodName, const char* tag, bool guardActive,
                                     int32_t priority) {
    // Look up self[methodName] using __index
    lua_pushvalue(L, selfIndex);
    lua_pushstring(L, methodName);
    lua_gettable(L, -2);
    lua_remove(L, -2);

    int methodFuncIndex = lua_gettop(L);
    if (!lua_isfunction(L, methodFuncIndex)) {
        return luaL_error(L, "Event registration: method '%s' not found on script", methodName);
    }

    // Tag stays on the Lua stack, error raises below longjmp past destructors
    pushSubscriptionTag(L, selfIndex, methodName, tag);
    int tagIndex = lua_gettop(L);

    // A scene script's engine events (onUpdate, input...) are skipped while its
    // GameObject is inactive or its entry disabled; other tables are never guarded. Where the
    // script is (self.scene, self.entity) is read at each call: a persistent object's
    // GameObject moves to another scene, and a deleted scene is never reached through it.
    // The method is looked up by name at each call (S95 REQ-7), as Event:addListener(self, "m")
    // and self:invoke("m") do: assigning self.onUpdate = other takes effect at the next call.
    // Build closure: function(...) return self[methodName](self, ...) end
    lua_pushstring(L, methodName);     // method name (interned: one lookup a call)
    lua_pushvalue(L, selfIndex);       // self
    lua_pushboolean(L, guardActive ? 1 : 0);
    lua_pushboolean(L, 0);             // warned that the method is not a function
    // the guard's keys, pushed by value at each call (no string lookup there)
    lua_pushstring(L, "__released");
    lua_pushstring(L, "scene");
    lua_pushstring(L, "entity");
    lua_pushstring(L, "__scriptRef");
    // (9) Simulation Culling's family of the engine event (D7), learnt once here from its name
    lua_pushinteger(L, guardActive ? detail::engineEventFamily(methodName) : 0);
    // (10) the `events` trace of a component event's delivery (EventTrace): not an Engine.on*
    // lifecycle callback (one a frame), not a Lua Event, whose dispatch is traced itself
    lua_pushboolean(L, !guardActive && !luabridge::isInstance<ScriptEvent>(L, eventIndex) && !isPerFrameEngineEvent(L, eventIndex));
    lua_pushcclosure(L,
        [](lua_State* Linner) -> int {
            int nargs = lua_gettop(Linner);
            // the GameObject of a scene script: Time.deltaTime inside it follows its Hit Stop
            // exemption (S48)
            Scene* ownerScene = nullptr;
            Entity ownerEntity = NULL_ENTITY;
            // a Simulation Culling reduced call (its delta) and whether it is one
            double reducedDelta = 0.0;
            bool reduced = false;

            if (lua_toboolean(Linner, lua_upvalueindex(3))) {
                const int self = lua_upvalueindex(2);
                lua_pushvalue(Linner, lua_upvalueindex(5));
                lua_rawget(Linner, self);
                const bool released = lua_toboolean(Linner, -1) != 0;
                lua_pop(Linner, 1);
                if (released) {
                    return 0;
                }
                Scene* scene = nullptr;
                lua_pushvalue(Linner, lua_upvalueindex(6));
                lua_rawget(Linner, self);
                if (lua_isuserdata(Linner, -1)) {
                    auto sceneResult = luabridge::get<Scene*>(Linner, -1);
                    if (sceneResult) {
                        scene = sceneResult.value();
                    }
                }
                lua_pop(Linner, 1);
                lua_pushvalue(Linner, lua_upvalueindex(7));
                lua_rawget(Linner, self);
                const lua_Integer entity = lua_isinteger(Linner, -1) ? lua_tointeger(Linner, -1) : 0;
                lua_pop(Linner, 1);
                lua_pushvalue(Linner, lua_upvalueindex(8));
                lua_rawget(Linner, self);
                const lua_Integer ref = lua_isinteger(Linner, -1) ? lua_tointeger(Linner, -1) : 0;
                lua_pop(Linner, 1);
                void* instance = reinterpret_cast<void*>(static_cast<intptr_t>(ref));
                if (scene && entity > 0 && !isScriptActive(scene, static_cast<Entity>(entity), instance)) {
                    return 0;
                }
                const int family = static_cast<int>(lua_tointeger(Linner, lua_upvalueindex(9)));
                if (family != 0 && scene && entity > 0 && detail::simulationCullingActive.load(std::memory_order_relaxed)) {
                    const SimulationGate gate = simulationCullingGate(scene, static_cast<unsigned int>(entity), family, reducedDelta);
                    if (gate == SimulationGate::Skip) {
                        return 0;
                    }
                    reduced = gate == SimulationGate::Reduced;
                }
                if (scene && entity > 0) {
                    ownerScene = scene;
                    ownerEntity = static_cast<Entity>(entity);
                }
            }

            // self[methodName], through its class (__index)
            lua_pushvalue(Linner, lua_upvalueindex(1));
            lua_gettable(Linner, lua_upvalueindex(2));
            if (!lua_isfunction(Linner, -1)) {
                // not a function now (nil, a value): no call, one warning per subscription
                if (!lua_toboolean(Linner, lua_upvalueindex(4))) {
                    lua_pushboolean(Linner, 1);
                    lua_replace(Linner, lua_upvalueindex(4));
                    lua_pushstring(Linner, "__name");
                    lua_rawget(Linner, lua_upvalueindex(2));
                    const char* className = lua_isstring(Linner, -1) ? lua_tostring(Linner, -1) : "Script";
                    char text[256];
                    std::snprintf(text, sizeof(text), "%s: event handler '%s' is %s, not a function: its calls are skipped until it is one again",
                                  className, lua_tostring(Linner, lua_upvalueindex(1)), luaL_typename(Linner, -2));
                    EventTrace::failure(LogLevel::Warn, text);
                    lua_pop(Linner, 1);
                }
                lua_pop(Linner, 1);
                return 0;
            }
            if (lua_toboolean(Linner, lua_upvalueindex(10)) && EventTrace::enabled()) {
                EventTrace::engineEvent(Linner, lua_upvalueindex(2), lua_tostring(Linner, lua_upvalueindex(1)), 1, nargs);
            }
            lua_pushvalue(Linner, lua_upvalueindex(2)); // self

            for (int i = 1; i <= nargs; ++i) {
                lua_pushvalue(Linner, i);
            }

            // lua_error below unwinds the script frames, get the traceback here (the scope
            // ends before it: lua_error does not run destructors)
            int status;
            {
                pixelart::HitStop::ScriptScope owner(ownerScene, ownerEntity);
                // what the script makes that it owns (a CullingGroup) is released with it
                const uint64_t previousScript = SubscriptionOwnerIndex::setScriptOwner(
                    lua_toboolean(Linner, lua_upvalueindex(3)) ? ownerKeyOf(lua_topointer(Linner, lua_upvalueindex(2))) : 0);
                if (reduced) {
                    SimulationReducedScope reducedScope(ownerScene, ownerEntity, reducedDelta);
                    status = pcallWithTraceback(Linner, 1 + nargs, LUA_MULTRET);
                } else {
                    status = pcallWithTraceback(Linner, 1 + nargs, LUA_MULTRET);
                }
                SubscriptionOwnerIndex::setScriptOwner(previousScript);
            }
            if (status != LUA_OK) {
                return lua_error(Linner);
            }
            // Filters like preSolve2D read what the method returns
            return lua_gettop(Linner) - nargs;
        },
        10);
    int closureIndex = lua_gettop(L);

    // a Lua Event: the listener is the script's own, dropped once it is released
    if (luabridge::isInstance<ScriptEvent>(L, eventIndex)) {
        auto event = luabridge::get<ScriptEvent*>(L, eventIndex);
        if (event && event.value()) {
            event.value()->addTagged(L, eventIndex, lua_tostring(L, tagIndex), closureIndex, guardActive ? 0 : selfIndex, priority);
            return 0;
        }
    }

    // event:add(tag, closure)
    lua_getfield(L, eventIndex, "add");
    if (!lua_isfunction(L, -1)) {
        return luaL_error(L, "Event registration: event object has no 'add' method");
    }

    lua_pushvalue(L, eventIndex);
    lua_pushvalue(L, tagIndex);
    lua_pushvalue(L, closureIndex);

    // the subscription belongs to the script (its table), explicit tag or not: releasing the
    // script removes it (SubscriptionOwnerIndex::releaseOwner)
    const uint64_t previousOwner = SubscriptionOwnerIndex::setRegistrationOwner(ownerKeyOf(lua_topointer(L, selfIndex)));
    const int status = pcallWithTraceback(L, 3, 0);
    SubscriptionOwnerIndex::setRegistrationOwner(previousOwner);
    if (status != LUA_OK) {
        return lua_error(L);
    }

    // a hot reload during Play replays it, with its tag and guard (LuaReload)
    lua_reload::recordRegistration(L, selfIndex, eventIndex, methodName, lua_tostring(L, tagIndex), guardActive);

    noteUIPointerSubscription(L, eventIndex, selfIndex, methodName, lua_tostring(L, tagIndex));
    return 0;
}

bool LuaBinding::replayScriptEvent(lua_State* L, int eventIndex, int selfIndex, const std::string& method,
                                   const std::string& tag, bool guarded, std::string& error) {
    eventIndex = lua_absindex(L, eventIndex);
    selfIndex = lua_absindex(L, selfIndex);
    lua_pushcfunction(L, [](lua_State* Linner) -> int {
        // (event, self, method, tag, guarded)
        return luaRegisterEventImpl(Linner, 1, 2, lua_tostring(Linner, 3), lua_tostring(Linner, 4), lua_toboolean(Linner, 5) != 0);
    });
    lua_pushvalue(L, eventIndex);
    lua_pushvalue(L, selfIndex);
    lua_pushstring(L, method.c_str());
    lua_pushstring(L, tag.c_str());
    lua_pushboolean(L, guarded);
    if (lua_pcall(L, 5, 0, 0) != LUA_OK) {
        error = getLuaStackErrorString(L, -1);
        lua_pop(L, 1);
        return false;
    }
    return true;
}

void LuaBinding::pushSubscriptionTag(lua_State* L, int selfIndex, const char* methodName, const char* tag) {
    selfIndex = lua_absindex(L, selfIndex);
    if (tag) {
        lua_pushstring(L, tag);
        return;
    }
    lua_getfield(L, selfIndex, "__name");
    const char* typeName = lua_tostring(L, -1);
    if (!typeName) {
        lua_pop(L, 1);
        lua_getfield(L, selfIndex, "name");
        typeName = lua_tostring(L, -1);
    }
    if (!typeName)
        typeName = "Script";

    // Get pointer address of the table
    const void* ptr = lua_topointer(L, selfIndex);
    std::uintptr_t address = reinterpret_cast<std::uintptr_t>(ptr);

    // Format: ClassName_Address_MethodName
    std::string tagStr = std::string(typeName) + "_" + std::to_string(address) + "_" + methodName;
    lua_pushstring(L, tagStr.c_str());

    lua_remove(L, -2); // pop typeName
}

int LuaBinding::pushEngineEvent(lua_State* L, const char* caller, const char* methodName) {
    lua_getglobal(L, "Engine");
    if (!lua_istable(L, -1)) {
        return luaL_error(L, "%s: Engine table not found", caller);
    }
    lua_getfield(L, -1, methodName);
    if (lua_isnil(L, -1)) {
        return luaL_error(L, "%s: Engine.%s not found", caller, methodName);
    }
    lua_remove(L, -2);
    return 0;
}

// The registration's tag, then event:remove(tag): true when a subscription went
static int removeSubscription(lua_State* L, int eventIndex, int tagIndex, const char* caller) {
    eventIndex = lua_absindex(L, eventIndex);
    tagIndex = lua_absindex(L, tagIndex);
    lua_getfield(L, eventIndex, "remove");
    if (!lua_isfunction(L, -1)) {
        return luaL_error(L, "%s: the event object has no 'remove' method", caller);
    }
    lua_pushvalue(L, eventIndex);
    lua_pushvalue(L, tagIndex);
    if (LuaBinding::pcallWithTraceback(L, 2, 1) != LUA_OK) {
        return lua_error(L);
    }
    lua_pushboolean(L, lua_toboolean(L, -1));
    return 1;
}

// UnregisterEvent(self, event, methodName [, tag])
int LuaBinding::luaUnregisterEvent(lua_State* L) {
    const int top = lua_gettop(L);
    if (top < 3)
        return luaL_error(L, "UnregisterEvent(self, event, methodName [, tag]) requires at least 3 arguments");
    if (!lua_istable(L, 1))
        return luaL_error(L, "UnregisterEvent: 'self' must be a table");
    if (!lua_isstring(L, 3))
        return luaL_error(L, "UnregisterEvent: methodName must be a string");
    if (lua_isnil(L, 2))
        return luaL_error(L, "UnregisterEvent: event is nil");
    const char* tag = (top >= 4 && !lua_isnil(L, 4)) ? lua_tostring(L, 4) : nullptr;
    pushSubscriptionTag(L, 1, lua_tostring(L, 3), tag);
    return removeSubscription(L, 2, -1, "UnregisterEvent");
}

// UnregisterEngineEvent(self, methodName [, tag])
int LuaBinding::luaUnregisterEngineEvent(lua_State* L) {
    const int top = lua_gettop(L);
    if (top < 2)
        return luaL_error(L, "UnregisterEngineEvent(self, methodName [, tag]) requires at least 2 arguments");
    if (!lua_istable(L, 1))
        return luaL_error(L, "UnregisterEngineEvent: 'self' must be a table");
    if (!lua_isstring(L, 2))
        return luaL_error(L, "UnregisterEngineEvent: methodName must be a string");
    const char* methodName = lua_tostring(L, 2);
    const char* tag = (top >= 3 && !lua_isnil(L, 3)) ? lua_tostring(L, 3) : nullptr;
    pushEngineEvent(L, "UnregisterEngineEvent", methodName);
    const int eventIndex = lua_gettop(L);
    pushSubscriptionTag(L, 1, methodName, tag);
    return removeSubscription(L, eventIndex, -1, "UnregisterEngineEvent");
}

// Generic: RegisterEvent(self, event, methodName [, tag] [, priority])
int LuaBinding::luaRegisterEvent(lua_State* L) {
    int top = lua_gettop(L);
    if (top < 3)
        return luaL_error(L, "RegisterEvent(self, event, methodName [, tag] [, priority]) requires at least 3 arguments");

    if (!lua_istable(L, 1))
        return luaL_error(L, "RegisterEvent: 'self' must be a table");

    if (!lua_isstring(L, 3))
        return luaL_error(L, "RegisterEvent: methodName must be a string");

    const char* methodName = lua_tostring(L, 3);
    const char* tag = (top >= 4 && !lua_isnil(L, 4)) ? lua_tostring(L, 4) : nullptr;

    // the fifth argument (a number fourth is still a tag): Lua Events only
    int32_t priority = 0;
    if (top >= 5 && !lua_isnil(L, 5)) {
        if (!luabridge::isInstance<ScriptEvent>(L, 2))
            return luaL_error(L, "RegisterEvent: priority is for Event and CancellableEvent; engine events run in subscription order");
        priority = ScriptEvent::checkPriority(L, 5, "RegisterEvent");
    }

    return luaRegisterEventImpl(L, 2, 1, methodName, tag, false, priority);
}

// Engine-specific: RegisterEngineEvent(self, methodName [, tag])
int LuaBinding::luaRegisterEngineEvent(lua_State* L) {
    int top = lua_gettop(L);
    if (top < 2)
        return luaL_error(L, "RegisterEngineEvent(self, methodName [, tag]) requires at least 2 arguments");

    if (!lua_istable(L, 1))
        return luaL_error(L, "RegisterEngineEvent: 'self' must be a table");

    if (!lua_isstring(L, 2))
        return luaL_error(L, "RegisterEngineEvent: methodName must be a string");

    const char* methodName = lua_tostring(L, 2);
    const char* tag = (top >= 3 && !lua_isnil(L, 3)) ? lua_tostring(L, 3) : nullptr;

    // Map methodName to Engine event
    pushEngineEvent(L, "RegisterEngineEvent", methodName);
    int eventIndex = lua_gettop(L);

    return luaRegisterEventImpl(L, eventIndex, 1, methodName, tag, true);
}

namespace {
    // Shared Script Modules (#565): the module of each file a run made, by its key
    bool sharedScriptModulesOn = false;
    const char* const SHARED_SCRIPT_MODULES = "jasperengine.sharedScriptModules";

    // One key per file, whatever spelling named it ("scripts\X.lua", "./scripts/a/../X.lua",
    // require's "scripts.X" and "scripts/X" all resolve to "scripts/X.lua")
    std::string sharedModuleKey(const std::string& path) {
        std::vector<std::string> parts;
        std::string part;
        const auto flush = [&parts, &part]() {
            if (part == "..") {
                if (!parts.empty()) parts.pop_back();
            } else if (!part.empty() && part != ".") {
                parts.push_back(part);
            }
            part.clear();
        };
        for (const char c : path) {
            if (c == '/' || c == '\\') flush();
            else part += c;
        }
        flush();
        std::string key;
        for (const std::string& name : parts) {
            if (!key.empty()) key += '/';
            key += name;
        }
        return key;
    }

    void pushSharedModules(lua_State* L) {
        if (lua_getfield(L, LUA_REGISTRYINDEX, SHARED_SCRIPT_MODULES) == LUA_TTABLE) return;
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, SHARED_SCRIPT_MODULES);
    }

    // pushes the module kept under key; false (nothing pushed) when there is none
    bool pushSharedModuleByKey(lua_State* L, const std::string& key) {
        pushSharedModules(L);
        lua_getfield(L, -1, key.c_str());
        lua_remove(L, -2);
        if (!lua_isnil(L, -1)) return true;
        lua_pop(L, 1);
        return false;
    }

    // keeps the value at the top (popped) under key
    void storeSharedModule(lua_State* L, const std::string& key) {
        pushSharedModules(L);
        lua_insert(L, -2);
        lua_setfield(L, -2, key.c_str());
        lua_pop(L, 1);
    }

    // require's loader in the shared mode: the file's chunk (upvalue 1) runs once and what it
    // returns is kept under its key (upvalue 2); an error goes on to require
    int runSharedModuleChunk(lua_State* L) {
        const int nargs = lua_gettop(L);
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_insert(L, 1);
        lua_call(L, nargs, 1);
        // require's value for a module returning nothing
        if (lua_isnil(L, -1)) {
            lua_pop(L, 1);
            lua_pushboolean(L, 1);
        }
        lua_pushvalue(L, -1);
        storeSharedModule(L, lua_tostring(L, lua_upvalueindex(2)));
        return 1;
    }

    int returnSharedModule(lua_State* L) {
        lua_pushvalue(L, lua_upvalueindex(1));
        return 1;
    }

    // Shared Script Modules off (#1010): a file that runs as attached instances and as a require()d
    // module is two separate states; said once per Play and file, when both exist
    std::unordered_map<std::string, int> liveInstanceFiles;
    std::set<std::string> requiredModuleFiles;
    std::set<std::string> forkWarnedFiles;

    void warnForkedModule(const std::string& key) {
        if (!forkWarnedFiles.insert(key).second) return;
        Log::warn("Lua: %s is attached to a GameObject and also loaded with require(): the required copy and the "
                  "attached instances do not share module state (file-level locals, the class table). Project Settings > "
                  "Scripting > Shared Script Modules makes them one module.", key.c_str());
    }

    void clearModuleForks() {
        liveInstanceFiles.clear();
        requiredModuleFiles.clear();
        forkWarnedFiles.clear();
    }

    // the loaded chunk at the top becomes require's loader of the file `path`: in the shared mode
    // the module a run already made, else the chunk run once and kept
    void shareModuleLoader(lua_State* L, const std::string& path, bool preview) {
        if (preview) return;
        const std::string key = sharedModuleKey(path);
        if (!sharedScriptModulesOn) {
            requiredModuleFiles.insert(key);
            const auto live = liveInstanceFiles.find(key);
            if (live != liveInstanceFiles.end() && live->second > 0) warnForkedModule(key);
            return;
        }
        if (pushSharedModuleByKey(L, key)) {
            lua_remove(L, -2);
            lua_pushcclosure(L, returnSharedModule, 1);
            return;
        }
        lua_pushstring(L, key.c_str());
        lua_pushcclosure(L, runSharedModuleChunk, 2);
    }
}

void LuaBinding::setSharedScriptModules(bool shared) {
    sharedScriptModulesOn = shared;
}

bool LuaBinding::sharedScriptModules() {
    return sharedScriptModulesOn;
}

bool LuaBinding::pushSharedScriptModule(lua_State* L, const std::string& path) {
    return sharedScriptModulesOn && pushSharedModuleByKey(L, sharedModuleKey(path));
}

namespace {
    // An editor script (S23: a file under a folder named Editor with ---@menu, ---@toolbar or
    // ---@validate annotations) belongs to the editor: a game never require()s it
    bool isEditorScriptModule(const std::string& chunkPath, Data& data){
        bool editorFolder = false;
        size_t start = 0;
        while (start < chunkPath.size()) {
            const size_t slash = chunkPath.find('/', start);
            if (slash == std::string::npos) break;
            std::string part = chunkPath.substr(start, slash - start);
            std::transform(part.begin(), part.end(), part.begin(), [](unsigned char c){ return std::tolower(c); });
            if (part == "editor") editorFolder = true;
            start = slash + 1;
        }
        if (!editorFolder) return false;
        const std::string_view text(reinterpret_cast<const char*>(data.getMemPtr()), data.length());
        for (const char* annotation : {"---@menu ", "---@toolbar ", "---@validate "}) {
            if (text.find(annotation) != std::string_view::npos) return true;
        }
        return false;
    }
}

int LuaBinding::moduleLoader(lua_State *L) {
    
    const char *filename = lua_tostring(L, 1);
    std::string separator(1, System::instance().getDirSeparator());
    filename = luaL_gsub(L, filename, ".", separator.c_str());
    
    std::string filepath;
    Data filedata;
    // chunks are named "@<path>" (standard Lua message form), with forward slashes
    std::string chunkPath(lua_tostring(L, 1));
    std::replace(chunkPath.begin(), chunkPath.end(), '.', '/');
    chunkPath += ".lua";

    filepath = std::string("lua://") + filename + ".lua";
    filedata.open(filepath.c_str());
    if (filedata.getMemPtr() != NULL && isEditorScriptModule(chunkPath, filedata)) {
        lua_pushfstring(L, "\n\t'%s' is an editor script (an Editor folder with ---@menu annotations): only the editor runs it", chunkPath.c_str());
        return 1;
    }
    if (filedata.getMemPtr() != NULL) {
        const int status = luaL_loadbuffer(L, (const char *) filedata.getMemPtr(), filedata.length(),
                                          lua_reload::chunkName(chunkPath).c_str());
        if (status == LUA_OK && pushPreviewEnvironment(L) && !lua_setupvalue(L, -2, 1)) lua_pop(L, 1);
        if (status == LUA_OK) shareModuleLoader(L, chunkPath, isPreviewContext());
        
        return 1;
    }

    filepath = "lua://" + std::string("lua") + System::instance().getDirSeparator() + filename + ".lua";
    filedata.open(filepath.c_str());
    if (filedata.getMemPtr() != NULL && isEditorScriptModule("lua/" + chunkPath, filedata)) {
        lua_pushfstring(L, "\n\t'lua/%s' is an editor script (an Editor folder with ---@menu annotations): only the editor runs it", chunkPath.c_str());
        return 1;
    }
    if (filedata.getMemPtr() != NULL) {
        const int status = luaL_loadbuffer(L, (const char *) filedata.getMemPtr(), filedata.length(),
                                          lua_reload::chunkName("lua/" + chunkPath).c_str());
        if (status == LUA_OK && pushPreviewEnvironment(L) && !lua_setupvalue(L, -2, 1)) lua_pop(L, 1);
        if (status == LUA_OK) shareModuleLoader(L, "lua/" + chunkPath, isPreviewContext());
        
        return 1;
    }
    
    lua_pushstring(L, "\n\tno file in assets directory");
    
    return 1;
}

//The same msghandler of lua.c
int LuaBinding::handleLuaError(lua_State* L) {
    const char *msg = lua_tostring(L, 1);
    if (msg == NULL) {  /* is error object not a string? */
    if (luaL_callmeta(L, 1, "__tostring") &&  /* does it have a metamethod */
        lua_type(L, -1) == LUA_TSTRING)  /* that produces a string? */
        return 1;  /* that is the message */
    else
        msg = lua_pushfstring(L, "(error object is a %s value)",
                                luaL_typename(L, 1));
    }
    if (strstr(msg, "stack traceback:") != NULL)
        return 1;  /* a nested handler already added one */

    luaL_traceback(L, L, msg, 1);  /* append a standard traceback */
    return 1;  /* return the traceback */
}

void LuaBinding::init(){

    lua_State *L = luastate;

    std::string luadir = std::string("lua") + System::instance().getDirSeparator();

    std::string luafile = std::string("lua://") + "main.lua";
    std::string luafile_subdir = std::string("lua://") + luadir + "main.lua";

    Data filedata;
    std::string chunk = lua_reload::chunkName("main.lua");

    //First try open on root assets dir
    if (filedata.open(luafile.c_str()) != FileErrors::FILEDATA_OK){
        //Second try to open on lua dir
        filedata.open(luafile_subdir.c_str());
        chunk = lua_reload::chunkName("lua/main.lua");
    }

    // A main.lua that fails is logged and the game runs on with what it defined before the error.
    // The state stays open: closing it here left luastate pointing at a freed state, which every
    // later script, binding and frame then used (a crash on desktop, a hung web page).
    if (luaL_loadbuffer(L,(const char*)filedata.getMemPtr(),filedata.length(), chunk.c_str()) == 0){
        if(pcallWithTraceback(L, 0, LUA_MULTRET) != 0){
            logLuaError("Lua Error: %s", getLuaStackErrorString(L, -1).c_str());
            lua_pop(L, 1);
        }
    }else{
        logLuaError("Lua Error: %s", getLuaStackErrorString(L, -1).c_str());
        lua_pop(L, 1);
    }

}

#ifndef DISABLE_LUA_BINDINGS
// The class and const tables of LuaBridge are their own metatables, so the one a script reaches
// (debug.getmetatable(Vector3())) passed for an instance of its class: tostring(mt) raised "Vector3
// expected" (crashed before S92). Each gets an empty metatable instead (S95 REQ-2): a call with one
// is a type error, tostring gives "table: 0x...". LuaBridge reads these tables raw, never through
// their metatable; their metamethods are untouched (S92's overload sets, nil operands).
static void hardenClassTables(lua_State* L){
    lua_newtable(L);
    lua_pushboolean(L, 0);
    lua_setfield(L, -2, "__metatable");  // still hidden from getmetatable
    const int empty = lua_gettop(L);
    lua_pushnil(L);
    while (lua_next(L, LUA_REGISTRYINDEX)){
        if (lua_islightuserdata(L, -2) && lua_istable(L, -1) && lua_getmetatable(L, -1)){
            const bool ownMetatable = lua_rawequal(L, -1, -2);
            lua_pop(L, 1);
            lua_rawgetp(L, -1, luabridge::detail::getTypeKey());
            const bool classTable = ownMetatable && lua_type(L, -1) == LUA_TSTRING;
            lua_pop(L, 1);
            if (classTable){
                lua_pushvalue(L, empty);
                lua_setmetatable(L, -2);
            }
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}
#endif

void LuaBinding::registerClasses(lua_State *L){
#ifndef DISABLE_LUA_BINDINGS
    // JASPER_LUA_CLASS_IDENTITY=0: LuaBridge checks every object argument by its registry walk only
    // (engine/libs/luabridge3/PATCHES.md change 10; a benchmark's comparison)
    if (const char* identity = std::getenv("JASPER_LUA_CLASS_IDENTITY"))
        luabridge::detail::identityCheckEnabled() = identity[0] != '0';
    // luaL_openlibs() open all libraries: base, string, io, os, package, table, debug
    luaL_openlibs(L);
    // an input recording's replay starts from its seed (input/InputRecorder.h)
    uint32_t inputSeed = 0;
    if (input::takePendingLuaSeed(inputSeed)) {
        lua_getglobal(L, "math");
        lua_getfield(L, -1, "randomseed");
        lua_pushinteger(L, (lua_Integer)inputSeed);
        if (lua_pcall(L, 1, 0, 0) != LUA_OK) lua_pop(L, 1);
        lua_pop(L, 1);
    }

    registerCoreClasses(L);
    registerGameObjectClasses(L);
    registerFoliageClasses(L);
    registerActionClasses(L);
    registerECSClasses(L);
    registerAudioClasses(L);
    registerIOClasses(L);
    registerMathClasses(L);
    registerPhysicsQueryClasses(L);
    // after the core classes and S96's queries: reopens Physics, Physics2D and MeshRaycast
    registerSpatialQueryClasses(L);
    // after the GameObject and math classes: the module proxies on ParticleSystem (MinMaxCurve values)
    registerParticleClasses(L);
    registerNetClasses(L);
    // the coroutines, invoke and Time (ScriptScheduler); the one global Timer, on the C++
    // Scheduler, is the util classes' (its handles also work with Coroutine.waitFor)
    registerCoroutineClasses(L);
    registerNativeClasses(L);
    registerUtilClasses(L);
    registerThreadClasses(L);
    registerProfilerClasses(L);
    registerGameplayClasses(L);
    registerNavigationClasses(L);
    registerTitleArtClasses(L);
    registerSplineClasses(L);
    registerTerrainClasses(L);
    registerVertexColorClasses(L);
#if JASPERENGINE_NOISE
    registerNoiseClasses(L);
#endif
#if JASPERENGINE_VOXEL
    registerVoxelClasses(L);
#endif
#if JASPERENGINE_TERRAIN_WORLD
    // after the GameObject classes, which it reopens for getTerrainWorld
    registerTerrainWorldClasses(L);
#endif
    // after the GameObject classes: Palette Swap's members on Sprite, Tilemap and MeshPolygon
    registerPixelArtClasses(L);
    registerSortingClasses(L);
    registerOutlineClasses(L);
    registerSpringBonesClasses(L);
    registerDecalProjectorClasses(L);
    // after the GameObject classes, which it reopens for getVisualEffect
    registerVisualEffectClasses(L);
    registerSpriteSkinClasses(L);
    // after the GameObject classes: Mesh reopened for its Property Overrides
    registerMaterialPropertyBlockClasses(L);
    registerHitStopClasses(L);
    registerCullingClasses(L);
    registerFogClasses(L);
    registerTransitionClasses(L);
    // after the Transition classes: PixelFX (with glitch) reopened for play and set
    registerPixelFxClasses(L);
    registerTilemapClasses(L);
    registerLevelClasses(L);
    registerCrashClasses(L);
    // Debug Draw and Debug.breakPlay (docs/specs/script-debugging.md)
    registerDebugClasses(L);
    registerDataAssetClasses(L);
    registerInputRecordingClasses(L);
    registerLocalizationClasses(L);
    registerSaveGameClasses(L);
    registerDialogueClasses(L);
#ifdef JASPERENGINE_PHYSICS_3D
    // after the GameObject classes, which it reopens for getWheelCollider
    registerVehicleClasses(L);
#endif
#if JASPERENGINE_HTMLUI
    registerHtmlUIClasses(L);
    registerHtmlUIAnimeClasses(L);
    registerHtmlUIVectorClasses(L);
#if JASPERENGINE_VIDEO
    registerHtmlUIMediaClasses(L);
#endif
    registerHtmlUIWidgetClasses(L);
#endif
    registerScriptClasses(L);
    // last: every class is registered
    hardenClassTables(L);

#endif //DISABLE_LUA_BINDINGS
}

// Lua's print, through the logger (category lua, with the chunk and line it was called from)
// instead of stdout: the editor's Console shows it (Play and edit time alike), and a game's
// platform log (logcat, the terminal) gets it. Rate limited like every record.
static int luaPrint(lua_State* L){
    LogCategory& category = logCategoryLua();
    if (!Logger::shouldLog(LogLevel::Info, category)) return 0;
    int n = lua_gettop(L);
    std::string line;
    for (int i = 1; i <= n; i++) {
        size_t len = 0;
        const char* s = luaL_tolstring(L, i, &len);
        if (i > 1) line += '\t';
        line.append(s, len);
        lua_pop(L, 1);
    }
    LuaBinding::logFromLua(L, LogLevel::Info, category, line);
    return 0;
}

void LuaBinding::logLuaError(const char* format, ...){
    LogCategory& category = logCategoryLua();
    if (!Logger::shouldLog(LogLevel::Error, category)) return;
    char buffer[2048];
    va_list args;
    va_start(args, format);
    va_list sizing;
    va_copy(sizing, args);
    const int length = std::vsnprintf(buffer, sizeof(buffer), format, sizing);
    va_end(sizing);
    std::string text;
    if (length >= static_cast<int>(sizeof(buffer))) {
        text.resize(static_cast<size_t>(length) + 1);
        std::vsnprintf(&text[0], text.size(), format, args);
        text.resize(static_cast<size_t>(length));
    } else if (length > 0) {
        text.assign(buffer, static_cast<size_t>(length));
    }
    va_end(args);
    Logger::write(LogLevel::Error, category, text, nullptr, LogFlagLua | LogFlagNoBacktrace, format);
}

void LuaBinding::logFromLua(lua_State* L, LogLevel level, const LogCategory& category, std::string_view text,
                            const std::string& stackTrace){
    // the calling Lua function's chunk and line (level 1: the caller of this C function)
    lua_Debug ar{};
    LogSource source{nullptr, nullptr, 0};
    if (L && lua_getstack(L, 1, &ar) && lua_getinfo(L, "Sl", &ar) && ar.currentline > 0) {
        source.file = ar.short_src;
        source.function = ar.name ? ar.name : "";
        source.line = static_cast<uint32_t>(ar.currentline);
    }
    if (stackTrace.empty()) {
        Logger::write(level, category, text, source.file ? &source : nullptr, LogFlagLua | LogFlagNoBacktrace);
        return;
    }
    Log::emitEntry(level, std::string(text), stackTrace, true, &category, source.file ? &source : nullptr);
}

void LuaBinding::registerHelpersFunctions(lua_State *L){
    lua_pushcfunction(L, luaPrint);
    lua_setglobal(L, "print");

    // Event helper table
    lua_newtable(L);

    lua_pushcfunction(L, luaRegisterEvent);
    lua_setglobal(L, "RegisterEvent");

    lua_pushcfunction(L, luaRegisterEngineEvent);
    lua_setglobal(L, "RegisterEngineEvent");

    lua_pushcfunction(L, luaUnregisterEvent);
    lua_setglobal(L, "UnregisterEvent");

    lua_pushcfunction(L, luaUnregisterEngineEvent);
    lua_setglobal(L, "UnregisterEngineEvent");

    // Unity's global DontDestroyOnLoad(obj) (also GameObject.dontDestroyOnLoad)
    lua_pushcfunction(L, luaDontDestroyOnLoad);
    lua_setglobal(L, "DontDestroyOnLoad");
}


namespace {
    // Compiled script files by path (registry refs): a script instantiated many times is
    // read and compiled once. The chunk still runs for every instance, which gets a module
    // table of its own as before.
    std::unordered_map<std::string, int> scriptChunks;

    void clearScriptChunks(lua_State* L) {
        if (L) {
            for (const auto& [path, ref] : scriptChunks) {
                luaL_unref(L, LUA_REGISTRYINDEX, ref);
            }
        }
        scriptChunks.clear();
    }
}

void LuaBinding::cleanup(){
    // nothing may call into the state once it is closed: a line logged later would reach the
    // scripts' log listeners, a console command its Lua function
    Log::onMessageReceived.clear();
    DebugOverlay::removeOwnedCommands();
    // no coroutine thread or timer reference may outlive the state
    ScriptScheduler::clear();
    releaseProfilerState();
    clearScriptChunks(luastate);
    clearModuleForks();
    lua_reload::clearGenerations();
    if (luastate) {
        // the shared hook's clients stay armed for the next state (LuaHooks::stateCreated)
        LuaHooks::stateClosing();
        lua_close(luastate);
        luastate = NULL;
    }
}

void LuaBinding::recreateLuaState(){
    cleanup();
    createLuaState();
    LuaWatchdog::attach();
}

void LuaBinding::removeScriptSubscriptions(int luaRef){
    if (!luastate) return;
    lua_rawgeti(luastate, LUA_REGISTRYINDEX, luaRef);
    const void* table = lua_topointer(luastate, -1);
    lua_pop(luastate, 1);
    // every event subscription (engine, components, physics) and timer of the script
    if (table) SubscriptionOwnerIndex::releaseOwner(ownerKeyOf(table));
}

// "_<address>_": the tag part every subscription of the script's table carries
std::string LuaBinding::getScriptSubscriptionTag(int luaRef){
    if (!luastate) return "";

    lua_rawgeti(luastate, LUA_REGISTRYINDEX, luaRef);
    const void* ptr = lua_topointer(luastate, -1);
    std::string addr;
    if (ptr) {
        addr = "_" + std::to_string(reinterpret_cast<std::uintptr_t>(ptr)) + "_";
    }
    lua_pop(luastate, 1);

    return addr;
}

void LuaBinding::releaseLuaRef(int luaRef){
    if (!luastate) return;
    luaL_unref(luastate, LUA_REGISTRYINDEX, luaRef);
}

std::string LuaBinding::normalizePtrTypeName(std::string value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())))
        value.erase(value.begin());
    while (!value.empty() && (std::isspace(static_cast<unsigned char>(value.back())) || value.back() == '*' || value.back() == '&'))
        value.pop_back();
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
        value.pop_back();
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c){ return std::tolower(c); });
    return value;
}

template <typename T>
bool LuaBinding::pushEntityHandleTyped(lua_State* L, jasperengine::Scene* scene, jasperengine::Entity entity) {
    T handle(scene, entity);
    if (!luabridge::push<T>(L, handle)) {
        lua_pushnil(L);
        return false;
    }
    return true;
}

bool LuaBinding::pushEntityHandleByType(lua_State* L, jasperengine::Scene* scene, jasperengine::Entity entity, const std::string& ptrTypeName) {
    const std::string key = normalizePtrTypeName(ptrTypeName);

    #define DISPATCH_TYPE(Type, KeyName) \
        if (key == KeyName) return pushEntityHandleTyped<Type>(L, scene, entity)

    DISPATCH_TYPE(Fog, "fog");
    DISPATCH_TYPE(Skybox, "skybox");
    DISPATCH_TYPE(ReflectionProbe, "reflectionprobe");
    DISPATCH_TYPE(FluidSimulation, "fluidsimulation");
    DISPATCH_TYPE(GameObject, "gameobject");
    DISPATCH_TYPE(Camera, "camera");
    DISPATCH_TYPE(Light, "light");
    DISPATCH_TYPE(Light2D, "light2d");
    DISPATCH_TYPE(ShadowCaster2D, "shadowcaster2d");
    DISPATCH_TYPE(CapsuleShadowCaster, "capsuleshadowcaster");
    DISPATCH_TYPE(Mesh, "mesh");
    DISPATCH_TYPE(Primitive, "primitive");
    DISPATCH_TYPE(Lattice, "lattice");
    DISPATCH_TYPE(Mirror, "mirror");
    DISPATCH_TYPE(Terrain, "terrain");
    DISPATCH_TYPE(Tilemap, "tilemap");
    DISPATCH_TYPE(TilemapLayer, "tilemaplayer");
    DISPATCH_TYPE(Grid, "grid");
    DISPATCH_TYPE(Model, "model");
    DISPATCH_TYPE(Spline, "spline");
#if JASPERENGINE_VOXEL
    DISPATCH_TYPE(VoxelVolume, "voxelvolume");
#endif
    DISPATCH_TYPE(SplineExtrude, "splineextrude");
    DISPATCH_TYPE(SplineInstantiate, "splineinstantiate");
    DISPATCH_TYPE(SplineAnimate, "splineanimate");
    DISPATCH_TYPE(MeshPolygon, "meshpolygon");
    DISPATCH_TYPE(Points, "points");
    DISPATCH_TYPE(LineRenderer, "linerenderer");
    DISPATCH_TYPE(TrailRenderer, "trailrenderer");
    DISPATCH_TYPE(Sprite, "sprite");
    DISPATCH_TYPE(AudioSource, "audiosource");
    DISPATCH_TYPE(RectTransform, "recttransform");
    DISPATCH_TYPE(LayoutGroup, "layoutgroup");
    DISPATCH_TYPE(CanvasGroup, "canvasgroup");
    DISPATCH_TYPE(Polygon, "polygon");
    DISPATCH_TYPE(Text, "text");
    DISPATCH_TYPE(Image, "image");
    DISPATCH_TYPE(Button, "button");
    DISPATCH_TYPE(Panel, "panel");
    DISPATCH_TYPE(Scrollbar, "scrollbar");
    DISPATCH_TYPE(Progressbar, "progressbar");
    DISPATCH_TYPE(InputField, "inputfield");
    DISPATCH_TYPE(OnScreenStick, "onscreenstick");
    DISPATCH_TYPE(OnScreenButton, "onscreenbutton");
    DISPATCH_TYPE(TouchArea, "toucharea");
#if JASPERENGINE_HTMLUI
    DISPATCH_TYPE(UIDocument, "uidocument");
#endif
    DISPATCH_TYPE(Bone, "bone");
#ifdef JASPERENGINE_PHYSICS_2D
    DISPATCH_TYPE(Rigidbody2D, "rigidbody2d");
    DISPATCH_TYPE(Joint2D, "joint2d");
    DISPATCH_TYPE(CharacterController2D, "charactercontroller2d");
#endif
#ifdef JASPERENGINE_PHYSICS_3D
    DISPATCH_TYPE(Rigidbody, "rigidbody");
    DISPATCH_TYPE(Joint3D, "joint3d");
    DISPATCH_TYPE(CharacterController, "charactercontroller");
#endif
    DISPATCH_TYPE(Action, "action");
    DISPATCH_TYPE(Tween, "tween");
    DISPATCH_TYPE(AlphaTween, "alphatween");
    DISPATCH_TYPE(ColorTween, "colortween");
    DISPATCH_TYPE(PositionTween, "positiontween");
    DISPATCH_TYPE(RotationTween, "rotationtween");
    DISPATCH_TYPE(ScaleTween, "scaletween");
    DISPATCH_TYPE(Animation, "animation");
    DISPATCH_TYPE(ParticleSystem, "particlesystem");
    DISPATCH_TYPE(SpriteAnimation, "spriteanimation");
    DISPATCH_TYPE(KeyframeTracks, "keyframetracks");
    DISPATCH_TYPE(MorphTracks, "morphtracks");
    DISPATCH_TYPE(LatticeTracks, "latticetracks");
    DISPATCH_TYPE(RotateTracks, "rotatetracks");
    DISPATCH_TYPE(ScaleTracks, "scaletracks");
    DISPATCH_TYPE(TranslateTracks, "translatetracks");

    #undef DISPATCH_TYPE

    if (!key.empty() && key != "entityhandle") {
        Log::warn("pushEntityHandleByType: unknown type '%s', falling back to EntityHandle", ptrTypeName.c_str());
    }
    return pushEntityHandleTyped<EntityHandle>(L, scene, entity);
}

void LuaBinding::clearLoadedProjectModules() {
    lua_State* L = luastate;
    // scripts may have changed since: compiled again
    clearScriptChunks(L);
    // a new run: Data Assets and their classes are read again (what the last run changed is gone)
    DataAsset::clear(L);
    lua_reload::clearGenerations();
    // a new run warns again about the files it forks
    clearModuleForks();
    if (!L) return;

    // a shared module's state does not outlive its run
    lua_pushnil(L);
    lua_setfield(L, LUA_REGISTRYINDEX, SHARED_SCRIPT_MODULES);

    std::set<std::string> loadedModules;
    collectLoadedModuleNames(L, loadedModules);

    lua_getfield(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);

    for (const std::string& moduleName : loadedModules) {
        if (baselineLuaModules.count(moduleName) > 0) continue;

        lua_pushnil(L);
        lua_setfield(L, -2, moduleName.c_str());
        Log::debug("Cleared Lua project module cache: %s", moduleName.c_str());
    }

    lua_pop(L, 1);
}

namespace {
    // registry keys: the globals as a Play found them (a copy of _G), and what the last Play
    // changed in them ({pre = key -> value before, play = key -> value it left (weak values),
    // keys = key -> true when it removed the global})
    const char* const PLAY_GLOBALS_BEFORE = "jasperengine.playGlobalsBefore";
    const char* const PLAY_GLOBALS_LEFT = "jasperengine.playGlobalsLeft";
}

void LuaBinding::beginPlaySession() {
    lua_State* L = luastate;
    if (!L) return;
    checkLuaThread();
    const int top = lua_gettop(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
    const int globals = lua_gettop(L);

    // what the last Play set, put back as it was before it, unless edit mode changed it since
    if (lua_getfield(L, LUA_REGISTRYINDEX, PLAY_GLOBALS_LEFT) == LUA_TTABLE) {
        const int left = lua_gettop(L);
        lua_getfield(L, left, "pre");
        lua_getfield(L, left, "play");
        lua_getfield(L, left, "keys");
        const int pre = left + 1, play = left + 2, keys = left + 3;
        lua_pushnil(L);
        while (lua_next(L, keys) != 0) {
            const bool removedByPlay = lua_toboolean(L, -1) != 0;
            lua_pop(L, 1);
            lua_pushvalue(L, -1);
            lua_rawget(L, globals);
            lua_pushvalue(L, -2);
            lua_rawget(L, play);
            // a collected play value is gone from the globals as well: changed since
            const bool unchanged = removedByPlay ? lua_isnil(L, -2) : (!lua_isnil(L, -1) && lua_rawequal(L, -1, -2));
            lua_pop(L, 2);
            if (unchanged) {
                lua_pushvalue(L, -1);
                lua_pushvalue(L, -1);
                lua_rawget(L, pre);
                lua_rawset(L, globals);
            }
        }
        lua_pushnil(L);
        lua_setfield(L, LUA_REGISTRYINDEX, PLAY_GLOBALS_LEFT);
    }
    lua_settop(L, globals);

    lua_newtable(L);
    lua_pushnil(L);
    while (lua_next(L, globals) != 0) {
        lua_pushvalue(L, -2);
        lua_insert(L, -2);
        lua_rawset(L, -4);
    }
    lua_setfield(L, LUA_REGISTRYINDEX, PLAY_GLOBALS_BEFORE);
    lua_settop(L, top);
}

void LuaBinding::endPlaySession() {
    lua_State* L = luastate;
    if (!L) return;
    checkLuaThread();
    const int top = lua_gettop(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
    const int globals = lua_gettop(L);
    if (lua_getfield(L, LUA_REGISTRYINDEX, PLAY_GLOBALS_BEFORE) == LUA_TTABLE) {
        const int before = globals + 1;
        lua_createtable(L, 0, 3);
        const int left = lua_gettop(L);
        lua_newtable(L);
        const int pre = lua_gettop(L);
        lua_newtable(L);
        const int play = lua_gettop(L);
        lua_createtable(L, 0, 1);
        lua_pushstring(L, "v");
        lua_setfield(L, -2, "__mode");
        lua_setmetatable(L, play);
        lua_newtable(L);
        const int keys = lua_gettop(L);

        // set or changed by the Play
        lua_pushnil(L);
        while (lua_next(L, globals) != 0) {
            lua_pushvalue(L, -2);
            lua_rawget(L, before);
            if (!lua_rawequal(L, -1, -2)) {
                lua_pushvalue(L, -3);
                lua_pushboolean(L, 0);
                lua_rawset(L, keys);
                lua_pushvalue(L, -3);
                lua_pushvalue(L, -3);
                lua_rawset(L, play);
                if (!lua_isnil(L, -1)) {
                    lua_pushvalue(L, -3);
                    lua_pushvalue(L, -2);
                    lua_rawset(L, pre);
                }
            }
            lua_pop(L, 2);
        }
        // removed by the Play
        lua_pushnil(L);
        while (lua_next(L, before) != 0) {
            lua_pushvalue(L, -2);
            lua_rawget(L, globals);
            const bool gone = lua_isnil(L, -1);
            lua_pop(L, 1);
            if (gone) {
                lua_pushvalue(L, -2);
                lua_pushboolean(L, 1);
                lua_rawset(L, keys);
                lua_pushvalue(L, -2);
                lua_pushvalue(L, -2);
                lua_rawset(L, pre);
            }
            lua_pop(L, 1);
        }
        lua_pushvalue(L, pre);
        lua_setfield(L, left, "pre");
        lua_pushvalue(L, play);
        lua_setfield(L, left, "play");
        lua_pushvalue(L, keys);
        lua_setfield(L, left, "keys");
        lua_pushvalue(L, left);
        lua_setfield(L, LUA_REGISTRYINDEX, PLAY_GLOBALS_LEFT);
        lua_pushnil(L);
        lua_setfield(L, LUA_REGISTRYINDEX, PLAY_GLOBALS_BEFORE);
    }
    lua_settop(L, top);

    // the Play's modules do not reach edit mode (eval_lua, Edit Mode cases): require there loads
    // the file again (#1010)
    clearLoadedProjectModules();

    // The Play's garbage goes now, not during the next Play's frames: an editor session's heap
    // would otherwise carry every Play's leftovers into the collector's work (E135). Twice:
    // what has a finalizer (every engine userdata) is only freed by the cycle after the one
    // that finalized it.
    const int beforeKiB = lua_gc(L, LUA_GCCOUNT, 0);
    lua_gc(L, LUA_GCCOLLECT, 0);
    lua_gc(L, LUA_GCCOLLECT, 0);
    Log::debug("Lua heap at Play stop: %d KiB, %d KiB after a full collection", beforeKiB, lua_gc(L, LUA_GCCOUNT, 0));
}

namespace {
    // registry key: the methods every script instance has
    const char* const SCRIPT_INSTANCE_BASE = "jasperengine.ScriptInstanceBase";

    bool isReservedMember(const char* key) {
        return std::strcmp(key, "enabled") == 0 || std::strcmp(key, "isActiveAndEnabled") == 0 ||
               std::strcmp(key, "gameObject") == 0;
    }

    // The scene, GameObject and entry of the script instance at `index` (a table made by
    // createLuaScriptInstance); the entry is null once the instance is released
    ScriptEntry* instanceEntry(lua_State* L, int index, Scene*& scene, Entity& entity, size_t* scriptIndex = nullptr) {
        index = lua_absindex(L, index);
        scene = nullptr;
        entity = NULL_ENTITY;
        lua_pushstring(L, "scene");
        lua_rawget(L, index);
        if (lua_isuserdata(L, -1)) {
            auto result = luabridge::get<Scene*>(L, -1);
            if (result) scene = result.value();
        }
        lua_pop(L, 1);
        lua_pushstring(L, "entity");
        lua_rawget(L, index);
        entity = lua_isinteger(L, -1) ? static_cast<Entity>(lua_tointeger(L, -1)) : NULL_ENTITY;
        lua_pop(L, 1);
        lua_pushstring(L, "__released");
        lua_rawget(L, index);
        const bool released = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        lua_pushstring(L, "__scriptRef");
        lua_rawget(L, index);
        const lua_Integer ref = lua_isinteger(L, -1) ? lua_tointeger(L, -1) : 0;
        lua_pop(L, 1);
        if (released || !scene || ref == 0 || entity == NULL_ENTITY) {
            return nullptr;
        }
        return ScriptRuntime::findEntry(scene, entity, reinterpret_cast<void*>(static_cast<intptr_t>(ref)), scriptIndex);
    }
}

void LuaBinding::pushScriptInstanceBase(lua_State* L) {
    if (lua_getfield(L, LUA_REGISTRYINDEX, SCRIPT_INSTANCE_BASE) == LUA_TTABLE) {
        return;
    }
    lua_pop(L, 1);
    lua_newtable(L);
    const luaL_Reg methods[] = {
        {"getScript", luaGetScript},
        {"getScripts", luaGetScripts},
        {"getScriptInChildren", luaGetScriptInChildren},
        {"getScriptsInChildren", luaGetScriptsInChildren},
        {"getScriptInParent", luaGetScriptInParent},
        {"hasComponent", luaHasComponent},
        {"getComponent", luaGetComponent},
        {nullptr, nullptr}
    };
    luaL_setfuncs(L, methods, 0);
    // self:startCoroutine, stopCoroutine, stopAllCoroutines, invoke, invokeRepeating, cancelInvoke, isInvoking
    ScriptSchedulerLua::addInstanceMethods(L, -1);
    lua_pushvalue(L, -1);
    lua_setfield(L, LUA_REGISTRYINDEX, SCRIPT_INSTANCE_BASE);
}

bool LuaBinding::pushScriptInstance(lua_State* L, const ScriptEntry& entry) {
    if (entry.type != ScriptType::LUA || !entry.instance) {
        return false;
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, static_cast<int>(reinterpret_cast<intptr_t>(entry.instance)));
    return true;
}

namespace {
    int getFieldUnprotected(lua_State* L) {
        lua_gettable(L, 1);
        return 1;
    }

    // the GameObject wrapper of the members table at `members`, made again when the
    // instance's GameObject is another one (a move to another scene)
    void syncGameObject(lua_State* L, int members, Scene* scene, Entity entity) {
        lua_pushstring(L, "gameObject");
        lua_rawget(L, members);
        if (luabridge::isInstance<GameObject>(L, -1)) {
            auto cached = luabridge::get<GameObject*>(L, -1);
            if (cached && cached.value() && cached.value()->getScene() == scene && cached.value()->getEntity() == entity) {
                lua_pop(L, 1);
                return;
            }
        }
        lua_pop(L, 1);
        lua_pushstring(L, "gameObject");
        if (!scene || entity == NULL_ENTITY || !luabridge::push<GameObject>(L, GameObject(scene, entity))) {
            lua_pushnil(L);
        }
        lua_rawset(L, members);
    }

    // pushes the members table of the instance at `index` (nil when it has none)
    void pushMembers(lua_State* L, int index) {
        if (!lua_getmetatable(L, index)) {
            lua_pushnil(L);
            return;
        }
        lua_pushstring(L, "__members");
        lua_rawget(L, -2);
        lua_remove(L, -2);
    }
}

bool LuaBinding::protectedGetField(lua_State* L, int index, const char* key) {
    index = lua_absindex(L, index);
    lua_pushcfunction(L, getFieldUnprotected);
    lua_pushvalue(L, index);
    lua_pushstring(L, key);
    if (lua_pcall(L, 2, 1, 0) != LUA_OK) {
        lua_pop(L, 1);
        lua_pushnil(L);
        return false;
    }
    return true;
}

void LuaBinding::syncScriptMembers(Scene* scene, Entity entity, const ScriptEntry& entry, bool activeAndEnabled) {
    lua_State* L = luastate;
    if (!L || entry.type != ScriptType::LUA || !entry.instance) {
        return;
    }
    const int top = lua_gettop(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, static_cast<int>(reinterpret_cast<intptr_t>(entry.instance)));
    if (lua_istable(L, -1)) {
        pushMembers(L, -1);
        if (lua_istable(L, -1)) {
            const int members = lua_gettop(L);
            lua_pushstring(L, "enabled");
            lua_pushboolean(L, entry.enabled);
            lua_rawset(L, members);
            lua_pushstring(L, "isActiveAndEnabled");
            lua_pushboolean(L, activeAndEnabled);
            lua_rawset(L, members);
            syncGameObject(L, members, scene, entity);
        }
    }
    lua_settop(L, top);
}

// __index of an instance whose class (the module, upvalue 1) has a metatable of its own (it
// inherits, or is strict) or is shared with other instances: the engine members (upvalue 2),
// the class's own fields, ScriptInstanceBase, then what the class inherits. A plain class needs
// none of this: it holds the members and methods itself, the instance's __index is the class.
int LuaBinding::luaInstanceIndex(lua_State* L) {
    lua_pushvalue(L, 2);
    lua_rawget(L, lua_upvalueindex(2));
    if (!lua_isnil(L, -1)) {
        return 1;
    }
    lua_pop(L, 1);
    lua_pushvalue(L, 2);
    lua_rawget(L, lua_upvalueindex(1));
    if (!lua_isnil(L, -1)) {
        return 1;
    }
    lua_pop(L, 1);
    pushScriptInstanceBase(L);
    lua_pushvalue(L, 2);
    lua_rawget(L, -2);
    if (!lua_isnil(L, -1)) {
        return 1;
    }
    lua_pop(L, 2);
    lua_pushvalue(L, 2);
    lua_gettable(L, lua_upvalueindex(1));
    return 1;
}

// __newindex of a script instance: `self.enabled = x` enables the script (onEnable /
// onDisable), the read-only members refuse, anything else is a field of the instance
int LuaBinding::luaInstanceNewIndex(lua_State* L) {
    if (lua_type(L, 2) == LUA_TSTRING) {
        const char* key = lua_tostring(L, 2);
        if (std::strcmp(key, "enabled") == 0) {
            if (!lua_isboolean(L, 3)) {
                return luaL_error(L, "enabled must be a boolean");
            }
            Scene* scene = nullptr;
            Entity entity = NULL_ENTITY;
            size_t index = 0;
            if (instanceEntry(L, 1, scene, entity, &index)) {
                ScriptRuntime::setScriptEnabled(scene, entity, index, lua_toboolean(L, 3) != 0);
            } else {
                lua_pushstring(L, "__name");
                lua_rawget(L, 1);
                Log::warn("enabled set on a script instance (%s) that was released or is not attached: ignored",
                          lua_isstring(L, -1) ? lua_tostring(L, -1) : "?");
                lua_pop(L, 1);
            }
            return 0;
        }
        if (isReservedMember(key)) {
            return luaL_error(L, "%s is read-only", key);
        }
    }
    lua_settop(L, 3);
    lua_rawset(L, 1);
    return 0;
}

namespace {
    // a value made of GameObject references: resolved once every entity of the scene exists
    bool holdsEntityReferences(const ScriptProperty& prop) {
        return prop.type == ScriptPropertyType::EntityReference ||
               (prop.type == ScriptPropertyType::List && prop.elementType == ScriptPropertyType::EntityReference);
    }

    int pushModuleProperties(lua_State* L) {
        lua_getfield(L, 1, "properties");
        return 1;
    }

    // The properties the module declares that the entry does not hold (added to the script after
    // its scene or prefab was saved, or cooked): their defaults, as the editor would have stored
    // them. A scene the editor opens is refreshed (Project::updateScriptProperties); one loaded at
    // runtime (SceneManager.loadScene, an exported game) is not.
    void setDeclaredPropertyDefaults(lua_State* L, int moduleIndex, int instanceIndex, const ScriptEntry& scriptEntry) {
        // the module's `properties` may come from a class's __index, which may raise
        lua_pushcfunction(L, pushModuleProperties);
        lua_pushvalue(L, moduleIndex);
        if (lua_pcall(L, 1, 1, 0) != LUA_OK || !lua_istable(L, -1)) {
            lua_pop(L, 1);
            return;
        }
        const int properties = lua_gettop(L);
        lua_pushnil(L);
        while (lua_next(L, properties) != 0) {
            if (lua_istable(L, -1)) {
                const int entry = lua_gettop(L);
                lua_getfield(L, entry, "name");
                const std::string name = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : std::string();
                lua_pop(L, 1);
                const bool held = std::any_of(scriptEntry.properties.begin(), scriptEntry.properties.end(),
                                              [&name](const ScriptProperty& prop) { return prop.name == name; });
                if (!name.empty() && !held && !isReservedMember(name.c_str())) {
                    DataAsset::pushPropertyDefault(L, entry);
                    lua_setfield(L, instanceIndex, name.c_str());
                }
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
}

const char* LuaBinding::scriptClassReservedMember(lua_State* L, int moduleIndex) {
    moduleIndex = lua_absindex(L, moduleIndex);
    // a class another instance already holds them in is shared (installScriptClass)
    lua_pushstring(L, "__scriptInstanceClass");
    lua_rawget(L, moduleIndex);
    const bool shared = !lua_isnil(L, -1);
    lua_pop(L, 1);
    if (shared) return nullptr;
    for (const char* reserved : {"enabled", "isActiveAndEnabled", "gameObject"}) {
        lua_pushstring(L, reserved);
        lua_rawget(L, moduleIndex);
        const bool defined = !lua_isnil(L, -1);
        lua_pop(L, 1);
        if (defined) return reserved;
    }
    return nullptr;
}

int LuaBinding::installScriptClass(lua_State* L, int instanceIndex, int moduleIndex) {
    instanceIndex = lua_absindex(L, instanceIndex);
    moduleIndex = lua_absindex(L, moduleIndex);
    // The engine's members of this instance (enabled, isActiveAndEnabled, gameObject: kept
    // current by ScriptRuntime, syncScriptMembers) and ScriptInstanceBase's methods. The class
    // (the module) is one per instance (its chunk runs per instance): a plain one holds them
    // itself, so every lookup on self stays one table hop (instance -> class), as before. A
    // class with a metatable of its own (inheritance, a strict __index), or one shared by
    // several instances, keeps its chain: the members go to a table of their own, asked by a
    // closure.
    lua_pushstring(L, "__scriptInstanceClass");
    lua_rawget(L, moduleIndex);
    const bool shared = !lua_isnil(L, -1);
    lua_pop(L, 1);
    const bool plainModule = !shared && !lua_getmetatable(L, moduleIndex);
    if (!plainModule && !shared) {
        lua_pop(L, 1);
    }
    if (plainModule) {
        lua_pushvalue(L, moduleIndex);
        lua_pushstring(L, "__scriptInstanceClass");
        lua_pushboolean(L, 1);
        lua_rawset(L, moduleIndex);
        // ScriptInstanceBase's methods the class does not define itself
        pushScriptInstanceBase(L);
        lua_pushnil(L);
        while (lua_next(L, -2) != 0) {
            lua_pushvalue(L, -2);
            lua_rawget(L, moduleIndex);
            const bool own = !lua_isnil(L, -1);
            lua_pop(L, 1);
            if (!own) {
                lua_pushvalue(L, -2);
                lua_insert(L, -2);
                lua_rawset(L, moduleIndex);
            } else {
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
    } else {
        lua_newtable(L);
    }
    const int membersIndex = lua_gettop(L);

    // a live instance keeps its metatable (a reload): only the class changes
    if (!lua_getmetatable(L, instanceIndex)) {
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setmetatable(L, instanceIndex);
    }
    if (plainModule) {
        lua_pushvalue(L, moduleIndex);
    } else {
        lua_pushvalue(L, moduleIndex);
        lua_pushvalue(L, membersIndex);
        lua_pushcclosure(L, luaInstanceIndex, 2);
    }
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, luaInstanceNewIndex);
    lua_setfield(L, -2, "__newindex");
    lua_pushvalue(L, membersIndex);
    lua_setfield(L, -2, "__members");
    lua_pop(L, 1);
    return membersIndex;
}

void LuaBinding::rebindScriptClass(lua_State* L, int instanceIndex, int moduleIndex) {
    instanceIndex = lua_absindex(L, instanceIndex);
    moduleIndex = lua_absindex(L, moduleIndex);
    pushMembers(L, instanceIndex);
    const int oldMembers = lua_gettop(L);
    const int members = installScriptClass(L, instanceIndex, moduleIndex);
    if (lua_istable(L, oldMembers)) {
        for (const char* key : {"enabled", "isActiveAndEnabled", "gameObject"}) {
            lua_pushstring(L, key);
            lua_pushstring(L, key);
            lua_rawget(L, oldMembers);
            lua_rawset(L, members);
        }
    }
    lua_settop(L, oldMembers - 1);
}

bool LuaBinding::createLuaScriptInstance(lua_State* L, Scene* scene, Entity entity, ScriptEntry& scriptEntry) {
    for (const auto& prop : scriptEntry.properties) {
        if (isReservedMember(prop.name.c_str())) {
            Log::error("Lua script '%s': property '%s' uses a reserved name (every script has enabled, isActiveAndEnabled "
                       "and gameObject); rename it. The script does not run.", scriptEntry.className.c_str(), prop.name.c_str());
            return false;
        }
    }

    // A cached live chunk shares its _ENV upvalue with functions returned to live scripts.
    // Preview chunks must never rebind that upvalue or enter the live chunk cache.
    const bool preview = isPreviewContext();
    // the shared mode (#565): the file's module once a run made it (an instance, or require)
    const bool shared = sharedScriptModulesOn && !preview;
    const std::string sharedKey = shared ? sharedModuleKey(scriptEntry.path.str()) : std::string();
    const bool reused = shared && pushSharedModuleByKey(L, sharedKey);
    if (!reused) {
        auto chunk = preview ? scriptChunks.end() : scriptChunks.find(scriptEntry.path);
        if (chunk == scriptChunks.end()) {
            std::string luaFile = std::string("lua://") + scriptEntry.path;
            Data filedata;
            if (filedata.open(luaFile.c_str()) != FileErrors::FILEDATA_OK) {
                Log::error("Lua script file not found: %s", scriptEntry.path.c_str());
                return false;
            }

            const std::string chunkName = lua_reload::chunkName(scriptEntry.path.str());
            int loadStatus = luaL_loadbuffer(L, (const char*)filedata.getMemPtr(), filedata.length(), chunkName.c_str());
            if (loadStatus != LUA_OK) {
                logLuaError("Failed to load Lua file '%s': %s", scriptEntry.path.c_str(), getLuaStackErrorString(L, -1).c_str());
                lua_pop(L, 1);
                return false;
            }
            if (preview){
                if (pushPreviewEnvironment(L) && !lua_setupvalue(L, -2, 1)) lua_pop(L, 1);
            }else{
                chunk = scriptChunks.emplace(scriptEntry.path, luaL_ref(L, LUA_REGISTRYINDEX)).first;
            }
        }
        if (!preview) lua_rawgeti(L, LUA_REGISTRYINDEX, chunk->second);

        int status = pcallWithTraceback(L, 0, 1);
        if (status != LUA_OK) {
            logLuaError("Failed to execute Lua module '%s': %s", scriptEntry.className.c_str(), getLuaStackErrorString(L, -1).c_str());
            lua_pop(L, 1);
            return false;
        }
    }

    if (!lua_istable(L, -1)) {
        Log::error("Lua module '%s' did not return a table", scriptEntry.className.c_str());
        lua_pop(L, 1);
        return false;
    }
    const int moduleIndex = lua_gettop(L);
    if (shared && !reused) {
        lua_pushvalue(L, moduleIndex);
        storeSharedModule(L, sharedKey);
    }

    // The instance: its fields first (raw), then its metatable
    lua_newtable(L);

    lua_pushstring(L, scriptEntry.className.c_str());
    lua_setfield(L, -2, "__name");

    if (!luabridge::push<Scene*>(L, scene)) {
        Log::error("Failed to push scene to Lua");
        lua_pop(L, 2);
        return false;
    }
    lua_setfield(L, -2, "scene");

    lua_pushinteger(L, static_cast<lua_Integer>(entity));
    lua_setfield(L, -2, "entity");

    // Set script properties (EntityReference ones, and lists of them, are resolved in a second pass)
    for (auto& prop : scriptEntry.properties) {
        if (holdsEntityReferences(prop)) {
            lua_pushnil(L);
        } else {
            pushScriptPropertyValue(L, scene, prop);
        }
        lua_setfield(L, -2, prop.name.c_str());
    }
    setDeclaredPropertyDefaults(L, moduleIndex, lua_gettop(L), scriptEntry);

    // the class may not define the engine's members either (a class another instance already
    // holds them in is shared: below)
    if (const char* reserved = scriptClassReservedMember(L, moduleIndex)) {
        Log::error("Lua script '%s': its table defines '%s', a member every script has (enabled, isActiveAndEnabled, "
                   "gameObject); rename it. The script does not run.", scriptEntry.className.c_str(), reserved);
        lua_pop(L, 2);
        return false;
    }
    if (shared) {
        // every instance keeps its engine members in a table of its own, never in the module
        // require() callers share
        lua_pushstring(L, "__scriptInstanceClass");
        lua_pushboolean(L, 1);
        lua_rawset(L, moduleIndex);
    }

    const int instanceIndex = lua_gettop(L);
    const int membersIndex = installScriptClass(L, instanceIndex, moduleIndex);
    lua_pushboolean(L, scriptEntry.enabled);
    lua_setfield(L, membersIndex, "enabled");
    lua_pushboolean(L, scriptEntry.enabled && scene->isEntityCreated(entity) && scene->isEntityActiveInHierarchy(entity));
    lua_setfield(L, membersIndex, "isActiveAndEnabled");
    syncGameObject(L, membersIndex, scene, entity);
    lua_pop(L, 1); // members

    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    scriptEntry.instance = reinterpret_cast<void*>(static_cast<intptr_t>(ref));
    // the refs are reused: the generation tells this instance from an earlier one (main thread)
    static uint64_t instanceGenerations = 0;
    scriptEntry.instanceGeneration = ++instanceGenerations;

    // lets RegisterEngineEvent and the instance's members find this entry
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    lua_pushstring(L, "__scriptRef");
    lua_pushinteger(L, ref);
    lua_rawset(L, -3);
    lua_pop(L, 1);
    for (auto& prop : scriptEntry.properties) {
        prop.luaRef = ref;
    }

    lua_pop(L, 1); // pop module
    if (!shared && !preview) {
        const std::string key = sharedModuleKey(scriptEntry.path.str());
        ++liveInstanceFiles[key];
        if (requiredModuleFiles.count(key)) warnForkedModule(key);
    }
    ScriptMessages::notifyReceiversChanged(scene, entity);
    return true;
}

void LuaBinding::registerMathClassesIn(lua_State* L) {
#ifndef DISABLE_LUA_BINDINGS
    registerMathClasses(L);
    hardenClassTables(L);
#endif
}

void LuaBinding::setScriptChunk(lua_State* L, const std::string& path, int index) {
    lua_pushvalue(L, index);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    auto chunk = scriptChunks.find(path);
    if (chunk != scriptChunks.end()) {
        luaL_unref(L, LUA_REGISTRYINDEX, chunk->second);
        chunk->second = ref;
    } else {
        scriptChunks.emplace(path, ref);
    }
}

void LuaBinding::invalidateScriptChunk(const std::string& path) {
    checkLuaThread();
    auto chunk = scriptChunks.find(path);
    if (chunk == scriptChunks.end()) return;
    if (luastate) luaL_unref(luastate, LUA_REGISTRYINDEX, chunk->second);
    scriptChunks.erase(chunk);
}

std::vector<std::string> LuaBinding::scriptChunkPaths() {
    std::vector<std::string> paths;
    paths.reserve(scriptChunks.size());
    for (const auto& [path, ref] : scriptChunks) paths.push_back(path);
    return paths;
}

namespace {
    // one value of a script property (or of its list) pushed; a reference left at None is nil, in
    // a list false (an array keeps its length)
    void pushScriptValue(lua_State* L, Scene* scene, const ScriptProperty& prop, const ScriptPropertyValue& value, bool element) {
        const auto pushNone = [L, element]() {
            if (element) lua_pushboolean(L, 0);
            else lua_pushnil(L);
        };
        if (std::holds_alternative<EntityReference>(value)) {
            const EntityReference& entRef = std::get<EntityReference>(value);
            bool found = false;
            if (entRef.entity != NULL_ENTITY) {
                Scene* targetScene = entRef.sceneId != 0 ? SceneManager::getScenePtr(entRef.sceneId) : scene;
                found = LuaBinding::pushScriptObject(L, targetScene, entRef.entity, prop.ptrTypeName);
            }
            if (!found) pushNone();
        } else if (std::holds_alternative<bool>(value)) {
            lua_pushboolean(L, std::get<bool>(value));
        } else if (std::holds_alternative<int>(value)) {
            lua_pushinteger(L, std::get<int>(value));
        } else if (std::holds_alternative<float>(value)) {
            lua_pushnumber(L, std::get<float>(value));
        } else if (std::holds_alternative<std::string>(value)) {
            lua_pushstring(L, std::get<std::string>(value).c_str());
        } else if (std::holds_alternative<Vector2>(value)) {
            if (!luabridge::push<Vector2>(L, std::get<Vector2>(value))) lua_pushnil(L);
        } else if (std::holds_alternative<Vector3>(value)) {
            if (!luabridge::push<Vector3>(L, std::get<Vector3>(value))) lua_pushnil(L);
        } else if (std::holds_alternative<Vector4>(value)) {
            if (!luabridge::push<Vector4>(L, std::get<Vector4>(value))) lua_pushnil(L);
        } else if (std::holds_alternative<PrefabAsset>(value) && !std::get<PrefabAsset>(value).isEmpty()) {
            // a prefab property left at None stays nil
            if (!luabridge::push<PrefabAsset>(L, std::get<PrefabAsset>(value))) pushNone();
        } else if (std::holds_alternative<AssetRef>(value) && std::get<AssetRef>(value).isSet()) {
            const AssetRef& ref = std::get<AssetRef>(value);
            if (prop.assetType == DataAsset::ASSET_TYPE) {
                // the asset's shared table (S95 REQ-22): by its GUID, else by its path
                std::string error;
                if (!DataAsset::push(L, ref.guid.isNull() ? ref.path : ref.guid.str(), &error) &&
                        (ref.guid.isNull() || ref.path.empty() || !DataAsset::push(L, ref.path, &error))) {
                    Log::warn("Script property '%s': the Data Asset %s does not load: %s", prop.name.c_str(), ref.path.c_str(), error.c_str());
                    pushNone();
                }
            } else if (!luabridge::push<ScriptAssetRef>(L, ScriptAssetRef(ref))) {
                pushNone();
            }
        } else if (std::holds_alternative<ScriptPropertyList>(value)) {
            const ScriptPropertyList& list = std::get<ScriptPropertyList>(value);
            lua_createtable(L, static_cast<int>(list.items.size()), 0);
            for (size_t i = 0; i < list.items.size(); i++) {
                pushScriptValue(L, scene, prop, scriptPropertyValueOf(list.items[i]), true);
                lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
            }
        } else if (prop.type == ScriptPropertyType::List) {
            lua_newtable(L);
        } else {
            pushNone();
        }
    }

}

void LuaBinding::pushScriptPropertyValue(lua_State* L, Scene* scene, const ScriptProperty& prop) {
    if (prop.type == ScriptPropertyType::EntityReference && !std::holds_alternative<EntityReference>(prop.value)) {
        lua_pushnil(L);
        return;
    }
    pushScriptValue(L, scene, prop, prop.value, false);
}

bool LuaBinding::pushScriptObject(lua_State* L, Scene* scene, Entity entity, const std::string& className) {
    if (!scene || entity == NULL_ENTITY || !scene->isEntityCreated(entity)) {
        return false;
    }
    // enabled or not (Unity: a reference to a disabled component is still that component)
    if (ScriptComponent* scriptComp = scene->findComponent<ScriptComponent>(entity)) {
        for (auto& script : scriptComp->scripts) {
            // until it is released (onDestroy still finds it, as Unity's components)
            if (script.type == ScriptType::LUA && script.instance &&
                    (className.empty() || script.className == className)) {
                lua_rawgeti(L, LUA_REGISTRYINDEX, static_cast<int>(reinterpret_cast<intptr_t>(script.instance)));
                return true;
            }
        }
    }
    return pushEntityHandleByType(L, scene, entity, className);
}

void LuaBinding::resolveLuaScriptReferences(lua_State* L, Scene* scene, ScriptEntry& scriptEntry) {
    int ref = static_cast<int>(reinterpret_cast<intptr_t>(scriptEntry.instance));
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);

    for (auto& prop : scriptEntry.properties) {
        if (!holdsEntityReferences(prop)) continue;
        pushScriptPropertyValue(L, scene, prop);
        lua_setfield(L, -2, prop.name.c_str());
    }

    lua_pop(L, 1);
}

bool LuaBinding::callLuaScriptMethod(Scene* scene, Entity entity, const std::string& method, const std::vector<AnimationEventArg>& args,
                                     bool integers) {
    return ScriptMessages::sendNamed(scene, entity, method, args, integers);
}

#ifdef JASPERENGINE_PHYSICS_3D
void LuaBinding::callScriptHook(Scene* scene, Entity entity, const char* function, const ControllerColliderHit& hit) {
    lua_State* L = luastate;
    if (!L || !scene) return;
    ScriptComponent* scripts = scene->findComponent<ScriptComponent>(entity);
    if (!scripts) return;
    // a copy of the instance refs: the hook may add or remove scripts
    std::vector<std::pair<int, std::string>> instances;
    for (const ScriptEntry& entry : scripts->scripts) {
        if (entry.type == ScriptType::LUA && entry.enabled && entry.instance)
            instances.emplace_back(static_cast<int>(reinterpret_cast<intptr_t>(entry.instance)), entry.className);
    }
    for (const auto& [ref, className] : instances) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
        lua_getfield(L, -1, function);
        if (lua_isfunction(L, -1)) {
            lua_pushvalue(L, -2);
            if (!luabridge::push<ControllerColliderHit>(L, hit)) {
                lua_pop(L, 3);
                continue;
            }
            if (pcallWithTraceback(L, 2, 0) != LUA_OK) {
                logLuaError("Lua %s() failed for '%s': %s", function, className.c_str(), getLuaStackErrorString(L, -1).c_str());
                lua_pop(L, 1);
            }
        } else {
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
}
#endif
namespace {
    // the first enabled (else first) Lua script `className` of the GameObject and its declared
    // property `name`; false when either is missing
    bool findAnimatedScriptField(Scene* scene, Entity entity, const std::string& className, const std::string& name,
                                 ScriptEntry*& entryOut, ScriptProperty*& propertyOut, size_t index) {
        ScriptComponent* scripts = (scene && scene->isEntityCreated(entity)) ? scene->findComponent<ScriptComponent>(entity) : nullptr;
        if (!scripts) {
            return false;
        }
        ScriptEntry* chosen = nullptr;
        if (index != SIZE_MAX) {
            if (index >= scripts->scripts.size() || scripts->scripts[index].type != ScriptType::LUA ||
                scripts->scripts[index].className != className) {
                return false;
            }
            chosen = &scripts->scripts[index];
        }
        for (ScriptEntry& entry : scripts->scripts) {
            if (index != SIZE_MAX) {
                break;
            }
            if (entry.type != ScriptType::LUA || entry.className != className) {
                continue;
            }
            if (!chosen || (!chosen->enabled && entry.enabled)) {
                chosen = &entry;
            }
            if (chosen->enabled) {
                break;
            }
        }
        if (!chosen) {
            return false;
        }
        for (ScriptProperty& property : chosen->properties) {
            if (property.name == name) {
                entryOut = chosen;
                propertyOut = &property;
                return true;
            }
        }
        return false;
    }

    bool scriptValueToFloats(const ScriptPropertyValue& value, ScriptPropertyType type, float* out) {
        switch (type) {
            case ScriptPropertyType::Bool:
                if (!std::holds_alternative<bool>(value)) return false;
                out[0] = std::get<bool>(value) ? 1.0f : 0.0f;
                return true;
            case ScriptPropertyType::Int:
                if (std::holds_alternative<int>(value)) { out[0] = (float)std::get<int>(value); return true; }
                if (std::holds_alternative<float>(value)) { out[0] = std::round(std::get<float>(value)); return true; }
                return false;
            case ScriptPropertyType::Float:
                if (std::holds_alternative<float>(value)) { out[0] = std::get<float>(value); return true; }
                if (std::holds_alternative<int>(value)) { out[0] = (float)std::get<int>(value); return true; }
                return false;
            case ScriptPropertyType::Vector2:
                if (!std::holds_alternative<Vector2>(value)) return false;
                out[0] = std::get<Vector2>(value).x; out[1] = std::get<Vector2>(value).y;
                return true;
            case ScriptPropertyType::Vector3:
            case ScriptPropertyType::Color3: {
                if (!std::holds_alternative<Vector3>(value)) return false;
                const Vector3& v = std::get<Vector3>(value);
                out[0] = v.x; out[1] = v.y; out[2] = v.z;
                return true;
            }
            case ScriptPropertyType::Vector4:
            case ScriptPropertyType::Color4: {
                if (!std::holds_alternative<Vector4>(value)) return false;
                const Vector4& v = std::get<Vector4>(value);
                out[0] = v.x; out[1] = v.y; out[2] = v.z; out[3] = v.w;
                return true;
            }
            default:
                return false;
        }
    }

    // the Lua value at `index` as floats of `type` (false when it is another type)
    bool luaValueToFloats(lua_State* L, int index, ScriptPropertyType type, float* out) {
        switch (type) {
            case ScriptPropertyType::Bool:
                if (!lua_isboolean(L, index)) return false;
                out[0] = lua_toboolean(L, index) ? 1.0f : 0.0f;
                return true;
            case ScriptPropertyType::Int:
            case ScriptPropertyType::Float:
                if (lua_type(L, index) != LUA_TNUMBER) return false;
                out[0] = (float)lua_tonumber(L, index);
                return true;
            case ScriptPropertyType::Vector2: {
                if (!luabridge::isInstance<Vector2>(L, index)) return false;
                auto v = luabridge::get<Vector2>(L, index);
                if (!v) return false;
                out[0] = v.value().x; out[1] = v.value().y;
                return true;
            }
            case ScriptPropertyType::Vector3:
            case ScriptPropertyType::Color3: {
                if (!luabridge::isInstance<Vector3>(L, index)) return false;
                auto v = luabridge::get<Vector3>(L, index);
                if (!v) return false;
                out[0] = v.value().x; out[1] = v.value().y; out[2] = v.value().z;
                return true;
            }
            case ScriptPropertyType::Vector4:
            case ScriptPropertyType::Color4: {
                if (!luabridge::isInstance<Vector4>(L, index)) return false;
                auto v = luabridge::get<Vector4>(L, index);
                if (!v) return false;
                out[0] = v.value().x; out[1] = v.value().y; out[2] = v.value().z; out[3] = v.value().w;
                return true;
            }
            default:
                return false;
        }
    }
}

bool LuaBinding::getLuaScriptProperty(Scene* scene, Entity entity, const std::string& className, const std::string& name,
                                      ScriptPropertyType type, float* out, size_t index) {
    ScriptEntry* entry = nullptr;
    ScriptProperty* property = nullptr;
    if (!findAnimatedScriptField(scene, entity, className, name, entry, property, index)) {
        return false;
    }
    lua_State* L = luastate;
    if (L && entry->instance) {
        checkLuaThread();
        const int top = lua_gettop(L);
        lua_rawgeti(L, LUA_REGISTRYINDEX, static_cast<int>(reinterpret_cast<intptr_t>(entry->instance)));
        if (lua_istable(L, -1)) {
            lua_pushstring(L, name.c_str());
            lua_rawget(L, -2);
            const bool ok = luaValueToFloats(L, -1, type, out);
            lua_settop(L, top);
            if (ok) {
                return true;
            }
        }
        lua_settop(L, top);
    }
    return scriptValueToFloats(property->value, type, out);
}

bool LuaBinding::setLuaScriptProperty(Scene* scene, Entity entity, const std::string& className, const std::string& name,
                                      ScriptPropertyType type, const float* in, size_t index) {
    ScriptEntry* entry = nullptr;
    ScriptProperty* property = nullptr;
    if (!findAnimatedScriptField(scene, entity, className, name, entry, property, index)) {
        return false;
    }
    // the stored value first (the Inspector shows it in play mode)
    switch (type) {
        case ScriptPropertyType::Bool: property->value = in[0] > 0.5f; break;
        case ScriptPropertyType::Int: property->value = (int)std::lround(in[0]); break;
        case ScriptPropertyType::Float: property->value = in[0]; break;
        case ScriptPropertyType::Vector2: property->value = Vector2(in[0], in[1]); break;
        case ScriptPropertyType::Vector3:
        case ScriptPropertyType::Color3: property->value = Vector3(in[0], in[1], in[2]); break;
        case ScriptPropertyType::Vector4:
        case ScriptPropertyType::Color4: property->value = Vector4(in[0], in[1], in[2], in[3]); break;
        default: return false;
    }
    lua_State* L = luastate;
    if (!L || !entry->instance) {
        return true;
    }
    checkLuaThread();
    const int top = lua_gettop(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, static_cast<int>(reinterpret_cast<intptr_t>(entry->instance)));
    if (!lua_istable(L, -1)) {
        lua_settop(L, top);
        return true;
    }
    lua_pushstring(L, name.c_str());
    bool pushed = true;
    switch (type) {
        case ScriptPropertyType::Bool: lua_pushboolean(L, in[0] > 0.5f); break;
        case ScriptPropertyType::Int: lua_pushinteger(L, (lua_Integer)std::llround(in[0])); break;
        case ScriptPropertyType::Float: lua_pushnumber(L, in[0]); break;
        // a fresh userdata per change: a table holding the old value never sees it mutate
        case ScriptPropertyType::Vector2: pushed = static_cast<bool>(luabridge::push<Vector2>(L, Vector2(in[0], in[1]))); break;
        case ScriptPropertyType::Vector3:
        case ScriptPropertyType::Color3: pushed = static_cast<bool>(luabridge::push<Vector3>(L, Vector3(in[0], in[1], in[2]))); break;
        case ScriptPropertyType::Vector4:
        case ScriptPropertyType::Color4: pushed = static_cast<bool>(luabridge::push<Vector4>(L, Vector4(in[0], in[1], in[2], in[3]))); break;
        default: pushed = false; break;
    }
    if (pushed) {
        // raw: a declared property is a plain field of the instance (never an engine member)
        lua_rawset(L, -3);
    }
    lua_settop(L, top);
    return pushed;
}

void LuaBinding::releaseLuaScriptInstance(Scene* scene, ScriptEntry& scriptEntry) {
    // async work owned by the instance (HTTP requests with owner = self) ends without its
    // callbacks
    AsyncOwners::scriptInstanceReleased(scriptEntry.instance);
    int ref = static_cast<int>(reinterpret_cast<intptr_t>(scriptEntry.instance));
    // its coroutines and timers end with it (destroy, scene unload, Play stop), while the
    // instance still exists for their to-be-closed variables
    ScriptScheduler::cancelOwner(scriptEntry.instance);
    Entity entity = NULL_ENTITY;
    if (luastate) {
        // Event listeners it owns go, `enabled` assignments to it are ignored
        lua_rawgeti(luastate, LUA_REGISTRYINDEX, ref);
        if (lua_istable(luastate, -1)) {
            lua_pushstring(luastate, "entity");
            lua_rawget(luastate, -2);
            entity = lua_isinteger(luastate, -1) ? static_cast<Entity>(lua_tointeger(luastate, -1)) : NULL_ENTITY;
            lua_pop(luastate, 1);
            lua_pushstring(luastate, "__released");
            lua_pushboolean(luastate, 1);
            lua_rawset(luastate, -3);
            pushMembers(luastate, -1);
            if (lua_istable(luastate, -1)) {
                lua_pushboolean(luastate, 0);
                lua_setfield(luastate, -2, "enabled");
                lua_pushboolean(luastate, 0);
                lua_setfield(luastate, -2, "isActiveAndEnabled");
            }
            lua_pop(luastate, 1);
            // D4's notes of the instance (ui-multitouch): its table address can be reused
            ScriptMessages::forgetLegacySubscriptions(lua_topointer(luastate, -1));
            // the Event listeners it owns go now, so nothing keeps it alive
            ScriptEvent::releaseOwner(luastate, -1);
        }
        lua_pop(luastate, 1);
    }
    removeScriptSubscriptions(ref);
    if (!isPreviewContext()) {
        const auto live = liveInstanceFiles.find(sharedModuleKey(scriptEntry.path.str()));
        if (live != liveInstanceFiles.end() && live->second > 0) --live->second;
    }
    // the ref is free for another instance: its lifecycle state goes first
    ScriptRuntime::forgetInstance(scriptEntry.instance);
    releaseLuaRef(ref);
    scriptEntry.instance = nullptr;
    for (auto& prop : scriptEntry.properties) {
        prop.luaRef = 0;
    }
    if (scene && entity != NULL_ENTITY) {
        ScriptMessages::notifyReceiversChanged(scene, entity);
    }
}

namespace {
    // A GameObject wrapper in a field of a moved script that points at a moved GameObject
    // follows it (the wrapper object itself, so whoever else holds it sees it too)
    void rebindHandle(lua_State* L, int index, Scene* from, Scene* to, const std::unordered_map<Entity, Entity>& moved) {
        if (lua_type(L, index) != LUA_TUSERDATA || !luabridge::isInstance<EntityHandle>(L, index)) {
            return;
        }
        auto handle = luabridge::get<EntityHandle*>(L, index);
        if (!handle || !handle.value() || handle.value()->getScene() != from) {
            return;
        }
        auto it = moved.find(handle.value()->getEntity());
        if (it != moved.end()) {
            handle.value()->rebind(to, it->second);
        }
    }
}

void LuaBinding::rebindLuaScripts(Scene* from, Scene* to, const std::unordered_map<Entity, Entity>& moved) {
    lua_State* L = luastate;
    if (!L || !from || !to) return;
    const int top = lua_gettop(L);
    for (const auto& [oldEntity, newEntity] : moved) {
        ScriptComponent* scripts = to->isEntityCreated(newEntity) ? to->findComponent<ScriptComponent>(newEntity) : nullptr;
        if (!scripts) continue;
        for (const ScriptEntry& entry : scripts->scripts) {
            if (!pushScriptInstance(L, entry)) continue;
            const int instance = lua_gettop(L);
            if (lua_istable(L, instance)) {
                lua_pushstring(L, "scene");
                if (!luabridge::push<Scene*>(L, to)) {
                    lua_pushnil(L);
                }
                lua_rawset(L, instance);
                lua_pushstring(L, "entity");
                lua_pushinteger(L, static_cast<lua_Integer>(newEntity));
                lua_rawset(L, instance);
                // its own fields (entity reference properties, wrappers it made): one level
                lua_pushnil(L);
                while (lua_next(L, instance) != 0) {
                    rebindHandle(L, -1, from, to, moved);
                    lua_pop(L, 1);
                }
            }
            lua_settop(L, top);
        }
    }
    lua_settop(L, top);
}

void LuaBinding::createLuaScripts(Scene* scene) {
    if (!scene) return;
    auto scriptsArray = scene->getComponentArray<ScriptComponent>();
    std::vector<Entity> entities;
    entities.reserve(scriptsArray->size());
    for (size_t i = 0; i < scriptsArray->size(); i++) {
        entities.push_back(scriptsArray->getEntity(i));
    }
    createLuaScripts(scene, entities);
}

void LuaBinding::createLuaScripts(Scene* scene, const std::vector<Entity>& entities) {
    if (!scene) return;

    lua_State* L = luastate;
    if (!L) {
        Log::error("Lua state not initialized");
        return;
    }

    // PASS 1: an instance for every Lua entry, enabled or not (Unity: a disabled component
    // exists); EntityReference properties wait for pass 2. The component is looked up again
    // for every script: a module's chunk could make GameObjects, which moves the components.
    std::vector<std::pair<Entity, const void*>> created;
    for (Entity entity : entities) {
        for (size_t s = 0; scene->isEntityCreated(entity); s++) {
            ScriptComponent* scriptComp = scene->findComponent<ScriptComponent>(entity);
            if (!scriptComp || s >= scriptComp->scripts.size()) break;
            ScriptEntry& scriptEntry = scriptComp->scripts[s];
            if (scriptEntry.type != ScriptType::LUA || scriptEntry.instance) continue;
            if (createLuaScriptInstance(L, scene, entity, scriptEntry)) {
                created.push_back({entity, scriptEntry.instance});
            }
        }
    }

    // PASS 2: their entity references, now that every instance exists (missing or broken
    // files have none)
    for (const auto& [entity, instance] : created) {
        if (ScriptEntry* scriptEntry = ScriptRuntime::findEntry(scene, entity, instance)) {
            resolveLuaScriptReferences(L, scene, *scriptEntry);
        }
    }
}

void LuaBinding::initializeLuaScripts(Scene* scene) {
    if (!scene) return;
    if (!luastate) {
        Log::error("Lua state not initialized");
        return;
    }

    createLuaScripts(scene);
    // all init, then all onEnable; start waits for the first frame
    ScriptRuntime::awakeScene(scene);

    // the scene's HTML documents run their <script type="text/lua"> from now on (phase 2)
    scene->getSystem<UIDocumentSystem>()->startDocumentScripts();
}

void LuaBinding::initializeLuaScripts(Scene* scene, const std::vector<Entity>& entities) {
    if (!scene) return;
    createLuaScripts(scene, entities);
    ScriptRuntime::awakeEntities(scene, entities);
}

void LuaBinding::cleanupLuaScripts(Scene* scene) {
    if (!scene) return;

    // onDisable, then onDestroy of every script still alive (a no-op when the scene was
    // unloaded before: a scene load, Play stop)
    ScriptRuntime::unloadScenes({scene});

    auto scriptsArray = scene->getComponentArray<ScriptComponent>();

    for (size_t i = 0; i < scriptsArray->size(); i++) {
        ScriptComponent& scriptComp = scriptsArray->getComponentFromIndex(i);
        for (auto& scriptEntry : scriptComp.scripts) {
            if (scriptEntry.type != ScriptType::LUA) continue;
            if (scriptEntry.instance) {
                releaseLuaScriptInstance(scene, scriptEntry);
            }
        }
    }

    // what the scripts made in the scene's HTML documents (listeners, data models) goes too
    scene->getSystem<UIDocumentSystem>()->releaseScriptState();
}

void LuaBinding::cleanupLuaScripts(Scene* scene, const std::vector<Entity>& entities) {
    if (!scene) return;

    // onDisable, then onDestroy of every script first (Unity), while the others still run
    ScriptRuntime::destroyEntities(scene, entities);

    for (Entity entity : entities) {
        if (!scene->isEntityCreated(entity)) continue;
        ScriptComponent* scriptComp = scene->findComponent<ScriptComponent>(entity);
        if (!scriptComp) continue;
        for (auto& scriptEntry : scriptComp->scripts) {
            if (scriptEntry.type == ScriptType::LUA && scriptEntry.instance) {
                releaseLuaScriptInstance(scene, scriptEntry);
            }
        }
    }
}

void jasperengine::warnNilEnumValue(lua_State* L) {
    // the first frame with a line: a property set runs its setter from LuaBridge's __newindex
    std::string where = "?";
    lua_Debug ar;
    for (int level = 1; level <= 4 && lua_getstack(L, level, &ar); level++) {
        if (lua_getinfo(L, "Sl", &ar) && ar.currentline > 0) {
            where = std::string(ar.short_src) + ":" + std::to_string(ar.currentline);
            break;
        }
    }
    static std::unordered_set<std::string> warned;
    if (warned.insert(where).second) {
        Log::warn("%s: nil given for an enum, read as its first value (0): a misspelled enum member is nil", where.c_str());
    }
}
