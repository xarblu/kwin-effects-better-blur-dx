#include "window_shape_pass.hpp"

#include "blur.h"
#include "kwin_compat.hpp"
#include "utils.h"
#include "window_body.hpp"

#if KWIN_VERSION >= KWIN_VERSION_CODE(6, 5, 80)
#  include <core/rect.h>
#  include <core/region.h>
#endif

#include <core/pixelgrid.h>
#include <core/renderviewport.h>
#include <effect/effect.h>
#include <effect/effectwindow.h>
#include <epoxy/gl_generated.h>
#include <opengl/glshader.h>
#include <opengl/glshadermanager.h>
#include <scene/borderradius.h>

#include <QLoggingCategory>
#include <QRect>
#include <QImage>

#include <memory>

Q_LOGGING_CATEGORY(WINDOW_SHAPE_PASS, "kwin_effect_better_blur_dx.window_shape_pass", QtInfoMsg)

std::unique_ptr<BBDX::WindowShapePass> BBDX::WindowShapePass::create() {
    std::unique_ptr<WindowShapePass> pass{new WindowShapePass};

    pass->m_shader = KWin::ShaderManager::instance()->generateShaderFromFile(
        KWin::ShaderTrait::MapTexture,
        BBDX::shaderFilePath(":/effects/better_blur_dx/shaders/rounded_corners.vert"),
        BBDX::shaderFilePath(":/effects/better_blur_dx/shaders/window_shape.frag")
    );

    if (!pass->m_shader) {
        qCWarning(WINDOW_SHAPE_PASS) << BBDX::LOG_PREFIX << "Failed to load window shape pass shader";
        return nullptr;
    } else {
        pass->m_mvpMatrixLocation = pass->m_shader->uniformLocation("modelViewProjectionMatrix");
        pass->m_modulationLocation = pass->m_shader->uniformLocation("modulation");
        pass->m_boxLocation = pass->m_shader->uniformLocation("box");
        pass->m_cornerRadiusLocation = pass->m_shader->uniformLocation("cornerRadius");
        pass->m_pictureUnitLocation = pass->m_shader->uniformLocation("pictureUnit");
        pass->m_bodyUnitLocation = pass->m_shader->uniformLocation("bodyUnit");
        pass->m_pictureRectLocation = pass->m_shader->uniformLocation("pictureRect");
        pass->m_pictureSizeLocation = pass->m_shader->uniformLocation("pictureSize");
        pass->m_bodySizeLocation = pass->m_shader->uniformLocation("bodySize");
        pass->m_fadedWindowLocation = pass->m_shader->uniformLocation("fadedWindow");
    }

    return pass;
}

void BBDX::WindowShapePass::drawShaped(const WindowManager *windowManager,
                                       const BBDX::BlurCache *blurCache,
                                       const BBDX::WindowBody &body,
                                       BBDX::BlurCacheEntry *cacheEntry,
                                       KWin::GLVertexBuffer *vbo,
                                       const int vertexCount,
                                       const float modulation) const {

    if (!body.known()) {
        return;
    }

    const auto w = blurCache->paintData().window;
    const auto cornerRadius = windowManager->getEffectiveBorderRadius(w);
    const auto data = blurCache->paintData().windowPaintData;
    const auto scaledBackgroundRect = blurCache->paintData().scaledBackgroundRect;
    const auto viewport = blurCache->paintData().viewport;

    KWin::ShaderManager::instance()->pushShader(m_shader.get());

    // we're drawing on screen here
    QMatrix4x4 projectionMatrix = viewport->projectionMatrix();
    projectionMatrix.translate(scaledBackgroundRect->x(), scaledBackgroundRect->y());

    const KWin::RectF transformedRect = KWin::RectF{
        w->frameGeometry().x() + data->xTranslation(),
        w->frameGeometry().y() + data->yTranslation(),
        w->frameGeometry().width() * data->xScale(),
        w->frameGeometry().height() * data->yScale(),
    };

#if KWIN_VERSION < KWIN_VERSION_CODE(6, 6, 90)
    const KWin::RectF box{KWin::snapToPixelGridF(KWin::scaledRect(transformedRect, viewport->scale())).translated(-scaledBackgroundRect->topLeft())};
#else
    const KWin::RectF box{transformedRect.scaled(viewport->scale()).rounded().translated(-scaledBackgroundRect->topLeft())};
#endif

    const KWin::RectF picture = body.pictureRect();
    const KWin::RectF transformedPictureRect = KWin::RectF{
        transformedRect.x() + picture.x() * data->xScale(),
        transformedRect.y() + picture.y() * data->yScale(),
        picture.width() * data->xScale(),
        picture.height() * data->yScale(),
    };
#if KWIN_VERSION < KWIN_VERSION_CODE(6, 6, 90)
    const KWin::RectF pictureRect{KWin::snapToPixelGridF(KWin::scaledRect(transformedPictureRect, viewport->scale())).translated(-scaledBackgroundRect->topLeft())};
#else
    const KWin::RectF pictureRect{transformedPictureRect.scaled(viewport->scale()).rounded().translated(-scaledBackgroundRect->topLeft())};
#endif

    m_shader->setUniform(m_mvpMatrixLocation, projectionMatrix);
    m_shader->setUniform(m_modulationLocation, modulation);
#if KWIN_VERSION < KWIN_VERSION_CODE(6, 6, 90)
    m_shader->setUniform(m_boxLocation, QVector4D(box.x() + box.width() * 0.5, box.y() + box.height() * 0.5, box.width() * 0.5, box.height() * 0.5));
#else
    m_shader->setUniform(m_boxLocation, QVector4D(box.horizontalCenter(), box.verticalCenter(), box.width() * 0.5, box.height() * 0.5));
#endif
    m_shader->setUniform(m_cornerRadiusLocation, cornerRadius.scaled(viewport->scale()).rounded().toVector());
    m_shader->setUniform(m_pictureRectLocation, QVector4D(pictureRect.x(), pictureRect.y(), pictureRect.width(), pictureRect.height()));
    m_shader->setUniform(m_pictureSizeLocation, QVector2D(body.picture()->width(), body.picture()->height()));
    m_shader->setUniform(m_bodySizeLocation, QVector2D(body.maskSize().width(), body.maskSize().height()));
    m_shader->setUniform(m_fadedWindowLocation, int(data->opacity() < 1.0));
    m_shader->setUniform(m_pictureUnitLocation, 1);
    m_shader->setUniform(m_bodyUnitLocation, 2);

    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, body.mask());
    glActiveTexture(GL_TEXTURE1);
    body.picture()->bind();
    glActiveTexture(GL_TEXTURE0);
    cacheEntry->cachedTexture()->bind();

    /**
     * src.rgb is passed through
     * src.a is modulation * whether it belongs to the window
     */
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    vbo->draw(GL_TRIANGLES, blurCache->vboStartScreen(), vertexCount);

    glDisable(GL_BLEND);

    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    body.picture()->unbind();
    glActiveTexture(GL_TEXTURE0);

    KWin::ShaderManager::instance()->popShader();
}
