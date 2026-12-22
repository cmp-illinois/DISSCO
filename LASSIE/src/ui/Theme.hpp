#ifndef THEME_HPP
#define THEME_HPP

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QWidget>

class QApplication;

/**
 * LASSIE's own look (3.0), after engraved scores: a pigeon-blue cover, white
 * pages with thin rules, headings in an engraver's typeface (Old Standard),
 * the rest in a gentle sans (Alegreya Sans),
 * and one dark red, like the felt under piano keys. It is the same on macOS,
 * Windows and Linux, in light and dark. All colors live in Theme.cpp.
 */
namespace Theme {

/// Style @p app, and keep following the system's light/dark setting.
void install(QApplication& app);

enum class Color { Page, Ink, Muted, Rule, Grid, Error, Linear, Exponential, Spline };
/// A color of the current (light or dark) theme, for widgets that draw themselves.
QColor color(Color which);

/// The family of the body typeface LASSIE ships (all text but headings).
QString bodyFamily();

/// The heading typeface at @p pixels.
QFont heading(int pixels, bool italic = false);

enum class Icon { NewProject, OpenProject, Save, SaveAs, NewObject };
/// A toolbar icon, drawn the same on every system.
QIcon icon(Icon which);

/// The banner on the start page: LASSIE's name above two measures of Tyche.
class Cover : public QWidget {
public:
    explicit Cover(QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;
};

} // namespace Theme

#endif // THEME_HPP
