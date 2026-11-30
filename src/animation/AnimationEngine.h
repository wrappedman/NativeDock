#pragma once

#include <vector>

namespace NativeDock {

struct IconAnimState {
    float currentScale = 1.0f;
    float targetScale = 1.0f;
    float bounceOffset = 0.0f;
    float bouncePhase = 0.0f;
    bool isBouncing = false;
};

class AnimationEngine {
public:
    void Resize(size_t count);
    void TriggerBounce(size_t index);
    void UpdateTargets(
        const std::vector<float>& iconCenters,
        float cursorPos,
        bool cursorInside,
        bool enableMagnification,
        float maxMagnification,
        float radiusPx
    );

    // Returns true if any animation is still active and needs another frame
    bool Step(float dtSeconds);

    float GetScale(size_t index) const;
    float GetBounceOffset(size_t index) const;

private:
    std::vector<IconAnimState> m_states;
};

} // namespace NativeDock
