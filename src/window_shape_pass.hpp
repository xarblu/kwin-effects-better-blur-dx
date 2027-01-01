#pragma once

#include "blur_cache.hpp"
#include "kwin_compat.hpp"
#include "window_manager.hpp"

#include <opengl/glshader.h>

#include <QMatrix4x4>
#include <QVector2D>
#include <QVector4D>
#include <QtNumeric>

#include <opengl/glvertexbuffer.h>

#include <memory>

namespace KWin {
    class BorderRadius;
    class EffectWindow;
    class GLVertexBuffer;
    class RenderViewport;
    class WindowPaintData;
}

namespace BBDX {
    class BlurCache;
    class BlurCacheEntry;
    class WindowBody;
}

namespace BBDX {
struct BlurRenderData;

class WindowShapePass {
private:
    std::unique_ptr<KWin::GLShader> m_shader{nullptr};
    int m_mvpMatrixLocation;
    int m_modulationLocation;
    int m_boxLocation;
    int m_cornerRadiusLocation;
    int m_pictureUnitLocation;
    int m_bodyUnitLocation;
    int m_pictureRectLocation;
    int m_pictureSizeLocation;
    int m_bodySizeLocation;
    int m_fadedWindowLocation;

    WindowShapePass() = default;

public:
    /**
     * Loads required shaders and sets up shader uniformLocations
     * nullptr on error
     */
    static std::unique_ptr<WindowShapePass> create();

    /**
     * Draw the cached texture to the screen, only where the window
     * actually is: not through fully transparent pixels, not
     * through its shadow and not behind opaque content.
     *
     * Draws nothing as long as that isn't known.
     */
    void drawShaped(const BBDX::WindowManager *windowManager,
                    const BBDX::BlurCache *blurCache,
                    const BBDX::WindowBody &body,
                    BBDX::BlurCacheEntry *cacheEntry,
                    KWin::GLVertexBuffer *vbo,
                    const int vertexCount,
                    const float modulation) const;
};

} // namespace BBDX

