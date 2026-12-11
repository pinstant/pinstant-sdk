// hello-cpp - Pinstant SDK sample in C++ (freestanding: no exceptions/RTTI).
//   Bouncing boxes kept in a std::array, sorted with std::sort, classes with
//   virtual functions, a static object with a constructor/destructor.
//   Arrows steer the player box, Space adds speed, Esc exits.
// SPDX-License-Identifier: MIT
#include <array>
#include <algorithm>
#include <type_traits>
#include <utility>
#include <new>
#include <pinstant/pin.h>

namespace {

struct Logger {                              // static object: runs via .init_array / atexit
    Logger() { pin_log("hello-cpp: static constructor ran"); }
    ~Logger() { pin_log("hello-cpp: static destructor ran"); }
} logger;

class Entity {
public:
    virtual ~Entity() = default;
    virtual void update() = 0;
    virtual uint32_t color() const = 0;
    int x = 0, y = 0, size = 16;
};

class Bouncer final : public Entity {
public:
    Bouncer(int x0, int y0, int dx, int dy) : dx_(dx), dy_(dy) { x = x0; y = y0; }
    void update() override {
        x += dx_; y += dy_;
        if (x < 0 || x > 640 - size) dx_ = -dx_;
        if (y < 40 || y > 360 - size) dy_ = -dy_;
    }
    uint32_t color() const override { return PIN_RGB(80 + (x & 127), 160, 255 - (y & 127)); }
private:
    int dx_, dy_;
};

class Player final : public Entity {
public:
    void update() override {
        int s = speed_;
        if (pin_key_down(PIN_KEY_LEFT)) x -= s;
        if (pin_key_down(PIN_KEY_RIGHT)) x += s;
        if (pin_key_down(PIN_KEY_UP)) y -= s;
        if (pin_key_down(PIN_KEY_DOWN)) y += s;
        if (pin_key_pressed(PIN_KEY_SPACE)) speed_ = std::min(speed_ + 1, 12);
        x = std::clamp(x, 0, 640 - size);
        y = std::clamp(y, 40, 360 - size);
    }
    uint32_t color() const override { return PIN_RGB(255, 200, 40); }
private:
    int speed_ = 3;
};

static_assert(std::is_polymorphic<Entity>::value, "type_traits works");

} // namespace

int pin_main(int, char **)
{
    pin_fb fb;
    if (pin_fb_init(&fb, 640, 360) < 0) pin_panic("hello-cpp: no framebuffer");
    fb.filter = PIN_FILTER_NEAREST;

    std::array<Entity *, 6> ents{};
    for (size_t i = 0; i + 1 < ents.size(); i++)
        ents[i] = new Bouncer(40 + 90 * (int)i, 60 + 40 * (int)i, 2 + (int)i % 3, 1 + (int)i % 2);
    ents.back() = new Player;
    ents.back()->x = 300; ents.back()->y = 200; ents.back()->size = 24;

    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE)) break;
        for (Entity *e : ents) e->update();
        // draw back to front by y (std::sort on a std::array of pointers)
        std::array<Entity *, 6> order = ents;
        std::sort(order.begin(), order.end(), [](const Entity *a, const Entity *b) { return a->y < b->y; });
        pin_fb_clear(&fb, PIN_RGB(24, 16, 40));
        pin_fb_text(&fb, 12, 12, 2, PIN_RGB(255, 255, 255), "Hello from C++");
        for (const Entity *e : order) pin_fb_rect(&fb, e->x, e->y, e->size, e->size, e->color());
        pin_fb_present(&fb);
    }
    for (Entity *e : ents) delete e;
    pin_fb_free(&fb);
    return 0;
}
