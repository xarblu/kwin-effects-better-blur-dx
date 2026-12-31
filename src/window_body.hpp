#pragma once

#include "kwin_compat.hpp"

#include <opengl/glframebuffer.h>
#include <opengl/gltexture.h>

#include <epoxy/gl.h>

#include <QObject>
#include <QSize>

#include <chrono>
#include <cstdint>
#include <memory>

class QThreadPool;

namespace KWin {
    class EffectWindow;
}

namespace BBDX {

/**
 * Knows which pixels of a window are its body, and which ones are
 * a shadow the window drew itself. See findBody().
 *
 * Keeps a copy of the window's contents, which gets looked at in a thread whenever it changed.
 * Must be created, used and destroyed with a current OpenGL context.
 */
class WindowBody {
public:
    /**
     * @param receiver lives in the main thread and outlives everything started in threads
     */
    WindowBody(KWin::EffectWindow *w, QObject *receiver, QThreadPool *threads);
    ~WindowBody();

    WindowBody(const WindowBody &) = delete;
    WindowBody &operator=(const WindowBody &) = delete;

    /**
     * To be called when the contents of the window change
     */
    void invalidate() { ++m_contents; }

    /**
     * To be called before painting the window
     */
    void update();

    /**
     * Whether it's impossible to find out about this window
     */
    bool failed() const { return m_failed; }

    /**
     * Whether something is known, possibly about slightly older contents
     */
    bool known() const { return m_mask != 0; }

    /**
     * Current contents of the window
     */
    KWin::GLTexture *picture() const { return m_picture.get(); }

    /**
     * What the picture shows, relative to the frame geometry and in logical pixels
     */
    KWin::RectF pictureRect() const { return m_pictureRect; }

    /**
     * Texture that is 1.0 in the body and 0.0 elsewhere. Its size
     * lags behind the one of the picture when the window gets resized.
     */
    GLuint mask() const { return m_mask; }
    QSize maskSize() const { return m_maskSize; }

private:
    struct Job;

    bool updatePicture();
    void startMeasuring();
    void waitForPixels();
    void measure();
    void finish();
    void use(const std::shared_ptr<Job> &job);
    void dropPixelBuffer();

    KWin::EffectWindow *const m_window;
    QObject *const m_receiver;
    QThreadPool *const m_threads;
    QObject m_timerContext;

    std::unique_ptr<KWin::GLTexture> m_picture;
    std::unique_ptr<KWin::GLFramebuffer> m_pictureFramebuffer;
    KWin::RectF m_pictureRect;

    GLuint m_mask{0};
    QSize m_maskSize;

    // Contents of the window, those in the picture, and those the mask was made from
    uint64_t m_contents{1};
    uint64_t m_painted{0};
    uint64_t m_measured{0};

    std::shared_ptr<Job> m_job;
    GLuint m_pixelBuffer{0};
    GLsync m_pixelsReady{nullptr};
    std::shared_ptr<Job> m_used; // the one the mask is from
    uint64_t m_lastOpacity{0};
    std::chrono::steady_clock::time_point m_nextStart{};
    bool m_startScheduled{false};
    bool m_failed{false};
};

}
