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
//  random.h
//
//----------------------------------------------------------------------------//

#ifndef RANDOM_H
#define RANDOM_H

// CMOD includes
#include "Libraries.h"

#include "Define.h"

#include "../../LASS/src/RenderRandom.h"

//----------------------------------------------------------------------------//

/**
*  Random is a static class which encapsulates functions for random number
*  generation.
**/
class Random {
  public:
    /**
    *  Seeds the random number generator
    **/
    static void Seed(std::uint64_t n);
	
    /**
    *  Returns a random number in the range [0.0, 1.0)
    **/
    static double Rand();

    /**
    *  Returns a random number in the range [0.0, 1.0) with all the digits a
    *  double holds. In 3.0 Rand() has them too, so this is the same.
    **/
    static double RandPrecise();

    /**
    *  Returns a random number in the range [low, high]
    **/
    static double Rand(double low, double high);

    /**
    *  Returns a random integer in the range [low, high] based on
    *  a flat distribution.
    **/
    static int RandInt(int low, int high);

    /**
     * Returns a random integer in the range [low, high].
     * Each id has its own nonrepeating cycle. The cycle restarts when
     * all choices are used or that id's bounds change.
     * @param low Inclusive lower bound of the available integers
     * @param high Inclusive upper bound of the available integers
     * @param id - Distinguishes between unique calls of the randOrderInt function
     */
    static int RandOrderInt(int low, int high, int id);

    /**
    *  Returns an integer value in the range [0, size] given
    *  a list of probabilities representing the probability
    *  of the corresponding index being selected.
    **/
    static int ChooseFromProb(std::vector<double> probs);

    /**
    *  Finds a probability through a comparison of an average situation with
    *  a desired or "prefered" situation.  Borrowed from MP1, NT expression
    *  \param value The value being tested
    *  \param checkPoint The moment in time (x axis) of the testing.
    **/
    static double PreferedValueDistribution(double value, double checkPoint);

    static std::uint64_t GetSeed() { return seed; }

  private:
    static std::uint64_t seed;
    static RenderRandom generator;
    
    /**
     * Returns a vector containing ints [low, high]
     */
    static std::vector<int> InitializeChoices(int low, int high);
};

#endif // _RANDOM_H_
