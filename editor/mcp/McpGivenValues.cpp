// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "McpGivenValues.h"

#include "McpValues.h"
#include "Project.h"
#include "Stream.h"
#include "command/type/MultiPropertyCmd.h"
#include "pixelart/PixelArtAssign.h"
#include "reflect/Enums.h"
#include "reflect/Reflect.h"
#include "reflect/TypeOps.h"
#include "util/NearestName.h"
#include "util/YamlNumbers.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>

namespace jasperengine::editor::mcp {

namespace {

    using reflect::FieldDesc;
    using reflect::Kind;
    using reflect::StructDesc;
    using reflect::TypeOps;

    template<typename T>
    bool givenReadsAs(const YAML::Node& node) {
        try {
            (void)YamlNumbers::as<T>(node);
            return node.IsScalar();
        } catch (const YAML::Exception&) {
            return false;
        }
    }

    bool givenNothing(const YAML::Node& node) {
        if (!node || node.IsNull()) return true;
        return node.IsScalar() ? node.Scalar().empty() : node.size() == 0;
    }

    // Numbers may be rounded to a float. `some`: the keys of a map may be fewer than it kept
    bool sameGivenValue(const YAML::Node& given, const YAML::Node& kept, bool some) {
        if (givenNothing(given)) return givenNothing(kept);
        if (!kept || given.Type() != kept.Type()) return false;
        if (given.IsScalar()) {
            if (given.Scalar() == kept.Scalar()) return true;
            if (!givenReadsAs<double>(given) || !givenReadsAs<double>(kept)) return false;
            const double a = YamlNumbers::as<double>(given);
            const double b = YamlNumbers::as<double>(kept);
            return std::fabs(a - b) <= 1e-5 * std::max(1.0, std::fabs(a));
        }
        if (given.IsSequence()) {
            if (given.size() != kept.size()) return false;
            for (size_t i = 0; i < given.size(); i++) {
                if (!sameGivenValue(given[i], kept[i], some)) return false;
            }
            return true;
        }
        if (!some && given.size() != kept.size()) return false;
        for (const auto& item : given) {
            if (!item.first.IsScalar() || !sameGivenValue(item.second, kept[item.first.Scalar()], some)) return false;
        }
        return true;
    }

    size_t givenVectorSize(Kind kind) {
        switch (kind) {
            case Kind::Vector2: return 2;
            case Kind::Vector3: return 3;
            case Kind::Vector4: case Kind::Rect: return 4;
            default: return 0;
        }
    }

    // A value of a reflected type, made for one decode (a copy of `from`, else the type's default)
    class GivenScratch {
    public:
        explicit GivenScratch(const TypeOps& ops, const void* from = nullptr)
            : ops(ops), bytes(std::make_unique<std::max_align_t[]>(ops.size / sizeof(std::max_align_t) + 1)) {
            if (from && ops.copyConstruct) {
                ops.copyConstruct(bytes.get(), from);
                return;
            }
            ops.construct(bytes.get());
            if (from) ops.copy(bytes.get(), from);
        }
        ~GivenScratch() { ops.destroy(bytes.get()); }
        GivenScratch(const GivenScratch&) = delete;
        GivenScratch& operator=(const GivenScratch&) = delete;
        void* get() { return bytes.get(); }

    private:
        const TypeOps& ops;
        std::unique_ptr<std::max_align_t[]> bytes;
    };

    class GivenValueTaker {
    public:
        GivenValueTaker(GivenValues& given, MultiPropertyCmd& multi, std::string& where, std::string& error)
            : given(given), multi(multi), where(where), error(error) {}

        bool take(const FieldDesc& field, const TypeOps& ops, YAML::Node node, const std::string& path) {
            if (!node || node.IsNull()) return true;   // none
            if (ops.kind == Kind::Texture) return texture(node, path);
            if (ops.kind == Kind::Array && field.elementOps) {
                if (!node.IsSequence()) return lost(node, path, "give a list");
                for (size_t i = 0; i < node.size(); i++) {
                    if (!take(field, *field.elementOps, node[i], path + "[" + std::to_string(i) + "]")) return false;
                }
                return true;
            }
            if (ops.kind == Kind::Struct && field.structDesc) {
                return object(*field.structDesc, node, path, ops.propertyType == PropertyType::Material
                    ? "give an object of its fields (to link a .material file, set " + path + " alone to its path)" : "give an object of its fields");
            }
            if (&ops == &reflect::ops::ShaderTextures && node.IsMap()) {
                for (const auto& item : node) {
                    if (!texture(item.second, path + "." + item.first.Scalar())) return false;
                }
                return true;
            }
            return leaf(field, ops, node, path);
        }

    private:
        GivenValues& given;
        MultiPropertyCmd& multi;
        std::string& where;
        std::string& error;
        std::optional<YAML::Node> decoded;

        // What the component's decode keeps of the values, made for the first one in doubt
        const YAML::Node& kept() {
            if (decoded) return *decoded;
            decoded.emplace(YAML::NodeType::Undefined);
            try {
                const reflect::ComponentDesc& desc = *given.component;
                const void* current = desc.find(given.scene->scene, given.entity);
                GivenScratch value(*desc.body.ops, current);
                reflect::decodeInto(desc.type, given.value, value.get(), current);
                decoded->reset(reflect::encodeValue(desc.type, value.get()));
            } catch (const std::exception&) {
                // a value that stops the decode is not kept
            }
            return *decoded;
        }

        bool lost(const YAML::Node& node, const std::string& path, const std::string& form) {
            if (sameGivenValue(node, McpValues::findYamlPath(given.before, path), false) || sameGivenValue(node, McpValues::findYamlPath(kept(), path), true)) return true;
            where = path;
            error = form;
            return false;
        }

        bool texture(YAML::Node node, const std::string& path) {
            if (!node || node.IsNull()) return true;
            const YAML::Node& read = node;
            if (read.IsMap() && read["textureType"]) {
                // the scene file's own form, as get_entity returns a list's textures
                bool named = false;
                try {
                    named = !givenNothing(Stream::encodeTexture(Stream::decodeTexture(node)));
                } catch (const YAML::Exception&) {
                }
                return named || lost(node, path, "this texture names no image: give its path (a string) or {\"path\": ...}");
            }
            const Json value = McpValues::yamlToJson(node);
            Texture texture;
            Entity camera = NULL_ENTITY;
            std::string why;
            if (!McpValues::textureFromJson(given.project, given.scene, value, texture, camera, why)) return lost(node, path, why);
            if (camera != NULL_ENTITY) McpValues::addRenderToTexture(given.project, given.scene, camera, multi);
            else if (!value.contains("min_filter") && !value.contains("mag_filter") && !value.contains("minFilter") && !value.contains("magFilter"))
                editor::pixelart::applyAssignmentFilters(*given.project, texture);
            const YAML::Node stored = Stream::encodeTexture(texture);
            if (givenNothing(stored) && value.is_object() && !value.contains("path")) return lost(node, path, "this texture names no image: give its \"path\"");
            node = stored;
            return true;
        }

        bool object(const StructDesc& desc, const YAML::Node& node, const std::string& path, const std::string& form) {
            if (!node.IsMap()) return lost(node, path, form);
            std::vector<std::string> keys;
            for (const auto& item : node) {
                if (item.first.IsScalar()) keys.push_back(item.first.Scalar());
            }
            for (const std::string& key : keys) {
                const std::string inner = path + "." + key;
                YAML::Node value = node[key];
                const FieldDesc* field = nullptr;
                for (const FieldDesc& candidate : desc.fields) {
                    if (!reflect::isSaved(candidate)) continue;
                    if (key == candidate.yamlKey || std::find(candidate.aliases.begin(), candidate.aliases.end(), key) != candidate.aliases.end()) field = &candidate;
                }
                if (field) {
                    if (!take(*field, *field->ops, value, inner)) return false;
                    continue;
                }
                // a GUID goes with the path beside it, and a codec may read keys that are no fields
                if (givenNothing(value) || endsWithGuid(key) || !givenNothing(McpValues::findYamlPath(kept(), inner))) continue;
                std::string hint = NearestIdentifierSuffix(key, reflect::knownKeys(desc));
                if (hint.empty()) {
                    for (const std::string& name : reflect::knownKeys(desc)) hint += (hint.empty() ? "; its fields: " : ", ") + name;
                }
                if (!lost(value, inner, "no such field" + hint)) return false;
            }
            return true;
        }

        static bool endsWithGuid(const std::string& key) {
            return key.size() >= 4 && (key.compare(key.size() - 4, 4, "Guid") == 0 || key.compare(key.size() - 4, 4, "guid") == 0);
        }

        bool leaf(const FieldDesc& field, const TypeOps& ops, const YAML::Node& node, const std::string& path) {
            if (const size_t count = givenVectorSize(ops.kind)) {
                bool numbers = node.IsSequence() && node.size() >= count;
                for (size_t i = 0; numbers && i < count; i++) numbers = givenReadsAs<double>(node[i]);
                return numbers || lost(node, path, "give " + std::to_string(count) + " numbers in a list");
            }
            switch (ops.kind) {
                case Kind::Bool: return givenReadsAs<bool>(node) || lost(node, path, "give true or false");
                case Kind::Int: return givenReadsAs<int>(node) || lost(node, path, "give an integer");
                case Kind::UInt: case Kind::LayerMask: return givenReadsAs<unsigned int>(node) || lost(node, path, "give an integer, 0 or more");
                case Kind::Float: case Kind::Double: return givenReadsAs<double>(node) || lost(node, path, "give a number");
                case Kind::String: return node.IsScalar() || lost(node, path, "give a text");
                case Kind::AssetPath: return node.IsScalar() || lost(node, path, "give a path (a string)");
                case Kind::Quat: return true;   // the rotations of lists have a check of their own
                case Kind::Entity: {
                    if (!givenReadsAs<unsigned int>(node)) return lost(node, path, "give a GameObject's id (a number)");
                    const Entity other = YamlNumbers::as<unsigned int>(node);
                    if (other == NULL_ENTITY || given.scene->scene->isEntityCreated(other)) return true;
                    if (sameGivenValue(node, McpValues::findYamlPath(given.before, path), false)) return true;
                    where = path;
                    error = "no GameObject has the id " + std::to_string(other);
                    return false;
                }
                case Kind::Enum: {
                    if (!field.enumDesc) return true;
                    if (node.IsScalar() && reflect::enumItemByToken(*field.enumDesc, node.Scalar())) return true;
                    std::string names;
                    for (const reflect::EnumItem* item : reflect::enums::offered(*field.enumDesc, field.enumMask)) names += (names.empty() ? "" : ", ") + std::string(item->token);
                    return lost(node, path, "give one of: " + names);
                }
                default: return opaque(field, ops, node, path);
            }
        }

        // A value only its own codec knows (a curve, a gradient, shader values): what the codec makes of it
        bool opaque(const FieldDesc& field, const TypeOps& ops, const YAML::Node& node, const std::string& path) {
            if (givenNothing(node) || !ops.construct || !ops.destroy || !(ops.fromYaml || ops.decodeKey)) return true;
            std::string reason;
            bool read = false;
            try {
                reflect::DecodeContext from;
                from.registry = given.scene->scene;
                from.entity = given.entity;
                from.component = given.component->key;
                reflect::EncodeContext to;
                to.registry = given.scene->scene;
                to.entity = given.entity;
                GivenScratch value(ops);
                YAML::Node map;
                map[field.yamlKey] = node;
                read = ops.decodeKey ? ops.decodeKey(field, map, field.yamlKey, value.get(), from, reason) : ops.fromYaml(field, node, value.get(), from, reason);
                if (read && ops.toYaml) read = !givenNothing(ops.toYaml(field, value.get(), to));
            } catch (const std::exception& e) {
                reason = e.what();
            }
            return read || lost(node, path, "it could not be read" + (reason.empty() ? std::string() : " (" + reason + ")") +
                                                "; give it as get_entity detail=\"yaml\" shows it");
        }
    };

}

bool takeGivenValues(GivenValues& given, MultiPropertyCmd& multi, std::string& where, std::string& error) {
    if (!given.component) return true;
    GivenValueTaker taker(given, multi, where, error);
    for (const std::string& path : given.paths) {
        const FieldDesc* field = reflect::findField(*given.component, path);
        if (!field || !reflect::isSaved(*field)) continue;
        const YAML::Node node = McpValues::findYamlPath(given.value, path);
        // (what the component has already is no change)
        if (sameGivenValue(node, McpValues::findYamlPath(given.before, path), false)) continue;
        const bool element = path.back() == ']' && field->elementOps;
        if (!taker.take(*field, element ? *field->elementOps : *field->ops, node, path)) return false;
    }
    return true;
}

}
