#include "NoteModifierSelection.hpp"

#include <NotationMarks.hpp>

#include <QCheckBox>
#include <QCoreApplication>
#include <QFont>
#include <QGridLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace NoteModifierSelection {

namespace {

QString groupTitle(dissco::notation_marks::Group group)
{
    using Group = dissco::notation_marks::Group;
    switch (group) {
    case Group::Articulation:
        return QCoreApplication::translate("NoteModifierSelection", "Articulations");
    case Group::Ornament:
        return QCoreApplication::translate("NoteModifierSelection", "Ornaments");
    case Group::Fermata:
        return QCoreApplication::translate("NoteModifierSelection", "Fermatas");
    case Group::InstrumentTechnique:
        return QCoreApplication::translate("NoteModifierSelection", "Playing techniques");
    case Group::Pedal:
        return QCoreApplication::translate("NoteModifierSelection", "Organ pedal");
    case Group::Repeat:
        return QCoreApplication::translate("NoteModifierSelection", "Repeat signs");
    }
    return {};
}

constexpr int kColumns = 4;

} // namespace

QList<QCheckBox*> build(QVBoxLayout* layout, QWidget* parent)
{
    // One grid for every group, so the columns line up from group to group.
    auto* grid = new QGridLayout;
    layout->addLayout(grid);
    QList<QCheckBox*> checkBoxes;
    int row = -1;
    int column = kColumns;
    bool first = true;
    dissco::notation_marks::Group currentGroup{};
    for (const auto& mark : dissco::notation_marks::kMarks) {
        if (first || mark.group != currentGroup) {
            auto* title = new QLabel(groupTitle(mark.group), parent);
            QFont font = title->font();
            font.setBold(true);
            title->setFont(font);
            if (!first)
                title->setContentsMargins(0, 6, 0, 0);
            grid->addWidget(title, ++row, 0, 1, kColumns);
            first = false;
            currentGroup = mark.group;
            column = kColumns;
        }
        if (column == kColumns) {
            ++row;
            column = 0;
        }
        auto* checkBox = new QCheckBox(
            QString::fromLatin1(mark.name.data(), qsizetype(mark.name.size())),
            parent);
        grid->addWidget(checkBox, row, column++);
        checkBoxes.append(checkBox);
    }
    return checkBoxes;
}

QStringList save(
    const QStringList& existingModifiers,
    const QList<QCheckBox*>& checkBoxes)
{
    QStringList shownMarks;
    QStringList checkedMarks;
    for (QCheckBox* checkBox : checkBoxes) {
        shownMarks.append(checkBox->text());
        if (checkBox->isChecked())
            checkedMarks.append(checkBox->text());
    }

    // Keep the saved order of the marks that are still there (the page lists
    // marks by group, older projects in another order), so that only looking
    // at a Note object doesn't change it. Values the page cannot show stay
    // as well. Newly checked marks follow, in page order.
    QStringList result;
    for (const QString& mark : existingModifiers) {
        if ((!shownMarks.contains(mark) || checkedMarks.contains(mark))
            && !result.contains(mark)) {
            result.append(mark);
        }
    }
    for (const QString& mark : checkedMarks) {
        if (!result.contains(mark))
            result.append(mark);
    }
    return result;
}

void load(
    const QStringList& modifiers,
    const QList<QCheckBox*>& checkBoxes)
{
    for (QCheckBox* checkBox : checkBoxes) {
        const QSignalBlocker blocker(checkBox);
        checkBox->setChecked(modifiers.contains(checkBox->text()));
    }
}

} // namespace NoteModifierSelection
