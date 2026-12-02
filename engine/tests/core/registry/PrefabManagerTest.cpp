// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The names PrefabManager::findPrefab (and so PrefabAsset.load) resolves (#551): the
// project-relative path, the GUID, a bare file name of one prefab, and an assets-relative path
// ("duo/prefabs/DuoSpike.prefab", how particle textures and other asset paths of a script read).

#include "manager/PrefabAsset.h"
#include "manager/PrefabManager.h"

#include <gtest/gtest.h>

namespace PrefabManagerTest_cpp {

using namespace jasperengine;

namespace {
    // the registry is process-wide: every test starts and ends empty
    class PrefabManagerTest : public ::testing::Test {
    protected:
        void SetUp() override{ PrefabManager::clearAll(); }
        void TearDown() override{ PrefabManager::clearAll(); }
    };

    bool noFactory(Scene*, Entity){ return true; }
}

TEST_F(PrefabManagerTest, AssetsRelativePathFindsTheProjectRelativeOne){
    PrefabManager::registerPrefab(7, "assets/duo/prefabs/DuoSpike.prefab", "guid-spike", &noFactory);
    PrefabManager::registerPrefab(8, "enemies/Bat.prefab", &noFactory);  // a project with its assets at its root

    EXPECT_EQ(PrefabManager::findPrefab("assets/duo/prefabs/DuoSpike.prefab"), 7u);
    EXPECT_EQ(PrefabManager::findPrefab("guid-spike"), 7u);
    EXPECT_EQ(PrefabManager::findPrefab("DuoSpike"), 7u);
    EXPECT_EQ(PrefabManager::findPrefab("duo/prefabs/DuoSpike.prefab"), 7u);
    EXPECT_EQ(PrefabManager::findPrefab("duo\\prefabs\\DuoSpike"), 7u);
    EXPECT_EQ(PrefabManager::findPrefab("./duo/prefabs/DuoSpike.prefab"), 7u);
    EXPECT_EQ(PrefabManager::findPrefab("assets/enemies/Bat.prefab"), 8u);
    EXPECT_EQ(PrefabManager::findPrefab("prefabs/DuoSpike.prefab"), 0u);  // not a suffix match

    EXPECT_EQ(PrefabAsset::load("duo/prefabs/DuoSpike.prefab").getId(), 7u);
}

}  // namespace PrefabManagerTest_cpp
