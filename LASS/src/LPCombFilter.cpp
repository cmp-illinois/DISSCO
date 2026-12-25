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
//	LPCombFilter.cpp
//
//----------------------------------------------------------------------------//

/* Best if viewed with 4-space tabs */

#ifndef __LP_COMB_FILTER_CPP
#define __LP_COMB_FILTER_CPP

//----------------------------------------------------------------------------//

#include "SoundSample.h"
#include "Track.h"
#include "MultiTrack.h"
#include "Filter.h"
#include "LPCombFilter.h"
#include "LowPassFilter.h"

#if defined(LASS_WITH_CUDA) || defined(__APPLE__)
#include <vector>
#endif
#ifdef LASS_WITH_CUDA
#include "../CUDA/LPComb/LPCombCuda.h"
#include <new>
#endif
#ifdef __APPLE__
#include <algorithm>
#include <vecLib/vDSP.h>
#endif

//----------------------------------------------------------------------------//
LPCombFilter::LPCombFilter(float gain, long delay, float lpf_gain)
{
	// set parameters
	g = gain;
	D = delay;
	lpf_g = lpf_gain;

	// create the lowpass-feedback filter
	lpf = new LowPassFilter(lpf_g);

	// initialize x_hist queue
	x_hist = new Filter::hist_queue<m_sample_type>(D);
	for(long i=0; i<D; i++)
		x_hist->enqueue(0.0);
}
//----------------------------------------------------------------------------//
LPCombFilter::~LPCombFilter()
{
	delete lpf;
	delete x_hist;
}

//----------------------------------------------------------------------------//
m_sample_type LPCombFilter::do_filter(m_sample_type x_t)
{
	m_sample_type y_t;

	y_t = x_hist->dequeue();
	x_hist->enqueue(x_t + (g * lpf->do_filter(y_t)));

	return y_t;
}

//----------------------------------------------------------------------------//
void LPCombFilter::do_filter_bank_buffer(LPCombFilter* const* filters, std::size_t filterCount,
                                        const float* input, float* output,
                                        m_sample_count_type count)
{
	if (count <= 0 || filterCount == 0) return;
#ifdef LASS_WITH_CUDA
	// Avoid transfer and launch costs for small buffers.
	constexpr m_sample_count_type minimumCudaSamples = 32768;
	if (count >= minimumCudaSamples &&
	    try_filter_bank_cuda(filters, filterCount, input, output, static_cast<std::size_t>(count)))
		return;
#endif
	const float divisor = static_cast<float>(filterCount);
#ifdef __APPLE__
	std::fill_n(output, count, 0.0f);
	std::vector<float> scratch(count);
	for (std::size_t filter = 0; filter < filterCount; ++filter) {
		filters[filter]->do_filter_buffer(input, scratch.data(), count);
		vDSP_vadd(output, 1, scratch.data(), 1, output, 1, static_cast<vDSP_Length>(count));
	}
	const float scale = 1.0f / divisor;
	vDSP_vsmul(output, 1, &scale, output, 1, static_cast<vDSP_Length>(count));
#else
	for (m_sample_count_type sample = 0; sample < count; ++sample) {
		const float value = input[sample];
		float sum = filters[0]->do_filter(value);
		for (std::size_t filter = 1; filter < filterCount; ++filter)
			sum += filters[filter]->do_filter(value);
		output[sample] = sum / divisor;
	}
#endif
}

#ifdef LASS_WITH_CUDA
bool LPCombFilter::try_filter_bank_cuda(LPCombFilter* const* filters, std::size_t filterCount,
                                       const float* input, float* output, std::size_t count) try
{
	// Very short delay lines provide little work for a block-wide scan.
	constexpr long minimumCudaDelay = 128;
	std::vector<lass_cuda::LPCombState> states;
	states.reserve(filterCount);
	for (std::size_t i = 0; i < filterCount; ++i) {
		auto& filter = *filters[i];
		if (filter.D < minimumCudaDelay) return false;
		states.push_back({filter.g, filter.lpf_g, filter.lpf->get_state(),
		                  filter.x_hist->raw_array(), static_cast<std::size_t>(filter.D),
		                  static_cast<std::size_t>(filter.x_hist->raw_back())});
	}
	if (!lass_cuda::filterLPCombBank(input, output, count, states.data(), states.size()))
		return false;

	for (std::size_t i = 0; i < filterCount; ++i) {
		auto& filter = *filters[i];
		const auto cursor = static_cast<long>(states[i].cursor);
		filter.x_hist->raw_back() = filter.x_hist->raw_front() = cursor;
		filter.lpf->set_state(states[i].lowPassState);
	}
	return true;
} catch (const std::bad_alloc&) {
	return false;
}
#endif

//----------------------------------------------------------------------------//
#ifdef __APPLE__
void LPCombFilter::do_filter_buffer(const float* in, float* out, long n)
{
	// Access ring-buffer internals directly to eliminate per-sample call overhead.
	float* arr  = x_hist->raw_array();
	long   len  = x_hist->raw_length();   // == D
	long   back = x_hist->raw_back();
	long   front = x_hist->raw_front();
	float  lpf_s = lpf->get_state();

	for (long i = 0; i < n; i++) {
		float delayed = arr[back];
		if (++back >= len) back = 0;

		// Inline 1st-order IIR: lpf_out = delayed + lpf_g * lpf_state
		float lpf_out = delayed + lpf_g * lpf_s;
		lpf_s = lpf_out;

		arr[front] = in[i] + g * lpf_out;
		if (++front >= len) front = 0;

		out[i] = delayed;
	}

	x_hist->raw_back()  = back;
	x_hist->raw_front() = front;
	lpf->set_state(lpf_s);
}
#endif

//----------------------------------------------------------------------------//
void LPCombFilter::reset()
{
	// recreate the low-pass-feedback unit and the x-history queue
	delete lpf;
	delete x_hist;

	// create the lowpass-feedback filter
	lpf = new LowPassFilter(lpf_g);

	// initialize x_hist queue
	x_hist = new Filter::hist_queue<m_sample_type>(D);
	for(long i=0; i<D; i++)
		x_hist->enqueue(0.0);
}

//----------------------------------------------------------------------------//
void LPCombFilter::xml_print( ofstream& xmlOutput )
{

	xmlOutput << "\t<LPCombFilter>" << endl;

	xmlOutput << "\t\t<g value=\"" << g << "\" />" << endl;
	xmlOutput << "\t\t<D value=\"" << D << "\" />" << endl;
	xmlOutput << "\t\t<lpf_g value=\"" << lpf_g << "\" />" << endl;
	//lpf->xml_print();

	xmlOutput << "\t</LPCombFilter>" << endl;

}

//----------------------------------------------------------------------------//
LPCombFilter::LPCombFilter()
{
}
void LPCombFilter::set_g(float new_g)
{
	g = new_g;
}
void LPCombFilter::set_D(long new_D)
{
	D = new_D;

	// initialize x_hist queue
	x_hist = new Filter::hist_queue<m_sample_type>(D);
	for(long i=0; i<D; i++)
		x_hist->enqueue(0.0);
}
void LPCombFilter::set_lpf_g(float new_lpf_g)
{
	lpf_g = new_lpf_g;

	// create the lowpass-feedback filter
	lpf = new LowPassFilter(lpf_g);
}

void LPCombFilter::xml_read(XmlReader::xmltag *lptag)
{
	char *value;
	if((value = lptag->findChildParamValue("g", "value")) != 0)
		set_g(static_cast<float>(atof(value)));
	if((value = lptag->findChildParamValue("D", "value")) != 0)
		set_D(atoi(value));
	if((value = lptag->findChildParamValue("lpf_g","value")) != 0)
		set_lpf_g(static_cast<float>(atof(value)));
}


//----------------------------------------------------------------------------//
#endif //__LP_COMB_FILTER_CPP
