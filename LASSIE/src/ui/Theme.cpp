#include "Theme.hpp"

#include <QApplication>
#include <QPalette>
#include <QStyleFactory>
#include <QStyleHints>

namespace {

struct Colors {
    const char *window, *surface, *field, *border, *text, *muted, *accent, *accentText,
        *selection, *button, *buttonHover, *buttonPressed, *icons;
};

constexpr Colors light{"#f4f5f7", "#ffffff", "#ffffff", "#d5d9e0", "#1c2330", "#5f6877",
                       "#1f5fbf", "#ffffff", "#dbe7f8", "#ffffff", "#eef2f8", "#dfe6f0",
                       "light"};
constexpr Colors dark{"#1b1e24", "#23272f", "#1b1e24", "#3a404b", "#e7eaef", "#9aa3b1",
                      "#6ea3f2", "#10151d", "#2f4364", "#2d323c", "#373d49", "#424956",
                      "dark"};

QPalette paletteFrom(const Colors& c)
{
    QPalette p;
    p.setColor(QPalette::Window, c.window);
    p.setColor(QPalette::WindowText, c.text);
    p.setColor(QPalette::Base, c.field);
    p.setColor(QPalette::AlternateBase, c.window);
    p.setColor(QPalette::Text, c.text);
    p.setColor(QPalette::PlaceholderText, c.muted);
    p.setColor(QPalette::Button, c.button);
    p.setColor(QPalette::ButtonText, c.text);
    p.setColor(QPalette::ToolTipBase, c.surface);
    p.setColor(QPalette::ToolTipText, c.text);
    p.setColor(QPalette::Highlight, c.accent);
    p.setColor(QPalette::HighlightedText, c.accentText);
    p.setColor(QPalette::Accent, c.accent);
    p.setColor(QPalette::Link, c.accent);
    p.setColor(QPalette::Mid, c.border);
    p.setColor(QPalette::Midlight, c.buttonPressed);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, c.muted);
    return p;
}

// @name is replaced by the color of that name.
const char* const sheet = R"(
QToolBar { background: @surface; border: none; border-bottom: 1px solid @border; padding: 4px 8px; spacing: 4px; }
QStatusBar { background: @surface; color: @muted; border-top: 1px solid @border; }
QStatusBar::item { border: none; }

QPushButton { background: @button; color: @text; border: 1px solid @border; border-radius: 6px; padding: 4px 12px; min-height: 18px; }
QPushButton:hover { background: @buttonHover; }
QPushButton:pressed { background: @buttonPressed; }
QPushButton:focus { border-color: @accent; }
QPushButton:default { background: @accent; border-color: @accent; color: @accentText; }
QPushButton:disabled { background: transparent; color: @muted; border-color: @border; }

QLineEdit, QSpinBox, QDoubleSpinBox, QPlainTextEdit, QTextEdit { background: @field; color: @text; border: 1px solid @border; border-radius: 6px; padding: 3px 6px; selection-background-color: @accent; selection-color: @accentText; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QPlainTextEdit:focus, QTextEdit:focus { border-color: @accent; }
QLineEdit:disabled, QLineEdit:read-only { background: @window; color: @muted; }

QComboBox { background: @button; color: @text; border: 1px solid @border; border-radius: 6px; padding: 3px 8px; min-height: 18px; }
QComboBox:hover { background: @buttonHover; }
QComboBox:focus { border-color: @accent; }
QComboBox:disabled { color: @muted; background: transparent; }
QComboBox::drop-down { border: none; width: 22px; }
QComboBox::down-arrow { image: url(:/theme/arrow-@icons.png); width: 12px; height: 12px; }

QCheckBox, QRadioButton { spacing: 6px; }
QCheckBox::indicator, QRadioButton::indicator { width: 14px; height: 14px; background: @field; border: 1px solid @muted; }
QCheckBox::indicator { border-radius: 4px; }
QRadioButton::indicator { border-radius: 8px; }
QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: @accent; }
QCheckBox::indicator:checked { background: @accent; border-color: @accent; image: url(:/theme/check-@icons.png); }
QRadioButton::indicator:checked { width: 6px; height: 6px; border: 5px solid @accent; background: @accentText; }
QCheckBox::indicator:disabled, QRadioButton::indicator:disabled { border-color: @border; }
QCheckBox:disabled, QRadioButton:disabled { color: @muted; }

QTreeView, QListView, QTableView { background: @surface; color: @text; border: 1px solid @border; border-radius: 8px; outline: none; }
QTreeView::item, QListView::item { padding: 4px 2px; }
QTreeView::item:hover, QListView::item:hover { background: @buttonHover; }
QTreeView::item:selected, QListView::item:selected, QTableView::item:selected { background: @selection; color: @text; }
QTreeView::branch:selected { background: @selection; }
QHeaderView { background: transparent; }
QHeaderView::section { background: @surface; color: @muted; border: none; border-bottom: 1px solid @border; padding: 6px 8px; font-weight: 600; }

QTabWidget::pane { border: 1px solid @border; border-radius: 8px; background: @surface; }
QTabBar::tab { color: @muted; background: transparent; padding: 6px 14px; border-bottom: 2px solid transparent; }
QTabBar::tab:selected { color: @text; border-bottom-color: @accent; font-weight: 600; }
QTabWidget QScrollArea, QTabWidget QScrollArea > QWidget > QWidget { background: @surface; border: none; }

QGroupBox { background: @window; border: 1px solid @border; border-radius: 8px; margin-top: 0; }
QFrame[frameShape="4"], QFrame[frameShape="5"] { color: @border; }
QSplitter::handle { background: transparent; }

QMenu { background: @surface; color: @text; border: 1px solid @border; padding: 4px; }
QMenu::item { padding: 5px 24px 5px 12px; border-radius: 4px; }
QMenu::item:selected { background: @selection; }
QToolTip { background: @surface; color: @text; border: 1px solid @border; padding: 4px; }

QScrollBar { background: transparent; border: none; }
QScrollBar:vertical { width: 12px; }
QScrollBar:horizontal { height: 12px; }
QScrollBar::handle { background: @border; border-radius: 4px; margin: 2px; }
QScrollBar::handle:vertical { min-height: 28px; }
QScrollBar::handle:horizontal { min-width: 28px; }
QScrollBar::handle:hover { background: @muted; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
)";

QString sheetFrom(const Colors& c)
{
    QString s = QString::fromUtf8(sheet);
    // Longer names first, so @buttonHover isn't read as @button.
    const std::pair<const char*, const char*> values[] = {
        {"@buttonPressed", c.buttonPressed}, {"@buttonHover", c.buttonHover},
        {"@accentText", c.accentText}, {"@selection", c.selection}, {"@surface", c.surface},
        {"@window", c.window}, {"@border", c.border}, {"@accent", c.accent},
        {"@button", c.button}, {"@field", c.field}, {"@muted", c.muted},
        {"@icons", c.icons}, {"@text", c.text}};
    for (const auto& [name, value] : values)
        s.replace(QLatin1String(name), QLatin1String(value));
    return s;
}

void apply(QApplication& app)
{
    const Colors& c =
        app.styleHints()->colorScheme() == Qt::ColorScheme::Dark ? dark : light;
    app.setPalette(paletteFrom(c));
    app.setStyleSheet(sheetFrom(c));
}

} // namespace

void Theme::install(QApplication& app)
{
    // Fusion draws the same on every system, so one style sheet fits all three.
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    apply(app);
    QObject::connect(app.styleHints(), &QStyleHints::colorSchemeChanged, &app,
                     [&app] { apply(app); });
}
