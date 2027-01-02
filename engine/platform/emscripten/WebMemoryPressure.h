// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// When a web game gets a low-memory warning. A phone's browser ends a page long before the 2 GB
// WebAssembly may grow to, and says nothing first, so the warning counts against a budget. Free of
// Emscripten: the unit tests include it.

#include <algorithm>
#include <cstdint>

namespace jasperengine::web {

    // what a page on a phone or tablet may use before its warning when the project sets no budget
    // (Project Settings > Player > Web > Memory Budget): an estimate, browsers publish no figure
    constexpr uint64_t PHONE_MEMORY_BUDGET = 768ull << 20;

    // `setMiB` 0: automatic; `heapMax`: the most the page's WebAssembly memory may grow to
    inline uint64_t memoryBudget(int setMiB, bool phone, uint64_t heapMax){
        const uint64_t budget = setMiB > 0 ? uint64_t(setMiB) << 20 : phone ? PHONE_MEMORY_BUDGET : heapMax;
        return std::min(budget, heapMax);
    }

    class MemoryPressure {
    public:
        // `use`: the share of the budget in use. True at 90 %, then again for each further 10 %
        // (WebAssembly's memory only grows); a use back under 80 % starts anew
        bool update(double use){
            if (use < 0.8) next = 0.9;
            if (use < next) return false;
            next = use + 0.1;
            return true;
        }
    private:
        double next = 0.9;
    };

}
