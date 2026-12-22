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
// all codes with the comment "multistaffs" are added by xiaoyi han
//----------------------------------------------------------------------------//
//
//  Note.h
//
//----------------------------------------------------------------------------//

#ifndef NOTE_H
#define NOTE_H

#include "Libraries.h"

#include "Rational.h"
#include "Tempo.h"
#include "TimeSpan.h"
#include "tables.h"

/**
 * @file Note.h
 * @brief Notated-score representation of a single musical event.
 *
 * A Note is the score-side counterpart to a Sound: where Sound carries the
 * data needed to synthesize audio for an event, Note carries the data
 * needed to render that same event on a traditional staff (pitch number /
 * name / octave, dynamic, tuplet bracketing, modifier list, etc.).
 * Sequences of Notes are gathered into a @ref Section for layout.
 */

/**
 * @brief Tag for what kind of token a Note represents in the score stream.
 */
struct NoteType {
  enum type {
    kNote,           ///< Pitched (or unpitched) musical note.
    kRest,           ///< Silence.
    kBarline,        ///< Barline marker.
    kTimeSignature,  ///< Time-signature change.
    kUnknown         ///< Sentinel for parser errors.
  };
};

/**
 * @brief A single notated event emitted by a Bottom event.
 *
 * Notes carry both the abstract musical data (pitch, octave, dynamic,
 * modifier list) and the bookkeeping needed by the score writer (tuplet
 * grouping, start / end EDU positions, the textual `pitch_out` /
 * `loudness_out` strings used in the output file).
 *
 * @ref Section is declared friend so it can rearrange Notes during layout
 * without exposing setters for every field.
 */
class Note {
  friend class Section;

  public:
    /**
     * A score mark on a note: a name from dissco::notation_marks::kMarks.
     * row is its row (from 0) in the Bottom's list of marks by chance, or
     * kChecked when the user checked it on the Note object.
     */
    struct ScoreMark {
      std::string name;
      int row;
    };
    static constexpr int kChecked = -1;

  private:
    /**
     * A pitch within a notated chord.
     *
     * Modifiers belong to the individual pitch event, not to the chord that
     * Section may create while laying out simultaneous or overlapping notes.
     * attack_edu records the event's original attack so tied continuation
     * segments do not repeat the modifiers of its start; those of its end
     * (staccato, fermata) are on its last value. tied is true when the pitch
     * sounds on into the next segment, so its last value here is tied: each
     * pitch keeps its own ties, as the pitches of a chord need not start or
     * end together. pitch_num (semitones, C0 = 0) places a tie written on
     * this pitch alone below or above the chord.
     */
    struct ChordTone {
      std::string pitch;
      int pitch_num;
      std::vector<ScoreMark> modifiers;
      int attack_edu;
      bool tied;
    };

    		//Rhythm//

    //The timespan of the note.
    TimeSpan ts;

    // The ancestor event that carries the reference tempo for this Note.
    const Event* rootExactAncestor;

    		//Pitch//

    //Absolute numeric value of the pitch
    int pitchNum;
    

    //The octave the pitch is in
    int octaveNum;

    //The number of the pitches within the octave
    int octavePitch;

    //The string name of this pitch
    std::string pitchName;

    //Dynamic number
    int loudnessNum;

    //Dynamic marking (i.e. "ff")
    std::string loudnessMark;

    // The score marks of this individual event.
    std::vector<ScoreMark> modifiers;

    // Individual pitch events retained when Section groups them as a chord.
    std::vector<ChordTone> chord_tones;
    
    /* variables for output notes */
    string pitch_out;
    string type_out;
    string loudness_out;

    int start_t;
    int end_t;

    int tuplet;
    string tuplet_name;

    //Absolute numeric value of the Staff
    int staffNum;

    NoteType::type type;

    bool first_notation_fragment;

    // Where the pitch (or chord) of the last value written to type_out
    // starts, and whether it is the note's first value
    size_t last_pitch_pos;
    bool last_pitch_is_first;

    void prepareForInsertion();
    void mergePitches(const Note& other, bool prepend_other = false,
                      bool other_continues = false);
    void tieAllPitches();
    void beginNotation();
    void writeNextPitch();
    // Completes the last value written: the ties of the pitches that sound
    // on, and the marks that belong to the end of those that do not
    void writeEnd();
    // The marks printed on one value: those of the pitches attacked on it if
    // it is the note's first value, those of the pitches ending on it if it
    // is the last. Each prints once per chord, and a drawn mark is left out
    // where it contradicts a checked one or one from a higher row
    std::vector<std::string> marksOnValue(bool first_value, bool last_value) const;
    bool markIsOnValue(const ChordTone& tone, const ScoreMark& mark,
                       bool first_value, bool last_value) const;
    std::string renderPitch(bool first_value, bool last_value) const;
    void rebuildPitchOutput();
    void adjustStartTime(int new_start_time);
    void shiftEDUs(int offset);

  public:
    /**
     *  Simple constructor
     **/
    Note();

    /**
     *  Constructor with timespan and root exact ancestor
     **/
    Note(TimeSpan ts, const Event* root_exact_ancestor);

    /**
     *  Copy constructor
     **/
    Note(const Note& other);

    /**
     *  Comparison operator (to sort in a list)
     *  \param rhs the object to compare to (right hand side)
     **/
    bool operator< (const Note& rhs);

//----------------------------------------------------------------------------//

    /**
     * Set the start time of this Note in EDUs.
    **/
    void setStartTime(int start_time);

    /**
     * Set the end time of this Note in EDUs.
    **/
    void setEndTime(int end_time);
    /**
     * Init the split of this Note: none of its pitches is tied past its end.
    **/
    void initSplit();

    /**
     *  Assigns the pitch of a note
     * pitchNames: The names of the pitches (C, C#, D, Eb, ...) starting w C0=0
     * octavePitch number of the octave
     *  \param pitchNum absolute pitch index in semitones, with C0 = 0
     **/
    void setPitchWellTempered(int pitchNum);

    /**
     *  Assigns the pitch of a note
     *  \param freqHz The frequency of the note in Hz
     *  \return int pitchNum, while float wellTemperedPitch could
     *    aaccommodate 1/4 tones.
     *
     *  \note: this assumes an equal tempered scale of 12 semitones
     **/
    int HertzToPitch(float freqHz);

    /**
     *  Assigns the loudness of a note
     *  \param dynamicNum The index into the noteDynamicMark array
     *  \param dynamicNames The names of the dynamics ( mf, f, ppp ...)
     *  \note: not in use; vector<string> dynamicNames not available yet
     **/
    void setLoudnessMark(int dynamicNum, std::vector<std::string> dynamicNames);

    /**
     *  Assigns the loudness of a note
     *  \param sones the loudness of the note in Sones (0-256)
     *  \note this translates sones into "ff", "mf" , "pp", etc.
     **/
    void setLoudnessSones(float sones);

    /**
     *  Sets the note's score marks (accent, staccato, trill, fermata, ...).
     *  A name listed twice prints once. Names that are not in
     *  dissco::notation_marks::kMarks are left out, with one warning per
     *  name. The checked marks all stay; a drawn mark that contradicts one
     *  of them is left out.
     *  \param checked LilyPond names of the marks checked on the Note object
     *  \param drawn the marks the Bottom drew by chance
     **/
    void setModifiers(const std::vector<std::string>& checked,
                      const std::vector<ScoreMark>& drawn);

    /** The note's score marks, e.g. "accent, staccato", or "none". */
    std::string markNames() const;
    /**
     * Set or get the staff number of this Note.
    **/
    void setStaffNum(int noteStaff);
    int getStaffNum();

    /**
     * Set or get the pitch number of this Note.
    **/
    void setPitchNum(int notePitchNum);
    int getPitchNum();

    /**
     * Judge if this note has pitch.
    **/
    bool is_real_note();

    /**
     * Get the text associated with this Note.
     * 
     * \return the text associated with this Note.
    **/
    const string& GetText() const;

    /**
     * Parse a string to an integer.
     * 
     * \param s The string to parse to an int
     * \return The parsed int
    **/
    static int str_to_int(string s);

    /**
     * Convert an integer to a string.
     * 
     * \param n The int to convert to a string
     * \return The string representation of the given int
    **/
    static string int_to_str(int n);

};

#endif /* NOTE_H */
