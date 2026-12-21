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
// Envelope.cpp
//
//----------------------------------------------------------------------------//


#include "Envelope.h"
#include "EnvelopeIterator.h"
#include "InterpolatorTypes.h"
#include "EnvelopeLibrary.h"
#include <bit>
#include <cstdint>
#include <memory>

EnvelopeLibrary envlib;

using std::setw;

//----------------------------------------------------------------------------//
// This is the default constructor
Envelope::Envelope()
{
    totalLength_ = -1;
    currentInterpolatorRate_ = 0;
}

//----------------------------------------------------------------------------//
// This is the copy constructor
Envelope::Envelope(const Envelope &env)
{
	//cout << "Copy in Envelope from " << &env << " to " << this << endl;

	segments_ = env.segments_;

	// there's not an easy way to transfer these, so the copy does not contain
	// the generated interpolators, but these are only stored to help
	// optimize the code

	generatedSegmentLengths_ = env.generatedSegmentLengths_;

	// Bug fix: these were copied from the original, so a copy of an envelope
	// that had already been played thought its interpolators were built and
	// played nothing at the same duration and rate. The copy now builds its
	// own when first played. -- Tony Chai, 2026
	totalLength_ = -1;
	currentInterpolatorRate_ = 0;
}

//----------------------------------------------------------------------------//
// This constructor uses points and segments to build an envelope
Envelope::Envelope(vector<xy_point> xy_points, vector<envelope_segment> segs)
{
	totalLength_ = -1;
	currentInterpolatorRate_ = 0;

    envelope_segment seg;
    xy_point tpt = xy_points.at(0);
    seg.x = tpt.x;
    seg.y = tpt.y;
    segments_.push_back(seg);
    for (std::size_t i = 1; i < xy_points.size(); i++)
	{
	    seg = segs.at(i - 1);
	    seg.x = xy_points.at(i).x;
	    seg.y = xy_points.at(i).y;
	    segments_.push_back(seg);
	}

    // define the shape, given the vector
    defineShape();
}

//----------------------------------------------------------------------------//
// This constructor just uses a collection of segments
Envelope::Envelope(vector<envelope_segment> segs)
{
	// Copy the segments passed in
	segments_ = segs;

	totalLength_ = -1;
	currentInterpolatorRate_ = 0;

  // define the shape, given the vectors
  defineShape();
}

//----------------------------------------------------------------------------//
// The members clean up after themselves. -- Tony Chai, 2026
Envelope::~Envelope() = default;

//----------------------------------------------------------------------------//
void Envelope::print()
{
    if (segments_.size() == 0)
    {
        cout << "Envelope is empty.\n";
        return;
    }

    int iNumSegments = static_cast<int>(segments_.size());
    int iLoop = 0;

    cout << endl;
    cout << "Envelope has " << iNumSegments - 1 << " segments." << endl;

    for (iLoop = 0; iLoop < iNumSegments - 1; iLoop++)
        {
            // print a line with form (x, y):
            cout << " x, y: " << "(";
            cout << setw(5) << segments_.at(iLoop).x;
            cout << ", ";
            cout << setw(5) << segments_.at(iLoop).y;
            cout << ")" << endl;

            // print the entry number
            cout << "     Entry " << iLoop << ":" << endl;

            // print the length type
            cout << "       Length type: ";
            if (this->getSegmentLengthType(iLoop) == FLEXIBLE)
                {
                    cout << "FLEXIBLE" << endl;
                }
            else
                {
                    cout << "FIXED" << endl;
                }

            // print the length value
            cout << "       Length value: ";
            cout << this->getSegmentLength(iLoop) << endl;

            // print the interpolation type
            cout << "       Interpolation Type: ";
            switch (this->getSegmentInterpolationType(iLoop))
                {
                case LINEAR:
                    cout << "LINEAR" << endl;
                    break;
                case EXPONENTIAL:
                    cout << "EXPONENTIAL" << endl;
                    break;
                case CUBIC_SPLINE:
                    cout << "CUBIC_SPLINE" << endl;
                    break;
                }
        }

    // output the last point
    cout << " x, y: " << "(";
    cout << setw(5) << segments_.at(iLoop).x;
    cout << ", ";
    cout << setw(5) << segments_.at(iLoop).y;
    cout << ")" << endl;

    cout << "End of Envelope." << endl;
    cout << endl;
}


//----------------------------------------------------------------------------//
Envelope* Envelope::clone()
{
	// give them a new envelope that is made using the current envelope's data
	return new Envelope(segments_);
}


//----------------------------------------------------------------------------//
m_value_type Envelope::getValue(m_value_type x, m_value_type totalLength)
{
	if (!(x >= 0 && x <= totalLength)) {
		// Invalid values (the negated form also catches NaN): say so, and
		// return the nearest end's value. The search below would otherwise
		// run off the segment list and throw std::out_of_range.
		// Adapted from DISSCO 2.1 (uncommitted viskores-restructure edit).
		cout << "Envelope::getValue(...): invalid x or totalLength parameter" << endl;
		if (x > totalLength) return segments_.at(segments_.size() - 1).y;
		if (x < 0) return segments_.at(0).y;
		return 0;
	}

	//Handle special case where absolute end of envelope is asked for
	if (x == totalLength) {
		return segments_.at(segments_.size() - 1).y;
	}

    const TableEntry entry = findTableEntry(x, totalLength);
    return valueTables_.at(entry.segment).at(entry.sample);
}

Envelope::TableEntry Envelope::findTableEntry(m_value_type x, m_value_type totalLength)
{
    if (getValueCachedLength_ != totalLength)
        generateLengths(totalLength);

    if (!valueTablesBuilt_)
        buildValueTables();

    //First, find the segment index that this x/totalLength refers to
    // Resume the same float prefix sum for forward/equal queries.
    m_value_type current = x < lastSearchX_ ? 0 : lastSearchCurrent_;
    int x_Index = x < lastSearchX_ ? 0 : lastSearchIndex_;
    while (current < x) {
	    current += generatedSegmentLengths_.at(x_Index);
	    x_Index++;
	}

    // Store the pre-correction state: re-adding a subtracted length can round
    // differently from the original prefix sum.
    lastSearchX_ = x;
    lastSearchCurrent_ = current;
    lastSearchIndex_ = x_Index;

    //If we have overshot, lets go back
    if (current != x) {
	    x_Index--;
	    current -= generatedSegmentLengths_.at(x_Index);
	}

    // Figure out which sample we want from the interpolator.
    // This is done by taking the percentage we have to iterate thru
    // the interpolator, and then multiplying that by the number of samples
    int sample = (int) (round(((x - current) / generatedSegmentLengths_.at(x_Index)) * 100.0));

    return TableEntry{x_Index, sample};
}

long Envelope::getValueRun(long s, long end, m_value_type divisor, m_value_type totalLength,
                           m_value_type& value)
{
    auto x = [divisor](long sample) { return (float)sample / divisor; };
    value = getValue(x(s), totalLength);
    // An x outside the envelope (getValue reports each), or at its very end:
    // one sample at a time.
    if (!(x(s) >= 0 && x(end - 1) < totalLength))
        return s + 1;
    // x never falls from one sample to the next, and then neither does the
    // entry's segment, nor its place in the segment: so two samples with the
    // same entry have it in between too. The run's end is found by doubling
    // steps, then by halving them. -- Tony Chai, 2026
    const TableEntry entry = findTableEntry(x(s), totalLength);
    long same = s, step = 1;
    while (same + step < end && findTableEntry(x(same + step), totalLength) == entry) {
        same += step;
        step *= 2;
    }
    long other = std::min(end, same + step);
    while (other - same > 1) {
        const long middle = same + (other - same) / 2;
        if (findTableEntry(x(middle), totalLength) == entry)
            same = middle;
        else
            other = middle;
    }
    return other;
}

void Envelope::buildValueTables()
{
    // Store the exact 100-Hz, one-second iterator outputs, including index 100.
    // A closed-form interpolation would not preserve the same rounding.
    const int count = static_cast<int>(segments_.size() - 1);
    valueTables_.resize(count);
    for (int segment = 0; segment < count; ++segment) {
        std::unique_ptr<Interpolator> interp;
        switch (getSegmentInterpolationType(segment)) {
        case EXPONENTIAL: interp = std::make_unique<ExponentialInterpolator>(); break;
        case CUBIC_SPLINE: interp = std::make_unique<CubicSplineInterpolator>(); break;
        default: interp = std::make_unique<LinearInterpolator>(); break;
        }
        interp->setSamplingRate(100);
        interp->setDuration(1.0);
        interp->addEntry(0, getPoint(segment).y);
        interp->addEntry(1, getPoint(segment + 1).y);
        auto iterator = interp->valueIterator();
        for (auto& value : valueTables_[segment])
            value = iterator.next();
    }
    valueTablesBuilt_ = true;
}

void Envelope::invalidateValueCache()
{
    valueTablesBuilt_ = false;
    getValueCachedLength_ = -1;
    lastSearchX_ = -1;
    lastSearchCurrent_ = 0;
    lastSearchIndex_ = 0;
}


/* //The old getValue
m_value_type Envelope::getValue (m_time_type time,
                                                m_time_type totalLength)
{
    m_rate_type newSamplingRate = 50;
    m_rate_type oldSamplingRate = this->getSamplingRate();
    m_time_type oldDuration = this->getDuration();
    m_value_type returnValue = 0;

    if (time > totalLength || time < 0)
    {
        // they are dumb for passing in invalid values, so let them know
        cout << "Envelope::getValue(...): invalid time or totalLength parameter" << endl;
    }
    else
    {
        // set the dynamic variable parameters to temporary values
        this->setSamplingRate(newSamplingRate);
        this->setDuration(totalLength);

        // get an iterator for this shape
        Iterator<m_value_type> *tempIterator =
            new Iterator<m_value_type> (valueIterator());

        // we can calculate how many samples are needed for the floor (time)
        m_time_type timeSum = (m_time_type) floor ((double) time);
        int iNumGetValCalls = newSamplingRate * ((int) floor (time));

        // now, calculate how many samples are needed for (time - floor (time))
        while (timeSum < time)
        {
            timeSum = timeSum + (1.0 / newSamplingRate);    
            iNumGetValCalls++;
        }

        // it seems to be a few samples off...this is a hack to get good values
        iNumGetValCalls += 2;

        // iterate, based on the values calculated
        for (int iLoop = 0; iLoop < iNumGetValCalls; iLoop++)
        {
            returnValue = tempIterator->next();
        }

        // cout << "  iNumGetValCalls = " << iNumGetValCalls << endl;
        // cout << "  timeSum = " << timeSum << endl;

        // set the dynamic variable paramaters back to what they were
        this->setSamplingRate(oldSamplingRate);
        this->setDuration(oldDuration);
    }

    return (returnValue);

}
*/

//----------------------------------------------------------------------------//
void Envelope::defineShape()
{
    invalidateValueCache();
	// set our local variables to copies of the variables passed in
	//maybe make this its own function???
	//===
	envelope_segment temp_seg;
	m_value_type temp = 0;
	for (std::size_t i = 0; i < segments_.size(); i++)	{
		temp_seg = segments_.at(i);
		temp_seg.length = temp_seg.x - temp;
		segments_.at(i) = temp_seg;
		temp = temp_seg.x;
	}
}

//----------------------------------------------------------------------------//
void Envelope::addToShape(vector<envelope_segment> segs)
{
    invalidateValueCache();
	int startIndex;  // want to start at 0 if segments_ is empty; otherwise 1
	m_value_type x_Offset;
	if (segments_.size() == 0) {
		x_Offset = 0;
		startIndex = 0;
	} else {
		x_Offset = segments_.at(segments_.size() - 1).x;
		startIndex = 1;
		
		// verify that the last old point and the first new point have the
	    // same y value (usually zero), that they can be appended
	    if ((segments_.at(segments_.size() - 1).y) != (segs.at(0).y))
		{
		    cout << "WARNING: Y values of last point of first envelope\n";
		    cout << "and first point of second envelope do not match.\n";
		    cout << "This implementation corrupts the first point of the\n";
		    cout << "second envelope\n";
		}
	}
    m_value_type x_Last = x_Offset;
    envelope_segment segTemp;


    // for every element in the new collections
    for (std::size_t i = static_cast<std::size_t>(startIndex); i < segs.size(); i++)
	{
		// add the current segment and point + 1 to our existing vectors
	    segTemp = segs.at(i);
	    segTemp.x = segTemp.x + x_Offset;
	    segTemp.length = segTemp.x - x_Last;
	    x_Last = segTemp.x;
	    segments_.push_back(segTemp);
	}
}

//----------------------------------------------------------------------------//
void Envelope::addToShape(Envelope * shape)
{
    addToShape(shape->segments_);
}

//----------------------------------------------------------------------------//

Envelope* Envelope::multiply(Envelope & env1, Envelope & env2)
{
	// new envelope that will be returned based on this:
  vector<envelope_segment> result;

	// X and Y segments
	const vector<envelope_segment> env1Segs = env1.getSegments();
	const vector<envelope_segment> env2Segs = env2.getSegments();

	envelope_segment seg1, seg2, newseg;
	m_value_type length=0, max1=0, max2=0;
	// find the biggest x values
	for (std::size_t i = 0; i < env1Segs.size(); i++) {
		if (env1Segs.at(i).x > max1) {
			max1 = env1Segs.at(i).x;
		}
	}
	for (std::size_t i = 0; i < env2Segs.size(); i++) {
		if (env2Segs.at(i).x > max2) {
			max2 = env2Segs.at(i).x;
		}
	}
	if (max1 >= max2) {
		length = max1;
	} else {
		length = max2;
	}

	// multiply - find y values for every x value in either envelope
    vector<envelope_segment>::const_iterator segments1 = env1Segs.begin();
    vector<envelope_segment>::const_iterator segments2 = env2Segs.begin();

	envelope_segment *add_seg, *first_seg, *second_seg;

	first_seg = &seg1;
	second_seg = &seg2;
	add_seg = NULL;

	while (first_seg != NULL || second_seg != NULL) {
		// advance pointers depending on which seg was added last
		if (add_seg == &seg1) {
			if (segments1 != env1Segs.end())
				seg1 = *segments1++;
			else
				first_seg = NULL;
		} else if (add_seg == &seg2) {
			if (segments2 != env2Segs.end())
				seg2 = *segments2++;
			else
				second_seg = NULL;
		} else {	// this is the first time
			seg1 = *segments1++;
			seg2 = *segments2++;
		}

		m_value_type seg_len;		
		// determine which point to add now
		if ((((seg1.x / max1) * length) < ((seg2.x / max2) * length) 
				&& first_seg != NULL) || second_seg == NULL) {
			add_seg = &seg1;
			seg_len = max1;
		} else {
			add_seg = &seg2;
			seg_len = max2;
		}

		// MULTIPLICATION
		// right now you get all FLEXABLE segs, this is good
		// right now all EXPONENTIAL segs, this is BOGUS :-)

		newseg.x = (add_seg->x / seg_len) * length;
		newseg.y = env1.getValue(newseg.x, length) *
			env2.getValue(newseg.x, length);
		newseg.lengthType = FLEXIBLE;
		newseg.interType = EXPONENTIAL;

		// check for duplicate of x value
		int duplicate = 0;
		for (envelope_segment& oldseg : result) {
			if (newseg.x < (oldseg.x + ENV_MULT_EPSILON) &&	newseg.x > (oldseg.x - ENV_MULT_EPSILON)) {
				duplicate = 1;
				break;
			}
		}

		// add only if not a duplicate
		if (duplicate == 0) {
			result.push_back(newseg);
		}
	} // while

    return (new Envelope(result));
}

//----------------------------------------------------------------------------//
vector<xy_point> Envelope::getPoints() const
{
    //extract point information out of the segments
    vector<xy_point> points;
    for (const envelope_segment& segment : segments_)
	    points.push_back(xy_point(segment.x, segment.y));
    return points;
}

//----------------------------------------------------------------------------//
vector<envelope_segment> Envelope::getSegments() const
{
    // the point data are stored in a member variable, so return a copy of it
    return segments_;
}

//----------------------------------------------------------------------------//
void Envelope::setSegment(int index, envelope_segment segment)
{
    invalidateValueCache();
    index++;
    if (checkValidSegmentIndex(index)) {
	    if (checkValidSegmentIndex(index - 1)) {
		    segment.length = segment.x - (segments_.at(index - 1)).x;
		} else {
			segment.length = segment.x;
		}
	    segments_.at(index) = segment;
	} else {
		cout << "Invalid setSegment index!!!\n";
	}
}

//----------------------------------------------------------------------------//
envelope_segment Envelope::getSegment(int index)
{
    index++;
    // lets std::vector hand an invalid index
    return segments_.at(index);
}

//----------------------------------------------------------------------------//
void Envelope::setPoint(int index, xy_point point)
{
    invalidateValueCache();
    envelope_segment seg;
    seg = segments_.at(index);
    seg.x = point.x;
    seg.y = point.y;
    segments_.at(index) = seg;
}

//----------------------------------------------------------------------------//
xy_point Envelope::getPoint(int index)
{
    //lets std::vector hand an invalid index
    envelope_segment tempseg;
    xy_point pt;
    tempseg = segments_.at(index);
    pt.x = tempseg.x;
    pt.y = tempseg.y;
    return pt;
}

//----------------------------------------------------------------------------//
void Envelope::addSegment(envelope_segment segment)
{
    invalidateValueCache();
    //make sure it is an addable segment
    segment.length = segment.x - segments_.at(segments_.size() - 1).x;
    segments_.push_back(segment);
}

//----------------------------------------------------------------------------//
void Envelope::addPoint(xy_point point)
{
    envelope_segment seg{};
    seg.x = point.x;
    seg.y = point.y;
    seg.lengthType = FIXED;
    seg.interType = LINEAR;
    addSegment(seg);
}

//----------------------------------------------------------------------------//
m_value_type Envelope::getSegmentLength(int index)
{
    index++;
    // lets std::vector hand an invalid index
    return (segments_.at(index).length);
}

//----------------------------------------------------------------------------//
void Envelope::setSegmentLength(int index, m_value_type length)
{
    invalidateValueCache();
    index++;
    // make sure the time is positive, otherwise bad things will happen
    if (length < 0) {
	    length = -length;
	}

    // assumes a valid index is supplied
    envelope_segment segTemp = segments_.at(index);
    segTemp.length = length;
    segments_.at(index) = segTemp;
}

//----------------------------------------------------------------------------//
stretch_type Envelope::getSegmentLengthType(int index)
{
    index++;
    // assumes a valid index is supplied
    return (segments_.at(index).lengthType);
}

//----------------------------------------------------------------------------//
void Envelope::setSegmentLengthType(int index, stretch_type lengthType)
{
    invalidateValueCache();
    index++;
    // assumes a valid index is supplied
    envelope_segment segTemp = segments_.at(index);
    segTemp.lengthType = lengthType;
    segments_.at(index) = segTemp;
}

//----------------------------------------------------------------------------//
interpolation_type Envelope::getSegmentInterpolationType(int index)
{
    index++;
    // assumes a valid index is supplied
    return (segments_.at(index).interType);
}

//----------------------------------------------------------------------------//
void Envelope::setSegmentInterpolationType(int index, interpolation_type interType)
{
    invalidateValueCache();
    index++;
    // assumes a valid index is supplied
    envelope_segment
	segTemp = segments_.at(index);
    segTemp.interType = interType;
    segments_.at(index) = segTemp;
}

//----------------------------------------------------------------------------//
inline bool Envelope::checkValidSegmentIndex(int index)
{
    // check if index is valid
    return ((index >= 0) && (segments_.size() > static_cast<std::size_t>(index)));
}

//----------------------------------------------------------------------------//
Iterator<m_value_type> Envelope::valueIterator()
{
    // optimize so that if the envelope is used repeatedly without changing
    // the time value that is assigned, interpolators are not re-created
    // every time
    if (totalLength_ != getDuration() || currentInterpolatorRate_ != getSamplingRate()) {

	    totalLength_ = getDuration();
	    currentInterpolatorRate_ = getSamplingRate();
	    // populate the lengths member variable
	    generateLengths(totalLength_);

	    // populate the interpolator member variable with interpolators, based
	    // on the lengths just set
	    addInterpolators(currentInterpolatorRate_);
	}

    // give them the big iterator
    vector<Interpolator*> interpolators;
    for (const std::unique_ptr<Interpolator>& interpolator : interpolators_)
        interpolators.push_back(interpolator.get());
    return (Iterator<m_value_type> (new EnvelopeIterator(interpolators)));
}

//----------------------------------------------------------------------------//
bool Envelope::iteratorSegments(vector<IteratorSegment>& out)
{
    out.clear();

    // Same rebuild condition as valueIterator().
    if (totalLength_ != getDuration() || currentInterpolatorRate_ != getSamplingRate()) {
	    totalLength_ = getDuration();
	    currentInterpolatorRate_ = getSamplingRate();
	    generateLengths(totalLength_);
	    addInterpolators(currentInterpolatorRate_);
	}

    for (const std::unique_ptr<Interpolator>& interpolator : interpolators_) {
        IteratorSegment segment;
        if (dynamic_cast<LinearInterpolator*>(interpolator.get()))
            segment.type = LINEAR;
        else if (dynamic_cast<ExponentialInterpolator*>(interpolator.get()))
            segment.type = EXPONENTIAL;
        else {
            out.clear();
            return false;
        }
        if (interpolator->size() != 2) {
            out.clear();
            return false;
        }
        const InterpolatorEntry& first = interpolator->get(0);
        const InterpolatorEntry& last = interpolator->get(1);
        // valueIterator() sorts its entries by time; only accept the case
        // where that sort keeps them in place.
        if (!(first.time_ < last.time_)) {
            out.clear();
            return false;
        }
        // The step count, as Linear/ExponentialInterpolator::valueIterator()
        // compute it for two sorted entries.
        m_time_type maxTime = last.time_;
        m_value_type mySamplingRate =
            (interpolator->getDuration() / maxTime) * interpolator->getSamplingRate();
        m_time_type timeDiff = last.time_ - first.time_;
        segment.steps = (m_sample_count_type) (timeDiff * mySamplingRate);
        segment.tFrom = first.time_;
        segment.tTo = last.time_;
        segment.vFrom = first.value_;
        segment.vTo = last.value_;
        out.push_back(segment);
    }
    if (out.empty())
        return false;
    return true;
}

//----------------------------------------------------------------------------//
void Envelope::generateLengths(m_time_type totalLength)
{
    // valueIterator also regenerates these shared lengths. Reset only the
    // lookup cache's length/cursor state, leaving iterator reuse unchanged.
    getValueCachedLength_ = totalLength;
    lastSearchX_ = -1;
    lastSearchCurrent_ = 0;
    lastSearchIndex_ = 0;

	int iNumSegments = static_cast<int>(segments_.size() - 1);
	double dTotalFixedLength = 0;
	double dTotalFlexPercent = 0;
	double dScaleRatio = 1;

	totalLength_ = totalLength;

	// get rid of previously generated lengths
	generatedSegmentLengths_.clear();

	// figure out how they want to allocate length for each segment and populate
	// the generated lengths with their current values
	for (int iIndex = 0; iIndex < iNumSegments; iIndex++) {
		if (this->getSegmentLengthType(iIndex) == FIXED) {
			// if this segment has fixed-length, increment fixed length running total
			dTotalFixedLength += getSegmentLength(iIndex);
		} else {
			// else increment flex-length running total
			dTotalFlexPercent += getSegmentLength(iIndex);
		}
		// append their current value to our values for generated lengths
		generatedSegmentLengths_.push_back(getSegmentLength(iIndex));
	}

    // now, correct the generated values as necessary (i.e. the rest of this)

    // if they specified more FIXED length than actual length, or if there is no
    // FIEXIBLE length and they did not specify enough FIXED length, scale the
    // FIXED lengths to the actual length (and set total amount of FLEXIBLE length
    // to zero)
    if (dTotalFixedLength > totalLength_ 
			|| (dTotalFixedLength < totalLength_ && dTotalFlexPercent == 0)) {
		if (dTotalFixedLength > totalLength_) {
			cout << "WARNING: Duration specified was less than added FIXED lengths\n"
				 << "FIXED lengths will also be scaled down\n";
		} else {
			cout << "WARNING: Duration specified was more than added FIXED lengths\n"
				 << "Since no lengths are FLEXIBLE, FIXED lengths will be scaled up\n";
		}
	    // no flexible length is available
	    dTotalFlexPercent = 0;

	    // get a ratio to scale all fixed length entries by
	    dScaleRatio = totalLength_ / dTotalFixedLength;

	    // Bug fix: the scaled lengths were also written back into the
	    // segments, so one use shorter than the FIXED part set the FLEXIBLE
	    // segments to 0 for good and the envelope played wrong at every
	    // duration afterwards. Only the generated lengths for this duration
	    // are scaled now; the envelope itself is unchanged. -- Tony Chai, 2026
	    for (int iIndex = 0; iIndex < iNumSegments; iIndex++) {
		    // scale every FIXED length value
		    if (this->getSegmentLengthType(iIndex) == FIXED) {
				generatedSegmentLengths_.at(iIndex) = static_cast<m_time_type>(getSegmentLength(iIndex) * dScaleRatio);
			} else {
			    // all flex length entries are set to 0
			    generatedSegmentLengths_.at(iIndex) = 0;
			}
		}
	} else if (dTotalFlexPercent != 1.0 && dTotalFlexPercent != 0) {
		// else if their percentages do not add up to 100% (i.e. 1.0) and they are
    	// trying to use flex length, scale the flex length values
	    dScaleRatio = 1.0 / dTotalFlexPercent;

	    // scale percentages
	    for (int iIndex = 0; iIndex < iNumSegments; iIndex++) {
		    if (getSegmentLengthType(iIndex) == FLEXIBLE) {
				generatedSegmentLengths_.at(iIndex) = static_cast<m_time_type>(getSegmentLength(iIndex) * dScaleRatio);
			}
		}
	}

    // if we have FLEXIBLE length to set, the values stored right now are only
    // ratios of length available, so we need to set them to actual lengths
    if (dTotalFlexPercent > 0) {
	    // calculate the length available to use for flex durations
	    double flexLengthAvailable = totalLength_ - dTotalFixedLength;

	    // set actual durations for FLEXIBLE length segments
	    for (int iIndex = 0; iIndex < iNumSegments; iIndex++) {
		    // if this is a flex-length entry, set length accordingly
		    if (getSegmentLengthType(iIndex) == FLEXIBLE) {
			    generatedSegmentLengths_.at(iIndex) = static_cast<m_time_type>(generatedSegmentLengths_.at(iIndex) * flexLengthAvailable);
			}
		}
	}
}

//----------------------------------------------------------------------------//
void Envelope::addInterpolators(m_rate_type rate)
{
	int iNumSegments = static_cast<int>(segments_.size());
	// clear out interpolators that are stored, if there are any stored
	interpolators_.clear();

    // initialize a new vector for interpolators
    m_value_type prev = segments_.at(0).y;


    // for each segment that we have, store a new interpolator
    for (int iIndex = 0; iIndex < iNumSegments - 1; iIndex++) {
	    // add an interpolator for the current segment to the vector
	    switch (getSegmentInterpolationType(iIndex)) {
		  case EXPONENTIAL:
		      interpolators_.push_back(std::make_unique<ExponentialInterpolator>());
		      break;

		  case CUBIC_SPLINE:
		      interpolators_.push_back(std::make_unique<CubicSplineInterpolator>());
		      break;

		  default:
		      interpolators_.push_back(std::make_unique<LinearInterpolator>());
		      break;
		}

	    // set the Interpolator's sampling rate to the rate specified
	    interpolators_.at(iIndex)->setSamplingRate(rate);
	    m_value_type tempLengthValue = generatedSegmentLengths_.at(iIndex);

	    // add a start and end point to this interpolator:
	    interpolators_.at(iIndex)->addEntry(0, prev);
	    interpolators_.at(iIndex)->addEntry(tempLengthValue, segments_.at(iIndex + 1).y);

	    // set interpolator duration
	    interpolators_.at(iIndex)->setDuration(tempLengthValue);
	    prev = segments_.at(iIndex + 1).y;
	}
}

//----------------------------------------------------------------------------//
void Envelope::scale(m_value_type factor)
{
    invalidateValueCache();
	int iNumSegments = static_cast<int>(segments_.size());
	envelope_segment segTemp;

	// for every point that we've got stored
	for (int iIndex = 0; iIndex < iNumSegments; iIndex++) {
		// scale this value by the factor given
		segTemp = segments_.at(iIndex);
		segTemp.y *= factor;
		segments_.at(iIndex) = segTemp;
	}
}


//----------------------------------------------------------------------------//
m_value_type Envelope::getMaxValue()
{
    int iNumSegments = static_cast<int>(segments_.size());
    if (iNumSegments == 0)
        return 0.0;

    // Bug fix: the max started at 0, so an all-negative envelope (e.g. -3 to
    // -1) reported 0. It now starts from the first point. -- Tony Chai, 2026
    m_value_type maxVal = segments_.at(0).y;

    // for every point that we've got stored
    for (int iIndex = 1; iIndex < iNumSegments; iIndex++) {
	    // if this point's value is greater than the max, set max = this value
	    if (segments_.at(iIndex).y > maxVal) {
		    maxVal = segments_.at(iIndex).y;
		}
	}

    return maxVal;
}

//----------------------------------------------------------------------------//
float Envelope::getScaledValueNew(double checkPoint, float coef) 
{
	// Bug fix: this used to call scale(coef), which changed the envelope
	// itself, so asking twice with coef 2 gave 2x, then 4x. It also threw
	// away the lookup tables on every call, even with coef 1. The value is
	// now scaled on its own and the envelope is unchanged. -- Tony Chai, 2026
	return getValue(static_cast<float>(checkPoint), 1.) * coef;
}

//----------------------------------------------------------------------------//
/*Envelope * FitEnvelopeNew(double checkPoint, int offset) 
{
    int envNum;
    float coeff;

    Envelope * env;

    envNum = ReadComputeInt(checkPoint, offset);
    coeff = ReadComputeFloat(checkPoint, offset);
    env = envlib.getEnvelope(envNum);
    env->scale(coeff);

    cout << "Utility::FitEnvelope  - envNum=" << envNum << " coeff=" << coeff
     << " scaled" << endl;

    return env;
}*/

//----------------------------------------------------------------------------//
void Envelope::xml_print(ofstream & xmlOutput)
{
    DynamicVariable *pnt2dyn = this;

    xmlOutput << "<dv id=\"" << reinterpret_cast<m_xml_id_type>(pnt2dyn) << "\">" << endl;
    xmlOutput << "\t<dv_type value=\"envelope\" />" << endl;
    xmlOutput << "\t<duration value=\"" << getDuration() << "\" />" << endl;
    xmlOutput << "\t<rate value=\"" << getSamplingRate() << "\" />" << endl;

    //Print out private vars and collections for Envelope here
    xmlOutput << "\t<totalLength value=\"" << totalLength_ << "\" />" << endl;
    xmlOutput << "\t<currentInterpolatorRate value=\"" <<
	currentInterpolatorRate_ << "\" />" << endl;
    for (envelope_segment& myseg : segments_) {
	    xmlOutput << "\t<segment>" << endl;
	    xmlOutput << "\t\t<type value=\"";
	    switch (myseg.interType) {
		  case LINEAR:
		      xmlOutput << "LINEAR";
		      break;
		  case EXPONENTIAL:
		      xmlOutput << "EXPONENTIAL";
		      break;
		  case CUBIC_SPLINE:
		      xmlOutput << "CUBIC_SPLINE";
		      break;
		}
	    xmlOutput << "\" />" << endl;

	    xmlOutput << "\t\t<length type=\"";
	    switch (myseg.lengthType) {
		  case FIXED:
		      xmlOutput << "FIXED";
		      break;
		  case FLEXIBLE:
		      xmlOutput << "FLEXIBLE";
		      break;
		}
	    xmlOutput << "\" value=\"" << myseg.length << "\" />" << endl;

	    xmlOutput << "\t\t<xyPoint x=\"" << myseg.x << "\" ";
	    xmlOutput << "y=\"" << myseg.y << "\" />" << endl;
	    xmlOutput << "\t</segment>" << endl;
	}
    //Note: the interpolators_ and generatedSegmentLengths_ collections
    //      doesn't need to be backed up; it is used for internal
    //      optimization only, not storing data

    xmlOutput << "</dv>" << endl;
}

//----------------------------------------------------------------------------//
void Envelope::xml_print(ofstream & xmlOutput, list < DynamicVariable * >&dynObjs)
{
    DynamicVariable *pnt2dyn = this;

    //Print the pointer value as an ID, then the "meat" gets printed later
    xmlOutput << "\t\t\t\t<dv_type value=\"envelope\" />" << endl;
    xmlOutput << "\t\t\t\t<dv_ptr id=\"" << reinterpret_cast<m_xml_id_type>(pnt2dyn) << "\" />" << endl;

    // Update dynamic variable list if necessary
    list < DynamicVariable * >::const_iterator dynit;
    for (dynit = dynObjs.begin(); dynit != dynObjs.end(); dynit++) {
	    if ((*dynit) == this)
		break;
	}
    if (dynit == dynObjs.end()) {
	    dynObjs.push_back(this);
	}

}

//----------------------------------------------------------------------------//
void Envelope::xml_read(XmlReader::xmltag * envtag) 
{
	char *value;
    envelope_segment seg;

  if((value = envtag->findChildParamValue("duration", "value")) != 0)
    setDuration(static_cast<m_time_type>(atof(value)));

  if((value = envtag->findChildParamValue("rate", "value")) != 0) {
    setSamplingRate(atoi(value));
  }
    XmlReader::xmltag * segtag;
    while ((segtag = envtag->children->find("segment")) != 0) {
	    XmlReader::xmltag * xy = segtag->children->find("xyPoint");
	    if ((value = xy->getParamValue("x")) != 0) {
		    seg.x = static_cast<m_value_type>(atof(value));
		}
	    if ((value = xy->getParamValue("y")) != 0) {
		    seg.y = static_cast<m_value_type>(atof(value));
		}
	    if ((value = segtag->findChildParamValue("type", "value")) != 0) {
		    if (strcmp(value, "LINEAR") == 0)
			seg.interType = LINEAR;
		    if (strcmp(value, "EXPONENTIAL") == 0)
			seg.interType = EXPONENTIAL;
		    if (strcmp(value, "CUBIC_SPLINE") == 0)
			seg.interType = CUBIC_SPLINE;
		}
	    if ((value = segtag->findChildParamValue("length", "type")) != 0) {
		    if (strcmp(value, "FIXED") == 0)
				seg.lengthType = FIXED;
		    if (strcmp(value, "FLEXIBLE") == 0)
				seg.lengthType = FLEXIBLE;
		}
	    segments_.push_back(seg);
	}

    defineShape();
}
