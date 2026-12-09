/*
CMOD (composition module)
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
//   modifier.cpp
//
//----------------------------------------------------------------------------//

#include "Modifier.h"
#include "Random.h"

//----------------------------------------------------------------------------//

Modifier::Modifier() {
  type = "";
  applyHow = "";
  probEnv = NULL;
  checkPt = 0;
  partialNum = 0;
  partialResultString = "";
  spread = 0.0;
  direction = 0.0;
  velocity = 0.0;
}

//----------------------------------------------------------------------------//

Modifier::Modifier(string modType, Envelope* prob, string modApplyHow, int modPartialNum) {
  type = modType;
  probEnv = NULL;
  if (prob != NULL) {
      probEnv = new Envelope(*prob);
  }
  applyHow = modApplyHow;
  partialNum = modPartialNum;
  checkPt = 0;
  spread = 0.0;
  direction = 0.0;
  velocity = 0.0;
}

//----------------------------------------------------------------------------//

Modifier::Modifier(const Modifier& orig) {
  type = orig.type;
  applyHow = orig.applyHow;
  checkPt = orig.checkPt;
  partialNum = orig.partialNum;
  partialResultString = orig.partialResultString;
  spread = orig.spread;
  direction = orig.direction;
  velocity = orig.velocity;

  if (orig.probEnv != NULL) {
    probEnv = new Envelope(*orig.probEnv);
  } else {
    probEnv = NULL;
  }

  for (unsigned i = 0; i < orig.env_values.size(); i++) {
    if (orig.env_values[i] != NULL) {
      env_values.push_back(new Envelope(*orig.env_values[i]));
    } else {
      env_values.push_back(NULL);
    }
  }
}

//----------------------------------------------------------------------------//

Modifier& Modifier::operator=(const Modifier& rhs) {
  if (this == &rhs) {
    return *this;
  }
  type = rhs.type;
  applyHow = rhs.applyHow;
  checkPt = rhs.checkPt;
  partialNum = rhs.partialNum;
  partialResultString = rhs.partialResultString;
  spread = rhs.spread;
  direction = rhs.direction;
  velocity = rhs.velocity;

  delete probEnv;
  if (rhs.probEnv != NULL) {
    probEnv = new Envelope(*rhs.probEnv);
  } else {
    probEnv = NULL;
  }
  for (auto* env : env_values) {
    delete env;  
  }
  env_values.clear();
  for (unsigned i = 0; i < rhs.env_values.size(); i++) {
    if (rhs.env_values[i] != NULL) {
      env_values.push_back(new Envelope(*rhs.env_values[i]));
    } else {
      env_values.push_back(NULL);
    }
  }
  return *this;
}

//----------------------------------------------------------------------------//

Modifier::~Modifier() {
  if (probEnv != NULL) {
    delete probEnv;
  }

  for (unsigned i = 0; i < env_values.size(); i++) {
    delete env_values[i];
  }
}

//----------------------------------------------------------------------------//

void Modifier::addValueEnv( Envelope* env ) {
  if (env != NULL) {
    env_values.push_back( new Envelope(*env) );
  }
}

//----------------------------------------------------------------------------//

void Modifier::addSpread(double spread_){
  spread = spread_;
}

//----------------------------------------------------------------------------//

void Modifier::addDirection(double dir_){
  direction = dir_;
}

//----------------------------------------------------------------------------//

 void Modifier::addVelocity(double vel){
  velocity = vel;
 }

//----------------------------------------------------------------------------//

float Modifier::getProbability(double checkPoint) {
  if (!(checkPoint >= 0 && checkPoint <= 1)) { // the negated form also catches NaN
    cerr << "Modifier::getProbability -- Error: checkPt out of bounds;" << endl;
    cerr << "        checkPoint = " << checkPoint << endl;
    return -1;
  }
  if (probEnv == NULL) {
    cerr << "WARNING: Modifier " << type
         << " has no probability envelope and will be skipped." << endl;
    return 0;
  }
  checkPt = checkPoint;
  return probEnv->getValue(static_cast<m_value_type>(checkPoint), 1);
}

//----------------------------------------------------------------------------//

string Modifier::getModName() {
  return type;
}

//----------------------------------------------------------------------------//

int Modifier::getPartialNum() {
  return partialNum;
}

//----------------------------------------------------------------------------//

string Modifier::getPartialResultString() {
  return partialResultString;
}

//----------------------------------------------------------------------------//

bool Modifier::willOccur(double checkPoint) {
  bool result = false;
  double rand  = Random::Rand();

  if (rand > 0.0 && rand <= getProbability(checkPoint)) {
    result = true;
  }
  return result;
}

//----------------------------------------------------------------------------//

void Modifier::setCheckPoint(double checkPoint) {
  checkPt = checkPoint;
}

//----------------------------------------------------------------------------//

namespace {

// Bug fix: transients and noise follow the modifier's Apply setting (Prof.
// Tipei, 2026-12-01). Applied by SOUND, the sound's partials share their
// random numbers, so they get their transients together and the same noise
// (as a one-thread render did through v2.2.2); applied by PARTIAL, that
// partial gets numbers of its own. Since #244 every partial always had its
// own. -- Tony Chai, 2026
void shareRandomNumbers(Sound* snd, Partial::RandomEffect effect) {
  for (int i = 0; i < snd->size(); i++)
    snd->get(i).setOwnRandomNumbers(effect, false);
}

} // namespace

//----------------------------------------------------------------------------//

void Modifier::applyModifier(Sound* snd) {
  if (applyHow == "SOUND") {
    applyModSound(snd);
  } else if (applyHow == "PARTIAL") {
    applyModPartial(snd);
  }
}

//----------------------------------------------------------------------------//

void Modifier::applyModSound(Sound* snd) {
  if (type == "FREQUENCY" || type == "GLISSANDO" 
    || type == "BEND") {
    snd->setPartialParam(FREQ_ENV, *(env_values[0]));
  } else if (type == "TREMOLO") {
    snd->setPartialParam(TREMOLO_AMP, *(env_values[0]));
    snd->setPartialParam(TREMOLO_RATE, *(env_values[1]));
  } else if (type == "VIBRATO") {
    snd->setPartialParam(VIBRATO_AMP, *(env_values[0]));
    snd->setPartialParam(VIBRATO_RATE, *(env_values[1]));
  } else if (type == "PHASE_MOD") {
    if (env_values.size() < 2 || env_values[0] == NULL || env_values[1] == NULL) {
      cerr << "WARNING: PHASE_MOD requires magnitude and rate envelopes; modifier skipped."
           << endl;
      return;
    }
    snd->setPartialParam(PHASE_AMP_ENV, *(env_values[0]));
    snd->setPartialParam(PHASE_RATE_ENV, *(env_values[1]));
  } else if (type == "PHASE") {
    // Legacy single-envelope phase modifier: retain source compatibility,
    // but treat it as the fixed carrier offset rather than PM.
    snd->setPartialParam(CARRIER_PHASE, *(env_values[0]));
  } else if (type == "RING_MOD") {
    if (env_values.size() < 2 ||
        env_values[0] == NULL || env_values[1] == NULL) {
        cerr << "WARNING: RING_MOD requires magnitude and rate "
                "envelopes; modifier skipped."
             << endl;
        return;
    }
    snd->setPartialParam(RING_MOD_AMP, *(env_values[0]));
    snd->setPartialParam(RING_MOD_RATE, *(env_values[1]));
  } else if (type == "AMPTRANS") {
    snd->setPartialParam(AMPTRANS_AMP_ENV, *(env_values[0]));
    snd->setPartialParam(AMPTRANS_RATE_ENV, *(env_values[1]));
    snd->setPartialParam(AMPTRANS_WIDTH, *(env_values[2]));
    shareRandomNumbers(snd, Partial::RandomEffect::AmplitudeTransients);
  } else if (type == "FREQTRANS") {
    snd->setPartialParam(FREQTRANS_AMP_ENV, *(env_values[0]));
    snd->setPartialParam(FREQTRANS_RATE_ENV, *(env_values[1]));
    snd->setPartialParam(FREQTRANS_WIDTH, *(env_values[2]));
    shareRandomNumbers(snd, Partial::RandomEffect::FrequencyTransients);
  } else if (type == "WAVE_TYPE") {
    snd->setPartialParam(WAVE_TYPE, env_values[0]->getValue(static_cast<m_value_type>(checkPt), 1));
    shareRandomNumbers(snd, Partial::RandomEffect::Noise);
  } else if (type == "DETUNE"){
    snd->setDetune(direction, spread, velocity);
  }else {
    cerr << "ERROR: Modifier given an invalid type: " << type << endl;
    exit(1);
  }
}

//----------------------------------------------------------------------------//

void Modifier::applyModPartial(Sound* snd) {
  if (type == "FREQUENCY" || type == "GLISSANDO" || type == "BEND") {
//      || type == "DETUNE" || type == "BEND") {
    snd->get(partialNum).setParam(FREQ_ENV, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
  } else if (type == "DETUNE") {
    // DETUNE only applies to whole sounds (Prof. Tipei, 2026-12-01). Bottom
    // skips a DETUNE set to PARTIAL with a warning, so nothing is applied
    // here. -- Tony Chai, 2026
    return;
  } else if (type == "TREMOLO") {
    snd->get(partialNum).setParam(TREMOLO_AMP, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
    snd->get(partialNum).setParam(TREMOLO_RATE, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
  } else if (type == "VIBRATO") {
    snd->get(partialNum).setParam(VIBRATO_AMP, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
    snd->get(partialNum).setParam(VIBRATO_RATE, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
  } else if (type == "PHASE_MOD") {
    if (env_values.size() < 2 || env_values[0] == NULL || env_values[1] == NULL) {
      cerr << "WARNING: PHASE_MOD requires magnitude and rate envelopes; modifier skipped."
           << endl;
      return;
    }
    snd->get(partialNum).setParam(PHASE_AMP_ENV, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
    snd->get(partialNum).setParam(PHASE_RATE_ENV, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
  } else if (type == "PHASE") {
    snd->get(partialNum).setParam(CARRIER_PHASE, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
  } else if (type == "RING_MOD") {
    if (env_values.size() < 2 ||
        env_values[0] == NULL || env_values[1] == NULL) {
        cerr << "WARNING: RING_MOD requires magnitude and rate "
                "envelopes; modifier skipped."
             << endl;
        return;
    }

    snd->get(partialNum).setParam(RING_MOD_AMP, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
    snd->get(partialNum).setParam(RING_MOD_RATE, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
  } else if (type == "AMPTRANS") {
    snd->get(partialNum).setParam(AMPTRANS_AMP_ENV, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
    snd->get(partialNum).setParam(AMPTRANS_RATE_ENV, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
    snd->get(partialNum).setParam(AMPTRANS_WIDTH, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
    // Its own transients (see shareRandomNumbers). -- Tony Chai, 2026
    snd->get(partialNum).setOwnRandomNumbers(Partial::RandomEffect::AmplitudeTransients, true);
  } else if (type == "FREQTRANS") {
    snd->get(partialNum).setParam(FREQTRANS_AMP_ENV, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
    snd->get(partialNum).setParam(FREQTRANS_RATE_ENV, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
    snd->get(partialNum).setParam(FREQTRANS_WIDTH, *(env_values.front()));
    delete env_values.front();
    env_values.pop_front();
    // Its own transients (see shareRandomNumbers). -- Tony Chai, 2026
    snd->get(partialNum).setOwnRandomNumbers(Partial::RandomEffect::FrequencyTransients, true);
  } else if (type == "WAVE_TYPE") {
    snd->get(partialNum).setParam(WAVE_TYPE, env_values.front()->getValue(static_cast<m_value_type>(checkPt), 1));
    delete env_values.front();
    env_values.pop_front();
    // Its own noise (see shareRandomNumbers). -- Tony Chai, 2026
    snd->get(partialNum).setOwnRandomNumbers(Partial::RandomEffect::Noise, true);
  } else  {
    cerr << "ERROR: Modifier given an invalid type: " << type << endl;
    exit(1);
  }
}

//----------------------------------------------------------------------------//
