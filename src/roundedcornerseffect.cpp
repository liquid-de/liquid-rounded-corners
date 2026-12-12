// SPDX-License-Identifier: GPL-2.0-or-later
//
// Liquid Rounded Corners: macOS-style squircle window corners with a custom shadow.
//
// How a window is drawn (drawWindow, chain position 15, before blur/contrast):
//   1. Our own analytic shadow is drawn onto the screen, outside the window shape only.
//   2. The backdrop under the window is copied into an offscreen texture.
//   3. The rest of the effect chain (blur, contrast, the window itself) renders into that
//      texture instead of the screen, so blur sees the real backdrop.
//   4. The texture is composited back through a squircle mask, with the edge outline and
//      highlight added. Everything inside the window, blur included, ends at the same curve.
//
// KWin's native window shadow and the decoration's circular corner clip are switched off
// for rounded windows while the effect is loaded, and restored when it unloads.

#include "roundedcornerseffect.h"

#include "core/rendertarget.h"
#include "core/renderviewport.h"
#include "effect/effecthandler.h"
#include "effect/effectwindow.h"
#include "opengl/eglcontext.h"
#include "scene/item.h"
#include "scene/shadowitem.h"
#include "scene/windowitem.h"
#include "window.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QLoggingCategory>
#include <QMatrix4x4>

#include <algorithm>
#include <cmath>

Q_LOGGING_CATEGORY(LIQUIDCORNERS, "kwin_effect_liquidroundedcorners", QtInfoMsg)

static void ensureResources()
{
    Q_INIT_RESOURCE(roundedcorners);
}

namespace KWin
{

static QColor lerpColor(const QColor &a, const QColor &b, qreal t)
{
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t,
                            a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t,
                            a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

static QVector4D premultiplied(const QColor &c, qreal opacity)
{
    const float a = c.alphaF() * opacity;
    return QVector4D(c.redF() * a, c.greenF() * a, c.blueF() * a, a);
}

static QVector4D straight(const QColor &c, qreal opacity = 1.0)
{
    return QVector4D(c.redF(), c.greenF(), c.blueF(), c.alphaF() * opacity);
}

// centre + half size, the layout every shader uniform "box" uses
static QVector4D boxUniform(const RectF &r)
{
    return QVector4D(r.x() + r.width() * 0.5, r.y() + r.height() * 0.5, r.width() * 0.5, r.height() * 0.5);
}

// Moves each edge of a logical rect to the nearest device-pixel boundary. KWin 6 places
// windows at fractional positions (e.g. centred with an odd size difference); without this
// the 1px outline and inner line straddle two pixels and smear to grey, which on light
// windows leaves no black edge at all.
static RectF snapToDevice(const RectF &r, qreal scale)
{
    const qreal left = std::round(r.left() * scale) / scale;
    const qreal top = std::round(r.top() * scale) / scale;
    const qreal right = std::round(r.right() * scale) / scale;
    const qreal bottom = std::round(r.bottom() * scale) / scale;
    return RectF(QPointF(left, top), QPointF(right, bottom));
}

static QColor readColor(const KConfigGroup &cfg, const char *key, const QColor &fallback)
{
    return cfg.readEntry(key, fallback);
}

static RoundedCornersEffect::ShadowLayer readShadow(const KConfigGroup &cfg, const QString &prefix, const RoundedCornersEffect::ShadowLayer &fallback)
{
    RoundedCornersEffect::ShadowLayer layer;
    layer.offsetX = cfg.readEntry(prefix + QStringLiteral("OffsetX"), fallback.offsetX);
    layer.offsetY = cfg.readEntry(prefix + QStringLiteral("OffsetY"), fallback.offsetY);
    layer.blur = std::max(0.0, cfg.readEntry(prefix + QStringLiteral("Blur"), fallback.blur));
    layer.spread = cfg.readEntry(prefix + QStringLiteral("Spread"), fallback.spread);
    layer.color = cfg.readEntry(prefix + QStringLiteral("Color"), fallback.color);
    return layer;
}

// Fills the streaming VBO with one quad per rect (device pixels, local origin) and texcoords
// into a texture of the given size (v grows upwards). Returns the vertex count.
static int uploadRects(const QList<RectF> &rects, const QSizeF &textureSize)
{
    GLVertexBuffer *vbo = GLVertexBuffer::streamingBuffer();
    vbo->reset();
    vbo->setAttribLayout(std::span(GLVertexBuffer::GLVertex2DLayout), sizeof(GLVertex2D));
    const int vertexCount = rects.size() * 6;
    auto result = vbo->map<GLVertex2D>(vertexCount);
    if (!result) {
        return 0;
    }
    auto map = *result;
    const float tw = std::max<qreal>(1, textureSize.width());
    const float th = std::max<qreal>(1, textureSize.height());
    size_t i = 0;
    for (const RectF &rect : rects) {
        const float x0 = rect.left(), y0 = rect.top(), x1 = rect.right(), y1 = rect.bottom();
        const float u0 = x0 / tw, v0 = 1.0f - y0 / th, u1 = x1 / tw, v1 = 1.0f - y1 / th;
        map[i++] = GLVertex2D{.position = QVector2D(x0, y0), .texcoord = QVector2D(u0, v0)};
        map[i++] = GLVertex2D{.position = QVector2D(x1, y1), .texcoord = QVector2D(u1, v1)};
        map[i++] = GLVertex2D{.position = QVector2D(x0, y1), .texcoord = QVector2D(u0, v1)};
        map[i++] = GLVertex2D{.position = QVector2D(x0, y0), .texcoord = QVector2D(u0, v0)};
        map[i++] = GLVertex2D{.position = QVector2D(x1, y0), .texcoord = QVector2D(u1, v0)};
        map[i++] = GLVertex2D{.position = QVector2D(x1, y1), .texcoord = QVector2D(u1, v1)};
    }
    vbo->unmap();
    return vertexCount;
}

// The parts of `rects` (device pixels, local origin) that the paint region actually covers.
static QList<RectF> clipToRegion(const QList<RectF> &rects, const Region &deviceRegion, const QPoint &deviceOrigin)
{
    QList<RectF> out;
    if (deviceRegion == Region::infinite()) {
        for (const RectF &r : rects) {
            if (!r.isEmpty()) {
                out.append(r);
            }
        }
        return out;
    }
    for (const Rect &clip : deviceRegion.rects()) {
        const RectF local = RectF(clip.translated(-deviceOrigin));
        for (const RectF &r : rects) {
            const RectF piece = local.intersected(r);
            if (!piece.isEmpty()) {
                out.append(piece);
            }
        }
    }
    return out;
}

RoundedCornersEffect::RoundedCornersEffect()
{
    ensureResources();

    m_windowShader = ShaderManager::instance()->generateShaderFromFile(ShaderTrait::MapTexture,
                                                                       QStringLiteral(":/effects/liquidroundedcorners/shaders/quad.vert"),
                                                                       QStringLiteral(":/effects/liquidroundedcorners/shaders/window.frag"));
    m_shadowShader = ShaderManager::instance()->generateShaderFromFile(ShaderTrait::MapTexture,
                                                                       QStringLiteral(":/effects/liquidroundedcorners/shaders/quad.vert"),
                                                                       QStringLiteral(":/effects/liquidroundedcorners/shaders/shadow.frag"));
    if (!m_windowShader || !m_shadowShader) {
        qCWarning(LIQUIDCORNERS) << "Failed to compile the rounded corners shaders";
        m_windowShader.reset();
        m_shadowShader.reset();
        return;
    }

    m_win.mvp = m_windowShader->uniformLocation("modelViewProjectionMatrix");
    m_win.box = m_windowShader->uniformLocation("box");
    m_win.radius = m_windowShader->uniformLocation("radius");
    m_win.squircle = m_windowShader->uniformLocation("squircle");
    m_win.outlineWidth = m_windowShader->uniformLocation("outlineWidth");
    m_win.outlineColor = m_windowShader->uniformLocation("outlineColor");
    m_win.highlightWidth = m_windowShader->uniformLocation("highlightWidth");
    m_win.highlightColor = m_windowShader->uniformLocation("highlightColor");

    m_sh.mvp = m_shadowShader->uniformLocation("modelViewProjectionMatrix");
    m_sh.box = m_shadowShader->uniformLocation("box");
    m_sh.radius = m_shadowShader->uniformLocation("radius");
    m_sh.squircle = m_shadowShader->uniformLocation("squircle");
    m_sh.keyBox = m_shadowShader->uniformLocation("keyBox");
    m_sh.keyRadius = m_shadowShader->uniformLocation("keyRadius");
    m_sh.keySigma = m_shadowShader->uniformLocation("keySigma");
    m_sh.keyColor = m_shadowShader->uniformLocation("keyColor");
    m_sh.contactBox = m_shadowShader->uniformLocation("contactBox");
    m_sh.contactRadius = m_shadowShader->uniformLocation("contactRadius");
    m_sh.contactSigma = m_shadowShader->uniformLocation("contactSigma");
    m_sh.contactColor = m_shadowShader->uniformLocation("contactColor");

    reconfigure(ReconfigureAll);

    // Follow light/dark colour scheme switches (System Settings and plasma-apply-colorscheme
    // write kdeglobals with change notification).
    m_globalsWatcher = KConfigWatcher::create(KSharedConfig::openConfig(QStringLiteral("kdeglobals")));
    connect(m_globalsWatcher.data(), &KConfigWatcher::configChanged, this, [this](const KConfigGroup &group) {
        if (group.name() == QLatin1String("Colors:Window") || group.name() == QLatin1String("General")) {
            updateColorScheme();
        }
    });
    updateColorScheme();

    connect(effects, &EffectsHandler::windowAdded, this, &RoundedCornersEffect::slotWindowAdded);
    connect(effects, &EffectsHandler::windowDeleted, this, &RoundedCornersEffect::slotWindowDeleted);
    connect(effects, &EffectsHandler::viewRemoved, this, &RoundedCornersEffect::slotViewRemoved);
    connect(effects, &EffectsHandler::windowActivated, this, &RoundedCornersEffect::slotWindowActivated);

    const auto windows = effects->stackingOrder();
    for (EffectWindow *w : windows) {
        slotWindowAdded(w);
    }
    qCInfo(LIQUIDCORNERS) << "Liquid rounded corners effect loaded";
}

RoundedCornersEffect::~RoundedCornersEffect()
{
    effects->makeOpenGLContextCurrent();
    for (auto &[w, data] : m_windows) {
        untrack(w, data);
    }
    m_windows.clear();
}

bool RoundedCornersEffect::supported()
{
    return effects->isOpenGLCompositing();
}

void RoundedCornersEffect::updateColorScheme()
{
    KSharedConfig::Ptr globals = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
    globals->reparseConfiguration();
    const QColor window = globals->group(QStringLiteral("Colors:Window")).readEntry("BackgroundNormal", QColor(239, 240, 241));
    const bool light = window.lightnessF() >= 0.5;
    if (light != m_lightScheme || !m_schemeKnown) {
        qCInfo(LIQUIDCORNERS) << "Colour scheme is" << (light ? "light" : "dark") << "- window outline" << (light ? m_lightOutlineColor : m_outlineColor);
        m_schemeKnown = true;
        m_lightScheme = light;
        effects->addRepaintFull();
    }
}

void RoundedCornersEffect::reconfigure(ReconfigureFlags)
{
    const KConfigGroup cfg = effects->config()->group(QStringLiteral("Effect-liquidroundedcorners"));
    // Apple-style nominal radius. macOS 26 Tahoe uses 26pt for windows with a toolbar.
    m_cornerRadius = std::max(0.0, cfg.readEntry("CornerRadius", 26.0));
    m_squircle = std::clamp(cfg.readEntry("Squircle", 3.0), 2.0, 10.0);
    m_roundMaximized = cfg.readEntry("RoundMaximized", true);
    m_shadowMaximized = cfg.readEntry("ShadowMaximized", true);
    m_rules = LiquidCorners::readRules(cfg);
    m_roundLayerShell = cfg.readEntry("RoundLayerShell", false);

    m_outlineWidth = std::max(0.0, cfg.readEntry("OutlineWidth", 1.0));
    m_outlineColor = readColor(cfg, "OutlineColor", QColor(0, 0, 0));
    m_lightOutlineColor = readColor(cfg, "LightOutlineColor", QColor(0, 0, 0, 62));
    m_highlightWidth = std::max(0.0, cfg.readEntry("HighlightWidth", 1.0));
    m_highlightColor = readColor(cfg, "HighlightColor", QColor(0x70, 0x70, 0x70));
    m_inactiveHighlightColor = readColor(cfg, "InactiveHighlightColor", QColor(0x70, 0x70, 0x70));

    // Defaults measured from a macOS (Tahoe) window: a large shadow pushed down, lighter
    // when the window is inactive, plus a tight contact shadow that defines the edge.
    m_activeShadow = readShadow(cfg, QStringLiteral("ActiveShadow"), {.offsetX = 0, .offsetY = 22, .blur = 70, .spread = 4, .color = QColor(0, 0, 0, 143)});
    m_inactiveShadow = readShadow(cfg, QStringLiteral("InactiveShadow"), {.offsetX = 0, .offsetY = 12, .blur = 40, .spread = 2, .color = QColor(0, 0, 0, 90)});
    m_contactShadow = readShadow(cfg, QStringLiteral("ContactShadow"), {.offsetX = 0, .offsetY = 1, .blur = 4, .spread = 0, .color = QColor(0, 0, 0, 60)});
    m_shadowStrength = std::clamp(cfg.readEntry("ShadowStrength", 1.0), 0.0, 3.0);
    m_activateDuration = std::chrono::milliseconds(std::max(1, cfg.readEntry("ActivateDuration", 200)));

    const auto windows = effects->stackingOrder();
    for (EffectWindow *w : windows) {
        updateWindow(w);
        if (auto it = m_windows.find(w); it != m_windows.end()) {
            updateShadowBounds(w, it->second);
        }
    }
    effects->addRepaintFull();
}

std::optional<RoundedCornersEffect::WindowStyle> RoundedCornersEffect::styleFor(EffectWindow *w) const
{
    if (w->isDeleted() || !w->windowItem() || !w->window()) {
        return std::nullopt;
    }
    if (!(w->isNormalWindow() || w->isDialog() || w->isUtility())) {
        return std::nullopt;
    }
    if (w->isDesktop() || w->isDock() || w->isPopupWindow() || w->isOutline() || w->isLockScreen() || w->isInputMethod()) {
        return std::nullopt;
    }

    // First matching rule wins. A rule that turns both off leaves the window to KWin.
    const QString windowClass = w->windowClass();
    const QString title = w->caption();
    for (const LiquidCorners::WindowRule &rule : m_rules) {
        if (rule.matches(windowClass, title)) {
            if (!rule.corners && !rule.shadow) {
                return std::nullopt;
            }
            return WindowStyle{.corners = rule.corners, .shadow = rule.shadow, .radius = rule.cornerRadius};
        }
    }

    // Layer-shell surfaces with their own scope (launchers like Beacon, overlays) report as
    // normal windows but are shell UI that draws its own shape.
    if (!m_roundLayerShell && w->window()->inherits("KWin::LayerShellV1Window")) {
        return std::nullopt;
    }
    return WindowStyle{};
}

bool RoundedCornersEffect::isRoundedNow(EffectWindow *w) const
{
    if (w->isFullScreen()) {
        return false;
    }
    if (!m_roundMaximized && w->window() && w->window()->maximizeMode() == MaximizeFull) {
        return false;
    }
    return true;
}

qreal RoundedCornersEffect::cornerRadius(qreal nominal, qreal width, qreal height) const
{
    // CornerRadius is the radius you'd give Apple's continuous corners (cornerCurve =
    // .continuous). Such a corner starts ~1.5x further along the edge than a circle of the same
    // radius but bulges about as far at 45 degrees. So size the superellipse so its 45 degree
    // point matches a circle of 1.07 r; for the default exponent 3 that's an extent of ~1.52 r.
    const qreal inset45 = 1.0 - std::pow(2.0, -1.0 / m_squircle);
    const qreal extent = nominal * (0.29289 * 1.07) / inset45;
    return std::min({extent, width * 0.5, height * 0.5});
}

void RoundedCornersEffect::updateWindow(EffectWindow *w)
{
    if (w->isDeleted()) {
        return; // keep closing windows as they were, for close animations
    }
    if (const std::optional<WindowStyle> style = styleFor(w)) {
        auto [it, inserted] = m_windows.try_emplace(w);
        WindowData &data = it->second;
        const bool changed = inserted || data.corners != style->corners || data.shadow != style->shadow || data.radius != style->radius;
        data.corners = style->corners;
        data.shadow = style->shadow;
        data.radius = style->radius;
        if (inserted) {
            data.activeProgress = effects->activeWindow() == w ? 1.0 : 0.0;
            data.shadowBounds = std::make_unique<Item>(w->windowItem());
            data.shadowBounds->setZ(-2'000'000);
            hideNativeShadow(w);
        }
        if (data.corners) {
            overrideRadius(w, data);
        } else {
            restoreRadius(w, data);
        }
        if (changed) {
            updateShadowBounds(w, data);
            w->addRepaintFull();
            qCDebug(LIQUIDCORNERS) << "Styling" << w->caption() << w->windowClass() << "corners" << data.corners << "shadow" << data.shadow;
        }
    } else if (auto it = m_windows.find(w); it != m_windows.end()) {
        effects->makeOpenGLContextCurrent();
        untrack(w, it->second);
        m_windows.erase(it);
        w->addRepaintFull();
    }
}

void RoundedCornersEffect::untrack(EffectWindow *w, WindowData &data)
{
    restoreRadius(w, data);
    if (WindowItem *item = w->windowItem()) {
        if (ShadowItem *shadow = item->shadowItem()) {
            shadow->setVisible(true);
        }
    }
    data.shadowBounds.reset();
    data.render.clear();
}

void RoundedCornersEffect::overrideRadius(EffectWindow *w, WindowData &data)
{
    // The decoration's corner radius makes KWin clip the window (and its blur) to a circular
    // rounded rect. Our squircle replaces that, so remember the value and set it to zero.
    Window *window = w->window();
    if (!window) {
        return;
    }
    const BorderRadius radius = window->borderRadius();
    if (radius.isNull()) {
        return;
    }
    data.savedRadius = radius;
    data.overridingRadius = true;
    window->setBorderRadius(BorderRadius());
}

void RoundedCornersEffect::restoreRadius(EffectWindow *w, WindowData &data)
{
    if (!data.overridingRadius) {
        return;
    }
    data.overridingRadius = false;
    if (Window *window = w->window()) {
        window->setBorderRadius(data.savedRadius);
    }
}

void RoundedCornersEffect::hideNativeShadow(EffectWindow *w)
{
    if (WindowItem *item = w->windowItem()) {
        if (ShadowItem *shadow = item->shadowItem(); shadow && shadow->explicitVisible()) {
            shadow->setVisible(false);
        }
    }
}

RoundedCornersEffect::ShadowLayer RoundedCornersEffect::keyShadow(const WindowData &data) const
{
    const qreal t = data.activeProgress;
    const auto mix = [t](qreal a, qreal b) {
        return a + (b - a) * t;
    };
    return ShadowLayer{
        .offsetX = mix(m_inactiveShadow.offsetX, m_activeShadow.offsetX),
        .offsetY = mix(m_inactiveShadow.offsetY, m_activeShadow.offsetY),
        .blur = mix(m_inactiveShadow.blur, m_activeShadow.blur),
        .spread = mix(m_inactiveShadow.spread, m_activeShadow.spread),
        .color = lerpColor(m_inactiveShadow.color, m_activeShadow.color, t),
    };
}

RectF RoundedCornersEffect::shadowExtent(const RectF &shape, const ShadowLayer &layer) const
{
    if (layer.color.alpha() == 0) {
        return RectF();
    }
    const qreal grow = layer.spread + layer.blur * 1.5 + 1; // 3 sigma
    return shape.adjusted(-grow, -grow, grow, grow).translated(layer.offsetX, layer.offsetY);
}

void RoundedCornersEffect::updateShadowBounds(EffectWindow *w, WindowData &data)
{
    if (!data.shadowBounds) {
        return;
    }
    // Cover both the active and inactive shadow, so activation never needs a geometry change.
    const RectF frame(0, 0, w->width(), w->height());
    RectF bounds = frame;
    if (!data.shadow) {
        data.shadowBounds->setGeometry(bounds);
        return;
    }
    bounds |= shadowExtent(frame, m_activeShadow);
    bounds |= shadowExtent(frame, m_inactiveShadow);
    bounds |= shadowExtent(frame, m_contactShadow);
    data.shadowBounds->setGeometry(bounds);
}

void RoundedCornersEffect::slotWindowAdded(EffectWindow *w)
{
    connect(w, &EffectWindow::windowFrameGeometryChanged, this, [this](EffectWindow *window) {
        if (auto it = m_windows.find(window); it != m_windows.end()) {
            updateShadowBounds(window, it->second);
        }
    });
    connect(w, &EffectWindow::windowFullScreenChanged, this, [](EffectWindow *window) {
        window->addRepaintFull();
    });
    connect(w, &EffectWindow::windowMaximizedStateChanged, this, [](EffectWindow *window) {
        window->addRepaintFull();
    });
    if (Window *window = w->window()) {
        connect(window, &Window::borderRadiusChanged, this, [this, w]() {
            if (auto it = m_windows.find(w); it != m_windows.end() && it->second.corners) {
                overrideRadius(w, it->second);
            }
        });
        connect(window, &Window::shadowChanged, this, [this, w]() {
            if (m_windows.contains(w)) {
                hideNativeShadow(w);
            }
        });
        connect(window, &Window::windowClassChanged, this, [this, w]() {
            updateWindow(w);
        });
        // Title rules can start or stop matching as the title changes.
        connect(window, &Window::captionChanged, this, [this, w]() {
            updateWindow(w);
        });
    }
    updateWindow(w);
}

void RoundedCornersEffect::slotWindowDeleted(EffectWindow *w)
{
    if (auto it = m_windows.find(w); it != m_windows.end()) {
        effects->makeOpenGLContextCurrent();
        it->second.shadowBounds.reset();
        it->second.render.clear();
        m_windows.erase(it);
    }
}

void RoundedCornersEffect::slotViewRemoved(RenderView *view)
{
    effects->makeOpenGLContextCurrent();
    for (auto &[window, data] : m_windows) {
        data.render.erase(view);
    }
}

void RoundedCornersEffect::slotWindowActivated(EffectWindow *)
{
    const auto now = std::chrono::steady_clock::now();
    for (auto &[w, data] : m_windows) {
        const qreal target = effects->activeWindow() == w ? 1.0 : 0.0;
        if (data.activeProgress != target) {
            data.lastTick = now;
            w->addRepaintFull();
        }
    }
}

void RoundedCornersEffect::prePaintScreen(ScreenPrePaintData &data)
{
    m_currentView = data.view;

    const auto now = std::chrono::steady_clock::now();
    for (auto &[w, info] : m_windows) {
        const qreal target = effects->activeWindow() == w ? 1.0 : 0.0;
        if (info.activeProgress == target) {
            continue;
        }
        const qreal step = std::chrono::duration<qreal>(now - info.lastTick) / std::chrono::duration<qreal>(m_activateDuration);
        info.lastTick = now;
        info.activeProgress = target > info.activeProgress ? std::min(target, info.activeProgress + step)
                                                           : std::max(target, info.activeProgress - step);
    }

    effects->prePaintScreen(data);
}

void RoundedCornersEffect::postPaintScreen()
{
    for (auto &[w, info] : m_windows) {
        const qreal target = effects->activeWindow() == w ? 1.0 : 0.0;
        if (info.activeProgress != target) {
            w->addRepaintFull();
        }
    }
    effects->postPaintScreen();
}

void RoundedCornersEffect::prePaintWindow(RenderView *view, EffectWindow *w, WindowPrePaintData &data)
{
    auto it = m_windows.find(w);
    if (it == m_windows.end()) {
        effects->prePaintWindow(view, w, data);
        return;
    }
    hideNativeShadow(w); // KWin recreates the shadow item whenever the shadow changes
    if (it->second.corners && isRoundedNow(w)) {
        // The corners show whatever is below, so the window can't occlude what's under it.
        data.setTranslucent();
    }
    effects->prePaintWindow(view, w, data);
    // Effects later in the chain (magic lamp, wobbly, ...) mark deformed windows as transformed.
    it->second.deformed = data.mask & PAINT_WINDOW_TRANSFORMED;
}

bool RoundedCornersEffect::isActive() const
{
    return m_windowShader && !m_windows.empty() && !effects->isScreenLocked();
}

bool RoundedCornersEffect::drawWindow(const RenderTarget &renderTarget, const RenderViewport &viewport, EffectWindow *w, int mask, const Region &deviceRegion, WindowPaintData &data)
{
    auto it = m_windows.find(w);
    if (it == m_windows.end() || !isRoundedNow(w) || !renderTarget.framebuffer()) {
        return effects->drawWindow(renderTarget, viewport, w, mask, deviceRegion, data);
    }

    // We can follow translation and scaling (open/close/minimize-by-scale animations,
    // desktop slides). 3D rotation (glide) and mesh deformation (magic lamp, wobbly) would
    // be cut off by our rectangular offscreen copy, so those windows are drawn untouched.
    const bool hasAffine = !qFuzzyCompare(data.xScale(), 1.0) || !qFuzzyCompare(data.yScale(), 1.0)
        || data.xTranslation() != 0 || data.yTranslation() != 0;
    if (data.rotationAngle() != 0 || (it->second.deformed && !hasAffine)) {
        return effects->drawWindow(renderTarget, viewport, w, mask, deviceRegion, data);
    }

    return paintRounded(renderTarget, viewport, w, it->second, mask, deviceRegion, data);
}

void RoundedCornersEffect::paintShadow(const RenderViewport &viewport, EffectWindow *w, WindowData &info, const RectF &shape, qreal radius, qreal exponent, qreal opacity, const Region &deviceRegion, const Rect &origin, const QPoint &deviceOrigin)
{
    if (!info.shadow) {
        return;
    }
    if (!m_shadowMaximized && w->window() && w->window()->maximizeMode() == MaximizeFull) {
        return;
    }

    const qreal scale = viewport.scale();
    const ShadowLayer key = keyShadow(info);
    const ShadowLayer &contact = m_contactShadow;

    // Shadow layout in logical coordinates, then mapped to device pixels relative to `origin`
    // (the scaled top-left of the window's offscreen rect).
    const auto toLocal = [&](const RectF &r) {
        return r.scaled(scale).translated(-origin.topLeft());
    };
    const auto layerShape = [&](const ShadowLayer &layer) {
        return shape.adjusted(-layer.spread, -layer.spread, layer.spread, layer.spread).translated(layer.offsetX, layer.offsetY);
    };

    RectF outer = shadowExtent(shape, key) | shadowExtent(shape, contact);
    if (outer.isEmpty()) {
        return;
    }
    const RectF outerLocal = RectF(toLocal(outer).roundedOut());
    // The middle of the window is always fully covered by it, so skip it.
    const RectF innerLocal = RectF(toLocal(shape.adjusted(radius, radius, -radius, -radius)).roundedIn());

    QList<RectF> ring;
    if (innerLocal.isEmpty()) {
        ring.append(outerLocal);
    } else {
        ring.append(RectF(outerLocal.left(), outerLocal.top(), outerLocal.width(), innerLocal.top() - outerLocal.top()));
        ring.append(RectF(outerLocal.left(), innerLocal.bottom(), outerLocal.width(), outerLocal.bottom() - innerLocal.bottom()));
        ring.append(RectF(outerLocal.left(), innerLocal.top(), innerLocal.left() - outerLocal.left(), innerLocal.height()));
        ring.append(RectF(innerLocal.right(), innerLocal.top(), outerLocal.right() - innerLocal.right(), innerLocal.height()));
    }

    const QList<RectF> pieces = clipToRegion(ring, deviceRegion, deviceOrigin);
    if (pieces.isEmpty()) {
        return;
    }
    const int vertexCount = uploadRects(pieces, QSizeF(1, 1));
    if (!vertexCount) {
        return;
    }

    ShaderManager::instance()->pushShader(m_shadowShader.get());
    QMatrix4x4 projection = viewport.projectionMatrix();
    projection.translate(origin.x(), origin.y());

    const auto sigma = [scale](const ShadowLayer &layer) {
        return float(std::max(0.5, layer.blur * 0.5 * scale));
    };
    const auto cornerOf = [&](const ShadowLayer &layer) {
        return float(std::max(0.0, (radius + layer.spread) * scale));
    };

    m_shadowShader->setUniform(m_sh.mvp, projection);
    m_shadowShader->setUniform(m_sh.box, boxUniform(toLocal(shape)));
    m_shadowShader->setUniform(m_sh.radius, float(radius * scale));
    m_shadowShader->setUniform(m_sh.squircle, float(exponent));
    m_shadowShader->setUniform(m_sh.keyBox, boxUniform(toLocal(layerShape(key))));
    m_shadowShader->setUniform(m_sh.keyRadius, cornerOf(key));
    m_shadowShader->setUniform(m_sh.keySigma, sigma(key));
    m_shadowShader->setUniform(m_sh.keyColor, premultiplied(key.color, std::min(1.0, opacity * m_shadowStrength)));
    m_shadowShader->setUniform(m_sh.contactBox, boxUniform(toLocal(layerShape(contact))));
    m_shadowShader->setUniform(m_sh.contactRadius, cornerOf(contact));
    m_shadowShader->setUniform(m_sh.contactSigma, sigma(contact));
    m_shadowShader->setUniform(m_sh.contactColor, premultiplied(contact.color, std::min(1.0, opacity * m_shadowStrength)));

    GLVertexBuffer *vbo = GLVertexBuffer::streamingBuffer();
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    vbo->bindArrays();
    vbo->draw(GL_TRIANGLES, 0, vertexCount);
    vbo->unbindArrays();
    glDisable(GL_BLEND);

    ShaderManager::instance()->popShader();
}

bool RoundedCornersEffect::paintRounded(const RenderTarget &renderTarget, const RenderViewport &viewport, EffectWindow *w, WindowData &info, int mask, const Region &deviceRegion, WindowPaintData &data)
{
    const qreal opacity = w->opacity() * data.opacity();
    if (opacity <= 0.0) {
        return true;
    }

    const qreal scale = viewport.scale();
    const RectF frame = w->frameGeometry();
    // The window's on-screen shape, following the same transform the blur effect assumes,
    // snapped to device pixels so the 1px edge lines stay crisp (see snapToDevice).
    const RectF shape = snapToDevice(RectF(frame.x() + data.xTranslation(), frame.y() + data.yTranslation(),
                                           frame.width() * data.xScale(), frame.height() * data.yScale()),
                                     scale);
    if (shape.isEmpty()) {
        return true;
    }
    // Rounded: our squircle. Shadow only: follow the window's own (circular) corners.
    qreal radius = 0;
    qreal exponent = 2;
    if (info.corners) {
        radius = cornerRadius(info.radius >= 0 ? info.radius : m_cornerRadius, shape.width(), shape.height());
        exponent = m_squircle;
    } else if (Window *window = w->window()) {
        radius = std::min({window->borderRadius().topLeft(), shape.width() * 0.5, shape.height() * 0.5});
    }

    // Logical rect of the offscreen copy, and the same rect in the projection's scaled space.
    const Rect logicalRect = shape.roundedOut();
    const Rect scaledRect = RectF(logicalRect).scaled(scale).rounded();
    const Rect deviceRect = viewport.mapToDeviceCoordinates(RectF(logicalRect)).rounded();
    const QSize textureSize = scaledRect.size();
    if (textureSize.isEmpty()) {
        return true;
    }

    // 1. Shadow, under everything, outside the window shape.
    paintShadow(viewport, w, info, shape, radius, exponent, opacity, deviceRegion, scaledRect, deviceRect.topLeft());
    if (!info.corners) {
        return effects->drawWindow(renderTarget, viewport, w, mask, deviceRegion, data);
    }

    // Parts of the window that need painting this frame, device pixels relative to scaledRect.
    const QList<RectF> pieces = clipToRegion({RectF(QPointF(0, 0), QSizeF(textureSize))}, deviceRegion, deviceRect.topLeft());
    if (pieces.isEmpty()) {
        return true;
    }

    // 2. Offscreen texture, matching the render target's format so HDR survives.
    RenderData &render = info.render[m_currentView];
    GLenum textureFormat = GL_RGBA8;
    if (renderTarget.texture()) {
        textureFormat = renderTarget.texture()->internalFormat();
    }
    if (!render.texture || render.texture->size() != textureSize || render.texture->internalFormat() != textureFormat) {
        render.framebuffer.reset();
        render.texture = GLTexture::allocate(textureFormat, textureSize);
        if (!render.texture) {
            qCWarning(LIQUIDCORNERS) << "Failed to allocate offscreen texture";
            return effects->drawWindow(renderTarget, viewport, w, mask, deviceRegion, data);
        }
        render.texture->setFilter(GL_NEAREST);
        render.texture->setWrapMode(GL_CLAMP_TO_EDGE);
        render.texture->setContentTransform(OutputTransform::Normal);
        render.framebuffer = std::make_unique<GLFramebuffer>(render.texture.get());
        if (!render.framebuffer->valid()) {
            qCWarning(LIQUIDCORNERS) << "Failed to create offscreen framebuffer";
            render.framebuffer.reset();
            render.texture.reset();
            return effects->drawWindow(renderTarget, viewport, w, mask, deviceRegion, data);
        }
    }

    // Copy the backdrop (everything painted so far, including our shadow) under the window.
    render.framebuffer->blitFromRenderTarget(renderTarget, viewport, logicalRect, Rect(QPoint(0, 0), textureSize));

    // 3. Let blur/contrast/the window itself render into the copy, on top of that backdrop.
    Region offscreenRegion;
    for (const RectF &piece : pieces) {
        offscreenRegion |= piece.roundedOut();
    }
    const RenderTarget offscreenTarget(render.framebuffer.get(), renderTarget.colorDescription());
    const RenderViewport offscreenViewport(RectF(logicalRect), scale, offscreenTarget, QPoint());
    GLFramebuffer::pushFramebuffer(render.framebuffer.get());
    const bool drawn = effects->drawWindow(offscreenTarget, offscreenViewport, w, mask, offscreenRegion, data);
    GLFramebuffer::popFramebuffer();
    if (!drawn) {
        return false;
    }

    // 4. Composite it back through the squircle mask, with the macOS edge.
    const int vertexCount = uploadRects(pieces, QSizeF(textureSize));
    if (!vertexCount) {
        return true;
    }

    ShaderManager::instance()->pushShader(m_windowShader.get());
    QMatrix4x4 projection = viewport.projectionMatrix();
    projection.translate(scaledRect.x(), scaledRect.y());

    const RectF localShape = shape.scaled(scale).translated(-scaledRect.topLeft());
    const QColor highlight = lerpColor(m_inactiveHighlightColor, m_highlightColor, info.activeProgress);

    m_windowShader->setUniform(m_win.mvp, projection);
    m_windowShader->setUniform(m_win.box, boxUniform(localShape));
    m_windowShader->setUniform(m_win.radius, float(radius * scale));
    m_windowShader->setUniform(m_win.squircle, float(m_squircle));
    m_windowShader->setUniform(m_win.outlineWidth, float(m_outlineWidth * scale));
    m_windowShader->setUniform(m_win.outlineColor, straight(m_lightScheme ? m_lightOutlineColor : m_outlineColor, opacity));
    m_windowShader->setUniform(m_win.highlightWidth, float(m_highlightWidth * scale));
    m_windowShader->setUniform(m_win.highlightColor, straight(highlight, opacity));
    m_windowShader->setColorspaceUniforms(ColorDescription::sRGB, renderTarget.colorDescription(), RenderingIntent::Perceptual);

    render.texture->bind();
    GLVertexBuffer *vbo = GLVertexBuffer::streamingBuffer();
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    vbo->bindArrays();
    vbo->draw(GL_TRIANGLES, 0, vertexCount);
    vbo->unbindArrays();
    glDisable(GL_BLEND);
    render.texture->unbind();

    ShaderManager::instance()->popShader();
    return true;
}

} // namespace KWin

#include "moc_roundedcornerseffect.cpp"
