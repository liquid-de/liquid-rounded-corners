// SPDX-License-Identifier: GPL-2.0-or-later
//
// Settings page shown by System Settings > Desktop Effects > Liquid Rounded Corners > Configure.
// Reads and writes [Effect-liquidroundedcorners] in kwinrc, then asks KWin to reconfigure.

#include "windowrules.h"

#include <KCModule>
#include <KConfigGroup>
#include <KPluginFactory>
#include <KSharedConfig>

#include <QCheckBox>
#include <QComboBox>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

using LiquidCorners::WindowRule;

namespace
{
constexpr int DefaultRadius = 26;
constexpr double DefaultSquircle = 3.0;
constexpr bool DefaultRoundMaximized = true;
constexpr bool DefaultShadowMaximized = true;
constexpr bool DefaultRoundLayerShell = false;
constexpr int DefaultShadowStrength = 100; // percent of the built-in macOS-like alphas

QString describe(const WindowRule &rule)
{
    QString effect;
    if (rule.corners && rule.shadow) {
        effect = QStringLiteral("corners and shadow");
    } else if (rule.corners) {
        effect = QStringLiteral("corners, no shadow");
    } else if (rule.shadow) {
        effect = QStringLiteral("shadow only");
    } else {
        effect = QStringLiteral("left alone");
    }
    const QString name = rule.name.isEmpty() ? rule.pattern : rule.name;
    return QStringLiteral("%1  —  %2").arg(name.isEmpty() ? QStringLiteral("(new rule)") : name, effect);
}
}

class RoundedCornersConfig : public KCModule
{
    Q_OBJECT

public:
    RoundedCornersConfig(QObject *parent, const KPluginMetaData &data)
        : KCModule(parent, data)
    {
        auto *tabs = new QTabWidget(widget());
        auto *outer = new QVBoxLayout(widget());
        outer->setContentsMargins(0, 0, 0, 0);
        outer->addWidget(tabs);
        tabs->addTab(buildGeneralTab(), QStringLiteral("General"));
        tabs->addTab(buildRulesTab(), QStringLiteral("Window rules"));
    }

    void load() override
    {
        const KConfigGroup cfg = group();
        m_radius->setValue(qRound(cfg.readEntry("CornerRadius", double(DefaultRadius))));
        m_squircle->setValue(cfg.readEntry("Squircle", DefaultSquircle));
        m_shadowStrength->setValue(qRound(cfg.readEntry("ShadowStrength", 1.0) * 100));
        m_roundMaximized->setChecked(cfg.readEntry("RoundMaximized", DefaultRoundMaximized));
        m_shadowMaximized->setChecked(cfg.readEntry("ShadowMaximized", DefaultShadowMaximized));
        m_roundLayerShell->setChecked(cfg.readEntry("RoundLayerShell", DefaultRoundLayerShell));
        m_rules = LiquidCorners::readRules(cfg);
        rebuildList(m_rules.isEmpty() ? -1 : 0);
        updateLabel();
        setNeedsSave(false);
    }

    void save() override
    {
        KConfigGroup cfg = group();
        cfg.writeEntry("CornerRadius", m_radius->value());
        cfg.writeEntry("Squircle", m_squircle->value());
        cfg.writeEntry("ShadowStrength", m_shadowStrength->value() / 100.0);
        cfg.writeEntry("RoundMaximized", m_roundMaximized->isChecked());
        cfg.writeEntry("ShadowMaximized", m_shadowMaximized->isChecked());
        cfg.writeEntry("RoundLayerShell", m_roundLayerShell->isChecked());
        LiquidCorners::writeRules(cfg, m_rules);
        cfg.sync();

        QDBusMessage message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"),
                                                              QStringLiteral("/Effects"),
                                                              QStringLiteral("org.kde.kwin.Effects"),
                                                              QStringLiteral("reconfigureEffect"));
        message << QStringLiteral("liquidroundedcorners");
        QDBusConnection::sessionBus().asyncCall(message);
        setNeedsSave(false);
    }

    void defaults() override
    {
        m_radius->setValue(DefaultRadius);
        m_squircle->setValue(DefaultSquircle);
        m_shadowStrength->setValue(DefaultShadowStrength);
        m_roundMaximized->setChecked(DefaultRoundMaximized);
        m_shadowMaximized->setChecked(DefaultShadowMaximized);
        m_roundLayerShell->setChecked(DefaultRoundLayerShell);
        m_rules = LiquidCorners::defaultRules();
        rebuildList(0);
        markChanged();
    }

private:
    static KConfigGroup group()
    {
        return KSharedConfig::openConfig(QStringLiteral("kwinrc"))->group(QStringLiteral("Effect-liquidroundedcorners"));
    }

    QWidget *buildGeneralTab()
    {
        auto *page = new QWidget;
        auto *form = new QFormLayout(page);

        m_radius = new QSpinBox(page);
        m_radius->setRange(0, 80);
        m_radius->setSuffix(QStringLiteral(" px"));
        m_radius->setToolTip(QStringLiteral("Corner radius as macOS defines it. macOS 26 Tahoe: 26, macOS 15 Sequoia: 10."));
        form->addRow(QStringLiteral("Corner radius:"), m_radius);

        m_squircle = new QDoubleSpinBox(page);
        m_squircle->setRange(2.0, 10.0);
        m_squircle->setSingleStep(0.25);
        m_squircle->setDecimals(2);
        m_squircle->setToolTip(QStringLiteral("Corner shape exponent. 2 = circular corners, 3 = macOS-like squircle, higher = boxier."));
        form->addRow(QStringLiteral("Corner smoothness:"), m_squircle);

        m_shadowStrength = new QSlider(Qt::Horizontal, page);
        m_shadowStrength->setRange(0, 200);
        m_shadowStrength->setPageStep(10);
        m_shadowStrengthLabel = new QLabel(page);
        form->addRow(QStringLiteral("Shadow strength:"), m_shadowStrength);
        form->addRow(QString(), m_shadowStrengthLabel);

        m_roundMaximized = new QCheckBox(QStringLiteral("Round maximized windows"), page);
        form->addRow(QString(), m_roundMaximized);
        m_shadowMaximized = new QCheckBox(QStringLiteral("Shadows on maximized windows"), page);
        form->addRow(QString(), m_shadowMaximized);
        m_roundLayerShell = new QCheckBox(QStringLiteral("Round launchers and overlays (layer-shell windows)"), page);
        m_roundLayerShell->setToolTip(QStringLiteral("Shell windows such as launchers draw their own shape, so they're left alone unless a window rule says otherwise."));
        form->addRow(QString(), m_roundLayerShell);

        auto *note = new QLabel(QStringLiteral("Outline, highlight and individual shadow layers can be tuned in kwinrc, "
                                               "group [Effect-liquidroundedcorners]. See the README."),
                                page);
        note->setWordWrap(true);
        note->setEnabled(false);
        form->addRow(note);

        connect(m_radius, &QSpinBox::valueChanged, this, &RoundedCornersConfig::markChanged);
        connect(m_squircle, &QDoubleSpinBox::valueChanged, this, &RoundedCornersConfig::markChanged);
        connect(m_shadowStrength, &QSlider::valueChanged, this, &RoundedCornersConfig::markChanged);
        connect(m_roundMaximized, &QCheckBox::toggled, this, &RoundedCornersConfig::markChanged);
        connect(m_shadowMaximized, &QCheckBox::toggled, this, &RoundedCornersConfig::markChanged);
        connect(m_roundLayerShell, &QCheckBox::toggled, this, &RoundedCornersConfig::markChanged);
        return page;
    }

    QWidget *buildRulesTab()
    {
        auto *page = new QWidget;
        auto *layout = new QVBoxLayout(page);

        auto *intro = new QLabel(QStringLiteral("Choose which windows get rounded corners and shadows. "
                                                "Rules are checked from the top; the first one that matches a window decides. "
                                                "Windows no rule matches get both."),
                                 page);
        intro->setWordWrap(true);
        layout->addWidget(intro);

        auto *row = new QHBoxLayout;
        m_list = new QListWidget(page);
        row->addWidget(m_list, 1);
        auto *buttons = new QVBoxLayout;
        m_add = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), QStringLiteral("Add"), page);
        m_remove = new QPushButton(QIcon::fromTheme(QStringLiteral("list-remove")), QStringLiteral("Remove"), page);
        m_up = new QPushButton(QIcon::fromTheme(QStringLiteral("go-up")), QStringLiteral("Move up"), page);
        m_down = new QPushButton(QIcon::fromTheme(QStringLiteral("go-down")), QStringLiteral("Move down"), page);
        for (QPushButton *b : {m_add, m_remove, m_up, m_down}) {
            buttons->addWidget(b);
        }
        buttons->addStretch();
        row->addLayout(buttons);
        layout->addLayout(row, 1);

        m_editor = new QGroupBox(QStringLiteral("Rule"), page);
        auto *form = new QFormLayout(m_editor);
        m_name = new QLineEdit(m_editor);
        m_name->setPlaceholderText(QStringLiteral("Optional description"));
        form->addRow(QStringLiteral("Name:"), m_name);

        auto *matchRow = new QHBoxLayout;
        m_property = new QComboBox(m_editor);
        m_property->addItem(QStringLiteral("Window class"));
        m_property->addItem(QStringLiteral("Window title"));
        m_mode = new QComboBox(m_editor);
        m_mode->addItem(QStringLiteral("contains"));
        m_mode->addItem(QStringLiteral("is exactly"));
        m_mode->addItem(QStringLiteral("matches regex"));
        m_pattern = new QLineEdit(m_editor);
        m_pattern->setPlaceholderText(QStringLiteral("e.g. org.kde.konsole"));
        m_detect = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-find")), QStringLiteral("Detect…"), m_editor);
        m_detect->setToolTip(QStringLiteral("Click a window to fill in its class"));
        matchRow->addWidget(m_property);
        matchRow->addWidget(m_mode);
        matchRow->addWidget(m_pattern, 1);
        matchRow->addWidget(m_detect);
        form->addRow(QStringLiteral("Match:"), matchRow);

        m_corners = new QCheckBox(QStringLiteral("Rounded corners"), m_editor);
        m_shadow = new QCheckBox(QStringLiteral("Shadow"), m_editor);
        auto *what = new QHBoxLayout;
        what->addWidget(m_corners);
        what->addWidget(m_shadow);
        what->addStretch();
        form->addRow(QStringLiteral("Apply:"), what);

        m_ruleRadius = new QSpinBox(m_editor);
        m_ruleRadius->setRange(-1, 80);
        m_ruleRadius->setSuffix(QStringLiteral(" px"));
        m_ruleRadius->setSpecialValueText(QStringLiteral("Default"));
        form->addRow(QStringLiteral("Corner radius:"), m_ruleRadius);

        m_enabled = new QCheckBox(QStringLiteral("Rule is active"), m_editor);
        form->addRow(QString(), m_enabled);
        layout->addWidget(m_editor);

        connect(m_list, &QListWidget::currentRowChanged, this, &RoundedCornersConfig::showRule);
        connect(m_add, &QPushButton::clicked, this, [this]() {
            WindowRule rule;
            rule.corners = false;
            rule.shadow = false;
            const int at = m_list->currentRow() + 1;
            m_rules.insert(at, rule);
            rebuildList(at);
            m_pattern->setFocus();
            markChanged();
        });
        connect(m_remove, &QPushButton::clicked, this, [this]() {
            const int row = m_list->currentRow();
            if (row < 0) {
                return;
            }
            m_rules.removeAt(row);
            rebuildList(std::min(row, int(m_rules.size()) - 1));
            markChanged();
        });
        connect(m_up, &QPushButton::clicked, this, [this]() {
            moveRule(-1);
        });
        connect(m_down, &QPushButton::clicked, this, [this]() {
            moveRule(1);
        });
        connect(m_detect, &QPushButton::clicked, this, &RoundedCornersConfig::detectWindow);

        connect(m_name, &QLineEdit::textEdited, this, &RoundedCornersConfig::storeRule);
        connect(m_pattern, &QLineEdit::textEdited, this, &RoundedCornersConfig::storeRule);
        connect(m_property, &QComboBox::currentIndexChanged, this, &RoundedCornersConfig::storeRule);
        connect(m_mode, &QComboBox::currentIndexChanged, this, &RoundedCornersConfig::storeRule);
        connect(m_corners, &QCheckBox::toggled, this, &RoundedCornersConfig::storeRule);
        connect(m_shadow, &QCheckBox::toggled, this, &RoundedCornersConfig::storeRule);
        connect(m_ruleRadius, &QSpinBox::valueChanged, this, &RoundedCornersConfig::storeRule);
        connect(m_enabled, &QCheckBox::toggled, this, &RoundedCornersConfig::storeRule);
        return page;
    }

    void rebuildList(int select)
    {
        {
            const QSignalBlocker blocker(m_list);
            m_list->clear();
            for (int i = 0; i < m_rules.size(); ++i) {
                m_list->addItem(QString());
                updateListItem(i);
            }
            m_list->setCurrentRow(select);
        }
        showRule(m_list->currentRow());
    }

    void showRule(int row)
    {
        const bool valid = row >= 0 && row < m_rules.size();
        m_editor->setEnabled(valid);
        m_remove->setEnabled(valid);
        m_up->setEnabled(valid && row > 0);
        m_down->setEnabled(valid && row < m_rules.size() - 1);
        const WindowRule rule = valid ? m_rules.at(row) : WindowRule();

        m_loading = true;
        m_name->setText(rule.name);
        m_property->setCurrentIndex(rule.property == WindowRule::Property::Title ? 1 : 0);
        m_mode->setCurrentIndex(int(rule.mode));
        m_pattern->setText(rule.pattern);
        m_corners->setChecked(rule.corners);
        m_shadow->setChecked(rule.shadow);
        m_ruleRadius->setValue(rule.cornerRadius < 0 ? -1 : qRound(rule.cornerRadius));
        m_ruleRadius->setEnabled(valid && rule.corners);
        m_enabled->setChecked(rule.enabled);
        m_loading = false;
        if (valid) {
            updateListItem(row);
        }
    }

    void storeRule()
    {
        const int row = m_list->currentRow();
        if (m_loading || row < 0 || row >= m_rules.size()) {
            return;
        }
        WindowRule &rule = m_rules[row];
        rule.name = m_name->text().trimmed();
        rule.property = m_property->currentIndex() == 1 ? WindowRule::Property::Title : WindowRule::Property::Class;
        rule.mode = WindowRule::Mode(m_mode->currentIndex());
        rule.pattern = m_pattern->text().trimmed();
        rule.corners = m_corners->isChecked();
        rule.shadow = m_shadow->isChecked();
        rule.cornerRadius = m_ruleRadius->value() < 0 ? -1.0 : double(m_ruleRadius->value());
        rule.enabled = m_enabled->isChecked();
        m_ruleRadius->setEnabled(rule.corners);
        updateListItem(row);
        markChanged();
    }

    void updateListItem(int row)
    {
        QListWidgetItem *item = m_list->item(row);
        if (!item) {
            return;
        }
        const WindowRule &rule = m_rules.at(row);
        item->setText(describe(rule));
        QFont font = item->font();
        font.setStrikeOut(!rule.enabled);
        item->setFont(font);
        if (rule.mode == WindowRule::Mode::Regex && !QRegularExpression(rule.pattern).isValid()) {
            item->setIcon(QIcon::fromTheme(QStringLiteral("data-warning")));
            item->setToolTip(QStringLiteral("The regular expression isn't valid, so this rule never matches."));
        } else {
            item->setIcon(QIcon());
            item->setToolTip(QString());
        }
    }

    void moveRule(int delta)
    {
        const int row = m_list->currentRow();
        const int to = row + delta;
        if (row < 0 || to < 0 || to >= m_rules.size()) {
            return;
        }
        m_rules.swapItemsAt(row, to);
        rebuildList(to);
        markChanged();
    }

    // KWin's own window picker (the one the Window Rules page uses): the next window the user
    // clicks is reported back with its class and title. Escape cancels it.
    void detectWindow()
    {
        const QDBusMessage message = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"),
                                                                    QStringLiteral("/KWin"),
                                                                    QStringLiteral("org.kde.KWin"),
                                                                    QStringLiteral("queryWindowInfo"));
        m_detect->setEnabled(false);
        auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message, 60'000), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *self) {
            self->deleteLater();
            m_detect->setEnabled(true);
            const QDBusPendingReply<QVariantMap> reply = *self;
            if (reply.isError()) {
                return;
            }
            const QVariantMap info = reply.value();
            const QString resourceClass = info.value(QStringLiteral("resourceClass")).toString();
            const QString resourceName = info.value(QStringLiteral("resourceName")).toString();
            const QString caption = info.value(QStringLiteral("caption")).toString();
            m_loading = true;
            if (m_property->currentIndex() == 1) {
                m_pattern->setText(caption);
            } else {
                m_pattern->setText(resourceClass.isEmpty() ? resourceName : resourceClass);
            }
            m_mode->setCurrentIndex(int(WindowRule::Mode::Exact));
            if (m_name->text().isEmpty()) {
                m_name->setText(caption.isEmpty() ? resourceClass : caption);
            }
            m_loading = false;
            storeRule();
        });
    }

    void updateLabel()
    {
        m_shadowStrengthLabel->setText(QStringLiteral("%1%").arg(m_shadowStrength->value()));
    }

    void markChanged()
    {
        updateLabel();
        setNeedsSave(true);
    }

    // General
    QSpinBox *m_radius = nullptr;
    QDoubleSpinBox *m_squircle = nullptr;
    QSlider *m_shadowStrength = nullptr;
    QLabel *m_shadowStrengthLabel = nullptr;
    QCheckBox *m_roundMaximized = nullptr;
    QCheckBox *m_shadowMaximized = nullptr;
    QCheckBox *m_roundLayerShell = nullptr;

    // Window rules
    QList<WindowRule> m_rules;
    bool m_loading = false;
    QListWidget *m_list = nullptr;
    QPushButton *m_add = nullptr;
    QPushButton *m_remove = nullptr;
    QPushButton *m_up = nullptr;
    QPushButton *m_down = nullptr;
    QGroupBox *m_editor = nullptr;
    QLineEdit *m_name = nullptr;
    QComboBox *m_property = nullptr;
    QComboBox *m_mode = nullptr;
    QLineEdit *m_pattern = nullptr;
    QPushButton *m_detect = nullptr;
    QCheckBox *m_corners = nullptr;
    QCheckBox *m_shadow = nullptr;
    QSpinBox *m_ruleRadius = nullptr;
    QCheckBox *m_enabled = nullptr;
};

K_PLUGIN_CLASS(RoundedCornersConfig)

#include "roundedcorners_config.moc"
