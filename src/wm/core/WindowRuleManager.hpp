// WindowRuleManager - window rules: match windows and force their settings.
//
// A rule matches a window by app id, title, class (X11 WM_CLASS) or role
// (X11 WM_WINDOW_ROLE) and forces floating, size, position and workspace.
// The rules are applied when a window appears, so a game, a dialog or a
// utility window lands where the user asked for it.
//
// The manager also remembers the settings of the windows it manages, so a
// window that comes back (same app id and title) starts from the settings
// it had - the parts no rule forces.

#pragma once

#include <wm/Types.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace havel {

class View;

// One window rule.
//
// Match: every criterion the rule carries has to match the window (AND).
// An empty criterion is not used. app_id and title match case-insensitively
// as a substring ("foot" matches "foot-terminal"), class and role match
// exactly - they are the X11 WM_CLASS and WM_WINDOW_ROLE values.
//
// Force: the settings the rule imposes on a matching window. A setting the
// rule does not force is left alone.
struct WindowRule {
    std::string id;
    std::string appId;
    std::string title;
    std::string cls;
    std::string role;

    bool forceFloating = false;
    bool floating = true;

    bool forceWidth = false;
    int width = 0;
    bool forceHeight = false;
    int height = 0;

    bool forceX = false;
    int x = 0;
    bool forceY = false;
    int y = 0;

    bool forceWorkspace = false;
    uint32_t workspace = 0;

    // Identity of the match criteria: two rules with the same criteria are
    // the same rule, so re-running a config replaces the rule instead of
    // stacking a second copy of it.
    std::string criteriaKey() const;

    // True when the rule carries at least one match criterion. A rule
    // without criteria would match every window.
    bool hasCriteria() const;
};

// The settings that apply to one window: the remembered per-window
// settings with the forced values of the matching rules on top.
struct WindowRuleSettings {
    bool hasFloating = false;
    bool floating = false;
    bool hasWidth = false;
    int width = 0;
    bool hasHeight = false;
    int height = 0;
    bool hasX = false;
    int x = 0;
    bool hasY = false;
    int y = 0;
    bool hasWorkspace = false;
    uint32_t workspace = 0;

    bool empty() const {
        return !hasFloating && !hasWidth && !hasHeight &&
               !hasX && !hasY && !hasWorkspace;
    }
};

// Window rules: match windows by app id, title, class or role and force
// floating, size, position and workspace.
class WindowRuleManager {
public:
    // Rule store. addRule replaces the rule with the same id - a rule
    // without an id gets one derived from its match criteria, so it
    // replaces the rule with the same criteria. Returns the stored rule.
    WindowRule addRule(WindowRule rule);
    bool removeRule(const std::string& id);
    void clearRules();

    const std::vector<WindowRule>& rules() const { return m_rules; }
    const WindowRule* ruleById(const std::string& id) const;

    // The rules matching the given window attributes, in the order the
    // rules were added.
    std::vector<const WindowRule*> matching(const std::string& appId,
                                            const std::string& title,
                                            const std::string& cls,
                                            const std::string& role) const;

    // True when at least one rule matches the window.
    bool matches(const View& view) const;

    // The settings that apply to the window: the remembered per-window
    // settings first, the forced values of the matching rules on top. The
    // remembered settings only count when a rule matches the window.
    WindowRuleSettings resolve(const View& view) const;

    // Remember the settings of a window (per app id and title) so the
    // next window with the same identity gets them back.
    void remember(const View& view, const WindowRuleSettings& settings);

    // The remembered settings of the window's identity, if any.
    bool remembered(const View& view, WindowRuleSettings* out) const;

    // The identity of a window: app id and title.
    static std::string identityKey(const std::string& appId,
                                   const std::string& title);

private:
    std::vector<WindowRule> m_rules;
    std::unordered_map<std::string, WindowRuleSettings> m_remembered;
};

} // namespace havel
