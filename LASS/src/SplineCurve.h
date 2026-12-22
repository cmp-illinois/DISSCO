#ifndef __SPLINE_CURVE_H
#define __SPLINE_CURVE_H

#include <cstddef>
#include <vector>

/**
 *  The smooth curve a Spline segment follows between two points of an
 *  envelope. Its slope at each point comes from the points on both sides, so
 *  segments next to each other join without a corner. At the first and the last
 *  point it is the slope of the straight line.
 *
 *  The curve goes through every point, but it can go a little beyond them: a
 *  top gets rounded above its highest point. It never crosses 0 between two
 *  points on the same side of 0, because many envelopes (loudness, frequency,
 *  probability) must not become negative.
 *
 *  Playing an envelope, looking up its values, and LASSIE's graph all use it.
 *  -- Tony Chai, 2026
 **/
struct SplineCurve
{
    double from = 0, to = 0;              ///< values at the two points
    double riseFrom = 0, riseTo = 0;      ///< slopes there, per whole segment

    /** The curve from point @p i to point i + 1, with the points in order of time. **/
    static SplineCurve between(const std::vector<double>& times, const std::vector<double>& values,
                               std::size_t i)
    {
        const double length = times[i + 1] - times[i];
        SplineCurve curve{values[i], values[i + 1], values[i + 1] - values[i], values[i + 1] - values[i]};
        // A neighbor at the same time is a jump, not a direction to follow.
        if (i > 0 && times[i] > times[i - 1])
            curve.riseFrom = (values[i + 1] - values[i - 1]) / (times[i + 1] - times[i - 1]) * length;
        if (i + 2 < times.size() && times[i + 2] > times[i + 1])
            curve.riseTo = (values[i + 2] - values[i]) / (times[i + 2] - times[i]) * length;
        return curve;
    }

    /** The value at @p part of the segment, from 0 (its start) to 1 (its end). **/
    double at(double part) const
    {
        const double change = to - from;
        const double value = from + part * (riseFrom + part * (3 * change - 2 * riseFrom - riseTo
                                                               + part * (riseFrom + riseTo - 2 * change)));
        if ((from >= 0 && to >= 0 && value < 0) || (from <= 0 && to <= 0 && value > 0))
            return 0;
        return value;
    }
};

#endif
