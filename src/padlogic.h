// The control pad: what one held key turns the touchpad into.
// Edges act as sliders and buttons, the middle takes swipes and a circle.
// Positions are in millimetres. No Windows dependency, so it can be unit-tested.
#pragma once
#include "recognizer.h"

enum class PadMode { Idle, Volume, Brightness, Seek, Buttons, Middle, Pinch };
enum class Shape { None, Left, Right, Up, Down, UpLeft, UpRight, DownLeft, DownRight, Circle, PinchIn };

class PadTracker {
public:
    static constexpr int kButtons = 5;
    PadMode mode = PadMode::Idle;
    double slide = 0;               // sliders: how far the finger has gone, 1 = whole range
    int steps = 0;                  // seek: whole steps moved since the start
    int button = 0;                 // buttons: the one under the finger
    Shape shape = Shape::None;      // middle and pinch: what it would be if lifted now
    std::vector<Contact> path;      // middle: the line drawn so far
    double ratio = 1;               // pinch: finger spread compared with the start
    double bend = 0;                // middle: how far the line has curved one way, in degrees
    double travel = 0;              // furthest the finger has been from where it landed, in mm

    bool active() const { return mode != PadMode::Idle; }

    void begin(const std::vector<Contact>& c, double width, double height) {
        w_ = width; h_ = height; slide = 0; steps = 0; shape = Shape::None; path.clear(); lost_ = false; ratio = 1; travel = 0; bend = 0; turn_ = 0; heading_ = 1000;
        const Contact& p = c[0];
        a_ = p; length_ = 0; anchor_ = 0;
        const double side = std::min(std::max(w_ * .10, 8.0), 12.0), band = std::min(std::max(h_ * .14, 8.0), 11.0);
        if (c.size() >= 2) startPinch(c[0], c[1]);
        else if (p.y < band) { mode = PadMode::Buttons; pick(p.x); }
        else if (p.x > w_ - side) mode = PadMode::Volume;
        else if (p.x < side) mode = PadMode::Brightness;
        else if (p.y > h_ - band) mode = PadMode::Seek;
        else { mode = PadMode::Middle; path.push_back(p); }
    }

    void update(const std::vector<Contact>& c) {
        if (lost_) return;
        if (mode == PadMode::Pinch) {
            const Contact *p = find(c, a_.id), *q = find(c, b_.id);
            if (!p || !q) { lost_ = true; return; }
            const double r = std::hypot(p->x - q->x, p->y - q->y) / spread0_;
            ratio = r;
            shape = r < (shape == Shape::PinchIn ? .72 : .62) ? Shape::PinchIn : Shape::None;
            return;
        }
        if (mode == PadMode::Middle && c.size() == 2 && length_ < 6) { startPinch(c[0], c[1]); return; }
        const Contact* p = find(c, a_.id);
        if (!p) { lost_ = true; return; }
        travel = std::max(travel, std::hypot(p->x - a_.x, p->y - a_.y));
        switch (mode) {
            case PadMode::Volume: case PadMode::Brightness: slide = (a_.y - p->y) / (h_ * .8); break;
            case PadMode::Seek: {
                const double at = (p->x - a_.x) / kSeek;        // a little stickiness, so a resting finger never flickers
                if (at > steps + 1) steps = (int)std::floor(at);
                if (at < steps - 1) steps = (int)std::ceil(at);
                break;
            }
            case PadMode::Buttons: pick(p->x); break;
            case PadMode::Middle:
                if (std::hypot(p->x - path.back().x, p->y - path.back().y) >= .6) {
                    length_ += std::hypot(p->x - path.back().x, p->y - path.back().y);
                    path.push_back(*p);
                    curve();
                    shape = classify();
                }
                break;
            default: break;
        }
    }
    void end() { mode = PadMode::Idle; }

private:
    static constexpr double kSeek = 7;
    double w_ = 105, h_ = 65, length_ = 0, spread0_ = 1, anchor_ = 0;
    Contact a_{}, b_{};
    bool lost_ = false;
    double turn_ = 0, heading_ = 1000; Contact corner_{};

    static const Contact* find(const std::vector<Contact>& c, int id) { for (auto& k : c) if (k.id == id) return &k; return nullptr; }
    void startPinch(const Contact& p, const Contact& q) {
        mode = PadMode::Pinch; path.clear(); shape = Shape::None; a_ = p; b_ = q;
        spread0_ = std::max(std::hypot(p.x - q.x, p.y - q.y), 12.0);
    }
    void pick(double x) {           // the current button is a little wider than the rest, so it doesn't flicker
        const double cell = w_ / kButtons, at = x / cell;
        if (mode == PadMode::Buttons && anchor_ && at > button - .12 && at < button + 1.12) return;
        anchor_ = 1; button = std::min(std::max((int)at, 0), kButtons - 1);
    }
    void curve() {                  // measured over 2.5 mm pieces, so a shaky straight line doesn't count
        const Contact& p = path.back();
        if (path.size() == 2) corner_ = path.front();
        if (std::hypot(p.x - corner_.x, p.y - corner_.y) < 2.5) return;
        const double h = std::atan2(p.y - corner_.y, p.x - corner_.x) * 57.29577951308232;
        if (heading_ < 999) turn_ += std::remainder(h - heading_, 360.0);
        heading_ = h; corner_ = p; bend = std::fabs(turn_);
    }
    Shape classify() const {
        const Contact &s = path.front(), &e = path.back();
        const double dx = e.x - s.x, dy = e.y - s.y, net = std::hypot(dx, dy);
        if (net >= 9 && net / length_ > .88) {
            static const Shape ring[8] = {Shape::Right, Shape::DownRight, Shape::Down, Shape::DownLeft, Shape::Left, Shape::UpLeft, Shape::Up, Shape::UpRight};
            return ring[((int)std::lround(std::atan2(dy, dx) / .7853981633974483) + 8) % 8];
        }
        if (length_ < 28) return Shape::None;
        double l = s.x, r = s.x, t = s.y, b = s.y;
        for (auto& p : path) { l = std::min(l, p.x); r = std::max(r, p.x); t = std::min(t, p.y); b = std::max(b, p.y); }
        const double bw = r - l, bh = b - t, cx = (l + r) / 2, cy = (t + b) / 2;
        if (std::min(bw, bh) < 7 || std::max(bw, bh) > 2.2 * std::min(bw, bh)) return Shape::None;
        double turn = 0, back = 0, off = 0;
        for (size_t i = 0; i < path.size(); i++) {      // distance from an ideal ellipse, and the angle swept round it
            const double u = (path[i].x - cx) / (bw / 2), v = (path[i].y - cy) / (bh / 2);
            off += std::fabs(std::hypot(u, v) - 1);
            if (!i) continue;
            const double u0 = (path[i - 1].x - cx) / (bw / 2), v0 = (path[i - 1].y - cy) / (bh / 2);
            const double d = std::atan2(u0 * v - v0 * u, u0 * u + v0 * v);
            turn += d; back += std::fabs(d);
        }
        const double deg = std::fabs(turn) * 57.29577951308232;
        return deg > 290 && deg < 560 && back < std::fabs(turn) * 1.25 && off / path.size() < .20 ? Shape::Circle : Shape::None;
    }
};
