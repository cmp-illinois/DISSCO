// Updated for the current LASS API (the examples had stopped compiling). -- Tony Chai, 2026
#include "LASS.h"

/**
 *    samplereverb1.cpp
 *
 *    This file demonstrates the simple method of adding reverb effects
 *    to a score
 **/

// Builds the sound. Score::add now takes the sound and deletes it after
// rendering (it used to copy it), so every add needs a sound of its own.
static Sound* makeSound()
{
  std::vector<xy_point> xyPointCollection;
  std::vector<envelope_segment> segmentCollection;
  xy_point xy;
  envelope_segment seg;

  // create a sound:
  Sound& s = *new Sound(4,440);
    
  // adjust the partial balance:
  s.get(0).setParam(RELATIVE_AMPLITUDE, 1.00); 
  s.get(1).setParam(RELATIVE_AMPLITUDE, 0.30); 
  s.get(2).setParam(RELATIVE_AMPLITUDE, 0.10); 
  s.get(3).setParam(RELATIVE_AMPLITUDE, 0.05); 

  // create an amplitude wave shape (using DVS)
  xy.x = 0.0; xy.y = 0.0;
  xyPointCollection.push_back(xy);
  xy.x = 0.2; xy.y = 0.8;
  xyPointCollection.push_back(xy);
  xy.x = 0.4; xy.y = 0.5;
  xyPointCollection.push_back(xy);
  xy.x = 1.0; xy.y = 0.0;
  xyPointCollection.push_back(xy);

  seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 1;
  segmentCollection.push_back(seg);
  seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 1;
  segmentCollection.push_back(seg);
  seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 3;
  segmentCollection.push_back(seg);

  Envelope shape (xyPointCollection, segmentCollection);

  s.setPartialParam(WAVE_SHAPE, shape);
    
  s.setParam(DURATION, 1);
    

  // clear the collections in order to construct a fresh envelope
  xyPointCollection.clear();
  segmentCollection.clear();

  // create a pan envelope:
  xy.x = 0.0; xy.y = 0.0;
  xyPointCollection.push_back(xy);
  xy.x = 1.0; xy.y = 1.0;
  xyPointCollection.push_back(xy);

  seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 1;
  segmentCollection.push_back(seg);

  Envelope pan_left_to_right (xyPointCollection, segmentCollection);
  Pan panL2R (pan_left_to_right);    

  s.setSpatializer(panL2R);
      
  // set the loudness of the sound:
  s.setParam(LOUDNESS, 200);

  return &s;
}

int main (int argc, const char * argv[]) {

  //score:
  Score scor(1, 2, 44100);

  /*
   * Add reverb to the sound using a flat Envelope at .3
   */ 
  
  float room_size = .3;
  Reverb *reverbObj = new Reverb(room_size, 44100);
  scor.use_reverb(reverbObj);
    
  Sound* s = makeSound();
  s->setParam(START_TIME, 0.0);
  scor.add(s);

  s = makeSound();
  s->setParam(START_TIME, 3.0);
  scor.add(s);

  // render in one channel, 44100 Hz
  MultiTrack* renderedScore = scor.doneAddingSounds();
    
  // write to file
  AuWriter::write(*renderedScore, "samplereverb1.au");
    
  delete renderedScore;
  delete reverbObj;
}

