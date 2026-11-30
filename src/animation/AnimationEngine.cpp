#include "AnimationEngine.h"

#include <cmath>
#include <algorithm>

namespace NativeDock {

namespace {
    constexpr float kPi = 3.1415926535f;
    constexpr float kScaleLerpSpeed = 16.0f;
    constexpr float kBounceDuration = 0.55f;
    constexpr float kBounceHeight = 14.0f;
}

void AnimationEngine::Resize(size_t count) {
    m_states.resize(count);
}

void AnimationEngine::TriggerBounce(size_t index) {
    if (index < m_states.size()) {
        m_states[index].isBouncing = true;
        m_states[index].bouncePhase = 0.0f;
    }
}

void AnimationEngine::UpdateTargets(
    const std::vector<float>& iconCenters,
    float cursorPos,
    bool cursorInside,
    bool enableMagnification,
    float maxMagnification,
    float radiusPx
) {
    if (m_states.size() != iconCenters.size()) {
        m_states.resize(iconCenters.size());
    }

    for (size_t i = 0; i < iconCenters.size(); ++i) {
        if (!cursorInside || !enableMagnification || maxMagnification <= 1.0f) {
            m_states[i].targetScale = 1.0f;
        } else {
            float dist = std::fabs(cursorPos - iconCenters[i]);
            if (dist >= radiusPx) {
                m_states[i].targetScale = 1.0f;
            } else {
                float t = 1.0f - (dist / radiusPx);
                float smooth = 0.5f * (1.0f - std::cos(t * kPi));
                m_states[i].targetScale = 1.0f + (maxMagnification - 1.0f) * smooth;
            }
        }
    }
}

bool AnimationEngine::Step(float dtSeconds) {
    bool anyActive = false;
    float alpha = std::clamp(dtSeconds * kScaleLerpSpeed, 0.0f, 1.0f);

    for (auto& st : m_states) {
        float diff = st.targetScale - st.currentScale;
        if (std::fabs(diff) > 0.002f) {
            st.currentScale += diff * alpha;
            anyActive = true;
        } else {
            st.currentScale = st.targetScale;
        }

        if (st.isBouncing) {
            st.bouncePhase += dtSeconds / kBounceDuration;
            if (st.bouncePhase >= 1.0f) {
                st.isBouncing = false;
                st.bouncePhase = 0.0f;
                st.bounceOffset = 0.0f;
            } else {
                st.bounceOffset = std::sin(st.bouncePhase * kPi) * kBounceHeight;
                anyActive = true;
            }
        }
    }

    return anyActive;
}

float AnimationEngine::GetScale(size_t index) const {
    if (index >= m_states.size()) return 1.0f;
    return m_states[index].currentScale;
}

float AnimationEngine::GetBounceOffset(size_t index) const {
    if (index >= m_states.size()) return 0.0f;
    return m_states[index].bounceOffset;
}

} // namespace NativeDock
