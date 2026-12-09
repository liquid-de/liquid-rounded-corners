// SPDX-License-Identifier: GPL-2.0-or-later
//
// Settings page shown by System Settings > Desktop Effects > Liquid Rounded Corners > Configure.
// Reads and writes [Effect-liquidroundedcorners] in kwinrc, then asks KWin to reconfigure.

#include <KCModule>
#include <KConfigGroup>
#include <KPluginFactory>
#include <KSharedConfig>

#include <QCheckBox>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QSlider>
#include <QSpinBox>

namespace
{
constexpr int DefaultRadius = 26;
constexpr double DefaultSquircle = 3.0;
constexpr bool DefaultRoundMaximized = true;
constexpr bool DefaultShadowMaximized = true;
constexpr int DefaultShadowStrength = 100; // percent of the built-in macOS-like alphas
}

class RoundedCornersConfig : public KCModule
{
    Q_OBJECT

public:
    RoundedCornersConfig(QObject *parent, const KPluginMetaData &data)
        : KCModule(parent, data)
    {
        auto *form = new QFormLayout(widget());

        m_radius = new QSpinBox(widget());
        m_radius->setRange(0, 80);
        m_radius->setSuffix(QStringLiteral(" px"));
        m_radius->setToolTip(QStringLiteral("Corner radius as macOS defines it. macOS 26 Tahoe: 26, macOS 15 Sequoia: 10."));
        form->addRow(QStringLiteral("Corner radius:"), m_radius);

        m_squircle = new QDoubleSpinBox(widget());
        m_squircle->setRange(2.0, 10.0);
        m_squircle->setSingleStep(0.25);
        m_squircle->setDecimals(2);
        m_squircle->setToolTip(QStringLiteral("Corner shape exponent. 2 = circular corners, 3 = macOS-like squircle, higher = boxier."));
        form->addRow(QStringLiteral("Corner smoothness:"), m_squircle);

        m_shadowStrength = new QSlider(Qt::Horizontal, widget());
        m_shadowStrength->setRange(0, 200);
        m_shadowStrength->setPageStep(10);
        m_shadowStrengthLabel = new QLabel(widget());
        form->addRow(QStringLiteral("Shadow strength:"), m_shadowStrength);
        form->addRow(QString(), m_shadowStrengthLabel);

        m_roundMaximized = new QCheckBox(QStringLiteral("Round maximized windows"), widget());
        form->addRow(QString(), m_roundMaximized);
        m_shadowMaximized = new QCheckBox(QStringLiteral("Shadows on maximized windows"), widget());
        form->addRow(QString(), m_shadowMaximized);

        auto *note = new QLabel(QStringLiteral("Outline, highlight and individual shadow layers can be tuned in kwinrc, "
                                               "group [Effect-liquidroundedcorners]. See the README."),
                                widget());
        note->setWordWrap(true);
        note->setEnabled(false);
        form->addRow(note);

        connect(m_radius, &QSpinBox::valueChanged, this, &RoundedCornersConfig::markChanged);
        connect(m_squircle, &QDoubleSpinBox::valueChanged, this, &RoundedCornersConfig::markChanged);
        connect(m_shadowStrength, &QSlider::valueChanged, this, &RoundedCornersConfig::markChanged);
        connect(m_roundMaximized, &QCheckBox::toggled, this, &RoundedCornersConfig::markChanged);
        connect(m_shadowMaximized, &QCheckBox::toggled, this, &RoundedCornersConfig::markChanged);
    }

    void load() override
    {
        const KConfigGroup cfg = group();
        m_radius->setValue(qRound(cfg.readEntry("CornerRadius", double(DefaultRadius))));
        m_squircle->setValue(cfg.readEntry("Squircle", DefaultSquircle));
        m_shadowStrength->setValue(qRound(cfg.readEntry("ShadowStrength", 1.0) * 100));
        m_roundMaximized->setChecked(cfg.readEntry("RoundMaximized", DefaultRoundMaximized));
        m_shadowMaximized->setChecked(cfg.readEntry("ShadowMaximized", DefaultShadowMaximized));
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
        markChanged();
    }

private:
    static KConfigGroup group()
    {
        return KSharedConfig::openConfig(QStringLiteral("kwinrc"))->group(QStringLiteral("Effect-liquidroundedcorners"));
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

    QSpinBox *m_radius = nullptr;
    QDoubleSpinBox *m_squircle = nullptr;
    QSlider *m_shadowStrength = nullptr;
    QLabel *m_shadowStrengthLabel = nullptr;
    QCheckBox *m_roundMaximized = nullptr;
    QCheckBox *m_shadowMaximized = nullptr;
};

K_PLUGIN_CLASS(RoundedCornersConfig)

#include "roundedcorners_config.moc"
