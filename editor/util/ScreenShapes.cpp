// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "ScreenShapes.h"

#include "Engine.h"
#include "Project.h"
#include "Scene.h"
#include "Screen.h"
#include "component/ButtonComponent.h"
#include "component/ImageComponent.h"
#include "component/InputFieldComponent.h"
#include "component/LayoutGroupComponent.h"
#include "component/OnScreenControlComponents.h"
#include "component/ProgressbarComponent.h"
#include "component/RectTransformComponent.h"
#include "component/ScrollbarComponent.h"
#include "component/SliderComponent.h"
#include "component/TextComponent.h"
#include "component/Transform.h"
#include "component/UIComponent.h"
#include "component/UIDocumentComponent.h"
#include "htmlui/HtmlUIInspector.h"
#include "project/ProjectSettings.h"
#include "project/SceneProject.h"
#include "subsystem/TransformPropagation.h"
#include "subsystem/UIDocumentSystem.h"
#include "subsystem/UISystem.h"
#include "util/CanvasScaler.h"
#include "util/FileUtils.h"
#include "util/ProjectChecks.h"
#include "window/DeviceProfiles.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_set>

namespace jasperengine::editor::screenshapes {

namespace {

    // a cutout or a rounded corner takes about this share of a phone's long side at either end
    // (which end depends on how the phone is turned)
    constexpr float kCutoutShare = 0.04f;
    // what counts as cut: more than this many units and this share of the element (a text's line box
    // reaches past its letters)
    constexpr float kMinUnits = 4.0f;
    constexpr float kMinShare = 0.05f;
    constexpr size_t kTextShown = 40;
    constexpr size_t kNamesInSummary = 4;

    struct Shape {
        const char* name;
        const char* portraitName;
        int width, height;   // pixels, landscape
        float dpi;           // for a Canvas Scaler in physical units
        bool phone;
    };

    constexpr Shape kShapes[] = {
        {"20:9", "9:20", 2400, 1080, 400.0f, true},
        {"16:9", "9:16", 1920, 1080, 96.0f, false},
        {"4:3", "3:4", 2048, 1536, 264.0f, false},
    };

    struct Bounds {
        float left = 0, top = 0, right = 0, bottom = 0;
        float width() const { return right - left; }
        float height() const { return bottom - top; }
    };

    // a layout: the size UI units span, and the part no cutout covers
    struct View {
        Bounds screen;
        Bounds safe;
        float keyboardTop = 0;   // of a phone's on-screen keyboard
    };

    struct Box {
        Entity entity = NULL_ENTITY;
        std::string element;
        std::string text;
        Bounds bounds;
        // a background is meant to be cut, an area has nothing to read
        bool decoration = false;
        bool cut = false;
        bool textField = false;
    };

    struct Layout {
        View native, document;
        std::vector<Box> boxes;
    };

    bool sameView(const View& a, const View& b) {
        const auto same = [](const Bounds& x, const Bounds& y) {
            return std::fabs(x.left - y.left) < 0.5f && std::fabs(x.top - y.top) < 0.5f && std::fabs(x.right - y.right) < 0.5f &&
                   std::fabs(x.bottom - y.bottom) < 0.5f;
        };
        return same(a.screen, b.screen) && same(a.safe, b.safe);
    }

    std::string shortened(const std::string& text) {
        std::string line;
        for (char c : text) line += c == '\n' || c == '\r' || c == '\t' ? ' ' : c;
        if (line.size() <= kTextShown) return line;
        size_t end = kTextShown;
        while (end > 0 && ((unsigned char)line[end] & 0xC0) == 0x80) end--;
        return line.substr(0, end) + "...";
    }

    // the scene's layout in the views of the shapes, and back
    class SceneLayout {
    public:
        SceneLayout(Project* project, SceneProject* sceneProject)
            : project(project), sceneProject(sceneProject), scene(sceneProject->scene), ui(scene->getSystem<UISystem>().get()),
              documents(scene->getSystem<UIDocumentSystem>().get()) {
            native = sceneProject->sceneType == SceneType::SCENE_UI && scene->getComponentArray<RectTransformComponent>()->size() > 0;
            auto components = scene->getComponentArray<UIDocumentComponent>();
            for (size_t i = 0; i < components->size(); i++) {
                const UIDocumentComponent& document = components->getComponentFromIndex(i);
                const Entity entity = components->getEntity(i);
                if (document.enabled && !document.filename.empty() && document.renderMode == UIDocumentRenderMode::SCREEN &&
                    scene->isEntityActiveInHierarchy(entity)) {
                    screenDocuments.push_back(entity);
                }
            }
            if (native) save();
        }

        ~SceneLayout() {
            if (!laidOut) return;
            project->applyEditCanvasScale(scene, sceneProject->sceneType, sceneProject->sceneRender);
            if (native) restore();
            // (they share one context: the first lays every one out)
            if (!screenDocuments.empty()) documents->loadDocumentNow(screenDocuments.front());
        }

        SceneLayout(const SceneLayout&) = delete;
        SceneLayout& operator=(const SceneLayout&) = delete;

        bool empty() const { return !native && screenDocuments.empty(); }

        // the UI sizes a game on this screen has, without laying out
        Layout measure(Screen::ScreenPreview& screen, int width, int height, float dpi, const EdgeInsets& insets) const {
            const ProjectSettings& settings = project->settings();
            const int projectWidth = (int)settings.getCanvasWidth(), projectHeight = (int)settings.getCanvasHeight();
            int canvasWidth = projectWidth, canvasHeight = projectHeight;
            Rect view;
            Engine::computeViewLayout(width, height, projectWidth, projectHeight, settings.getScalingMode(), canvasWidth, canvasHeight, view);
            screen.show(projectWidth, projectHeight, width, height, settings.getScalingMode(), insets);
            const CanvasScalerResult scale = CanvasScaler::compute(scene->getEffectiveCanvasScaler(), view.getWidth(), view.getHeight(),
                                                                   (float)canvasWidth, (float)canvasHeight, dpi, scene->getCanvasScale());
            const Rect safe = Screen::getDeviceSafeArea();
            const float keyboard = (float)height * (1.0f - profileKeyboardHeight(height > width ? ScreenOrientation::Portrait : ScreenOrientation::LandscapeLeft));
            const auto viewOf = [&](float w, float h) {
                View out;
                out.screen = {0.0f, 0.0f, w, h};
                const float sx = canvasWidth > 0 ? w / (float)canvasWidth : 1.0f, sy = canvasHeight > 0 ? h / (float)canvasHeight : 1.0f;
                out.safe = {safe.getX() * sx, safe.getY() * sy, (safe.getX() + safe.getWidth()) * sx, (safe.getY() + safe.getHeight()) * sy};
                out.keyboardTop = view.getHeight() > 0.0f ? (keyboard - view.getY()) / view.getHeight() * h : h;
                return out;
            };
            Layout layout;
            const bool scaled = scale.scaled;
            layout.native = scaled ? viewOf(scale.uiWidth, scale.uiHeight) : viewOf((float)canvasWidth, (float)canvasHeight);
            layout.document = scaled ? viewOf((float)std::max(1L, std::lround(scale.uiWidth)), (float)std::max(1L, std::lround(scale.uiHeight)))
                                     : layout.native;
            return layout;
        }

        void layOut(Layout& layout) {
            laidOut = true;
            if (native) {
                ui->setAnchorReferenceSize(layout.native.screen.right, layout.native.screen.bottom);
                // anchors settle in one update, the layout groups inside them in the next
                ui->update(0);
                ui->update(0);
                updateWorldTransforms(*scene);
                collectNative(layout.boxes);
            }
            if (screenDocuments.empty()) return;
            documents->setReferenceSize((int)layout.document.screen.right, (int)layout.document.screen.bottom);
            for (Entity entity : screenDocuments) {
                // a closed scene's documents were never loaded; a loaded one is only laid out
                if (!documents->loadDocumentNow(entity)) continue;
                std::vector<htmlui::InspectScreenBox> found;
                std::string error;
                if (!htmlui::HtmlUIInspector::screenBoxes(scene, entity, found, error)) continue;
                for (const htmlui::InspectScreenBox& item : found) {
                    Box box;
                    box.entity = entity;
                    box.element = item.ref;
                    box.text = shortened(item.text);
                    box.bounds = {item.rect.x, item.rect.y, item.rect.x + item.rect.width, item.rect.y + item.rect.height};
                    box.cut = item.cut;
                    box.textField = item.textField;
                    layout.boxes.push_back(std::move(box));
                }
            }
        }

    private:
        struct Saved {
            Entity entity;
            RectTransformComponent rect;
            Transform transform;
        };

        void save() {
            auto rects = scene->getComponentArray<RectTransformComponent>();
            for (size_t i = 0; i < rects->size(); i++) {
                const Entity entity = rects->getEntity(i);
                if (const Transform* transform = scene->findComponent<Transform>(entity)) saved.push_back({entity, rects->getComponentFromIndex(i), *transform});
            }
        }

        void restore() {
            ui->update(0);
            ui->update(0);
            // a size only grows with its content: what a small shape grew comes back as it was
            for (const Saved& kept : saved) {
                RectTransformComponent* rect = scene->findComponent<RectTransformComponent>(kept.entity);
                Transform* transform = scene->findComponent<Transform>(kept.entity);
                if (!rect || !transform) continue;
                const bool resized = rect->width != kept.rect.width || rect->height != kept.rect.height;
                *rect = kept.rect;
                rect->needUpdateSizes = rect->needUpdateSizes || resized;
                *transform = kept.transform;
                transform->needUpdate = true;
            }
            updateWorldTransforms(*scene);
        }

        void collectNative(std::vector<Box>& boxes) const {
            for (Entity entity : sceneProject->entities) {
                const RectTransformComponent* rect = scene->findComponent<RectTransformComponent>(entity);
                const Transform* transform = scene->findComponent<Transform>(entity);
                if (!rect || !transform || !scene->isEntityActiveInHierarchy(entity)) continue;
                const UIComponent* component = scene->findComponent<UIComponent>(entity);
                if (component && (!component->enabled || component->groupAlpha < 0.05f)) continue;
                const TextComponent* text = scene->findComponent<TextComponent>(entity);
                const bool content = (text && !text->text.empty()) || scene->findComponent<ButtonComponent>(entity) ||
                                     scene->findComponent<InputFieldComponent>(entity) || scene->findComponent<SliderComponent>(entity) ||
                                     scene->findComponent<ScrollbarComponent>(entity) || scene->findComponent<ProgressbarComponent>(entity) ||
                                     scene->findComponent<OnScreenStickComponent>(entity) || scene->findComponent<OnScreenButtonComponent>(entity);
                const bool decoration = !content && (scene->findComponent<ImageComponent>(entity) || scene->findComponent<TouchAreaComponent>(entity));
                if (!content && !decoration) continue;
                Box box;
                box.entity = entity;
                box.decoration = decoration;
                box.textField = scene->findComponent<InputFieldComponent>(entity) != nullptr;
                if (text) box.text = shortened(text->text);
                bool first = true;
                for (const Vector2& corner : {Vector2(0, 0), Vector2(1, 0), Vector2(0, 1), Vector2(1, 1)}) {
                    const Vector3 at = transform->worldPosition +
                                       transform->worldRotation * (transform->worldScale * Vector3(corner.x * (float)rect->width, corner.y * (float)rect->height, 0));
                    if (first) box.bounds = {at.x, at.y, at.x, at.y};
                    first = false;
                    box.bounds.left = std::min(box.bounds.left, at.x);
                    box.bounds.top = std::min(box.bounds.top, at.y);
                    box.bounds.right = std::max(box.bounds.right, at.x);
                    box.bounds.bottom = std::max(box.bounds.bottom, at.y);
                }
                boxes.push_back(std::move(box));
            }
        }

        Project* project;
        SceneProject* sceneProject;
        Scene* scene;
        UISystem* ui;
        UIDocumentSystem* documents;
        bool native = false;
        bool laidOut = false;
        std::vector<Entity> screenDocuments;
        std::vector<Saved> saved;
    };

    // how far `inner` passes the edge of `outer` it passes most; 0 when it does not count as cut
    float passes(const Bounds& outer, const Bounds& inner, const char*& edge) {
        const struct { const char* name; float amount; float size; } sides[] = {
            {"left", outer.left - inner.left, inner.width()},
            {"top", outer.top - inner.top, inner.height()},
            {"right", inner.right - outer.right, inner.width()},
            {"bottom", inner.bottom - outer.bottom, inner.height()},
        };
        float most = 0.0f;
        for (const auto& side : sides) {
            if (side.amount <= std::max(kMinUnits, kMinShare * side.size) || side.amount <= most) continue;
            most = side.amount;
            edge = side.name;
        }
        return most;
    }

    bool spans(const Bounds& screen, const Bounds& box) {
        return box.width() >= 0.98f * screen.width() || box.height() >= 0.98f * screen.height();
    }

    std::string quoted(const std::string& text) { return "\"" + text + "\""; }

    std::string nameOf(const SceneProject& sceneProject, const Problem& problem) {
        const std::string name = sceneProject.scene->getEntityName(problem.entity);
        if (problem.element.empty()) return quoted(name);
        return problem.element + (problem.text.empty() ? "" : " " + quoted(problem.text)) + " of " + quoted(name);
    }

    // an Input Field, or a UI Document whose page writes an <input> (a slider's too) or a <textarea>
    bool hasTextField(Project* project, Scene& scene) {
        if (scene.getComponentArray<InputFieldComponent>()->size() > 0) return true;
        auto components = scene.getComponentArray<UIDocumentComponent>();
        for (size_t i = 0; i < components->size(); i++) {
            const std::string& filename = components->getComponentFromIndex(i).filename;
            std::string page;
            if (filename.empty() || !ProjectChecks::readFile(project->getAssetsPath() / FileUtils::pathFromUtf8(filename), page)) continue;
            std::transform(page.begin(), page.end(), page.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            if (page.find("<input") != std::string::npos || page.find("<textarea") != std::string::npos) return true;
        }
        return false;
    }

}

bool Problem::outside() const {
    return std::any_of(misses.begin(), misses.end(), [](const Miss& miss) { return !miss.covered; });
}

std::vector<Problem> check(Project* project, SceneProject* sceneProject, bool cutouts) {
    std::vector<Problem> problems;
    if (!project || !sceneProject || !sceneProject->scene || project->isAnyScenePlaying()) return problems;
    const int projectWidth = (int)project->settings().getCanvasWidth(), projectHeight = (int)project->settings().getCanvasHeight();
    if (projectWidth <= 0 || projectHeight <= 0) return problems;
    const bool portrait = projectHeight > projectWidth;

    // (the preview ends first: the scene is laid out again with the views' own safe area)
    SceneLayout scene(project, sceneProject);
    if (scene.empty()) return problems;
    Screen::ScreenPreview screen;

    Layout own = scene.measure(screen, projectWidth, projectHeight, 0.0f, EdgeInsets());
    bool ownLaidOut = false;

    // per box of the own layout: its problem, by its place there
    std::vector<Problem> found;
    for (const Shape& shape : kShapes) {
        const int width = portrait ? shape.height : shape.width, height = portrait ? shape.width : shape.height;
        const float inset = shape.phone && cutouts ? std::round((float)shape.width * kCutoutShare) : 0.0f;
        const EdgeInsets insets = portrait ? EdgeInsets(0, inset, 0, inset) : EdgeInsets(inset, 0, inset, 0);
        Layout layout = scene.measure(screen, width, height, shape.dpi, insets);
        // a Letterbox or Integer game has the same view on every screen: nothing to lay out
        if (sameView(layout.native, own.native) && sameView(layout.document, own.document)) continue;
        if (!ownLaidOut) {
            screen.show(projectWidth, projectHeight, projectWidth, projectHeight, project->settings().getScalingMode(), EdgeInsets());
            scene.layOut(own);
            ownLaidOut = true;
            found.resize(own.boxes.size());
            screen.show(projectWidth, projectHeight, width, height, project->settings().getScalingMode(), insets);
        }
        scene.layOut(layout);

        size_t next = 0;
        for (size_t i = 0; i < own.boxes.size(); i++) {
            const Box& before = own.boxes[i];
            const View& ownView = before.element.empty() ? own.native : own.document;
            const char* edge = "";
            // (the shapes list the same elements in the same order, but for what a media query hides)
            size_t at = next;
            while (at < layout.boxes.size() && (layout.boxes[at].entity != before.entity || layout.boxes[at].element != before.element)) at++;
            if (at == layout.boxes.size()) continue;
            next = at + 1;
            if (before.cut || passes(ownView.screen, before.bounds, edge) > 0.0f) continue;
            if (before.decoration && spans(ownView.screen, before.bounds)) continue;
            const Box& now = layout.boxes[at];
            const View& view = before.element.empty() ? layout.native : layout.document;
            Miss miss;
            miss.shape = portrait ? shape.portraitName : shape.name;
            float amount = passes(view.screen, now.bounds, edge);
            if (amount <= 0.0f && !before.decoration && !spans(view.screen, now.bounds)) {
                amount = passes(view.safe, now.bounds, edge);
                miss.covered = amount > 0.0f;
            }
            if (amount <= 0.0f) continue;
            miss.edge = edge;
            miss.amount = (int)std::lround(amount);
            found[i].entity = before.entity;
            found[i].element = before.element;
            found[i].text = before.text;
            found[i].misses.push_back(std::move(miss));
        }
    }

    // a button's label goes with its button, a panel's content with its panel
    std::unordered_set<Entity> listed;
    for (Problem& problem : found) {
        if (problem.misses.empty()) continue;
        if (problem.element.empty()) {
            bool parentListed = false;
            Entity parent = sceneProject->scene->getComponent<Transform>(problem.entity).parent;
            while (parent != NULL_ENTITY && !parentListed) {
                parentListed = listed.count(parent) > 0;
                const Transform* transform = sceneProject->scene->findComponent<Transform>(parent);
                parent = transform ? transform->parent : NULL_ENTITY;
            }
            listed.insert(problem.entity);
            if (parentListed) continue;
        }
        problems.push_back(std::move(problem));
    }
    return problems;
}

std::string fieldUnderKeyboard(Project* project, SceneProject* sceneProject) {
    if (!project || !sceneProject || !sceneProject->scene || project->isAnyScenePlaying()) return "";
    const int projectWidth = (int)project->settings().getCanvasWidth(), projectHeight = (int)project->settings().getCanvasHeight();
    if (projectWidth <= 0 || projectHeight <= 0) return "";
    // most scenes have no text field: no layout for them
    if (!hasTextField(project, *sceneProject->scene)) return "";
    SceneLayout scene(project, sceneProject);
    if (scene.empty()) return "";
    Screen::ScreenPreview screen;
    const Shape& phone = kShapes[0];
    const bool portrait = projectHeight > projectWidth;
    Layout layout = scene.measure(screen, portrait ? phone.height : phone.width, portrait ? phone.width : phone.height, phone.dpi, EdgeInsets());
    scene.layOut(layout);
    for (const Box& box : layout.boxes) {
        const View& view = box.element.empty() ? layout.native : layout.document;
        const Bounds& at = box.bounds;
        if (!box.textField || box.cut || at.top >= view.screen.bottom || at.left >= view.screen.right || at.right <= 0.0f) continue;
        if (at.bottom - view.keyboardTop <= std::max(kMinUnits, kMinShare * at.height())) continue;
        Problem field;
        field.entity = box.entity;
        field.element = box.element;
        return nameOf(*sceneProject, field) + " in scene \"" + sceneProject->name + "\"";
    }
    return "";
}

std::string describe(const Problem& problem) {
    std::string outside, covered;
    for (const Miss& miss : problem.misses) {
        std::string& list = miss.covered ? covered : outside;
        list += (list.empty() ? "" : ", ") + miss.shape + " (" + std::to_string(miss.amount) + (miss.covered ? " units at the " : " units past the ") + miss.edge + ")";
    }
    std::string text;
    if (!outside.empty()) text = "outside the screen at " + outside;
    if (!covered.empty()) text += (text.empty() ? "" : "; ") + ("under a phone's camera cutout or rounded corners at " + covered);
    return text;
}

std::string summary(const SceneProject& sceneProject, const std::vector<Problem>& problems) {
    std::string text;
    for (const bool outside : {true, false}) {
        size_t count = 0;
        std::string names;
        std::vector<std::string> shapes;
        for (const Problem& problem : problems) {
            if (problem.outside() != outside) continue;
            if (count++ < kNamesInSummary) names += (names.empty() ? "" : ", ") + nameOf(sceneProject, problem);
            for (const Miss& miss : problem.misses) {
                if (miss.covered != outside && std::find(shapes.begin(), shapes.end(), miss.shape) == shapes.end()) shapes.push_back(miss.shape);
            }
        }
        if (count == 0) continue;
        std::string where;
        for (const std::string& shape : shapes) where += (where.empty() ? "" : ", ") + shape;
        text += (text.empty() ? "" : "; ") + std::to_string(count) + (count == 1 ? " element is " : " elements are ") +
                (outside ? "outside the screen at " : "under a phone's camera cutout or rounded corners at ") + where + " (" + names +
                (count > kNamesInSummary ? ", and " + std::to_string(count - kNamesInSummary) + " more" : "") + ")";
    }
    if (text.empty()) return text;
    return "Scene " + quoted(sceneProject.name) + ": " + text + ". Open it and run Window > General > Scene Check to see each one";
}

}
