/*
    SPDX-FileCopyrightText: 2010 Fredrik Höglund <fredrik@kde.org>
    SPDX-FileCopyrightText: 2018 Alex Nemeth <alex.nemeth329@gmail.com>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include "blur_cache.hpp"

#include "kwin_compat.hpp"

#include "refraction_pass.hpp"
#include "rounded_corners_pass.hpp"
#include "window_body.hpp"
#include "window_manager.hpp"
#include "window_shape_pass.hpp"
#include "settings.hpp"

#include <memory>
#include <opengl/glframebuffer.h>

#if KWIN_VERSION >= KWIN_VERSION_CODE(6, 5, 80)
#  include <core/rect.h>
#  include <core/region.h>
#endif

#include <effect/effect.h>
#include <effect/effectwindow.h>
#include <opengl/glutils.h>
#include <scene/item.h>
#include <scene/scene.h>
#if KWIN_VERSION >= KWIN_VERSION_CODE(6, 6, 4)
#include <scene/backgroundeffectitem.h>
#endif
#include <window.h>

#include <QList>
#include <QThreadPool>

#include <optional>
#include <unordered_map>

namespace KWin {
#if KWIN_VERSION < KWIN_VERSION_CODE(6, 6, 90)
class BlurManagerInterface;
class ContrastManagerInterface;
#endif
}

namespace BBDX {
using namespace KWin;

class BlurCacheEntry;

struct BlurRenderData
{
    /// Temporary render targets needed for the Dual Kawase algorithm, the first texture
    /// contains not blurred background behind the window, it's cached.
    std::vector<std::unique_ptr<GLTexture>> textures;
    std::vector<std::unique_ptr<GLFramebuffer>> framebuffers;

    std::unique_ptr<BBDX::BlurCacheEntry> cache;

    /// To blur only behind the body of the window, if that takes finding out. See WindowShapePass.
    const BBDX::WindowBody *body = nullptr;
};

struct BlurEffectData
{
    /// The region that should be blurred behind the window
    std::optional<RegionF> content;

    /// The region that should be blurred behind the frame
    std::optional<RegionF> frame;

    /**
     * The render data per render view, as they can have different
     *  color spaces and even different windows on them
     */
    std::unordered_map<RenderView *, BlurRenderData> render;

    std::unique_ptr<BBDX::WindowBody> body;

#if KWIN_VERSION < KWIN_VERSION_CODE(6, 6, 4)
    ItemEffect windowEffect;
#else
    std::unique_ptr<BackgroundEffectItem> blurItem;
#endif

    /**
     * Color transformation matrix (brightness, contrast, and saturation).
     */
    std::optional<QMatrix4x4> colorMatrix;
};

class BlurEffect : public KWin::Effect
{
    Q_OBJECT

public:
    BlurEffect();
    ~BlurEffect() override;

    static bool supported();
    static bool enabledByDefault();

    void reconfigure(ReconfigureFlags flags) override;
#if KWIN_VERSION < KWIN_VERSION_CODE(6, 6, 90)
    void prePaintScreen(ScreenPrePaintData &data, std::chrono::milliseconds presentTime) override;
#else
    void prePaintScreen(ScreenPrePaintData &data) override;
#endif
#if KWIN_VERSION < KWIN_VERSION_CODE(6, 5, 80)
    void prePaintWindow(EffectWindow *w, WindowPrePaintData &data, std::chrono::milliseconds presentTime) override;
#elif KWIN_VERSION < KWIN_VERSION_CODE(6, 6, 90)
    void prePaintWindow(RenderView *view, EffectWindow *w, WindowPrePaintData &data, std::chrono::milliseconds presentTime) override;
#else
    void prePaintWindow(RenderView *view, EffectWindow *w, WindowPrePaintData &data) override;
#endif
#if KWIN_VERSION < KWIN_VERSION_CODE(6, 7, 90)
    void drawWindow(const RenderTarget &renderTarget, const RenderViewport &viewport, EffectWindow *w, int mask, const Region &deviceRegion, WindowPaintData &data) override;
#else
    bool drawWindow(const RenderTarget &renderTarget, const RenderViewport &viewport, EffectWindow *w, int mask, const Region &deviceRegion, WindowPaintData &data) override;
#endif

    bool provides(Feature feature) override;
    bool isActive() const override;

    int requestedEffectChainPosition() const override
    {
        return 20;
    }

    bool eventFilter(QObject *watched, QEvent *event) override;

    bool blocksDirectScanout() const override;

public Q_SLOTS:
    void slotWindowAdded(KWin::EffectWindow *w);
    void slotWindowDeleted(KWin::EffectWindow *w);
    void slotWindowDamaged(KWin::EffectWindow *w);
    void slotViewRemoved(KWin::RenderView *view);
    void slotPropertyNotify(KWin::EffectWindow *w, long atom);
    void setupDecorationConnections(EffectWindow *w);

private:
    void initBlurStrengthValues();
    RegionF blurRegion(EffectWindow *w) const;
    RegionF decorationBlurRegion(const EffectWindow *w) const;
    bool decorationSupportsBlurBehind(const EffectWindow *w) const;
    bool shouldBlur(const EffectWindow *w, int mask, const WindowPaintData &data) const;
    void updateBlurRegion(EffectWindow *w);
    void blur(const RenderTarget &renderTarget, const RenderViewport &viewport, EffectWindow *w, int mask, const Region &deviceRegion, WindowPaintData &data);
    GLTexture *ensureNoiseTexture();

private:
    struct
    {
        std::unique_ptr<GLShader> shader;
        int mvpMatrixLocation;
        int colorMatrixLocation;
        int offsetLocation;
        int halfpixelLocation;
    } m_onscreenPass;

#if BBDX_NOT_NEEDED
    struct
    {
        std::unique_ptr<GLShader> shader;
        int mvpMatrixLocation;
        int colorMatrixLocation;
        int offsetLocation;
        int halfpixelLocation;
        int boxLocation;
        int cornerRadiusLocation;
        int opacityLocation;
    } m_roundedOnscreenPass;
#endif

    struct
    {
        std::unique_ptr<GLShader> shader;
        int mvpMatrixLocation;
        int offsetLocation;
        int halfpixelLocation;
    } m_downsamplePass;

    struct
    {
        std::unique_ptr<GLShader> shader;
        int mvpMatrixLocation;
        int offsetLocation;
        int halfpixelLocation;
    } m_upsamplePass;

    struct
    {
        std::unique_ptr<GLShader> shader;
        int mvpMatrixLocation;
        int noiseTextureSizeLocation;

        std::unique_ptr<GLTexture> noiseTexture;
        qreal noiseTextureScale = 1.0;
        int noiseTextureStength = 0;
    } m_noisePass;

    bool m_valid = false;
    long net_wm_blur_region = 0;
#if KWIN_VERSION < KWIN_VERSION_CODE(6, 6, 4)
    Region m_paintedDeviceArea; // keeps track of all painted areas (from bottom to top)
    Region m_currentDeviceBlur; // keeps track of currently blurred area of the windows (from bottom to top)
#endif

    RenderView *m_currentView = nullptr;

    QMatrix4x4 m_colorMatrix;
    size_t m_iterationCount; // number of times the texture will be downsized to half size
    int m_offset;
    int m_expandSize;
    int m_noiseStrength;

    struct OffsetStruct
    {
        float minOffset;
        float maxOffset;
        int expandSize;
    };

    QList<OffsetStruct> blurOffsets;

    struct BlurValuesStruct
    {
        int iteration;
        float offset;
    };

    QList<BlurValuesStruct> blurStrengthValues;

    QMap<EffectWindow *, QMetaObject::Connection> windowBlurChangedConnections;
#if !defined(BBDX_X11) && KWIN_VERSION < KWIN_VERSION_CODE(6, 6, 90)
    QMap<EffectWindow *, QMetaObject::Connection> windowContrastChangedConnections;
#endif
    // for WindowBody, one after another in the background
    QThreadPool m_threads;

    std::unordered_map<EffectWindow *, BlurEffectData> m_windows;

#if !defined(BBDX_X11) && KWIN_VERSION < KWIN_VERSION_CODE(6, 6, 90)
    static BlurManagerInterface *s_blurManager;
    static QTimer *s_blurManagerRemoveTimer;

    static ContrastManagerInterface *s_contrastManager;
    static QTimer *s_contrastManagerRemoveTimer;
#endif

    // BBDX Mixins
    bool m_forceContrastParams{false};

    std::unique_ptr<BBDX::WindowManager> m_windowManager{};
    friend void BBDX::WindowManager::triggerBlurRegionUpdate(KWin::EffectWindow *w) const;
    friend void BBDX::WindowManager::invalidateBlurCache(KWin::EffectWindow *w, uint flags, const char *reason) const;
    friend void BBDX::WindowManager::flushWindowCaches(BBDX::Window *window) const;
    friend void BBDX::WindowManager::flushWindowCachesFor(BBDX::Window *window, std::chrono::milliseconds duration) const;
    std::unique_ptr<BBDX::BlurCache> m_blurCache{};
    friend void BBDX::BlurCache::flushAccumulatedDirtyRegions(KWin::ScreenPrePaintData &data) const;
    std::unique_ptr<BBDX::RefractionPass> m_refractionPass{};
    std::unique_ptr<BBDX::RoundedCornersPass> m_roundedCornersPass{};
    std::unique_ptr<BBDX::WindowShapePass> m_windowShapePass{};

public:
    WindowManager* windowManager() const { return m_windowManager.get(); }
    BlurCache* blurCache() const { return m_blurCache.get(); }
    RoundedCornersPass* roundedCornersPass() const { return m_roundedCornersPass.get(); }
    WindowShapePass* windowShapePass() const { return m_windowShapePass.get(); }
};

inline bool BlurEffect::provides(Effect::Feature feature)
{
    if (feature == Blur) {
        return true;
    }
    return KWin::Effect::provides(feature);
}

} // namespace BBDX
