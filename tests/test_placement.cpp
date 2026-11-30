// Platform-independent regression tests for dock positioning.
#include "display/PlacementMath.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <initializer_list>

using NativeDock::PlaceDockAlong;

int main() {
    // Different dock sizes, including an asymmetric transparent margin and a second monitor.
    for (int start : {0, -1920, 1920}) {
        for (int window : {250, 500, 1200}) {
            for (int left : {10, 60, 100}) {
                for (int right : {10, 60, 100}) {
                    int x = PlaceDockAlong(start, 1920, left, right, window, 8, 1);
                    int pillCenter2 = 2 * (x + left) + window - left - right;
                    assert(pillCenter2 >= 2 * start + 1919 && pillCenter2 <= 2 * start + 1920);
                    x = PlaceDockAlong(start, 1920, left, right, window, 8, 0);
                    assert(x + left == start + 8);
                    x = PlaceDockAlong(start, 1920, left, right, window, 8, 2);
                    assert(x + window - right == start + 1920 - 8);
                }
            }
        }
    }
    std::puts("test_placement: all checks passed");
}
