#include "NoteModifierSelection.hpp"

#include <NotationMarks.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QFont>
#include <QGridLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QVBoxLayout>

namespace NoteModifierSelection {

namespace {

QString groupTitle(dissco::notation_marks::Group group)
{
    const std::string_view heading = dissco::notation_marks::heading(group);
    return QString::fromLatin1(heading.data(), qsizetype(heading.size()));
}

constexpr int kColumns = 4;

} // namespace

void fillMarkChoices(QComboBox* combo)
{
    auto* model = new QStandardItemModel(combo);
    bool first = true;
    dissco::notation_marks::Group currentGroup{};
    for (const auto& mark : dissco::notation_marks::kMarks) {
        if (first || mark.group != currentGroup) {
            auto* title = new QStandardItem(groupTitle(mark.group));
            title->setFlags(Qt::NoItemFlags);
            QFont font = combo->font();
            font.setBold(true);
            title->setFont(font);
            model->appendRow(title);
            first = false;
            currentGroup = mark.group;
        }
        const QString name = QString::fromUtf8(mark.name.data(),
                                               static_cast<qsizetype>(mark.name.size()));
        auto* item = new QStandardItem(name);
        item->setData(name, Qt::UserRole);
        model->appendRow(item);
    }
    combo->setModel(model);
}

void setMarksInUse(QComboBox* combo, const QStringList& usedElsewhere)
{
    auto* model = qobject_cast<QStandardItemModel*>(combo->model());
    if (!model)
        return;
    for (int row = 0; row < model->rowCount(); ++row) {
        QStandardItem* item = model->item(row);
        const QString name = item->data(Qt::UserRole).toString();
        if (name.isEmpty())
            continue;  // a group title
        item->setEnabled(!usedElsewhere.contains(name));
    }
}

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
