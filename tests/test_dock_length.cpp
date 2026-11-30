#include "renderer/DockLength.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cmath>
#include <cstdio>

using NativeDock::ComputeDockLength;

static bool near(float a, float b) { return std::fabs(a - b) < 0.001f; }

int main() {
    // Automatic uses the content; adding an item grows the body.
    auto a = ComputeDockLength(400, 10, true, 800, 1920);
    auto b = ComputeDockLength(500, 10, true, 800, 1920);
    assert(near(a.inner + 20, 420) && near(a.fit, 1));
    assert(near(b.inner + 20, 520) && near(b.fit, 1));

    // Manual remains fixed while items are added or removed. Long rows fit by scaling.
    a = ComputeDockLength(400, 10, false, 800, 1920);
    b = ComputeDockLength(1200, 10, false, 800, 1920);
    assert(near(a.inner + 20, 800) && near(a.fit, 1));
    assert(near(b.inner + 20, 800) && near(b.fit * 1200, b.inner));
    assert(near(ComputeDockLength(0, 10, false, 800, 1920).inner + 20, 800));

    // The visible background is capped at the monitor's work area, in either mode.
    a = ComputeDockLength(2000, 10, true, 800, 1000);
    b = ComputeDockLength(400, 10, false, 2000, 1000);
    assert(near(a.inner + 20, 1000) && near(a.fit * 2000, a.inner));
    assert(near(b.inner + 20, 1000) && near(b.fit, 1));
    std::puts("test_dock_length: all checks passed");
}
