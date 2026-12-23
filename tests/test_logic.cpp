#include "../src/recognizer.h"
#include "../src/spring.h"
#include <cstdio>
using E = Recognizer::Event;
static int bad = 0;
#define CHECK(x) do { if (!(x)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
static auto yes = [] { return true; };
static std::vector<Contact> two(double cx, double cy, double s = 20) { return {{1, cx - s / 2, cy}, {2, cx + s / 2, cy}}; }
static Action swipe(double dx, double dy, E* end = nullptr) {
    Recognizer r; CHECK(r.frame(two(50, 30), yes) == E::Begin);
    for (int i = 1; i <= 20; i++) r.frame(two(50 + dx * i / 20, 30 + dy * i / 20), yes);
    Action a = r.view.action; E e = r.frame({}, yes); if (end) *end = e; return a;
}
static Action pinch(double to) {
    Recognizer r; r.frame(two(50, 30), yes);
    for (int i = 1; i <= 20; i++) r.frame(two(50, 30, 20 + (to - 20) * i / 20), yes);
    return r.view.action;
}
int main() {
    E e;
    CHECK(swipe(12, 0, &e) == Action::Right && e == E::Commit);
    CHECK(swipe(-12, 0) == Action::Left); CHECK(swipe(0, -12) == Action::Max); CHECK(swipe(0, 12) == Action::Min);
    CHECK(swipe(9, 9) == Action::BottomRight); CHECK(swipe(-9, 9) == Action::BottomLeft);
    CHECK(swipe(9, -9) == Action::TopRight); CHECK(swipe(-9, -9) == Action::TopLeft);
    CHECK(swipe(40, 3) == Action::Right);                       // long swipe
    CHECK(swipe(1, 1, &e) == Action::None && e == E::Cancel);   // a tap does nothing
    CHECK(swipe(4, 0, &e) == Action::None && e == E::Cancel);
    CHECK(pinch(8) == Action::Close); CHECK(pinch(32) == Action::Max); CHECK(pinch(17) == Action::None);
    { Recognizer r; r.frame(two(50, 30), yes);                  // change direction, then go back
      for (int i = 0; i <= 30; i++) r.frame(two(50 + i, 30), yes);
      CHECK(r.view.action == Action::Right);
      for (int i = 0; i <= 14; i++) r.frame(two(80, 30 + i), yes);
      CHECK(r.view.action == Action::BottomRight);
      for (int i = 0; i <= 40; i++) r.frame(two(80 - i, 44), yes);
      CHECK(r.view.action == Action::Left || r.view.action == Action::BottomLeft); }
    { Recognizer r; r.frame(two(50, 30), yes); auto c = two(60, 30); c.push_back({3, 1, 1});
      CHECK(r.frame(c, yes) == E::Cancel); CHECK(r.frame(two(60, 30), yes) == E::Nothing);
      r.frame({}, yes); CHECK(r.frame(two(50, 30), yes) == E::Begin); }
    { Recognizer r; CHECK(r.frame(two(1, 1), [] { return false; }) == E::Nothing); CHECK(!r.active()); }
    for (double z : {0.6, 0.86, 1.0}) {                         // same path at 60 and 240 Hz
        Spring a, b; a.damping = b.damping = z; a.target = b.target = 1000;
        for (int i = 0; i < 12; i++) a.step(1 / 60.); for (int i = 0; i < 48; i++) b.step(1 / 240.);
        CHECK(std::fabs(a.x - b.x) < 1e-6 && std::fabs(a.v - b.v) < 1e-6);
        double peak = 0; for (int i = 0; i < 240; i++) { a.step(1 / 60.); peak = std::max(peak, a.x); }
        CHECK(a.settled(.5)); printf("damping %.2f overshoot %.2f%%\n", z, (peak - 1000) / 10);
    }
    puts(bad ? "FAILED" : "all passed"); return bad;
}
