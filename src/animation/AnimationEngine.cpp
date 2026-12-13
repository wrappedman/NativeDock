#include "animation/AnimationEngine.h"

#include <algorithm>
#include <cmath>

namespace NativeDock {

namespace {
    constexpr float kPi = 3.14159265358979f;
    constexpr float kScaleSpeed = 18.0f;   // 1/s — magnification ease
    constexpr float kAlongSpeed = 30.0f;   // 1/s — icons sliding to make room while dragging
    constexpr float kLiftSpeed = 14.0f;
    constexpr float kHoverSpeed = 12.0f;
    constexpr float kHideSpeed  = 9.0f;
    constexpr float kBounceDuration = 0.42f;
    constexpr float kBounceHeight = 22.0f;  // DIPs
    // macOS hops twice: the second hop is lower and slightly quicker than the first, which
    // reads as the icon dropping back into the dock instead of repeating the same jump.
    constexpr float kBounceDecay = 0.45f;
    constexpr float kBounceQuicken = 0.80f;
    constexpr float kEps = 0.0008f;
}

void AnimationEngine::Resize(size_t count) {
    m_states.resize(count);
}

void AnimationEngine::Reset() {
    for (auto& s : m_states) {
        s.alongInit = false;
        s.bouncesLeft = 0;
        s.bouncesTotal = 0;
        s.bounceOffset = 0.0f;
        s.targetLift = s.lift = 0.0f;
    }
}

void AnimationEngine::SetTargetScale(size_t i, float s) {
    if (i < m_states.size()) m_states[i].targetScale = std::max(1.0f, s);
}

void AnimationEngine::SetTargetAlong(size_t i, float a) {
    if (i >= m_states.size()) return;
    auto& st = m_states[i];
    st.targetAlong = a;
    if (!st.alongInit) {
        st.along = a;          // first placement: no slide-in from zero
        st.alongInit = true;
    }
}

void AnimationEngine::SetTargetLift(size_t i, float l) {
    if (i < m_states.size()) m_states[i].targetLift = std::clamp(l, 0.0f, 1.0f);
}

void AnimationEngine::SetTargetHover(size_t i, float h) {
    if (i < m_states.size()) m_states[i].targetHover = std::clamp(h, 0.0f, 1.0f);
}

void AnimationEngine::SetHovered(int hoveredIndex) {
    for (size_t i = 0; i < m_states.size(); ++i) {
        m_states[i].targetHover = (static_cast<int>(i) == hoveredIndex) ? 1.0f : 0.0f;
    }
}

void AnimationEngine::TriggerBounce(size_t i, int times) {
    if (i >= m_states.size()) return;
    auto& st = m_states[i];
    st.bouncesLeft = std::max(st.bouncesLeft, times);
    st.bouncesTotal = st.bouncesLeft;   // remembers how many hops this bounce has
    st.bouncePhase = 0.0f;
}

void AnimationEngine::StopBounce(size_t i) {
    if (i >= m_states.size()) return;
    m_states[i].bouncesLeft = 0;
    m_states[i].bouncesTotal = 0;
    m_states[i].bouncePhase = 0.0f;
    m_states[i].bounceOffset = 0.0f;
}

bool AnimationEngine::Step(float dt) {
    dt = std::clamp(dt, 0.0f, 0.1f);
    const float aScale = 1.0f - std::exp(-dt * kScaleSpeed);
    const float aAlong = 1.0f - std::exp(-dt * kAlongSpeed);
    const float aLift  = 1.0f - std::exp(-dt * kLiftSpeed);
    const float aHover = 1.0f - std::exp(-dt * kHoverSpeed);
    const float aHide  = 1.0f - std::exp(-dt * kHideSpeed);

    bool active = false;

    for (auto& st : m_states) {
        float d = st.targetScale - st.scale;
        if (std::fabs(d) > kEps) { st.scale += d * aScale; active = true; } else st.scale = st.targetScale;

        d = st.targetAlong - st.along;
        if (std::fabs(d) > kEps) { st.along += d * aAlong; active = true; } else st.along = st.targetAlong;

        d = st.targetLift - st.lift;
        if (std::fabs(d) > kEps) { st.lift += d * aLift; active = true; } else st.lift = st.targetLift;

        d = st.targetHover - st.hover;
        if (std::fabs(d) > kEps) { st.hover += d * aHover; active = true; } else st.hover = st.targetHover;

        if (st.bouncesLeft > 0) {
            const int hop = std::max(0, st.bouncesTotal - st.bouncesLeft);   // 0 = the first, highest hop
            st.bouncePhase += dt / (kBounceDuration * (hop == 0 ? 1.0f : kBounceQuicken));
            if (st.bouncePhase >= 1.0f) {
                st.bouncesLeft -= 1;
                st.bouncePhase = 0.0f;
                st.bounceOffset = 0.0f;
                if (st.bouncesLeft <= 0) {
                    st.bouncesLeft = 0;
                    st.bouncesTotal = 0;
                }
            } else {
                const float t = st.bouncePhase;
                const float height = kBounceHeight * (hop == 0 ? 1.0f : kBounceDecay);
                st.bounceOffset = height * 4.0f * t * (1.0f - t);
            }
            active = true;
        }
    }

    const float dh = m_hideTarget - m_hide;
    if (std::fabs(dh) > 0.0005f) {
        m_hide += dh * aHide;
        if (std::fabs(m_hideTarget - m_hide) < 0.002f) m_hide = m_hideTarget;
        active = true;
    }

    return active;
}

float AnimationEngine::Scale(size_t i) const        { return i < m_states.size() ? m_states[i].scale : 1.0f; }
float AnimationEngine::Along(size_t i) const        { return i < m_states.size() ? m_states[i].along : 0.0f; }
float AnimationEngine::Lift(size_t i) const         { return i < m_states.size() ? m_states[i].lift : 0.0f; }
float AnimationEngine::Hover(size_t i) const        { return i < m_states.size() ? m_states[i].hover : 0.0f; }
float AnimationEngine::BounceOffset(size_t i) const { return i < m_states.size() ? m_states[i].bounceOffset : 0.0f; }

} // namespace NativeDock
