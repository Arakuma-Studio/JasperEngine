// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "AboutWindow.h"
#include "DialogFrame.h"
#include "window/EditorModal.h"

#include "Backend.h"
#include "EditorVersion.h"
#include "Theme.h"
#include "resources/icons/jasperengine-logo_png.h"

#include <algorithm>
#include <string>

namespace jasperengine::editor {

namespace {
    static constexpr float aboutDialogEms = 28.0f;
    static constexpr float logoWidth = 150.0f;

    void centeredText(const char* text) {
        float offset = (ImGui::GetWindowSize().x - ImGui::CalcTextSize(text).x) * 0.5f;
        ImGui::SetCursorPosX(std::max(offset, ImGui::GetStyle().WindowPadding.x));
        ImGui::TextUnformatted(text);
    }
}

void AboutWindow::open() {
    m_isOpen = true;

    if (!m_logoLoaded) {
        TextureData data;
        data.loadTextureFromMemory(jasperengine_logo_png, jasperengine_logo_png_len);
        m_logo.setData("editor:about:logo", data);
        m_logo.setReleaseDataAfterLoad(true);
        m_logo.load();
        m_logoLoaded = true;
    }
}

void AboutWindow::show() {
    if (!m_isOpen) return;

    ImGui::OpenPopup("About JasperEngine##AboutModal");

    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_Modal;

    if (EditorModal::begin("About JasperEngine##AboutModal", &m_isOpen, flags)) {
        if (!m_isOpen) {
            ImGui::CloseCurrentPopup();
        } else {
            drawAbout();
        }
        ImGui::EndPopup();
    }
}

void AboutWindow::drawAbout() {
    dialogui::beginBody(aboutDialogEms);
    TextureRender* logoRender = m_logo.getRender();
    if (logoRender && logoRender->isCreated() && m_logo.getWidth() > 0) {
        // smaller on a short screen, so the lines under it show too
        const float lines = ImGui::GetFrameHeight() * 3.0f + ImGui::GetTextLineHeightWithSpacing() * 5.0f + ImGui::GetStyle().WindowPadding.y * 2.0f;
        float height = std::min(Theme::dpi(logoWidth) * m_logo.getHeight() / m_logo.getWidth(),
                                std::max(ImGui::GetFontSize() * 2.0f, ImGui::GetMainViewport()->WorkSize.y - lines - ImGui::GetFontSize() * 2.0f));
        float width = height * m_logo.getWidth() / m_logo.getHeight();
        ImGui::SetCursorPosX((ImGui::GetWindowSize().x - width) * 0.5f);
        ImGui::Image(Backend::getImGuiTexture(logoRender), ImVec2(width, height));
        ImGui::Spacing();
    }

    centeredText((std::string("Version: ") + JASPERENGINE_EDITOR_VERSION).c_str());
    centeredText("Developed by JasperDev");
    centeredText("Based on Doriax by Eduardo Doria and contributors");
    EditorModal::message(std::string("JasperEngine editor ") + JASPERENGINE_EDITOR_VERSION);

    dialogui::endBody();
    if (dialogui::footer({{"OK", "ok"}}) == 0 ||
        (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
        m_isOpen = false;
        ImGui::CloseCurrentPopup();
    }
}

}
