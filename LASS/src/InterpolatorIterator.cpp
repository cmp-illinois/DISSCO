/*
LASS (additive sound synthesis library)
Copyright (C) 2005  Sever Tipei (s-tipei@uiuc.edu)

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
*/

//----------------------------------------------------------------------------//
//
//	InterpolatorIterator.cpp
//
//----------------------------------------------------------------------------//

#ifndef __INTERPOLATOR_ITERATOR_CPP
#define __INTERPOLATOR_ITERATOR_CPP

//----------------------------------------------------------------------------//

#include "InterpolatorIterator.h"

//----------------------------------------------------------------------------//
InterpolatorIterator::InterpolatorIterator()
    :stepsLeft_(0)
{
}


//----------------------------------------------------------------------------//
void InterpolatorIterator::append(m_time_type t_from, m_time_type t_to, m_value_type v_from, m_value_type v_to, m_sample_count_type steps)
{
    Entry e(t_from,t_to,v_from,v_to,steps);
    queue_.push_back( e );
}



//----------------------------------------------------------------------------//
// A B S T R A C T   I T E R A T O R   F U N C T I O N S
//----------------------------------------------------------------------------//

//----------------------------------------------------------------------------//
bool InterpolatorIterator::hasNext()
{
    // for some reason, this isn't actually called here
    // but since it's abstract in AbstractIterator, it has
    // to be defined... but really it does nothing, I'm pretty sure
    // -ZM

    // fixed - Jon Kishkunas
    return (!((queue_.empty()) && (!stepsLeft_)));
}


//----------------------------------------------------------------------------//

LinearInterpolatorIterator::LinearInterpolatorIterator()
{
}

LinearInterpolatorIterator* LinearInterpolatorIterator::clone()
{
    return new LinearInterpolatorIterator(*this);
}

m_value_type& LinearInterpolatorIterator::next()
{

    if (stepsLeft_ > 0)
    {
        stepsLeft_--;
        value_ += delta_;
        return value_;
    }
    else if (!queue_.empty())
    {
        // pop the top entry

        Entry e = queue_.front();
        //the line below is substituted by the line above -- Ming-ching
        //Entry& e = queue_.front();
        queue_.pop_front();

        // Bug fix: a segment shorter than one sample has 0 steps. The count
        // below went to -1 and never back to 0, so hasNext() stayed true and
        // the envelope kept this segment's start value for the rest of the
        // sound (silence, if it started at 0). It now gives its start value
        // once and lets the envelope go on, as an exponential segment does.
        // -- Tony Chai, 2026
        if (e.steps_ <= 0)
        {
            stepsLeft_ = 0;
            value_ = e.v_from_;
            return value_;
        }

        // set up for the iterator:
        stepsLeft_ = e.steps_;
        value_ = e.v_from_;
        delta_ = (e.v_to_ - e.v_from_) / ((m_value_type) e.steps_);

        // return the value:
        stepsLeft_--;
        return value_;
    }
    else
    {
        // User is reading past the end of the iterator.
        // just return the value.
        return value_;
    }

}

long LinearInterpolatorIterator::take(m_value_type* out, long n)
{
    long i = 0;
    while (i < n && hasNext())
    {
        out[i++] = next();
        // The rest of the segment, as next() steps through it.
        const long m = std::min(n - i, (long) stepsLeft_);
        m_value_type value = value_;
        for (long k = 0; k < m; k++)
        {
            value += delta_;
            out[i + k] = value;
        }
        if (m > 0)
        {
            value_ = value;
            stepsLeft_ -= m;
            i += m;
        }
    }
    return i;
}

ExponentialInterpolatorIterator::ExponentialInterpolatorIterator()
{
}

ExponentialInterpolatorIterator* ExponentialInterpolatorIterator::clone()
{
    return new ExponentialInterpolatorIterator(*this);
}


/*************************************************************************/
// This is a very useful function to essentially find the y-value of the
// x-value (time-value) passed in as an argument.  If the point asked for
// is at the start of a segment, this is an easy function.  However, if it
// is not, the value must be interpolated, either linearly or exponentially,
// because these are the two path types currently defined.
//
// The exponential interpolation was derived by Hans Kaper one day.  It
// is correct.  Basically, the derivation starts with the exponential
// equation y(t) = y1*e^(L*(t-t1)) and through simplification and such,
// gets to the following equation:
//
//  1 + ((y(t) - y1)/y1) = (1 + ((y2 - y1)/y1)) ^ ((t - t1)/(t2 - t1))
//
// Then, the following simplifications are done:
//
//   X = (y(t) - y1)/y1
//  dy = (y2 - y1)/y1
//  dt = (t - t1)/(t2 - t1)
//
// So, the equation becomes:
//
//   1 + X = (1 + dy) ^ dt
//
// which is what is used in this function.  This shows a very important
// detail.  This gets the value relative to this exponential function,
// not an absolute value.
/*************************************************************************/

m_value_type& ExponentialInterpolatorIterator::next()
{
    // Gives the next value of the current exponential segment, starting a
    // new segment (the next queued entry) when the current one is used up.
    //
    // Bug fix: every exponential segment skipped its start value. Its
    // values were taken at steps 1, 2, ... n of its n steps, so a rise from 0
    // started at 0.0017 and Envelope::getValue read 0.969 at the start of a
    // fall from 1; a start or end of exactly 0 was also replaced by 0.0001.
    // Now, as in the linear iterator, a segment gives its values at steps
    // 0, 1, ... n-1, starting exactly at its start value (the formula never
    // divides by the values, so 0 needs no replacing). -- Tony Chai, 2026
    while (stepsLeft_ == 0)
    {
        if (queue_.empty()) return value_;   // reading past the end
        // A copy, as in the Linear and CubicSpline iterators (a reference
        // into the list would dangle after pop_front; Alex, #242).
        current_ = queue_.front();
        queue_.pop_front();
        step_ = 0;
        // Bug fix: a segment shorter than one sample has 0 steps, and as the
        // last entry it gave value_ before anything had set it. It gives its
        // start value once, as a linear segment does. -- Tony Chai, 2026
        if (current_.steps_ <= 0)
        {
            stepsLeft_ = 0;
            value_ = current_.v_from_;
            return value_;
        }
        stepsLeft_ = current_.steps_;
    }

    const m_value_type y1 = current_.v_from_;
    const m_value_type y2 = current_.v_to_;
    m_value_type alpha = 3;
    if (y1 > y2)
    {
        alpha = -alpha;
    }

    // Where this step lies in the segment, from 0 (its start) towards 1.
    const m_value_type I = static_cast<m_value_type>(step_) / static_cast<m_value_type>(current_.steps_);
    const m_value_type base = 2.718282f;
    value_ = y1 + (y2 - y1) * ((1 - pow (base, (I * alpha))) / (1 - pow (base, alpha)));

    step_++;
    stepsLeft_--;
    return value_;
}


CubicSplineInterpolatorIterator* CubicSplineInterpolatorIterator::clone()
{
    return new CubicSplineInterpolatorIterator(*this);
}

void CubicSplineInterpolatorIterator::append(const SplineCurve& curve, m_sample_count_type steps)
{
    InterpolatorIterator::append(0, 1, static_cast<m_value_type>(curve.from),
                                 static_cast<m_value_type>(curve.to), steps);
    curves_.push_back(curve);
}

m_value_type& CubicSplineInterpolatorIterator::next()
{
    // Like the other two kinds, a segment gives its values at steps
    // 0, 1, ... n-1 of its n steps, and one shorter than a sample gives its
    // start value once.
    while (stepsLeft_ == 0)
    {
        if (queue_.empty()) return value_;   // reading past the end
        steps_ = queue_.front().steps_;
        queue_.pop_front();
        current_ = curves_.front();
        curves_.pop_front();
        step_ = 0;
        if (steps_ <= 0)
        {
            value_ = static_cast<m_value_type>(current_.from);
            return value_;
        }
        stepsLeft_ = steps_;
    }

    value_ = static_cast<m_value_type>(current_.at(static_cast<double>(step_) / steps_));
    step_++;
    stepsLeft_--;
    return value_;
}

//----------------------------------------------------------------------------//
#endif //__INTERPOLATOR_ITERATOR_CPP
