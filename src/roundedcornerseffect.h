// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "effect/effect.h"
#include "opengl/glutils.h"
#include "scene/borderradius.h"
#include "windowrules.h"

#include <KConfigWatcher>

#include <QColor>
#include <QStringList>

#include <chrono>
#include <memory>
#include <optional>
#include <unordered_map>

namespace KWin
{

class Item;

class RoundedCornersEffect : public Effect
{
    Q_OBJECT

public:
    RoundedCornersEffect();
    ~RoundedCornersEffect() override;

    static bool supported();

    void reconfigure(ReconfigureFlags flags) override;
    void prePaintScreen(ScreenPrePaintData &data) override;
    void postPaintScreen() override;
    void prePaintWindow(RenderView *view, EffectWindow *w, WindowPrePaintData &data) override;
    bool drawWindow(const RenderTarget &renderTarget, const RenderViewport &viewport, EffectWindow *w, int mask, const Region &deviceRegion, WindowPaintData &data) override;
    bool isActive() const override;

    // Run before every background effect (blur is 20, contrast/liquid glass are 19-21) so they
    // render into our offscreen copy and get clipped to exactly the same squircle as the window.
    int requestedEffectChainPosition() const override
    {
        return 15;
    }

    struct ShadowLayer
    {
        qreal offsetX = 0;
        qreal offsetY = 0;
        qreal blur = 0; // CSS-style blur radius, sigma = blur / 2
        qreal spread = 0;
        QColor color;
    };

private:
    struct RenderData
    {
        std::unique_ptr<GLTexture> texture; // backdrop, then backdrop + blur + window
        std::unique_ptr<GLFramebuffer> framebuffer;
    };

    struct WindowData
    {
        std::unique_ptr<Item> shadowBounds; // invisible item covering our shadow, so KWin repaints it
        std::unordered_map<RenderView *, RenderData> render;
        BorderRadius savedRadius; // the decoration's own (circular) corner radius, restored on unload
        bool overridingRadius = false;
        bool deformed = false; // a deform effect (magic lamp, wobbly) is drawing this window
        bool corners = true; // round it (otherwise only the shadow is ours)
        bool shadow = true; // draw our shadow (KWin's own is hidden either way)
        qreal radius = -1; // per-window nominal radius from a rule, < 0 = global
        qreal activeProgress = 0; // 0 = inactive shadow, 1 = active shadow
        std::chrono::steady_clock::time_point lastTick;
    };

    struct WindowStyle
    {
        bool corners = true;
        bool shadow = true;
        qreal radius = -1;
    };
    // What this window should get, or nothing if the effect should leave it alone.
    std::optional<WindowStyle> styleFor(EffectWindow *w) const;
    void updateWindow(EffectWindow *w);
    void untrack(EffectWindow *w, WindowData &data);
    void slotWindowAdded(EffectWindow *w);
    void slotWindowDeleted(EffectWindow *w);
    void slotViewRemoved(RenderView *view);
    void slotWindowActivated(EffectWindow *w);
    void overrideRadius(EffectWindow *w, WindowData &data);
    void restoreRadius(EffectWindow *w, WindowData &data);
    void hideNativeShadow(EffectWindow *w);
    void updateShadowBounds(EffectWindow *w, WindowData &data);
    bool isRoundedNow(EffectWindow *w) const;
    qreal cornerRadius(qreal nominal, qreal width, qreal height) const;
    ShadowLayer keyShadow(const WindowData &data) const;
    RectF shadowExtent(const RectF &shape, const ShadowLayer &layer) const;

    void paintShadow(const RenderViewport &viewport, EffectWindow *w, WindowData &data, const RectF &shape, qreal radius, qreal exponent, qreal opacity, const Region &deviceRegion, const Rect &origin, const QPoint &deviceOrigin);
    bool paintRounded(const RenderTarget &renderTarget, const RenderViewport &viewport, EffectWindow *w, WindowData &data, int mask, const Region &deviceRegion, WindowPaintData &paintData);

    std::unique_ptr<GLShader> m_windowShader;
    std::unique_ptr<GLShader> m_shadowShader;
    struct
    {
        int mvp = -1;
        int box = -1;
        int radius = -1;
        int squircle = -1;
        int outlineWidth = -1;
        int outlineColor = -1;
        int highlightWidth = -1;
        int highlightColor = -1;
    } m_win;
    struct
    {
        int mvp = -1;
        int box = -1;
        int radius = -1;
        int squircle = -1;
        int keyBox = -1;
        int keyRadius = -1;
        int keySigma = -1;
        int keyColor = -1;
        int contactBox = -1;
        int contactRadius = -1;
        int contactSigma = -1;
        int contactColor = -1;
    } m_sh;

    // Config ([Effect-liquidroundedcorners] in kwinrc), logical pixels where applicable.
    qreal m_cornerRadius = 26; // Apple-style nominal radius, see cornerRadius()
    qreal m_squircle = 3;
    bool m_roundMaximized = true;
    bool m_shadowMaximized = false;
    QList<LiquidCorners::WindowRule> m_rules;
    bool m_roundLayerShell = false; // launchers/overlays (layer-shell surfaces) unless a rule says so
    qreal m_outlineWidth = 1.0;
    QColor m_outlineColor = QColor(0, 0, 0); // dark colour scheme
    QColor m_lightOutlineColor = QColor(0, 0, 0, 62); // light colour scheme: a faint grey hairline
    qreal m_highlightWidth = 1.0;
    QColor m_highlightColor = QColor(0x70, 0x70, 0x70);
    QColor m_inactiveHighlightColor = QColor(0x70, 0x70, 0x70);
    ShadowLayer m_activeShadow;
    ShadowLayer m_inactiveShadow;
    ShadowLayer m_contactShadow;
    qreal m_shadowStrength = 1.0; // multiplies every shadow layer's alpha
    std::chrono::milliseconds m_activateDuration{200};

    // Whether the global colour scheme (kdeglobals) is light; picks the outline colour.
    void updateColorScheme();
    KConfigWatcher::Ptr m_globalsWatcher;
    bool m_lightScheme = false;
    bool m_schemeKnown = false;

    RenderView *m_currentView = nullptr;
    std::unordered_map<EffectWindow *, WindowData> m_windows;
};

} // namespace KWin
