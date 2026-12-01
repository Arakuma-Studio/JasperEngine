// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// VFX R30, AC49: a Visual Effect's override is one property per exposed name, "overrides.<name>":
// the Catalog reads it with the entry's type, and a prefab override copies that one entry by name
// (made where the target has none, removed where the source has none), the others untouched.

#include "Catalog.h"
#include "Scene.h"
#include "component/Transform.h"
#include "component/VisualEffectComponent.h"

#include <gtest/gtest.h>

namespace VisualEffectComponentTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

Entity addEffect(Scene& scene) {
    const Entity entity = scene.createEntity();
    scene.addComponent<Transform>(entity, Transform());
    VisualEffectComponent component;
    component.effect = "Effects/slash.vfx";
    scene.addComponent<VisualEffectComponent>(entity, component);
    return entity;
}

TEST(VisualEffectComponent, OverridesAreOnePropertyPerName) {
    Scene scene;
    const Entity a = addEffect(scene);
    const Entity b = addEffect(scene);
    VisualEffectOverride power;
    power.name = "power";
    power.type = "float";
    power.value = 1.5f;
    VisualEffectOverride tint;
    tint.name = "tint";
    tint.type = "color";
    tint.color = Vector4(1.0f, 0.5f, 0.0f, 1.0f);
    scene.getComponent<VisualEffectComponent>(a).overrides = {power, tint};

    const PropertyData property = Catalog::findProperty(&scene, a, ComponentType::VisualEffectComponent, "overrides.power");
    ASSERT_TRUE(property.ref);
    EXPECT_EQ(property.type, PropertyType::Float);
    EXPECT_FLOAT_EQ(*static_cast<float*>(property.ref), 1.5f);
    const PropertyData color = Catalog::findProperty(&scene, a, ComponentType::VisualEffectComponent, "overrides.tint");
    ASSERT_TRUE(color.ref);
    EXPECT_EQ(color.type, PropertyType::Vector4);
    EXPECT_TRUE(Catalog::findEntityProperties(&scene, a, ComponentType::VisualEffectComponent).count("overrides.tint"));

    // b overrides tint itself; a prefab override of power alone leaves it
    VisualEffectOverride ownTint = tint;
    ownTint.color = Vector4(0.0f, 0.0f, 1.0f, 1.0f);
    scene.getComponent<VisualEffectComponent>(b).overrides = {ownTint};
    Catalog::copyPropertyValue(&scene, a, &scene, b, ComponentType::VisualEffectComponent, "overrides.power");
    const VisualEffectComponent& target = scene.getComponent<VisualEffectComponent>(b);
    ASSERT_EQ(target.overrides.size(), 2u);
    EXPECT_EQ(target.overrides[0], ownTint);
    EXPECT_EQ(target.overrides[1], power);

    scene.getComponent<VisualEffectComponent>(a).overrides.clear();
    Catalog::copyPropertyValue(&scene, a, &scene, b, ComponentType::VisualEffectComponent, "overrides.power");
    ASSERT_EQ(scene.getComponent<VisualEffectComponent>(b).overrides.size(), 1u) << "removed where the source has none";
    EXPECT_EQ(scene.getComponent<VisualEffectComponent>(b).overrides[0], ownTint);
}

}  // namespace VisualEffectComponentTest_cpp
