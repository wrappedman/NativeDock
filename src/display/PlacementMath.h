#pragma once

namespace NativeDock {

// Position a window so its visible pill, not its transparent margins, is aligned to the work area.
// `alignment` is 0 (start), 1 (center), or 2 (end), matching DockAlignment.
inline int PlaceDockAlong(int workStart, int workLength, int startOffset, int endOffset,
                          int windowLength, int margin, int alignment) {
    if (alignment == 0) return workStart + margin - startOffset;
    if (alignment == 2) return workStart + workLength - margin + endOffset - windowLength;
    const int pillLength = windowLength - startOffset - endOffset;
    return workStart + (workLength - pillLength) / 2 - startOffset;
}

} // namespace NativeDock
