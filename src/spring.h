// Damped spring with an exact (closed-form) step, so motion looks the same at
// 60, 120 or 165 Hz and can be redirected mid-flight without losing velocity.
#pragma once
#include <cmath>
#include <initializer_list>

struct Spring {
    double x = 0, v = 0, target = 0;
    double response = 0.30;  // seconds; smaller = faster
    double damping = 0.86;   // 1 = no overshoot, lower = bouncier

    void snap(double value) { x = target = value; v = 0; }

    void step(double dt) {
        const double w = 6.283185307179586 / response, z = damping, d = x - target;
        if (z < 0.9999) {
            const double wd = w * std::sqrt(1 - z * z), e = std::exp(-z * w * dt);
            const double c = std::cos(wd * dt), s = std::sin(wd * dt), b = (v + z * w * d) / wd;
            x = target + e * (d * c + b * s);
            v = e * ((b * wd - z * w * d) * c - (d * wd + z * w * b) * s);
        } else {
            const double e = std::exp(-w * dt), b = v + w * d;
            x = target + (d + b * dt) * e;
            v = (b - w * (d + b * dt)) * e;
        }
    }
    bool settled(double eps) const { return std::fabs(x - target) < eps && std::fabs(v) < eps * 20; }
};

struct SpringRect {
    Spring l, t, r, b;
    void tune(double response, double damping) {
        for (Spring* s : {&l, &t, &r, &b}) { s->response = response; s->damping = damping; }
    }
    void snap(double L, double T, double R, double B) { l.snap(L); t.snap(T); r.snap(R); b.snap(B); }
    void aim(double L, double T, double R, double B) { l.target = L; t.target = T; r.target = R; b.target = B; }
    void step(double dt) { l.step(dt); t.step(dt); r.step(dt); b.step(dt); }
    bool settled(double e) const { return l.settled(e) && t.settled(e) && r.settled(e) && b.settled(e); }
};
