#ifndef MODIFIERS_HPP
#define MODIFIERS_HPP

#include <QFrame>

#include <optional>

class QPushButton;

#include "../core/event_struct.hpp"

namespace Ui {
class Modifiers;
}

/**
 * Compact ordered row for one configured Modifier instance.
 *
 * Activation settings stay visible in the list. Detailed synthesis fields and
 * conditional exceptions are edited atomically in dialogs.
 *
 * On a notation Bottom the row is one score mark of its mark list instead: it
 * chooses a mark (each mark once per list) and has no synthesis parameters.
 */
class Modifiers : public QFrame
{
    Q_OBJECT

public:
    Modifiers(Eventtype eventType, unsigned eventIndex, int modifierIndex,
              bool notationMark, QWidget* parent = nullptr);
    ~Modifiers() override;

    void setModifierIndex(int modifierIndex);
    void saveModifierToBackend();
    // Shows the row's stored values again, e.g. after another row of the
    // list changed which marks are still free.
    void refresh();

    // The chance after the exceptions and the earlier marks that contradict
    // this one, if it is known. Shown on a row that has any of them; without
    // them it is the Default ON chance.
    void setOverallChance(std::optional<double> chance);

    // The attributes view calls this when an earlier event is deleted.
    void setEventIndex(unsigned eventIndex) { m_eventIndex = eventIndex; }

signals:
    void deleteRequested(Modifiers* self);
    void moveUpRequested(Modifiers* self);
    void moveDownRequested(Modifiers* self);
    void dataChanged();

private:
    Modifier& backendModifier();
    QList<Modifier>& backendModifierList();
    int currentModifierType() const;
    void updateRow();
    void updateRulesButton();
    void openParameters();
    void openRules();
    void openDefaultOnEnvelope();
    void useDefaultOnNumber();
    bool storeTypedChance();

    Ui::Modifiers* ui;
    // Default ON can be a fixed chance (spin box) or an envelope.
    QPushButton* m_defaultEnvelopeButton = nullptr;
    QPushButton* m_defaultNumberButton = nullptr;
    Eventtype m_eventType;
    unsigned m_eventIndex;
    int m_modifierIndex;
    bool m_notationMark;
    // The user typed in the Default ON box since the row last showed the
    // stored chance.
    bool m_chanceTyped = false;
    std::optional<double> m_overallChance;
};

#endif // MODIFIERS_HPP
