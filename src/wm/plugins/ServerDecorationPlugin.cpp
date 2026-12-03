// Server-Side Window Decoration Plugin
// Provides title bars, borders, and window controls

#include "ServerDecorationPlugin.hpp"
#include <wm/plugins/CompositorAPI.hpp>
#include <wm/plugins/PluginConfig.hpp>
#include <cstdio>

namespace havel {

namespace {

// "r,g,b,a" with floats in 0..1. A malformed value is rejected, so the
// theme keeps the colour it had.
bool parseColor(const std::string& text, std::array<float, 4>* out) {
    float c[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    if (sscanf(text.c_str(), "%f,%f,%f,%f", &c[0], &c[1], &c[2], &c[3]) != 4) {
        return false;
    }
    for (float v : c) {
        if (v < 0.0f || v > 1.0f) return false;
    }
    *out = {c[0], c[1], c[2], c[3]};
    return true;
}

bool parseBool(const std::string& text, bool fallback) {
    if (text == "true" || text == "1" || text == "on" || text == "yes") return true;
    if (text == "false" || text == "0" || text == "off" || text == "no") return false;
    return fallback;
}

const char* boolText(bool value) {
    return value ? "true" : "false";
}

int clampInt(int value, int lo, int hi) {
    if (value < lo) return lo;
    if (value > hi) return hi;
    return value;
}

}  // namespace

void ServerDecorationPlugin::init(CompositorAPI* api) {
    m_api = api;
    printf("[ServerDecoration] Initialized\n");
}

void ServerDecorationPlugin::fini() {
    // The decoration subtrees live inside the windows' scene nodes: they
    // go down with the windows. Drop the handles so nothing points at
    // them any more.
    m_decorations.clear();
    printf("[ServerDecoration] Finalized\n");
    m_api = nullptr;
}

void ServerDecorationPlugin::loadConfig(const std::string& configPath) {
    (void)configPath;
    if (!m_api) return;

    // The theme comes from the plugin config, the same store
    // plugin_config("server_decoration", key, value) writes to.
    auto& config = PluginConfig::getInstance();
    const std::string name = "server_decoration";

    DecorationTheme theme;
    theme.titleBarHeight = clampInt(
        config.getIntValue(name, "titleBarHeight", theme.titleBarHeight), 0, 128);
    theme.borderWidth = clampInt(
        config.getIntValue(name, "borderWidth", theme.borderWidth), 0, 16);
    theme.fontSize = clampInt(
        config.getIntValue(name, "fontSize", theme.fontSize), 6, 64);
    theme.shadowOffsetX = clampInt(
        config.getIntValue(name, "shadowOffsetX", theme.shadowOffsetX), 0, 64);
    theme.shadowOffsetY = clampInt(
        config.getIntValue(name, "shadowOffsetY", theme.shadowOffsetY), 0, 64);
    theme.shadowBlur = clampInt(
        config.getIntValue(name, "shadowBlur", theme.shadowBlur), 0, 64);
    theme.shadow = parseBool(
        config.getValue(name, "shadow", boolText(theme.shadow)), theme.shadow);
    theme.titleBar = parseBool(
        config.getValue(name, "titleBar", boolText(theme.titleBar)), theme.titleBar);
    theme.buttons = parseBool(
        config.getValue(name, "buttons", boolText(theme.buttons)), theme.buttons);

    std::array<float, 4> color;
    if (parseColor(config.getValue(name, "focusedColor", ""), &color)) {
        theme.focusedBg = color;
    }
    if (parseColor(config.getValue(name, "unfocusedColor", ""), &color)) {
        theme.unfocusedBg = color;
    }
    if (parseColor(config.getValue(name, "textColor", ""), &color)) {
        theme.textColor = color;
    }
    if (parseColor(config.getValue(name, "buttonHoverColor", ""), &color)) {
        theme.buttonHover = color;
    }
    if (parseColor(config.getValue(name, "shadowColor", ""), &color)) {
        theme.shadowColor = color;
    }

    m_theme = theme;
    // Every decoration is drawn with the old theme: force a redraw.
    m_themeVersion++;
    m_api->scheduleRedraw();
    printf("[ServerDecoration] Theme loaded (title bar %dpx, border %dpx)\n",
           m_theme.titleBarHeight, m_theme.borderWidth);
}

bool ServerDecorationPlugin::onKey(const KeyEvent& event) {
    (void)event;
    return false;  // No keybindings for decorations
}

void ServerDecorationPlugin::onOutputFrame(const OutputFrameEvent& event) {
    (void)event;
    // Frame updates handled by renderOverlay
}

void ServerDecorationPlugin::onMouseMotion(int mx, int my) {
    m_mouseX = mx;
    m_mouseY = my;
    m_hoveredView = nullptr;
    m_hoveredButton = DecoButton::None;

    // The scene graph knows what is on top: a title bar that another
    // window covers is not the decoration under the pointer.
    View* view = m_api->getViewAtDecoration(mx, my);
    if (view) {
        auto it = m_decorations.find(view);
        if (it != m_decorations.end() && inTitleBar(it->second.deco, mx, my)) {
            m_hoveredView = view;
            m_hoveredButton = buttonAtPosition(it->second.deco, mx, my);
        }
    }

    m_api->scheduleRedraw();
}

bool ServerDecorationPlugin::onMouseButton(uint32_t button, bool pressed, int mx, int my) {
    if (!pressed) return false;

    onMouseMotion(mx, my);  // Update hover state

    // Button clicks (left press on Close/Maximize/Minimize): consume so
    // the click never reaches the client underneath.
    if (button == 0x110 && m_hoveredView && m_hoveredButton != DecoButton::None) {
        switch (m_hoveredButton) {
            case DecoButton::Close:
                handleCloseClick(m_hoveredView);
                return true;
            case DecoButton::Maximize:
                handleMaximizeClick(m_hoveredView);
                return true;
            case DecoButton::Minimize:
                handleMinimizeClick(m_hoveredView);
                return true;
            default:
                break;
        }
    }

    // Title-bar drags: left-drag moves, right-drag resizes. Starts the
    // compositor grab through the same path as Meta+click (user report:
    // 'windows wont move when i drag their titlebars and move or drag
    // right click'). Consumed: the press must not reach the client.
    if (m_hoveredView) {
        auto it = m_decorations.find(m_hoveredView);
        if (it != m_decorations.end() && inTitleBar(it->second.deco, mx, my)) {
            if (button == 0x110) {
                m_api->beginViewDrag(static_cast<View*>(m_hoveredView), 0);
                return true;
            }
            if (button == 0x111) {
                m_api->beginViewDrag(static_cast<View*>(m_hoveredView), 1);
                return true;
            }
            // Wheel over the title bar adjusts window opacity (0.05/step;
            // up = more opaque, down = more transparent). The axis path
            // delivers scroll as wheel buttons 4/5 (X11 convention).
            if (button == 4 || button == 5) {
                float step = (button == 4) ? 0.05f : -0.05f;
                auto* view = static_cast<View*>(m_hoveredView);
                float cur = m_api->getViewOpacity(view);
                float next = cur + step;
                if (next < 0.05f) next = 0.05f;
                if (next > 1.0f) next = 1.0f;
                if (next != cur) m_api->setViewOpacity(view, next);
                return true;
            }
        }
    }
    return false;
}

void ServerDecorationPlugin::onViewMap(const ViewEvent& event) {
    if (!event.view) return;

    Decoration entry;
    entry.deco.view = event.view;
    entry.deco.title = event.title ? event.title : "Untitled";
    entry.deco.workspace = event.workspace;
    entry.deco.focused = true;

    m_decorations[event.view] = entry;
    printf("[ServerDecoration] Window mapped: %s (%p)\n",
           entry.deco.title.c_str(), event.view);

    m_api->scheduleRedraw();
}

void ServerDecorationPlugin::onViewUnmap(const ViewEvent& event) {
    if (!event.view) return;

    auto it = m_decorations.find(event.view);
    if (it != m_decorations.end()) {
        printf("[ServerDecoration] Window unmapped: %s\n", it->second.deco.title.c_str());
        // Keep decoration info in case window remaps
    }

    m_api->scheduleRedraw();
}

void ServerDecorationPlugin::onViewDestroy(const ViewEvent& event) {
    if (!event.view) return;

    auto it = m_decorations.find(event.view);
    if (it != m_decorations.end()) {
        printf("[ServerDecoration] Window destroyed: %s\n", it->second.deco.title.c_str());
        // The subtree lives inside the view's scene node: destroy it
        // while the view is still alive.
        destroyDecorationTree(it->second);
        m_decorations.erase(it);
    }
    if (m_hoveredView == event.view) {
        m_hoveredView = nullptr;
        m_hoveredButton = DecoButton::None;
    }

    m_api->scheduleRedraw();
}

void ServerDecorationPlugin::renderOverlay(void* rendererPtr) {
    if (!rendererPtr) return;
    OverlayRenderer* renderer = static_cast<OverlayRenderer*>(rendererPtr);

    // The decorations are not drawn into the overlay layer: they live in
    // the windows' own scene nodes. This pass only refreshes their
    // geometry and redraws the ones whose state changed.
    for (auto& [viewPtr, entry] : m_decorations) {
        View* view = static_cast<View*>(viewPtr);
        if (entry.deco.minimized) continue;  // no decorations for minimized windows

        // The map event carries no geometry: the window is placed and
        // sized by the compositor, and the client commits its own size.
        int x = 0, y = 0, w = 0, h = 0;
        if (!m_api->getViewScreenGeometry(view, &x, &y, &w, &h) || w <= 0 || h <= 0) {
            continue;  // the client has not committed a size yet
        }

        WindowDecoration& deco = entry.deco;
        deco.x = x;
        deco.y = y;
        deco.width = w;
        deco.height = h;
        deco.focused = (view == m_api->getFocusedView());
        std::string title = m_api->getViewTitle(view);
        if (!title.empty()) deco.title = title;

        // Decorations are state-static (size/focus/title/hover). Redrawing
        // them per frame re-damages the output and spins the render loop
        // (observed live: ~150 scene nodes per frame per window - the
        // single-threaded loop stayed CPU-bound in wlroots scene ops and
        // starved IPC and input). Draw once per state change instead.
        uint64_t sig = decorationSignature(deco);
        if (entry.tree && sig == entry.sig) continue;

        redrawDecoration(renderer, viewPtr, entry, sig);
    }
}

uint64_t ServerDecorationPlugin::decorationSignature(const WindowDecoration& deco) const {
    // The visual inputs of the drawing: the theme, the size of the
    // client, the focus/state flags, the title and the hover state.
    // The position is not part of it: the decorations live in the
    // window's scene node and move with it.
    uint64_t h = m_themeVersion * 0x9e3779b97f4a7c15ull;
    h ^= (uint64_t)deco.view;
    h = h * 131 + (uint64_t)(int64_t)deco.width;
    h = h * 131 + (uint64_t)(int64_t)deco.height;
    h = h * 5 + (deco.focused ? 1 : 0) + (deco.minimized ? 2 : 0)
        + (deco.fullscreen ? 4 : 0) + (deco.maximized ? 8 : 0);
    h ^= std::hash<std::string>{}(deco.title);
    h = h * 3 + (m_hoveredView == deco.view ? (uint64_t)m_hoveredButton + 1 : 0);
    return h;
}

void ServerDecorationPlugin::redrawDecoration(OverlayRenderer* renderer, void* viewPtr,
                                              Decoration& entry, uint64_t sig) {
    View* view = static_cast<View*>(viewPtr);

    // A redraw starts with a fresh subtree: the old one still holds the
    // previous rectangles.
    destroyDecorationTree(entry);
    entry.tree = static_cast<wlr_scene_tree_t*>(m_api->getViewDecorationTree(view));
    entry.sig = sig;
    if (!entry.tree) return;

    renderer->setTargetTree(entry.tree);
    // The subtree sits below the client surface, so the shadow and the
    // border are drawn behind the window content.
    renderShadow(renderer, entry.deco);
    renderBorder(renderer, entry.deco);
    renderTitleBar(renderer, entry.deco);
    renderButtons(renderer, entry.deco);
    renderer->setTargetTree(nullptr);
}

void ServerDecorationPlugin::destroyDecorationTree(Decoration& entry) {
    if (!entry.tree) return;
    OverlayRenderer* renderer =
        static_cast<OverlayRenderer*>(m_api->getOverlayRenderer());
    if (renderer) {
        renderer->destroyPersistentTree(&entry.tree);
    } else {
        entry.tree = nullptr;
    }
}

bool ServerDecorationPlugin::inTitleBar(const WindowDecoration& deco, int mx, int my) const {
    const int height = m_theme.titleBarHeight;
    if (height <= 0) return false;
    return my >= deco.y - height && my <= deco.y &&
           mx >= deco.x && mx <= deco.x + deco.width;
}

void ServerDecorationPlugin::renderShadow(OverlayRenderer* renderer, const WindowDecoration& deco) {
    if (!renderer) return;

    // Skip shadow for fullscreen or maximized windows
    if (!m_theme.shadow || deco.fullscreen || deco.maximized) return;

    // The shadow is a full rectangle below the client surface: the
    // window covers the part that overlaps it, so only the offset
    // margin stays visible. Multiple passes with increasing offset
    // give the pseudo-blur.
    const int shadowSize = m_theme.shadowBlur;
    const int offsetX = m_theme.shadowOffsetX;
    const int offsetY = m_theme.shadowOffsetY;

    for (int i = 1; i <= 3; i++) {
        float alpha = m_theme.shadowColor[3] / (float)i;
        Color shadowColor(
            m_theme.shadowColor[0],
            m_theme.shadowColor[1],
            m_theme.shadowColor[2],
            alpha
        );

        int passOffset = shadowSize / (4 - i);

        renderer->drawRect(
            (float)(offsetX + passOffset),
            (float)(offsetY + passOffset),
            (float)deco.width,
            (float)deco.height,
            shadowColor
        );
    }
}

void ServerDecorationPlugin::renderBorder(OverlayRenderer* renderer, const WindowDecoration& deco) {
    if (!renderer) return;

    const int width = m_theme.borderWidth;
    if (width <= 0) return;

    const auto& color = deco.focused ? m_theme.focusedBg : m_theme.unfocusedBg;
    Color borderColor(color[0], color[1], color[2], color[3]);

    // The frame sits just outside the client area, so it never covers
    // the window content.
    renderer->drawRect(
        (float)-width, (float)-width,
        (float)(deco.width + width * 2), (float)width,
        borderColor
    );
    renderer->drawRect(
        (float)-width, 0.0f,
        (float)width, (float)deco.height,
        borderColor
    );
    renderer->drawRect(
        (float)deco.width, 0.0f,
        (float)width, (float)deco.height,
        borderColor
    );
    renderer->drawRect(
        (float)-width, (float)deco.height,
        (float)(deco.width + width * 2), (float)width,
        borderColor
    );
}

void ServerDecorationPlugin::renderTitleBar(OverlayRenderer* renderer, const WindowDecoration& deco) {
    if (!renderer || !m_theme.titleBar) return;

    const int height = m_theme.titleBarHeight;
    if (height <= 0) return;

    const auto& color = deco.focused ? m_theme.focusedBg : m_theme.unfocusedBg;

    // The title bar sits above the client area.
    renderer->drawRect(
        0.0f,
        (float)-height,
        (float)deco.width,
        (float)height,
        Color(color[0], color[1], color[2], color[3])
    );

    // Window title text
    renderer->drawText(
        deco.title.c_str(),
        10.0f,
        (float)(-height + m_theme.fontSize + 6),
        (float)m_theme.fontSize,
        Color(m_theme.textColor[0], m_theme.textColor[1],
              m_theme.textColor[2], m_theme.textColor[3])
    );
}

void ServerDecorationPlugin::renderButtons(OverlayRenderer* renderer, const WindowDecoration& deco) {
    if (!renderer || !m_theme.buttons || !m_theme.titleBar) return;

    const int height = m_theme.titleBarHeight;
    if (height <= 0) return;

    const auto& color = deco.focused ? m_theme.focusedBg : m_theme.unfocusedBg;
    int btnSize = 20;
    int spacing = 8;
    int btnY = -height + 6;
    int btnX = deco.width - btnSize - spacing;

    // Close button (rightmost)
    bool closeHover = (m_hoveredView == deco.view && m_hoveredButton == DecoButton::Close);
    renderer->drawRect(
        (float)btnX, (float)btnY, (float)btnSize, (float)btnSize,
        Color(closeHover ? m_theme.buttonHover[0] : color[0],
              closeHover ? m_theme.buttonHover[1] : color[1],
              closeHover ? m_theme.buttonHover[2] : color[2],
              color[3])
    );
    // X symbol
    renderer->drawText("×", (float)(btnX + 5), (float)(btnY + 16), 18.0f,
                       Color(m_theme.textColor[0], m_theme.textColor[1],
                             m_theme.textColor[2], m_theme.textColor[3]));

    // Maximize button
    btnX -= btnSize + spacing;
    bool maxHover = (m_hoveredView == deco.view && m_hoveredButton == DecoButton::Maximize);
    renderer->drawRect(
        (float)btnX, (float)btnY, (float)btnSize, (float)btnSize,
        Color(maxHover ? m_theme.buttonHover[0] : color[0],
              maxHover ? m_theme.buttonHover[1] : color[1],
              maxHover ? m_theme.buttonHover[2] : color[2],
              color[3])
    );
    // Square symbol
    renderer->drawText("□", (float)(btnX + 5), (float)(btnY + 16), 16.0f,
                       Color(m_theme.textColor[0], m_theme.textColor[1],
                             m_theme.textColor[2], m_theme.textColor[3]));

    // Minimize button
    btnX -= btnSize + spacing;
    bool minHover = (m_hoveredView == deco.view && m_hoveredButton == DecoButton::Minimize);
    renderer->drawRect(
        (float)btnX, (float)btnY, (float)btnSize, (float)btnSize,
        Color(minHover ? m_theme.buttonHover[0] : color[0],
              minHover ? m_theme.buttonHover[1] : color[1],
              minHover ? m_theme.buttonHover[2] : color[2],
              color[3])
    );
    // Dash symbol
    renderer->drawText("−", (float)(btnX + 6), (float)(btnY + 16), 18.0f,
                       Color(m_theme.textColor[0], m_theme.textColor[1],
                             m_theme.textColor[2], m_theme.textColor[3]));
}

DecoButton ServerDecorationPlugin::buttonAtPosition(const WindowDecoration& deco, int mx, int my) {
    const int height = m_theme.titleBarHeight;
    if (height <= 0) return DecoButton::None;

    int btnSize = 20;
    int spacing = 8;
    int btnY = deco.y - height + 6;
    int btnX = deco.x + deco.width - btnSize - spacing;

    // Check buttons (right to left)
    if (mx >= btnX && mx <= btnX + btnSize && my >= btnY && my <= btnY + btnSize) {
        return DecoButton::Close;  // Close
    }

    btnX -= btnSize + spacing;
    if (mx >= btnX && mx <= btnX + btnSize && my >= btnY && my <= btnY + btnSize) {
        return DecoButton::Maximize;  // Maximize
    }

    btnX -= btnSize + spacing;
    if (mx >= btnX && mx <= btnX + btnSize && my >= btnY && my <= btnY + btnSize) {
        return DecoButton::Minimize;  // Minimize
    }

    return DecoButton::None;
}

void ServerDecorationPlugin::handleCloseClick(void* view) {
    if (!view || !m_api) return;
    printf("[ServerDecoration] Close button clicked for window %p\n", view);
    m_api->closeView(static_cast<View*>(view));
}

void ServerDecorationPlugin::handleMaximizeClick(void* view) {
    if (!view || !m_api) return;
    printf("[ServerDecoration] Maximize button clicked for window %p\n", view);
    // Toggle maximize through the CompositorAPI (real window state), then
    // mirror the flag in decoration state for rendering.
    m_api->toggleMaximizeView(static_cast<View*>(view));
    auto it = m_decorations.find(view);
    if (it != m_decorations.end()) {
        it->second.deco.maximized = !it->second.deco.maximized;
    }
    m_api->scheduleRedraw();
}

void ServerDecorationPlugin::handleMinimizeClick(void* view) {
    if (!view || !m_api) return;
    printf("[ServerDecoration] Minimize button clicked for window %p\n", view);

    // Minimize through the CompositorAPI (routes via the view's
    // nativeHandle). Previously this passed the C++ View* directly to
    // the C bridge, which expects the C-side wrapper struct.
    m_api->minimizeView(static_cast<View*>(view));

    // Update decoration state
    auto it = m_decorations.find(view);
    if (it != m_decorations.end()) {
        it->second.deco.minimized = true;
    }

    m_api->scheduleRedraw();
}

// Plugin factory
Plugin* create_server_decoration_plugin() {
    return new ServerDecorationPlugin();
}

} // namespace havel
