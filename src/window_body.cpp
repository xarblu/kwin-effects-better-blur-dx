#include "window_body.hpp"

#include "body_mask.hpp"
#include "kwin_compat.hpp"
#include "utils.h"

#include <core/rendertarget.h>
#include <core/renderviewport.h>
#include <effect/effecthandler.h>
#include <effect/effectwindow.h>
#include <scene/scene.h>
#include <scene/surfaceitem.h>
#include <scene/windowitem.h>

#include <QLoggingCategory>
#include <QMetaObject>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <cmath>
#include <vector>

Q_LOGGING_CATEGORY(WINDOW_BODY, "kwin_effect_better_blur_dx.window_body", QtInfoMsg)

using namespace std::chrono_literals;

// Windows that keep changing are looked at less often, by waiting for a multiple of the time the last
// look took. This keeps a thread busy for 5% of the time at most, or for half of it while the result changes.
static constexpr int WAIT_UNCHANGED = 19;
static constexpr int WAIT_CHANGED = 1;

// Windows that fade in change with every frame. This is a few of them, even if frames get dropped.
static constexpr auto FADE_PAUSE = 100ms;

struct BBDX::WindowBody::Job {
    WindowBody *owner; // only for the main thread
    uint64_t contents;
    QSize size;
    std::chrono::steady_clock::time_point started;
    std::atomic_bool cancelled{false};
    std::vector<uint8_t> pixels;
    Body body;
};

BBDX::WindowBody::WindowBody(KWin::EffectWindow *w, QObject *receiver, QThreadPool *threads)
    : m_window{w}
    , m_receiver{receiver}
    , m_threads{threads}
{
}

BBDX::WindowBody::~WindowBody() {
    if (m_job) {
        m_job->owner = nullptr;
        m_job->cancelled = true;
    }
    dropPixelBuffer();
    if (m_mask) {
        glDeleteTextures(1, &m_mask);
    }
}

void BBDX::WindowBody::dropPixelBuffer() {
    if (m_pixelsReady) {
        glDeleteSync(m_pixelsReady);
        m_pixelsReady = nullptr;
    }
    if (m_pixelBuffer) {
        glDeleteBuffers(1, &m_pixelBuffer);
        m_pixelBuffer = 0;
    }
}

void BBDX::WindowBody::update() {
    if (m_failed) {
        return;
    }
    if (!updatePicture()) {
        qCWarning(WINDOW_BODY) << BBDX::LOG_PREFIX << "Failed to get the contents of" << m_window->windowClass();
        m_failed = true;
        return;
    }
    startMeasuring();
}

bool BBDX::WindowBody::updatePicture() {
#if KWIN_VERSION < KWIN_VERSION_CODE(6, 6, 90)
    // see Window::needsShape()
    return false;
#else
    // Everything the window drew, with the pixels it drew: scaling them
    // would add to the rounding errors that findBody() allows for
    const KWin::RectF geometry = m_window->bufferGeometry();
    const auto surfaceItem = m_window->windowItem()->surfaceItem();
    qreal scale = 1.0;
    if (surfaceItem && !surfaceItem->destinationSize().isEmpty() && !surfaceItem->bufferSize().isEmpty()) {
        const QSizeF logical = surfaceItem->destinationSize();
        const KWin::RectF source = surfaceItem->bufferSourceBox();
        scale = std::sqrt((source.width() * source.height()) / (logical.width() * logical.height()));
    }
    const QSize size(std::lround(geometry.width() * scale), std::lround(geometry.height() * scale));
    if (size.isEmpty() || !std::isfinite(scale)) {
        return false;
    }

    m_pictureRect = geometry.translated(-m_window->frameGeometry().topLeft());

    if (!m_picture || m_picture->size() != size) {
        m_pictureFramebuffer.reset();
        m_picture = KWin::GLTexture::allocate(GL_RGBA8, size);
        if (!m_picture) {
            return false;
        }
        m_picture->setFilter(GL_LINEAR);
        m_picture->setWrapMode(GL_CLAMP_TO_EDGE);
        m_pictureFramebuffer = std::make_unique<KWin::GLFramebuffer>(m_picture.get());
        if (!m_pictureFramebuffer->valid()) {
            return false;
        }
        invalidate();
    }
    if (m_painted == m_contents) {
        return true;
    }

    const KWin::RenderTarget renderTarget{m_pictureFramebuffer.get()};
    const KWin::RenderViewport viewport{geometry, scale, renderTarget, QPoint{}};
    KWin::WindowPaintData data{};

    KWin::GLFramebuffer::pushFramebuffer(m_pictureFramebuffer.get());
    glClearColor(0.0, 0.0, 0.0, 0.0);
    glClear(GL_COLOR_BUFFER_BIT);
    constexpr int mask = KWin::Scene::PAINT_WINDOW_TRANSFORMED;
#if KWIN_VERSION < KWIN_VERSION_CODE(6, 7, 90)
    KWin::effects->drawWindow(renderTarget, viewport, m_window, mask, KWin::Region::infinite(), data);
    const bool success = true;
#else
    const bool success = KWin::effects->drawWindow(renderTarget, viewport, m_window, mask, KWin::Region::infinite(), data);
#endif
    KWin::GLFramebuffer::popFramebuffer();

    m_painted = m_contents;
    return success;
#endif
}

void BBDX::WindowBody::startMeasuring() {
    if (m_job || m_failed || m_startScheduled || !m_picture || m_measured == m_painted) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (now < m_nextStart) {
        m_startScheduled = true;
        QTimer::singleShot(std::chrono::ceil<std::chrono::milliseconds>(m_nextStart - now), &m_timerContext, [this]() {
            m_startScheduled = false;
            if (KWin::effects->makeOpenGLContextCurrent()) {
                startMeasuring();
            }
        });
        return;
    }

    m_job = std::make_shared<Job>();
    m_job->owner = this;
    m_job->contents = m_painted;
    m_job->size = m_picture->size();
    m_job->started = now;

    // Asynchronous, glReadPixels() would wait for everything that was drawn so far
    glGenBuffers(1, &m_pixelBuffer);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pixelBuffer);
    glBufferData(GL_PIXEL_PACK_BUFFER, GLsizeiptr(m_job->size.width()) * m_job->size.height() * 4, nullptr, GL_STREAM_READ);
    KWin::GLFramebuffer::pushFramebuffer(m_pictureFramebuffer.get());
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, m_job->size.width(), m_job->size.height(), GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    KWin::GLFramebuffer::popFramebuffer();
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    m_pixelsReady = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    glFlush();

    waitForPixels();
}

void BBDX::WindowBody::waitForPixels() {
    QTimer::singleShot(1ms, Qt::PreciseTimer, &m_timerContext, [this]() {
        if (!KWin::effects->makeOpenGLContextCurrent()) {
            waitForPixels();
            return;
        }
        switch (glClientWaitSync(m_pixelsReady, 0, 0)) {
        case GL_TIMEOUT_EXPIRED:
            waitForPixels();
            break;
        case GL_ALREADY_SIGNALED:
        case GL_CONDITION_SATISFIED:
            measure();
            break;
        default:
            m_failed = true;
            dropPixelBuffer();
            m_job.reset();
            m_window->addRepaintFull();
        }
    });
}

void BBDX::WindowBody::measure() {
    const size_t bytes = size_t(m_job->size.width()) * m_job->size.height() * 4;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, m_pixelBuffer);
    if (const auto pixels = static_cast<const uint8_t *>(glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, bytes, GL_MAP_READ_BIT))) {
        m_job->pixels.assign(pixels, pixels + bytes);
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    dropPixelBuffer();

    if (m_job->pixels.empty()) {
        m_failed = true;
        m_job.reset();
        m_window->addRepaintFull();
        return;
    }

    m_threads->start([job = m_job, receiver = m_receiver]() {
        if (!job->cancelled) {
            job->body = findBody(job->pixels.data(), job->size.width(), job->size.height(), job->cancelled);
            job->pixels = {};
        }
        QMetaObject::invokeMethod(receiver, [job]() {
            if (job->owner) {
                job->owner->finish();
            }
        }, Qt::QueuedConnection);
    });
}

void BBDX::WindowBody::finish() {
    const auto job = std::exchange(m_job, nullptr);
    m_measured = job->contents;

    const bool changed = !m_used || m_used->size != job->size || m_used->body.mask != job->body.mask;
    const auto now = std::chrono::steady_clock::now();
    m_nextStart = now + (now - job->started) * (changed ? WAIT_CHANGED : WAIT_UNCHANGED);

    if (!KWin::effects->makeOpenGLContextCurrent()) {
        return;
    }

    const bool fadesIn = job->body.opacity > std::exchange(m_lastOpacity, job->body.opacity);
    if (job->body.shadow == Shadow::Unsure && m_used && m_used->size == job->size && m_used->body.shadow == Shadow::Found) {
        // The shadow got too faint to be seen, the window is still the same
    } else if (job->body.shadow == Shadow::Unsure && fadesIn) {
        // There could be a shadow that isn't visible yet. Stay with what is known, unless this is all there is.
        QTimer::singleShot(FADE_PAUSE, &m_timerContext, [this, job]() {
            if (m_contents == job->contents && KWin::effects->makeOpenGLContextCurrent()) {
                use(job);
            }
        });
    } else if (changed) {
        use(job);
    }

    startMeasuring();
}

void BBDX::WindowBody::use(const std::shared_ptr<Job> &job) {
    qCDebug(WINDOW_BODY) << BBDX::LOG_PREFIX << "Found the body of" << m_window->windowClass() << job->size
                         << "shadow" << int(job->body.shadow) << "after"
                         << std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - job->started).count() << "us";

    if (!m_mask) {
        glGenTextures(1, &m_mask);
    }
    glBindTexture(GL_TEXTURE_2D, m_mask);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, job->size.width(), job->size.height(), 0, GL_RED, GL_UNSIGNED_BYTE, job->body.mask.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    m_maskSize = job->size;
    m_used = job;
    m_window->addRepaintFull();
}
