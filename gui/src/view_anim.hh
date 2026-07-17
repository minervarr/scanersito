// The GUI's animation state: three motions, all informational, all ≤ 350 ms.
// Owned by the host, fed from SaleController's change signals + dt.
#pragma once

#include "sale_controller.hh"

#include "animated_float.hh"

#include <algorithm>

namespace gui {

struct ViewAnim {
    AnimatedFloat row_settle{0.0f}; // 1→0: highlight where the scan landed
    AnimatedFloat total_rule{1.0f}; // 0→1: the receipt rule draws in
    AnimatedFloat thumb{0.0f};      // scroll thumb visibility

    uint64_t seen_revision = 0;
    bool     enabled = true; // --lean: weak hardware skips all motion

    // Call once per frame after input/controller work.
    void observe(const SaleController& ctl)
    {
        if (!enabled || ctl.revision() == seen_revision) {
            seen_revision = ctl.revision();
            return;
        }
        seen_revision = ctl.revision();

        if (ctl.last_added_line() > 0) {
            row_settle = AnimatedFloat(1.0f);
            row_settle.set(0.0f, 0.35f, easeInOutCubic);
        }
        total_rule = AnimatedFloat(0.0f);
        total_rule.set(1.0f, 0.25f, easeInOutCubic);
    }

    void on_wheel()
    {
        if (!enabled)
            return;
        thumb = AnimatedFloat(1.0f);
        thumb.set(0.0f, 0.9f, easeInOutCubic); // linger, then fade
    }

    void update(float dt)
    {
        row_settle.update(dt);
        total_rule.update(dt);
        thumb.update(dt);
    }

    bool active() const
    {
        return row_settle.isAnimating() || total_rule.isAnimating() ||
               thumb.isAnimating();
    }

    // GRACIAS opacity derived from the controller's own timer: 200 ms in,
    // 300 ms out — no duplicated state.
    static float thanks_alpha(const SaleController& ctl)
    {
        if (!ctl.thanks_active())
            return 0.0f;
        float remaining = ctl.thanks_remaining();
        float elapsed   = SaleController::kThanksSeconds - remaining;
        float a = std::min({ 1.0f, elapsed / 0.2f, remaining / 0.3f });
        return std::max(0.0f, a);
    }
};

} // namespace gui
