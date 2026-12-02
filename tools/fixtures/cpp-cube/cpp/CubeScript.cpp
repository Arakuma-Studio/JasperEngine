#include "CubeScript.h"
#include "Log.h"

using namespace jasperengine;

CubeScript::CubeScript(Scene* scene, Entity entity): ScriptBase(scene, entity) {
    REGISTER_ENGINE_EVENT(onUpdate);
}

void CubeScript::onUpdate() {
    if (!logged) {
        logged = true;
        Log::print("[CPPCUBE] the C++ script runs\n");
    }
}
