// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/HalfPrecision.h"

#include <array>
#include <initializer_list>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace jasperengine::editor::shadercost {

namespace {

    // the SPIR-V 1.0 numbers this file needs (the specification's section 3)
    enum SpirvOp : uint32_t {
        OpLine = 8, OpTypeBool = 20, OpTypeInt = 21, OpTypeFloat = 22, OpTypeVector = 23, OpTypeMatrix = 24, OpTypeArray = 28,
        OpTypeStruct = 30, OpTypeFunction = 33, OpConstant = 43, OpConstantComposite = 44, OpFunction = 54, OpFunctionParameter = 55,
        OpFunctionEnd = 56, OpFunctionCall = 57, OpVariable = 59, OpDecorate = 71, OpCompositeConstruct = 80, OpCompositeExtract = 81,
        OpBitcast = 124, OpIAdd = 128, OpSelect = 169, OpUGreaterThan = 172, OpUGreaterThanEqual = 174, OpULessThan = 176,
        OpShiftRightLogical = 194, OpShiftRightArithmetic = 195, OpShiftLeftLogical = 196, OpBitwiseOr = 197, OpBitwiseAnd = 199,
        OpPhi = 245, OpLabel = 248, OpReturnValue = 254, OpNoLine = 317
    };
    constexpr uint32_t kSpirvMagic = 0x07230203;
    constexpr uint32_t kRelaxedPrecision = 0;
    constexpr size_t kHeaderWords = 5;
    constexpr size_t kBoundWord = 3;

    using SpirvWords = std::vector<uint32_t>;

    struct SpirvValueType {
        enum class Kind { Float, Int, Matrix, Other } kind = Kind::Other;
        uint32_t component = 0;      // the scalar's type, a matrix's column type
        uint32_t count = 1;          // of components, or of columns
        bool isSigned = false;
    };

    struct SpirvInstruction {
        size_t offset = 0;
        uint32_t op = 0;
        uint32_t words = 0;
    };

    class SpirvModule {
    public:
        explicit SpirvModule(const SpirvWords& spirv): words(spirv) {}

        // The types, the decorated ids and where the functions start; false when the words are not a module
        bool read() {
            if (words.size() < kHeaderWords || words[0] != kSpirvMagic) return false;
            for (size_t at = kHeaderWords; at < words.size();) {
                SpirvInstruction in{at, words[at] & 0xffff, words[at] >> 16};
                if (in.words == 0 || at + in.words > words.size()) return false;
                if (in.op == OpFunction && functions == 0) functions = at;
                if (functions == 0) declare(in);
                body.push_back(in);
                at += in.words;
            }
            return functions != 0;
        }

        const SpirvValueType* relaxedResult(const SpirvInstruction& in) const {
            // inside a function every value has its type and its id first, and an instruction without a result starts
            // with an id that is no type's
            if (in.offset < functions || in.op == OpFunction || in.words < 3 || !relaxed.count(words[in.offset + 2])) return nullptr;
            const auto type = types.find(words[in.offset + 1]);
            return type == types.end() ? nullptr : &type->second;
        }

        const SpirvWords& words;
        std::vector<SpirvInstruction> body;
        size_t functions = 0;                                  // the first one's offset
        std::unordered_map<uint32_t, SpirvValueType> types;         // what a value can have; no pointers, images or booleans
        std::map<std::pair<uint32_t, uint32_t>, uint32_t> vectors;   // (scalar type, count) to its vector type
        std::map<SpirvWords, uint32_t> functionTypes;               // (return type, parameters) to the type
        uint32_t boolType = 0, uintType = 0;

    private:
        void declare(const SpirvInstruction& in) {
            const uint32_t* w = &words[in.offset];
            SpirvValueType type;
            switch (in.op) {
                case OpDecorate:
                    if (in.words >= 3 && w[2] == kRelaxedPrecision) relaxed.insert(w[1]);
                    return;
                case OpTypeBool: boolType = w[1]; return;
                case OpTypeFunction: functionTypes[SpirvWords(w + 2, w + in.words)] = w[1]; return;
                case OpTypeInt:
                case OpTypeFloat:
                    if (w[2] != 32) return;   // another width is already what it says
                    type.kind = in.op == OpTypeInt ? SpirvValueType::Kind::Int : SpirvValueType::Kind::Float;
                    type.component = w[1];
                    type.isSigned = in.op == OpTypeInt && w[3] != 0;
                    if (in.op == OpTypeInt && !type.isSigned) uintType = w[1];
                    break;
                case OpTypeVector: {
                    vectors[{w[2], w[3]}] = w[1];
                    const auto scalar = types.find(w[2]);
                    if (scalar == types.end()) return;
                    type = scalar->second;
                    type.count = w[3];
                    break;
                }
                case OpTypeMatrix:
                    if (!types.count(w[2])) return;
                    type.kind = SpirvValueType::Kind::Matrix;
                    type.component = w[2];
                    type.count = w[3];
                    break;
                case OpTypeArray:
                case OpTypeStruct: break;
                default: return;
            }
            types[w[1]] = type;
        }

        std::unordered_set<uint32_t> relaxed;
    };

    void countReduced(const SpirvModule& module, HalfPrecisionCount& result) {
        result = {};
        for (const SpirvInstruction& in : module.body) {
            const SpirvValueType* type = module.relaxedResult(in);
            if (!type) continue;
            result.reduced++;
            if (type->kind == SpirvValueType::Kind::Other) result.unsupported++;
        }
    }

    // Writes the module again with the rounding in it. Each reduced-precision instruction gives its result to a new id,
    // and the rounded value takes the id it had, so what uses it needs no change.
    class HalfRounder {
    public:
        explicit HalfRounder(SpirvModule& module): module(module), bound(module.words[kBoundWord]) {}

        SpirvWords rewrite() {
            const SpirvWords& in = module.words;
            SpirvWords code;
            bool firstBlock = false;     // of the function: its variables come before anything else
            for (const SpirvInstruction& instruction : module.body) {
                if (instruction.offset < module.functions) continue;
                const uint32_t op = instruction.op;
                const bool line = op == OpLine || op == OpNoLine;
                if (op == OpFunction) firstBlock = true;
                else if (!waiting.empty() && !line && op != OpFunctionParameter && op != OpLabel && op != OpPhi && !(firstBlock && op == OpVariable))
                    flush(code);
                if (op != OpFunction && op != OpFunctionParameter && op != OpLabel && op != OpVariable && !line) firstBlock = false;

                const size_t start = code.size();
                code.insert(code.end(), in.begin() + static_cast<ptrdiff_t>(instruction.offset),
                            in.begin() + static_cast<ptrdiff_t>(instruction.offset + instruction.words));
                const SpirvValueType* type = module.relaxedResult(instruction);
                if (!type || type->kind == SpirvValueType::Kind::Other) continue;
                const uint32_t exact = bound++;
                waiting.push_back({in[instruction.offset + 1], exact, in[instruction.offset + 2], *type});
                code[start + 2] = exact;
                // phis stay together at the start of their block, parameters before the first one
                if (op != OpPhi && op != OpFunctionParameter) flush(code);
            }

            SpirvWords out(in.begin(), in.begin() + static_cast<ptrdiff_t>(module.functions));
            out.insert(out.end(), declarations.begin(), declarations.end());
            out.insert(out.end(), code.begin(), code.end());
            out.insert(out.end(), helpers.begin(), helpers.end());
            out[kBoundWord] = bound;
            return out;
        }

    private:
        struct Rounding {
            uint32_t typeId, exact, rounded;
            SpirvValueType type;
        };

        static void emit(SpirvWords& to, uint32_t op, std::initializer_list<uint32_t> operands) {
            to.push_back((static_cast<uint32_t>(operands.size() + 1) << 16) | op);
            to.insert(to.end(), operands);
        }

        void flush(SpirvWords& code) {
            for (const Rounding& r : waiting) {
                if (r.type.kind == SpirvValueType::Kind::Float) {
                    emit(code, OpFunctionCall, {r.typeId, r.rounded, roundFunction(r.typeId, r.type.count), r.exact});
                } else if (r.type.kind == SpirvValueType::Kind::Int) {
                    const uint32_t shift = constant(r.type.component, r.type.count, 16), high = bound++;
                    emit(code, OpShiftLeftLogical, {r.typeId, high, r.exact, shift});
                    emit(code, r.type.isSigned ? OpShiftRightArithmetic : OpShiftRightLogical, {r.typeId, r.rounded, high, shift});
                } else {
                    SpirvWords columns;
                    const uint32_t function = roundFunction(r.type.component, module.types.at(r.type.component).count);
                    for (uint32_t c = 0; c < r.type.count; c++) {
                        const uint32_t exact = bound++, rounded = bound++;
                        emit(code, OpCompositeExtract, {r.type.component, exact, r.exact, c});
                        emit(code, OpFunctionCall, {r.type.component, rounded, function, exact});
                        columns.push_back(rounded);
                    }
                    code.push_back((static_cast<uint32_t>(columns.size() + 3) << 16) | OpCompositeConstruct);
                    code.push_back(r.typeId);
                    code.push_back(r.rounded);
                    code.insert(code.end(), columns.begin(), columns.end());
                }
            }
            waiting.clear();
        }

        // A type may be declared once: the module's own is used when it has it
        uint32_t vectorOf(uint32_t scalar, uint32_t count) {
            if (count == 1) return scalar;
            uint32_t& id = module.vectors[{scalar, count}];
            if (id == 0) {
                id = bound++;
                emit(declarations, OpTypeVector, {id, scalar, count});
            }
            return id;
        }

        uint32_t constant(uint32_t scalar, uint32_t count, uint32_t value) {
            const auto [known, added] = constants.try_emplace({scalar, count, value}, 0u);
            if (!added) return known->second;
            uint32_t id = 0;
            if (count == 1) {
                id = bound++;
                emit(declarations, OpConstant, {scalar, id, value});
            } else {
                const uint32_t one = constant(scalar, 1, value), type = vectorOf(scalar, count);
                id = bound++;
                declarations.push_back(((count + 3) << 16) | OpConstantComposite);
                declarations.push_back(type);
                declarations.push_back(id);
                declarations.insert(declarations.end(), count, one);
            }
            constants[{scalar, count, value}] = id;
            return id;
        }

        // float or vecN f(float or vecN x): x as a 16-bit float holds it
        uint32_t roundFunction(uint32_t type, uint32_t count) {
            uint32_t& function = functions[type];
            if (function != 0) return function;
            if (module.uintType == 0) {
                module.uintType = bound++;
                emit(declarations, OpTypeInt, {module.uintType, 32, 0});
            }
            if (module.boolType == 0) {
                module.boolType = bound++;
                emit(declarations, OpTypeBool, {module.boolType});
            }
            const uint32_t bits = vectorOf(module.uintType, count), flags = vectorOf(module.boolType, count);
            uint32_t& functionType = module.functionTypes[{type, type}];
            if (functionType == 0) {
                functionType = bound++;
                emit(declarations, OpTypeFunction, {functionType, type, type});
            }
            auto word = [&](uint32_t value) { return constant(module.uintType, count, value); };
            auto compute = [&](uint32_t op, uint32_t resultType, std::initializer_list<uint32_t> operands) {
                const uint32_t id = bound++;
                helpers.push_back((static_cast<uint32_t>(operands.size() + 3) << 16) | op);
                helpers.push_back(resultType);
                helpers.push_back(id);
                helpers.insert(helpers.end(), operands);
                return id;
            };

            function = bound++;
            const uint32_t x = bound++, label = bound++;
            emit(helpers, OpFunction, {type, function, 0, functionType});
            emit(helpers, OpFunctionParameter, {type, x});
            emit(helpers, OpLabel, {label});
            const uint32_t all = compute(OpBitcast, bits, {x});
            const uint32_t sign = compute(OpBitwiseAnd, bits, {all, word(0x80000000u)});
            const uint32_t size = compute(OpBitwiseAnd, bits, {all, word(0x7fffffffu)});
            // a 16-bit float keeps 10 of the 23 mantissa bits: to nearest, ties to the even one
            const uint32_t odd = compute(OpBitwiseAnd, bits, {compute(OpShiftRightLogical, bits, {size, word(13)}), word(1)});
            const uint32_t half = compute(OpIAdd, bits, {compute(OpIAdd, bits, {size, word(0x0fffu)}), odd});
            uint32_t result = compute(OpBitwiseAnd, bits, {half, word(0xffffe000u)});
            const uint32_t over = compute(OpUGreaterThanEqual, flags, {result, word(0x47800000u)});    // 65536
            const uint32_t under = compute(OpULessThan, flags, {result, word(0x38800000u)});           // 2^-14
            const uint32_t nan = compute(OpUGreaterThan, flags, {size, word(0x7f800000u)});
            result = compute(OpSelect, bits, {over, word(0x7f800000u), result});
            result = compute(OpSelect, bits, {under, word(0), result});
            result = compute(OpSelect, bits, {nan, size, result});
            result = compute(OpBitcast, type, {compute(OpBitwiseOr, bits, {result, sign})});
            emit(helpers, OpReturnValue, {result});
            emit(helpers, OpFunctionEnd, {});
            return function;
        }

        SpirvModule& module;
        uint32_t bound;
        std::vector<Rounding> waiting;
        SpirvWords declarations;       // types and constants, before the first function
        SpirvWords helpers;            // the rounding functions, after the last one
        std::map<std::array<uint32_t, 3>, uint32_t> constants;   // by scalar type, count and value
        std::unordered_map<uint32_t, uint32_t> functions;   // by the type they round
    };

}

bool countHalfPrecision(const std::vector<uint32_t>& spirv, HalfPrecisionCount& result) {
    SpirvModule module(spirv);
    if (!module.read()) return false;
    countReduced(module, result);
    return true;
}

bool roundHalfPrecision(std::vector<uint32_t>& spirv, HalfPrecisionCount& result) {
    SpirvModule module(spirv);
    if (!module.read()) return false;
    countReduced(module, result);
    if (result.reduced == result.unsupported) return true;
    spirv = HalfRounder(module).rewrite();
    return true;
}

}
