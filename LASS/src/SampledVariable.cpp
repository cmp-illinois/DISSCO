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
//	SampledVariable.cpp
//
//----------------------------------------------------------------------------//

#include "SampledVariable.h"

#include <bit>

namespace {

const std::vector<SampledVariable::Run> kNoRuns;

} // namespace

//----------------------------------------------------------------------------//
// Replays LinearInterpolator::valueIterator() + LinearInterpolatorIterator
// for entries at float(s)/float(N). Every expression below mirrors the
// original, with the same operand types, so the float results are identical.
class SampledVariable::SampledVariableIterator
    : public AbstractIterator<m_value_type>
{
public:
	SampledVariableIterator(std::shared_ptr<const std::vector<Run>> runs,
	                        m_sample_count_type n, m_value_type mySamplingRate)
	    : runs_(std::move(runs)), n_(n), mySamplingRate_(mySamplingRate),
	      nextEntry_(1), run_(0), leftInRun_(0), prevTime_(0), prevValue_(0),
	      stepsLeft_(0), value_(0), delta_(0)
	{
		// Entry 0 starts the first segment.
		prevValue_ = nextEntryValue();
		prevTime_ = float(0) / float(n_);
	}

	SampledVariableIterator* clone() override
	{
		return new SampledVariableIterator(*this);
	}

	bool hasNext() override
	{
		// Same as InterpolatorIterator::hasNext().
		return !(segmentsDone() && !stepsLeft_);
	}

	m_value_type& next() override
	{
		if (stepsLeft_ > 0)
		{
			stepsLeft_--;
			value_ += delta_;
			return value_;
		}
		else if (!segmentsDone())
		{
			// The segment the original queued for entry pair
			// (nextEntry_ - 1, nextEntry_):
			// LinearInterpolator::valueIterator ...
			m_time_type time = float(nextEntry_) / float(n_);
			m_value_type value = nextEntryValue();
			m_time_type timeDiff = time - prevTime_;
			m_sample_count_type steps =
			    (m_sample_count_type) (timeDiff * mySamplingRate_);

			// ... then LinearInterpolatorIterator::next popping it.
			stepsLeft_ = steps;
			value_ = prevValue_;
			delta_ = (value - prevValue_) / ((m_value_type) steps);

			prevValue_ = value;
			prevTime_ = time;
			nextEntry_++;

			stepsLeft_--;
			return value_;
		}
		else
		{
			// Reading past the end holds the value, as the original does.
			return value_;
		}
	}

private:
	bool segmentsDone() const { return nextEntry_ >= n_; }

	m_value_type nextEntryValue()
	{
		// Entering a new run: load its length.
		if (leftInRun_ == 0)
			leftInRun_ = (*runs_)[run_].length;
		m_value_type v = (*runs_)[run_].value;
		leftInRun_--;
		if (leftInRun_ == 0)
			run_++;
		return v;
	}

	std::shared_ptr<const std::vector<Run>> runs_;
	m_sample_count_type n_;
	m_value_type mySamplingRate_;

	m_sample_count_type nextEntry_;
	std::size_t run_;
	std::uint32_t leftInRun_;
	m_time_type prevTime_;
	m_value_type prevValue_;

	m_sample_count_type stepsLeft_;
	m_value_type value_;
	m_value_type delta_;
};

//----------------------------------------------------------------------------//
SampledVariable::SampledVariable()
    : runs_(std::make_shared<std::vector<Run>>()), count_(0)
{
}

//----------------------------------------------------------------------------//
std::vector<SampledVariable::Run>& SampledVariable::mutableRuns()
{
	if (!runs_)
		runs_ = std::make_shared<std::vector<Run>>();
	else if (runs_.use_count() > 1)
		runs_ = std::make_shared<std::vector<Run>>(*runs_);
	return *runs_;
}

//----------------------------------------------------------------------------//
const std::vector<SampledVariable::Run>& SampledVariable::runs() const
{
	return runs_ ? *runs_ : kNoRuns;
}

//----------------------------------------------------------------------------//
void SampledVariable::append(m_value_type value)
{
	std::vector<Run>& runs = mutableRuns();
	// Compare bit patterns, not values: 0.0 and -0.0 must stay distinct and
	// a NaN must still join its run.
	if (!runs.empty() &&
	    std::bit_cast<std::uint32_t>(runs.back().value) ==
	        std::bit_cast<std::uint32_t>(value))
		runs.back().length++;
	else
		runs.push_back(Run{value, 1});
	count_++;
}

//----------------------------------------------------------------------------//
void SampledVariable::appendRepeated(m_value_type value, m_sample_count_type count)
{
	if (count <= 0)
		return;
	append(value);
	// The rest extend the run append() just ended with. Callers stay within
	// canRepresent (fewer than 2^24 entries), so the length cannot overflow.
	mutableRuns().back().length += (std::uint32_t) (count - 1);
	count_ += count - 1;
}

//----------------------------------------------------------------------------//
m_value_type SampledVariable::entryValue(m_sample_count_type s) const
{
	for (const Run& run : runs())
	{
		if (s < (m_sample_count_type) run.length)
			return run.value;
		s -= run.length;
	}
	return 0;
}

//----------------------------------------------------------------------------//
DynamicVariable* SampledVariable::clone()
{
	return new SampledVariable(*this);
}

//----------------------------------------------------------------------------//
Iterator<m_value_type> SampledVariable::valueIterator()
{
	// Same as LinearInterpolator::valueIterator() for N >= 2 sorted entries.
	m_time_type maxTime = float(count_ - 1) / float(count_);
	m_value_type mySamplingRate = (getDuration() / maxTime) * getSamplingRate();
	return Iterator<m_value_type>(
	    new SampledVariableIterator(runs_, count_, mySamplingRate));
}

//----------------------------------------------------------------------------//
void SampledVariable::scale(m_value_type factor)
{
	// Interpolator::scale multiplies every entry; equal entries stay equal.
	for (Run& run : mutableRuns())
		run.value *= factor;
}

//----------------------------------------------------------------------------//
m_value_type SampledVariable::getMaxValue()
{
	// Same scan as Interpolator::getMaxValue(); repeated values never win
	// a strict '>' so one comparison per run gives the same answer.
	const std::vector<Run>& runs = this->runs();
	if (runs.empty())
		return 0.0;
	m_value_type maxVal = runs.front().value;
	for (const Run& run : runs)
		if (run.value > maxVal) maxVal = run.value;
	return maxVal;
}

//----------------------------------------------------------------------------//
// Prints exactly what Interpolator::xml_print printed for the dense
// LinearInterpolator, so saved scores do not change.
void SampledVariable::xml_print(ofstream& xmlOutput)
{
	DynamicVariable* pnt2dyn = this;

	xmlOutput << "<dv id=\"" << reinterpret_cast<m_xml_id_type>(pnt2dyn) << "\">" << endl;
	xmlOutput << "\t<dv_type value=\"interp\" />" << endl;
	xmlOutput << "\t<interp_type value=\"" << LINEAR << "\" />" << endl;
	xmlOutput << "\t<duration value=\"" << getDuration() << "\" />" << endl;
	xmlOutput << "\t<rate value=\"" << getSamplingRate() << "\" />" << endl;

	m_sample_count_type s = 0;
	for (const Run& run : runs())
	{
		for (std::uint32_t i = 0; i < run.length; i++, s++)
		{
			m_time_type time = float(s) / float(count_);
			xmlOutput << "\t<entry time=\"" << time << "\" ";
			xmlOutput << "value=\"" << run.value << "\" />" << endl;
		}
	}

	xmlOutput << "</dv>" << endl;
}

//----------------------------------------------------------------------------//
void SampledVariable::xml_print(ofstream& xmlOutput, list<DynamicVariable*>& dynObjs)
{
	DynamicVariable* pnt2dyn = this;

	xmlOutput << "\t\t\t\t<dv_type value=\"interp\" />" << endl;
	xmlOutput << "\t\t\t\t<dv_ptr id=\"" << reinterpret_cast<m_xml_id_type>(pnt2dyn) << "\" />" << endl;

	for (DynamicVariable* dv : dynObjs)
		if (dv == this)
			return;
	dynObjs.push_back(this);
}
