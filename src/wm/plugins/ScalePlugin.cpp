// Scale Plugin - Present Windows overview
//
// Shows every window of the active workspace in a scaled grid that covers
// the output under the cursor. The grid is searchable (typing filters by
// window title / app id), a window can be dragged onto a workspace cell to
// move it to that workspace, and closing the overview animates the windows
// back into the positions and sizes they had before.
//
// Keybindings:
// - Meta+S: toggle the overview (configurable)
// - printable keys: filter the windows by title / app id
// - Backspace: delete a filter character
// - arrows (and hjkl while no filter is typed): move the selection
// - Enter: focus the selected window and close
// - Escape: clear the filter, or close when it is already empty
// - drag a window onto a workspace cell: move it to that workspace
//
// Scriptable (IPC "plugin_command"):
//   toggle | open | close | select | search <text> | move <workspace>

#include <wm/plugins/Plugin.hpp>
#include <wm/plugins/CompositorAPI.hpp>
#include <wm/plugins/PluginConfig.hpp>
#include <wm/render/OverlayRenderer.hpp>
#include <wm/View.hpp>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace havel {

namespace {

// Modifier bits as the compositor reports them (xkbcommon layout).
constexpr uint32_t kModCtrl = 1u << 2;
constexpr uint32_t kModAlt  = 1u << 3;
constexpr uint32_t kModLogo = 1u << 6;

// Linux evdev button code for the left button.
constexpr uint32_t kBtnLeft = 0x110;

std::string lowerCase(const std::string& text) {
    std::string out = text;
    for (char& c : out) c = (char)std::tolower((unsigned char)c);
    return out;
}

bool matchesQuery(const std::string& text, const std::string& query) {
    if (query.empty()) return true;
    return lowerCase(text).find(lowerCase(query)) != std::string::npos;
}

std::string truncate(const std::string& text, size_t maxChars) {
    if (text.size() <= maxChars) return text;
    if (maxChars <= 3) return text.substr(0, maxChars);
    return text.substr(0, maxChars - 3) + "...";
}

} // namespace

/**
 * One window in the present-windows grid.
 */
struct ScaleSlot {
    View* view = nullptr;
    uint64_t id = 0;
    std::string appId;
    std::string title;
    // Real geometry, captured before the overview moved the window.
    int origX = 0, origY = 0, origW = 0, origH = 0;
    float origOpacity = 1.0f;
    // Slot geometry in scene coordinates.
    int x = 0, y = 0, w = 0, h = 0;
    bool focused = false;
    bool matches = true;
};

/**
 * Scale Plugin - Present Windows overview
 *
 * Every window of the active workspace is moved into a grid that covers
 * the output under the cursor. Typing filters the grid by window title or
 * app id, a window can be dragged onto a workspace cell to move it there,
 * and closing the overview animates the windows back into the positions
 * they had before.
 */
class ScalePlugin : public Plugin {
public:
    const char* name() const override { return "scale"; }
    const char* version() const override { return "0.4.0"; }

    void init(CompositorAPI* api) override {
        m_api = api;
        m_active = false;
        m_selected = -1;
        printf("[ScalePlugin] Initialized (present windows)\n");
    }

    void fini() override {
        if (m_active) {
            closeOverview();
        }
        printf("[ScalePlugin] Finalized\n");
        m_api = nullptr;
    }

    void loadConfig(const std::string& configPath) override {
        (void)configPath;
        auto& config = PluginConfig::getInstance();

        m_scaleFactor = config.getFloatValue("scale", "scaleFactor", 0.75f);
        if (m_scaleFactor <= 0.1f || m_scaleFactor > 1.0f) m_scaleFactor = 0.75f;
        m_gridSpacing = config.getIntValue("scale", "gridSpacing", 40);
        if (m_gridSpacing < 4) m_gridSpacing = 4;
        std::string strip = config.getValue("scale", "showWorkspaceStrip", "true");
        m_showWorkspaceStrip = (strip == "true" || strip == "1");

        std::string highlight = config.getValue("scale", "highlightColor", "1.0,1.0,1.0,1.0");
        sscanf(highlight.c_str(), "%f,%f,%f,%f",
               &m_highlightColor[0], &m_highlightColor[1],
               &m_highlightColor[2], &m_highlightColor[3]);

        // Configurable toggle binding (default Meta+S)
        uint32_t mods = 0, sym = 0;
        if (config.getKeybindingParsed("scale", &mods, &sym)) {
            m_bindingMods = mods;
            m_bindingKeysym = sym;
            printf("[ScalePlugin] Toggle binding from config: mods=0x%x keysym=0x%x\n",
                   mods, sym);
        }

        printf("[ScalePlugin] Config loaded (scale=%.2f, spacing=%d, workspace-strip=%s)\n",
               m_scaleFactor, m_gridSpacing, m_showWorkspaceStrip ? "on" : "off");
    }

    // A window that maps or dies while the overview is open invalidates
    // the grid: rebuild it so the overview always matches the workspace.
    void onViewMap(const ViewEvent& event) override {
        (void)event;
        if (m_active) rebuild();
    }

    void onViewDestroy(const ViewEvent& event) override {
        (void)event;
        if (m_active) rebuild();
    }

    bool onKey(const KeyEvent& event) override {
        if (!m_active) {
            // Configurable toggle binding (default Meta+S); exact modifier
            // match so stray held modifiers don't shadow or trigger it
            if (event.pressed && event.modifiers == m_bindingMods &&
                event.keysym == m_bindingKeysym) {
                openOverview();
                return true;
            }
            return false;
        }

        if (!event.pressed) return false;

        switch (event.keysym) {
            case XKB_KEY_Escape:
                // The first Escape clears the filter, the next one closes.
                if (!m_query.empty()) {
                    setQuery("");
                } else {
                    closeOverview();
                }
                return true;

            case XKB_KEY_Return:
            case XKB_KEY_KP_Enter:
                selectFocused();
                return true;

            case XKB_KEY_Up:
                moveSelection(0, -1);
                return true;

            case XKB_KEY_Down:
                moveSelection(0, 1);
                return true;

            case XKB_KEY_Left:
                moveSelection(-1, 0);
                return true;

            case XKB_KEY_Right:
                moveSelection(1, 0);
                return true;

            case XKB_KEY_BackSpace:
                if (!m_query.empty()) {
                    setQuery(m_query.substr(0, m_query.size() - 1));
                }
                return true;

            default:
                break;
        }

        // hjkl navigate only while nothing is typed: once a filter is
        // active every printable key belongs to the filter.
        if (m_query.empty()) {
            switch (event.keysym) {
                case XKB_KEY_k: moveSelection(0, -1); return true;
                case XKB_KEY_j: moveSelection(0, 1); return true;
                case XKB_KEY_h: moveSelection(-1, 0); return true;
                case XKB_KEY_l: moveSelection(1, 0); return true;
                default: break;
            }
        }

        // Plain typing goes into the filter. Modified keys stay available
        // for the compositor (Ctrl/Meta/Alt combinations are not text).
        if (event.modifiers & (kModCtrl | kModAlt | kModLogo)) return false;
        if (event.utf8[0] != '\0') {
            setQuery(m_query + event.utf8);
            return true;
        }
        return false;
    }

    // ---- Pointer: drag a window onto a workspace cell -----------------
    void onMouseMotion(int x, int y) override {
        if (!m_active) return;
        if (m_dragging) {
            followDrag(x, y);
        }
    }

    bool onMouseButton(uint32_t button, bool pressed, int x, int y) override {
        if (!m_active || button != kBtnLeft) return false;

        if (pressed) {
            int index = slotAt(x, y);
            if (index < 0) return false;
            m_selected = index;
            m_dragging = true;
            m_dragIndex = index;
            m_dragOffsetX = x - m_slots[index].x;
            m_dragOffsetY = y - m_slots[index].y;
            m_dropTarget = -1;
            return true;
        }

        if (!m_dragging) return false;
        m_dragging = false;
        int target = m_dropTarget;
        m_dropTarget = -1;
        dropWindow(m_dragIndex, target);
        return true;
    }

    // ---- Scriptable control -------------------------------------------
    bool onCommand(const std::string& cmd, const std::string& arg) override {
        if (cmd == "toggle") {
            if (m_active) {
                closeOverview();
            } else {
                openOverview();
            }
            return true;
        }
        if (cmd == "open") {
            if (!m_active) openOverview();
            return true;
        }
        if (cmd == "close" || cmd == "cancel") {
            if (m_active) closeOverview();
            return true;
        }
        if (cmd == "search") {
            if (!m_active) openOverview();
            setQuery(arg);
            return true;
        }
        if (cmd == "select") {
            if (!m_active) openOverview();
            selectFocused();
            return true;
        }
        if (cmd == "move") {
            if (!m_active) openOverview();
            int target = std::atoi(arg.c_str());
            if (target < 0 || (uint32_t)target >= m_api->getWorkspaceCount()) return false;
            moveSelectedTo((uint32_t)target);
            return true;
        }
        return false;
    }

private:
    CompositorAPI* m_api = nullptr;
    bool m_active = false;
    int m_selected = -1;
    std::string m_query;

    std::vector<ScaleSlot> m_slots;
    // Output the overview covers (scene coordinates).
    int m_outputIndex = 0;
    Rect m_outputRect;
    // One cell per workspace, the drop targets for the drag gesture.
    std::vector<Rect> m_workspaceCells;
    // Workspace the overview was opened for.
    uint32_t m_workspace = 0;

    // Output boxes seen during the overlay passes. The compositor only
    // exposes the output it is currently drawing for, so the plugin keeps
    // them all and picks the one under the cursor when it opens.
    struct OutputBox {
        int index = 0;
        Rect rect;
        bool primary = false;
    };
    std::vector<OutputBox> m_outputs;

    // Drag state.
    bool m_dragging = false;
    int m_dragIndex = -1;
    int m_dragOffsetX = 0;
    int m_dragOffsetY = 0;
    int m_dropTarget = -1;

    // Toggle binding (overridable via config "keybinding", default Meta+S)
    uint32_t m_bindingMods = 1u << 6;  // Mod4 (Meta/Logo)
    uint32_t m_bindingKeysym = XKB_KEY_s;

    float m_scaleFactor = 0.75f;
    int m_gridSpacing = 40;
    bool m_showWorkspaceStrip = true;
    float m_highlightColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};

    // ---- Opening / closing --------------------------------------------
    void openOverview() {
        if (m_active) return;

        m_workspace = m_api->getActiveWorkspace();
        if (!pickOutput()) {
            printf("[ScalePlugin] No output for the overview, not shown\n");
            return;
        }
        m_query.clear();
        m_selected = -1;
        m_dragging = false;
        m_dragIndex = -1;
        m_dropTarget = -1;

        collectWindows();
        if (m_slots.empty()) {
            printf("[ScalePlugin] No windows in the workspace, overview not shown\n");
            return;
        }

        layoutGrid();
        m_active = true;
        applySlots();

        printf("[ScalePlugin] overview-begin windows=%zu output=%dx%d workspace=%u\n",
               m_slots.size(), m_outputRect.w, m_outputRect.h, m_workspace);
        for (size_t i = 0; i < m_slots.size(); i++) {
            const ScaleSlot& slot = m_slots[i];
            printf("[ScalePlugin] slot index=%zu id=%llu title=\"%s\" slot=%d,%d,%dx%d orig=%d,%d,%dx%d\n",
                   i, (unsigned long long)slot.id, slot.title.c_str(),
                   slot.x, slot.y, slot.w, slot.h,
                   slot.origX, slot.origY, slot.origW, slot.origH);
        }
        for (size_t i = 0; i < m_workspaceCells.size(); i++) {
            const Rect& cell = m_workspaceCells[i];
            printf("[ScalePlugin] workspace-strip workspace=%zu rect=%d,%d,%dx%d\n",
                   i, cell.x, cell.y, cell.w, cell.h);
        }
    }

    void rebuild() {
        if (!m_active) return;
        // The windows keep the geometry the overview gave them; the real
        // geometry stays the one captured when the overview opened.
        std::vector<ScaleSlot> previous = m_slots;
        collectWindows();
        for (ScaleSlot& slot : m_slots) {
            for (const ScaleSlot& old : previous) {
                if (old.view == slot.view) {
                    slot.origX = old.origX;
                    slot.origY = old.origY;
                    slot.origW = old.origW;
                    slot.origH = old.origH;
                    slot.origOpacity = old.origOpacity;
                    break;
                }
            }
        }
        layoutGrid();
        applySlots();
        applyFilter();
    }

    void closeOverview() {
        if (!m_active) return;
        int animating = 0;
        size_t restored = restoreSlots(nullptr, &animating);
        finishOverview(restored, animating);
    }

    // Restore the real geometry of every window. The window in `except`
    // keeps its geometry: it is being moved to another workspace, which
    // places it there itself. Returns the number of restored windows,
    // `animating` gets the number of windows the compositor animates
    // back.
    size_t restoreSlots(View* except, int* animating) {
        size_t restored = 0;
        int running = 0;
        for (ScaleSlot& slot : m_slots) {
            if (!slot.view) continue;
            if (slot.view != except) {
                m_api->setViewPosition(slot.view, slot.origX, slot.origY);
                m_api->setViewSize(slot.view, slot.origW, slot.origH);
                restored++;
            }
            m_api->setViewOpacity(slot.view, slot.origOpacity);
        }
        // The compositor reports the running animations: the restore has
        // to animate the windows back, not snap them.
        for (const ScaleSlot& slot : m_slots) {
            if (slot.view && m_api->isViewAnimating(slot.view)) running++;
        }
        printf("[ScalePlugin] restore windows=%zu animating=%d\n", restored, running);
        if (animating) *animating = running;
        return restored;
    }

    // Close the overview after the windows were restored.
    void finishOverview(size_t restored, int animated) {
        m_slots.clear();
        m_workspaceCells.clear();
        m_active = false;
        m_selected = -1;
        m_dragging = false;
        m_dragIndex = -1;
        m_dropTarget = -1;
        m_query.clear();
        printf("[ScalePlugin] overview-end restored=%zu animated=%d\n", restored, animated);
    }

    // ---- Window collection and layout ---------------------------------
    void collectWindows() {
        m_slots.clear();
        uint32_t ws = m_api->getActiveWorkspace();
        auto views = m_api->getViewsInWorkspace(ws);
        View* focused = m_api->getFocusedView();

        for (View* view : views) {
            if (!view || !view->isMapped()) continue;

            ScaleSlot slot;
            slot.view = view;
            slot.id = view->windowId();
            slot.appId = m_api->getViewAppId(view);
            slot.title = m_api->getViewTitle(view);
            // The real on-screen geometry: a floating window is placed by
            // the compositor, so its logical geometry is not where it
            // sits. The overview has to put it back exactly there.
            if (!m_api->getViewScreenGeometry(view, &slot.origX, &slot.origY,
                                              &slot.origW, &slot.origH)) {
                slot.origX = m_api->getViewX(view);
                slot.origY = m_api->getViewY(view);
                slot.origW = m_api->getViewWidth(view);
                slot.origH = m_api->getViewHeight(view);
            }
            slot.origOpacity = m_api->getViewOpacity(view);
            slot.focused = (view == focused);
            // A window without a committed buffer has no size to scale:
            // it cannot take part in the grid.
            if (slot.origW <= 0 || slot.origH <= 0) continue;
            m_slots.push_back(slot);
        }

        // The focused window comes first, the rest keep the workspace
        // order, so the selection starts on the window the user is on.
        for (size_t i = 0; i < m_slots.size(); i++) {
            if (m_slots[i].focused) {
                std::swap(m_slots[0], m_slots[i]);
                break;
            }
        }
        m_selected = m_slots.empty() ? -1 : 0;
    }

    void layoutGrid() {
        const int margin = 24;
        const int headerH = 38;
        const int stripH = 56;
        const int titleH = 22;

        // Workspace strip (the drag targets) sits between the header and
        // the window grid.
        m_workspaceCells.clear();
        int stripTop = m_outputRect.y + margin + headerH;
        if (m_showWorkspaceStrip) {
            uint32_t count = m_api->getWorkspaceCount();
            int cellW = 96;
            int gap = 8;
            int totalW = (int)count * cellW + ((int)count - 1) * gap;
            int x0 = m_outputRect.x + (m_outputRect.w - totalW) / 2;
            for (uint32_t i = 0; i < count; i++) {
                m_workspaceCells.push_back(
                    Rect{x0 + (int)i * (cellW + gap), stripTop, cellW, stripH});
            }
        }

        int gridTop = stripTop + (m_showWorkspaceStrip ? stripH + 12 : 0);
        int gridBottom = m_outputRect.y + m_outputRect.h - margin;
        int gridHeight = std::max(1, gridBottom - gridTop);

        size_t count = m_slots.size();
        int cols = (int)std::ceil(std::sqrt((double)count));
        cols = std::max(1, std::min(cols, (int)count));
        int rows = (int)((count + cols - 1) / cols);

        int cellW = (m_outputRect.w - 2 * margin - (cols - 1) * m_gridSpacing) / cols;
        int cellH = (gridHeight - (rows - 1) * m_gridSpacing) / rows;
        cellW = std::max(1, cellW);
        cellH = std::max(1, cellH);

        for (size_t i = 0; i < count; i++) {
            ScaleSlot& slot = m_slots[i];
            int col = (int)i % cols;
            int row = (int)i / cols;
            int cellX = m_outputRect.x + margin + col * (cellW + m_gridSpacing);
            int cellY = gridTop + row * (cellH + m_gridSpacing);

            // The window keeps its aspect ratio and is never enlarged.
            int availW = std::max(1, (int)(cellW * m_scaleFactor));
            int availH = std::max(1, (int)((cellH - titleH) * m_scaleFactor));
            float scale = 1.0f;
            if (slot.origW > 0 && slot.origH > 0) {
                float fit = std::min((float)availW / (float)slot.origW,
                                     (float)availH / (float)slot.origH);
                scale = std::min(1.0f, fit);
            }
            slot.w = std::max(1, (int)(slot.origW * scale));
            slot.h = std::max(1, (int)(slot.origH * scale));
            slot.x = cellX + (cellW - slot.w) / 2;
            slot.y = cellY + (cellH - titleH - slot.h) / 2;
        }
    }

    void applySlots() {
        for (ScaleSlot& slot : m_slots) {
            if (!slot.view) continue;
            m_api->setViewGeometry(slot.view, slot.x, slot.y, slot.w, slot.h);
        }
    }

    // ---- Search --------------------------------------------------------
    void setQuery(const std::string& query) {
        m_query = query;
        applyFilter();

        int matches = 0;
        for (const ScaleSlot& slot : m_slots) {
            if (slot.matches) matches++;
        }
        // The selection follows the first match.
        for (size_t i = 0; i < m_slots.size(); i++) {
            if (m_slots[i].matches) {
                m_selected = (int)i;
                break;
            }
        }
        printf("[ScalePlugin] search query=\"%s\" matches=%d selected=%d\n",
               m_query.c_str(), matches, m_selected);
    }

    void applyFilter() {
        for (ScaleSlot& slot : m_slots) {
            if (!slot.view) continue;
            slot.matches = matchesQuery(slot.title, m_query) ||
                           matchesQuery(slot.appId, m_query);
            // Non-matching windows stay in place but fade out, so the
            // grid does not jump while the user types.
            m_api->setViewOpacity(slot.view, slot.matches ? slot.origOpacity : 0.05f);
        }
    }

    // ---- Selection -----------------------------------------------------
    void moveSelection(int dx, int dy) {
        if (m_slots.empty()) return;
        int cols = gridColumns();
        int current = m_selected < 0 ? 0 : m_selected;
        int next = current;
        for (int step = 0; step < (int)m_slots.size(); step++) {
            next += dx + dy * cols;
            if (next < 0 || next >= (int)m_slots.size()) return;
            if (m_slots[next].matches) break;
        }
        if (next < 0 || next >= (int)m_slots.size()) return;
        m_selected = next;
        printf("[ScalePlugin] selection=%d title=\"%s\"\n", m_selected,
               m_slots[m_selected].title.c_str());
    }

    int gridColumns() const {
        if (m_slots.empty()) return 1;
        int cols = (int)std::ceil(std::sqrt((double)m_slots.size()));
        return std::max(1, std::min(cols, (int)m_slots.size()));
    }

    void selectFocused() {
        if (m_selected < 0 || m_selected >= (int)m_slots.size()) {
            closeOverview();
            return;
        }
        View* view = m_slots[m_selected].view;
        printf("[ScalePlugin] select index=%d title=\"%s\"\n", m_selected,
               m_slots[m_selected].title.c_str());
        closeOverview();
        if (view) {
            m_api->focusView(view);
        }
    }

    // ---- Drag and drop -------------------------------------------------
    int slotAt(int x, int y) const {
        for (size_t i = 0; i < m_slots.size(); i++) {
            const ScaleSlot& slot = m_slots[i];
            if (!slot.matches) continue;
            if (x >= slot.x && x < slot.x + slot.w &&
                y >= slot.y && y < slot.y + slot.h) {
                return (int)i;
            }
        }
        return -1;
    }

    int workspaceAt(int x, int y) const {
        for (size_t i = 0; i < m_workspaceCells.size(); i++) {
            const Rect& cell = m_workspaceCells[i];
            if (x >= cell.x && x < cell.x + cell.w &&
                y >= cell.y && y < cell.y + cell.h) {
                return (int)i;
            }
        }
        return -1;
    }

    void followDrag(int x, int y) {
        if (m_dragIndex < 0 || m_dragIndex >= (int)m_slots.size()) return;
        ScaleSlot& slot = m_slots[m_dragIndex];
        if (!slot.view) return;
        // The window follows the pointer (no animation: a drag has to
        // track the pointer exactly), the drop target follows the pointer
        // over the workspace strip.
        int nx = x - m_dragOffsetX;
        int ny = y - m_dragOffsetY;
        m_api->setViewGeometry(slot.view, nx, ny, slot.w, slot.h);
        int target = workspaceAt(x, y);
        if (target != m_dropTarget) {
            m_dropTarget = target;
        }
    }

    void dropWindow(int index, int target) {
        if (index < 0 || index >= (int)m_slots.size()) return;
        ScaleSlot& slot = m_slots[index];
        if (!slot.view) return;

        if (target >= 0 && (uint32_t)target < m_api->getWorkspaceCount()) {
            printf("[ScalePlugin] drag-drop index=%d id=%llu title=\"%s\" workspace=%d\n",
                   index, (unsigned long long)slot.id, slot.title.c_str(), target);
            moveWindowToWorkspace(index, (uint32_t)target);
            return;
        }

        // No drop target: the window returns to its slot.
        printf("[ScalePlugin] drag-cancel index=%d id=%llu title=\"%s\"\n",
               index, (unsigned long long)slot.id, slot.title.c_str());
        m_api->setViewGeometry(slot.view, slot.x, slot.y, slot.w, slot.h);
    }

    void moveSelectedTo(uint32_t target) {
        if (m_selected < 0 || m_selected >= (int)m_slots.size()) return;
        printf("[ScalePlugin] move index=%d id=%llu title=\"%s\" workspace=%u\n",
               m_selected, (unsigned long long)m_slots[m_selected].id,
               m_slots[m_selected].title.c_str(), target);
        moveWindowToWorkspace(m_selected, target);
    }

    // Move one window to another workspace and close the overview.
    void moveWindowToWorkspace(int index, uint32_t target) {
        if (index < 0 || index >= (int)m_slots.size()) return;
        ScaleSlot& slot = m_slots[index];
        if (!slot.view) return;

        // Put the window back on its feet before it changes workspace:
        // the target workspace places it itself.
        m_api->setViewGeometry(slot.view, slot.origX, slot.origY,
                               slot.origW, slot.origH);
        int animating = 0;
        size_t restored = restoreSlots(slot.view, &animating);
        m_api->moveViewToWorkspace(slot.view, target);
        finishOverview(restored, animating);
    }

    // ---- Output selection ----------------------------------------------
    // Pick the output under the cursor and remember its box.
    bool pickOutput() {
        double cx = m_api->getCursorX();
        double cy = m_api->getCursorY();

        for (const OutputBox& out : m_outputs) {
            if (cx >= out.rect.x && cx < out.rect.x + out.rect.w &&
                cy >= out.rect.y && cy < out.rect.y + out.rect.h) {
                m_outputIndex = out.index;
                m_outputRect = out.rect;
                return true;
            }
        }
        for (const OutputBox& out : m_outputs) {
            if (out.primary) {
                m_outputIndex = out.index;
                m_outputRect = out.rect;
                return true;
            }
        }
        if (!m_outputs.empty()) {
            m_outputIndex = m_outputs[0].index;
            m_outputRect = m_outputs[0].rect;
            return true;
        }
        // No overlay pass ran yet: fall back to the primary output size.
        int w = m_api->getOutputWidth();
        int h = m_api->getOutputHeight();
        if (w <= 0 || h <= 0) return false;
        m_outputIndex = 0;
        m_outputRect = Rect{0, 0, w, h};
        return true;
    }

    void rememberOutput(const CompositorAPI::OutputTarget& out) {
        for (OutputBox& box : m_outputs) {
            if (box.index == out.index) {
                box.rect = Rect{out.x, out.y, out.w, out.h};
                box.primary = out.primary;
                return;
            }
        }
        m_outputs.push_back(OutputBox{out.index, Rect{out.x, out.y, out.w, out.h}, out.primary});
    }

    // ---- Rendering ------------------------------------------------------
    void renderOverlay(void* rendererPtr) override {
        if (!rendererPtr) return;

        CompositorAPI::OutputTarget out = m_api->currentOutputTarget();
        rememberOutput(out);

        if (!m_active) return;

        // A workspace switch leaves the grid behind: close it and put the
        // windows back where they belong.
        if (m_api->getActiveWorkspace() != m_workspace) {
            closeOverview();
            return;
        }

        // The overview covers one output; skip the other passes.
        if (out.index != m_outputIndex) return;

        OverlayRenderer* renderer = static_cast<OverlayRenderer*>(rendererPtr);

        renderer->drawRect((float)m_outputRect.x, (float)m_outputRect.y,
                           (float)m_outputRect.w, (float)m_outputRect.h,
                           Color(0.0f, 0.0f, 0.0f, 0.65f));

        const int margin = 24;

        // Header: the filter text and the number of matches.
        char header[192];
        int matches = 0;
        for (const ScaleSlot& slot : m_slots) {
            if (slot.matches) matches++;
        }
        snprintf(header, sizeof(header), "Search: %s%s   (%d/%zu windows)",
                 m_query.empty() ? "" : m_query.c_str(),
                 m_query.empty() ? "" : "_",
                 matches, m_slots.size());
        renderer->drawText(header, (float)(m_outputRect.x + margin),
                           (float)(m_outputRect.y + margin + 16), 16.0f,
                           Color(0.92f, 0.92f, 0.95f, 1.0f));

        // Workspace strip: the drop targets.
        for (size_t i = 0; i < m_workspaceCells.size(); i++) {
            const Rect& cell = m_workspaceCells[i];
            bool current = ((uint32_t)i == m_workspace);
            bool dropTarget = (m_dragging && (int)i == m_dropTarget);
            Color bg = dropTarget ? Color(0.25f, 0.45f, 0.30f, 0.95f)
                      : current  ? Color(0.22f, 0.26f, 0.34f, 0.95f)
                                 : Color(0.16f, 0.16f, 0.20f, 0.9f);
            renderer->drawRect((float)cell.x, (float)cell.y,
                               (float)cell.w, (float)cell.h, bg);
            renderer->drawBorder(FloatRect((float)cell.x, (float)cell.y,
                                           (float)cell.w, (float)cell.h),
                                 dropTarget ? Color(0.4f, 0.9f, 0.5f, 1.0f)
                                            : Color(0.45f, 0.45f, 0.5f, 0.7f),
                                 dropTarget ? 3.0f : 1.0f);
            char label[24];
            snprintf(label, sizeof(label), "WS %zu", i + 1);
            renderer->drawTextCentered(label,
                                       (float)(cell.x + cell.w / 2),
                                       (float)(cell.y + cell.h / 2 - 8),
                                       14.0f, Color(0.85f, 0.85f, 0.9f, 1.0f));
        }

        // Window titles and the selection marker.
        for (size_t i = 0; i < m_slots.size(); i++) {
            const ScaleSlot& slot = m_slots[i];
            if (!slot.matches) continue;

            if ((int)i == m_selected) {
                renderer->drawBorder(FloatRect((float)slot.x - 3, (float)slot.y - 3,
                                               (float)slot.w + 6, (float)slot.h + 6),
                                     Color(m_highlightColor[0], m_highlightColor[1],
                                           m_highlightColor[2], m_highlightColor[3]),
                                     3.0f);
            }
            std::string label = slot.appId.empty() ? slot.title : slot.appId;
            if (!slot.title.empty() && slot.title != label) {
                label += " - " + slot.title;
            }
            int maxChars = std::max(8, slot.w / 8);
            renderer->drawText(truncate(label, (size_t)maxChars).c_str(),
                               (float)slot.x, (float)(slot.y + slot.h + 16),
                               13.0f, Color(0.85f, 0.85f, 0.9f, 0.95f));
        }

        // Footer hints.
        const char* hints = "Type to search | Arrows: select | Enter: open | "
                            "Drag to a workspace | Esc: close";
        renderer->drawText(hints, (float)(m_outputRect.x + margin),
                           (float)(m_outputRect.y + m_outputRect.h - margin - 4),
                           13.0f, Color(0.75f, 0.75f, 0.8f, 0.9f));
    }
};

// Plugin factory
Plugin* create_scale_plugin() {
    return new ScalePlugin();
}

} // namespace havel
