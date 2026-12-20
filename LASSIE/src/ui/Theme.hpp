#ifndef THEME_HPP
#define THEME_HPP

class QApplication;

/**
 * LASSIE's own look (3.0): the same colors, spacing and controls on macOS,
 * Windows and Linux, in light and dark. All colors live in Theme.cpp.
 */
namespace Theme {
/// Style @p app, and keep following the system's light/dark setting.
void install(QApplication& app);
}

#endif // THEME_HPP
