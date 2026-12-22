/*
LASS (additive sound synthesis library)
Copyright (C) 2005  Sever Tipei (s-tipei@uiuc.edu)
Modified by Ming-ching Chiu 2013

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
//	Score.cpp
//
//----------------------------------------------------------------------------//

#ifndef __SCORE_CPP
#define __SCORE_CPP

//----------------------------------------------------------------------------//

#include "Score.h"
#include "Types.h"
#include "RenderMemory.h"
#include "StageProfiler.h"
#ifdef LASS_HAVE_CUDA
#include "../gpu/GpuFastSound.h"
#endif

#include <algorithm>
#include <map>
#include <memory>

// Defined further down; maps a clipping mode to whether it reads the amp buffer.
static bool modeNeedsAmplitude(Score::ClippingManagementMode mode);

//----------------------------------------------------------------------------//

// This struct passes data between the main thread and the worker threads
struct ThreadEntry{
  //pointer to the score
  Score* score;
  int threadID;
  bool gpuOnly; // an extra thread, only for sounds that render on the GPU
  //pointer to the deque<Sound*> sounds of the score
  std::deque<Sound*>* sounds;
  int numChannels;
  int samplingRate;
  std::mutex* mutexSoundVector;
  int* soundsRendered;
  int* soundObjectsCreated;

  Semaphore* semEmptySlotsSounds;
  Semaphore* semFullSlotsSounds;
  Semaphore* semEmptySlotsRendered;
  Semaphore* semFullSlotsRendered;

  MultiTrack** scoreMultiTrack;

};


//------------------------------------------------------------------------------
void Score::add(Sound* _sound){

  // To prevent unnecessary memory use, this function is temporarily blocked
  // when there are too many sounds objects waiting to be rendered.
  // 200 is just an arbitrary number.
  // This funcion can be upgraded to block the main thread in a fancier way, but
  // for now this is enough.
  //                                           --Ming-ching May 06, 2013

  // Rubin Du July 2024: Integrated the resource management, producer thread / consumer thread synchronization, and optimized concurrency by implementing semaphores

  semEmptySlotsSounds.wait();  // Wait for an empty slot in sounds vector

  // Measured here: once it is in `sounds`, a worker may render and delete it.
  const m_time_type totalDuration = _sound->getTotalDuration();
  const std::uint64_t sampleCount =
    static_cast<std::uint64_t>(std::max(0.0f, totalDuration) * float(samplingRate));

  {
    std::lock_guard<std::mutex> lock(mutexSoundVector);
    sounds.push_back(_sound);
    soundObjectsCreated ++;

    // Sounds are numbered in the order they are added; that number, not the
    // thread that renders it, picks the sound's private random stream.
    if (renderSeed_)
      _sound->setRenderSeed(
          RenderRandom::derive(*renderSeed_, (std::uint64_t) soundObjectsCreated));

    //update scoreEndTime (computed locally, then published to the mixing thread)
    m_time_type endTime = scoreEndTime.load();
    m_time_type soundEndTime = _sound->getParam(START_TIME) +
                                     totalDuration;
    if (soundEndTime > endTime) {
      endTime = soundEndTime;
      //cout<<"Score End Time Updated: "<< scoreEndTime << "seconds"<<endl;
    }
      // figure in the reverb die-out period
    if(reverbObj != NULL)
    endTime += reverbObj->getDecay();
    scoreEndTime.store(endTime);
  }

  warnIfMemoryIsShort(sampleCount);

  semFullSlotsSounds.post();  // Signal that there is a full slot in sounds vector

}

//------------------------------------------------------------------------------
void Score::warnIfMemoryIsShort(std::uint64_t _sampleCount){
  if (memoryWarned_ || memoryAvailable_ == 0)
    return;
  latestSampleCounts_.push_back(_sampleCount);
  const bool gpu = gpuThreadsRunning_.load();
  const int running = render_memory::threadsRunning(projectThreads_, gpu);
  if (latestSampleCounts_.size() > static_cast<size_t>(render_memory::places(running)))
    latestSampleCounts_.pop_front();

  const bool amplitudeTracks = Track::amplitudeTrackingEnabled();
  const std::uint64_t pieceBytes =
    static_cast<std::uint64_t>(scoreEndTime.load() * float(samplingRate))
    * numChannels * sizeof(m_sample_type) * (amplitudeTracks ? 2 : 1);
  const std::string warning = render_memory::warning(
    latestSampleCounts_, projectThreads_, numChannels, amplitudeTracks, pieceBytes,
    memoryAvailable_, gpu);
  if (!warning.empty()) {
    cerr << warning << flush;
    memoryWarned_ = true;
  }
}

//------------------------------------------------------------------------------
/**
* This function is the entry of the worker threads.
* It gets the Sound objects from the score, renders them, and put all the
* rendered sounds in renderedThreadScore.
**/
void render(ThreadEntry* _threadEntry){
  // Take ownership of the heap-allocated entry passed from the main thread.
  std::unique_ptr<ThreadEntry> owned(_threadEntry);
  ThreadEntry& threadEntry = *owned;
  while(true){
#ifdef LASS_HAVE_CUDA
    // An extra thread stops as soon as sounds render on the CPU, so that no
    // more threads compute there than the project asks for.
    if (threadEntry.gpuOnly
        && !(lass_gpu::gpuFastRequested() && lass_gpu::lastRenderUsedGpu()))
      return;
    if (threadEntry.gpuOnly)
      threadEntry.score->addPlacesForGpuThreads();
#endif
    // Bug fix: sounds are now taken oldest first and numbered, so they can
    // be mixed in the order the score got them (see compositeRenderedSounds).
    // A place for this thread's rendered sound is reserved *before* taking a
    // sound; otherwise later sounds could fill every place while the sound
    // whose turn it is waits for one, and rendering would stop.
    // -- Tony Chai, 2026
    threadEntry.semEmptySlotsRendered->wait(); // Reserve a place for the result
    threadEntry.semFullSlotsSounds->wait(); // Wait for a full slot in sounds vector

    //Lock the sounds vector
    threadEntry.mutexSoundVector->lock();

      if (threadEntry.sounds->size()) {
          const int soundNumber = ++*(threadEntry.soundsRendered);
          cout<<"Thread #"<<threadEntry.threadID<<": Rendering sound #"<<
                soundNumber<<" of "<<
                *(threadEntry.soundObjectsCreated)<<endl;

          Sound* sound = threadEntry.sounds->front();
          threadEntry.sounds->pop_front();
          threadEntry.mutexSoundVector->unlock();

          // Render the sound outside the critical section
          MultiTrack* renderedSound = sound->render(threadEntry.numChannels,threadEntry.samplingRate);

          threadEntry.score->addRenderedSound(soundNumber, sound->getParam(START_TIME),
                                              renderedSound);

          delete sound;

          threadEntry.semEmptySlotsSounds->post();  // Signal that there is an empty slot in sounds vector
      }
      else {
          threadEntry.mutexSoundVector->unlock();
          threadEntry.semFullSlotsSounds->post();  // Put back the full slot since no sound was consumed
          threadEntry.semEmptySlotsRendered->post();  // Give back the unused place
          if (threadEntry.score->isDoneGettingSoundObjects())   // If the main thread is done adding sounds, return
            return;
      }
  }// end of main while loop

}


void composite(Score* _score){
  _score->compositeRenderedSounds();
}

//----------------------------------------------------------------------------//
Score::Score(int _numThreads, int _numChannels, int _samplingRate )
    : cmm_(NONE),
    soundsRendered(0),
    soundObjectsCreated(0),
    doneGettingSoundObjects(false),
    workerThreadsAllJoined(false),
    projectThreads_(_numThreads),
    semEmptySlotsSounds(MAX_SOUND_OBJECTS),
    semFullSlotsSounds(0),
    semEmptySlotsRendered(render_memory::places(_numThreads)),
    semFullSlotsRendered(0),
    numChannels(_numChannels),
    samplingRate(_samplingRate)
{
  // Configure amplitude tracking before any track is allocated, based on the
  // initial clipping mode (callers may override later via
  // setClippingManagementMode, before sounds are added/rendered).
  Track::setAmplitudeTracking(modeNeedsAmplitude(cmm_));

  scoreEndTime = 1; //start with a small number
  scoreMultiTrackLength = scoreEndTime;
  m_sample_count_type newNumSamples =
        (m_sample_count_type) (scoreMultiTrackLength * float(samplingRate));
  scoreMultiTrack = new MultiTrack
        (numChannels,newNumSamples,samplingRate);


  reverbObj = NULL;
  numThreads = _numThreads;
#ifdef LASS_HAVE_CUDA
  // A thread whose sound is on the GPU sleeps until it is done. With as many
  // extra threads the CPU prepares other sounds meanwhile, and the GPU gets
  // more of them at a time. They stop at once without a GPU; none for one
  // thread, which stays one. The sound doesn't depend on the thread count.
  // -- Tony Chai, 2026
  numThreads = render_memory::threadsRunning(_numThreads, true);
#endif
  memoryAvailable_ = render_memory::bytesAvailable();

  //create threads for sound rendering
  threads = new std::thread[numThreads];

  for (int i = 0; i < numThreads; i ++){
    ThreadEntry* threadEntry = new ThreadEntry;
    threadEntry->score = this;
    threadEntry->threadID = i;
    threadEntry->gpuOnly = i >= _numThreads;
    threadEntry->sounds = &sounds;
    threadEntry->numChannels = _numChannels;
    threadEntry->samplingRate = _samplingRate;
    threadEntry->mutexSoundVector=&mutexSoundVector;
    threadEntry->soundsRendered = &soundsRendered;
    threadEntry->soundObjectsCreated = &soundObjectsCreated;
    threadEntry->scoreMultiTrack =&scoreMultiTrack;
    threadEntry->semEmptySlotsSounds = &semEmptySlotsSounds;
    threadEntry->semFullSlotsSounds = &semFullSlotsSounds;
    threadEntry->semEmptySlotsRendered = &semEmptySlotsRendered;
    threadEntry->semFullSlotsRendered = &semFullSlotsRendered;
    threads[i] = std::thread(render, threadEntry);
  }

   //start the compositeThread
   compositeThread = std::thread(composite, this);

}


void Score::addPlacesForGpuThreads(){
  if (gpuThreadsRunning_.exchange(true))
    return;
  const int before = render_memory::places(projectThreads_);
  const int now = render_memory::places(render_memory::threadsRunning(projectThreads_, true));
  for (int i = before; i < now; i++)
    semEmptySlotsRendered.post();
}


void Score::addRenderedSound(int _soundNumber, m_time_type _startTime,
                             MultiTrack* _renderedSound){
  // The worker reserved this sound's place before rendering it (see render()),
  // so at most render_memory::places() rendered sounds wait to be mixed, and
  // worker threads don't rush ahead of the mixing.
    {
      std::lock_guard<std::mutex> lock(mutexVectorRenderedSound);
      renderedSounds.push_back(RenderedSound{_soundNumber, _startTime, _renderedSound});
    }

    semFullSlotsRendered.post();  // Signal that there is a full slot in renderedSounds vector

}


void Score::compositeRenderedSounds(){
  // Bug fix: each rendered sound was mixed in as soon as it was ready, newest
  // first, so the mixing order depended on thread timing. Floating-point sums
  // depend on their order, so the same project and seed could give a sound
  // file with a few samples one step different. Sounds are now mixed strictly
  // in the order the score got them: one that finishes early waits here until
  // every sound before it has been mixed. -- Tony Chai, 2026
  std::map<int, RenderedSound> waitingForTurn;
  int nextSoundNumber = 1;
  auto mix = [this](const RenderedSound& sound) {
    StageProfiler::Scope mixTime(StageProfiler::SCORE_MIX);
    // Bug fix: each sound was cut at the piece's length so far, as known when
    // it was mixed. Rounding can put a sound's last sample just past that, and
    // how far the length had grown depended on thread timing, so the same
    // piece could lose that sample with 8 threads and keep it with 32. Sounds
    // are now mixed whole; only the end of the piece is cut, once, in
    // joinThreadsAndMix. -- Tony Chai, 2026
    const m_sample_count_type soundEnd =
      m_sample_count_type(sound.startTime * float(samplingRate))
      + sound.track->get(0)->getWave().getSampleCount();
    checkScoreMultiTrackLength(soundEnd);
    scoreMultiTrack->composite(*sound.track, sound.startTime);
    delete sound.track;
    semEmptySlotsRendered.post();  // Its place can hold another rendered sound
  };

  while (true){
    semFullSlotsRendered.wait();

    mutexVectorRenderedSound.lock();

    if(renderedSounds.size()){
      const RenderedSound ready = renderedSounds.back();
      renderedSounds.pop_back();
      mutexVectorRenderedSound.unlock();
      waitingForTurn.emplace(ready.number, ready);
      // Mix every sound whose turn has come.
      for (auto next = waitingForTurn.find(nextSoundNumber); next != waitingForTurn.end();
           next = waitingForTurn.find(nextSoundNumber)) {
        mix(next->second);
        waitingForTurn.erase(next);
        ++nextSoundNumber;
      }
    }
    else{
      mutexVectorRenderedSound.unlock();
      semFullSlotsRendered.post();
      if (workerThreadsAllJoined) {
        // Every sound has been rendered, so none should still be waiting;
        // if one is, mix it anyway (in order) rather than lose it.
        for (const auto& waiting : waitingForTurn)
          mix(waiting.second);
        return;
      }
    }

  }



}
//------------------------------------------------------------------------------
MultiTrack* Score::joinThreadsAndMix(){
  StageProfiler::Scope finishTime(StageProfiler::FINISH_RENDERING);
  //Join the threads
  for (int i = 0; i < numThreads; i ++){
    threads[i].join();
    cout<< "thread Joined: Thread #"<< i <<endl;
  }
  cout<<"=======================Threads all joined.==================="<<endl;
  delete [] threads;
  workerThreadsAllJoined = true;
  semFullSlotsRendered.post(); //unblock the composite thread for proper termination

  //join the composite thread
  compositeThread.join();
  finishTime.stop();

  // Cut the spare room off the end of the buffer (see
  // checkScoreMultiTrackLength), before the score's reverb and clipping
  // management read its length.
  const m_sample_count_type pieceSamples = scoreSampleCount();
  for (Track* track : *scoreMultiTrack) {
    track->getWave().truncate(pieceSamples);
    if (track->hasAmp()) track->getAmp().truncate(pieceSamples);
  }

  // do the reverb
  if(reverbObj != NULL)
  {
    cout << "Applying reverb to the score..." << endl;
    StageProfiler::Scope reverbTime(StageProfiler::SCORE_REVERB);
    MultiTrack *tmp = & reverbObj->do_reverb_MultiTrack(*scoreMultiTrack);
    delete scoreMultiTrack;
    scoreMultiTrack = tmp;
  }

  // perform Clipping management on the composite:
  cout << "Managing Clipping for the score..." << endl;
  {
    StageProfiler::Scope clippingTime(StageProfiler::CLIPPING);
    manageClipping(scoreMultiTrack, cmm_);
  }
  // return the composite:
  return scoreMultiTrack;
}


//----------------------------------------------------------------------------//

void Score::checkScoreMultiTrackLength(m_sample_count_type soundEnd){
  // Grows the mixed score when a sound ends after its current end.
  const m_time_type endTime = scoreEndTime.load();

  // Bug fix: every time the piece got longer, a new buffer exactly as long
  // as the piece was made and the whole piece copied into it. A piece of many
  // short sounds got longer with almost every sound: 1000 sounds over 81 s
  // made 460 buffers and copied the piece 460 times, and on macOS the freed
  // buffers piled up (each new one is a little bigger, so none could be
  // reused): 903 MB for a 29 MB piece. The buffer now grows by at least half
  // its size, so it is remade a few dozen times at most, and is cut to the
  // piece's length at the end (joinThreadsAndMix). The mixed audio is the
  // same. -- Tony Chai, 2026
  if ( endTime > scoreMultiTrackLength )
      scoreMultiTrackLength = endTime;
  const m_sample_count_type needed = std::max(scoreSampleCount(), soundEnd);
  const m_sample_count_type capacity =
    scoreMultiTrack->get(0)->getWave().getSampleCount();
  if (needed > capacity) {
      const m_sample_count_type newNumSamples =
        std::max(needed, capacity + capacity / 2);
      MultiTrack* newScoreMultiTrack = new MultiTrack
        (numChannels,newNumSamples,samplingRate);

      newScoreMultiTrack->composite(*scoreMultiTrack, 0);
      delete scoreMultiTrack;
      scoreMultiTrack = newScoreMultiTrack;

      cout<<"Get a longer score with length = " << endTime << " seconds."<<endl;
  }
}

//----------------------------------------------------------------------------//
m_sample_count_type Score::scoreSampleCount() const
{
  return (m_sample_count_type) (scoreMultiTrackLength * float(samplingRate));
}


//----------------------------------------------------------------------------//

// Only the amplitude-based clipping modes inspect the per-track amp buffer.
// For every other mode the amp buffer is dead weight, so we can avoid
// allocating it (roughly halving rendering memory) by disabling amplitude
// tracking before any track is created.
static bool modeNeedsAmplitude(Score::ClippingManagementMode mode)
{
    return mode == Score::SCALE
        || mode == Score::CHANNEL_SCALE
        || mode == Score::ANTICLIP;
}

void Score::setClippingManagementMode(ClippingManagementMode mode)
{
    cout << "Score::setClippingManagementMode - " << mode << endl;
    cmm_ = mode;
    // Bug fix: the constructor makes the first (empty) score buffer under the
    // default mode, without an amplitude track. Choosing SCALE, CHANNEL_SCALE
    // or ANTICLIP afterwards only affected tracks made later, so a piece that
    // never outgrew that buffer (1 second or less) crashed when clipping was
    // managed. If the setting changes, the buffer is now made again, before
    // any sound is mixed into it. -- Tony Chai, 2026
    const bool needsAmplitude = modeNeedsAmplitude(mode);
    const bool changed = needsAmplitude != Track::amplitudeTrackingEnabled();
    Track::setAmplitudeTracking(needsAmplitude);
    if (changed && scoreMultiTrack != NULL) {
      MultiTrack* remade = new MultiTrack(numChannels, scoreMultiTrack->get(0)->getWave().getSampleCount(),
                                          samplingRate);
      remade->composite(*scoreMultiTrack, 0);
      delete scoreMultiTrack;
      scoreMultiTrack = remade;
    }
}

//----------------------------------------------------------------------------//

Score::ClippingManagementMode Score::getClippingManagementMode()
{
    cout << "Score::ClippingManagementMode - cmm_ " << cmm_ << endl;
    return cmm_;
}


//----------------------------------------------------------------------------//

void Score::manageClipping(MultiTrack* mt, ClippingManagementMode mode)
{
    cout << "Score::manageClipping - mode - " << mode << endl;
    switch (mode)
    {
        case NONE:		break;
        case CLIP: 		clip(mt); break;
        case SCALE : 		scale(mt); break;
        case CHANNEL_SCALE : 	channelScale(mt); break;
        case ANTICLIP :		anticlip(mt); break;
        case CHANNEL_ANTICLIP :	channelAnticlip(mt); break;
        default : 		break;
    }
}

//----------------------------------------------------------------------------//
void Score::use_reverb(Reverb *newReverbObj)
{
	reverbObj = newReverbObj;
}

//----------------------------------------------------------------------------//
// 	PRIVATE FUNCTIONS:
//----------------------------------------------------------------------------//


//----------------------------------------------------------------------------//
void Score::clip(MultiTrack* mt)
{
    cout << "Performing CLIP" << endl;

    // for each track
    for (int t=0; t<mt->size(); t++)
    {
        SoundSample& wave = mt->get(t)->getWave();

        // for each sample (only the wave is written to file; the amp buffer is
        // not clamped here because it is never read back out)
        m_sample_count_type numSamples = wave.getSampleCount();
        for (m_sample_count_type s=0; s<numSamples; s++)
        {
            if (wave[s] >  1.0) wave[s] =  1.0;
            if (wave[s] < -1.0) wave[s] = -1.0;
        }

    }
}


//----------------------------------------------------------------------------//

void Score::scale(MultiTrack* mt)
{
    cout << "Performing SCALE" << endl;

    // -----
    // first, find the maximum amplitude:

    m_sample_type maxAmp = 0;
    // for each track
    for (int t=0; t<mt->size(); t++)
    {
        SoundSample& amp = mt->get(t)->getAmp();
        // for each sample
        m_sample_count_type numSamples = amp.getSampleCount();
        for (m_sample_count_type s=0; s<numSamples; s++)
        {
            if (amp[s] > maxAmp) maxAmp = amp[s];
        }
    }

    // -----
    // create a scaling factor:
    m_sample_type scalingFactor = static_cast<m_sample_type>(1.0 / maxAmp);

    // -----
    // scale every value by this factor

    // for each track
    for (int t=0; t<mt->size(); t++)
    {
        SoundSample& wave = mt->get(t)->getWave();
        SoundSample& amp = mt->get(t)->getAmp();

        // for each sample
        m_sample_count_type numSamples = wave.getSampleCount();
        for (m_sample_count_type s=0; s<numSamples; s++)
        {
            wave[s] *= scalingFactor;
            amp[s] *= scalingFactor;
        }
    }
}


//----------------------------------------------------------------------------//

void Score::channelScale(MultiTrack* mt)
{
    cout << "Performing CHANNEL_SCALE" << endl;

    // -----
    // for each track
    for (int t=0; t<mt->size(); t++)
    {
        // -----
        // find the maximum amplitude:
        SoundSample& wave = mt->get(t)->getWave();
        SoundSample& amp = mt->get(t)->getAmp();

        m_sample_type maxAmp = 0;

        // for each sample
        m_sample_count_type numSamples = wave.getSampleCount();
        for (m_sample_count_type s=0; s<numSamples; s++)
        {
            if (amp[s] > maxAmp) maxAmp = amp[s];
        }

        // -----
        // create a scaling factor:
        m_sample_type scalingFactor = static_cast<m_sample_type>(1.0 / maxAmp);

        // -----
        // scale every value by this factor
        for (m_sample_count_type s=0; s<numSamples; s++)
        {
            wave[s] *= scalingFactor;
            amp[s] *= scalingFactor;
        }

    }
}


//----------------------------------------------------------------------------//

void Score::anticlip(MultiTrack* mt)
{
    cout << "Performing ANTICLIP" << endl;

    // this is a dificult one, because we need fast cros-track access.
    // make our own data-structure for this one.
    vector<SoundSample*> wave;
    vector<SoundSample*> amp;
    int numTracks = mt->size();
    for (int i=0; i<numTracks; i++)
    {
        wave.push_back(& mt->get(i)->getWave());
        amp.push_back(& mt->get(i)->getAmp());
    }

    // now, for each sample:
    m_sample_count_type numSamples = wave[0]->getSampleCount();
    for (m_sample_count_type s=0; s<numSamples; s++)
    {
        // find the total amplitude across all tracks.
        m_sample_type totalAmp = 0.0;
        for (int t=0; t<numTracks; t++)
        {
            totalAmp += (*amp[t])[s];
        }

        // scale if necessary
        if (totalAmp > 1.0)
        {
            m_sample_type scalingFactor = static_cast<m_sample_type>(1.0 / totalAmp);
            for (int t=0; t<numTracks; t++)
            {
                (*amp[t] )[s] *= scalingFactor;
                (*wave[t])[s] *= scalingFactor;
            }
        }
    }
}


//----------------------------------------------------------------------------//

m_sample_type todB(m_sample_type x)
{
  return (m_sample_type)(log10((double)x) * 20.0);
}


//----------------------------------------------------------------------------//

m_sample_type fromdB(m_sample_type x)
{
  return (m_sample_type)pow(10.0, ((double)x * 0.05));
}


//----------------------------------------------------------------------------//

m_sample_type compressSound(m_sample_type x, m_sample_type peak,
  m_sample_type dBCompressionPoint)
{
/*				sever commented out 6/11/16
  m_sample_type xdB = todB(x);
  m_sample_type cdB = dBCompressionPoint;
  m_sample_type pdB = todB(peak);
*/

  if(x < fromdB(dBCompressionPoint))
    return x;

      m_sample_type c = fromdB(dBCompressionPoint);
      x = 1 - (peak - x) * (1 - c) / (peak - c);	//sever 6/11/16
//    x = fromdB((pdB - xdB) * (pdB * xdB - cdB * cdB) / ((cdB - pdB) * (cdB - pdB)));		//Andrew Burnson
      return x;

//return fromdB((pdB - xdB) * (pdB * xdB - cdB * cdB) /
//  ((cdB - pdB) * (cdB - pdB)));
}


//----------------------------------------------------------------------------//

void Score::channelAnticlip(MultiTrack* mt)
{
    cout << "Performing CHANNEL_ANTICLIP" << endl;

    // for each track
    m_sample_type maxAmplitude = 0.0;
    int peakPlace = 0;
    for (int t=0; t<mt->size(); t++)
    {
	// cout << "Score::channelAnticlip - first time track=" << t << endl;
        SoundSample& wave = mt->get(t)->getWave();

        // for each sample (peak is measured from the wave; the amp buffer is
        // not consulted, so it is not allocated for this mode)
        m_sample_count_type numSamples = wave.getSampleCount();
        for (m_sample_count_type s=0; s<numSamples; s++)
        {
            m_sample_type cur = wave[s];
            if(cur < 0) cur = -cur;
            if(cur > maxAmplitude)
            {
              maxAmplitude = cur;
              peakPlace = s;
            }
        }
    }

    if(maxAmplitude <= 0.99)
    {
      cout << "Peak at " << maxAmplitude << endl;
      //cout << "Normalizing to achieve better signal-to-noise ratio.";
    }
    else if(maxAmplitude >= 0.99)
    {
      cout << "Warning: peak is " << todB(maxAmplitude) << " dB at " <<
        ((double)peakPlace / (double)mt->get(0)->getWave().getSamplingRate())
           << " seconds. Compressing [-6, " << todB(maxAmplitude)
           << ") to [-6, 0) dB" << endl;
     maxAmplitude = static_cast<m_sample_type>(maxAmplitude / 0.99); //Never actually allow it to hit 0dB.

      //m_sample_type normalizeValue = maxAmplitude;
      for (int t=0; t<mt->size(); t++)
      {
          SoundSample& wave = mt->get(t)->getWave();

          // for each sample
          m_sample_count_type numSamples = wave.getSampleCount();
          for (m_sample_count_type s=0; s<numSamples; s++)
          {
 	    if (wave[s] < 0) {
	      wave[s] *= -1;
              wave[s] = compressSound(wave[s], maxAmplitude, -6.0);
	      wave[s] *= -1;
            } else {
              wave[s] = compressSound(wave[s], maxAmplitude, -6.0);
	    }

/*
             cout << "Score::channelAnticlip - wave[" << s << "]= "
	      << wave[s] << endl;
`
              if(s == 0)
          cout << "Score::channelAnticlip Test - showing compression curve used:"
               << endl;
              wave[s] = compressSound((float)s / (float)numSamples * 2.f, 2.f, -6.0);
*/
          }
      }
    }
}


//----------------------------------------------------------------------------//

MultiTrack* Score::doneAddingSounds(){

  {
    std::lock_guard<std::mutex> lock(mutexSoundVector);
    doneGettingSoundObjects= true;
    semFullSlotsSounds.post(); // unblock the worker threads for proper termination
  }

  return joinThreadsAndMix();

}

//----------------------------------------------------------------------------//
#endif //__SCORE_CPP
