#include "ModifierRulesDialog.hpp"

#include "../core/ModifierUsageQtAdapter.hpp"
#include "../widgets/ModifierUiPolicy.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHash>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStringList>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QString modifierLabel(const Modifier& modifier, int oneBasedPosition)
{
    return QObject::tr("%1 (%2)")
        .arg(ModifierUiPolicy::displayName(modifier))
        .arg(oneBasedPosition);
}

QString normalizedChance(double percent)
{
    return QString::number(percent / 100.0, 'g', 15);
}

class RuleEditDialog : public QDialog
{
public:
    RuleEditDialog(const QList<Modifier>& earlierModifiers,
                   const ModifierChanceRule* existing,
                   bool marks,
                   QWidget* parent)
        : QDialog(parent),
          m_marks(marks)
    {
        setWindowTitle(existing
            ? tr("Edit conditional exception")
            : tr("Add conditional exception"));
        setModal(true);

        auto* root = new QVBoxLayout(this);
        auto* explanation = new QLabel(
            marks
                ? tr("Choose only the earlier marks that matter; Any ignores "
                     "that mark. When the earlier marks are as chosen, this "
                     "mark uses the ON chance below instead of its Default ON.")
                : tr("Choose only the earlier states that matter; Any ignores "
                     "that modifier. When the selected context occurs, the "
                     "target uses the ON chance below instead of its default."),
            this);
        explanation->setWordWrap(true);
        root->addWidget(explanation);

        // Up to 38 earlier marks: the list scrolls, so the chance and the
        // buttons below it stay on the screen.
        auto* conditions = new QWidget;
        auto* conditionForm = new QFormLayout(conditions);
        QList<ModifierCondition> unmatched =
            existing ? existing->conditions : QList<ModifierCondition>{};
        const auto addState = [&](const QString& label, QString modifierId) {
            auto* state = new QComboBox(this);
            state->addItem(tr("Any"));
            state->addItem(tr("ON"), true);
            state->addItem(tr("OFF"), false);
            for (qsizetype i = 0; i < unmatched.size(); ++i) {
                if (unmatched[i].modifier_id != modifierId)
                    continue;
                const ModifierCondition condition = unmatched.takeAt(i);
                if (condition.unreadable_state) {
                    // Stays as written unless the user chooses another state
                    state->addItem(tr("\"%1\" (not ON or OFF)")
                                       .arg(*condition.unreadable_state));
                    state->setCurrentIndex(3);
                } else {
                    state->setCurrentIndex(condition.required_on ? 1 : 2);
                }
                m_existing[state] = condition;
                break;
            }
            conditionForm->addRow(label + QLatin1Char(':'), state);
            m_stateCombos.append(state);
            m_modifierIds.append(modifierId);
        };
        for (int index = 0; index < earlierModifiers.size(); ++index)
            addState(modifierLabel(earlierModifiers[index], index + 1),
                     earlierModifiers[index].instance_id);
        // Conditions on a row that is not there (a file written by hand):
        // leaving them out would make the exception apply more often
        while (!unmatched.isEmpty())
            addState(marks ? tr("Missing mark") : tr("Missing modifier"),
                     unmatched.first().modifier_id);
        auto* scroll = new QScrollArea(this);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setWidget(conditions);
        scroll->setMinimumWidth(conditions->sizeHint().width()
                                + scroll->verticalScrollBar()->sizeHint().width());
        root->addWidget(scroll, 1);

        auto* form = new QFormLayout;
        m_chanceSpin = new QDoubleSpinBox(this);
        m_chanceSpin->setRange(0.0, 100.0);
        m_chanceSpin->setDecimals(1);
        m_chanceSpin->setSingleStep(1.0);
        m_chanceSpin->setSuffix(QStringLiteral("%"));
        m_chanceSpin->setValue(existing
            ? existing->on_chance.toDouble() * 100.0
            : 50.0);
        form->addRow(tr("Use ON chance:"), m_chanceSpin);
        // The box shows one decimal, so a chance such as 0.0004 shows as
        // 0.0%. Until the user edits the box, the chance is kept as written.
        bool valid = false;
        const double chance = existing ? existing->on_chance.toDouble(&valid) : 0.0;
        if (valid && chance >= 0.0 && chance <= 1.0)
            m_uneditedChance = existing->on_chance;
        connect(m_chanceSpin, &QDoubleSpinBox::valueChanged,
                this, [this]() { m_uneditedChance.clear(); });
        // Typing 0 over 0.0% changes no value, but is an edit too.
        if (auto* edit = m_chanceSpin->findChild<QLineEdit*>()) {
            connect(edit, &QLineEdit::textEdited,
                    this, [this]() { m_uneditedChance.clear(); });
        }
        root->addLayout(form);

        auto* buttons = new QDialogButtonBox(
            QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        connect(buttons, &QDialogButtonBox::accepted,
                this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected,
                this, &QDialog::reject);
        root->addWidget(buttons);
    }

    ModifierChanceRule resultRule() const
    {
        ModifierChanceRule rule;
        rule.on_chance = m_uneditedChance.isEmpty()
            ? normalizedChance(m_chanceSpin->value())
            : m_uneditedChance;
        for (int index = 0; index < m_stateCombos.size(); ++index) {
            const QComboBox* state = m_stateCombos[index];
            if (state->currentIndex() == 0)
                continue;
            ModifierCondition condition;
            condition.modifier_id = m_modifierIds[index];
            if (state->currentIndex() == 3)
                condition = m_existing[state];
            else
                condition.required_on = state->currentData().toBool();
            rule.conditions.append(condition);
        }
        return rule;
    }

protected:
    void accept() override
    {
        for (QComboBox* state : m_stateCombos) {
            if (state->currentIndex() != 0) {
                QDialog::accept();
                return;
            }
        }
        QMessageBox::warning(
            this, tr("Condition required"),
            m_marks ? tr("Choose ON or OFF for at least one earlier mark.")
                    : tr("Choose ON or OFF for at least one earlier modifier."));
    }

private:
    bool m_marks = false;
    // One box per condition the exception can have, and the ID of the
    // modifier it is about.
    QList<QComboBox*> m_stateCombos;
    QStringList m_modifierIds;
    QHash<const QComboBox*, ModifierCondition> m_existing;
    QDoubleSpinBox* m_chanceSpin = nullptr;
    // The exception's chance as it was opened; empty once it is edited.
    QString m_uneditedChance;
};

} // namespace

ModifierRulesDialog::ModifierRulesDialog(
    const Modifier& target,
    const QList<Modifier>& earlierModifiers,
    QWidget* parent)
    : QDialog(parent),
      m_earlierModifiers(earlierModifiers),
      m_rules(target.rules),
      m_marks(!target.notation_mark.isEmpty())
{
    setWindowTitle((m_marks ? tr("Exceptions for %1")
                            : tr("%1 conditional exceptions"))
        .arg(ModifierUiPolicy::displayName(target)));
    setModal(true);
    resize(680, 360);

    auto* root = new QVBoxLayout(this);
    m_explanation = new QLabel(this);
    m_explanation->setWordWrap(true);
    root->addWidget(m_explanation);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(2);
    m_table->setHorizontalHeaderLabels(
        {m_marks ? tr("When earlier marks are") : tr("Earlier modifier context"),
         tr("Use ON chance")});
    m_table->horizontalHeader()->setSectionResizeMode(
        0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(
        1, QHeaderView::ResizeToContents);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(m_table);

    auto* actionRow = new QHBoxLayout;
    m_addButton = new QPushButton(tr("+ Add exception"), this);
    m_editButton = new QPushButton(tr("Edit"), this);
    m_removeButton = new QPushButton(tr("Remove"), this);
    actionRow->addWidget(m_addButton);
    actionRow->addWidget(m_editButton);
    actionRow->addWidget(m_removeButton);
    actionRow->addStretch();
    root->addLayout(actionRow);

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted,
            this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected,
            this, &QDialog::reject);
    root->addWidget(buttons);

    connect(m_addButton, &QPushButton::clicked,
            this, [this]() { addRule(); });
    connect(m_editButton, &QPushButton::clicked,
            this, [this]() { editSelectedRule(); });
    connect(m_removeButton, &QPushButton::clicked,
            this, [this]() { removeSelectedRule(); });
    connect(m_table, &QTableWidget::cellDoubleClicked,
            this, [this](int, int) { editSelectedRule(); });
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() {
        const bool selected = selectedRuleIndex() >= 0;
        m_editButton->setEnabled(selected);
        m_removeButton->setEnabled(selected);
    });

    if (m_earlierModifiers.isEmpty()) {
        m_explanation->setText(
            m_marks
                ? tr("This mark is checked first, so there are no earlier "
                     "marks to depend on. It always uses its Default ON chance.")
                : tr("This modifier is evaluated first, so it has no earlier "
                     "modifier context and always uses its Default ON chance."));
        m_addButton->setEnabled(false);
    } else {
        m_explanation->setText(
            m_marks
                ? tr("Default ON is the chance used when no exception "
                     "applies. Add an exception only where a different "
                     "chance is needed.")
                : tr("Default ON chance is the fallback. Add only contexts "
                     "that should use a different chance."));
        QStringList contradicting;
        const QList<Modifier> rows = earlierModifiers + QList<Modifier>{target};
        for (const int row :
             earlierContradictingMarks(rows, earlierModifiers.size()))
            contradicting.append(rows[row].notation_mark);
        if (!contradicting.isEmpty()) {
            m_explanation->setText(
                m_explanation->text() + QLatin1Char(' ')
                + tr("When %1 is ON, this mark stays OFF, even if an "
                     "exception applies.")
                      .arg(contradicting.join(tr(" or "))));
        }
    }

    rebuildTable();
}

void ModifierRulesDialog::accept()
{
    for (int index = 0; index < m_rules.size(); ++index) {
        if (m_rules[index].conditions.isEmpty()) {
            QMessageBox::warning(
                this, tr("Condition required"),
                m_marks ? tr("Every exception must depend on at least one "
                             "earlier mark.")
                        : tr("Every exception must depend on at least one "
                             "earlier modifier."));
            return;
        }
        if (hasDuplicateContext(m_rules[index], index)
            || hasAmbiguousContext(m_rules[index], index)) {
            QMessageBox::warning(
                this, tr("Overlapping exceptions"),
                tr("Two exceptions can match the same earlier state with "
                   "equal specificity. Edit or remove one before saving."));
            return;
        }
    }
    QDialog::accept();
}

void ModifierRulesDialog::rebuildTable()
{
    m_table->setRowCount(m_rules.size());
    for (int row = 0; row < m_rules.size(); ++row) {
        m_table->setItem(
            row, 0, new QTableWidgetItem(conditionSummary(m_rules[row])));
        bool valid = false;
        const double chance = m_rules[row].on_chance.toDouble(&valid);
        const QString chanceText = valid
            ? QStringLiteral("%1%").arg(chance * 100.0, 0, 'f', 1)
            : tr("Invalid");
        m_table->setItem(row, 1, new QTableWidgetItem(chanceText));
    }

    const bool selected = selectedRuleIndex() >= 0;
    m_editButton->setEnabled(selected);
    m_removeButton->setEnabled(selected);
}

void ModifierRulesDialog::addRule()
{
    RuleEditDialog dialog(m_earlierModifiers, nullptr, m_marks, this);
    if (dialog.exec() != QDialog::Accepted)
        return;

    const ModifierChanceRule rule = dialog.resultRule();
    if (hasDuplicateContext(rule)) {
        QMessageBox::warning(
            this, tr("Duplicate context"),
            m_marks ? tr("An exception already exists for these earlier marks.")
                    : tr("An exception already exists for this earlier modifier context."));
        return;
    }
    if (hasAmbiguousContext(rule)) {
        QMessageBox::warning(
            this, tr("Overlapping context"),
            tr("This exception can match at the same time as another "
               "exception with the same number of conditions. Add another "
               "ON/OFF condition so only one of them can match."));
        return;
    }
    m_rules.append(rule);
    rebuildTable();
    m_table->selectRow(m_rules.size() - 1);
}

void ModifierRulesDialog::editSelectedRule()
{
    const int row = selectedRuleIndex();
    if (row < 0)
        return;

    RuleEditDialog dialog(m_earlierModifiers, &m_rules[row], m_marks, this);
    if (dialog.exec() != QDialog::Accepted)
        return;

    const ModifierChanceRule rule = dialog.resultRule();
    if (hasDuplicateContext(rule, row)) {
        QMessageBox::warning(
            this, tr("Duplicate context"),
            m_marks ? tr("An exception already exists for these earlier marks.")
                    : tr("An exception already exists for this earlier modifier context."));
        return;
    }
    if (hasAmbiguousContext(rule, row)) {
        QMessageBox::warning(
            this, tr("Overlapping context"),
            tr("This exception can match at the same time as another "
               "exception with the same number of conditions. Add another "
               "ON/OFF condition so only one of them can match."));
        return;
    }
    m_rules[row] = rule;
    rebuildTable();
    m_table->selectRow(row);
}

void ModifierRulesDialog::removeSelectedRule()
{
    const int row = selectedRuleIndex();
    if (row < 0)
        return;
    m_rules.removeAt(row);
    rebuildTable();
}

QString ModifierRulesDialog::conditionSummary(
    const ModifierChanceRule& rule) const
{
    QStringList parts;
    for (const ModifierCondition& condition : rule.conditions) {
        QString label = condition.modifier_id;
        for (int index = 0; index < m_earlierModifiers.size(); ++index) {
            if (m_earlierModifiers[index].instance_id
                == condition.modifier_id) {
                label = modifierLabel(m_earlierModifiers[index], index + 1);
                break;
            }
        }
        parts.append(condition.unreadable_state
            ? tr("%1 is neither ON nor OFF").arg(label)
            : tr("%1 is %2").arg(
                  label, condition.required_on ? tr("ON") : tr("OFF")));
    }
    return parts.isEmpty() ? tr("Invalid or empty context")
                           : parts.join(QStringLiteral(" / "));
}

QString ModifierRulesDialog::contextKey(
    const ModifierChanceRule& rule) const
{
    QStringList parts;
    for (const Modifier& modifier : m_earlierModifiers) {
        QString state = QStringLiteral("?");
        for (const ModifierCondition& condition : rule.conditions) {
            if (condition.modifier_id == modifier.instance_id) {
                state = condition.required_on
                    ? QStringLiteral("1") : QStringLiteral("0");
                break;
            }
        }
        parts.append(modifier.instance_id + QStringLiteral("=") + state);
    }
    return parts.join(QStringLiteral("|"));
}

bool ModifierRulesDialog::hasDuplicateContext(
    const ModifierChanceRule& candidate,
    int ignoredIndex) const
{
    const QString key = contextKey(candidate);
    for (int index = 0; index < m_rules.size(); ++index) {
        if (index != ignoredIndex && contextKey(m_rules[index]) == key)
            return true;
    }
    return false;
}

// Both conditions need a mark ON, and those two marks contradict each other.
bool ModifierRulesDialog::neverBothTrue(const ModifierCondition& a,
                                        const ModifierCondition& b) const
{
    const auto modifier = [this](const ModifierCondition& condition) {
        return std::find_if(m_earlierModifiers.cbegin(), m_earlierModifiers.cend(),
                            [&condition](const Modifier& earlier) {
                                return earlier.instance_id == condition.modifier_id;
                            });
    };
    const auto first = modifier(a);
    const auto second = modifier(b);
    return a.required_on && b.required_on
        && first != m_earlierModifiers.cend() && second != m_earlierModifiers.cend()
        && marksContradict(*first, *second);
}

bool ModifierRulesDialog::hasAmbiguousContext(
    const ModifierChanceRule& candidate,
    int ignoredIndex) const
{
    for (int index = 0; index < m_rules.size(); ++index) {
        if (index == ignoredIndex
            || m_rules[index].conditions.size()
                   != candidate.conditions.size()) {
            continue;
        }

        bool canOverlap = true;
        for (const ModifierCondition& candidateCondition
             : candidate.conditions) {
            for (const ModifierCondition& existingCondition
                 : m_rules[index].conditions) {
                const bool oppositeStates = candidateCondition.modifier_id
                        == existingCondition.modifier_id
                    && candidateCondition.required_on
                        != existingCondition.required_on;
                if (oppositeStates
                    || neverBothTrue(candidateCondition, existingCondition)) {
                    canOverlap = false;
                    break;
                }
            }
            if (!canOverlap)
                break;
        }
        if (canOverlap)
            return true;
    }
    return false;
}

int ModifierRulesDialog::selectedRuleIndex() const
{
    const auto selected = m_table->selectionModel()->selectedRows();
    return selected.size() == 1 ? selected.front().row() : -1;
}
