// Updated for the current LASS API (the examples had stopped compiling). -- Tony Chai, 2026
#include "LASS.h"

/**
*    sampleclipping1.cpp
*
*    one loud 3s sound (4 partials) added 3 times, panned to the left channel,
*    played at 0s and one soft 2s sound (6 partials) panned to the right
*    channel, played at 3s
*
*    files are output with the different clipping management modes:
*    NONE, CLIP, ANTICLIP, SCALE, CHANNEL_SCALE, and CHANNEL_ANTICLIP
**/

// The sounds are built by these functions. Score::add now takes a sound and
// deletes it after rendering (it used to copy it), so every add needs a sound
// of its own.
static Sound* makeLoudSound()
{
    std::vector<xy_point> xyPointCollection;
    std::vector<envelope_segment> segmentCollection;
    xy_point xy;
    envelope_segment seg;

    // Create a loud sound in the left channel:
    Sound& loudSound = *new Sound(4,440);

    // create an amplitude wave shape (using DVS):
    xy.x = 0.0; xy.y = 0.0;
    xyPointCollection.push_back(xy);
    xy.x = 0.1; xy.y = 0.9;
    xyPointCollection.push_back(xy);
    xy.x = 0.2; xy.y = 0.5;
    xyPointCollection.push_back(xy);
    xy.x = 0.9; xy.y = 0.3;
    xyPointCollection.push_back(xy);
    xy.x = 1.0; xy.y = 0.0;
    xyPointCollection.push_back(xy);

    seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 1;
    segmentCollection.push_back(seg);
    seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 1;
    segmentCollection.push_back(seg);
    seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 7;
    segmentCollection.push_back(seg);
    seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 1;
    segmentCollection.push_back(seg);

    Envelope shape1 (xyPointCollection, segmentCollection);
    loudSound.setPartialParam(WAVE_SHAPE, shape1);
    
    // some other embellishments:
    loudSound.setParam(DURATION, 3);
    loudSound.setParam(LOUDNESS, 200);
    Constant zero(0.0);
    Pan left(zero);
    loudSound.setSpatializer(left);

    return &loudSound;
}

static Sound* makeSoftSound()
{
    std::vector<xy_point> xyPointCollection;
    std::vector<envelope_segment> segmentCollection;
    xy_point xy;
    envelope_segment seg;

    // Create a soft sound in the right channel:
    Sound& softSound = *new Sound(6,532);
    
    // create an amplitude wave shape (using DVS):
    xy.x = 0.0; xy.y = 0.0;
    xyPointCollection.push_back(xy);
    xy.x = 0.4; xy.y = 0.9;
    xyPointCollection.push_back(xy);
    xy.x = 0.5; xy.y = 0.9;
    xyPointCollection.push_back(xy);
    xy.x = 0.6; xy.y = 0.1;
    xyPointCollection.push_back(xy);
    xy.x = 1.0; xy.y = 0.0;
    xyPointCollection.push_back(xy);

    seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 4;
    segmentCollection.push_back(seg);
    seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 1;
    segmentCollection.push_back(seg);
    seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 1;
    segmentCollection.push_back(seg);
    seg.interType = LINEAR; seg.lengthType = FLEXIBLE; seg.timeValue = 4;
    segmentCollection.push_back(seg);

    Envelope shape2 (xyPointCollection, segmentCollection);
    softSound.setPartialParam(WAVE_SHAPE, shape2);
    
    // some other embellishments:
    softSound.setParam(DURATION, 2);
    softSound.setParam(LOUDNESS, 50);
    Constant one(1.0);
    Pan right(one);
    softSound.setSpatializer( right );

    return &softSound;
}

// Renders the score with one clipping management mode and writes it to a file.
// The mode is now chosen when the score is made: the amplitude-based modes
// (SCALE, CHANNEL_SCALE, ANTICLIP) need amplitude tracks that are only kept
// while rendering if the score's mode asks for them, so the old way (render
// once with no clipping management, then call Score::manageClipping on
// copies) no longer works for those modes.
static void renderWithMode(Score::ClippingManagementMode mode, const char* fileName)
{
    // Place the sounds into a score:
    Score score(1, 2, 44000);
    score.setClippingManagementMode(mode);

    for (int i = 0; i < 3; i++) {
        Sound* loudSound = makeLoudSound();
        loudSound->setParam(START_TIME, 0.0);
        score.add(loudSound);
    }

    Sound* softSound = makeSoftSound();
    softSound->setParam(START_TIME, 2.5);
    score.add(softSound);

    MultiTrack* renderedScore = score.doneAddingSounds();
    AuWriter::write(*renderedScore, fileName);
    delete renderedScore;
}

int main (int argc, const char * argv[]) {

    // render the score with no clipping management:
    cout << "NONE..." << endl;
    renderWithMode(Score::NONE, "sampleclipping1-NONE.au");

    // now, try different clipping management modes:
    cout << "CLIP..." << endl;
    renderWithMode(Score::CLIP, "sampleclipping1-CLIP.au");

    cout << "SCALE..." << endl;
    renderWithMode(Score::SCALE, "sampleclipping1-SCALE.au");

    cout << "CHANNEL_SCALE..." << endl;
    renderWithMode(Score::CHANNEL_SCALE, "sampleclipping1-CHANNEL_SCALE.au");

    cout << "ANTICLIP..." << endl;
    renderWithMode(Score::ANTICLIP, "sampleclipping1-ANTICLIP.au");

    cout << "CHANNEL_ANTICLIP..." << endl;
    renderWithMode(Score::CHANNEL_ANTICLIP, "sampleclipping1-CHANNEL_ANTICLIP.au");
}
