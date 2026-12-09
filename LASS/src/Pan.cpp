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
//	Pan.cpp		
//
//----------------------------------------------------------------------------//

#ifndef __PAN_CPP
#define __PAN_CPP

//----------------------------------------------------------------------------//

#include "Pan.h"

#include "Iterator.h"
#include "Constant.h"
#include "Envelope.h"

#include <vector>

//----------------------------------------------------------------------------//

Pan::Pan(DynamicVariable& v)
    :panVar_(v.clone()){}
Pan::~Pan(){
  delete panVar_;
  //cout<<"pan descructor called"<<endl;
}    
void Pan::set(DynamicVariable& v)
{
    delete panVar_;
    panVar_ = v.clone();
}

Pan* Pan::clone()
{   
    return new Pan(*panVar_);
}

MultiTrack* Pan::spatialize_Track(Track& t, int numTracks)
{
    m_sample_count_type sampleCount = t.getWave().getSampleCount();
    m_rate_type samplingRate = t.getWave().getSamplingRate();
   
    // create an empty multi Track object:
    MultiTrack* mt = new MultiTrack(numTracks, sampleCount, samplingRate);
   
    // tell panVar_ this information.
    panVar_->setSamplingRate(samplingRate);
    panVar_->setDuration( float(sampleCount) / float(samplingRate));
    
    // get references to the input
    SoundSample& inWave = t.getWave();
    bool doAmp = t.hasAmp();
    SoundSample* inAmp = doAmp ? &t.getAmp() : 0;


    // for each channel:
    for (int c=0; c<numTracks; c++)
    {
        // get references for this channel.
        SoundSample& thisWave = mt->get(c)->getWave();
        SoundSample* thisAmp = doAmp ? &mt->get(c)->getAmp() : 0;

        // With a single output channel there's nothing to pan across, and
        // float(c) / float(numTracks-1) below would divide by zero (0/0 =
        // NaN), silently poisoning every sample. Pass the signal through
        // unscaled instead. -- Tony Chai, 2026
        if (numTracks == 1) {
            for (m_sample_count_type i=0; i<sampleCount; i++)
            {
                thisWave[i] = inWave[i];
                if (doAmp) (*thisAmp)[i] = (*inAmp)[i];
            }
            continue;
        }

        // get an iterator for the pan variable:
        Iterator<m_value_type> panIter = panVar_->valueIterator();

        // create a position value for this channel:
        m_value_type pos = float(c) / float(numTracks-1);

        // Iterate over each sample
        m_value_type scale;
        for (m_sample_count_type i=0; i<sampleCount; i++)
        {
            // calculate the scaling factor:
            scale = static_cast<m_value_type>(1.0 - fabs(pos - panIter.next()));
            if (scale > 1.0) scale = 1.0;
            if (scale < 0.0) scale = 0.0;

            thisWave[i] = scale * inWave[i];
            if (doAmp) (*thisAmp)[i] = scale * (*inAmp)[i];
        }
    }
     
    // Return the multitrack object
    return mt;
}

MultiTrack* Pan::spatialize_MultiTrack(MultiTrack& t, int numTracks,
                                       m_sample_count_type sampleCount,
                                       m_rate_type samplingRate)
{
    // The single pass covers the common case: two or more channels, no
    // amplitude tracks, every input track exactly sampleCount samples at
    // samplingRate (so spatialize_Track would give each the same pan
    // duration and rate), and a pan variable whose iterators then all yield
    // the same values (an Envelope or a Constant).
    bool single = numTracks >= 2 && t.size() > 0 && !Track::amplitudeTrackingEnabled() &&
                  (dynamic_cast<Envelope*>(panVar_) || dynamic_cast<Constant*>(panVar_));
    for (Track* track : t)
        if (track->hasAmp() || track->getWave().getSampleCount() != sampleCount ||
            track->getWave().getSamplingRate() != samplingRate)
            single = false;
    if (!single)
        return Spatializer::spatialize_MultiTrack(t, numTracks, sampleCount, samplingRate);

    MultiTrack* mt = new MultiTrack(numTracks, sampleCount, samplingRate);

    // As spatialize_Track.
    panVar_->setSamplingRate(samplingRate);
    panVar_->setDuration( float(sampleCount) / float(samplingRate));
    Iterator<m_value_type> panIter = panVar_->valueIterator();

    std::vector<float*> out((size_t) numTracks);
    std::vector<m_value_type> pos((size_t) numTracks);
    for (int c = 0; c < numTracks; c++)
    {
        out[(size_t) c] = &mt->get(c)->getWave()[0];
        pos[(size_t) c] = float(c) / float(numTracks-1);
    }
    std::vector<const float*> in;
    for (Track* track : t)
        in.push_back(&track->getWave()[0]);

    for (m_sample_count_type i = 0; i < sampleCount; i++)
    {
        const m_value_type v = panIter.next();
        for (int c = 0; c < numTracks; c++)
        {
            // spatialize_Track's scale for this channel and sample.
            m_value_type scale = static_cast<m_value_type>(1.0 - fabs(pos[(size_t) c] - v));
            if (scale > 1.0) scale = 1.0;
            if (scale < 0.0) scale = 0.0;
            // MultiTrack::composite adds each spatialized track, in track
            // order, onto the zeroed output.
            float sample = out[(size_t) c][i];
            for (const float* input : in)
                sample += scale * input[i];
            out[(size_t) c][i] = sample;
        }
    }
    return mt;
}

void Pan::xml_print( ofstream& xmlOutput )
{
	xmlOutput << "\t\t<pan>" << endl;
	
	xmlOutput << "\t\t</pan>" << endl;
}



//----------------------------------------------------------------------------//
#endif //__PAN_CPP
