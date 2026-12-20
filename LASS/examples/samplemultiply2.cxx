// Updated for the current LASS API (the examples had stopped compiling). -- Tony Chai, 2026
#include "LASS.h"


/**
 *   samplemultiply2.cpp
 *
 *   This sample files demonstrates multiplying two envelopes.
 *
 *   There are also some point interpolation tests made.
 *   
 *   Written by Greg Augustine 9/04
 *
 *   Copied from sampleenvelope1.cpp by Michael Aikins (maikins@uiuc.edu)
 *
 **/ 

// Envelope::Print() no longer exists; this prints the envelope's points instead.
static void printEnvelope(const Envelope& env)
{
    for (const xy_point& point : env.getPoints())
        cout << "(" << point.x << ", " << point.y << ") ";
    cout << endl;
}

int main (int argc, const char * argv[]) {
    Sound& s1 = *new Sound(2, 100); // the score deletes it after rendering

    //I made this variable so that if I want to change the duration,
    //I don't need to change it in all the getValue calls
    float dur = 5.0;

    //This loads an envelope library, then multiplies two envelopes chosen together.

    EnvelopeLibrary envlib;

    // LASS takes file names as char*, which a string literal can't be in
    // C++ (MSVC refuses it, GCC warns), so the name is a char array.
    // -- Tony Chai, 2026
    char libraryFile[] = "testlib";
    envlib.loadLibrary(libraryFile);

    Envelope* env1;
    Envelope* env2;

    env1 = envlib.getEnvelope(27);
    env2 = envlib.getEnvelope(34);  

    // "testlib" is not in the repository: it must be an envelope library
    // with at least 34 envelopes, in the folder the program runs in.
    if (env1 == NULL || env2 == NULL) {
        cerr << "samplemultiply2 needs an envelope library \"testlib\" with at least 34 envelopes." << endl;
        return 1;
    }

    printEnvelope(*env1);
    printEnvelope(*env2);  

    Envelope* env = env2->multiply(*env1, *env2);
    
    envlib.addEnvelope(env);

    envlib.saveLibrary(libraryFile);

    printEnvelope(*env);
   
    Envelope envcheck = *env;

    // this tests approximation at various points using the getValue function
    // the first value being the time in question, the second being the 
    // total length of the envelope
    // note: 1.3 does not correspond to a point
    cout << "- Envelope getValue calls" << endl;
    cout << "    value 1: " << envcheck.getValue(0.2, dur) << endl;
    cout << "    value 2: " << envcheck.getValue(1.0, dur) << endl;
    cout << "    value 3: " << envcheck.getValue(1.3, dur) << endl;
    cout << "- Envelope getValue calls END" << endl;
    
    
    //This sets the wave shape of the sound to the envelope we made
    s1.setPartialParam(WAVE_SHAPE, envcheck);
    
    //Set some other parameters
    s1.setParam(DURATION, dur);
    s1.setParam(LOUDNESS, 150);
    
    Score scor(1, 2, 44100);
    s1.setParam(START_TIME, 0.0);
    
    //Add the sound to a score so we can render it
    scor.add(&s1);
    
    // write out xml, just makes it easier to see how things are stored
    
    // render in two channels, 44100 Hz
    MultiTrack* renderedScore = scor.doneAddingSounds();
    
    // write to file
    AuWriter::write(*renderedScore, "samplemult.au");
    
    delete renderedScore;
    
    }
