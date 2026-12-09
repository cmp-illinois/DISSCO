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
//	SampledVariable.h
//
//----------------------------------------------------------------------------//

#ifndef __SAMPLED_VARIABLE_H
#define __SAMPLED_VARIABLE_H

#include "StandardHeaders.h"
#include "Types.h"
#include "DynamicVariable.h"
#include "AbstractIterator.h"

#include <cstdint>
#include <memory>
#include <vector>

/**
*	A compact, exact stand-in for a LinearInterpolator whose N entries sit at
*	the relative times float(s) / float(N), s = 0 .. N-1.
*
*	Loudness::calculate used to build exactly such an interpolator for every
*	partial, one entry per audio sample, and its iterator then copied all N
*	entries into a list. That cost tens of bytes per sample per partial for
*	every sound being rendered. This class stores the entry values
*	run-length compressed (runs of bit-identical values) and its iterator
*	recomputes each segment's step count and slope with the same float
*	expressions LinearInterpolator::valueIterator and
*	LinearInterpolatorIterator::next use, so it emits the same values bit for
*	bit at any duration and sampling rate (not only when the render rate
*	equals the loudness rate).
*
*	Only use it where canRepresent(N) holds: with fewer than 2 entries the
*	interpolator takes special-case paths, and from 2^24 entries on the
*	float times stop being strictly increasing, so the interpolator's sort is
*	no longer a no-op. Callers keep the LinearInterpolator for those cases.
*
*	Adapted from DISSCO 2.1 viskores-restructure a72bf9e (compact loudness
*	scalar); the exact segment replay is new.
**/
class SampledVariable : public DynamicVariable
{
public:
	/// Largest entry count whose float times are strictly increasing.
	static constexpr m_sample_count_type kMaxEntries = (1L << 24) - 1;

	/// True when N entries can be represented exactly.
	static bool canRepresent(m_sample_count_type n)
	{
		return n >= 2 && n <= kMaxEntries;
	}

	SampledVariable();

	/// Append the entry for the next relative time float(s) / float(N).
	void append(m_value_type value);

	/// The same as calling append(value) count times.
	void appendRepeated(m_value_type value, m_sample_count_type count);

	/// Number of entries appended so far (N).
	m_sample_count_type entryCount() const { return count_; }

	/// Number of stored runs (for tests and memory accounting).
	std::size_t runCount() const { return runs_ ? runs_->size() : 0; }

	/// Value of entry s, by walking the runs (for tests and export).
	m_value_type entryValue(m_sample_count_type s) const;

	DynamicVariable* clone() override;
	Iterator<m_value_type> valueIterator() override;
	void scale(m_value_type factor) override;
	m_value_type getMaxValue() override;
	void xml_print(ofstream& xmlOutput, list<DynamicVariable*>& dynObjs) override;
	void xml_print(ofstream& xmlOutput) override;

	struct Run
	{
		m_value_type value;
		std::uint32_t length;
	};

	/// The runs, in entry order (read-only; shared between copies).
	const std::vector<Run>& runs() const;

private:
	class SampledVariableIterator;

	/// Copy-on-write: copies share runs until one of them is scaled or
	/// appended to.
	std::vector<Run>& mutableRuns();

	std::shared_ptr<std::vector<Run>> runs_;
	m_sample_count_type count_;
};

#endif //__SAMPLED_VARIABLE_H
