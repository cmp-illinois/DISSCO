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
//   Note.cpp
//
//----------------------------------------------------------------------------//

#include "Note.h"
#include "CmodError.h"
#include "NotationMarks.hpp"
#include "Event.h"
#include "Output.h"
#include "Rational.h"
#include "tables.h"
#include <string>
#include <iostream>
#include <fstream>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <cmath>

using namespace std;

//----------------------------------------------------------------------------//

Note::Note(TimeSpan ts, const Event* root_exact_ancestor)
    : ts(ts),
      rootExactAncestor(root_exact_ancestor),
      pitchNum(0),
      octaveNum(0),
      octavePitch(0),
      loudnessNum(0),
      start_t(0),
      end_t(0),
      tuplet(0),
      staffNum(0),
      type(NoteType::kUnknown),
      first_notation_fragment(true),
      last_pitch_pos(0),
      last_pitch_is_first(false) {
}

//----------------------------------------------------------------------------//

Note::Note()
    : rootExactAncestor(nullptr),
      pitchNum(0),
      octaveNum(0),
      octavePitch(0),
      loudnessNum(0),
      start_t(0),
      end_t(0),
      tuplet(0),
      staffNum(0),
      type(NoteType::kUnknown),
      first_notation_fragment(true),
      last_pitch_pos(0),
      last_pitch_is_first(false) {
}

//----------------------------------------------------------------------------//

Note::Note(const Note& other) = default;

//----------------------------------------------------------------------------//

bool Note::operator < (const Note& rhs) {
  //Sort notes by their *global* start time.
  return (ts.start < rhs.ts.start);
}

//----------------------------------------------------------------------------//

void Note::setStartTime(int start_time) {
  start_t = start_time;
}

//----------------------------------------------------------------------------//

void Note::setEndTime(int end_time) {
  end_t = end_time;
}
//----------------------------------------------------------------------------//
void Note::initSplit(){
  for (ChordTone& tone : chord_tones) {
    tone.tied = false;
  }
}
//----------------------------------------------------------------------------//

void Note::setPitchWellTempered(int absPitchNum) {
  // store the pitchNum in Note
  setPitchNum(absPitchNum);
  pitchNum = absPitchNum;
  octaveNum = pitchNum / 12;

  octavePitch = pitchNum % 12;
  if (octavePitch < 0) {
    octavePitch += 12;
    --octaveNum;
  }
  pitchName = pitchNames[octavePitch];

  string pitch = OutNames[octavePitch];
  string sign = octaveNum < 3 ? string(3 - octaveNum, ',')
                             : string(octaveNum - 3, '\'');
  chord_tones.clear();
  chord_tones.push_back({pitch + sign, absPitchNum, modifiers, INT_MIN, false});
  rebuildPitchOutput();

  
  Output::addProperty("Pitch Number", pitchNum, "semitones");
  Output::addProperty("Pitch Name", pitchName);
  Output::addProperty("Octave Number", octaveNum);
  Output::addProperty("Pitch In Octave", octavePitch);
}

//----------------------------------------------------------------------------//

int Note::HertzToPitch(float freqHz) {

  if ( freqHz >= CEILING || freqHz <= MINFREQ) {
    cerr << "Warning: Note Frequency is " << freqHz << " Hz, outside the nominal "
         << MINFREQ << " to " << CEILING << " Hz range; using the nearest tempered pitch. "
         << "Suggestion: Check the Bottom event's Frequency setting if this pitch is not intended." << endl;
  }

  const int nearestPitch = static_cast<int>(rint(12 * log2(freqHz / C0)));
  setPitchNum(nearestPitch);

  return nearestPitch;
}

//----------------------------------------------------------------------------//

void Note::setLoudnessMark(int dynamicNum, vector<string> dynamicNames) {
  loudnessNum = dynamicNum;
  loudnessMark = dynamicNames[loudnessNum];  // int dur[10] = {2, 4, 6, 8, 10, 16, 18, 32, 64, 80};
  // int note = 23;
  // int unit_note = 8;
  // string pitch = "c";
  // string output = "";
  // while(note > 0){
  //   int power = check_pow(unit_note);
  //   while(power >= 0){
  //     int beats = po(2, power);
  //     if(note >= beats){
  //       output += pitch + Output::int_to_str(unit_note/beats);
  //       note -= beats;
  //       if(note >= beats/2){
  //         output += ".";
  //         note -= beats/2;
  //       }
  //       output += " ";
  //       break;
  //     }
  //     power--;
  //   }
  // }
  // cout << output << endl;
  // return 0;
  Output::addProperty("Dynamic", loudnessMark);
  Output::addProperty("Dynamic Level", loudnessNum);
}

//----------------------------------------------------------------------------//

void Note::setLoudnessSones(float sones) {
  loudnessNum = -1;
  // cout << " sones: " << sones << endl;
  if(!std::isfinite(sones) || sones < 0 || sones > 256) {
    throw CmodError(CmodError::Kind::Project,
                    "Note loudness is " + to_string(sones) + " sones, outside the supported range.",
                    "Note loudness (sones)",
                    "Set Loudness to a finite value from 0 to 256 sones for note events.");
  } else if(sones <= 4) {
    loudnessMark = "ppp";
  } else if(sones <= 8) {
    loudnessMark = "pp";
  } else if(sones <= 16) {
    loudnessMark = "p";
  } else if(sones <= 32) {
    loudnessMark = "mp";
  } else if(sones <= 45) {
    loudnessMark = "mf";
  } else if(sones <= 64) {
    loudnessMark = "f";
  } else if(sones <= 128) {
    loudnessMark = "ff";
  } else if (sones <= 256) {
    loudnessMark = "fff";
  }

  // for particel
  Output::addProperty("Loudness", loudnessMark);
  loudness_out = char(92) + loudnessMark;

}


//----------------------------------------------------------------------------//

//----------------------------------------------------------------------------//

string Note::markNames() const {
  string names;
  for (const ScoreMark& mark : modifiers) {
    names += (names.empty() ? "" : ", ") + mark.name;
  }
  return names.empty() ? "none" : names;
}

//----------------------------------------------------------------------------//

void Note::setModifiers(const vector<string>& checked, const vector<ScoreMark>& drawn) {
  modifiers.clear();
  for (const string& name : checked) {
    if (dissco::notation_marks::isPrintable(name)) {
      const bool listed = std::any_of(
          modifiers.begin(), modifiers.end(),
          [&name](const ScoreMark& mark) { return mark.name == name; });
      if (!listed)
        modifiers.push_back({name, kChecked});
      continue;
    }
    // "null" was a LASSIE checkbox meaning "no mark". Anything else (+8va,
    // -8va, a misspelled name) would silently vanish from the score, so say
    // so once per name.
    static set<string> reported;
    if (name != "null" && reported.insert(name).second) {
      cerr << "Warning: the score mark \"" << name << "\" is not one DISSCO "
           << "can print, so it was left out of the score." << endl;
    }
  }

  // Drawn marks never contradict each other (Bottom::initializeNotationMarks)
  const size_t checked_count = modifiers.size();
  for (const ScoreMark& mark : drawn) {
    const bool left_out = std::any_of(
        modifiers.begin(), modifiers.begin() + checked_count,
        [&mark](const ScoreMark& checked_mark) {
          return checked_mark.name == mark.name ||
                 dissco::notation_marks::conflict(checked_mark.name, mark.name);
        });
    if (!left_out)
      modifiers.push_back(mark);
  }

  if (chord_tones.size() == 1) {
    chord_tones.front().modifiers = modifiers;
  }
}
//----------------------------------------------------------------------------//

void Note::prepareForInsertion() {
  for (ChordTone& tone : chord_tones) {
    if (tone.attack_edu == INT_MIN) {
      tone.attack_edu = start_t;
    }
  }
  rebuildPitchOutput();
}

void Note::mergePitches(const Note& other, bool prepend_other, bool other_continues) {
  const size_t first_merged = prepend_other ? 0 : chord_tones.size();
  if (prepend_other) {
    chord_tones.insert(
        chord_tones.begin(), other.chord_tones.begin(), other.chord_tones.end());
  } else {
    chord_tones.insert(
        chord_tones.end(), other.chord_tones.begin(), other.chord_tones.end());
  }
  if (other_continues) {
    // The other note sounds on past this one, so its pitches are tied
    for (size_t tone_idx = first_merged;
         tone_idx < first_merged + other.chord_tones.size();
         ++tone_idx) {
      chord_tones[tone_idx].tied = true;
    }
  }
  rebuildPitchOutput();
}

void Note::tieAllPitches() {
  for (ChordTone& tone : chord_tones) {
    tone.tied = true;
  }
}

void Note::beginNotation() {
  first_notation_fragment = true;
}

void Note::writeNextPitch() {
  last_pitch_pos = type_out.size();
  last_pitch_is_first = first_notation_fragment;
  type_out += renderPitch(last_pitch_is_first, false);
  first_notation_fragment = false;
}

void Note::writeEnd() {
  if (chord_tones.empty()) {
    return; // a rest
  }

  const bool all_tied = std::all_of(
      chord_tones.begin(), chord_tones.end(),
      [](const ChordTone& tone) { return tone.tied; });
  if (all_tied) {
    type_out += "~ "; // every pitch sounds on: tie the whole chord
    return;
  }

  // Some pitches end here: write the value again as the last one, with their
  // marks. If others sound on, each of those is tied inside the chord, so the
  // ones that end can be attacked again
  const size_t written_length = renderPitch(last_pitch_is_first, false).size();
  type_out.replace(last_pitch_pos, written_length,
                   renderPitch(last_pitch_is_first, true));
}

bool Note::markIsOnValue(const ChordTone& tone, const ScoreMark& mark,
                         bool first_value, bool last_value) const {
  return dissco::notation_marks::belongsToNoteEnd(mark.name)
             ? last_value && !tone.tied
             : first_value && tone.attack_edu == start_t;
}

vector<string> Note::marksOnValue(bool first_value, bool last_value) const {
  vector<ScoreMark> candidates;
  for (const ChordTone& tone : chord_tones) {
    for (const ScoreMark& mark : tone.modifiers) {
      if (markIsOnValue(tone, mark, first_value, last_value)) {
        candidates.push_back(mark);
      }
    }
  }
  // Checked marks first, then the drawn ones from the top of the list down
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const ScoreMark& a, const ScoreMark& b) { return a.row < b.row; });

  vector<string> marks;
  for (const ScoreMark& mark : candidates) {
    const bool left_out = std::any_of(
        marks.begin(), marks.end(), [&mark](const string& other) {
          return other == mark.name ||
                 (mark.row != kChecked && dissco::notation_marks::conflict(other, mark.name));
        });
    if (!left_out) {
      marks.push_back(mark.name);
    }
  }
  return marks;
}

string Note::renderPitch(bool first_value, bool last_value) const {
  if (chord_tones.empty()) {
    return pitch_out;
  }

  // Ties are written per pitch only when some pitches of the chord sound on
  // (writeEnd). Each is given a direction so it is drawn at its own note:
  // down for a pitch below the chord's middle, up otherwise
  int lowest = chord_tones.front().pitch_num;
  int highest = lowest;
  for (const ChordTone& tone : chord_tones) {
    if (tone.pitch_num < lowest) {
      lowest = tone.pitch_num;
    }
    if (tone.pitch_num > highest) {
      highest = tone.pitch_num;
    }
  }

  // A mark that several pitches of the chord carry is written once, on the
  // first of them: LilyPond stacks a mark written on every pitch of a chord,
  // where the music has one mark for the chord
  vector<string> marks = marksOnValue(first_value, last_value);
  string output = "<";
  for (size_t tone_idx = 0; tone_idx < chord_tones.size(); ++tone_idx) {
    if (tone_idx > 0) {
      output += " ";
    }

    const ChordTone& tone = chord_tones[tone_idx];
    output += tone.pitch;
    for (vector<ScoreMark>::const_reverse_iterator mark = tone.modifiers.rbegin();
         mark != tone.modifiers.rend();
         ++mark) {
      const vector<string>::iterator unwritten =
          std::find(marks.begin(), marks.end(), mark->name);
      if (unwritten != marks.end() &&
          markIsOnValue(tone, *mark, first_value, last_value)) {
        marks.erase(unwritten);
        output += "\\" + mark->name;
      }
    }
    if (last_value && tone.tied) {
      output += (2 * tone.pitch_num < lowest + highest) ? "_~" : "^~";
    }
  }
  output += ">";
  return output;
}

void Note::rebuildPitchOutput() {
  if (!chord_tones.empty()) {
    pitch_out = renderPitch(false, false);
  }
}

void Note::adjustStartTime(int new_start_time) {
  for (ChordTone& tone : chord_tones) {
    if (tone.attack_edu == start_t) {
      tone.attack_edu = new_start_time;
    }
  }
  start_t = new_start_time;
}

void Note::shiftEDUs(int offset) {
  start_t += offset;
  end_t += offset;
  for (ChordTone& tone : chord_tones) {
    if (tone.attack_edu != INT_MIN) {
      tone.attack_edu += offset;
    }
  }
}

//----------------------------------------------------------------------------//

// multistaffs
void Note::setStaffNum(int noteStaff){
  // NotationScore::InsertNote moves an out-of-range staff number to the
  // nearest staff and warns about it
  staffNum = noteStaff;
}

int Note::getStaffNum(){
  return staffNum;
}

int Note::getPitchNum(){
  return pitchNum;
}

void Note::setPitchNum(int notePitchNum){
  pitchNum = notePitchNum;
}

bool Note::is_real_note(){
  if(type==NoteType::kNote){
      return true;
  }
  return false;
}

//----------------------------------------------------------------------------//

const string& Note::GetText() const {
  return type_out;
}

//----------------------------------------------------------------------------//

int Note::str_to_int(string s) {
  int temp = 0;
  for (unsigned i = 0; i < s.length(); ++i) {
    int x = int(s[i] - 48);
    temp = temp*10 + x;
  }
  return temp;
}

//----------------------------------------------------------------------------//

string Note::int_to_str(int n) {
  stringstream ss;
  ss << n;
  return ss.str();
}

