#ifndef SELECTFUNCTION_HPP
#define SELECTFUNCTION_HPP

#include "../FunctionWidget.hpp"

class FunctionEntryRow;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QVBoxLayout;
class Select;

/** Select: a list of values (each a "Select" row) plus an Index field
 *  that picks one of them.
 *
 *  @code{.xml}
 *  <Fun><Name>Select</Name>
 *    <List>v1, v2, <Fun>...</Fun>, ...</List>
 *    <Index>V</Index>
 *  </Fun>
 *  @endcode
 *
 *  Items in `<List>` are joined with ", "; nested `<Fun>...</Fun>` values
 *  are preserved verbatim and the parser splits only on top-level commas.
 */
class SelectFunction : public FunctionWidget {
    Q_OBJECT

public:
    explicit SelectFunction(QWidget* parent = nullptr);

    CMODFunction id() const override { return CMODFunction::functionSelect; }
    QString xmlName() const override { return QStringLiteral("Select"); }
    QString displayName() const override { return QStringLiteral("Select"); }
    QList<FunctionReturnType> supportedReturnTypes() const override {
        return {
            FunctionReturnType::functionReturnInt,
            FunctionReturnType::functionReturnFloat,
            FunctionReturnType::functionReturnENV,
            FunctionReturnType::functionReturnSPA,
            FunctionReturnType::functionReturnREV,
            FunctionReturnType::functionReturnPAT,
            FunctionReturnType::functionReturnFIL,
            FunctionReturnType::functionReturnMakeListFun,
            FunctionReturnType::functionReturnPartialNum,
            FunctionReturnType::functionReturnNumOfChildren,
        };
    }

    QString buildXMLString() const override;
    void populateFromXML(QXmlStreamReader& reader) override;
    void reset() override;
    // In a field that needs an envelope (or a spatialization, reverb, filter
    // or pattern), every entry must be one too. A number's entries can be any
    // value.
    void setReturnType(FunctionReturnType type) override {
        using enum FunctionReturnType;
        const bool object = type == functionReturnENV || type == functionReturnSPA
            || type == functionReturnREV || type == functionReturnPAT
            || type == functionReturnFIL;
        m_entryType = object ? type : functionReturnMakeListFun;
    }

private:
    void addNode(const QString& initialText = QString());
    void removeNode(Select* node);
    void reindexNodes();
    QString joinedNodesText() const;
    static QStringList splitTopLevelCommas(const QString& s);

    FunctionReturnType m_entryType = FunctionReturnType::functionReturnMakeListFun;
    FunctionEntryRow* m_indexRow;
    QVBoxLayout*      m_nodesLayout;
    QScrollArea*      m_scrollArea;
    QLineEdit*        m_lastFocusedEdit = nullptr;
    QPushButton*      m_insertFnButton;
};

#endif // SELECTFUNCTION_HPP
