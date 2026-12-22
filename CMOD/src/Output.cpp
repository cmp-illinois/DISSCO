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

#include "Output.h"
#include "CmodError.h"
#include "Note.h"
// #include "Note.cpp"

OutputNode* Output::top = nullptr;
ofstream* Output::particelFile = nullptr;
int Output::level = -1;
NotationScore Output::notation_score_;

OutputNode::OutputNode(string name) : nodeName(name) {
}

OutputNode::~OutputNode()
{
  for(int i = 0; i < (int)subNodes.size(); i++)
    delete subNodes[i];
  propertyNames.clear();
  propertyValues.clear();
  propertyUnits.clear();
  subNodes.clear();
}


//----------------------------------------------------------------------------//


//----------------------------------------------------------------------------//


//----------------------------------------------------------------------------//


//----------------------------------------------------------------------------//

void OutputNode::addProperty(string name, string value, string units)
{
  propertyNames.push_back(name);
  propertyValues.push_back(value);
  propertyUnits.push_back(units);
}



//----------------------------------------------------------------------------//

//----------------------------------------------------------------------------//


//----------------------------------------------------------------------------//


//----------------------------------------------------------------------------//

void Output::writeLineToParticel(string line) {
  if(!particelFile) return;
  *particelFile << line << endl;
  if (!*particelFile) {
    throw CmodError(CmodError::Kind::Output,
                    "Could not write the Particel report.",
                    "Particel output (.particel)",
                    "Check that the project folder is writable and the disk has free space.");
  }
}


//----------------------------------------------------------------------------//

string Output::getLevelIndentation(bool isProperty, bool isEndLevel) {
  string indentation;
  for(int i = 0; i < level; i++)
    if(isProperty || isEndLevel || i < level - 1)
      indentation = indentation + "| ";
    else
      indentation = indentation + "+-";
  return indentation;
}


//----------------------------------------------------------------------------//

string Output::getPropertyIndentation(void) {
  return getLevelIndentation(true, false) + ". ";
}


//----------------------------------------------------------------------------//

void Output::initialize(string particelFilename) {
  top = 0;
  particelFile = 0;
  level = -1;

  if(particelFilename != "") {
    particelFile = new ofstream();
    particelFile->open(particelFilename.c_str());
    if (!*particelFile) {
      delete particelFile;
      particelFile = nullptr;
      throw CmodError(CmodError::Kind::Output,
                      "Could not create the Particel report.",
                      particelFilename,
                      "Check write permissions and make sure the output path is not a folder or a locked file.");
    }
  }
}


//----------------------------------------------------------------------------//

void Output::free(void)
{
  delete top;
  top = nullptr;
  bool reportFailed = false;
  if (particelFile) {
    particelFile->close();
    reportFailed = particelFile->fail();
  }
  delete particelFile;
  particelFile = nullptr;
  level = -1;
  if (reportFailed) {
    throw CmodError(CmodError::Kind::Output,
                    "Could not finish writing the Particel report.",
                    "Particel output (.particel)",
                    "Check write permissions and available disk space before running the project again.");
  }
}


//----------------------------------------------------------------------------//

OutputNode* Output::getCurrentLevelNode(void) {
  if(!top)
    return 0;

  OutputNode* currentNode = top;
  for(int i = 1; i <= level; i++)
    currentNode = currentNode->subNodes.back();
  return currentNode;
}


//----------------------------------------------------------------------------//

void Output::beginSubLevel(string name) {
  if(!top)
    top = new OutputNode(name);
  else
    getCurrentLevelNode()->subNodes.push_back(new OutputNode(name));
  level++;

  //Immediately write level to particel.
  writeLineToParticel(getLevelIndentation(false, false) +
    getCurrentLevelNode()->nodeName);
}


//----------------------------------------------------------------------------//

void Output::addProperty(string name, string value, string units) {
  // Note attributes are also needed for score rendering, so their setters call
  // this method even when the optional Particel report is disabled. In that
  // state there is intentionally no output tree and nothing to record.
  if(!particelFile)
    return;

  OutputNode* current = getCurrentLevelNode();
  if(!current)
    cerr << "Warning: Top level does not exist. Property can not be added."
      "  name=" << name << endl;
  else
    current->addProperty(name, value, units);

  //Immediately write property to particel.
  string stringToWrite = getPropertyIndentation() + name + ": " + value;
  if(units != "")
    stringToWrite = stringToWrite + " " + units;
  writeLineToParticel(stringToWrite);
}


//----------------------------------------------------------------------------//

void Output::endSubLevel(void) {
  //Before closing level immediately write to particel.
  writeLineToParticel(getLevelIndentation(false, true) + "End " +
    getCurrentLevelNode()->nodeName);
  level--;
}

//=================================================================
