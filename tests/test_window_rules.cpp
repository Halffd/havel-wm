// Tests for the window rules: matching a window by app id, title, class
// and role, and the settings a rule forces.
//
// What is tested:
//   - every criterion of a rule has to match (AND), an empty criterion is
//     not used
//   - app id and title match case-insensitively as a substring, class and
//     role match exactly
//   - the forced settings (floating, size, position, workspace) are the
//     ones the rule asks for
//   - the remembered per-window settings come back for a window the rules
//     manage, and a forced value wins over the remembered one
//   - a rule without criteria matches nothing, and adding the same rule
//     twice replaces it
//
// Expected result: every assertion passes and the process exits with 0.

#include <wm/core/WindowRuleManager.hpp>
#include <wm/View.hpp>

#include <cstdio>

using havel::View;
using havel::WindowRule;
using havel::WindowRuleManager;
using havel::WindowRuleSettings;

static int failed = 0;

static void check(bool condition, const char* message) {
    if (!condition) {
        printf("FAILED: %s\n", message);
        failed++;
    }
}

static View makeWindow(const char* appId, const char* title,
                       const char* cls = "", const char* role = "") {
    View view;
    view.setAppId(appId);
    view.setTitle(title);
    view.setClassName(cls);
    view.setRole(role);
    return view;
}

static WindowRule appIdRule(const char* appId) {
    WindowRule rule;
    rule.appId = appId;
    rule.forceFloating = true;
    rule.floating = true;
    return rule;
}

int main() {
    // --- matching ------------------------------------------------------
    {
        WindowRuleManager manager;
        manager.addRule(appIdRule("foot"));

        View terminal = makeWindow("foot", "shell");
        View other = makeWindow("foot-terminal", "shell");
        View unrelated = makeWindow("firefox", "shell");

        check(manager.matches(terminal),
              "a rule with an app id should match that app id");
        check(manager.matches(other),
              "an app id rule should match a longer app id as a substring");
        check(!manager.matches(unrelated),
              "an app id rule should not match another app");
    }

    {
        WindowRuleManager manager;
        WindowRule rule;
        rule.title = "Preferences";
        manager.addRule(rule);

        check(manager.matches(makeWindow("any", "Project Preferences")),
              "a title rule should match a title that contains it");
        check(!manager.matches(makeWindow("any", "Project")),
              "a title rule should not match another title");
    }

    {
        WindowRuleManager manager;
        WindowRule rule;
        rule.cls = "Gimp";
        manager.addRule(rule);

        check(manager.matches(makeWindow("gimp", "title", "Gimp")),
              "a class rule should match the same class");
        check(!manager.matches(makeWindow("gimp", "title", "gimp")),
              "a class rule should match the class exactly");
        check(!manager.matches(makeWindow("gimp", "title")),
              "a class rule should not match a window without a class");
    }

    {
        WindowRuleManager manager;
        WindowRule rule;
        rule.role = "dialog";
        manager.addRule(rule);

        check(manager.matches(makeWindow("app", "title", "App", "dialog")),
              "a role rule should match the same role");
        check(!manager.matches(makeWindow("app", "title", "App", "Dialog")),
              "a role rule should match the role exactly");
    }

    {
        // Every criterion of the rule has to match.
        WindowRuleManager manager;
        WindowRule rule;
        rule.appId = "foot";
        rule.title = "shell";
        rule.cls = "Foot";
        rule.role = "terminal";
        manager.addRule(rule);

        check(manager.matches(makeWindow("foot", "shell", "Foot", "terminal")),
              "a rule should match a window that matches every criterion");
        check(!manager.matches(makeWindow("foot", "shell", "Foot")),
              "a rule should not match when the role differs");
        check(!manager.matches(makeWindow("foot", "other", "Foot", "terminal")),
              "a rule should not match when the title differs");
    }

    {
        // A rule without criteria would match every window: it is
        // rejected, so it matches nothing.
        WindowRuleManager manager;
        WindowRule rule;
        manager.addRule(rule);

        check(!manager.matches(makeWindow("anything", "anything")),
              "a rule without criteria should not match any window");
    }

    // --- forced settings ------------------------------------------------
    {
        WindowRuleManager manager;
        WindowRule rule;
        rule.appId = "game";
        rule.forceFloating = true;
        rule.floating = true;
        rule.forceWidth = true;
        rule.width = 1280;
        rule.forceHeight = true;
        rule.height = 720;
        rule.forceX = true;
        rule.x = 100;
        rule.forceY = true;
        rule.y = 50;
        rule.forceWorkspace = true;
        rule.workspace = 3;
        manager.addRule(rule);

        WindowRuleSettings settings = manager.resolve(makeWindow("game", "Game"));
        check(settings.hasFloating && settings.floating,
              "the rule should force the floating state");
        check(settings.hasWidth && settings.width == 1280,
              "the rule should force the width");
        check(settings.hasHeight && settings.height == 720,
              "the rule should force the height");
        check(settings.hasX && settings.x == 100,
              "the rule should force the x position");
        check(settings.hasY && settings.y == 50,
              "the rule should force the y position");
        check(settings.hasWorkspace && settings.workspace == 3,
              "the rule should force the workspace");
    }

    {
        // A window no rule matches gets no settings at all.
        WindowRuleManager manager;
        manager.addRule(appIdRule("foot"));

        WindowRuleSettings settings = manager.resolve(makeWindow("firefox", "Web"));
        check(settings.empty(),
              "a window without a matching rule should get no settings");
    }

    // --- remembered per-window settings ---------------------------------
    {
        WindowRuleManager manager;
        manager.addRule(appIdRule("game"));

        WindowRuleSettings remembered;
        remembered.hasFloating = true;
        remembered.floating = true;
        remembered.hasWidth = true;
        remembered.width = 900;
        remembered.hasHeight = true;
        remembered.height = 600;
        remembered.hasX = true;
        remembered.x = 42;
        remembered.hasY = true;
        remembered.y = 24;
        remembered.hasWorkspace = true;
        remembered.workspace = 2;

        View game = makeWindow("game", "Game");
        manager.remember(game, remembered);

        WindowRuleSettings settings = manager.resolve(game);
        check(settings.hasWidth && settings.width == 900,
              "the remembered width should come back for the same window");
        check(settings.hasX && settings.x == 42,
              "the remembered position should come back for the same window");
        check(settings.hasWorkspace && settings.workspace == 2,
              "the remembered workspace should come back for the same window");
    }

    {
        // A forced value wins over the remembered one.
        WindowRuleManager manager;
        WindowRule rule = appIdRule("game");
        rule.forceWidth = true;
        rule.width = 1280;
        manager.addRule(rule);

        WindowRuleSettings remembered;
        remembered.hasWidth = true;
        remembered.width = 900;
        View game = makeWindow("game", "Game");
        manager.remember(game, remembered);

        WindowRuleSettings settings = manager.resolve(game);
        check(settings.hasWidth && settings.width == 1280,
              "the forced width should win over the remembered one");
    }

    {
        // The remembered settings belong to one window: another title is
        // another window.
        WindowRuleManager manager;
        manager.addRule(appIdRule("game"));

        WindowRuleSettings remembered;
        remembered.hasWidth = true;
        remembered.width = 900;
        manager.remember(makeWindow("game", "Game"), remembered);

        WindowRuleSettings settings = manager.resolve(makeWindow("game", "Other"));
        check(!settings.hasWidth,
              "the remembered settings should not leak to another window");
    }

    // --- the rule store -------------------------------------------------
    {
        WindowRuleManager manager;
        WindowRule first = appIdRule("foot");
        WindowRule stored = manager.addRule(first);
        check(!stored.id.empty(),
              "a stored rule should get an id");

        WindowRule again = appIdRule("foot");
        again.forceWidth = true;
        again.width = 640;
        manager.addRule(again);
        check(manager.rules().size() == 1,
              "adding the same rule twice should replace it, not duplicate it");
        check(manager.rules()[0].forceWidth && manager.rules()[0].width == 640,
              "the replaced rule should carry the new settings");
    }

    {
        WindowRuleManager manager;
        WindowRule rule = appIdRule("foot");
        rule.id = "my-rule";
        manager.addRule(rule);

        check(manager.ruleById("my-rule") != nullptr,
              "a rule with an explicit id should be found by that id");
        check(manager.removeRule("my-rule"),
              "a rule should be removable by its id");
        check(manager.ruleById("my-rule") == nullptr,
              "a removed rule should be gone");
        check(!manager.removeRule("my-rule"),
              "removing a rule twice should report that it is gone");
    }

    if (failed == 0) {
        printf("window rules: all checks passed\n");
        return 0;
    }
    printf("window rules: %d check(s) failed\n", failed);
    return 1;
}
