#include "../src/padlogic.h"
#include <cstdio>
#include <cstdlib>
static int bad = 0;
#define CHECK(x) do { if (!(x)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
static const double W = 105, H = 65;
typedef std::vector<Contact> C;
template <class F> static PadTracker draw(int n, F f) { PadTracker t; t.begin(f(0.), W, H); for (int i = 1; i <= n; i++) t.update(f((double)i / n)); return t; }
static Shape swipe(double dx, double dy) { return draw(25, [=](double u) { return C{{1, 52 + dx * u, 33 + dy * u}}; }).shape; }
static double noise(double a) { return a * (rand() / (double)RAND_MAX - .5) * 2; }
static Shape circle(double rx, double ry, double from, double sweep, double shake) {
    return draw(60, [=](double u) { double a = (from + sweep * u) * .0174533; return C{{1, 52 + rx * std::cos(a) + noise(shake), 33 + ry * std::sin(a) + noise(shake)}}; }).shape;
}
static Shape lines(std::vector<std::pair<double, double>> p) {
    return draw(60, [=](double u) { double k = u * (p.size() - 1); size_t i = std::min((size_t)k, p.size() - 2); k -= i;
        return C{{1, p[i].first + (p[i + 1].first - p[i].first) * k, p[i].second + (p[i + 1].second - p[i].second) * k}}; }).shape;
}
int main() {
    auto at = [](double x, double y) { PadTracker t; t.begin({{1, x, y}}, W, H); return t.mode; };
    CHECK(at(102, 30) == PadMode::Volume); CHECK(at(3, 30) == PadMode::Brightness); CHECK(at(50, 62) == PadMode::Seek);
    CHECK(at(50, 3) == PadMode::Buttons); CHECK(at(102, 3) == PadMode::Buttons); CHECK(at(50, 33) == PadMode::Middle);
    { auto t = draw(30, [](double u) { return C{{1, 102, 50 - 26 * u}}; }); CHECK(std::fabs(t.slide - .5) < .01); }
    { auto t = draw(30, [](double u) { return C{{1, 102 - 60 * u, 50 - 26 * u}}; }); CHECK(t.mode == PadMode::Volume); }   // drifting off the edge keeps going
    { auto t = draw(60, [](double u) { return C{{1, 30 + 36 * u, 62}}; }); CHECK(t.steps == 5); }
    { auto t = draw(60, [](double u) { return C{{1, 80 - 36 * u, 62}}; }); CHECK(t.steps == -5); }
    { PadTracker t; t.begin({{1, 40, 62}}, W, H); int ch = 0, last = 0; for (int i = 0; i < 200; i++) { t.update({{1, 47.2 + noise(.5), 62}}); if (t.steps != last) ch++, last = t.steps; } CHECK(ch <= 1); }
    for (int b = 0; b < 5; b++) { auto t = draw(40, [=](double u) { return C{{1, 10 + (21 * b + 10.5 - 10) * u, 4}}; }); CHECK(t.button == b); }
    CHECK(swipe(20, 0) == Shape::Right); CHECK(swipe(-20, 0) == Shape::Left); CHECK(swipe(0, -18) == Shape::Up); CHECK(swipe(0, 18) == Shape::Down);
    CHECK(swipe(-14, -14) == Shape::UpLeft); CHECK(swipe(14, -14) == Shape::UpRight); CHECK(swipe(4, 1) == Shape::None);
    { int shown = 0, late = 0; srand(3);     // the sketch: never for straight or gently curved moves, always before a circle is half drawn
      for (int i = 0; i < 2000; i++) { double a = rand() % 628 / 100., g = noise(.35);
        auto t = draw(50, [=](double u) { double h = a + g * u; return C{{1, 52 + 25 * u * std::cos(h) + noise(.15), 33 + 25 * u * std::sin(h) + noise(.15)}}; }); shown += t.bend > 75;
        double r = 7 + rand() % 12; auto q = draw(30, [=](double u) { double k = a + u * 3.1416; return C{{1, 52 + r * std::cos(k) + noise(.15), 33 + r * std::sin(k) + noise(.15)}}; }); late += !(q.bend > 75 && q.travel > 5); }
      printf("sketch shown for plain moves: %d of 2000, late for circles: %d of 2000\n", shown, late); CHECK(shown < 10); CHECK(late < 10); }
    int ok = 0, all = 0; srand(7);
    for (int i = 0; i < 2000; i++) { double r = 6 + rand() % 14, q = .7 + (rand() % 60) / 100.; all++; ok += circle(r, std::min(r * q, 24.), rand() % 360, (rand() % 2 ? 1 : -1) * (330 + rand() % 90), r * .05) == Shape::Circle; }
    printf("circles recognised: %.1f%%\n", 100. * ok / all); CHECK(ok > all * .97);
    int wrong = 0;      // things that must never count as a circle
    for (int i = 0; i < 2000; i++) { double s = noise(3), k = noise(3);
        wrong += lines({{35, 33 + s}, {70 + k, 33}, {35, 33 - s}}) == Shape::Circle;              // there and back
        wrong += lines({{35, 20 + s}, {65, 20 + k}, {35, 45}, {65 + s, 45}}) == Shape::Circle;    // Z
        wrong += lines({{35, 33 + s}, {45, 45 + k}, {70, 18 + s}}) == Shape::Circle;              // tick
        wrong += circle(14, 14, rand() % 360, 180 + rand() % 70, .4) == Shape::Circle; }          // half circle
    printf("false circles: %d of 8000\n", wrong); CHECK(!wrong);
    auto pinch = [](double to, double late) { PadTracker t; t.begin(late ? C{{1, 37, 33}} : C{{1, 37, 33}, {2, 67, 33}}, W, H);
        for (int i = 0; i <= 25; i++) { double s = 30 + (to - 30) * i / 25; t.update({{1, 52 - s / 2, 33}, {2, 52 + s / 2, 33}}); } t.update({{1, 50, 33}}); return t.shape; };
    CHECK(pinch(10, 0) == Shape::PinchIn); CHECK(pinch(10, 1) == Shape::PinchIn); CHECK(pinch(26, 0) == Shape::None); CHECK(pinch(45, 0) == Shape::None);
    puts(bad ? "FAILED" : "all passed"); return bad;
}
