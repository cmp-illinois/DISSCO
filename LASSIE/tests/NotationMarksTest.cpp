// The score marks LASSIE offers come from DISSCO::NotationMarks, the list
// CMOD prints from, so LASSIE never offers a mark that cannot be printed.
#include "NotationMarksTest.hpp"

#include "../src/core/ModifierUsageQtAdapter.hpp"
#include "../src/core/project_struct.hpp"
#include "../src/dialogs/FunctionGenerator.hpp"
#include "../src/dialogs/ModifierRulesDialog.hpp"
#include "../src/widgets/EventAttributesViewController.hpp"
#include "../src/widgets/Modifiers.hpp"
#include "../src/widgets/ProjectViewController.hpp"
#include "../src/windows/MainWindow.hpp"

#include <NotationMarks.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardItemModel>
#include <QSettings>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>

namespace {

QStringList markNames(const QList<Modifier>& marks)
{
    QStringList names;
    for (const Modifier& mark : marks)
        names << mark.notation_mark;
    return names;
}

// LilyPond's "List of articulations"
// (https://lilypond.org/doc/v2.24/Documentation/notation/list-of-articulations):
// its section headings, in its order, each with the marks DISSCO prints from
// that section in the manual's order. The Note page and the mark dropdown both
// show the marks this way. Keep it that way rather than regrouping the marks.
QStringList lilyPondSections()
{
    return {
        "Articulation scripts: accent espressivo marcato portato staccatissimo staccato tenuto",
        "Ornament scripts: prall prallup pralldown upprall downprall prallprall lineprall "
        "prallmordent mordent upmordent downmordent trill turn reverseturn",
        "Fermata scripts: shortfermata fermata longfermata verylongfermata",
        "Instrument-specific scripts: upbow downbow flageolet open halfopen lheel rheel ltoe "
        "rtoe snappizzicato stopped",
        "Repeat sign scripts: segno coda varcoda",
    };
}

// A row's dropdown as "heading: mark mark ..." lines.
QStringList dropdownSections(QComboBox* combo)
{
    QStringList sections;
    auto* model = qobject_cast<QStandardItemModel*>(combo->model());
    for (int row = 0; model && row < model->rowCount(); ++row) {
        const QString name = model->item(row)->data(Qt::UserRole).toString();
        if (name.isEmpty())
            sections << model->item(row)->text() + ":";
        else if (!sections.isEmpty())
            sections.last() += " " + name;
    }
    return sections;
}

// The marks a row's dropdown still lets the user choose.
QStringList choosableMarks(QComboBox* combo)
{
    QStringList names;
    auto* model = qobject_cast<QStandardItemModel*>(combo->model());
    for (int row = 0; model && row < model->rowCount(); ++row) {
        const QString name = model->item(row)->data(Qt::UserRole).toString();
        if (!name.isEmpty() && model->item(row)->isEnabled())
            names << name;
    }
    return names;
}

// Selects the number in a spin box and types text key by key, as a user
// would, so the box gets each key before the next.
void typeInto(QDoubleSpinBox* box, const QString& text)
{
    box->selectAll();
    for (const QChar character : text) {
        const int key = character.isDigit() ? Qt::Key_0 + character.digitValue()
            : character == QLatin1Char(',')  ? Qt::Key_Comma
                                             : Qt::Key_Period;
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, QString(character));
        QApplication::sendEvent(box, &press);
        QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, QString(character));
        QApplication::sendEvent(box, &release);
        QApplication::processEvents();
    }
}

// Clicks a button that opens a dialog, and calls use with that dialog as
// soon as it is open. The dialog is closed afterwards if use left it open.
template <typename Dialog, typename Use>
bool clickAndUse(QPushButton* button, Use use)
{
    bool opened = false;
    QTimer::singleShot(0, button, [&]() {
        auto* dialog = dynamic_cast<Dialog*>(QApplication::activeModalWidget());
        if (dialog) {
            opened = true;
            use(dialog);
        }
        if (auto* open = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            open->reject();
    });
    button->click();
    return opened;
}

QPushButton* buttonNamed(QWidget* parent, const QString& text)
{
    for (QPushButton* button : parent->findChildren<QPushButton*>())
        if (button->text() == text)
            return button;
    return nullptr;
}

} // namespace

// An exception's chance box shows one decimal of a percent. Editing only the
// exception's ON/OFF condition must keep a finer chance as it was written;
// typing a chance must store what was typed. Score marks and sound modifiers
// use the same dialog.
bool runExceptionChanceTest()
{
    bool passed = true;
    const auto check = [&passed](bool condition, const QString& message) {
        if (!condition) { qCritical().noquote() << message; passed = false; }
        return condition;
    };
    for (const bool marks : {true, false}) {
        const QString kind = marks ? "score mark" : "sound modifier";
        Modifier earlier;
        earlier.instance_id = "earlier";
        Modifier target;
        target.instance_id = "target";
        if (marks) {
            earlier.notation_mark = "staccato";
            target.notation_mark = "tenuto";
        }
        ModifierChanceRule rule;
        rule.on_chance = "0.0004";
        rule.conditions << ModifierCondition{"earlier", true};
        target.rules << rule;

        ModifierRulesDialog dialog(target, {earlier});
        dialog.show();
        auto* table = dialog.findChild<QTableWidget*>();
        QPushButton* edit = buttonNamed(&dialog, "Edit");
        if (!check(table && edit, "The exceptions dialog is missing its table or Edit button"))
            return false;
        // Edits the exception: chooses ON (1) or OFF (2), and types a chance
        // unless it is empty.
        const auto editRule = [&](int state, const QString& chance) {
            table->selectRow(0);
            const bool opened = clickAndUse<QDialog>(edit, [&](QDialog* editor) {
                editor->findChild<QComboBox*>()->setCurrentIndex(state);
                if (!chance.isEmpty())
                    typeInto(editor->findChild<QDoubleSpinBox*>(), chance);
                editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            });
            check(opened, "Edit must open the exception");
            return dialog.resultRules().value(0);
        };
        const ModifierChanceRule turned = editRule(2, "");
        check(turned.conditions.size() == 1 && !turned.conditions.first().required_on
                  && turned.on_chance == "0.0004",
              "Changing a " + kind + " exception from ON to OFF must keep its chance 0.0004, "
              "has: " + turned.on_chance);
        const ModifierChanceRule zero = editRule(2, "0");
        check(zero.on_chance == "0", "Typing 0 in a " + kind + " exception must store 0, has: "
                                         + zero.on_chance);
        const ModifierChanceRule quarter = editRule(1, "25");
        check(quarter.conditions.size() == 1 && quarter.conditions.first().required_on
                  && quarter.on_chance == "0.25",
              "Typing 25 in a " + kind + " exception must store 0.25, has: "
                  + quarter.on_chance);

        // Conditions LASSIE can't use (a file written by hand) stay when only
        // the chance is edited; without them the exception would apply more
        // often.
        target.rules[0].conditions << ModifierCondition{"second", true, QString("of")}
                                   << ModifierCondition{"gone", false};
        Modifier second = earlier;
        second.instance_id = "second";
        ModifierRulesDialog unusable(target, {earlier, second});
        unusable.show();
        unusable.findChild<QTableWidget*>()->selectRow(0);
        clickAndUse<QDialog>(buttonNamed(&unusable, "Edit"), [&](QDialog* editor) {
            typeInto(editor->findChild<QDoubleSpinBox*>(), "25");
            editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        const ModifierChanceRule kept = unusable.resultRules().value(0);
        check(kept.on_chance == "0.25" && kept.conditions == target.rules[0].conditions,
              "Editing the chance of a " + kind + " exception must keep the conditions "
              "LASSIE can't use, kept: " + QString::number(kept.conditions.size()) + " of 3");
    }
    return passed;
}

// CMOD refuses a mark that doesn't say how often it is used (such a file was
// written by hand). LASSIE must say so and save it as it is, not turn it into
// a mark on every note.
bool runMarkWithoutChanceTest(MainWindow& window, const QString& directory)
{
    bool passed = true;
    const auto check = [&passed](bool condition, const QString& message) {
        if (!condition) { qCritical().noquote() << message; passed = false; }
        return condition;
    };
    QFile source(QFileInfo(qEnvironmentVariable("DISSCO_TEST_PROJECT"))
                     .dir().filePath("roundtrip_notation_marks.dissco"));
    const QString filename = QDir(directory).filePath("mark_without_chance.dissco");
    QFile file(filename);
    if (!check(source.open(QFile::ReadOnly) && file.open(QFile::WriteOnly),
               "Cannot copy the mark table project"))
        return false;
    QByteArray xml = source.readAll();
    const QByteArray end = "</NotationMarks>";
    check(xml.count(end) == 1, "The test project must have one mark table");
    xml.replace(end, "<Mark><Name>trill</Name></Mark>"
                     "<Mark><Name>turn</Name><Usage id=\"turn-id\"/></Mark>"
                     "<Mark><Name>prall</Name><Usage id=\"prall-id\">"
                     "<DefaultOn number=\"0.5\"/></Usage></Mark>" + end);
    file.write(xml);
    file.close();

    ProjectManager& manager = *Inst::get_project_manager();
    for (const char* when : {"opened", "saved and reopened"}) {
        auto* project = manager.open(filename);
        if (!check(project && manager.bottomevents().size() == 1
                       && manager.bottomevents()[0].extra_info.notation_marks.size() == 6,
                   "The project must open with its 6 marks"))
            return false;
        const ExtraInfo& info = manager.bottomevents()[0].extra_info;
        for (int index = 3; index < 6; ++index) {
            const Modifier& mark = info.notation_marks[index];
            check(mark.default_on_chance.isEmpty() && mark.default_on_envelope.isEmpty(),
                  QString("%1, %2 has no chance and must not get one, has: %3")
                      .arg(when, mark.notation_mark, mark.default_on_chance));
        }
        const QStringList problems =
            analyzeModifierUsage(info.notation_marks, info.notation_mark_sampling_scope, true)
                .diagnostics;
        check(problems.value(0) == "Row 4 (trill) has no valid Default ON chance. "
                                   "Enter a chance from 0% to 100%.",
              "The page must name the mark without a chance, says: " + problems.value(0));
        {
            ProjectView view(&window, filename);
            view.showAttributes("Bottom", 0);
            QApplication::processEvents();
            view.showAttributes("Top", 0);
            QApplication::processEvents();
            check(view.save(), "Cannot save the project with a mark without a chance");
        }
        manager.close(project);
    }
    return passed;
}

// CMOD refuses a condition that is neither on nor off, a condition on no
// mark, and a sampling scope that is neither per-note nor per-bottom (files
// written by hand). LASSIE must say so and save them as they are: leaving a
// condition out would make its exception apply to more notes.
bool runUnreadableMarkSettingsTest(MainWindow& window, const QString& directory)
{
    bool passed = true;
    const auto check = [&passed](bool condition, const QString& message) {
        if (!condition) { qCritical().noquote() << message; passed = false; }
        return condition;
    };
    QFile source(QFileInfo(qEnvironmentVariable("DISSCO_TEST_PROJECT"))
                     .dir().filePath("roundtrip_notation_marks.dissco"));
    if (!check(source.open(QFile::ReadOnly), "Cannot read the mark table project"))
        return false;
    const QByteArray original = source.readAll();
    const QByteArray staccato = "44444444-4444-4444-4444-444444444444";
    const QByteArray when = "<When modifierId=\"" + staccato + "\" state=\"on\"/>";
    const QByteArray scope = "<NotationMarks samplingScope=\"per-bottom\">";
    check(original.count(when) == 1 && original.count(scope) == 1,
          "The test project must have one condition and one mark table");

    ProjectManager& manager = *Inst::get_project_manager();
    // Opens the project with one piece replaced, looks at the Bottom, runs
    // use on the page, saves, and returns the saved file.
    const auto resave = [&](const QByteArray& before, const QByteArray& after,
                            const auto& use) -> QByteArray {
        const QString filename = QDir(directory).filePath("unreadable_marks.dissco");
        QFile file(filename);
        QByteArray xml = original;
        xml.replace(before, after);
        if (!check(file.open(QFile::WriteOnly) && file.write(xml) == xml.size(),
                   "Cannot write the unreadable mark project"))
            return {};
        file.close();
        auto* project = manager.open(filename);
        if (!check(project && manager.bottomevents().size() == 1,
                   "The project with unreadable mark settings must open"))
            return {};
        {
            ProjectView view(&window, filename);
            view.showAttributes("Bottom", 0);
            QApplication::processEvents();
            use();
            view.showAttributes("Top", 0);
            QApplication::processEvents();
            check(view.save(), "Cannot save the project with unreadable mark settings");
        }
        manager.close(project);
        return check(file.open(QFile::ReadOnly), "Cannot read the saved project")
            ? file.readAll() : QByteArray();
    };
    const auto notice = [&]() {
        auto* label = window.findChild<QLabel*>("modifierNoticeLabel");
        return label && !label->isHidden() ? label->text() : QString();
    };

    // With fixed chances, a row with exceptions shows its overall chance:
    // tenuto is always ON, except in the half of the notes with a staccato.
    const QByteArray envelopeAndRare =
        "\"><DefaultOn><Fun><Name>EnvLib</Name><Env>1</Env><Scale>1</Scale></Fun></DefaultOn>"
        "<Exceptions/></Usage></Mark><Mark><Name>staccato</Name><Usage id=\"" + staccato
        + "\" defaultOn=\"0.0004\">";
    const QByteArray fixedChances =
        "\" defaultOn=\"0.3\"><Exceptions/></Usage></Mark><Mark><Name>staccato</Name><Usage id=\""
        + staccato + "\" defaultOn=\"0.5\">";
    resave(envelopeAndRare, fixedChances, [&]() {
        QStringList shown;
        for (Modifiers* row : window.findChildren<Modifiers*>())
            shown << row->findChild<QPushButton*>("rulesButton")->text();
        check(shown == QStringList({"No exceptions", "No exceptions", QString::fromUtf8("1 exception → 50%")}),
              "Only a row with exceptions shows its overall chance, shows: " + shown.join(" / "));
        check(notice().isEmpty(), "A list without problems shows no notice, says: " + notice());
    });

    const QByteArray misspelled = "<When modifierId=\"" + staccato + "\" state=\"of\"/>";
    QByteArray saved = resave(when, misspelled, [&]() {
        check(notice().contains("Row 3: exception 1 has a condition that is neither ON nor OFF"),
              "The page must name the condition it can't read, says: " + notice());
    });
    check(saved.contains(misspelled), "A condition with state \"of\" must be saved as it was");

    const QByteArray nameless = "<When modifierId=\"\" state=\"off\"/>";
    saved = resave(when, when + nameless, [&]() {
        check(notice().contains("references missing modifier"),
              "The page must report a condition on no mark, says: " + notice());
    });
    check(saved.contains(when) && saved.contains(nameless),
          "A condition on no mark must be saved as it was");

    const QByteArray wrongScope = "<NotationMarks samplingScope=\"per-sound\">";
    const auto scopeBox = [&]() {
        return window.findChild<QComboBox*>("modifierSamplingScopeCombo");
    };
    saved = resave(scope, wrongScope, [&]() {
        check(scopeBox()->currentIndex() == -1 && notice() == "Choose a sampling scope.",
              "The page must ask for a sampling scope, says: " + notice());
    });
    check(saved.contains(wrongScope), "An unreadable sampling scope must be saved as it was");
    saved = resave(scope, wrongScope, [&]() {
        scopeBox()->setCurrentIndex(0);
        check(notice().isEmpty(),
              "The notice must go once a sampling scope is chosen, says: " + notice());
    });
    check(saved.contains("<NotationMarks samplingScope=\"per-note\">"),
          "Choosing Per note must replace the unreadable sampling scope");
    return passed;
}

// A note has only one of the marks that contradict each other, and the first
// in the list stays. The rows after it show that, with the chance that is
// left, also in a narrow window; so does the exceptions dialog.
bool runContradictingMarksTest(MainWindow& window, const QString& directory)
{
    bool passed = true;
    const auto check = [&passed](bool condition, const QString& message) {
        if (!condition) { qCritical().noquote() << message; passed = false; }
        return condition;
    };
    QFile source(QFileInfo(qEnvironmentVariable("DISSCO_TEST_PROJECT"))
                     .dir().filePath("roundtrip_notation_marks.dissco"));
    const QString filename = QDir(directory).filePath("contradicting_marks.dissco");
    ProjectManager& manager = *Inst::get_project_manager();
    if (!check(source.copy(filename), "Cannot copy the mark table project"))
        return false;
    auto* project = manager.open(filename);
    if (!check(project && manager.bottomevents().size() == 1, "The project must open"))
        return false;
    QList<Modifier>& marks = manager.bottomevents()[0].extra_info.notation_marks;
    const auto setMarks = [&](const QStringList& names) {
        marks.clear();
        for (const QString& name : names) {
            Modifier mark;
            mark.instance_id = name + "-id";
            mark.notation_mark = name;
            mark.default_on_chance = "0.5";
            marks << mark;
        }
    };
    {
        ProjectView view(&window, filename);
        const auto shown = [&]() {
            view.showAttributes("Top", 0);
            view.showAttributes("Bottom", 0);
            QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            for (int i = 0; i < 5; ++i)
                QApplication::processEvents();
            // Lays the page out, though this window does not show it.
            window.findChild<QScrollArea*>("eventsScrollArea")->widget()->grab();
            QStringList texts;
            for (Modifiers* row : window.findChildren<Modifiers*>()) {
                auto* button = row->findChild<QPushButton*>("rulesButton");
                texts << button->text();
                check(button->fontMetrics().horizontalAdvance(button->text()) + 10
                          <= button->width(),
                      QString("\"%1\" is cut off at %2 pixels")
                          .arg(button->text()).arg(button->width()));
            }
            return texts;
        };
        const QSize size = window.size();
        window.resize(860, size.height());
        window.show();
        setMarks({"staccatissimo", "accent", "staccato", "tenuto", "portato"});
        QStringList texts = shown();
        const QStringList expected = {
            "No exceptions", "No exceptions",
            QString::fromUtf8("Not with row 1 → 25%"),
            QString::fromUtf8("Not with row 1 → 25%"),
            QString::fromUtf8("Not with 3 rows → 6.3%")};
        check(texts == expected, "Rows that contradict an earlier one must say so, show: "
                                     + texts.join(" / "));

        // In the other order the first one stays instead.
        marks.move(2, 0);
        texts = shown();
        check(texts.value(0) == "No exceptions"
                  && texts.value(1) == QString::fromUtf8("Not with row 1 → 25%"),
              "The first mark in the list stays, shows: " + texts.join(" / "));
        window.resize(size);
    }

    // "accent is ON" and "marcato is ON" are never both true, so tenuto can
    // have an exception for each; "accent" and "staccato" can both be ON.
    for (const bool contradicts : {true, false}) {
        setMarks({"accent", contradicts ? "marcato" : "staccato", "tenuto"});
        Modifier target = marks.takeLast();
        for (const Modifier& earlier : marks) {
            ModifierChanceRule rule;
            rule.on_chance = "0.2";
            rule.conditions << ModifierCondition{earlier.instance_id, true};
            target.rules << rule;
        }
        ModifierRulesDialog dialog(target, marks);
        dialog.show();
        QTimer::singleShot(0, &dialog, []() {
            if (auto* warning = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                warning->reject();
        });
        dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        check((dialog.result() == QDialog::Accepted) == contradicts,
              QString("Exceptions for accent ON and for %1 ON must be %2")
                  .arg(marks[1].notation_mark, contradicts ? "accepted" : "refused"));
    }

    // A row without a mark is named as such, not as a sound modifier.
    setMarks({""});
    const QStringList problems =
        analyzeModifierUsage(marks, ModifierSamplingScope::PerSound, true).diagnostics;
    check(problems == QStringList({"Row 1 has no score mark. Choose one."}),
          "A row without a mark must say so, says: " + problems.join(" / "));

    for (const bool contradicts : {true, false}) {
        setMarks({contradicts ? "marcato" : "staccato", "accent"});
        const Modifier target = marks.takeLast();
        ModifierRulesDialog dialog(target, marks);
        const bool says = dialog.findChild<QLabel*>()->text().contains(
            "When marcato is ON, this mark stays OFF");
        check(says == contradicts, "The exceptions dialog must name the marks that "
                                   "contradict this one, and only those");
    }
    manager.close(project);
    return passed;
}

// Row 39 can depend on 38 earlier marks. The exception's list of them must
// scroll, so the chance and the buttons stay on a small laptop's screen.
bool runLongExceptionTest()
{
    QList<Modifier> marks;
    for (const auto& mark : dissco::notation_marks::kMarks) {
        Modifier row;
        row.notation_mark = QString::fromLatin1(mark.name.data(), qsizetype(mark.name.size()));
        marks << row;
    }
    const Modifier last = marks.takeLast();
    ModifierRulesDialog dialog(last, marks);
    dialog.show();
    int height = 0;
    qsizetype states = 0;
    bool okVisible = false;
    const bool opened = clickAndUse<QDialog>(
        buttonNamed(&dialog, "+ Add exception"), [&](QDialog* editor) {
            editor->resize(editor->width(), 600);
            QApplication::processEvents();
            height = editor->height();
            states = editor->findChildren<QComboBox*>().size();
            QWidget* ok = editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            okVisible = editor->rect().contains(
                QRect(ok->mapTo(editor, QPoint(0, 0)), ok->size()));
        });
    const bool passed = opened && states == 38 && height == 600 && okVisible;
    if (!passed)
        qCritical().noquote() << QString("An exception with 38 earlier marks must fit in 600 "
                                         "pixels: %1 marks, %2 pixels, OK on screen: %3")
                                     .arg(states).arg(height).arg(okVisible);
    return passed;
}

// A notation Bottom's Modifiers area lists score marks drawn by chance. It
// is kept apart from the Bottom's sound modifiers.
bool runMarkTableTest(MainWindow& window, const QString& directory,
                      const QString& screenshotDir)
{
    bool passed = true;
    const auto check = [&passed](bool condition, const QString& message) {
        if (!condition) { qCritical().noquote() << message; passed = false; }
        return condition;
    };
    const auto settle = []() {
        for (int i = 0; i < 5; ++i) {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QApplication::processEvents();
        }
    };

    const QString source = QFileInfo(qEnvironmentVariable("DISSCO_TEST_PROJECT"))
                               .dir().filePath("roundtrip_notation_marks.dissco");
    const QString filename = QDir(directory).filePath("mark_table.dissco");
    if (!check(QFile::copy(source, filename), "Cannot copy " + source)) return false;
    QFile::setPermissions(filename, QFile::ReadOwner | QFile::WriteOwner);

    ProjectManager& manager = *Inst::get_project_manager();
    auto* project = manager.open(filename);
    if (!check(project && manager.bottomevents().size() == 1,
               "The mark table project must open with one Bottom"))
        return false;
    const QList<Modifier> soundModifiers = manager.bottomevents()[0].extra_info.modifiers;
    const QList<Modifier> openedMarks = manager.bottomevents()[0].extra_info.notation_marks;
    check(markNames(openedMarks) == QStringList({"accent", "staccato", "tenuto"}),
          "The project must open with accent, staccato and tenuto, has: "
              + markNames(openedMarks).join(", "));

    {
        ProjectView view(&window, filename);
        window.resize(1100, 1000);
        window.show();
        view.showAttributes("Bottom", 0);
        settle();

        auto* page = window.findChild<EventAttributesViewController*>();
        auto* label = window.findChild<QLabel*>("modifiersLabel");
        auto* add = window.findChild<QPushButton*>("addModifierButton");
        auto* scope = window.findChild<QComboBox*>("modifierSamplingScopeCombo");
        auto* notice = window.findChild<QLabel*>("modifierNoticeLabel");
        auto* spa = window.findChild<QWidget*>("spaEntry");
        if (!check(page && label && add && scope && notice && spa,
                   "The Bottom page is missing its Modifiers area"))
            return false;
        const auto rows = [&]() { return page->findChildren<Modifiers*>(); };
        const auto rowMark = [](Modifiers* row) {
            return row->findChild<QComboBox*>("modifierType")->currentData().toString();
        };

        check(label->isVisibleTo(page) && add->isVisibleTo(page),
              "A notation Bottom must show its Modifiers area when Score is on");
        check(!spa->isVisibleTo(page), "Spatialization stays hidden on a notation Bottom");
        QList<Modifiers*> shown = rows();
        if (check(shown.size() == 3, QString("Expected 3 mark rows, got %1").arg(shown.size()))) {
            check(rowMark(shown[0]) == "accent" && rowMark(shown[1]) == "staccato"
                      && rowMark(shown[2]) == "tenuto",
                  "The rows must show accent, staccato and tenuto in order");
            check(shown[0]->findChild<QPushButton*>("parametersButton")->isHidden(),
                  "A mark row has no Parameters button");
            const QStringList free = choosableMarks(
                shown[0]->findChild<QComboBox*>("modifierType"));
            check(free.contains("accent") && !free.contains("staccato")
                      && !free.contains("tenuto") && free.size() == 37,
                  "Row 1 must offer its own mark and the 36 unused ones, offers: "
                      + free.join(", "));
            const QStringList dropdown = dropdownSections(
                shown[0]->findChild<QComboBox*>("modifierType"));
            check(dropdown == lilyPondSections(),
                  "The mark dropdown must group the marks as LilyPond's manual does.\n"
                  "  expected:\n    " + lilyPondSections().join("\n    ")
                      + "\n  shown:\n    " + dropdown.join("\n    "));
        }
        check(scope->isVisibleTo(page) && scope->currentIndex() == 1
                  && scope->itemText(0) == "Per note",
              "The sampling scope must show Once per Bottom event, worded for notes");
        check(notice->isHidden(),
              "A list without problems shows no notice, says: " + notice->text());
        if (shown.size() == 3) {
            const auto rulesText = [&](int row) {
                return shown[row]->findChild<QPushButton*>("rulesButton")->text();
            };
            // Row 1 uses an envelope, so the overall chances change over time.
            check(rulesText(0) == "No exceptions" && rulesText(2) == "1 exception",
                  "With an envelope in the list no overall chance is shown, shows: "
                      + rulesText(0) + " / " + rulesText(2));
        }
        if (!screenshotDir.isEmpty()) {
            settle();
            window.findChild<QScrollArea*>("eventsScrollArea")->widget()->grab().save(
                screenshotDir + "/mark_table.png");
        }

        // A mark's envelope can't use CURRENT_PARTIAL_NUM (notes have no
        // partials), nor can a value inside it, such as its scaling factor.
        if (shown.size() == 3) {
            QStringList offered;
            const bool opened = clickAndUse<FunctionGenerator>(
                shown[0]->findChild<QPushButton*>("defaultChanceEnvelopeButton"),
                [&](FunctionGenerator* picker) {
                    FunctionGenerator scale(picker, FunctionReturnType::functionReturnFloat);
                    auto* menu = scale.findChild<QComboBox*>("functionOptions");
                    for (int i = 0; i < menu->count(); ++i)
                        offered << menu->itemText(i);
                });
            check(opened && offered.contains("CURRENT_CHILD_NUM")
                      && !offered.contains("CURRENT_PARTIAL_NUM"),
                  "A value in a mark's envelope must not offer CURRENT_PARTIAL_NUM, offers: "
                      + offered.join(", "));
        }

        // Nor can the page's other functions: CMOD refuses it anywhere in a
        // notation Bottom.
        int pickers = 0;
        for (QPushButton* button : page->findChildren<QPushButton*>()) {
            if (!button->isVisibleTo(page) || !button->isEnabled()
                || !button->text().contains("Function"))
                continue;
            clickAndUse<FunctionGenerator>(button, [&](FunctionGenerator* picker) {
                ++pickers;
                check(picker->findChild<QComboBox*>("functionOptions")
                              ->findText("CURRENT_PARTIAL_NUM") < 0,
                      button->objectName() + " must not offer CURRENT_PARTIAL_NUM");
            });
        }
        check(pickers >= 5, QString("The page must have its function buttons, found %1")
                                .arg(pickers));

        // Adding a row picks the first mark not yet listed, at 100%.
        add->click();
        settle();
        QList<Modifier>& marks = manager.bottomevents()[0].extra_info.notation_marks;
        check(markNames(marks) == QStringList({"accent", "staccato", "tenuto", "espressivo"})
                  && marks.last().default_on_chance == "1",
              "Add must append espressivo at 100%, list: " + markNames(marks).join(", "));
        shown = rows();
        if (check(shown.size() == 4, "Add must show a fourth row")) {
            auto* combo = shown[3]->findChild<QComboBox*>("modifierType");
            combo->setCurrentIndex(combo->findData(QStringLiteral("marcato")));
            settle();
            check(marks.last().notation_mark == "marcato",
                  "Choosing marcato must store it, stored: " + marks.last().notation_mark);
            check(!choosableMarks(shown[0]->findChild<QComboBox*>("modifierType"))
                       .contains("marcato"),
                  "Once row 4 uses marcato, row 1 must gray it out");
        }

        // Score off: the marks have no effect, so the area hides.
        manager.score() = false;
        page->refreshSoundOnlyFields();
        settle();
        check(!label->isVisibleTo(page) && !add->isVisibleTo(page),
              "With Score off, a notation Bottom hides its Modifiers area");
        manager.score() = true;
        manager.synthesis() = true;
        page->refreshSoundOnlyFields();
        settle();

        // Renamed to a sound Bottom, the area shows its sound modifiers.
        manager.bottomevents()[0].event.name = "s1";
        view.updateAttributesNameEntry("Bottom", 0, "s1");
        settle();
        shown = rows();
        check(shown.size() == 1
                  && !shown[0]->findChild<QPushButton*>("parametersButton")->isHidden(),
              QString("Renamed to s1, the Bottom must show its 1 sound modifier, shows %1 rows")
                  .arg(shown.size()));
        check(scope->itemText(0) == "Per sound" && scope->currentIndex() == 0,
              "Renamed to s1, the sampling scope is the sound one (Per sound)");
        manager.bottomevents()[0].event.name = "n1";
        view.updateAttributesNameEntry("Bottom", 0, "n1");
        settle();
        check(rows().size() == 4 && scope->currentIndex() == 1,
              "Renamed back to n1, the Bottom must show its 4 marks, once per Bottom");

        // With every mark listed, Add is disabled.
        const QList<Modifier> kept = marks;
        marks.clear();
        for (const auto& mark : dissco::notation_marks::kMarks) {
            Modifier row;
            row.notation_mark = QString::fromLatin1(mark.name.data(), qsizetype(mark.name.size()));
            marks << row;
        }
        view.showAttributes("Top", 0);
        settle();
        view.showAttributes("Bottom", 0);
        settle();
        check(!add->isEnabled(), "With all 39 marks listed, Add must be disabled");
        view.showAttributes("Top", 0);
        settle();
        marks = kept;
        // accent uses an envelope; the number set before it must come back
        // after reopening, for "Use number".
        marks[0].default_on_chance = QStringLiteral("0.3");
        view.showAttributes("Bottom", 0);
        settle();
        view.showAttributes("Top", 0);
        settle();
        check(view.save(), "Cannot save the mark table project");
    }
    manager.close(project);

    project = manager.open(filename);
    if (!check(project != nullptr, "Cannot reopen the mark table project")) return false;
    const ExtraInfo& saved = manager.bottomevents()[0].extra_info;
    check(markNames(saved.notation_marks)
              == QStringList({"accent", "staccato", "tenuto", "marcato"}),
          "The saved marks must be accent, staccato, tenuto, marcato, are: "
              + markNames(saved.notation_marks).join(", "));
    check(saved.notation_mark_sampling_scope == ModifierSamplingScope::PerBottom,
          "The marks must keep Once per Bottom event");
    if (saved.notation_marks.size() == 4) {
        check(saved.notation_marks[0].default_on_envelope
                  == openedMarks[0].default_on_envelope,
              "accent must keep its Default ON envelope");
        check(saved.notation_marks[0].default_on_chance == "0.3",
              "accent must keep its number 0.3 next to its envelope, has: "
                  + saved.notation_marks[0].default_on_chance);
        check(saved.notation_marks[2].rules == openedMarks[2].rules,
              "tenuto must keep its exception");
        check(saved.notation_marks[1].default_on_chance == "0.0004",
              "staccato must keep 0.0004, which its box shows rounded to 0.0%, saved: "
                  + saved.notation_marks[1].default_on_chance);
    }
    check(saved.modifiers == soundModifiers
              && saved.modifier_sampling_scope == ModifierSamplingScope::PerSound,
          "The Bottom's sound modifiers must be kept as they were");
    manager.close(project);
    return passed;
}

// Deleting a Bottom listed above the one on screen moves the shown Bottom up
// one place. Its rows must follow it, or an edit lands on the next Bottom.
bool runDeleteEarlierBottomTest(MainWindow& window, const QString& directory)
{
    bool passed = true;
    const auto check = [&passed](bool condition, const QString& message) {
        if (!condition) { qCritical().noquote() << message; passed = false; }
        return condition;
    };
    const auto settle = []() {
        for (int i = 0; i < 5; ++i) {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QApplication::processEvents();
        }
    };

    const QString source = QFileInfo(qEnvironmentVariable("DISSCO_TEST_PROJECT"))
                               .dir().filePath("roundtrip_notation_marks.dissco");
    const QString filename = QDir(directory).filePath("delete_earlier_bottom.dissco");
    if (!check(QFile::copy(source, filename), "Cannot copy " + source)) return false;
    QFile::setPermissions(filename, QFile::ReadOwner | QFile::WriteOwner);

    ProjectManager& manager = *Inst::get_project_manager();
    auto* project = manager.open(filename);
    if (!check(project && manager.bottomevents().size() == 1,
               "The mark table project must open with one Bottom"))
        return false;
    // n1 is used by Top; n2, n3 and n4 are unused copies with the same marks.
    for (const char* name : {"n2", "n3", "n4"}) {
        BottomEvent copy = manager.bottomevents()[0];
        copy.event.name = QString::fromLatin1(name);
        manager.bottomevents() << copy;
    }
    const QString staccato = manager.bottomevents()[0].extra_info.notation_marks[1]
                                 .default_on_chance;
    {
        ProjectView view(&window, filename);
        window.show();
        view.showAttributes("Bottom", 2);  // n3
        settle();
        view.deleteEvent("Bottom", 1);     // n2: n3 moves up to place 1
        settle();
        auto* page = window.findChild<EventAttributesViewController*>();
        const QList<Modifiers*> rows = page ? page->findChildren<Modifiers*>()
                                            : QList<Modifiers*>();
        if (check(rows.size() == 3, QString("n3 must still show 3 mark rows, shows %1")
                                        .arg(rows.size()))) {
            // Row 2 is staccato (0.0004, shown as 0.0%): typing 0 must store
            // 0, and count as a change at once, so that quitting right away
            // asks to save. Row 3 is tenuto: typing 30,5 key by key, as where
            // the decimal sign is a comma, must store 30.5%.
            manager.modified() = false;
            typeInto(rows[1]->findChild<QDoubleSpinBox*>("defaultChanceSpin"), "0");
            check(manager.modified(), "Typing 0 over 0.0% must mark the project as changed");
            auto* tenuto = rows[2]->findChild<QDoubleSpinBox*>("defaultChanceSpin");
            tenuto->setLocale(QLocale(QLocale::French, QLocale::France));
            typeInto(tenuto, "30,5");
            settle();
        }
        view.showAttributes("Top", 0);
        settle();
        check(view.save(), "Cannot save after deleting n2");
    }
    manager.close(project);

    project = manager.open(filename);
    if (!check(project != nullptr, "Cannot reopen the project after deleting n2")) return false;
    QStringList names;
    for (const BottomEvent& bottom : manager.bottomevents())
        names << bottom.event.name;
    if (check(names == QStringList({"n1", "n3", "n4"}),
              "After deleting n2 the Bottoms must be n1, n3, n4, are: " + names.join(", "))) {
        const QList<Modifier>& n3 = manager.bottomevents()[1].extra_info.notation_marks;
        const QList<Modifier>& n4 = manager.bottomevents()[2].extra_info.notation_marks;
        check(n3[1].default_on_chance == "0", "The 0 typed on n3's staccato row must be saved "
                                              "on n3, n3 has: " + n3[1].default_on_chance);
        check(n3[2].default_on_chance == "0.305", "The 30,5 typed on n3's tenuto row must be "
                                                  "saved on n3, n3 has: " + n3[2].default_on_chance);
        check(n4[1].default_on_chance == staccato && n4[2].default_on_chance == "1",
              "n4 must keep staccato " + staccato + " and tenuto 1, has: "
                  + n4[1].default_on_chance + " and " + n4[2].default_on_chance);
    }
    manager.close(project);
    return passed;
}

int runNotationMarksTest()
{
    bool passed = true;
    const auto check = [&passed](bool condition, const QString& message) {
        if (!condition) { qCritical().noquote() << message; passed = false; }
        return condition;
    };

    QTemporaryDir directory;
    const QString filename = directory.filePath("notation_marks.dissco");
    if (!check(QFile::copy(qEnvironmentVariable("DISSCO_TEST_PROJECT"), filename),
               "Cannot copy the test project")) return 1;
    QFile::setPermissions(filename, QFile::ReadOwner | QFile::WriteOwner);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    MainWindow window(Inst::instance());
    ProjectManager& manager = *Inst::get_project_manager();
    auto* project = manager.open(filename);
    if (!check(project && manager.noteevents().size() == 1,
               "The test project must open with one Note object"))
        return 1;

    const auto settle = []() {
        for (int i = 0; i < 5; ++i) {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QApplication::processEvents();
        }
    };
    // Optional: save the page for a visual check.
    const QString screenshotDir = qEnvironmentVariable("DISSCO_TEST_SCREENSHOT_DIR");
    const auto snapshot = [&](const char* name) {
        if (screenshotDir.isEmpty())
            return;
        settle();
        auto* events = window.findChild<QScrollArea*>("eventsScrollArea");
        check(events && events->widget()->grab().save(
                  screenshotDir + "/" + name + ".png"),
              "Cannot save the event page rendering");
    };

    {
        ProjectView view(&window, filename);
        window.resize(1100, 1000);
        window.show();

        // An older project may list marks in another order than the page.
        // Only looking at the Note object must not reorder them.
        manager.noteevents()[0].note_info.modifiers = {"staccato", "accent"};
        manager.modified() = false;
        view.showAttributes("Note", 0);
        settle();
        view.showAttributes("Top", 0);
        settle();
        check(manager.noteevents()[0].note_info.modifiers
                  == QStringList({"staccato", "accent"}),
              "Viewing a Note object must keep the order of its marks, now: "
                  + manager.noteevents()[0].note_info.modifiers.join(", "));
        check(!manager.modified(), "Viewing a Note object must not change the project");
        view.showAttributes("Note", 0);
        settle();

        auto* notePage = window.findChild<QWidget*>("notePage");
        if (!check(notePage != nullptr, "The Note page is missing"))
            return 1;
        const QList<QCheckBox*> boxes = notePage->findChildren<QCheckBox*>();
        QStringList shown;
        QStringList checked;
        for (QCheckBox* box : boxes) {
            shown << box->text();
            if (box->isChecked())
                checked << box->text();
        }
        QStringList expected;
        for (const auto& mark : dissco::notation_marks::kMarks)
            expected << QString::fromLatin1(mark.name.data(), qsizetype(mark.name.size()));
        check(shown == expected,
              "The Note page must offer exactly the marks CMOD prints, in its order.\n"
              "  expected: " + expected.join(", ") + "\n  shown:    " + shown.join(", "));
        const QStringList manual = lilyPondSections();
        QStringList sections;
        for (QGridLayout* grid : notePage->findChildren<QGridLayout*>()) {
            if (boxes.isEmpty() || grid->indexOf(boxes.first()) < 0)
                continue;
            for (int i = 0; i < grid->count(); ++i) {
                QWidget* item = grid->itemAt(i)->widget();
                if (auto* title = qobject_cast<QLabel*>(item))
                    sections << title->text() + ":";
                else if (auto* box = qobject_cast<QCheckBox*>(item); box && !sections.isEmpty())
                    sections.last() += " " + box->text();
            }
        }
        check(sections == manual,
              "The Note page must group the marks as LilyPond's manual does.\n  expected:\n    "
                  + manual.join("\n    ") + "\n  shown:\n    " + sections.join("\n    "));
        check(checked == QStringList({"accent", "staccato"}),
              "The Note page must show accent and staccato checked, shows: "
                  + checked.join(", "));
        snapshot("note_page");

        for (QCheckBox* box : boxes) {
            if (box->text() == "tenuto")
                box->setChecked(true);
        }
        check(view.save(), "Cannot save the test project");
    }
    manager.close(project);

    project = manager.open(filename);
    if (!check(project != nullptr, "Cannot reopen the saved project")) return 1;
    const QStringList saved = manager.noteevents()[0].note_info.modifiers;
    check(saved == QStringList({"staccato", "accent", "tenuto"}),
          "Checking tenuto must save it with the other marks, saved: " + saved.join(", "));
    manager.close(project);
    check(runMarkTableTest(window, directory.path(), screenshotDir),
          "The score mark table check failed");
    check(runDeleteEarlierBottomTest(window, directory.path()),
          "The check for deleting an earlier Bottom failed");
    check(runExceptionChanceTest(), "The check for an exception's chance failed");
    check(runMarkWithoutChanceTest(window, directory.path()),
          "The check for a mark without a chance failed");
    check(runUnreadableMarkSettingsTest(window, directory.path()),
          "The check for mark settings LASSIE can't read failed");
    check(runContradictingMarksTest(window, directory.path()),
          "The check for marks that contradict each other failed");
    check(runLongExceptionTest(), "The check for an exception with 38 earlier marks failed");
    return passed ? 0 : 1;
}
