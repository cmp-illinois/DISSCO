#ifndef DISSCO_NOTATION_MARKS_HPP
#define DISSCO_NOTATION_MARKS_HPP

// The score marks a notation Bottom's notes can carry. This is the only list:
// CMOD prints these names as LilyPond articulations, and LASSIE builds its
// Note object checkboxes from it, so the two cannot disagree. It has no
// dependencies so that LASSIE can include it through DISSCO::NotationMarks.

#include <array>
#include <string_view>

namespace dissco::notation_marks {

// The sections of LilyPond's "List of articulations" (Notation Reference,
// https://lilypond.org/doc/v2.24/Documentation/notation/list-of-articulations)
// that have marks DISSCO prints. Its "Ancient scripts" section has none.
enum class Group {
    Articulation,
    Ornament,
    Fermata,
    InstrumentSpecific,
    RepeatSign,
};

// The section's heading in the manual, shown above its marks in LASSIE.
inline constexpr std::string_view heading(Group group)
{
    switch (group) {
    case Group::Articulation:
        return "Articulation scripts";
    case Group::Ornament:
        return "Ornament scripts";
    case Group::Fermata:
        return "Fermata scripts";
    case Group::InstrumentSpecific:
        return "Instrument-specific scripts";
    case Group::RepeatSign:
        return "Repeat sign scripts";
    }
    return {};
}

// Marks that contradict each other: a player can follow only one of them on
// a note. Marks of different kinds combine (accent with staccato).
enum class Exclusive {
    None,      // combines with every other mark
    Force,     // how hard the note is attacked
    Length,    // how long it is held; staccato with tenuto is one sign
    Ornament,
    Fermata,
    Bow,       // drawn up, drawn down or plucked
    Opening,   // open or stopped (brass, hi-hat)
    Pedal,     // which part of which foot plays it
};

struct Mark {
    std::string_view name;
    Group group;
    Exclusive exclusive;
};

// In the manual's sections and order. The manual also lists marks DISSCO
// has never offered (thumb, haydnturn, the Henze fermatas and others).
inline constexpr std::array<Mark, 39> kMarks{{
    {"accent", Group::Articulation, Exclusive::Force},
    {"espressivo", Group::Articulation, Exclusive::None},
    {"marcato", Group::Articulation, Exclusive::Force},
    {"portato", Group::Articulation, Exclusive::Length},
    {"staccatissimo", Group::Articulation, Exclusive::Length},
    {"staccato", Group::Articulation, Exclusive::Length},
    {"tenuto", Group::Articulation, Exclusive::Length},

    {"prall", Group::Ornament, Exclusive::Ornament},
    {"prallup", Group::Ornament, Exclusive::Ornament},
    {"pralldown", Group::Ornament, Exclusive::Ornament},
    {"upprall", Group::Ornament, Exclusive::Ornament},
    {"downprall", Group::Ornament, Exclusive::Ornament},
    {"prallprall", Group::Ornament, Exclusive::Ornament},
    {"lineprall", Group::Ornament, Exclusive::Ornament},
    {"prallmordent", Group::Ornament, Exclusive::Ornament},
    {"mordent", Group::Ornament, Exclusive::Ornament},
    {"upmordent", Group::Ornament, Exclusive::Ornament},
    {"downmordent", Group::Ornament, Exclusive::Ornament},
    {"trill", Group::Ornament, Exclusive::Ornament},
    {"turn", Group::Ornament, Exclusive::Ornament},
    {"reverseturn", Group::Ornament, Exclusive::Ornament},

    {"shortfermata", Group::Fermata, Exclusive::Fermata},
    {"fermata", Group::Fermata, Exclusive::Fermata},
    {"longfermata", Group::Fermata, Exclusive::Fermata},
    {"verylongfermata", Group::Fermata, Exclusive::Fermata},

    {"upbow", Group::InstrumentSpecific, Exclusive::Bow},
    {"downbow", Group::InstrumentSpecific, Exclusive::Bow},
    {"flageolet", Group::InstrumentSpecific, Exclusive::None},
    {"open", Group::InstrumentSpecific, Exclusive::Opening},
    {"halfopen", Group::InstrumentSpecific, Exclusive::Opening},
    {"lheel", Group::InstrumentSpecific, Exclusive::Pedal},
    {"rheel", Group::InstrumentSpecific, Exclusive::Pedal},
    {"ltoe", Group::InstrumentSpecific, Exclusive::Pedal},
    {"rtoe", Group::InstrumentSpecific, Exclusive::Pedal},
    {"snappizzicato", Group::InstrumentSpecific, Exclusive::Bow},
    {"stopped", Group::InstrumentSpecific, Exclusive::Opening},

    {"segno", Group::RepeatSign, Exclusive::None},
    {"coda", Group::RepeatSign, Exclusive::None},
    {"varcoda", Group::RepeatSign, Exclusive::None},
}};

inline constexpr bool isPrintable(std::string_view name)
{
    for (const Mark& mark : kMarks) {
        if (mark.name == name)
            return true;
    }
    return false;
}

inline constexpr Exclusive exclusiveKind(std::string_view name)
{
    for (const Mark& mark : kMarks) {
        if (mark.name == name)
            return mark.exclusive;
    }
    return Exclusive::None;
}

// Whether the two marks cannot be drawn for the same note.
inline constexpr bool conflict(std::string_view a, std::string_view b)
{
    const Exclusive kind = exclusiveKind(a);
    if (a == b || kind == Exclusive::None || kind != exclusiveKind(b))
        return false;
    return !((a == "staccato" && b == "tenuto")
             || (a == "tenuto" && b == "staccato"));
}

// Of a note written as several tied values, whether the last one carries the
// mark: it says how the note ends. The other marks say how it starts.
inline constexpr bool belongsToNoteEnd(std::string_view name)
{
    const Exclusive kind = exclusiveKind(name);
    return kind == Exclusive::Length || kind == Exclusive::Fermata;
}

} // namespace dissco::notation_marks

#endif // DISSCO_NOTATION_MARKS_HPP
