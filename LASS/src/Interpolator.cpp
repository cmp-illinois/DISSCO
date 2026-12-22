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
//	Interpolator.cpp
//
//
//----------------------------------------------------------------------------//

#ifndef __INTERPOLATOR_CPP
#define __INTERPOLATOR_CPP

//----------------------------------------------------------------------------//

#include "Interpolator.h"
#include "InterpolatorIterator.h"

//----------------------------------------------------------------------------//
Interpolator::Interpolator()
{
    // we don't have to do anything
}

//----------------------------------------------------------------------------//
InterpolatorEntry& Interpolator::get(int index)
{
    return entries_[index];
}

//----------------------------------------------------------------------------//
int Interpolator::size() const
{
    return (int) entries_.size();
}

//----------------------------------------------------------------------------//
void Interpolator::addEntry(m_time_type time, m_value_type value)
{
    //Create a new entry and add it:
    entries_.push_back(InterpolatorEntry(time,value));
}

//----------------------------------------------------------------------------//
void Interpolator::scale(m_value_type scale)
{
    // iterate through the entries:
    for (InterpolatorEntry& entry : entries_)
    {
        entry.value_ *= scale;
    }
}


//----------------------------------------------------------------------------//
m_value_type Interpolator::getMaxValue()
{
    if (entries_.empty())
        return 0.0;

    // Bug fix: the max started at 0, so all-negative values reported 0.
    // It now starts from the first entry. -- Tony Chai, 2026
    m_value_type maxVal = entries_.front().value_;
    for (InterpolatorEntry& entry : entries_)
    {
        if (entry.value_ > maxVal) maxVal = entry.value_;
    }

    return maxVal;
}


//----------------------------------------------------------------------------//
#endif //__INTERPOLATOR_CPP
