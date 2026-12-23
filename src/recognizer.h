// Turns raw finger positions (in millimetres) into window actions.
// Has no Windows dependency so it can be unit-tested anywhere.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

enum class Action { None, Left, Right, Max, Min, TopLeft, TopRight, BottomLeft, BottomRight, Close };

struct Contact { int id; double x, y; };

struct GestureView {
    Action action = Action::None;
    double leanX = 0, leanY = 0;  // -1..1, how far the fingers lean from the start
    double pinch = 1;             // finger spread relative to the start
    bool moving = false;          // true once this is clearly a gesture, not a tap
};

class Recognizer {
public:
    enum class Event { Nothing, Begin, Update, Commit, Cancel };

    // `accept` is asked once, when exactly two fingers land.
    template <class F> Event frame(const std::vector<Contact>& c, F accept) {
        const size_t n = c.size();
        if (state_ == Blocked) { if (n == 0) state_ = Idle; return Event::Nothing; }
        if (state_ == Idle) {
            if (n < 2) return Event::Nothing;
            if (n > 2 || !accept()) { state_ = Blocked; return Event::Nothing; }
            a_ = c[0]; b_ = c[1];
            ax_ = (a_.x + b_.x) / 2; ay_ = (a_.y + b_.y) / 2;
            spread0_ = std::max(spread(a_, b_), 8.0);
            kind_ = Undecided; view = {}; state_ = Active;
            return Event::Begin;
        }
        if (n > 2) { state_ = Blocked; return Event::Cancel; }
        const Contact *p = nullptr, *q = nullptr;
        for (auto& k : c) { if (k.id == a_.id) p = &k; if (k.id == b_.id) q = &k; }
        if (!p || !q) {  // a finger lifted
            state_ = n ? Blocked : Idle;
            return view.action == Action::None ? Event::Cancel : Event::Commit;
        }
        track(*p, *q);
        return Event::Update;
    }
    void abort() { if (state_ == Active) state_ = Blocked; }
    bool active() const { return state_ == Active; }
    GestureView view;
    double closeAt = 0.62;      // how far to pinch before it means "close" (smaller = bigger pinch)

private:
    static constexpr double kSlop = 2.2, kCommit = 6.0, kRelease = 4.0, kReach = 16.0;
    enum { Idle, Active, Blocked } state_ = Idle;
    enum { Undecided, Swipe, Pinch } kind_ = Undecided;
    Contact a_{}, b_{};
    double ax_ = 0, ay_ = 0, spread0_ = 1;

    static double spread(const Contact& a, const Contact& b) { return std::hypot(a.x - b.x, a.y - b.y); }

    void track(const Contact& p, const Contact& q) {
        const double cx = (p.x + q.x) / 2, cy = (p.y + q.y) / 2, s = spread(p, q);
        double dx = cx - ax_, dy = cy - ay_, len = std::hypot(dx, dy);
        if (kind_ == Undecided) {
            const double ds = std::fabs(s - spread0_);
            if (std::max(len, ds) < kSlop) return;
            kind_ = ds > 1.4 * len ? Pinch : Swipe;
            view.moving = true;
        }
        if (kind_ == Pinch) {
            view.pinch = s / spread0_;
            const bool closing = view.action == Action::Close, growing = view.action == Action::Max;
            view.action = view.pinch < (closing ? closeAt + 0.08 : closeAt) ? Action::Close
                        : view.pinch > (growing ? 1.22 : 1.32) ? Action::Max : Action::None;
            return;
        }
        if (len > kReach) {  // drag the anchor along so changing direction stays quick
            ax_ = cx - dx * kReach / len; ay_ = cy - dy * kReach / len;
            dx = cx - ax_; dy = cy - ay_; len = kReach;
        }
        view.leanX = dx / kReach; view.leanY = dy / kReach;
        if (len < (view.action == Action::None ? kCommit : kRelease)) { view.action = Action::None; return; }
        static const Action ring[8] = {Action::Right, Action::BottomRight, Action::Min, Action::BottomLeft,
                                       Action::Left, Action::TopLeft, Action::Max, Action::TopRight};
        const double deg = std::atan2(dy, dx) * 57.29577951308232;
        // Hysteresis: keep the current direction until clearly inside the next one.
        for (int i = 0; i < 8; i++)
            if (ring[i] == view.action && std::fabs(std::remainder(deg - i * 45.0, 360.0)) < 30) return;
        view.action = ring[((int)std::lround(deg / 45.0) + 8) % 8];
    }
};
