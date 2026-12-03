// Arranging several instances (docs/level-tools.md "Arranging"): new transforms from current ones, in their unit's
// frame (pivots: an instance's origin). Commands::setTransform applies the result as one undo step.
#pragma once

#include "edit/Commands.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ou::edit {

enum class AlignTo : uint8_t { Min, Max, Centre };
// Every pivot's `axis` (0 x, 1 y, 2 z) coordinate set to the lowest / highest / middle of the pivots' range.
std::vector<Transform> align(std::span<const Transform> ts, int axis, AlignTo to);
// Pivots spaced evenly along `axis` between the outermost two (order along the axis kept); fewer than 3 unchanged.
std::vector<Transform> distribute(std::span<const Transform> ts, int axis);
// Reflected through the plane at the pivots' centre normal to `axis`: positions mirrored, rotations R -> S R S (still a
// rotation, so the instance faces the mirrored way), scales kept.
std::vector<Transform> mirror(std::span<const Transform> ts, int axis);
struct RandomRanges {
    glm::vec3 rotationDeg{0, 0, 180}; // each axis: an offset in [-r, +r] degrees added
    float scaleMin = 1, scaleMax = 1; // a uniform factor in [min, max] multiplies the scale
};
// Deterministic for a seed (the same seed, the same result).
std::vector<Transform> randomise(std::span<const Transform> ts, const RandomRanges& r, uint32_t seed);

// The measurement tool's numbers for points p0, p1 (and p2): the segment p0 -> p1's length, rise (z), run (xy) and slope
// (degrees above the horizontal); with three points the angle at p1 between p0 and p2 (degrees).
struct Measurement {
    float distance = 0, height = 0, horizontal = 0, slopeDeg = 0;
    std::optional<float> angleDeg;
};
Measurement measure(std::span<const glm::vec3> points); // fewer than 2 points: zeros

} // namespace ou::edit
