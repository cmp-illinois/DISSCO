// The score marks LASSIE offers come from DISSCO::NotationMarks, the list
// CMOD prints from, so LASSIE never offers a mark that cannot be printed.
#include "NotationMarksTest.hpp"

#include "../src/core/project_struct.hpp"
#include "../src/widgets/ProjectViewController.hpp"
#include "../src/windows/MainWindow.hpp"

#include <NotationMarks.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QGridLayout>
#include <QLabel>
#include <QDebug>
#include <QScrollArea>
#include <QSettings>
#include <QTemporaryDir>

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
        // The page follows LilyPond's "List of articulations"
        // (https://lilypond.org/doc/v2.24/Documentation/notation/list-of-articulations):
        // its section headings, in its order, each with the marks DISSCO
        // prints from that section in the manual's order. Keep it that way
        // rather than regrouping the marks.
        const QStringList manual = {
            "Articulation scripts: accent espressivo marcato portato staccatissimo staccato "
            "tenuto",
            "Ornament scripts: prall prallup pralldown upprall downprall prallprall lineprall "
            "prallmordent mordent upmordent downmordent trill turn reverseturn",
            "Fermata scripts: shortfermata fermata longfermata verylongfermata",
            "Instrument-specific scripts: upbow downbow flageolet open halfopen lheel rheel ltoe "
            "rtoe snappizzicato stopped",
            "Repeat sign scripts: segno coda varcoda",
        };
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
    return passed ? 0 : 1;
}
