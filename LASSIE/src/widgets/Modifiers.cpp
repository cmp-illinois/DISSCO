#include "Modifiers.hpp"

#include "../dialogs/FunctionGenerator.hpp"
#include "../dialogs/ModifierDetailsDialog.hpp"
#include "../dialogs/ModifierRulesDialog.hpp"
#include "../core/ModifierUsageQtAdapter.hpp"
#include "../inst.hpp"
#include "../ui/ui_Modifiers.h"
#include "ModifierUiPolicy.hpp"
#include "NoteModifierSelection.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QUuid>

#include <cmath>

namespace {

// Display order differs from the stable integer codes serialized for CMOD.
constexpr int modifierTypesByDisplayOrder[] = {0, 1, 2, 3, 7, 8, 4, 5, 6};
constexpr int modifierTypeCount =
    sizeof(modifierTypesByDisplayOrder) / sizeof(modifierTypesByDisplayOrder[0]);

QString normalizedChance(double percent)
{
    return QString::number(percent / 100.0, 'g', 15);
}

} // namespace

Modifiers::Modifiers(Eventtype eventType, unsigned eventIndex,
                     int modifierIndex, bool notationMark, QWidget* parent)
    : QFrame(parent),
      ui(new Ui::Modifiers),
      m_eventType(eventType),
      m_eventIndex(eventIndex),
      m_modifierIndex(modifierIndex),
      m_notationMark(notationMark)
{
    ui->setupUi(this);
    QSizePolicy rowPolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    rowPolicy.setHeightForWidth(true);
    setSizePolicy(rowPolicy);

    if (m_notationMark) {
        NoteModifierSelection::fillMarkChoices(ui->modifierType);
        ui->modifierType->setToolTip(
            tr("The score mark this row adds. Each mark can be listed once."));
        ui->parametersButton->hide();
    } else {
        for (int index = 0; index < modifierTypeCount; ++index)
            ui->modifierType->setItemData(index, modifierTypesByDisplayOrder[index]);
    }

    Modifier& modifier = backendModifier();
    if (modifier.instance_id.trimmed().isEmpty()) {
        modifier.instance_id =
            QUuid::createUuid().toString(QUuid::WithoutBraces);
    }

    connect(ui->modifierRemoveButton, &QPushButton::clicked,
            this, [this]() { emit deleteRequested(this); });
    connect(ui->moveUpButton, &QPushButton::clicked,
            this, [this]() { emit moveUpRequested(this); });
    connect(ui->moveDownButton, &QPushButton::clicked,
            this, [this]() { emit moveDownRequested(this); });
    connect(ui->parametersButton, &QPushButton::clicked,
            this, [this]() { openParameters(); });
    connect(ui->rulesButton, &QPushButton::clicked,
            this, [this]() { openRules(); });

    m_defaultEnvelopeButton = new QPushButton(this);
    m_defaultEnvelopeButton->setObjectName(
        QStringLiteral("defaultChanceEnvelopeButton"));
    m_defaultEnvelopeButton->setToolTip(
        m_notationMark
            ? tr("Make the Default ON chance change over time with an "
                 "envelope. It follows the timeline of the event that "
                 "contains this Bottom, read at each note's start (Per note) "
                 "or at the Bottom's start (Once per Bottom event).")
            : tr("Use an envelope so the Default ON chance changes over time. "
                 "It is read on the timeline of the event that contains the "
                 "Bottom: at each sound's start (Per sound) or at the Bottom's "
                 "start (Per bottom)."));
    m_defaultNumberButton = new QPushButton(tr("Use number"), this);
    m_defaultNumberButton->setObjectName(
        QStringLiteral("defaultChanceNumberButton"));
    m_defaultNumberButton->setToolTip(
        tr("Remove the envelope and use a fixed Default ON chance."));
    ui->defaultChanceLayout->addWidget(m_defaultEnvelopeButton);
    ui->defaultChanceLayout->addWidget(m_defaultNumberButton);
    connect(m_defaultEnvelopeButton, &QPushButton::clicked,
            this, [this]() { openDefaultOnEnvelope(); });
    connect(m_defaultNumberButton, &QPushButton::clicked,
            this, [this]() { useDefaultOnNumber(); });

    connect(ui->modifierType,
            QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) {
                if (m_notationMark) {
                    const QString mark =
                        ui->modifierType->currentData().toString();
                    if (!mark.isEmpty())
                        backendModifier().notation_mark = mark;
                } else {
                    const int type = currentModifierType();
                    if (type >= 0)
                        backendModifier().type = static_cast<unsigned>(type);
                    // DETUNE only applies to whole sounds: a modifier changed
                    // to DETUNE is set to SOUND. Its partial rows stay in memory
                    // if it is changed back. -- Tony Chai, 2026
                    if (type >= 0 && !ModifierUiPolicy::canApplyByPartial(type))
                        backendModifier().applyhow_flag = false;
                }
                updateRow();
                emit dataChanged();
            });
    connect(ui->defaultChanceSpin,
            QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, [this](double value) {
                backendModifier().default_on_chance =
                    normalizedChance(value);
                backendModifier().usage_metadata_needs_review = false;
                emit dataChanged();
            });
    // The box shows one decimal, so a chance such as 0.0004 shows as 0.0%.
    // Typing 0 there changes no value and valueChanged stays silent, so a
    // typed chance is also stored when editing ends or the row is saved. The
    // project counts as changed from the first key, so quitting asks to save.
    if (auto* edit = ui->defaultChanceSpin->findChild<QLineEdit*>()) {
        connect(edit, &QLineEdit::textEdited, this, [this]() {
            m_chanceTyped = true;
            emit dataChanged();
        });
    }
    connect(ui->defaultChanceSpin, &QAbstractSpinBox::editingFinished,
            this, [this]() {
                if (storeTypedChance())
                    emit dataChanged();
            });

    updateRow();
}

QList<Modifier>& Modifiers::backendModifierList()
{
    ProjectManager* projectManager = Inst::get_project_manager();
    if (m_eventType == top)
        return projectManager->topevent().modifiers;
    if (m_eventType == high)
        return projectManager->highevents()[m_eventIndex].modifiers;
    if (m_eventType == mid)
        return projectManager->midevents()[m_eventIndex].modifiers;
    if (m_eventType == low)
        return projectManager->lowevents()[m_eventIndex].modifiers;
    ExtraInfo& extraInfo = projectManager->bottomevents()[m_eventIndex].extra_info;
    return m_notationMark ? extraInfo.notation_marks : extraInfo.modifiers;
}

Modifier& Modifiers::backendModifier()
{
    return backendModifierList()[m_modifierIndex];
}

int Modifiers::currentModifierType() const
{
    bool valid = false;
    const int type = ui->modifierType->currentData().toInt(&valid);
    return valid ? type : -1;
}

void Modifiers::setModifierIndex(int modifierIndex)
{
    m_modifierIndex = modifierIndex;
    updateRow();
}

void Modifiers::refresh()
{
    updateRow();
}

void Modifiers::saveModifierToBackend()
{
    // Default ON is stored only when the user edits it. The box shows one
    // decimal of a percent, so writing it back unedited would round a chance
    // such as 0.0004 to 0.
    const int type = m_notationMark ? -1 : currentModifierType();
    if (type >= 0)
        backendModifier().type = static_cast<unsigned>(type);
    storeTypedChance();
}

// Stores the number typed in the Default ON box, if any. Returns whether
// the stored chance changed.
bool Modifiers::storeTypedChance()
{
    if (!m_chanceTyped)
        return false;
    m_chanceTyped = false;
    const QString chance = normalizedChance(ui->defaultChanceSpin->value());
    Modifier& modifier = backendModifier();
    if (!modifier.default_on_envelope.isEmpty() || modifier.default_on_chance == chance)
        return false;
    modifier.default_on_chance = chance;
    modifier.usage_metadata_needs_review = false;
    return true;
}

void Modifiers::updateRow()
{
    const Modifier& modifier = backendModifier();

    ui->orderLabel->setText(QStringLiteral("%1.").arg(m_modifierIndex + 1));
    ui->moveUpButton->setEnabled(m_modifierIndex > 0);
    ui->moveDownButton->setEnabled(
        m_modifierIndex + 1 < backendModifierList().size());

    {
        const QSignalBlocker blocker(ui->modifierType);
        if (m_notationMark) {
            QStringList usedElsewhere;
            const QList<Modifier>& marks = backendModifierList();
            for (int index = 0; index < marks.size(); ++index) {
                if (index != m_modifierIndex)
                    usedElsewhere.append(marks[index].notation_mark);
            }
            NoteModifierSelection::setMarksInUse(ui->modifierType,
                                                 usedElsewhere);
            ui->modifierType->setCurrentIndex(
                ui->modifierType->findData(modifier.notation_mark));
        } else {
            ui->modifierType->setCurrentIndex(
                ui->modifierType->findData(static_cast<int>(modifier.type)));
        }
    }

    // A number typed but not yet stored is kept, not overwritten.
    storeTypedChance();
    bool validChance = false;
    const double chance = modifier.default_on_chance.toDouble(&validChance);
    {
        const QSignalBlocker blocker(ui->defaultChanceSpin);
        ui->defaultChanceSpin->setValue(
            validChance ? chance * 100.0 : 100.0);
    }
    const bool hasEnvelope =
        !modifier.default_on_envelope.trimmed().isEmpty();
    ui->defaultChanceSpin->setVisible(!hasEnvelope);
    m_defaultEnvelopeButton->setText(
        hasEnvelope ? tr("Edit envelope...") : tr("Envelope..."));
    m_defaultNumberButton->setVisible(hasEnvelope);

    updateRulesButton();

    const QString chanceTip = m_notationMark
        ? tr("The chance of this mark. Exceptions can change it.")
        : tr("The chance of this modifier. Exceptions can change it.")
            + (modifier.applyhow_flag
                   ? tr(" Each partial then also uses its own Probability.")
                   : QString());
    ui->defaultChanceLabel->setToolTip(chanceTip);
    ui->defaultChanceSpin->setToolTip(chanceTip);

    if (m_notationMark)
        return;
    ui->parametersButton->setText(tr("Parameters..."));
    ui->parametersButton->setToolTip(
        tr("Edit Apply To, Magnitude, Rate, Width, Detune, and partial "
           "values for %1.")
            .arg(ModifierUiPolicy::displayName(modifier)));
}

void Modifiers::setOverallChance(std::optional<double> chance)
{
    m_overallChance = chance;
    updateRulesButton();
}

void Modifiers::updateRulesButton()
{
    const int ruleCount = backendModifier().rules.size();
    const QList<Modifier>& rows = backendModifierList();
    const QList<int> contradicting =
        earlierContradictingMarks(rows, m_modifierIndex);
    // Short, so the row still fits in a narrow window.
    QString text = tr("No exceptions");
    if (ruleCount > 0)
        text = tr("%1 exception%2")
                   .arg(ruleCount)
                   .arg(ruleCount == 1 ? QString() : QStringLiteral("s"));
    else if (contradicting.size() == 1)
        text = tr("Not with row %1").arg(contradicting.first() + 1);
    else if (!contradicting.isEmpty())
        text = tr("Not with %1 rows").arg(contradicting.size());
    QString tip = m_notationMark
        ? tr("Make this mark's chance depend on marks earlier in the list, "
             "for example no tenuto when staccato is ON.")
        : tr("Make this modifier's chance depend on modifiers earlier in the "
             "list, for example no VIBRATO when TREMOLO is ON.");
    QStringList reasons;
    if (!contradicting.isEmpty()) {
        QStringList names;
        for (const int row : contradicting)
            names.append(rows[row].notation_mark);
        reasons << tr("This mark is OFF when %1 is ON. They cannot share a "
                      "note, and whichever is listed higher stays.")
                       .arg(names.join(tr(" or ")));
    }
    if ((ruleCount > 0 || !contradicting.isEmpty()) && m_overallChance) {
        const QString chance =
            QString::number(std::round(*m_overallChance * 1000.0) / 10.0);
        text += tr(" → %1%").arg(chance);
        reasons << (ruleCount > 0
            ? tr("With its exceptions, this row is ON %1% of the time.")
            : tr("Overall, this mark is ON %1% of the time.")).arg(chance);
    }
    if (!reasons.isEmpty())
        tip = reasons.join(QLatin1Char(' '));
    ui->rulesButton->setText(text);
    ui->rulesButton->setToolTip(tip);
}

void Modifiers::openParameters()
{
    ModifierDetailsDialog dialog(
        backendModifier(), m_eventType, m_eventIndex, this);
    if (dialog.exec() != QDialog::Accepted)
        return;

    backendModifier() = dialog.resultModifier();
    updateRow();
    emit dataChanged();
}

void Modifiers::openDefaultOnEnvelope()
{
    // Notes have no partials, so CMOD refuses CURRENT_PARTIAL_NUM in a mark's
    // envelope.
    QList<CMODFunction> excluded;
    if (m_notationMark)
        excluded << CMODFunction::function_staticCURRENT_PARTIAL_NUM;
    FunctionGenerator generator(this, FunctionReturnType::functionReturnENV,
                                backendModifier().default_on_envelope, excluded);
    if (generator.exec() != QDialog::Accepted)
        return;
    const QString envelope = generator.getResultString().trimmed();
    if (envelope.isEmpty())
        return;

    backendModifier().default_on_envelope = envelope;
    backendModifier().usage_metadata_needs_review = false;
    updateRow();
    emit dataChanged();
}

void Modifiers::useDefaultOnNumber()
{
    backendModifier().default_on_envelope.clear();
    updateRow();
    emit dataChanged();
}

void Modifiers::openRules()
{
    QList<Modifier> earlier;
    const QList<Modifier>& modifiers = backendModifierList();
    for (int index = 0; index < m_modifierIndex; ++index)
        earlier.append(modifiers[index]);

    ModifierRulesDialog dialog(backendModifier(), earlier, this);
    if (dialog.exec() != QDialog::Accepted)
        return;

    backendModifier().rules = dialog.resultRules();
    backendModifier().usage_metadata_needs_review = false;
    updateRow();
    emit dataChanged();
}

Modifiers::~Modifiers()
{
    delete ui;
}
