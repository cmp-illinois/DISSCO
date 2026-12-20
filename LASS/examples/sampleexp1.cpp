// Updated for the current LASS API (the examples had stopped compiling). -- Tony Chai, 2026
#include "LASS.h"

/**
*    sampleexp1.cpp
*    This sample file demonstrates curvature of an exponential curve in a ENV.
**/ 

int main (int argc, const char * argv[])
{
    Sound& s1 = *new Sound(2, 440); // the score deletes it after rendering

    // keep this > 2.0
    m_time_type timePlaying = 6.0;

    // make a ENV...
    std::vector<xy_point> xyPointCollection;
    std::vector<envelope_segment> segmentCollection;
    xy_point xy;
    envelope_segment seg;

    xy.x = 0.0; xy.y = 0.0;
    xyPointCollection.push_back(xy);
    xy.x = 4.0; xy.y = 1.0;
    xyPointCollection.push_back(xy);
    xy.x = 5.0; xy.y = 1.0;
    xyPointCollection.push_back(xy);
    xy.x = 6.0; xy.y = 0.0;
    xyPointCollection.push_back(xy);

    // the ENV will have an exponential attack
    seg.interType = EXPONENTIAL; seg.lengthType = FIXED; seg.timeValue = 4;
    segmentCollection.push_back(seg);
    seg.interType = LINEAR; seg.lengthType = FIXED; seg.timeValue = 1;
    segmentCollection.push_back(seg);
    seg.interType = LINEAR; seg.lengthType = FIXED; seg.timeValue = 1;
    segmentCollection.push_back(seg);

    Envelope env (xyPointCollection, segmentCollection);

    // set up the sounds
    s1.setPartialParam(WAVE_SHAPE, env);
    s1.setParam(DURATION, timePlaying);
    s1.setParam(LOUDNESS, 250);

    // put the sounds in the score
    Score scor(1, 2, 44100);
    s1.setParam(START_TIME, 0.0);
    scor.add(&s1);
    
    // render in two channels, 44100 Hz
    MultiTrack* renderedScore = scor.doneAddingSounds();
    
    // write to file
    AuWriter::write(*renderedScore, "sampleexp1.au");
    
    delete renderedScore;
}
