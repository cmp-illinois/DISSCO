// Updated for the current LASS API (the examples had stopped compiling). -- Tony Chai, 2026
#include "LASS.h"

/**
 *    samplereverb3.cpp
 *
 *    This file demonstrates the simple method of adding reverb effects
 *    to a single partial
 **/

// Builds the sound. Score::add now takes the sound and deletes it after
// rendering (it used to copy it), so every add needs a sound of its own.
// If panEnvelope is given, it gets a copy of the sound's pan envelope.
static Sound* makeSound(Envelope** panEnvelope = NULL)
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

  // create an amplitude wave shape (using DVS):
  xy.x = 0.0; xy.y = 0.0;
  xyPointCollection.push_back(xy);
  xy.x = 0.2; xy.y = 0.8;
  xyPointCollection.push_back(xy);
  xy.x = 0.4; xy.y = 0.5;
  xyPointCollection.push_back(xy);
  xy.x = 1.0; xy.y = 0.0;
  xyPointCollection.push_back(xy);

  seg.interType = LINEAR; seg.lengthType = FIXED; seg.timeValue = 1;
  segmentCollection.push_back(seg);
  seg.interType = LINEAR; seg.lengthType = FIXED; seg.timeValue = 1;
  segmentCollection.push_back(seg);
  seg.interType = LINEAR; seg.lengthType = FIXED; seg.timeValue = 3;
  segmentCollection.push_back(seg);

  Envelope shape (xyPointCollection, segmentCollection);

  // set the loudness of the sound:
  s.setParam(LOUDNESS, 200);

  s.setPartialParam(WAVE_SHAPE, shape);
    
  s.setParam(DURATION, 1);
    
    
  // clear the collections in order to construct a fresh envelope:
  xyPointCollection.clear();
  segmentCollection.clear();

  // create a pan envelope:
  xy.x = 0.0; xy.y = 0.0;
  xyPointCollection.push_back(xy);
  xy.x = 0.5; xy.y = 1.0;
  xyPointCollection.push_back(xy);
  xy.x = 1.0; xy.y = 0.0;
  xyPointCollection.push_back(xy);

  seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 1;
  segmentCollection.push_back(seg);
  seg.interType = EXPONENTIAL; seg.lengthType = FLEXIBLE; seg.timeValue = 1;
  segmentCollection.push_back(seg);

  Envelope pan_left_to_right (xyPointCollection, segmentCollection);
  Pan panL2R (pan_left_to_right);

  // pan the sound around:
  s.setSpatializer (panL2R);

  // set the loudness of the sound:
  s.setParam(LOUDNESS, 200);

  // the pan envelope is also used below as the reverb's percent envelope
  if (panEnvelope != NULL)
    *panEnvelope = new Envelope(pan_left_to_right);

  return &s;
}

int main (int argc, const char * argv[]) {

  Envelope* percentReverb = NULL;
  Sound* s = makeSound(&percentReverb);

  //score:
  Score scor(1, 2, 44100);

  // use channel anticlipping (now chosen right after the score is made)
  scor.setClippingManagementMode(Score::CHANNEL_ANTICLIP);

  /*
   * Add reverb to the sound using the simple constructor that
   * specifies only room size.  The room size is a value between
   * 0.0 and 1.0.  At 0.0, virtually no reverb can be detected,
   * whereas at 1.0, the reverb becomes overpowering and muddy, 
   * as in a giant stadium with terrible many echos and little 
   * direct sound.  0.3 is a moderate amount of reverb.
   */
  float hilow_spread   = 0.85;
  float all_pass_gain  = 0.70;
  float reverb_delay   = 0.10;
  Reverb *reverbObj = new Reverb(percentReverb, hilow_spread, all_pass_gain, reverb_delay, 44100);

  s->setParam(START_TIME, 0.0);
  scor.add(s);

  s = makeSound();
  s->setParam(START_TIME, 3.0);
  scor.add(s);
    
  // render in one channel, 44100 Hz
  MultiTrack* renderedScore = scor.doneAddingSounds();
    
  // write to file
  AuWriter::write(*renderedScore, "samplereverb3.au");
    
  delete renderedScore;
  delete reverbObj; // it also deletes percentReverb
}

