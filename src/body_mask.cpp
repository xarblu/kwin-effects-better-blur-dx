#include "body_mask.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace {

/// What a span, i.e. the pixels between two breaks in a line, says about its pixels
enum Vote : uint8_t {
    Outside = 1 << 0,   ///< fades out, or is a curved ramp that comes from the border of the picture
    Valley = 1 << 1,    ///< shadow between two parts of the body
    Protected = 1 << 2, ///< even ramp inside of the picture, like a gradient
    Flat = 1 << 3,      ///< has the opacity most of the span has
};

// The largest effect of rounding by up to 1/2 per value on a third difference (1, 3, 3, 1),
// on a second difference (1, 2, 1) and on the difference of two values
constexpr int THIRD_DIFFERENCE_ROUNDING = 4;
constexpr int SECOND_DIFFERENCE_ROUNDING = 2;
constexpr int DIFFERENCE_ROUNDING = 1;

// values in a third difference, nothing can be said about anything shorter
constexpr int MIN_SPAN = 4;

struct Lines {
    int width;
    int height;
    std::vector<uint8_t> votes;
    std::vector<uint8_t> starts; ///< whether a span starts at this pixel
    bool hasShadow{false};       ///< any curved ramp at all that isn't just an antialiased edge
};

class LineAnalyzer
{
public:
    explicit LineAnalyzer(int width)
        : m_width(width)
        , m_steps((width + 1) * 4)
        , m_breaks(width * 4)
        , m_alpha(width)
        , m_alphaSteps(width + 1)
        , m_peaks(width + 1)
        , m_rises(width)
    {
    }

    void analyze(const uint8_t *line, uint8_t *starts, uint8_t *votes)
    {
        findStarts(line, starts);
        std::fill(m_rises.begin(), m_rises.end(), 0);
        for (int first = 0; first < m_width;) {
            const auto next = static_cast<const uint8_t *>(std::memchr(starts + first + 1, 1, m_width - first - 1));
            const int last = next ? next - starts - 1 : m_width - 1;
            judge(first, last, votes);
            first = last + 1;
        }
    }

    /// where the last line rises inwards three times in a row
    const std::vector<uint8_t> &rises() const
    {
        return m_rises;
    }

private:
    void findStarts(const uint8_t *line, uint8_t *starts)
    {
        // m_steps[i] is the step from pixel i - 1 to i, nothing is known about those at the border
        const int values = m_width * 4;
        for (int i = 4; i < values; ++i) {
            m_steps[i] = line[i] - line[i - 4];
        }
        for (int i = 0; i < m_width; ++i) {
            m_alpha[i] = line[i * 4 + 3];
        }
        for (int i = 1; i < m_width; ++i) {
            m_alphaSteps[i] = m_alpha[i] - m_alpha[i - 1];
        }

        const int16_t *steps = m_steps.data();
        int16_t *breaks = m_breaks.data();
        for (int i = 8; i < values - 4; ++i) {
            const int16_t before = steps[i - 4];
            const int16_t step = steps[i];
            const int16_t after = steps[i + 4];
            const int16_t size = std::abs(step);
            breaks[i] = (std::abs(int16_t(2 * step - before - after)) > THIRD_DIFFERENCE_ROUNDING)
                & (size >= std::abs(before)) & (size >= std::abs(after));
        }
        for (int i = 2; i < m_width - 1; ++i) {
            uint64_t channels;
            std::memcpy(&channels, breaks + i * 4, sizeof(channels));
            m_peaks[i] = channels != 0;
        }

        std::memcpy(starts, m_peaks.data(), m_width);
        starts[0] = 1;

        // A ramp can also end in a plateau without any step standing out
        const auto &a = m_alphaSteps;
        for (int i = 3; i < m_width - 2; ++i) {
            if (a[i] == 0 || m_peaks[i - 1] || m_peaks[i] || m_peaks[i + 1]) {
                continue;
            }
            const bool falls = a[i - 1] == 0 && a[i - 2] == 0 && a[i] + a[i + 1] < -SECOND_DIFFERENCE_ROUNDING;
            const bool rises = a[i + 1] == 0 && a[i + 2] == 0 && a[i - 1] + a[i] > SECOND_DIFFERENCE_ROUNDING;
            starts[i] = falls || rises;
        }
    }

    void judge(int first, int last, uint8_t *votes)
    {
        const int length = last - first + 1;
        const int middle = (first + last) / 2;
        const int16_t *alpha = m_alpha.data();
        const int16_t common = alpha[middle];

        int16_t lowest = 255;
        int same = 0;
        for (int i = first; i <= last; ++i) {
            lowest = std::min(lowest, alpha[i]);
            same += alpha[i] == common;
        }
        // The pixels at both ends can be a mix with what is next to the span
        int16_t bottom = 255;
        for (int i = first + 1; i < last; ++i) {
            bottom = std::min(bottom, alpha[i]);
        }
        int16_t smallestStep = 256;
        int16_t largestStep = -256;
        for (int i = first + 1; i <= last; ++i) {
            smallestStep = std::min(smallestStep, m_alphaSteps[i]);
            largestStep = std::max(largestStep, m_alphaSteps[i]);
        }

        const bool atStart = first == 0;
        const bool atEnd = last == m_width - 1;
        const bool atBorder = atStart || atEnd;

        // Steps of an even ramp differ by one at most, and it doesn't stray from the line between its ends
        const int64_t stray = int64_t(alpha[middle] - alpha[first]) * (length - 1)
            - int64_t(alpha[last] - alpha[first]) * (middle - first);
        const bool curved = largestStep - smallestStep > DIFFERENCE_ROUNDING || std::llabs(stray) > length - 1;

        uint8_t vote = 0;
        if (lowest == 0 || (length >= MIN_SPAN && atBorder && curved)) {
            vote |= Outside;
        }
        // Shadows get there step by step. A single one, possibly antialiased, is something slightly fainter.
        const int largestChange = std::max<int>(largestStep, -smallestStep);
        const int depth = std::min(alpha[std::min(first + 1, last)], alpha[std::max(last - 1, first)]) - bottom;
        if (depth > largestChange + DIFFERENCE_ROUNDING) {
            vote |= Valley;
        }
        if (lowest > 0 && !atBorder && !curved && length >= MIN_SPAN) {
            vote |= Protected;
        }

        if (length >= MIN_SPAN && 2 * same > length) {
            for (int i = first; i <= last; ++i) {
                votes[i] = vote | (alpha[i] == common ? Flat : 0);
            }
        } else {
            std::fill(votes + first, votes + last + 1, vote);
        }

        if (curved && atBorder && length < m_width) {
            const auto inwards = [&](int i) {
                return (atStart && m_alphaSteps[i + 1] > 0) || (atEnd && m_alphaSteps[i + 1] < 0);
            };
            for (int i = first; i + 3 <= last; ++i) {
                m_rises[i] = inwards(i) && inwards(i + 1) && inwards(i + 2);
            }
        }
    }

    const int m_width;
    std::vector<int16_t> m_steps;
    std::vector<int16_t> m_breaks;
    std::vector<int16_t> m_alpha;
    std::vector<int16_t> m_alphaSteps;
    std::vector<uint8_t> m_peaks;
    std::vector<uint8_t> m_rises;
};

Lines analyzeLines(const uint8_t *pixels, int width, int height, const std::atomic_bool &cancelled)
{
    Lines lines{width, height, std::vector<uint8_t>(size_t(width) * height), std::vector<uint8_t>(size_t(width) * height)};
    LineAnalyzer analyzer(width);
    std::vector<uint8_t> risingLines(width);

    for (int y = 0; y < height && !cancelled; ++y) {
        const uint8_t *line = pixels + size_t(y) * width * 4;
        uint8_t *starts = lines.starts.data() + size_t(y) * width;
        uint8_t *votes = lines.votes.data() + size_t(y) * width;
        if (y > 0 && std::memcmp(line, line - width * 4, width * 4) == 0) {
            std::memcpy(starts, starts - width, width);
            std::memcpy(votes, votes - width, width);
        } else {
            analyzer.analyze(line, starts, votes);
        }

        // An antialiased edge can look like a ramp along the edge, but not in several lines
        if (!lines.hasShadow) {
            for (int x = 0; x < width; ++x) {
                risingLines[x] = analyzer.rises()[x] ? risingLines[x] + 1 : 0;
                lines.hasShadow |= risingLines[x] >= MIN_SPAN;
            }
        }
    }
    return lines;
}

template<typename T>
std::vector<T> transposed(const T *in, int width, int height)
{
    constexpr int BLOCK = 32;
    std::vector<T> out(size_t(width) * height);
    for (int blockY = 0; blockY < height; blockY += BLOCK) {
        for (int blockX = 0; blockX < width; blockX += BLOCK) {
            const int endY = std::min(height, blockY + BLOCK);
            const int endX = std::min(width, blockX + BLOCK);
            for (int y = blockY; y < endY; ++y) {
                for (int x = blockX; x < endX; ++x) {
                    out[size_t(x) * height + y] = in[size_t(y) * width + x];
                }
            }
        }
    }
    return out;
}

/// Whether most pixels of a span are outside according to the lines crossing it
std::vector<uint8_t> mostlyOutside(const Lines &lines, const std::vector<uint8_t> &crossing)
{
    std::vector<uint8_t> result(crossing.size());
    for (int y = 0; y < lines.height; ++y) {
        const size_t offset = size_t(y) * lines.width;
        const uint8_t *starts = lines.starts.data() + offset;
        const uint8_t *votes = crossing.data() + offset;
        for (int first = 0; first < lines.width;) {
            const auto next = static_cast<const uint8_t *>(std::memchr(starts + first + 1, 1, lines.width - first - 1));
            const int end = next ? next - starts : lines.width;
            int outside = 0;
            for (int i = first; i < end; ++i) {
                outside += votes[i] & Outside;
            }
            std::fill(result.begin() + offset + first, result.begin() + offset + end, 2 * outside > end - first);
            first = end;
        }
    }
    return result;
}

/**
 * The pixels at the edge are a mix of body and shadow. With c being how much of one is covered
 * by the body, b the opacity of the body and s the one of the shadow
 *
 *   opacity = c * b + (1 - c) * s
 *
 * of which c follows, and what is seen through the body is c * (1 - b) of 1 - opacity.
 */
void blendEdges(const uint8_t *pixels, int width, int height, std::vector<uint8_t> &mask)
{
    // Antialiasing affects one pixel, which can be on either side of the edge
    constexpr int CLEAR_OF_EDGE = 2;
    constexpr int MARGIN = CLEAR_OF_EDGE + 1;

    // of the shadow continued to the edge, 3 times one value minus 2 times another
    constexpr int EXTRAPOLATION_ROUNDING = 3;

    const std::vector<uint8_t> body = mask;
    const auto opacity = [&](int x, int y) {
        return int(pixels[(size_t(y) * width + x) * 4 + 3]);
    };

    std::vector<uint8_t> edges(width);
    for (int y = MARGIN; y < height - MARGIN; ++y) {
        const uint8_t *line = body.data() + size_t(y) * width;
        // Hardly any pixel is at an edge, finding them first allows for looking at many at once
        for (int x = 1; x < width - 1; ++x) {
            const uint8_t *here = line + x;
            const uint8_t *above = here - width;
            const uint8_t *below = here + width;
            edges[x] = ((above[-1] ^ here[0]) | (above[0] ^ here[0]) | (above[1] ^ here[0]) | (here[-1] ^ here[0])
                        | (here[1] ^ here[0]) | (below[-1] ^ here[0]) | (below[0] ^ here[0]) | (below[1] ^ here[0])) & 1;
        }
        for (int x = MARGIN; x < width - MARGIN; ++x) {
            const auto next = static_cast<const uint8_t *>(std::memchr(edges.data() + x, 1, width - MARGIN - x));
            if (!next) {
                break;
            }
            x = next - edges.data();
            const uint8_t *here = line + x;
            const uint8_t *above = here - width;
            const uint8_t *below = here + width;
            const int inwardsX = (above[1] + here[1] + below[1] - above[-1] - here[-1] - below[-1]) / 255;
            const int inwardsY = (below[-1] + below[0] + below[1] - above[-1] - above[0] - above[1]) / 255;
            if ((inwardsX == 0 && inwardsY == 0) || opacity(x, y) == 255) {
                continue;
            }

            // one of the eight neighbors
            const int stepX = 2 * std::abs(inwardsX) >= std::abs(inwardsY) ? (inwardsX > 0) - (inwardsX < 0) : 0;
            const int stepY = 2 * std::abs(inwardsY) >= std::abs(inwardsX) ? (inwardsY > 0) - (inwardsY < 0) : 0;
            const ptrdiff_t reach = CLEAR_OF_EDGE * (ptrdiff_t(stepY) * width + stepX);
            if (!here[reach] || here[-reach]) {
                continue;
            }

            const int inside = opacity(x + CLEAR_OF_EDGE * stepX, y + CLEAR_OF_EDGE * stepY);
            const int near = opacity(x - CLEAR_OF_EDGE * stepX, y - CLEAR_OF_EDGE * stepY);
            const int far = opacity(x - MARGIN * stepX, y - MARGIN * stepY);
            const int outside = std::clamp(near + CLEAR_OF_EDGE * (near - far), 0, 255);
            if (std::abs(inside - outside) <= EXTRAPOLATION_ROUNDING) {
                continue;
            }
            const float covered = std::clamp(float(opacity(x, y) - outside) / (inside - outside), 0.0f, 1.0f);
            const float share = covered < 1.0f ? covered * (255 - inside) / (255 - opacity(x, y)) : 1.0f;
            mask[size_t(y) * width + x] = std::lround(255.0f * std::min(share, 1.0f));
        }
    }
}

/// Whether the window mostly doesn't reach the border of its picture
bool hasSpaceForShadow(const uint8_t *pixels, int width, int height, const std::array<uint64_t, 256> &histogram)
{
    // the usual opacity of a visible pixel
    uint64_t visible = 0;
    for (int opacity = 1; opacity < 256; ++opacity) {
        visible += histogram[opacity];
    }
    int usual = 0;
    for (uint64_t seen = 0; usual < 255 && 2 * seen <= visible;) {
        seen += histogram[++usual];
    }

    int faint = 0;
    const auto look = [&](int x, int y) {
        faint += 2 * pixels[(size_t(y) * width + x) * 4 + 3] < usual;
    };
    for (int x = 0; x < width; ++x) {
        look(x, 0);
        look(x, height - 1);
    }
    for (int y = 0; y < height; ++y) {
        look(0, y);
        look(width - 1, y);
    }
    return faint > width + height;
}

}

BBDX::Body BBDX::findBody(const uint8_t *pixels, int width, int height, const std::atomic_bool &cancelled)
{
    const size_t count = size_t(width) * height;
    Body body{.mask = std::vector<uint8_t>(count)};
    for (size_t i = 0; i < count; ++i) {
        body.mask[i] = pixels[i * 4 + 3] != 0 ? 255 : 0;
    }
    std::array<uint64_t, 256> histogram{};
    for (size_t i = 0; i < count; ++i) {
        ++histogram[pixels[i * 4 + 3]];
    }
    for (int opacity = 1; opacity < 256; ++opacity) {
        body.opacity += histogram[opacity] * opacity;
    }
    if (std::min(width, height) < MIN_SPAN) {
        return body;
    }

    const Lines rows = analyzeLines(pixels, width, height, cancelled);
    Lines columns;
    {
        std::vector<uint32_t> packed(count);
        std::memcpy(packed.data(), pixels, count * 4);
        packed = transposed(packed.data(), width, height);
        columns = analyzeLines(reinterpret_cast<const uint8_t *>(packed.data()), height, width, cancelled);
    }
    if (cancelled) {
        return {};
    }
    if (!rows.hasShadow && !columns.hasShadow) {
        body.shadow = hasSpaceForShadow(pixels, width, height, histogram) ? Shadow::Unsure : Shadow::None;
        blendEdges(pixels, width, height, body.mask);
        return body;
    }
    body.shadow = Shadow::Found;

    const auto columnVotes = transposed(columns.votes.data(), height, width);
    const auto outsideByColumns = mostlyOutside(rows, columnVotes);
    const auto outsideByRows = transposed(mostlyOutside(columns, transposed(rows.votes.data(), width, height)).data(), height, width);

    // Without branches, for the compiler to do many pixels at once
    static_assert(Outside == 1 && Valley == 1 << 1 && Protected == 1 << 2 && Flat == 1 << 3);
    const uint8_t *rowVotes = rows.votes.data();
    for (size_t i = 0; i < count; ++i) {
        const uint8_t row = rowVotes[i];
        const uint8_t column = columnVotes[i];
        const uint8_t rowAgreed = row & outsideByRows[i] & ~(column >> 2);
        const uint8_t columnAgreed = column & outsideByColumns[i] & ~(row >> 2);
        const uint8_t both = (row | row >> 1) & (column | column >> 1);
        const uint8_t outside = (rowAgreed | columnAgreed | both) & ~((row & column) >> 3) & 1;
        body.mask[i] &= outside - 1;
    }
    blendEdges(pixels, width, height, body.mask);
    return body;
}
