// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "LoopLimits.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace jasperengine::editor::shadercost {

// a namespace of its own: HalfPrecision.cpp names the same instructions, and a unity build merges the two
namespace loopspirv {
namespace {

    // the SPIR-V 1.0 numbers this file needs (the specification's section 3)
    enum LoopOp : uint32_t {
        OpUndef = 1, OpExtInst = 12, OpTypeInt = 21, OpTypeFloat = 22, OpTypePointer = 32, OpConstantTrue = 41,
        OpConstant = 43, OpSpecConstant = 50, OpSpecConstantOp = 52, OpFunction = 54, OpFunctionParameter = 55, OpFunctionEnd = 56,
        OpFunctionCall = 57, OpVariable = 59, OpLoad = 61, OpStore = 62, OpCopyMemory = 63, OpAccessChain = 65, OpInBoundsAccessChain = 66,
        OpArrayLength = 68, OpVectorExtractDynamic = 77, OpVectorShuffle = 79, OpCompositeExtract = 81, OpCompositeInsert = 82,
        OpCopyObject = 83, OpTranspose = 84, OpSampledImage = 86, OpImageSampleImplicitLod = 87, OpImageRead = 98, OpImageWrite = 99, OpImage = 100,
        OpImageQuerySizeLod = 103, OpImageQueryLod = 105, OpImageQuerySamples = 107, OpConvertFToU = 109, OpFConvert = 115,
        OpBitcast = 124, OpIAdd = 128, OpFAdd = 129, OpISub = 130, OpFSub = 131, OpFMul = 133, OpFDiv = 136, OpLogicalOr = 166,
        OpLogicalAnd = 167, OpLogicalNot = 168, OpIEqual = 170, OpFUnordGreaterThanEqual = 191, OpShiftRightLogical = 194,
        OpShiftLeftLogical = 196, OpFwidthCoarse = 215, OpPhi = 245, OpLoopMerge = 246, OpSelectionMerge = 247, OpLabel = 248,
        OpBranch = 249, OpBranchConditional = 250, OpSwitch = 251, OpUnreachable = 255
    };
    enum LoopStorage : uint32_t { kUniformConstant = 0, kInput = 1, kUniform = 2, kOutput = 3, kPrivate = 6, kFunction = 7, kPushConstant = 9, kStorageBuffer = 12 };

    // What a value is made of, as bits; none: constants alone
    using LoopSources = uint32_t;
    constexpr LoopSources kFromUniform = 1, kFromPixel = 2, kFromUnknown = 4;

    using BlockSet = std::unordered_set<uint32_t>;

    struct LoopInstruction {
        uint32_t op = 0;
        const uint32_t* at = nullptr;
        uint32_t words = 0;
        uint32_t block = 0;      // the label it stands under
        // 0 is no id: a short instruction of a damaged module leads nowhere
        uint32_t word(uint32_t i) const { return i < words ? at[i] : 0; }
    };

    struct LoopBlock {
        LoopInstruction merge;       // OpLoopMerge or OpSelectionMerge, or op 0
        LoopInstruction end;
        std::vector<uint32_t> next;
    };

    struct LoopStore {
        uint32_t pointer = 0, value = 0, block = 0;
    };

    struct LoopArgument {
        uint32_t function = 0, index = 0;
    };

    struct LoopExit {
        uint32_t condition = 0;
        bool leavesWhenTrue = true;
        bool everyTurn = true;              // it is reached in each turn: no selection or inner loop around it
        std::vector<uint32_t> around;       // the conditions of the selections around it
    };

    struct FoundLoop {
        uint32_t header = 0, merge = 0, next = 0;
        BlockSet blocks;
        std::vector<LoopExit> exits;
    };

    // Values out of values
    bool isPure(uint32_t op) {
        return (op >= OpVectorExtractDynamic && op <= OpTranspose) || (op >= OpConvertFToU && op <= OpFwidthCoarse);
    }

    bool isComparison(uint32_t op) { return op >= OpIEqual && op <= OpFUnordGreaterThanEqual; }

    // The instructions that are followed. The id of another one is never defined here, so what uses it is unknown.
    bool hasResult(uint32_t op) {
        return isPure(op) || op == OpUndef || op == OpExtInst || (op >= OpConstantTrue && op <= OpSpecConstantOp) || op == OpFunctionCall ||
               op == OpVariable || op == OpLoad || op == OpAccessChain || op == OpInBoundsAccessChain || op == OpArrayLength || op == OpPhi ||
               (op >= OpSampledImage && op <= OpImageQuerySamples && op != OpImageWrite);
    }

    class LoopModule {
    public:
        explicit LoopModule(const std::vector<uint32_t>& spirv): words(spirv) {}

        // False for a damaged module
        bool read() {
            constexpr size_t kHeader = 5;
            if (words.size() < kHeader || words[0] != 0x07230203) return false;
            uint32_t function = 0, block = 0, parameter = 0;
            for (size_t at = kHeader; at < words.size();) {
                LoopInstruction in{words[at] & 0xffff, &words[at], words[at] >> 16, block};
                if (in.words == 0 || at + in.words > words.size()) return false;
                at += in.words;
                switch (in.op) {
                    case OpTypeInt:
                    case OpTypeFloat:
                    case OpTypePointer: define(in, 1); break;
                    case OpFunction: function = in.word(2); parameter = 0; break;
                    case OpFunctionParameter:
                        define(in, 2);
                        parameters[in.word(2)] = {function, parameter++};
                        break;
                    case OpFunctionEnd: function = block = 0; break;
                    case OpLabel:
                        if (function == 0) return false;
                        block = in.word(1);
                        blocks[block];
                        order.push_back(block);
                        break;
                    case OpLoopMerge:
                    case OpSelectionMerge: blocks[block].merge = in; break;
                    case OpStore:
                    case OpCopyMemory: storeTo(in.word(1), in.word(2), block); break;
                    default:
                        if (in.op >= OpBranch && in.op <= OpUnreachable) {
                            if (block == 0) return false;
                            endBlock(blocks[block], in, function);
                            block = 0;
                        } else if (!hasResult(in.op)) {
                            if (block != 0) others.emplace(in.word(2), in.op);
                        } else {
                            define(in, 2);
                            if (in.op == OpVariable && in.words > 4) storeTo(in.word(2), in.word(4), 0);
                            if (in.op != OpFunctionCall) break;
                            calls[in.word(3)].push_back(in);
                            for (uint32_t i = 4; i < in.words; i++) arguments[in.word(i)].push_back({in.word(3), i - 4});
                        }
                }
            }
            for (const auto& [id, b] : blocks) {
                if (b.end.op == 0) return false;
                for (uint32_t next : b.next)
                    if (!blocks.count(next)) return false;
            }
            return !blocks.empty() && findLoops();
        }

        const LoopInstruction* definition(uint32_t id) const {
            const auto it = definitions.find(id);
            return it == definitions.end() ? nullptr : &it->second;
        }

        const std::vector<uint32_t>& words;
        std::unordered_map<uint32_t, LoopInstruction> definitions;
        std::unordered_map<uint32_t, uint32_t> others;                           // what an id is that is not followed
        std::unordered_map<uint32_t, LoopBlock> blocks;
        std::vector<uint32_t> order;                                             // of the blocks, as the module has them
        std::unordered_map<uint32_t, std::vector<LoopStore>> stores;             // by the variable or parameter they end in
        std::unordered_map<uint32_t, LoopArgument> parameters;                   // the function and place of a parameter
        std::unordered_map<uint32_t, std::vector<LoopArgument>> arguments;       // the calls an id is passed to
        std::unordered_map<uint32_t, std::vector<LoopInstruction>> calls;        // by the function they call
        std::unordered_map<uint32_t, std::vector<std::pair<uint32_t, uint32_t>>> returns;   // (value, block) of a function
        std::vector<FoundLoop> loops;
        std::unordered_map<uint32_t, std::vector<uint32_t>> around;              // the selections around a block

        // The variable or parameter a pointer leads into, and the indices on the way
        uint32_t base(uint32_t pointer, std::vector<uint32_t>* indices = nullptr) const {
            for (int steps = 0; steps < 64; steps++) {
                const LoopInstruction* in = definition(pointer);
                if (!in || (in->op != OpAccessChain && in->op != OpInBoundsAccessChain && in->op != OpCopyObject)) return pointer;
                for (uint32_t i = 4; indices && i < in->words; i++) indices->push_back(in->word(i));
                pointer = in->word(3);
            }
            return 0;
        }

    private:
        void define(const LoopInstruction& in, uint32_t resultWord) { definitions.emplace(in.word(resultWord), in); }

        void storeTo(uint32_t pointer, uint32_t value, uint32_t block) { stores[base(pointer)].push_back({pointer, value, block}); }

        void endBlock(LoopBlock& block, const LoopInstruction& in, uint32_t function) {
            block.end = in;
            if (in.op == OpBranch) block.next = {in.word(1)};
            else if (in.op == OpBranchConditional) block.next = {in.word(2), in.word(3)};
            else if (in.op == OpSwitch) {
                block.next = {in.word(2)};
                for (uint32_t i = 4; i < in.words; i += 2) block.next.push_back(in.word(i));
            } else if (in.words > 1) returns[function].push_back({in.word(1), in.block});   // OpReturnValue
        }

        BlockSet reach(std::vector<uint32_t> todo, const BlockSet& stop) const {
            BlockSet seen;
            while (!todo.empty()) {
                const uint32_t id = todo.back();
                todo.pop_back();
                if (stop.count(id) || !seen.insert(id).second) continue;
                const LoopBlock& block = blocks.at(id);
                todo.insert(todo.end(), block.next.begin(), block.next.end());
            }
            return seen;
        }

        bool findLoops() {
            for (uint32_t id : order) {
                const LoopBlock& block = blocks[id];
                if (block.merge.op != OpLoopMerge) continue;
                FoundLoop loop{id, block.merge.word(1), block.merge.word(2), {}, {}};
                if (!blocks.count(loop.merge) || !blocks.count(loop.next)) return false;
                loop.blocks = reach({id}, {loop.merge});
                loops.push_back(std::move(loop));
            }
            for (uint32_t id : order) {
                const LoopBlock& block = blocks[id];
                if (block.merge.op != OpSelectionMerge) continue;
                BlockSet stop{block.merge.word(1), id};
                if (const FoundLoop* loop = innermost(id)) stop.insert({loop->merge, loop->next, loop->header});
                for (uint32_t inside : reach(block.next, stop)) around[inside].push_back(id);
            }
            for (FoundLoop& loop : loops) findExits(loop);
            return true;
        }

        const FoundLoop* innermost(uint32_t block) const {
            const FoundLoop* found = nullptr;
            for (const FoundLoop& loop : loops)
                if (loop.blocks.count(block) && (!found || loop.blocks.size() < found->blocks.size())) found = &loop;
            return found;
        }

        // An exit is a branch between a way to the next turn and one that has none
        void findExits(FoundLoop& loop) {
            std::unordered_map<uint32_t, std::vector<uint32_t>> before;
            for (uint32_t id : loop.blocks)
                for (uint32_t next : blocks[id].next) before[next].push_back(id);
            BlockSet stays;
            std::vector<uint32_t> todo = before[loop.header];
            while (!todo.empty()) {
                const uint32_t id = todo.back();
                todo.pop_back();
                if (!loop.blocks.count(id) || !stays.insert(id).second || id == loop.header) continue;
                todo.insert(todo.end(), before[id].begin(), before[id].end());
            }
            for (uint32_t id : order) {
                if (!stays.count(id)) continue;
                const LoopBlock& block = blocks[id];
                auto leaves = [&](uint32_t next) { return next != loop.header && !stays.count(next); };
                if (std::none_of(block.next.begin(), block.next.end(), leaves)) continue;
                if (block.end.op != OpBranchConditional && block.end.op != OpSwitch) continue;
                LoopExit exit{block.end.word(1), leaves(block.next.front()), block.end.op == OpBranchConditional && innermost(id) == &loop, {}};
                for (uint32_t selection : around[id]) {
                    if (selection == id || !loop.blocks.count(selection)) continue;
                    exit.around.push_back(blocks[selection].end.word(1));
                    exit.everyTurn = false;
                }
                loop.exits.push_back(std::move(exit));
            }
        }
    };

    // Reads one loop: follows values backwards through every store to a variable, wherever it stands
    class LoopReader {
    public:
        LoopReader(const LoopModule& module, const FoundLoop& loop): module(module), loop(loop) { findCounters(); }

        ShaderLoop read() {
            ShaderLoop result;
            // a counter in a phi: an optimiser's work, which this reader does not follow
            for (const auto& [id, in] : module.definitions)
                if (in.op == OpPhi && in.block == loop.header) return result;
            if (loop.exits.empty()) return result;
            note(loop.exits.size());
            bool uniform = false, pixelCount = false, unknown = false, pixel = false;
            for (const LoopExit& exit : loop.exits) {
                atoms.clear();
                split(exit.condition, exit.leavesWhenTrue, exit.everyTurn, 0);
                for (uint32_t condition : exit.around) split(condition, true, false, 0);
                LoopSources all = 0;
                LoopSources end = 0;       // what the counter itself is compared with
                for (const Atom& atom : atoms) {
                    note((atom.leavesWhenTrue ? 2u : 0u) + (atom.enough ? 1u : 0u));
                    const LoopInstruction* in = module.definition(atom.value);
                    const bool compares = in && isComparison(in->op);
                    const uint32_t counter = compares ? (counterOf(in->word(3)) ? counterOf(in->word(3)) : counterOf(in->word(4))) : 0;
                    LoopSources found = sources({atom.value});
                    if (counter != 0) {
                        found |= start(counter);
                        end |= found;
                        if (found == 0 && atom.enough) limit(*in, counter, atom.leavesWhenTrue, result.maximum);
                    }
                    all |= found;
                }
                // the turns stop there, whatever else can stop them
                if (end & kFromUniform) uniform = true;
                else if (end & kFromPixel) pixelCount = true;
                else if (all & kFromUnknown) unknown = true;
                else if (all & kFromPixel) pixel = true;
                else if (all & kFromUniform) uniform = true;
            }
            result.count = uniform ? LoopCount::Uniform : pixelCount ? LoopCount::PixelCount : unknown ? LoopCount::Unknown : pixel ? LoopCount::Pixel : LoopCount::Constant;
            result.end = noted;
            return result;
        }

    private:
        struct Atom {
            uint32_t value = 0;
            bool leavesWhenTrue = true;
            bool enough = false;       // it alone ends the loop
        };

        // A condition at its && and ||, also where they were compiled to branches (a phi)
        void split(uint32_t value, bool leavesWhenTrue, bool enough, int depth) {
            const LoopInstruction* in = module.definition(value);
            if (in && depth < 64) {
                if (in->op == OpLogicalNot) return split(in->word(3), !leavesWhenTrue, enough, depth + 1);
                if (in->op == OpLogicalOr || in->op == OpLogicalAnd) {
                    const bool each = enough && (in->op == OpLogicalOr) == leavesWhenTrue;
                    split(in->word(3), leavesWhenTrue, each, depth + 1);
                    return split(in->word(4), leavesWhenTrue, each, depth + 1);
                }
                if (in->op == OpPhi && in->words == 7) {
                    const auto before = module.blocks.find(in->word(4));
                    bool isOr = false, isAnd = false;
                    if (before != module.blocks.end() && before->second.end.op == OpBranchConditional) {
                        const LoopInstruction& end = before->second.end;
                        const LoopInstruction* test = module.definition(end.word(1));
                        const bool same = end.word(1) == in->word(3), opposite = test && test->op == OpLogicalNot && test->word(3) == in->word(3);
                        const bool whenTrue = end.word(2) == in->block;
                        isAnd = (same && !whenTrue) || (opposite && whenTrue);
                        isOr = (same && whenTrue) || (opposite && !whenTrue);
                    }
                    const bool each = enough && ((isOr && leavesWhenTrue) || (isAnd && !leavesWhenTrue));
                    split(in->word(3), leavesWhenTrue, each, depth + 1);
                    return split(in->word(5), leavesWhenTrue, each, depth + 1);
                }
                if (in->op == OpLoad)
                    if (const LoopStore* only = onlyStore(in->word(3))) return split(only->value, leavesWhenTrue, enough, depth + 1);
            }
            atoms.push_back({value, leavesWhenTrue, enough});
        }

        // The one store to a whole variable of a function, which nothing else writes
        const LoopStore* onlyStore(uint32_t pointer) const {
            const LoopInstruction* variable = module.definition(pointer);
            const auto stores = module.stores.find(pointer);
            if (!variable || variable->op != OpVariable || variable->word(3) != kFunction || module.arguments.count(pointer)) return nullptr;
            if (stores == module.stores.end() || stores->second.size() != 1 || stores->second.front().pointer != pointer) return nullptr;
            return &stores->second.front();
        }

        // A counter is a variable that the loop only steps by a constant
        void findCounters() {
            for (const auto& [variable, stores] : module.stores) {
                const LoopInstruction* in = module.definition(variable);
                if (!in || in->op != OpVariable || in->word(3) != kFunction || module.arguments.count(variable)) continue;
                bool steps = false, other = false;
                for (const LoopStore& store : stores) {
                    if (!loop.blocks.count(store.block)) continue;
                    (store.pointer == variable && stepOf(store.value, variable) ? steps : other) = true;
                }
                if (steps && !other) counters.insert(variable);
            }
        }

        // `variable + constant` and its like
        const LoopInstruction* stepOf(uint32_t value, uint32_t variable) const {
            const LoopInstruction* in = module.definition(value);
            if (!in || !((in->op >= OpIAdd && in->op <= OpFDiv) || (in->op >= OpShiftRightLogical && in->op <= OpShiftLeftLogical))) return nullptr;
            const LoopInstruction *left = module.definition(in->word(3)), *right = module.definition(in->word(4));
            if (!left || !right) return nullptr;
            auto loads = [&](const LoopInstruction& operand) { return operand.op == OpLoad && operand.word(3) == variable; };
            auto constant = [](const LoopInstruction& operand) { return operand.op == OpConstant || operand.op == OpSpecConstant; };
            return (loads(*left) && constant(*right)) || (loads(*right) && constant(*left)) ? in : nullptr;
        }

        // The counter an operand is, but for a conversion or a constant added to it; 0 for none
        uint32_t counterOf(uint32_t value, bool* plain = nullptr) const {
            for (int steps = 0; steps < 16; steps++) {
                const LoopInstruction* in = module.definition(value);
                if (!in) return 0;
                if (in->op == OpLoad) return counters.count(in->word(3)) ? in->word(3) : 0;
                if ((in->op >= OpConvertFToU && in->op <= OpFConvert) || in->op == OpBitcast) {
                    value = in->word(3);
                } else if (in->op >= OpIAdd && in->op <= OpFDiv) {
                    const LoopInstruction *left = module.definition(in->word(3)), *right = module.definition(in->word(4));
                    if (!left || !right) return 0;
                    if (plain) *plain = false;
                    if (right->op == OpConstant || right->op == OpSpecConstant) value = in->word(3);
                    else if (left->op == OpConstant || left->op == OpSpecConstant) value = in->word(4);
                    else return 0;
                } else return 0;
            }
            return 0;
        }

        std::optional<double> number(uint32_t id) const {
            const LoopInstruction* in = module.definition(id);
            if (!in || (in->op != OpConstant && in->op != OpSpecConstant)) return std::nullopt;
            const LoopInstruction* type = module.definition(in->word(1));
            if (!type || type->word(2) != 32) return std::nullopt;
            const uint32_t bits = in->word(3);
            if (type->op == OpTypeFloat) {
                float value = 0.0f;
                std::memcpy(&value, &bits, sizeof(value));
                return value;
            }
            return type->word(3) != 0 ? static_cast<double>(static_cast<int32_t>(bits)) : static_cast<double>(bits);
        }

        // The turns until `counter op constant` ends the loop: a start, a step and a limit that are constants
        void limit(const LoopInstruction& comparison, uint32_t counter, bool leavesWhenTrue, std::optional<uint32_t>& maximum) const {
            bool plain = true;
            const bool swapped = counterOf(comparison.word(3)) != counter;
            if (counterOf(comparison.word(swapped ? 4 : 3), &plain) != counter || !plain) return;
            const std::optional<double> end = number(comparison.word(swapped ? 3 : 4));
            std::optional<double> begin, step;
            for (const LoopStore& store : module.stores.at(counter)) {
                std::optional<double>& value = loop.blocks.count(store.block) ? step : begin;
                if (value) return;
                if (&value == &begin) value = number(store.value);
                else if (const LoopInstruction* in = stepOf(store.value, counter)) {
                    const bool constantFirst = number(in->word(3)).has_value();
                    value = number(in->word(constantFirst ? 3 : 4));
                    if (value && (in->op == OpISub || in->op == OpFSub) && !constantFirst) value = -*value;
                    else if (in->op != OpIAdd && in->op != OpFAdd) return;
                }
                if (!value) return;
            }
            if (!end || !begin || !step || *step == 0.0) return;

            // the comparison as `counter ? constant`, true while the loop goes on
            enum { Less, LessEqual, Greater, GreaterEqual, NotEqual, None } stay = None;
            switch (comparison.op) {
                case 171: case 182: case 183: stay = leavesWhenTrue ? None : NotEqual; break;       // I, FOrd, FUnord NotEqual
                case 170: case 180: case 181: stay = leavesWhenTrue ? NotEqual : None; break;       // Equal
                case 176: case 177: case 184: case 185: stay = Less; break;
                case 178: case 179: case 188: case 189: stay = LessEqual; break;
                case 172: case 173: case 186: case 187: stay = Greater; break;
                case 174: case 175: case 190: case 191: stay = GreaterEqual; break;
            }
            if (stay == None) return;
            if (stay != NotEqual) {
                if (swapped) stay = stay == Less ? Greater : stay == LessEqual ? GreaterEqual : stay == Greater ? Less : LessEqual;
                if (leavesWhenTrue) stay = stay == Less ? GreaterEqual : stay == LessEqual ? Greater : stay == Greater ? LessEqual : Less;
                if ((stay == Less || stay == LessEqual) != (*step > 0.0)) return;
            }
            const double distance = (*end - *begin) / *step;
            double turns = stay == Less || stay == Greater ? std::ceil(distance) : stay == NotEqual ? distance : std::floor(distance) + 1.0;
            if (stay == NotEqual && (turns < 0.0 || turns != std::floor(turns))) return;
            turns = std::max(turns, 0.0);
            if (turns > 4294967295.0) return;
            maximum = std::min(maximum.value_or(0xffffffffu), static_cast<uint32_t>(turns));
        }

        // What a counter starts at
        LoopSources start(uint32_t counter) {
            std::vector<uint32_t> values, steps;
            const std::vector<LoopStore>& stores = module.stores.at(counter);
            for (const LoopStore& store : stores) (loop.blocks.count(store.block) ? steps : values).push_back(store.value);
            sources(std::move(steps));   // a constant each, for the fingerprint alone
            return sources(std::move(values));
        }

        void note(uint64_t value) {
            noted = (noted ^ value) * 0x100000001b3ull;
            noted ^= noted >> 29;
        }

        // An id by its place among the ones met so far: two modules number the same code differently
        void noteId(uint32_t id) { note(met.emplace(id, met.size()).first->second); }

        void noteInstruction(uint32_t id) {
            const LoopInstruction* in = module.definition(id);
            if (!in) {
                const auto other = module.others.find(id);
                return note(other == module.others.end() ? 0u : other->second);
            }
            note(in->op);
            // the literals; every other word from the third on is an id
            const bool constant = in->op >= OpConstantTrue && in->op <= OpSpecConstantOp;
            const uint32_t literals = constant ? 3 : in->op == OpCompositeExtract ? 4 : in->op == OpCompositeInsert || in->op == OpVectorShuffle ? 5 : ~0u;
            for (uint32_t i = 3; i < in->words; i++) {
                if (i >= literals || in->op == OpVariable || (in->op == OpExtInst && i == 4)) note(in->word(i));
                else if (in->op != OpExtInst || i > 4) noteId(in->word(i));
            }
        }

        // Everything the values are computed from
        LoopSources sources(std::vector<uint32_t> values) {
            LoopSources found = 0;
            std::unordered_set<uint32_t> seen, contents, written;
            std::vector<uint32_t> pointers, parameters;
            while (true) {
                if (!values.empty()) {
                    const uint32_t id = values.back();
                    values.pop_back();
                    if (!seen.insert(id).second) continue;
                    noteInstruction(id);
                    found |= follow(id, values, pointers);
                } else if (!pointers.empty()) {
                    const uint32_t id = pointers.back();
                    pointers.pop_back();
                    if (!contents.insert(id).second) continue;
                    noteInstruction(id);
                    found |= open(id, values, pointers, parameters);
                } else if (!parameters.empty()) {
                    const uint32_t id = parameters.back();
                    parameters.pop_back();
                    if (written.insert(id).second) writes(id, values, parameters);
                } else return found;
            }
        }

        LoopSources follow(uint32_t id, std::vector<uint32_t>& values, std::vector<uint32_t>& pointers) {
            const LoopInstruction* in = module.definition(id);
            if (!in) return kFromUnknown;
            const uint32_t op = in->op;
            auto operands = [&](uint32_t from, uint32_t to) {
                for (uint32_t i = from; i < std::min(in->words, to); i++) values.push_back(in->word(i));
            };
            if (op == OpUndef || (op >= OpConstantTrue && op <= OpSpecConstantOp)) return 0;
            if (op == OpLoad) {
                if (counters.count(in->word(3))) return 0;
                const uint32_t variable = module.base(in->word(3), &values);
                pointers.push_back(variable);
                return 0;
            }
            if (op == OpExtInst) return operands(5, ~0u), 0;
            if (op == OpFunctionParameter) {
                const LoopArgument& parameter = module.parameters.at(id);
                if (const auto calls = module.calls.find(parameter.function); calls != module.calls.end())
                    for (const LoopInstruction& call : calls->second) values.push_back(call.word(4 + parameter.index));
                return 0;
            }
            if (op == OpFunctionCall) {
                const auto returns = module.returns.find(in->word(3));
                if (returns == module.returns.end()) return kFromUnknown;
                for (const auto& [value, block] : returns->second) {
                    values.push_back(value);
                    if (returns->second.size() > 1) decides(block, values);
                }
                return 0;
            }
            if (op == OpPhi) {
                for (uint32_t i = 3; i + 1 < in->words; i += 2) {
                    values.push_back(in->word(i));
                    decides(in->word(i + 1), values);
                }
                return 0;
            }
            if (op == OpArrayLength || (op >= OpImageQuerySizeLod && op <= OpImageQuerySamples && op != OpImageQueryLod)) return kFromUniform;
            if ((op >= OpImageSampleImplicitLod && op <= OpImageRead) || op == OpImageQueryLod) return texture(id, *in);
            if (op == OpSampledImage || op == OpImage) return 0;
            if (op == OpCompositeExtract) return operands(3, 4), 0;                               // then come literals
            if (op == OpCompositeInsert || op == OpVectorShuffle) return operands(3, 5), 0;
            if (isPure(op)) return operands(3, ~0u), 0;
            return kFromUnknown;
        }

        // A texel is the pixel's own when its coordinates are; else the whole draw reads the same one
        LoopSources texture(uint32_t id, const LoopInstruction& in) {
            const auto [known, added] = textures.emplace(id, 0u);
            if (!added) return known->second;      // also one that is read to find its own coordinates
            std::vector<uint32_t> coordinates{in.word(4)};
            const LoopSources from = sources(std::move(coordinates));
            const LoopSources result = from & kFromPixel ? kFromPixel : from | kFromUniform;
            textures[id] = result;
            return result;
        }

        // What a variable or a pointer parameter can hold
        LoopSources open(uint32_t id, std::vector<uint32_t>& values, std::vector<uint32_t>& pointers, std::vector<uint32_t>& parameters) {
            const LoopInstruction* in = module.definition(id);
            if (!in) return kFromUnknown;
            if (in->op == OpFunctionParameter) {
                const LoopArgument& parameter = module.parameters.at(id);
                if (const auto calls = module.calls.find(parameter.function); calls != module.calls.end())
                    for (const LoopInstruction& call : calls->second) pointers.push_back(module.base(call.word(4 + parameter.index), &values));
                parameters.push_back(id);
                return 0;
            }
            if (in->op != OpVariable) return kFromUnknown;
            switch (in->word(3)) {
                case kUniformConstant:     // a uniform outside a block; no texture comes here, only its coordinates do
                case kUniform:
                case kPushConstant:
                case kStorageBuffer: return kFromUniform;
                case kInput: return kFromPixel;
                case kOutput:
                case kPrivate:
                case kFunction: parameters.push_back(id); return 0;
                default: return kFromUnknown;
            }
        }

        // The values stored to a variable or a pointer parameter, here and by the functions it is passed to
        void writes(uint32_t id, std::vector<uint32_t>& values, std::vector<uint32_t>& parameters) {
            if (const auto stores = module.stores.find(id); stores != module.stores.end()) {
                for (const LoopStore& store : stores->second) {
                    values.push_back(store.value);
                    module.base(store.pointer, &values);
                    if (stores->second.size() > 1) decides(store.block, values);
                }
            }
            const auto passed = module.arguments.find(id);
            if (passed == module.arguments.end()) return;
            // in the order of the calls: the parameters' own order is that of their ids, which the fingerprint must not see
            for (const LoopArgument& argument : passed->second)
                for (const auto& [parameter, place] : module.parameters)
                    if (place.function == argument.function && place.index == argument.index) parameters.push_back(parameter);
        }

        // Which of several stores a value comes from: the conditions of the selections and the other loops around it
        void decides(uint32_t block, std::vector<uint32_t>& values) const {
            if (const auto selections = module.around.find(block); selections != module.around.end())
                for (uint32_t selection : selections->second) values.push_back(module.blocks.at(selection).end.word(1));
            for (const FoundLoop& other : module.loops) {
                if (other.header == loop.header || !other.blocks.count(block)) continue;
                for (const LoopExit& exit : other.exits) values.push_back(exit.condition);
            }
        }

        const LoopModule& module;
        const FoundLoop& loop;
        std::unordered_set<uint32_t> counters;
        std::unordered_map<uint32_t, LoopSources> textures;
        std::vector<Atom> atoms;
        uint64_t noted = 0xcbf29ce484222325ull;      // ShaderLoop::end
        std::unordered_map<uint32_t, uint64_t> met;
    };

}
}

std::optional<std::vector<ShaderLoop>> shaderLoops(const std::vector<uint32_t>& spirv) {
    loopspirv::LoopModule module(spirv);
    if (!module.read()) return std::nullopt;
    std::vector<ShaderLoop> loops;
    for (const loopspirv::FoundLoop& loop : module.loops) loops.push_back(loopspirv::LoopReader(module, loop).read());
    return loops;
}

LoopCount shaderLoopCount(const std::optional<std::vector<ShaderLoop>>& loops) {
    if (!loops) return LoopCount::Unknown;
    LoopCount count = LoopCount::Constant;
    for (const LoopCount next : {LoopCount::Pixel, LoopCount::Unknown, LoopCount::PixelCount, LoopCount::Uniform})
        if (std::any_of(loops->begin(), loops->end(), [next](const ShaderLoop& loop) { return loop.count == next; })) count = next;
    return count;
}

std::vector<ShaderLoop> boundedLoops(const std::optional<std::vector<ShaderLoop>>& loops) {
    std::vector<ShaderLoop> bounded;
    for (const ShaderLoop& loop : loops.value_or(std::vector<ShaderLoop>()))
        if (loop.count != LoopCount::Constant && loop.count != LoopCount::Pixel) bounded.push_back(loop);
    return bounded;
}

std::string loopTurnsText(const std::vector<ShaderLoop>& bounded) {
    if (bounded.empty()) return "no such loop";
    std::set<uint32_t, std::greater<>> turns;
    bool unknown = false;
    for (const ShaderLoop& loop : bounded) {
        if (loop.maximum) turns.insert(*loop.maximum);
        else unknown = true;
    }
    std::string text;
    size_t left = turns.size();
    for (const uint32_t number : turns) text += std::to_string(number) + (--left > 1 ? ", " : left == 1 ? " and " : turns.size() == 1 && number == 1 ? " turn" : " turns");
    if (unknown) text += std::string(text.empty() ? "" : " and ") + "a maximum that is not known";
    return text;
}

LoopTurns compareLoopTurns(const std::optional<std::vector<ShaderLoop>>& before, const std::optional<std::vector<ShaderLoop>>& after) {
    if (!before || !after) return LoopTurns::Other;
    std::vector<ShaderLoop> from = boundedLoops(before), to = boundedLoops(after);
    // the most turns first; without a maximum last, by what ends them
    const auto key = [](const ShaderLoop& loop) { return std::make_tuple(!loop.maximum, ~loop.maximum.value_or(0), loop.count, loop.maximum ? 0 : loop.end); };
    const auto order = [&key](const ShaderLoop& a, const ShaderLoop& b) { return key(a) < key(b); };
    std::sort(from.begin(), from.end(), order);
    std::sort(to.begin(), to.end(), order);
    const auto same = [&key](const ShaderLoop& a, const ShaderLoop& b) { return key(a) == key(b) && (a.maximum || a.end != 0); };
    if (std::equal(from.begin(), from.end(), to.begin(), to.end(), same)) return LoopTurns::Same;

    // a loop that one version does not have takes no turn there
    bool fewer = false, more = false;
    for (size_t i = 0; i < std::max(from.size(), to.size()); i++) {
        const std::optional<uint32_t> was = i < from.size() ? from[i].maximum : 0u, is = i < to.size() ? to[i].maximum : 0u;
        if (!was || !is) return LoopTurns::Other;
        fewer |= *is < *was;
        more |= *is > *was;
    }
    return fewer == more ? LoopTurns::Other : fewer ? LoopTurns::Fewer : LoopTurns::More;
}

}
