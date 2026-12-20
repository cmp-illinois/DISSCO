// Updated for the current LASS API (the examples had stopped compiling). -- Tony Chai, 2026
#include "LASS.h"

/**
*    This sample file demonstrates the use of a Envelope
*    from an entry in the EnvelopeLibrary to a full rendered sound.
*    Note: this program requires a valid library named "library1" (created 
*    with samplelib1.cpp)
**/ 

int main (int argc, const char * argv[]) {

  EnvelopeLibrary envlib;
  // LASS takes file names as char*, which a string literal can't be in
  // C++ (MSVC refuses it, GCC warns), so the name is a char array.
  // -- Tony Chai, 2026
  char libraryFile[] = "library1";
  envlib.loadLibrary(libraryFile);

  // display library entry 1
  envlib.showEnvelope(1);

  Envelope * env;

  // fetch the first envelope from the library
  env = envlib.getEnvelope(1);

  Sound& s1 = *new Sound(2, 440); // the score deletes it after rendering

  // note, dereference Envelope * for use with Sound
  // or wherever an object is expected
  s1.setPartialParam(WAVE_SHAPE, *env);
  s1.setParam(DURATION, 2.2);
  s1.setParam(LOUDNESS, 150);

  Score scor(1, 2, 44100);
  s1.setParam(START_TIME, 0.0);
  scor.add(&s1);
    
  // render in two channels, 44100 Hz
  MultiTrack* renderedScore = scor.doneAddingSounds();
    
  // write to file
  AuWriter::write(*renderedScore, "samplelib4.au");
    
  delete renderedScore;
}
