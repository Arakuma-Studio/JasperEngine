// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// S94 F24-F26 (AC24-AC26): a Text's Anchor places its box against its origin by the font's
// metrics (Top, Middle, Bottom on the box; Baseline, Capline, Midline on the first line) and
// leaves its lines where they are inside the box; its size is known right after setText (Text:width
// lays it out on demand, once); and the em font size scales by the em square as CSS does; Auto Size
// keeps a line inside its fixed box in either unit and shrinks a long word before breaking it (#1135).
// No GPU: UISystem lays the glyphs out on the CPU (the built-in Roboto and pixel font).

#include "Scene.h"
#include "component/RectTransformComponent.h"
#include "component/TextComponent.h"
#include "component/UIComponent.h"
#include "object/Camera.h"
#include "object/ui/Text.h"
#include "pixelart/BitmapFont.h"
#include "pixelart/BitmapText.h"
#include "subsystem/UISystem.h"
#include "util/FontFace.h"
#include "util/FontRegistry.h"
#include "util/STBText.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace subsystem_TextLayoutTest_cpp {

using namespace jasperengine;

namespace {

    struct TextLayoutScene {
        Scene scene;
        Camera camera{&scene};
        std::unique_ptr<Text> text;

        TextLayoutScene(CameraType type, const std::string& content, unsigned int fontSize = 40){
            camera.setType(type);
            camera.activate();
            text = std::make_unique<Text>(&scene);
            text->setFontSize(fontSize);
            text->setText(content);
        }

        TextComponent& component(){ return scene.getComponent<TextComponent>(text->getEntity()); }
        RectTransformComponent& layout(){ return scene.getComponent<RectTransformComponent>(text->getEntity()); }

        // the glyph quads' corners after the alignment
        std::vector<Vector3> vertices(){
            Buffer& buffer = scene.getComponent<UIComponent>(text->getEntity()).buffer;
            Attribute* positions = buffer.getAttribute(AttributeType::POSITION);
            std::vector<Vector3> out;
            for (unsigned int i = 0; positions && i < positions->getCount(); i++)
                out.push_back(buffer.getVector3(positions, i));
            return out;
        }

        float minY(){
            float y = FLT_MAX;
            for (const Vector3& v : vertices()) y = std::min(y, v.y);
            return y;
        }
    };

}

// AC24: the box of each vertical mode against the font's metrics (world camera: y up); the glyphs
// move with it
TEST(TextLayoutTest, AnchorVerticals){
    TextLayoutScene t(CameraType::CAMERA_PERSPECTIVE, "Hg");
    ASSERT_TRUE(t.text->updateLayout());
    TextComponent& text = t.component();
    ASSERT_TRUE(text.stbtext);
    const float height = (float)t.layout().height;
    const float ascent = text.stbtext->getAscent();
    const float cap = text.stbtext->getCapHeight();
    const float x = text.stbtext->getXHeight();
    ASSERT_GT(height, 0.0f);

    // the metrics are the primary face's (OS/2 cap and x heights) at the font size
    std::shared_ptr<FontFace> face = FontRegistry::getBuiltInLatin();
    const float scale = face->scaleForPixelHeight(40.0f);
    EXPECT_NEAR(cap, face->getCapHeight() * scale, 1e-3f);
    EXPECT_NEAR(x, face->getXHeight() * scale, 1e-3f);
    EXPECT_GT(cap, x);

    // Bottom is the anchor of before: the box above the origin
    EXPECT_FLOAT_EQ(text.boxMin.x, 0.0f);
    EXPECT_FLOAT_EQ(text.boxMin.y, 0.0f);
    const float bottomGlyphs = t.minY();

    struct Mode { TextAnchorVertical alignment; float boxMinY; };
    const Mode modes[] = {
        {TextAnchorVertical::TOP, -height},
        {TextAnchorVertical::MIDDLE, -height / 2.0f},
        {TextAnchorVertical::BOTTOM, 0.0f},
        {TextAnchorVertical::BASELINE, ascent - height},
        {TextAnchorVertical::CAPLINE, ascent - height - cap / 2.0f},
        {TextAnchorVertical::MIDLINE, ascent - height - x / 2.0f},
    };
    for (const Mode& mode : modes){
        SCOPED_TRACE((int)mode.alignment);
        t.text->setAnchorVertical(mode.alignment);
        ASSERT_TRUE(t.text->updateLayout());
        EXPECT_NEAR(text.boxMin.y, mode.boxMinY, 0.5f);
        EXPECT_NEAR(t.minY() - bottomGlyphs, mode.boxMinY, 0.5f);
    }

    // Capline centres the capitals on the origin (an H's ink, within its rasterized pixel)
    TextLayoutScene h(CameraType::CAMERA_PERSPECTIVE, "H");
    h.text->setAnchorVertical(TextAnchorVertical::CAPLINE);
    ASSERT_TRUE(h.text->updateLayout());
    float low = FLT_MAX, high = -FLT_MAX;
    for (const Vector3& v : h.vertices()){
        low = std::min(low, v.y);
        high = std::max(high, v.y);
    }
    EXPECT_NEAR((low + high) / 2.0f, 0.0f, 1.0f);
}

// a UI camera (y down) keeps the anchor of before: the box below the origin, Baseline on the line
TEST(TextLayoutTest, UiCameraKeepsTheOldAnchor){
    TextLayoutScene t(CameraType::CAMERA_UI, "Hg");
    ASSERT_TRUE(t.text->updateLayout());
    TextComponent& text = t.component();
    EXPECT_FLOAT_EQ(text.boxMin.y, 0.0f);
    t.text->setAnchorVertical(TextAnchorVertical::BASELINE);
    ASSERT_TRUE(t.text->updateLayout());
    EXPECT_NEAR(text.boxMin.y, -text.stbtext->getAscent(), 0.5f);
    EXPECT_TRUE(t.text->isPivotBaseline());
}

// Center and Right: the box against the origin (Unity TextMesh's Anchor); the lines keep their
// place inside the box (how they sit there is the Text's alignment, not the anchor)
TEST(TextLayoutTest, AnchorHorizontals){
    TextLayoutScene t(CameraType::CAMERA_PERSPECTIVE, "WWWW\nW");
    ASSERT_TRUE(t.text->updateLayout());
    TextComponent& text = t.component();
    const float width = (float)t.layout().width;
    ASSERT_EQ(text.charExtents.size(), 5u);
    EXPECT_NEAR(text.charExtents[4].left, 0.0f, 0.5f);

    t.text->setAnchorHorizontal(TextAnchorHorizontal::CENTER);
    ASSERT_TRUE(t.text->updateLayout());
    EXPECT_FLOAT_EQ(text.boxMin.x, -width / 2.0f);
    EXPECT_NEAR(text.charExtents[4].left, 0.0f, 0.5f) << "the short line stays at the box's left";
    EXPECT_NEAR(text.charExtents[0].left, 0.0f, 0.5f);
    EXPECT_TRUE(t.text->isPivotCentered());

    t.text->setAnchorHorizontal(TextAnchorHorizontal::RIGHT);
    ASSERT_TRUE(t.text->updateLayout());
    EXPECT_FLOAT_EQ(text.boxMin.x, -width);
    EXPECT_NEAR(text.charExtents[4].left, 0.0f, 0.5f);

    // a value of the other enum is refused
    t.text->setAnchorHorizontal(static_cast<TextAnchorHorizontal>(TextAnchorVertical::MIDDLE));
    EXPECT_EQ(t.text->getAnchorHorizontal(), TextAnchorHorizontal::RIGHT);
}

// AC25 (R42): the size right after setText, before any update drew the text; a clean text is not
// laid out again (F-PF7)
TEST(TextLayoutTest, SizeKnownBeforeFirstDraw){
    TextLayoutScene t(CameraType::CAMERA_PERSPECTIVE, "Door 12");
    const unsigned int width = t.text->getWidth();
    EXPECT_GT(width, 0u);
    EXPECT_GT(t.text->getHeight(), 0u);
    const unsigned long builds = t.component().buildCount;
    EXPECT_EQ(t.text->getWidth(), width);
    EXPECT_EQ(t.component().buildCount, builds);

    t.text->setText("Door 12 and more");
    EXPECT_GT(t.text->getWidth(), width);
    EXPECT_EQ(t.component().buildCount, builds + 1);
}

// AC26 (R43): Em scales the em square to the font size (CSS, TextMesh Pro): the capitals are
// capHeight x size / unitsPerEm; Pixel Height scales ascender - descender to it
TEST(TextLayoutTest, EmSizeMatchesCss){
    std::shared_ptr<FontFace> face = FontRegistry::getBuiltInLatin();
    const float upem = (float)face->getUnitsPerEm();
    const float span = (float)(face->getAscender() - face->getDescender());

    TextLayoutScene em(CameraType::CAMERA_PERSPECTIVE, "H", 100);
    em.text->setFontSizeUnit(TextFontSizeUnit::EM);
    ASSERT_TRUE(em.text->updateLayout());
    TextComponent& emText = em.component();
    EXPECT_NEAR(emText.stbtext->getCapHeight(), face->getCapHeight() * 100.0f / upem, 0.5f);
    float low = FLT_MAX, high = -FLT_MAX;
    for (const Vector3& v : em.vertices()){
        low = std::min(low, v.y);
        high = std::max(high, v.y);
    }
    // the H's ink, within the pixel its rasterization rounds to on each side
    EXPECT_NEAR(high - low, face->getCapHeight() * 100.0f / upem, 2.0f);

    TextLayoutScene pixel(CameraType::CAMERA_PERSPECTIVE, "H", 100);
    ASSERT_TRUE(pixel.text->updateLayout());
    const float ratio = pixel.component().stbtext->getCapHeight() / emText.stbtext->getCapHeight();
    EXPECT_NEAR(ratio, upem / span, upem / span * 0.01f);
    // two scales, two atlases
    EXPECT_NE(emText.stbtext, pixel.component().stbtext);
}

namespace {

    // a fixed box Text with Auto Size as the Inspector sets it (#1135's title: Dou-Port's MainMenu
    // prefab, GameName)
    struct AutoSizeCase {
        const char* name;
        std::string text;
        unsigned int width, height;
        bool multiline;
        TextFontSizeUnit unit;
        unsigned int min, max;
        std::string font = "";
    };

    void setUpBox(TextLayoutScene& t, const AutoSizeCase& c, bool autoSize, unsigned int fontSize){
        t.text->setFont(c.font);
        t.text->setSize(c.width, c.height);
        t.text->setFixedSize(true);
        t.text->setMultiline(c.multiline);
        t.text->setFontSizeUnit(c.unit);
        t.text->setHorizontalAlignment(TextHorizontalAlignment::CENTER);
        t.text->setVerticalAlignment(TextVerticalAlignment::MIDDLE);
        t.text->setFontSizeMin(c.min);
        t.text->setFontSizeMax(c.max);
        t.text->setFontSize(fontSize);
        t.text->setAutoSize(autoSize);
    }

    // what the layout really made (not the measure Auto Size fits by): its widest line's
    // advances, its lines, and whether a wrap broke a word between two of its letters
    struct Laid {
        float width = 0.0f;
        unsigned int lines = 0;
        float lineHeight = 0.0f;
        bool brokenWord = false;
    };

    Laid laidOut(TextLayoutScene& t){
        TextComponent& text = t.component();
        Laid out;
        const std::vector<TextGlyphInfo>& glyphs = text.glyphInfo;
        float lineLeft = 0.0f;
        for (size_t g = 0; g < glyphs.size(); g++){
            if (glyphs[g].back)
                continue;
            if (g == 0 || glyphs[g].line != glyphs[g - 1].line)
                lineLeft = glyphs[g].penLeft;
            out.width = std::max(out.width, glyphs[g].penRight - lineLeft);
            out.lines = std::max(out.lines, glyphs[g].line + 1);
            // the next line starts at the next character: no space or newline was swallowed there
            if (g > 0 && glyphs[g].line != glyphs[g - 1].line && glyphs[g].cluster == glyphs[g - 1].cluster + 1 &&
                !glyphs[g].space && !glyphs[g - 1].space)
                out.brokenWord = true;
        }
        out.lineHeight = text.bitmapText ? (float)text.bitmapText->getFont()->getLineHeight() * text.pixelUnit
                                         : (float)text.stbtext->getLineHeight();
        return out;
    }

    // (slack: the measure rounds a line's height in text pixels, the layout in raster pixels)
    bool fitsBox(const Laid& laid, const AutoSizeCase& c, float slack){
        return !laid.brokenWord && laid.width <= (float)c.width + slack && (float)laid.lines * laid.lineHeight <= (float)c.height + slack;
    }

    // the same Text without Auto Size at a size
    Laid laidOutAt(const AutoSizeCase& c, unsigned int size){
        TextLayoutScene t(CameraType::CAMERA_UI, c.text);
        setUpBox(t, c, false, size);
        EXPECT_TRUE(t.text->updateLayout());
        return laidOut(t);
    }

}

// #1135: Auto Size takes the largest size whose layout fits the fixed box across and down. A
// single line wider than the box shrinks, in em as in pixel height (the fit measured an em size as
// a pixel height, 1.17 x too small with Roboto (1.143 x with the reporter's Lilita One), and kept
// "LAUTI BARBER" too wide: clipped to "AUTI BARBEI"); with wrapping on, a word wider than the box
// shrinks to one line before it is broken (TMP); at Min what does not fit is clipped at the box
TEST(TextLayoutTest, AutoSizeFitsTheBoxAcrossAndDown){
    const std::vector<AutoSizeCase> cases = {
        // the reporter's exact Text: one line, no wrap, 648 x 190, em, Center / Middle, 50..122
        {"title em", "LAUTI BARBER", 648, 190, false, TextFontSizeUnit::EM, 50, 122},
        {"title pixel height", "LAUTI BARBER", 648, 190, false, TextFontSizeUnit::PIXEL_HEIGHT, 50, 122},
        // the same prefab's description (wrapped, em, 40..96), its box 300 high instead of 340 (Roboto
        // fits it there at Max)
        {"description em", "AFEITALE EL CABELLO A LAUTI ANTES DE QUE ACABE EL TIEMPO!", 1080, 300, true, TextFontSizeUnit::EM, 40, 96},
        // the widest of several lines decides
        {"lines em", "GO\nLAUTI BARBER\nGO", 400, 600, false, TextFontSizeUnit::EM, 10, 200},
        // wrapping on, one word wider than the box: one line, smaller
        {"long word wrapped", "SUPERCALIFRAGILISTIC", 300, 300, true, TextFontSizeUnit::PIXEL_HEIGHT, 10, 120},
        {"long word wrapped em", "SUPERCALIFRAGILISTIC", 300, 300, true, TextFontSizeUnit::EM, 10, 120},
        {"long word among words", "a SUPERCALIFRAGILISTIC b", 300, 300, true, TextFontSizeUnit::EM, 10, 120},
        // a bitmap font (whole multiples of its native size) with the same rule
        {"pixel font long word", "SUPERCALIFRAGILISTIC", 300, 200, true, TextFontSizeUnit::PIXEL_HEIGHT, 9, 90,
         pixelart::kBuiltinPixelFont},
    };
    for (const AutoSizeCase& c : cases){
        SCOPED_TRACE(c.name);
        TextLayoutScene t(CameraType::CAMERA_UI, c.text);
        setUpBox(t, c, true, c.max);
        ASSERT_TRUE(t.text->updateLayout());
        TextComponent& text = t.component();
        const unsigned int fitted = effectiveFontSize(text);
        ASSERT_GE(fitted, c.min);
        ASSERT_LT(fitted, c.max) << "every case is held below its maximum";
        const Laid laid = laidOut(t);
        std::printf("[autosize] %s: %u (line %.1f of %u, %u lines)\n", c.name, fitted, laid.width, c.width, laid.lines);
        EXPECT_GT(fitted, c.min) << "every case fits above its minimum";
        EXPECT_FALSE(laid.brokenWord);
        EXPECT_LE(laid.width, (float)c.width) << "the widest line inside the box";
        EXPECT_LE((float)laid.lines * laid.lineHeight, (float)c.height + (float)laid.lines) << "the lines inside it (a pixel a line of rounding)";
        EXPECT_EQ(t.layout().width, c.width) << "the box stays";
        // the largest: the next size (the next whole multiple for a bitmap font) does not fit
        const unsigned int step = text.bitmapText ? (unsigned int)text.bitmapText->getFont()->getNativeSize() : 1u;
        EXPECT_FALSE(fitsBox(laidOutAt(c, fitted + step), c, -1.0f)) << "at " << fitted + step;
    }
}

// #1135: at Min what still does not fit keeps Min and is clipped at the box (the native Text has
// no overflow mode: its fixed box clips, as TMP's Truncate); an empty text takes Max; a box of
// no width with a height fits nothing and stops at Min without a hang
TEST(TextLayoutTest, AutoSizeAtItsLimits){
    struct Limit { AutoSizeCase box; unsigned int expected; };
    const std::vector<Limit> limits = {
        {{"min reached", "LAUTI BARBER LAUTI BARBER LAUTI BARBER", 300, 190, false, TextFontSizeUnit::EM, 50, 122}, 50},
        {{"min breaks the word", "SUPERCALIFRAGILISTIC", 100, 300, true, TextFontSizeUnit::EM, 40, 122}, 40},
        {{"empty", "", 648, 190, false, TextFontSizeUnit::EM, 50, 122}, 122},
        {{"zero width", "LAUTI BARBER", 0, 190, true, TextFontSizeUnit::EM, 50, 122}, 50},
    };
    for (const Limit& l : limits){
        const AutoSizeCase& c = l.box;
        SCOPED_TRACE(c.name);
        TextLayoutScene t(CameraType::CAMERA_UI, c.text);
        setUpBox(t, c, true, c.max);
        ASSERT_TRUE(t.text->updateLayout());
        EXPECT_EQ(effectiveFontSize(t.component()), l.expected);
        if (c.width == 0)
            continue;
        // the glyphs are clipped to the box (its left edge is boxMin)
        const float left = t.component().boxMin.x;
        for (const Vector3& v : t.vertices()){
            EXPECT_GE(v.x, left - 0.01f);
            EXPECT_LE(v.x, left + (float)c.width + 0.01f);
        }
    }
}

}  // namespace subsystem_TextLayoutTest_cpp
