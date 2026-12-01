#include "ui/imgui/panel/TouchInput.h"

#if defined(__ANDROID__)
#include "ui/imgui/panel/UiRender.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace TouchInput {

    namespace {
        enum class Gesture { Idle, Tap, Scroll, Drag, Context, Ignored };

        struct Rect {
            float x, y, w, h;
            bool contains(float px, float py) const {
                return px >= x && px <= x + w && py >= y && py <= y + h;
            }
        };

        struct Contact {
            Gesture gesture = Gesture::Idle;
            std::uint64_t device = 0, id = 0, started = 0;
            float startX = 0, startY = 0, lastY = 0;
            float scale = 1.0f;
            float velocity = 0.0f;
            std::uint64_t lastMotion = 0;
        };

        Contact contact;
        float flingVelocity = 0.0f;
        std::uint64_t flingAt = 0;
        bool cancelledDrag = false;
        std::vector<Rect> dragAreas;
        constexpr float SLOP = 9.0f;
        constexpr float POINTS_PER_WHEEL = 46.0f;
        constexpr float MAX_SPEED = 4200.0f;
        constexpr float MIN_FLING_SPEED = 60.0f;
        constexpr float FLING_FRICTION = 6.4f;
        constexpr std::uint64_t FLING_RELEASE_MS = 95;
        constexpr std::uint64_t LONG_PRESS_MS = 480;

        void pointer(float x, float y) {
            auto& io = ImGui::GetIO();
            io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
            io.AddMousePosEvent(x, y);
        }

        void button(int index, bool down) {
            auto& io = ImGui::GetIO();
            io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
            io.AddMouseButtonEvent(index, down);
        }

        void scrollBy(float points) {
            auto& io = ImGui::GetIO();
            io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
            io.AddMouseWheelEvent(0.0f, points / POINTS_PER_WHEEL);
        }
    }

    void beginLayout() {
        dragAreas.clear();
    }

    void endLayout() {
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            cancelledDrag = false;
        }
    }

    bool dragCancelled() {
        return cancelledDrag;
    }

    bool scrolling() {
        return contact.gesture == Gesture::Scroll || flingVelocity != 0.0f;
    }

    void dragArea(float x, float y, float w, float h) {
        const auto* draw = UiRender::drawList();
        if (!draw || w <= 0.0f || h <= 0.0f) {
            return;
        }
        const float unit = UiRender::unit();
        const auto low = draw->GetClipRectMin();
        const auto high = draw->GetClipRectMax();
        const float left = std::max(low.x, UiRender::transformX(x) * unit);
        const float top = std::max(low.y, UiRender::transformY(y) * unit);
        const float right = std::min(high.x, UiRender::transformX(x + w) * unit);
        const float bottom = std::min(high.y, UiRender::transformY(y + h) * unit);
        if (right > left && bottom > top) {
            dragAreas.push_back({left, top, right - left, bottom - top});
        }
    }

    void poll(std::uint64_t now) {
        if (flingVelocity != 0.0f && now > flingAt) {
            const float elapsed = std::min(0.05f, (now - flingAt) / 1000.0f);
            const float next = flingVelocity * std::exp(-FLING_FRICTION * elapsed);
            scrollBy((flingVelocity - next) / FLING_FRICTION);
            flingVelocity = std::abs(next) >= MIN_FLING_SPEED ? next : 0.0f;
            flingAt = now;
        }
        if (contact.gesture == Gesture::Tap && now - contact.started >= LONG_PRESS_MS) {
            contact.gesture = Gesture::Context;
            pointer(contact.startX, contact.startY);
            button(ImGuiMouseButton_Right, true);
            button(ImGuiMouseButton_Right, false);
        }
    }

    void cancel() {
        flingVelocity = 0.0f;
        if (contact.gesture == Gesture::Drag) {
            cancelledDrag = true;
            button(ImGuiMouseButton_Left, false);
        }
        contact = {};
    }

    void finger(Phase phase, std::uint64_t device, std::uint64_t id, float x, float y, float density,
                std::uint64_t now) {
        if (phase == Phase::Down) {
            if (contact.gesture != Gesture::Idle) {
                return;
            }
            const bool drag = std::ranges::any_of(dragAreas, [=](const Rect& area) { return area.contains(x, y); });
            flingVelocity = 0.0f;
            contact = {drag ? Gesture::Drag : Gesture::Tap, device, id, now, x, y, y,
                       std::max(0.5f, density), 0.0f, now};
            pointer(x, y);
            if (drag) {
                button(ImGuiMouseButton_Left, true);
            }
            return;
        }
        if (contact.gesture == Gesture::Idle || contact.device != device || contact.id != id) {
            return;
        }
        if (phase == Phase::Cancel) {
            cancel();
            return;
        }
        if (contact.gesture == Gesture::Tap) {
            const float dx = std::abs(x - contact.startX), dy = std::abs(y - contact.startY);
            if (std::max(dx, dy) >= SLOP * contact.scale) {
                contact.gesture = dy >= dx ? Gesture::Scroll : Gesture::Ignored;
            }
        }
        if (contact.gesture == Gesture::Drag) {
            pointer(x, y);
        } else if (contact.gesture == Gesture::Scroll) {
            const float distance = (y - contact.lastY) / contact.scale;
            if (distance != 0.0f) {
                scrollBy(distance);
                contact.lastY = y;
                if (now > contact.lastMotion) {
                    const float elapsed = (now - contact.lastMotion) / 1000.0f;
                    const float speed = std::clamp(distance / elapsed, -MAX_SPEED, MAX_SPEED);
                    const float weight = 1.0f - std::exp(-elapsed / 0.032f);
                    contact.velocity = std::lerp(contact.velocity, speed, weight);
                    contact.lastMotion = now;
                }
            }
        }
        if (phase == Phase::Up) {
            poll(now);
            if (contact.gesture == Gesture::Tap) {
                pointer(contact.startX, contact.startY);
                button(ImGuiMouseButton_Left, true);
                button(ImGuiMouseButton_Left, false);
            } else if (contact.gesture == Gesture::Drag) {
                button(ImGuiMouseButton_Left, false);
            } else if (contact.gesture == Gesture::Scroll && now - contact.lastMotion < FLING_RELEASE_MS &&
                       std::abs(contact.velocity) >= MIN_FLING_SPEED) {
                flingVelocity = contact.velocity;
                flingAt = now;
            }
            contact = {};
        }
    }
}
#endif
