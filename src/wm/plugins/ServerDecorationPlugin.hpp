#pragma once

#include <wm/plugins/Plugin.hpp>
#include <wm/render/OverlayRenderer.hpp>
#include <unordered_map>
#include <string>
#include <array>

namespace havel {

/**
 * Server-side window decoration
 * Provides title bars, borders, and window controls
 */
// Decoration theme: the colours and sizes the decorations are drawn
// with. Every field is a runtime value: a script restyles the
// decorations while the compositor runs.
//
//   plugin_config("server_decoration", "focusedColor", "0.1,0.2,0.3,1")
//
// Colours are "r,g,b,a" floats in 0..1, the sizes are pixels.
struct DecorationTheme {
    int titleBarHeight = 32;
    int borderWidth = 1;
    int fontSize = 14;
    int shadowOffsetX = 4;
    int shadowOffsetY = 8;
    int shadowBlur = 16;
    bool shadow = true;
    bool titleBar = true;
    bool buttons = true;

    std::array<float, 4> focusedBg   = {0.2f, 0.3f, 0.4f, 1.0f};
    std::array<float, 4> unfocusedBg = {0.15f, 0.15f, 0.2f, 1.0f};
    std::array<float, 4> textColor   = {1.0f, 1.0f, 1.0f, 1.0f};
    std::array<float, 4> buttonHover = {0.4f, 0.4f, 0.5f, 1.0f};
    std::array<float, 4> shadowColor = {0.0f, 0.0f, 0.0f, 0.4f};
};

struct WindowDecoration {
    void* view = nullptr;              // Opaque view pointer
    std::string title;                 // Window title
    bool focused = false;              // Is window focused
    bool maximized = false;            // Is window maximized
    bool minimized = false;            // Is window minimized
    bool fullscreen = false;           // Is window fullscreen
    int x = 0, y = 0;                  // Window position on screen
    int width = 0, height = 0;         // Window size
    uint32_t workspace = 0;            // Workspace ID

    // For maximize restore
    int view_start_x = 0, view_start_y = 0;
    int view_start_w = 0, view_start_h = 0;
};

/**
 * Button types for window decorations
 */
enum class DecoButton {
    None = 0,
    Close,
    Maximize,
    Minimize
};

/**
 * Server-Side Decoration Plugin
 *
 * Draws the title bar, the border and the shadow of every window.
 *
 * The decorations are drawn into a subtree of the window's own scene
 * node (below the client surface), not into the overlay layer:
 *   - they stack with their window, so a window above covers the
 *     decorations of the window below, like the window itself
 *   - they never cover the client's content (the shadow and the border
 *     are drawn outside the client area)
 *   - they follow the window while it moves, because they live in the
 *     window's scene node
 *
 * Features:
 * - Title bar with window title
 * - Close, maximize, minimize buttons
 * - Visual focus indication
 * - Border around windows
 *
 * Keybindings:
 * - None (decorations are always visible)
 */
class ServerDecorationPlugin : public Plugin {
public:
    const char* name() const override { return "server_decoration"; }
    const char* version() const override { return "0.2.0"; }

    void init(CompositorAPI* api) override;
    void fini() override;
    void loadConfig(const std::string& configPath) override;

    bool onKey(const KeyEvent& event) override;
    void onOutputFrame(const OutputFrameEvent& event) override;
    void onViewMap(const ViewEvent& event) override;
    void onViewUnmap(const ViewEvent& event) override;
    void onViewDestroy(const ViewEvent& event) override;
    void renderOverlay(void* renderer) override;
    void onMouseMotion(int x, int y) override;
    bool onMouseButton(uint32_t button, bool pressed, int x, int y) override;

private:
    CompositorAPI* m_api = nullptr;

    // One entry per window: the decoration state, the subtree the
    // decorations are drawn into and the signature of what is drawn.
    struct Decoration {
        WindowDecoration deco;
        wlr_scene_tree_t* tree = nullptr;
        uint64_t sig = ~0ull;
    };
    std::unordered_map<void*, Decoration> m_decorations;

    // The theme the decorations are drawn with. A script changes it
    // through plugin_config("server_decoration", key, value).
    DecorationTheme m_theme;
    // Bumped whenever the theme changes: every decoration is redrawn.
    uint64_t m_themeVersion = 1;

    void* m_hoveredView = nullptr;           // View under mouse
    DecoButton m_hoveredButton = DecoButton::None;  // Currently hovered button
    int m_mouseX = 0, m_mouseY = 0;          // Last mouse position

    uint64_t decorationSignature(const WindowDecoration& deco) const;
    void redrawDecoration(OverlayRenderer* renderer, void* viewPtr,
                          Decoration& entry, uint64_t sig);
    void destroyDecorationTree(Decoration& entry);
    bool inTitleBar(const WindowDecoration& deco, int mx, int my) const;

    void renderTitleBar(OverlayRenderer* renderer, const WindowDecoration& deco);
    void renderShadow(OverlayRenderer* renderer, const WindowDecoration& deco);
    void renderBorder(OverlayRenderer* renderer, const WindowDecoration& deco);
    void renderButtons(OverlayRenderer* renderer, const WindowDecoration& deco);

    void handleCloseClick(void* view);
    void handleMaximizeClick(void* view);
    void handleMinimizeClick(void* view);

    DecoButton buttonAtPosition(const WindowDecoration& deco, int mx, int my);
};

// Plugin factory
Plugin* create_server_decoration_plugin();

} // namespace havel
