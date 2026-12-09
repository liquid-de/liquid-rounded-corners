// SPDX-License-Identifier: GPL-2.0-or-later
//
// Per-window rules: which windows get rounded corners and which get shadows. Shared by the
// effect and its settings page, so both read and write the same kwinrc layout:
//
//   [Effect-liquidroundedcorners]
//   RuleCount=2
//
//   [Effect-liquidroundedcorners][Rule 1]
//   Name=Beacon
//   Property=class        (class | title)
//   Mode=contains         (contains | exact | regex)
//   Pattern=beacon
//   Corners=false
//   Shadow=false
//   CornerRadius=-1       (< 0: the global radius)
//   Enabled=true
//
// Rules are checked in order and the first one that matches decides.
#pragma once

#include <KConfigGroup>

#include <algorithm>

#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace LiquidCorners
{

struct WindowRule
{
    enum class Property {
        Class,
        Title,
    };
    enum class Mode {
        Contains,
        Exact,
        Regex,
    };

    QString name;
    Property property = Property::Class;
    Mode mode = Mode::Contains;
    QString pattern;
    bool corners = false;
    bool shadow = false;
    double cornerRadius = -1; // < 0: use the global CornerRadius
    bool enabled = true;

    // windowClass is KWin's "resourceName resourceClass", e.g. "konsole org.kde.konsole".
    bool matches(const QString &windowClass, const QString &title) const
    {
        if (!enabled || pattern.isEmpty()) {
            return false;
        }
        const QString subject = property == Property::Class ? windowClass : title;
        switch (mode) {
        case Mode::Contains:
            return subject.contains(pattern, Qt::CaseInsensitive);
        case Mode::Exact:
            if (subject.compare(pattern, Qt::CaseInsensitive) == 0) {
                return true;
            }
            // For the class, either half on its own counts too ("konsole" or "org.kde.konsole").
            if (property == Property::Class) {
                const QStringList parts = subject.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                for (const QString &part : parts) {
                    if (part.compare(pattern, Qt::CaseInsensitive) == 0) {
                        return true;
                    }
                }
            }
            return false;
        case Mode::Regex: {
            const QRegularExpression re(pattern, QRegularExpression::CaseInsensitiveOption);
            return re.isValid() && re.match(subject).hasMatch();
        }
        }
        return false;
    }
};

inline QString toString(WindowRule::Property property)
{
    return property == WindowRule::Property::Title ? QStringLiteral("title") : QStringLiteral("class");
}

inline QString toString(WindowRule::Mode mode)
{
    switch (mode) {
    case WindowRule::Mode::Exact:
        return QStringLiteral("exact");
    case WindowRule::Mode::Regex:
        return QStringLiteral("regex");
    case WindowRule::Mode::Contains:
        break;
    }
    return QStringLiteral("contains");
}

inline WindowRule::Property propertyFromString(const QString &s)
{
    return s.compare(QLatin1String("title"), Qt::CaseInsensitive) == 0 ? WindowRule::Property::Title : WindowRule::Property::Class;
}

inline WindowRule::Mode modeFromString(const QString &s)
{
    if (s.compare(QLatin1String("exact"), Qt::CaseInsensitive) == 0) {
        return WindowRule::Mode::Exact;
    }
    if (s.compare(QLatin1String("regex"), Qt::CaseInsensitive) == 0) {
        return WindowRule::Mode::Regex;
    }
    return WindowRule::Mode::Contains;
}

inline WindowRule excludeRule(const QString &name,
                              const QString &pattern,
                              WindowRule::Mode mode = WindowRule::Mode::Contains,
                              WindowRule::Property property = WindowRule::Property::Class,
                              bool enabled = true)
{
    WindowRule rule;
    rule.name = name;
    rule.property = property;
    rule.mode = mode;
    rule.pattern = pattern;
    rule.corners = false;
    rule.shadow = false;
    rule.enabled = enabled;
    return rule;
}

// Windows that draw their own shape, or that would get a shadow around nothing. Popups, menus,
// panels, notifications, the desktop and the lock screen are skipped before any rule is checked.
inline QList<WindowRule> defaultRules()
{
    using Mode = WindowRule::Mode;
    using Property = WindowRule::Property;
    return {
        // LiquidDE
        excludeRule(QStringLiteral("Beacon search"), QStringLiteral("beacon")),
        excludeRule(QStringLiteral("Scouter (draws its own corners and shadow)"), QStringLiteral("org.kde.scouter"), Mode::Exact),
        excludeRule(QStringLiteral("Liquid Settings (draws its own corners and shadow)"), QStringLiteral("org.kde.liquidsettings"), Mode::Exact),
        // Plasma
        excludeRule(QStringLiteral("Plasma shell"), QStringLiteral("plasmashell")),
        excludeRule(QStringLiteral("KRunner"), QStringLiteral("krunner")),
        // Other shell-like apps
        excludeRule(QStringLiteral("Yakuake (drop-down terminal)"), QStringLiteral("yakuake")),
        excludeRule(QStringLiteral("Albert launcher"), QStringLiteral("albert"), Mode::Exact),
        excludeRule(QStringLiteral("Ulauncher"), QStringLiteral("ulauncher"), Mode::Exact),
        excludeRule(QStringLiteral("Conky"), QStringLiteral("conky")),
        excludeRule(QStringLiteral("Xwayland Video Bridge (invisible window)"), QStringLiteral("xwaylandvideobridge")),
        // Suggestions, off until turned on
        excludeRule(QStringLiteral("Steam games (windowed)"), QStringLiteral("^steam_app_"), Mode::Regex, Property::Class, false),
        excludeRule(QStringLiteral("Picture-in-Picture video"), QStringLiteral("Picture-in-Picture"), Mode::Exact, Property::Title, false),
    };
}

inline QString ruleGroupName(int index)
{
    return QStringLiteral("Rule %1").arg(index + 1);
}

inline QList<WindowRule> readRules(const KConfigGroup &effectGroup)
{
    if (!effectGroup.hasKey("RuleCount")) {
        // Never configured: the defaults, plus anything from the older ExcludeClasses key.
        QList<WindowRule> rules = defaultRules();
        const QStringList excluded = effectGroup.readEntry("ExcludeClasses", QStringList());
        for (const QString &cls : excluded) {
            const bool known = std::any_of(rules.cbegin(), rules.cend(), [&](const WindowRule &r) {
                return r.pattern.compare(cls, Qt::CaseInsensitive) == 0;
            });
            if (!cls.isEmpty() && !known) {
                rules.append(excludeRule(cls, cls));
            }
        }
        return rules;
    }
    QList<WindowRule> rules;
    const int count = std::max(0, effectGroup.readEntry("RuleCount", 0));
    for (int i = 0; i < count; ++i) {
        const KConfigGroup g = effectGroup.group(ruleGroupName(i));
        WindowRule rule;
        rule.name = g.readEntry("Name", QString());
        rule.property = propertyFromString(g.readEntry("Property", QStringLiteral("class")));
        rule.mode = modeFromString(g.readEntry("Mode", QStringLiteral("contains")));
        rule.pattern = g.readEntry("Pattern", QString());
        rule.corners = g.readEntry("Corners", false);
        rule.shadow = g.readEntry("Shadow", false);
        rule.cornerRadius = g.readEntry("CornerRadius", -1.0);
        rule.enabled = g.readEntry("Enabled", true);
        rules.append(rule);
    }
    return rules;
}

inline void writeRules(KConfigGroup &effectGroup, const QList<WindowRule> &rules)
{
    const QStringList groups = effectGroup.groupList();
    for (const QString &name : groups) {
        if (name.startsWith(QLatin1String("Rule "))) {
            effectGroup.deleteGroup(name);
        }
    }
    effectGroup.deleteEntry("ExcludeClasses"); // replaced by rules
    effectGroup.writeEntry("RuleCount", int(rules.size()));
    for (int i = 0; i < rules.size(); ++i) {
        const WindowRule &rule = rules.at(i);
        KConfigGroup g = effectGroup.group(ruleGroupName(i));
        g.writeEntry("Name", rule.name);
        g.writeEntry("Property", toString(rule.property));
        g.writeEntry("Mode", toString(rule.mode));
        g.writeEntry("Pattern", rule.pattern);
        g.writeEntry("Corners", rule.corners);
        g.writeEntry("Shadow", rule.shadow);
        g.writeEntry("CornerRadius", rule.cornerRadius);
        g.writeEntry("Enabled", rule.enabled);
    }
}

} // namespace LiquidCorners
