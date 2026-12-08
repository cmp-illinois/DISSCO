// The score marks LASSIE offers come from DISSCO::NotationMarks, the list
// CMOD prints from, so LASSIE never offers a mark that cannot be printed.
#include "NotationMarksTest.hpp"

#include "../src/core/project_struct.hpp"
#include "../src/widgets/EventAttributesViewController.hpp"
#include "../src/widgets/Modifiers.hpp"
#include "../src/widgets/ProjectViewController.hpp"
#include "../src/windows/MainWindow.hpp"

#include <NotationMarks.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QDir>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardItemModel>
#include <QSettings>
#include <QTemporaryDir>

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
                                            : Qt::Key_Period;
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, QString(character));
        QApplication::sendEvent(box, &press);
        QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, QString(character));
        QApplication::sendEvent(box, &release);
        QApplication::processEvents();
    }
}

} // namespace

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
        auto* summary = window.findChild<QLabel*>("modifierUsageSummaryLabel");
        auto* spa = window.findChild<QWidget*>("spaEntry");
        if (!check(page && label && add && scope && summary && spa,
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
        check(summary->text().contains("3 mark(s), 1 exception(s)"),
              "The summary must count marks: " + summary->text());
        if (!screenshotDir.isEmpty()) {
            settle();
            window.findChild<QScrollArea*>("eventsScrollArea")->widget()->grab().save(
                screenshotDir + "/mark_table.png");
        }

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
            // 0. Row 3 is tenuto: typing 30.5 key by key must store 30.5%.
            typeInto(rows[1]->findChild<QDoubleSpinBox*>("defaultChanceSpin"), "0");
            typeInto(rows[2]->findChild<QDoubleSpinBox*>("defaultChanceSpin"), "30.5");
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
        check(n3[2].default_on_chance == "0.305", "The 30.5 typed on n3's tenuto row must be "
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
    return passed ? 0 : 1;
}
