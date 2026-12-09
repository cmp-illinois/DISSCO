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
void LPCombFilter::do_filter_sum(LPCombFilter* const* filters, int count,
                                 const float* in, float* sum, long n)
{
	constexpr int kMaxFilters = 8;
	if (count < 1 || count > kMaxFilters) {
		// Not used by Reverb; the plain per-sample form.
		for (long i = 0; i < n; i++) {
			float y = 0;
			for (int f = 0; f < count; f++)
				y = (f == 0) ? filters[f]->do_filter(in[i]) : y + filters[f]->do_filter(in[i]);
			sum[i] = y / (m_sample_type) count;
		}
		return;
	}

	// The ring buffers' raw state, as do_filter_buffer uses it.
	float* arr[kMaxFilters];
	long len[kMaxFilters], back[kMaxFilters], front[kMaxFilters];
	float lp[kMaxFilters], gain[kMaxFilters], lpGain[kMaxFilters];
	for (int f = 0; f < count; f++) {
		LPCombFilter* filter = filters[f];
		arr[f] = filter->x_hist->raw_array();
		len[f] = filter->x_hist->raw_length();
		back[f] = filter->x_hist->raw_back();
		front[f] = filter->x_hist->raw_front();
		lp[f] = filter->lpf->get_state();
		gain[f] = filter->g;
		lpGain[f] = filter->lpf_g;
	}

	const m_sample_type divisor = (m_sample_type) count;
	for (long i = 0; i < n; i++) {
		const float x = in[i];
		float y = 0;
		for (int f = 0; f < count; f++) {
			// do_filter: y_t = x_hist->dequeue();
			//            x_hist->enqueue(x_t + (g * lpf->do_filter(y_t)));
			// with LowPassFilter::do_filter: out = in + (g * last out).
			const float delayed = arr[f][back[f]];
			if (++back[f] == len[f]) back[f] = 0;
			lp[f] = delayed + (lpGain[f] * lp[f]);
			arr[f][front[f]] = x + (gain[f] * lp[f]);
			if (++front[f] == len[f]) front[f] = 0;
			// Reverb::do_reverb: y = c0; y += c1; ...
			y = (f == 0) ? delayed : y + delayed;
		}
		sum[i] = y / divisor;
	}

	for (int f = 0; f < count; f++) {
		LPCombFilter* filter = filters[f];
		filter->x_hist->raw_back() = back[f];
		filter->x_hist->raw_front() = front[f];
		filter->lpf->set_state(lp[f]);
	}
}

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
