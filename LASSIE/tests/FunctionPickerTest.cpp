// Checks what LASSIE's function picker (the dialog behind every "Fun" button)
// offers and writes. Each check reports its own failure and the rest still
// run. -- Tony Chai, 2026

#include "FunctionPickerTest.hpp"

#include "../src/dialogs/FunctionGenerator.hpp"
#include "../src/dialogs/functions/impl/RandomDensityFunction.hpp"
#include "../src/dialogs/functions/impl/SelectFunction.hpp"
#include "../src/widgets/Select.hpp"

#include <QApplication>
#include <QComboBox>
#include <QPushButton>
#include <QStringList>
#include <QTimer>

#include <iostream>

namespace {

int failures = 0;

void check(bool passed, const QString& what)
{
    if (passed) {
        std::cerr << "ok      " << what.toStdString() << '\n';
    } else {
        ++failures;
        std::cerr << "FAILED  " << what.toStdString() << '\n';
    }
}

QComboBox* menuBox(FunctionGenerator& picker)
{
    return picker.findChild<QComboBox*>(QStringLiteral("functionOptions"));
}

// The names the picker lists, as the user sees them.
QStringList menu(FunctionGenerator& picker)
{
    QStringList names;
    if (QComboBox* box = menuBox(picker))
        for (int i = 0; i < box->count(); ++i)
            names << box->itemText(i);
    return names;
}

QString chosen(FunctionGenerator& picker)
{
    QComboBox* box = menuBox(picker);
    return box ? box->currentText() : QString();
}

// The names listed by the picker that this button opens.
QStringList menuOpenedBy(QPushButton* button)
{
    QStringList names;
    QTimer::singleShot(0, button, [&names]() {
        auto* opened = qobject_cast<FunctionGenerator*>(QApplication::activeModalWidget());
        if (opened) {
            names = menu(*opened);
            opened->reject();
        }
    });
    button->click();
    return names;
}

const QString expDecay = QStringLiteral("EXP_DECAY: e^(-x)");

} // namespace

int runFunctionPickerTest()
{
    failures = 0;
    const QList<CMODFunction> startTimeExclusions = {
        CMODFunction::function_staticCURRENT_TYPE,
        CMODFunction::function_staticCURRENT_LAYER,
    };

    {
        FunctionGenerator picker(nullptr, FunctionReturnType::functionReturnFloat);
        const QStringList names = menu(picker);
        check(menuBox(picker) != nullptr, "the picker has its function menu");

        // Renamed: LN gives e^(-x), PREVIOUS_CHILD_DURATION gives an end time.
        check(names.contains(expDecay), "menu lists EXP_DECAY: e^(-x)");
        check(!names.contains("LN"), "menu no longer lists LN");
        check(names.contains("PREVIOUS_CHILD_END_TIME"), "menu lists PREVIOUS_CHILD_END_TIME");
        check(!names.contains("PREVIOUS_CHILD_DURATION"),
              "menu no longer lists PREVIOUS_CHILD_DURATION");

        // CURRENT_SEGMENT does nothing in CMOD, so it isn't offered.
        check(!names.contains("CURRENT_SEGMENT"), "menu no longer lists CURRENT_SEGMENT");

        // Outside a Start Time, the type functions are still offered.
        check(names.contains("CURRENT_TYPE") && names.contains("CURRENT_LAYER"),
              "an ordinary number picker lists CURRENT_TYPE and CURRENT_LAYER");

        // Choosing EXP_DECAY writes the new name.
        if (QComboBox* box = menuBox(picker)) {
            box->setCurrentIndex(box->findText(expDecay));
            check(picker.getResultString().contains("<Name>EXP_DECAY</Name>"),
                  "choosing EXP_DECAY writes <Name>EXP_DECAY</Name>, got: "
                      + picker.getResultString());
        }
    }

    // A child Start Time picker leaves out CURRENT_TYPE and CURRENT_LAYER,
    // and so does a picker opened from inside it (e.g. for a Select entry).
    {
        FunctionGenerator startTime(nullptr, FunctionReturnType::functionReturnFloat, QString(), startTimeExclusions);
        const QStringList names = menu(startTime);
        check(!names.contains("CURRENT_TYPE") && !names.contains("CURRENT_LAYER"),
              "Start Time picker leaves out CURRENT_TYPE and CURRENT_LAYER");
        check(names.contains("CURRENT_CHILD_NUM") && names.contains("Select"),
              "Start Time picker still lists the other functions");
        {
            FunctionGenerator inner(nullptr, FunctionReturnType::functionReturnFloat);
            const QStringList innerNames = menu(inner);
            check(!innerNames.contains("CURRENT_TYPE") && !innerNames.contains("CURRENT_LAYER"),
                  "a picker opened from the Start Time picker also leaves them out");
        }
    }
    {
        FunctionGenerator later(nullptr, FunctionReturnType::functionReturnFloat);
        check(menu(later).contains("CURRENT_TYPE"),
              "after the Start Time picker closes, other pickers list CURRENT_TYPE again");
    }

    // An envelope field offers exactly the functions CMOD builds an envelope
    // from (Utilities::getEnvelope). Stochos gives a number, so it is offered
    // for numbers, e.g. inside an envelope, but not as the envelope itself.
    {
        FunctionGenerator envelope(nullptr, FunctionReturnType::functionReturnENV);
        QStringList names = menu(envelope);
        names.removeAll(QString());
        names.sort();
        check(names == QStringList({"EnvLib", "MakeEnvelope", "ReadENVFile", "Select"}),
              "envelope picker lists EnvLib, MakeEnvelope, ReadENVFile and Select, got: "
                  + names.join(", "));
        FunctionGenerator number(nullptr, FunctionReturnType::functionReturnFloat);
        check(menu(number).contains("Stochos"),
              "a number inside an envelope can still use Stochos");
    }

    // Every entry of a Select in an envelope field must be an envelope, so
    // an entry's function buttons offer only those; in a number field they
    // still offer numbers.
    for (const auto type : {FunctionReturnType::functionReturnENV,
                            FunctionReturnType::functionReturnFloat}) {
        const bool envelope = type == FunctionReturnType::functionReturnENV;
        FunctionGenerator picker(nullptr, type, "<Fun><Name>Select</Name><List>1, 2</List>"
                                                "<Index>0</Index></Fun>");
        auto* entry = picker.findChild<Select*>();
        if (!entry) {
            check(false, "a Select opens with its entries");
            continue;
        }
        entry->setValText("1.5"); // makes it the entry Insert Function fills
        QList<QPushButton*> buttons;
        for (QPushButton* button : picker.findChildren<QPushButton*>())
            if ((button->text() == "fn" && entry->isAncestorOf(button))
                || (button->text() == "Insert Function"
                    && button->parentWidget() == picker.findChild<SelectFunction*>()))
                buttons << button;
        check(buttons.size() == 2, QString("a Select entry has 2 function buttons, found %1")
                                       .arg(buttons.size()));
        for (QPushButton* button : buttons) {
            const QStringList offered = menuOpenedBy(button);
            check(offered.contains("EnvLib") && offered.contains("Stochos") != envelope,
                  QString("a Select entry in %1 field offers the right functions, got: %2")
                      .arg(envelope ? "an envelope" : "a number", offered.join(", ")));
        }
    }

    // RandomDensity's Envelope Id is the number of an envelope in the
    // library, so its button offers numbers.
    {
        FunctionGenerator picker(nullptr, FunctionReturnType::functionReturnFloat);
        QComboBox* box = menuBox(picker);
        box->setCurrentIndex(box->findText("RandomDensity"));
        auto* page = picker.findChild<RandomDensityFunction*>();
        auto* button = page ? page->findChild<QPushButton*>() : nullptr;
        const QStringList offered = button ? menuOpenedBy(button) : QStringList();
        check(offered.contains("RandomInt") && offered.contains("Stochos"),
              "RandomDensity's Envelope Id offers numbers, got: " + offered.join(", "));
    }

    // Fields saved with the old names still open on the renamed function.
    {
        FunctionGenerator oldLN(nullptr, FunctionReturnType::functionReturnFloat,
                                "<Fun><Name>LN</Name><Entry>2</Entry></Fun>");
        check(chosen(oldLN) == expDecay,
              "a field saved as LN opens as EXP_DECAY: e^(-x), got: " + chosen(oldLN));
        FunctionGenerator oldPrevious(nullptr, FunctionReturnType::functionReturnFloat,
                                      "<Fun><Name>PREVIOUS_CHILD_DURATION</Name></Fun>");
        check(chosen(oldPrevious) == "PREVIOUS_CHILD_END_TIME",
              "a field saved as PREVIOUS_CHILD_DURATION opens as PREVIOUS_CHILD_END_TIME, got: "
                  + chosen(oldPrevious));
    }

    // A field that already uses CURRENT_SEGMENT opens without losing it.
    {
        FunctionGenerator segment(nullptr, FunctionReturnType::functionReturnFloat,
                                  "<Fun><Name>CURRENT_SEGMENT</Name></Fun>");
        check(segment.getResultString().contains("<Name>CURRENT_SEGMENT</Name>"),
              "a field that uses CURRENT_SEGMENT keeps it, got: " + segment.getResultString());
    }

    std::cerr << (failures == 0 ? "\nAll function picker checks passed\n"
                                : "\n" + std::to_string(failures) + " function picker check(s) failed\n");
    return failures == 0 ? 0 : 1;
}
