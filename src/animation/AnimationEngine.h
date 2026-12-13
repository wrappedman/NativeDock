#pragma once

#include <cstddef>
#include <vector>

namespace NativeDock {

// Per-entry animated state. Everything is in DIPs along the dock axis; the renderer
// converts to screen space. Values are eased towards their targets every Step().
struct EntryAnim {
    float scale = 1.0f;         // magnification
    float targetScale = 1.0f;

    float along = 0.0f;         // position along the dock axis (DIPs)
    float targetAlong = 0.0f;
    bool alongInit = false;

    float lift = 0.0f;          // 0..1 while being dragged (icon floats above the dock)
    float targetLift = 0.0f;

    float hover = 0.0f;         // 0..1 hover fade (used for the settings button glow)
    float targetHover = 0.0f;

    int bouncesLeft = 0;
    int bouncesTotal = 0;       // hops requested by the last TriggerBounce (for the decay)
    float bouncePhase = 0.0f;   // 0..1 within the current bounce
    float bounceOffset = 0.0f;  // DIPs
};

class AnimationEngine {
public:
    void Resize(size_t count);
    void Reset();
    size_t Size() const { return m_states.size(); }

    void SetTargetScale(size_t i, float s);
    void SetTargetAlong(size_t i, float a);
    void SetTargetLift(size_t i, float l);
    void SetTargetHover(size_t i, float h);
    void SetHovered(int hoveredIndex);  // -1 none; sets hover targets for all entries

    void TriggerBounce(size_t i, int times = 2);
    void StopBounce(size_t i);

    // Auto-hide slide: 0 = fully visible, 1 = fully off-screen.
    void SetHidden(bool hidden) { m_hideTarget = hidden ? 1.0f : 0.0f; }
    float HideOffset() const { return m_hide; }
    bool IsHiddenTarget() const { return m_hideTarget > 0.5f; }

    // Advances all animations; returns true while anything is still moving.
    bool Step(float dtSeconds);

    float Scale(size_t i) const;
    float Along(size_t i) const;
    float Lift(size_t i) const;
    float Hover(size_t i) const;
    float BounceOffset(size_t i) const;

private:
    std::vector<EntryAnim> m_states;
    float m_hide = 0.0f;
    float m_hideTarget = 0.0f;
};

} // namespace NativeDock
