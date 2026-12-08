#ifndef NOTEMODIFIERSELECTION_HPP
#define NOTEMODIFIERSELECTION_HPP

#include <QList>
#include <QStringList>

class QCheckBox;
class QVBoxLayout;
class QWidget;

namespace NoteModifierSelection {

// Adds one checkbox per score mark in DISSCO::NotationMarks to layout, under
// a title for each group. Each checkbox's text is the mark's name.
QList<QCheckBox*> build(QVBoxLayout* layout, QWidget* parent);

QStringList save(
    const QStringList& existingModifiers,
    const QList<QCheckBox*>& checkBoxes);

void load(
    const QStringList& modifiers,
    const QList<QCheckBox*>& checkBoxes);

} // namespace NoteModifierSelection

#endif // NOTEMODIFIERSELECTION_HPP
