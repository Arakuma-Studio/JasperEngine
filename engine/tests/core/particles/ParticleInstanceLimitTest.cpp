// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The instance limit of an effect asset (docs/specs/particle-limits-paths-skinned-shape.md R1-R5,
// AC1-AC3): Max Instances counted per asset in a scene, Skip, Steal Oldest, Use Fallback down a
// chain, the chain's diagnostics, inline effects never counted.

#include "ParticleTestUtil.h"

#include "Scene.h"
#include "object/ParticleSystem.h"
#include "particles/ParticleEffectLibrary.h"
#include "subsystem/ParticleSubsystem.h"

#include <memory>
#include <string>
#include <vector>

namespace ParticleInstanceLimitTest_cpp {

using namespace particletest;

namespace {

    // a looping emitter that keeps particles alive: a live instance from its first tick
    ParticleEffectDocument looping(int maxInstances, WhenLimited whenLimited, const std::string& fallback = std::string()){
        ParticleEffectDocument d;
        d.tickRate = 30;
        d.looping = true;
        d.maxParticles = 64;
        d.main.startLifetime = MinMaxCurve(10.0f);
        d.main.startSpeed = MinMaxCurve(0.0f);
        d.emission.rateOverTime = MinMaxCurve(10.0f);
        d.shape.enabled = false;
        d.maxInstances = maxInstances;
        d.whenLimited = whenLimited;
        d.fallbackEffect = fallback;
        return d;
    }

    class ParticleInstanceLimitTest : public ::testing::Test {
    protected:
        Scene scene;
        std::shared_ptr<ParticleSubsystem> particles;
        std::vector<std::unique_ptr<ParticleSystem>> systems;

        void SetUp() override {
            ParticleEffectLibrary::clear();
            particles = scene.getSystem<ParticleSubsystem>();
        }
        void TearDown() override {
            systems.clear();
            ParticleEffectLibrary::clear();
        }
        ParticleSystem& add(const std::string& effect, bool playOnAwake = false){
            systems.push_back(std::make_unique<ParticleSystem>(&scene));
            ParticleSystem& ps = *systems.back();
            ps.setPlayOnAwake(playOnAwake);
            ps.setSeed(1);
            if (!effect.empty()) ps.setEffect(effect);
            return ps;
        }
        void frames(int n){ for (int i = 0; i < n; i++) particles->update(1.0 / 30.0); }
        const ParticleInstanceStats* stats(const std::string& path){
            static std::vector<ParticleInstanceStats> all;
            all = particles->getInstanceStats();
            for (const ParticleInstanceStats& s : all){
                if (s.path == path) return &s;
            }
            return nullptr;
        }
    };

}

TEST(ParticleEffectCodecTest, InstanceLimitFields){
    ParticleEffectDocument d = looping(3, WhenLimited::UseFallback, "fx/lite.particles");
    const std::string text = ParticleEffectCodec::write(d);
    EXPECT_NE(text.find("\"maxInstances\": 3"), std::string::npos) << text;
    EXPECT_NE(text.find("\"whenLimited\": \"useFallback\""), std::string::npos) << text;
    EXPECT_NE(text.find("\"fallbackEffect\": \"fx/lite.particles\""), std::string::npos) << text;
    ParticleEffectDocument back;
    std::vector<Diagnostic> diagnostics;
    ASSERT_TRUE(ParticleEffectCodec::read(text, back, diagnostics)) << ParticleEffectCodec::format(diagnostics);
    EXPECT_EQ(back.maxInstances, 3);
    EXPECT_EQ(back.whenLimited, WhenLimited::UseFallback);
    EXPECT_EQ(back.fallbackEffect, "fx/lite.particles");

    // the defaults are left out: an old file reads as it was written
    const std::string plain = ParticleEffectCodec::write(ParticleEffectDocument());
    EXPECT_EQ(plain.find("maxInstances"), std::string::npos);
    EXPECT_EQ(plain.find("whenLimited"), std::string::npos);
    EXPECT_EQ(plain.find("fallbackEffect"), std::string::npos);

    // Use Fallback without a fallback: fallback_missing at the field
    diagnostics.clear();
    ParticleEffectDocument missing = looping(2, WhenLimited::UseFallback);
    EXPECT_FALSE(ParticleEffectCodec::validate(missing, diagnostics));
    bool found = false;
    for (const Diagnostic& diagnostic : diagnostics)
        found = found || (diagnostic.code == "fallback_missing" && diagnostic.path == "fallbackEffect" && !diagnostic.fix.empty());
    EXPECT_TRUE(found) << ParticleEffectCodec::format(diagnostics);

    // out of range names the field
    diagnostics.clear();
    ParticleEffectDocument many = looping(256, WhenLimited::Skip);
    EXPECT_FALSE(ParticleEffectCodec::validate(many, diagnostics));
    found = false;
    for (const Diagnostic& diagnostic : diagnostics) found = found || diagnostic.path == "maxInstances";
    EXPECT_TRUE(found) << ParticleEffectCodec::format(diagnostics);
}

TEST_F(ParticleInstanceLimitTest, SkipLeavesTheStartStopped){
    ParticleEffectLibrary::set("fx/boom.particles", looping(2, WhenLimited::Skip));
    ParticleSystem& a = add("fx/boom.particles");
    ParticleSystem& b = add("fx/boom.particles");
    ParticleSystem& c = add("fx/boom.particles");
    a.play();
    b.play();
    c.play();
    frames(3);
    EXPECT_TRUE(a.isPlaying());
    EXPECT_TRUE(b.isPlaying());
    EXPECT_FALSE(c.isPlaying()) << "a third start past Max Instances 2 is skipped";
    EXPECT_EQ(c.getParticleCount(), 0u);
    EXPECT_EQ(particles->getInstanceCount("fx/boom.particles"), 2u);
    EXPECT_EQ(c.getInstanceCount(), 2u);
    const ParticleInstanceStats* s = stats("fx/boom.particles");
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(s->live, 2u);
    EXPECT_EQ(s->maxInstances, 2);
    EXPECT_EQ(s->skipped, 1u);

    // one ends (stopped and cleared): the next start has room
    a.stop(true);
    frames(1);
    c.play();
    frames(1);
    EXPECT_TRUE(c.isPlaying());
    EXPECT_EQ(particles->getInstanceCount("fx/boom.particles"), 2u);
}

TEST_F(ParticleInstanceLimitTest, PlayOnAwakeIsAStart){
    ParticleEffectLibrary::set("fx/boom.particles", looping(2, WhenLimited::Skip));
    ParticleSystem& a = add("fx/boom.particles", true);
    ParticleSystem& b = add("fx/boom.particles", true);
    ParticleSystem& c = add("fx/boom.particles", true);
    frames(3);
    // in the component array's order (R30)
    EXPECT_TRUE(a.isPlaying());
    EXPECT_TRUE(b.isPlaying());
    EXPECT_FALSE(c.isPlaying());
    frames(10);
    EXPECT_FALSE(c.isPlaying()) << "a skipped Play On Awake does not try again every frame";
}

TEST_F(ParticleInstanceLimitTest, StealOldestStopsTheFirstAdmitted){
    ParticleEffectLibrary::set("fx/boom.particles", looping(2, WhenLimited::StealOldest));
    ParticleSystem& a = add("fx/boom.particles");
    ParticleSystem& b = add("fx/boom.particles");
    ParticleSystem& c = add("fx/boom.particles");
    a.play();
    frames(2);
    b.play();
    frames(2);
    ASSERT_GT(a.getParticleCount(), 0u);
    c.play();
    frames(1);
    EXPECT_FALSE(a.isPlaying()) << "the oldest instance gives way";
    EXPECT_EQ(a.getParticleCount(), 0u) << "stolen: stopped and cleared";
    EXPECT_TRUE(b.isPlaying());
    EXPECT_TRUE(c.isPlaying());
    EXPECT_EQ(particles->getInstanceCount("fx/boom.particles"), 2u);
    const ParticleInstanceStats* s = stats("fx/boom.particles");
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(s->stolen, 1u);

    // the next steal takes b, admitted before c
    a.play();
    frames(1);
    EXPECT_FALSE(b.isPlaying());
    EXPECT_TRUE(c.isPlaying());
    EXPECT_TRUE(a.isPlaying());
}

TEST_F(ParticleInstanceLimitTest, UseFallbackFollowsTheChain){
    ParticleEffectLibrary::set("fx/boom.particles", looping(2, WhenLimited::UseFallback, "fx/lite.particles"));
    ParticleEffectLibrary::set("fx/lite.particles", looping(1, WhenLimited::Skip));
    ParticleSystem& a = add("fx/boom.particles");
    ParticleSystem& b = add("fx/boom.particles");
    ParticleSystem& c = add("fx/boom.particles");
    ParticleSystem& d = add("fx/boom.particles");
    a.play();
    b.play();
    c.play();
    d.play();
    frames(2);
    EXPECT_TRUE(c.isPlaying()) << "the third plays the fallback";
    EXPECT_FALSE(d.isPlaying()) << "the fallback is full too and skips";
    ParticleSystemStats cs = particles->getStats(c.getEntity());
    EXPECT_EQ(cs.effectPlaying, "fx/lite.particles");
    EXPECT_TRUE(cs.fallback);
    EXPECT_EQ(particles->getInstanceCount("fx/boom.particles"), 2u);
    EXPECT_EQ(particles->getInstanceCount("fx/lite.particles"), 1u);
    EXPECT_EQ(c.getInstanceCount(), 1u) << "counted as an instance of what it plays";
    const ParticleInstanceStats* boom = stats("fx/boom.particles");
    ASSERT_NE(boom, nullptr);
    EXPECT_EQ(boom->fellBack, 2u);
    const ParticleInstanceStats* lite = stats("fx/lite.particles");
    ASSERT_NE(lite, nullptr);
    EXPECT_EQ(lite->skipped, 1u);

    // a later start with room plays the system's own effect again (R4)
    a.stop(true);
    c.stop(true);
    frames(1);
    c.play();
    frames(1);
    cs = particles->getStats(c.getEntity());
    EXPECT_EQ(cs.effectPlaying, "fx/boom.particles");
    EXPECT_FALSE(cs.fallback);
}

TEST_F(ParticleInstanceLimitTest, ACycleSkipsAndIsDiagnosed){
    ParticleEffectLibrary::set("fx/a.particles", looping(1, WhenLimited::UseFallback, "fx/b.particles"));
    ParticleEffectLibrary::set("fx/b.particles", looping(1, WhenLimited::UseFallback, "fx/a.particles"));
    ParticleSystem& first = add("fx/a.particles");
    ParticleSystem& second = add("fx/a.particles");
    ParticleSystem& third = add("fx/a.particles");
    first.play();
    second.play();
    third.play();
    frames(2);
    EXPECT_TRUE(first.isPlaying());
    EXPECT_TRUE(second.isPlaying()) << "a full: its fallback b has room";
    EXPECT_FALSE(third.isPlaying()) << "a and b full, b leads back to a: skipped, never a loop";

    const std::vector<Diagnostic> diagnostics =
        ParticleEffectLibrary::fallbackDiagnostics("fx/a.particles", *ParticleEffectLibrary::get("fx/a.particles").document);
    ASSERT_EQ(diagnostics.size(), 1u);
    EXPECT_EQ(diagnostics[0].code, "fallback_cycle");
    EXPECT_EQ(diagnostics[0].path, "fallbackEffect");
    EXPECT_EQ(diagnostics[0].severity, Diagnostic::Severity::Error);
    EXPECT_NE(diagnostics[0].fix.find("fallbackEffect"), std::string::npos);
}

TEST_F(ParticleInstanceLimitTest, FallbackDiagnostics){
    // a fallback file that cannot be read
    const ParticleEffectDocument d = looping(1, WhenLimited::UseFallback, "fx/none.particles");
    std::vector<Diagnostic> diagnostics = ParticleEffectLibrary::fallbackDiagnostics("fx/boom.particles", d);
    ASSERT_EQ(diagnostics.size(), 1u);
    EXPECT_EQ(diagnostics[0].code, "fallback_missing");
    EXPECT_EQ(diagnostics[0].severity, Diagnostic::Severity::Warning);
    EXPECT_EQ(diagnostics[0].path, "fallbackEffect");

    // a good chain says nothing; a limit without a fallback neither
    ParticleEffectLibrary::set("fx/lite.particles", looping(1, WhenLimited::Skip));
    EXPECT_TRUE(ParticleEffectLibrary::fallbackDiagnostics("fx/boom.particles", looping(1, WhenLimited::UseFallback, "fx/lite.particles")).empty());
    EXPECT_TRUE(ParticleEffectLibrary::fallbackDiagnostics("fx/boom.particles", looping(1, WhenLimited::Skip)).empty());

    // a missing fallback skips at run time
    ParticleEffectLibrary::set("fx/boom.particles", d);
    ParticleSystem& a = add("fx/boom.particles");
    ParticleSystem& b = add("fx/boom.particles");
    a.play();
    b.play();
    frames(1);
    EXPECT_TRUE(a.isPlaying());
    EXPECT_FALSE(b.isPlaying());
}

TEST_F(ParticleInstanceLimitTest, InlineEffectsAreNotCounted){
    ParticleSystem& a = add(std::string());
    ParticleSystem& b = add(std::string());
    ParticleEffectDocument d = looping(1, WhenLimited::Skip);
    a.setEffectDocument(d);
    b.setEffectDocument(d);
    a.play();
    b.play();
    frames(2);
    EXPECT_TRUE(a.isPlaying());
    EXPECT_TRUE(b.isPlaying()) << "an inline effect's Max Instances does nothing (R2)";
    EXPECT_EQ(a.getInstanceCount(), 0u);
    bool warned = false;
    for (const Diagnostic& diagnostic : ParticleSubsystem::bindingDiagnostics(&scene, a.getEntity()))
        warned = warned || diagnostic.code == "instances_inline";
    EXPECT_TRUE(warned);
}

}
