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

struct Mark {
    std::string_view name;
    Group group;
};

// In the manual's sections and order. The manual also lists marks DISSCO
// has never offered (thumb, haydnturn, the Henze fermatas and others).
inline constexpr std::array<Mark, 39> kMarks{{
    {"accent", Group::Articulation},
    {"espressivo", Group::Articulation},
    {"marcato", Group::Articulation},
    {"portato", Group::Articulation},
    {"staccatissimo", Group::Articulation},
    {"staccato", Group::Articulation},
    {"tenuto", Group::Articulation},

    {"prall", Group::Ornament},
    {"prallup", Group::Ornament},
    {"pralldown", Group::Ornament},
    {"upprall", Group::Ornament},
    {"downprall", Group::Ornament},
    {"prallprall", Group::Ornament},
    {"lineprall", Group::Ornament},
    {"prallmordent", Group::Ornament},
    {"mordent", Group::Ornament},
    {"upmordent", Group::Ornament},
    {"downmordent", Group::Ornament},
    {"trill", Group::Ornament},
    {"turn", Group::Ornament},
    {"reverseturn", Group::Ornament},

    {"shortfermata", Group::Fermata},
    {"fermata", Group::Fermata},
    {"longfermata", Group::Fermata},
    {"verylongfermata", Group::Fermata},

    {"upbow", Group::InstrumentSpecific},
    {"downbow", Group::InstrumentSpecific},
    {"flageolet", Group::InstrumentSpecific},
    {"open", Group::InstrumentSpecific},
    {"halfopen", Group::InstrumentSpecific},
    {"lheel", Group::InstrumentSpecific},
    {"rheel", Group::InstrumentSpecific},
    {"ltoe", Group::InstrumentSpecific},
    {"rtoe", Group::InstrumentSpecific},
    {"snappizzicato", Group::InstrumentSpecific},
    {"stopped", Group::InstrumentSpecific},

    {"segno", Group::RepeatSign},
    {"coda", Group::RepeatSign},
    {"varcoda", Group::RepeatSign},
}};

inline constexpr bool isPrintable(std::string_view name)
{
    for (const Mark& mark : kMarks) {
        if (mark.name == name)
            return true;
    }
    return false;
}

} // namespace dissco::notation_marks

#endif // DISSCO_NOTATION_MARKS_HPP
