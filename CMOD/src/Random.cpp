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
//  random.cpp
//
//----------------------------------------------------------------------------//

#include "Random.h"
#include "CmodError.h"
#include <limits>

//----------------------------------------------------------------------------//

unsigned int Random::seed = 0;

//----------------------------------------------------------------------------//

void Random::Seed(unsigned int n) { // Allow seed to be changed multiple times for brewing piece

  seed = n;
  srand(n);
}

//----------------------------------------------------------------------------//

void Random::SeedBySystemTime() {

  if (seed == 0){
  // Get the current system time and seed it
  Seed(static_cast<unsigned int>(time(NULL)));
  }
}

//----------------------------------------------------------------------------//

double Random::Rand() {

  return (double)rand() / ((double)RAND_MAX + 1.0);
}

//----------------------------------------------------------------------------//

double Random::RandPrecise() {

  // Each rand() fills in the digits below the ones before it.
  const double steps = (double)RAND_MAX + 1.0;
  double value = 0.0;
  double step = 1.0;
  while (step > std::numeric_limits<double>::epsilon() / 2) {
    step /= steps;
    value += rand() * step;
  }
  return std::min(value, std::nextafter(1.0, 0.0)); // rounding can reach 1
}

//----------------------------------------------------------------------------//

double Random::Rand(double low, double high) {

  return Rand() * (high - low) + low;
}

//----------------------------------------------------------------------------//

double Random::Rand(double low, double high, Random::distribution_type
 distribution) {
  double randNum = Rand();

  switch (distribution) {
    case RAND_FLAT:
      return Rand(low, high);
      break;
    case RAND_TRIANGLE:
      return  (Rand(low, high) + Rand(low, high)) * 0.5 * (high - low) + low;
      break;
    case RAND_SIGN:

      if (randNum <= 0.5)
        return Rand(low, high);
      else
        return Rand(low, high)*-1.0;
    
      break;
    default:
      return 0.0;
  }
}

//----------------------------------------------------------------------------//

double Random::Rand(Random::distribution_type distribution) {

        return Rand(0.0,1.0,distribution);
}


//----------------------------------------------------------------------------//

int Random::RandInt(int lowNum, int highNum) {
  if (lowNum > highNum) {
    throw CmodError(CmodError::Kind::Project,
                    "RandomInt lower bound " + std::to_string(lowNum)
                        + " exceeds upper bound " + std::to_string(highNum) + ".",
                    "Function: RandomInt -> Low/High",
                    "Set the lower bound to a value less than or equal to the upper bound.");
  }
  const long long range = static_cast<long long>(highNum) - lowNum + 1;
  return static_cast<int>(lowNum + static_cast<long long>(range * Rand()));
}

//----------------------------------------------------------------------------//

int Random::RandOrderInt(int low, int high, int id) {
  if (low > high) {
    throw CmodError(CmodError::Kind::Project,
                    "RandomOrderInt lower bound " + std::to_string(low)
                        + " exceeds upper bound " + std::to_string(high) + ".",
                    "Function: RandomOrderInt -> Low/High",
                    "Set the lower bound to a value less than or equal to the upper bound.");
  }
  struct OrderChoices {
    int low = 0;
    int high = 0;
    vector<int> remaining;
  };
  static map<int, OrderChoices> choicesMap;
  OrderChoices& state = choicesMap[id];

  // A changed range starts a new cycle; unused values from the old range
  // must never leak into the new one (for example, into a Select index).
  if (state.remaining.empty() || state.low != low || state.high != high) {
    state.remaining = InitializeChoices(low, high);
    state.low = low;
    state.high = high;
  }

  vector<int>& choices = state.remaining;

  // Choose a random element from available choices
  int randIndex = RandInt(0, static_cast<int>(choices.size() - 1));
  int result = choices[randIndex];

  // Remove chosen element from choices
  choices.erase(choices.begin() + randIndex);

  return result;
}

//----------------------------------------------------------------------------//

float Random::ChooseFromList(float array[], int size) {

  return array[RandInt(0, size-1)];
}

//----------------------------------------------------------------------------//

double Random::ChooseFromList(double array[], int size) {

  return array[RandInt(0, size-1)];
}

//----------------------------------------------------------------------------//

int Random::ChooseFromList(int array[], int size) {

  return array[RandInt(0, size-1)];
}

//----------------------------------------------------------------------------//

int Random::ChooseFromProb(vector<double> probs) {
  double randomNumber = Rand();

  for (unsigned i = 0; i < probs.size(); i++) {
    if (randomNumber <= probs[i]) {
      return i;
    }
  }

  throw CmodError(CmodError::Kind::Internal,
                  "Generated probability table of " + std::to_string(probs.size())
                      + " entries cannot select random value " + std::to_string(randomNumber) + ".",
                  "Random selection -> cumulative probabilities",
                  "Report this problem with the project and seed to the DISSCO developers.");
}

//----------------------------------------------------------------------------//

void Random::AssignProb(list<double> &myProbList) {
  double len = static_cast<double>(myProbList.size());
  double prob = 0.0;

  list<double>::iterator iter = myProbList.begin();
  while (iter != myProbList.end()) {
    prob += (1 / len);
    *iter = prob;
    iter++;
  }
}

//----------------------------------------------------------------------------//

double Random::PreferedValueDistribution(double value, double checkPoint) {
  double probability;

  probability = exp(FIRST_CONST + SECOND_CONST * pow(2, (value - 0.5)) *
   pow(2, checkPoint));

  return probability;
}

//----------------------------------------------------------------------------//

vector<int> Random::InitializeChoices(int low, int high) {
  vector<int> choices;
  for (long long i = low; i <= high; i++) {
    choices.push_back(static_cast<int>(i));
  }
  return choices;
}
