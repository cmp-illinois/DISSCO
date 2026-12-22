// DETUNE can only be applied to whole sounds (Prof. Tipei's decision,
// 2026-12-01; each partial still gets its own random detune amount). Checks
// what LASSIE offers and saves for it, and that every other modifier can
// still be applied by PARTIAL. -- Tony Chai, 2026
#include "DetuneSoundOnlyTest.hpp"

#include "../src/core/ModifierUsageQtAdapter.hpp"
#include "../src/core/event_struct.hpp"
#include "../src/dialogs/ModifierDetailsDialog.hpp"
#include "../src/widgets/ModifierUiPolicy.hpp"

#include <QComboBox>
#include <QDebug>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

namespace {

constexpr unsigned detuneType = 3;

// A modifier as LASSIE v2.2.2 saved DETUNE by PARTIAL: one partial row with
// spread, direction and velocity in its Magnitude, Width and Rate slots.
Modifier detuneByPartial()
{
    Modifier modifier;
    modifier.type = detuneType;
    modifier.applyhow_flag = true;
    modifier.partialresult_string = QStringLiteral(
        "<Fun><Name>Partials</Name><Envelopes><Envelope>"
        "<Fun><Name>EnvLib</Name><Env>1</Env><Scale>1</Scale></Fun></Envelope>"
        "<Envelope>0.5</Envelope><Envelope>-1</Envelope><Envelope>0.5</Envelope>"
        "</Envelopes></Fun>");
    return modifier;
}

// The line edit whose label reads `labelText` in the modifier window.
QLineEdit* fieldNamed(QDialog& dialog, const QString& labelText)
{
    for (QLabel* label : dialog.findChildren<QLabel*>())
        if (label->text() == labelText)
            return qobject_cast<QLineEdit*>(label->buddy());
    return nullptr;
}

QStringList applyChoices(QDialog& dialog)
{
    QStringList choices;
    auto* combo = dialog.findChild<QComboBox*>();
    for (int i = 0; combo && i < combo->count(); ++i)
        choices << combo->itemText(i);
    return choices;
}

bool hasLabelContaining(QDialog& dialog, const QString& text)
{
    for (QLabel* label : dialog.findChildren<QLabel*>())
        if (label->text().contains(text))
            return true;
    return false;
}

} // namespace

int runDetuneSoundOnlyTest()
{
    bool passed = true;
    const auto check = [&passed](bool condition, const QString& message) {
        if (!condition) { qCritical().noquote() << "FAILED:" << message; passed = false; }
        return condition;
    };

    // 1. Which modifiers can be applied by PARTIAL: all but DETUNE.
    for (int type = 0; type <= 8; ++type) {
        check(ModifierUiPolicy::canApplyByPartial(type) == (type != 3),
              QStringLiteral("%1 should %2 be applicable by PARTIAL")
                  .arg(ModifierUiPolicy::displayName(type))
                  .arg(type == 3 ? QStringLiteral("not") : QString()));
    }

    // 2. The modifier window for a DETUNE saved as PARTIAL offers only SOUND,
    //    says why, and saves it as SOUND with the values entered.
    {
        ModifierDetailsDialog dialog(detuneByPartial(), bottom, 0);
        check(applyChoices(dialog) == QStringList{QStringLiteral("SOUND")},
              QStringLiteral("The Detune window should offer only SOUND, but offers: %1")
                  .arg(applyChoices(dialog).join(QStringLiteral(", "))));
        check(hasLabelContaining(dialog, QStringLiteral("switch it to SOUND")),
              QStringLiteral("The Detune window should say a PARTIAL Detune will be "
                             "switched to SOUND"));
        QLineEdit* spread = fieldNamed(dialog, QStringLiteral("Detune Spread:"));
        QLineEdit* direction = fieldNamed(dialog, QStringLiteral("Detune Direction:"));
        QLineEdit* velocity = fieldNamed(dialog, QStringLiteral("Detune Velocity:"));
        auto* buttons = dialog.findChild<QDialogButtonBox*>();
        if (check(spread && direction && velocity && buttons,
                  QStringLiteral("The Detune window should have Spread, Direction "
                                 "and Velocity fields and an OK button"))) {
            // Save only when the SOUND fields are editable: otherwise OK
            // would open a warning box that nobody can close in a test run.
            if (check(!spread->isHidden() && spread->isEnabled(),
                      QStringLiteral("Detune Spread should be shown and editable"))) {
                spread->setText(QStringLiteral("0.3"));
                direction->setText(QStringLiteral("-1"));
                velocity->setText(QStringLiteral("0.5"));
                buttons->button(QDialogButtonBox::Ok)->click();
                const Modifier saved = dialog.resultModifier();
                check(dialog.result() == QDialog::Accepted,
                      QStringLiteral("OK should save the Detune window"));
                check(!saved.applyhow_flag,
                      QStringLiteral("A saved Detune should be applied by SOUND"));
                check(saved.detune_spread == QStringLiteral("0.3"),
                      QStringLiteral("The saved Detune Spread should be 0.3, not %1")
                          .arg(saved.detune_spread));
            }
        }
    }

    // 3. Every other modifier's window still offers SOUND and PARTIAL, and
    //    shows no switch note.
    for (unsigned type : {0u, 1u, 2u, 4u, 5u, 6u, 7u, 8u}) {
        Modifier modifier;
        modifier.type = type;
        modifier.applyhow_flag = true;
        ModifierDetailsDialog dialog(modifier, bottom, 0);
        const QString name = ModifierUiPolicy::displayName(static_cast<int>(type));
        check(applyChoices(dialog)
                  == QStringList({QStringLiteral("SOUND"), QStringLiteral("PARTIAL")}),
              QStringLiteral("The %1 window should offer SOUND and PARTIAL").arg(name));
        check(!hasLabelContaining(dialog, QStringLiteral("switch it to SOUND")),
              QStringLiteral("The %1 window should not show the Detune switch note").arg(name));
    }

    // 4. The Modifier Usage check reports a DETUNE left as PARTIAL, and not
    //    one applied by SOUND.
    const auto mentionsWholeSounds = [](const QStringList& diagnostics) {
        for (const QString& diagnostic : diagnostics)
            if (diagnostic.contains(QStringLiteral("DETUNE only applies to whole sounds")))
                return true;
        return false;
    };
    {
        const ModifierUsageAnalysis analysis = analyzeModifierUsage(
            {detuneByPartial()}, ModifierSamplingScope::PerSound, false);
        check(mentionsWholeSounds(analysis.diagnostics),
              QStringLiteral("A DETUNE by PARTIAL should be reported; diagnostics: %1")
                  .arg(analysis.diagnostics.join(QStringLiteral(" | "))));
    }
    {
        Modifier bySound;
        bySound.type = detuneType;
        bySound.detune_spread = QStringLiteral("0.3");
        bySound.detune_direction = QStringLiteral("-1");
        bySound.detune_velocity = QStringLiteral("0.5");
        const ModifierUsageAnalysis analysis = analyzeModifierUsage(
            {bySound}, ModifierSamplingScope::PerSound, false);
        check(analysis.isValid(),
              QStringLiteral("A DETUNE by SOUND should pass the check; diagnostics: %1")
                  .arg(analysis.diagnostics.join(QStringLiteral(" | "))));
    }

    if (passed)
        qInfo() << "All DETUNE sound-only checks passed";
    return passed ? 0 : 1;
}
