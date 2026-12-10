// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#ifndef DrawSource_h
#define DrawSource_h

// The GameObject a draw is for (docs/specs/profiler-attribution.md R4, R5): RenderSystem names it
// around its entity draws, the pass recorder copies it into the draw list's records, and a draw
// the backend holds back (automatic GPU instancing) keeps it until it is submitted. Only while the
// draw list records: otherwise a DrawSourceScope is one load and a branch. Main thread only (the
// thread that draws).

#include "Export.h"
#include "ecs/Entity.h"

namespace jasperengine {

    struct DrawSource {
        const void* scene = nullptr;    // the Scene: compared with the live ones, never dereferenced
        Entity entity = NULL_ENTITY;
    };

    namespace drawsource {
        // the draw list records (the pass recorder sets it at each pass's start)
        JASPERENGINE_API extern bool recording;
        JASPERENGINE_API extern DrawSource current;
    }

    class DrawSourceScope {
    public:
        DrawSourceScope(const void* scene, Entity entity){
            if (drawsource::recording){
                saved = drawsource::current;
                drawsource::current = {scene, entity};
                active = true;
            }
        }
        // a held draw's source again, around its submission
        explicit DrawSourceScope(const DrawSource& source){
            if (drawsource::recording){
                saved = drawsource::current;
                drawsource::current = source;
                active = true;
            }
        }
        ~DrawSourceScope(){
            if (active)
                drawsource::current = saved;
        }
        DrawSourceScope(const DrawSourceScope&) = delete;
        DrawSourceScope& operator=(const DrawSourceScope&) = delete;
    private:
        DrawSource saved;
        bool active = false;
    };

}

#endif /* DrawSource_h */
