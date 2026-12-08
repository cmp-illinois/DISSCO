#ifndef DISSCO_NOTATION_MARKS_HPP
#define DISSCO_NOTATION_MARKS_HPP

// The score marks a notation Bottom's notes can carry. This is the only list:
// CMOD prints these names as LilyPond articulations, and LASSIE builds its
// Note object checkboxes from it, so the two cannot disagree. It has no
// dependencies so that LASSIE can include it through DISSCO::NotationMarks.

#include <array>
#include <string_view>

namespace dissco::notation_marks {

enum class Group {
    Articulation,
    Ornament,
    Fermata,
    InstrumentTechnique,
    Pedal,
    Repeat,
};

struct Mark {
    std::string_view name;
    Group group;
};

// Grouped by kind; within each group, in LilyPond's order.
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

    {"upbow", Group::InstrumentTechnique},
    {"downbow", Group::InstrumentTechnique},
    {"flageolet", Group::InstrumentTechnique},
    {"open", Group::InstrumentTechnique},
    {"halfopen", Group::InstrumentTechnique},
    {"snappizzicato", Group::InstrumentTechnique},
    {"stopped", Group::InstrumentTechnique},

    {"lheel", Group::Pedal},
    {"rheel", Group::Pedal},
    {"ltoe", Group::Pedal},
    {"rtoe", Group::Pedal},

    {"segno", Group::Repeat},
    {"coda", Group::Repeat},
    {"varcoda", Group::Repeat},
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
