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
//	AllPassFilter.cpp
//
//----------------------------------------------------------------------------//

/* Best if viewed with 4-space tabs */

#ifndef __ALL_PASS_FILTER_CPP
#define __ALL_PASS_FILTER_CPP
//----------------------------------------------------------------------------//

#include "SoundSample.h"
#include "Track.h"
#include "MultiTrack.h"
#include "Filter.h"
#include "LPCombFilter.h"
#include "LowPassFilter.h"
#include "AllPassFilter.h"

#ifdef __APPLE__
#include <vecLib/vDSP.h>
#endif

//----------------------------------------------------------------------------//

AllPassFilter::AllPassFilter(float gain, long delay)
{
	// set parameters
	g = gain;
	g_sqrd = g*g;
	D = delay;


	// initialize x_hist queue and y_hist queue
	x_hist = new Filter::hist_queue<m_sample_type>(D);
	x_hist->clear();
	y_hist = new Filter::hist_queue<m_sample_type>(D);
	y_hist->clear();
}
//----------------------------------------------------------------------------//

AllPassFilter::~AllPassFilter()
{
	delete y_hist;
	delete x_hist;
}

//----------------------------------------------------------------------------//

m_sample_type AllPassFilter::do_filter(m_sample_type x_t)
{
	m_sample_type y_t;
        
	y_t=-g*x_t + (1-g_sqrd)*(x_hist->dequeue() + g*y_hist->dequeue()); 
	x_hist->enqueue(x_t);
        y_hist->enqueue(y_t);
	return y_t;
}

//----------------------------------------------------------------------------//

#ifdef __APPLE__
void AllPassFilter::do_filter_buffer(const float* in, float* out, long n)
{
	// y(t) = -g*x(t) + (1-g²)*(x(t-D) + g*y(t-D))
	//
	// Since the recurrence closes over D samples (not 1), within each
	// D-sample block all outputs are independent — x(t-D) and y(t-D)
	// are fully determined by the previous block.  vDSP handles the
	// arithmetic for each block.
	//
	// Coefficients (precomputed from g and g_sqrd):
	//   coef_g          = g
	//   one_minus_gsq   = 1 - g²
	//   neg_g           = -g
	const float one_minus_gsq = 1.0f - g_sqrd;
	const float neg_g         = -g;

	std::vector<float> x_prev(D), y_prev(D), tmp(D);

	long i = 0;
	while (i < n) {
		long block = std::min((long)D, n - i);

		// Drain the D oldest values from each history queue.
		for (long j = 0; j < block; j++) {
			x_prev[j] = x_hist->dequeue();
			y_prev[j] = y_hist->dequeue();
		}

		// tmp[j] = g * y_prev[j] + x_prev[j]
		vDSP_vsma(y_prev.data(), 1, &g, x_prev.data(), 1, tmp.data(), 1,
		          (vDSP_Length)block);

		// tmp[j] = (1 - g²) * tmp[j]
		vDSP_vsmul(tmp.data(), 1, &one_minus_gsq, tmp.data(), 1,
		           (vDSP_Length)block);

		// out[i+j] = (-g) * in[i+j] + tmp[j]
		vDSP_vsma(in + i, 1, &neg_g, tmp.data(), 1, out + i, 1,
		          (vDSP_Length)block);

		// Push new input and output into the history queues.
		for (long j = 0; j < block; j++) {
			x_hist->enqueue(in[i + j]);
			y_hist->enqueue(out[i + j]);
		}

		i += block;
	}
}
#endif

//----------------------------------------------------------------------------//
// do_filter for m samples whose places in the two rings don't wrap.
static void allPassRun(float* __restrict xRing, float* __restrict yRing,
                       const float* __restrict in, float* __restrict out, float gain,
                       float oneMinusGsq, long m)
{
	for (long i = 0; i < m; i++) {
		const float xOld = xRing[i];
		const float yOld = yRing[i];
		const float x = in[i];
		const float y = -gain * x + oneMinusGsq * (xOld + gain * yOld);
		xRing[i] = x;
		yRing[i] = y;
		out[i] = y;
	}
}

//----------------------------------------------------------------------------//
void AllPassFilter::do_filter_block(const float* in, float* out, long n)
{
	// do_filter: y = -g*x + (1-g_sqrd)*(x_hist->dequeue() + g*y_hist->dequeue());
	//            x_hist->enqueue(x); y_hist->enqueue(y);
	float* xa = x_hist->raw_array();
	float* ya = y_hist->raw_array();
	const long xLen = x_hist->raw_length();
	const long yLen = y_hist->raw_length();
	long xBack = x_hist->raw_back(), xFront = x_hist->raw_front();
	long yBack = y_hist->raw_back(), yFront = y_hist->raw_front();
	const float gain = g;
	const float oneMinusGsq = 1 - g_sqrd;
	// Both queues are full (dequeue, then enqueue in the same place), so up
	// to a ring's end every output depends only on older ones: a straight
	// run, several samples at once. -- Tony Chai, 2026
	long done = 0;
	if (xBack == xFront && yBack == yFront && xLen > 0 && yLen > 0)
		while (done < n) {
			const long m = std::min({n - done, xLen - xBack, yLen - yBack});
			allPassRun(xa + xBack, ya + yBack, in + done, out + done, gain, oneMinusGsq, m);
			xBack += m;
			if (xBack == xLen) xBack = 0;
			yBack += m;
			if (yBack == yLen) yBack = 0;
			xFront = xBack;
			yFront = yBack;
			done += m;
		}
	for (long i = done; i < n; i++) {
		const float xOld = xa[xBack];
		if (++xBack == xLen) xBack = 0;
		const float yOld = ya[yBack];
		if (++yBack == yLen) yBack = 0;
		const float x = in[i];
		const float y = -gain * x + oneMinusGsq * (xOld + gain * yOld);
		xa[xFront] = x;
		if (++xFront == xLen) xFront = 0;
		ya[yFront] = y;
		if (++yFront == yLen) yFront = 0;
		out[i] = y;
	}
	x_hist->raw_back() = xBack;
	x_hist->raw_front() = xFront;
	y_hist->raw_back() = yBack;
	y_hist->raw_front() = yFront;
}

//----------------------------------------------------------------------------//

void AllPassFilter::reset()
{
	x_hist->clear();
	y_hist->clear();
}

//----------------------------------------------------------------------------//

void AllPassFilter::xml_print( ofstream& xmlOutput )
{

	xmlOutput << "\t<AllPassFilter>" << endl;
	xmlOutput << "\t\t<g value=\"" << g << "\" />" << endl;
	//cout << "\t\t<g_sqrd value=\"" << g_sqrd << "\" />" << endl;
	xmlOutput << "\t\t<D value=\"" << D << "\" />" << endl;
	xmlOutput << "\t</AllPassFilter>" << endl;

}
//----------------------------------------------------------------------------//

AllPassFilter::AllPassFilter()
{
}

void AllPassFilter::set_g(float gain)
{
	g = gain;
	g_sqrd = g*g;
}
void AllPassFilter::set_D(long delay)
{
	D = delay;

	// initialize x_hist queue and y_hist queue
	x_hist = new Filter::hist_queue<m_sample_type>(D);
	for(long i=0; i<D; i++)
		x_hist->enqueue(0.0);
        
        y_hist = new Filter::hist_queue<m_sample_type>(D);
        for(long j=0; j<D; j++)
                y_hist->enqueue(0.0);         

}

void AllPassFilter::xml_read(XmlReader::xmltag *apftag)
{
	char *value;
	if((value = apftag->findChildParamValue("g","value")) != 0)
		set_g(static_cast<float>(atof(value)));
	
	if((value = apftag->findChildParamValue("D","value")) != 0)
		set_D(atoi(value));
}

//----------------------------------------------------------------------------//

#endif //__ALL_PASS_FILTER_CPP

