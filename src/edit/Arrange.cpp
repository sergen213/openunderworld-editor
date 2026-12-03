#include "edit/Arrange.hpp"

#include <algorithm>
#include <numeric>
#include <random>

namespace ou::edit {
namespace {

std::pair<float, float> range(std::span<const Transform> ts, int axis) {
    float lo = ts[0].position[axis], hi = lo;
    for (const auto& t : ts) lo = std::min(lo, t.position[axis]), hi = std::max(hi, t.position[axis]);
    return {lo, hi};
}

} // namespace

std::vector<Transform> align(std::span<const Transform> ts, int axis, AlignTo to) {
    std::vector<Transform> out(ts.begin(), ts.end());
    if (out.empty()) return out;
    const auto [lo, hi] = range(ts, axis);
    const float v = to == AlignTo::Min ? lo : to == AlignTo::Max ? hi : (lo + hi) / 2;
    for (auto& t : out) t.position[axis] = v;
    return out;
}

std::vector<Transform> distribute(std::span<const Transform> ts, int axis) {
    std::vector<Transform> out(ts.begin(), ts.end());
    if (out.size() < 3) return out;
    std::vector<size_t> order(out.size());
    std::iota(order.begin(), order.end(), 0);
    std::ranges::stable_sort(order, {}, [&](size_t i) { return ts[i].position[axis]; });
    const auto [lo, hi] = range(ts, axis);
    for (size_t n = 0; n < order.size(); ++n) out[order[n]].position[axis] = lo + (hi - lo) * float(n) / float(order.size() - 1);
    return out;
}

std::vector<Transform> mirror(std::span<const Transform> ts, int axis) {
    std::vector<Transform> out(ts.begin(), ts.end());
    if (out.empty()) return out;
    const auto [lo, hi] = range(ts, axis);
    glm::mat4 s(1);
    s[axis][axis] = -1;
    for (auto& t : out) {
        t.position[axis] = lo + hi - t.position[axis];
        const Transform rot{{0, 0, 0}, t.rotation, glm::vec3(1)};
        t.rotation = fromMatrix(s * toMatrix(rot) * s).rotation;
    }
    return out;
}

std::vector<Transform> randomise(std::span<const Transform> ts, const RandomRanges& r, uint32_t seed) {
    std::vector<Transform> out(ts.begin(), ts.end());
    std::mt19937 rng(seed);
    const auto uniform = [&](float a, float b) { return a == b ? a : std::uniform_real_distribution<float>(std::min(a, b), std::max(a, b))(rng); };
    for (auto& t : out) {
        for (int a = 0; a < 3; ++a) t.rotation[a] += glm::radians(uniform(-r.rotationDeg[a], r.rotationDeg[a]));
        t.scale *= uniform(r.scaleMin, r.scaleMax);
    }
    return out;
}

} // namespace ou::edit
