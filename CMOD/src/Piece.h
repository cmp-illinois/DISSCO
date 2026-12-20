/*
CMOD (composition module)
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
// all codes with the comment "multistaffs" are added by xiaoyi han
//----------------------------------------------------------------------------//
//
//  Piece.h
//
//----------------------------------------------------------------------------//


#ifndef PIECE_H
#define PIECE_H
#include "CMOD.h"

#include "Libraries.h"
#include "Note.h"
#include <stdlib.h>
#include <stdio.h>

//----------------------------------------------------------------------------//

/**
 * @file Piece.h
 * @brief Top-level composition object and supporting filesystem helpers.
 *
 * A Piece is the result of parsing a complete `.dissco` project on disk. It
 * owns the global synthesis parameters (sample rate / size, channel count,
 * staff layout, score and synthesis toggles) and is the root from which
 * Event-tree expansion eventually produces output sound files and score
 * pages. PieceHelper exposes the side-band filesystem utilities the project
 * needs while a piece is being rendered (locating the project root,
 * provisioning sound/score directories, picking unique output filenames).
 */

/**
 * @brief Stateless filesystem helpers used while rendering a Piece.
 *
 * Each member is a static convenience that wraps a small bit of path or
 * directory bookkeeping — no shared state is held between calls.
 */
struct PieceHelper {

  ///Lists contents of directory.
  static int getDirectoryList(string dir, vector<string> &files);

  ///Ensures a path has a backslash on the end.
  static string getFixedPath(string path);

  ///Determines the name of the project in the given directory.
  static string getProjectName(string path);

  ///Converts a seed string into a seed number.
  static std::uint64_t getSeedNumber(string seed);

  ///Creates the sound files directory if it does not exist.
  static void createSoundFilesDirectory(string path);

  ///Creates the score files directory if it does not exist.
  static void createScoreFilesDirectory(string path);

  ///Checks to see if a file exists.
  static bool doesFileExist(string path, string filename);

  ///Gets the next available sound file.
  static string getNextSoundFile(string path, string projectName);
};

//----------------------------------------------------------------------------//
class Utilities;

/**
 * @brief Root model of a DISSCO composition.
 *
 * A Piece is constructed from a working directory plus a project title and
 * pulls all global settings out of the project file: sample rate, sample
 * size, channel count, sound-synthesis vs. score-only mode, grand-staff and
 * multi-staff layout, thread count, etc. From there the Event tree is
 * expanded into Notes and Sounds; sound files are emitted into the
 * directory hierarchy that PieceHelper provisions.
 *
 * The experimental aesthetic / entropy / genetic methods below are
 * research-grade and operate directly on the XML DOM rather than on the
 * fully-parsed event tree.
 */
class Piece {

  public:


  /**
  * Constructor
  **/
  Piece(string _workingPath, string _projectTitle);

  /**
  * When the piece started computing: after the seed and run-count prompts
  * were answered, so the reported computation time leaves out the wait.
  **/
  time_t computationStart() const { return computationStart_; }

  /**
  * Destructor
  **/
  ~Piece();

  /**
  * Prints information about the piece.
  **/
  void Print();

  ///Gets the next available sound file.
  string getNextSoundFile();

  //Modifies the Piece by writing to the DOMDocument. Returns vector of its children.
  // Experimental
  vector<pugi::xml_node> modifyPiece(pugi::xml_node eventElement);

  //Identifies function and modifies their numbers. Experimental
  void functionModifier(pugi::xml_node functionElement, int maxValue);

  //Calculates Aesthetic value for every event. Returns vector of events children.
  //Experimental
  vector<pugi::xml_node> calculateAesthetic(pugi::xml_node eventElement);

  //Calculates Shannon Entropy ratio based on sampled values
  double calculateEntropyRatio(vector<double> sampleData, string partitionMethod,
                                double min, double max);

  // Genetic Evolution Algorithm.
  void geneticOptimization(string fitnessFunction, double optimum);

  // Crossover and Mutation Function
  void crossoverMutation(pugi::xml_node parent1, pugi::xml_node parent2, pugi::xml_node child,
                         double mutationProb);

  // Experiment 2: Calculate M val for an event
  vector<pugi::xml_node> calcEventM(pugi::xml_node eventElement);

  // Exp 2: List

  private:
  time_t computationStart_ = 0;

  string path;
  string projectName;
  string title;
  string fileFlags;
  string fileList;
  string pieceStartTime;
  string pieceDuration;

  Utilities* utilities;

  bool soundSynthesis;
  bool scorePrinting;
  bool grandStaff;
  int numberOfStaff;
  int numChannels;
  int sampleRate;
  int sampleSize;
  int numThreads;

};

//----------------------------------------------------------------------------//
#endif
