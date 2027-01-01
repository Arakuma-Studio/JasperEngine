// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef ENTITYMARKSET_H
#define ENTITYMARKSET_H

#include "Entity.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace jasperengine {

    // A set of entities filled and cleared many times a frame: clear() keeps the storage (an
    // unordered_set allocates a node per entity each time), so only a larger fill allocates
    class EntityMarkSet {
    private:
        struct Slot {
            Entity entity = NULL_ENTITY;
            uint32_t pass = 0;      // in the set while it is the current one
        };

        std::vector<Slot> slots;    // a power of two, at most half full
        size_t count = 0;
        uint32_t pass = 1;

        // where the entity is, or the free slot it would take
        size_t find(Entity entity) const{
            const size_t mask = slots.size() - 1;
            const uint32_t hash = (uint32_t)entity * 2654435769u;
            size_t at = (hash ^ (hash >> 16)) & mask;
            while (slots[at].pass == pass && slots[at].entity != entity)
                at = (at + 1) & mask;
            return at;
        }

        void grow(){
            std::vector<Slot> old(slots.empty() ? 64 : slots.size() * 2);
            old.swap(slots);
            for (const Slot& slot : old){
                if (slot.pass == pass)
                    slots[find(slot.entity)] = slot;
            }
        }

    public:
        bool empty() const { return count == 0; }
        size_t size() const { return count; }

        bool contains(Entity entity) const{
            return count > 0 && slots[find(entity)].pass == pass;
        }

        void insert(Entity entity){
            if ((count + 1) * 2 > slots.size())
                grow();
            Slot& slot = slots[find(entity)];
            if (slot.pass == pass)
                return;
            slot = Slot{entity, pass};
            count++;
        }

        void clear(){
            count = 0;
            if (++pass == 0){       // wrapped: the marks of old passes would count again
                for (Slot& slot : slots)
                    slot.pass = 0;
                pass = 1;
            }
        }
    };

}

#endif //ENTITYMARKSET_H
