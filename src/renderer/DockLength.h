#pragma once

#include <algorithm>

namespace NativeDock {

struct DockLengthResult {
    float inner; // background length excluding its two padding margins
    float fit;   // scale applied to the icon sizes and gaps
};

// Lengths are device-independent pixels. A manual length includes both padding margins.
// When contents do not fit, scale them together rather than clipping or changing the length.
// A positive available length constrains the pill to the current monitor's work area.
inline DockLengthResult ComputeDockLength(float content, float pad, bool automatic,
                                          float manualLength, float available) {
    const float padding = std::max(0.0f, 2.0f * pad);
    float length = automatic ? std::max(0.0f, content) + padding
                             : std::max(padding, manualLength);
    if (available > 0.0f) length = std::min(length, std::max(padding, available));
    const float inner = std::max(0.0f, length - padding);
    const float fit = content > 0.0f ? std::min(1.0f, inner / content) : 1.0f;
    return {inner, fit};
}

} // namespace NativeDock
