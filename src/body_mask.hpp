#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

namespace BBDX {

enum class Shadow {
    None,
    /// None found, but there is space for one. It could be too faint, e.g. while the window fades in.
    Unsure,
    Found,
};

struct Body {
    /**
     * How much of what can be seen through a pixel is seen through the body: 255 in the body, 0 outside
     * of it, something in between only for the antialiased pixels at its edge. Empty when cancelled.
     */
    std::vector<uint8_t> mask;
    Shadow shadow{Shadow::None};
    uint64_t opacity{0};       ///< sum of all pixels
};

/**
 * Tells the body of a window from the shadow it drew itself.
 *
 * A soft shadow is a smooth ramp, which breaks where the body begins. How large a break has to be is
 * not a matter of taste: it has to exceed what rounding to 8 bit can do to a smooth ramp.
 * Neither size, strength, color nor number of the shadows matter, nor the shape of the window.
 *
 * Hard shadows can't be told from a border and count as body. So does everything
 * that isn't fully transparent if there is no shadow at all.
 *
 * Has no dependencies on KWin on purpose, so it can be tested on its own.
 *
 * @param pixels premultiplied RGBA, 8 bit each
 */
Body findBody(const uint8_t *pixels, int width, int height, const std::atomic_bool &cancelled);

}
