#include "WindowRuleManager.hpp"

#include <wm/View.hpp>

#include <algorithm>
#include <cctype>

namespace havel {

namespace {

// Case-insensitive substring search. The rule criteria are matched this
// way so "foot" catches "foot-terminal" and "Preferences" catches
// "Project Preferences".
bool containsFold(const std::string& haystack, const std::string& needle) {
    if (needle.empty() || haystack.size() < needle.size()) return false;
    auto it = std::search(
        haystack.begin(), haystack.end(), needle.begin(), needle.end(),
        [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) ==
                   std::tolower(static_cast<unsigned char>(b));
        });
    return it != haystack.end();
}

// FNV-1a: the criteria hash that identifies a rule.
uint64_t fnv1a(const std::string& data) {
    uint64_t hash = 1469598103934665603ULL;
    for (char c : data) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

std::string toHex(uint64_t value) {
    static const char* digits = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<size_t>(i)] = digits[value & 0xF];
        value >>= 4;
    }
    return out;
}

}  // namespace

std::string WindowRule::criteriaKey() const {
    // The criteria identify the rule. The app id and the title are folded
    // (they match case-insensitively), the class and the role are exact.
    std::string raw;
    raw.reserve(appId.size() + title.size() + cls.size() + role.size() + 3);
    for (char c : appId) raw.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    raw.push_back('\x1f');
    for (char c : title) raw.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    raw.push_back('\x1f');
    raw += cls;
    raw.push_back('\x1f');
    raw += role;
    return "r-" + toHex(fnv1a(raw));
}

bool WindowRule::hasCriteria() const {
    return !appId.empty() || !title.empty() || !cls.empty() || !role.empty();
}

std::string WindowRuleManager::identityKey(const std::string& appId,
                                           const std::string& title) {
    // The identity of a window: the app id and the title. Two windows with
    // the same identity are the same window as far as the remembered
    // settings are concerned.
    return appId + "\x1f" + title;
}

WindowRule WindowRuleManager::addRule(WindowRule rule) {
    if (rule.id.empty()) {
        rule.id = rule.criteriaKey();
    }
    for (WindowRule& existing : m_rules) {
        if (existing.id == rule.id) {
            existing = rule;
            return existing;
        }
    }
    m_rules.push_back(rule);
    return rule;
}

bool WindowRuleManager::removeRule(const std::string& id) {
    if (id.empty()) return false;
    auto it = std::remove_if(m_rules.begin(), m_rules.end(),
                             [&id](const WindowRule& rule) {
                                 return rule.id == id;
                             });
    if (it == m_rules.end()) return false;
    m_rules.erase(it, m_rules.end());
    return true;
}

void WindowRuleManager::clearRules() {
    m_rules.clear();
}

const WindowRule* WindowRuleManager::ruleById(const std::string& id) const {
    for (const WindowRule& rule : m_rules) {
        if (rule.id == id) return &rule;
    }
    return nullptr;
}

std::vector<const WindowRule*> WindowRuleManager::matching(
    const std::string& appId, const std::string& title,
    const std::string& cls, const std::string& role) const {
    std::vector<const WindowRule*> result;
    for (const WindowRule& rule : m_rules) {
        if (!rule.hasCriteria()) continue;
        // Every criterion the rule carries has to match.
        if (!rule.appId.empty() && !containsFold(appId, rule.appId)) continue;
        if (!rule.title.empty() && !containsFold(title, rule.title)) continue;
        if (!rule.cls.empty() && rule.cls != cls) continue;
        if (!rule.role.empty() && rule.role != role) continue;
        result.push_back(&rule);
    }
    return result;
}

bool WindowRuleManager::matches(const View& view) const {
    return !matching(view.appId(), view.title(), view.className(),
                      view.role()).empty();
}

WindowRuleSettings WindowRuleManager::resolve(const View& view) const {
    WindowRuleSettings settings;
    std::vector<const WindowRule*> rules =
        matching(view.appId(), view.title(), view.className(), view.role());
    if (rules.empty()) {
        // No rule manages this window: its remembered settings do not
        // apply either.
        return settings;
    }

    // The remembered settings of the window come first...
    WindowRuleSettings rememberedSettings;
    if (remembered(view, &rememberedSettings)) {
        settings = rememberedSettings;
    }

    // ...the forced values of the matching rules on top.
    for (const WindowRule* rule : rules) {
        if (rule->forceFloating) {
            settings.hasFloating = true;
            settings.floating = rule->floating;
        }
        if (rule->forceWidth) {
            settings.hasWidth = true;
            settings.width = rule->width;
        }
        if (rule->forceHeight) {
            settings.hasHeight = true;
            settings.height = rule->height;
        }
        if (rule->forceX) {
            settings.hasX = true;
            settings.x = rule->x;
        }
        if (rule->forceY) {
            settings.hasY = true;
            settings.y = rule->y;
        }
        if (rule->forceWorkspace) {
            settings.hasWorkspace = true;
            settings.workspace = rule->workspace;
        }
    }
    return settings;
}

void WindowRuleManager::remember(const View& view,
                                 const WindowRuleSettings& settings) {
    if (settings.empty()) return;
    m_remembered[identityKey(view.appId(), view.title())] = settings;
}

bool WindowRuleManager::remembered(const View& view,
                                   WindowRuleSettings* out) const {
    auto it = m_remembered.find(identityKey(view.appId(), view.title()));
    if (it == m_remembered.end()) return false;
    if (out) *out = it->second;
    return true;
}

}  // namespace havel
