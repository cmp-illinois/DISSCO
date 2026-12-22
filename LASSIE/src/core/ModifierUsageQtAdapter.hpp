#ifndef MODIFIERUSAGEQTADAPTER_HPP
#define MODIFIERUSAGEQTADAPTER_HPP

#include "event_struct.hpp"

#include <QStringList>
#include <QVector>

inline constexpr int modifierUsageExactPreviewLimit = 12;

struct ModifierUsageAnalysis {
    QVector<double> overall_on_chances;
    QStringList diagnostics;
    bool overall_usage_available = true;
    // True when a Default ON uses an envelope, so its chance changes over
    // time and overall_on_chances are not meaningful.
    bool has_default_on_envelope = false;

    bool isValid() const { return diagnostics.isEmpty(); }
};

/**
 * Validates a LASSIE modifier list and, for small lists, calculates each exact
 * marginal ON rate. Exact preview is deliberately bounded because arbitrary
 * conditional rules require exponential enumeration; synthesis never does.
 *
 * Runtime sampling stays in the shared, Qt-free ModifierUsage module. This
 * adapter is deliberately narrow so the editor preview cannot acquire its own
 * subtly different probability semantics.
 *
 * notationMarks says whether the list is a notation Bottom's score marks.
 */
ModifierUsageAnalysis analyzeModifierUsage(
    const QList<Modifier>& modifiers,
    ModifierSamplingScope scope,
    bool notationMarks);

/** Whether the two score marks contradict each other (accent and marcato). */
bool marksContradict(const Modifier& a, const Modifier& b);

/**
 * Of a score mark list, the rows before `row` whose mark contradicts that
 * row's mark (accent and marcato): on a note where one of them is ON, the
 * row's mark stays OFF. Always empty for sound modifiers.
 */
QList<int> earlierContradictingMarks(const QList<Modifier>& marks, int row);

#endif // MODIFIERUSAGEQTADAPTER_HPP
