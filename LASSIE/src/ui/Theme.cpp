#include "Theme.hpp"

#include <QApplication>
#include <QFontDatabase>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QStyleFactory>
#include <QStyleHints>

#include <algorithm>

namespace {

struct Colors {
    const char *desk, *page, *field, *rule, *ink, *muted, *cover, *coverHover, *coverText, *coverMuted,
        *felt, *feltHover, *feltText, *selection, *hover, *grid, *error, *linear,
        *exponential, *spline, *icons;
};

constexpr Colors light{"#e4eaee", "#ffffff", "#f5f7f8", "#b3bec6", "#1b2126", "#56626b",
                       "#4f6f86", "#5f8097", "#ffffff", "#a9bac6", "#8a2131", "#a02a3c", "#ffffff",
                       "#cfdde6", "#edf2f5", "#d9dfe3", "#b3261e", "#1f4fa8", "#b3261e",
                       "#2b6b3f", "light"};
constexpr Colors dark{"#14171a", "#1d2124", "#161a1c", "#4b565e", "#ebe8e1", "#a4aeb5",
                      "#2c4252", "#3a5467", "#f2efe8", "#8496a2", "#d4707d", "#e08692", "#1c0c0f",
                      "#34505f", "#282e32", "#353d43", "#ff8a80", "#7fb0ea", "#f08a84",
                      "#86c795", "dark"};

const Colors& current()
{
    return qApp->styleHints()->colorScheme() == Qt::ColorScheme::Dark ? dark : light;
}

const QString headingFamily = QStringLiteral("Old Standard TT");
const QString bodyTypeface = QStringLiteral("Alegreya Sans");
const int bodyPixels = 14;

QPalette paletteFrom(const Colors& c)
{
    QPalette p;
    p.setColor(QPalette::Window, c.desk);
    p.setColor(QPalette::WindowText, c.ink);
    p.setColor(QPalette::Base, c.page);
    p.setColor(QPalette::AlternateBase, c.field);
    p.setColor(QPalette::Text, c.ink);
    p.setColor(QPalette::PlaceholderText, c.muted);
    p.setColor(QPalette::Button, c.page);
    p.setColor(QPalette::ButtonText, c.ink);
    p.setColor(QPalette::ToolTipBase, c.page);
    p.setColor(QPalette::ToolTipText, c.ink);
    p.setColor(QPalette::Highlight, c.felt);
    p.setColor(QPalette::HighlightedText, c.feltText);
    p.setColor(QPalette::Accent, c.felt);
    p.setColor(QPalette::Link, c.felt);
    p.setColor(QPalette::Mid, c.rule);
    p.setColor(QPalette::Dark, c.rule); // a separator line, with nothing visible below it
    p.setColor(QPalette::Light, c.page);
    p.setColor(QPalette::Midlight, c.hover);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, c.muted);
    return p;
}

// @name is replaced by the color of that name.
const char* const sheet = R"(
QToolBar { background: @cover; border: none; padding: 6px 10px; spacing: 6px; }
PostWindow QToolBar { border-radius: 6px; }
QToolBar::handle { image: none; width: 0; }
QToolBar QToolButton { color: @coverText; border: 1px solid transparent; border-radius: 5px; padding: 4px; }
QToolBar QToolButton:hover, QToolBar QToolButton:checked { background: @coverHover; }
QToolBar QToolButton:focus { border-color: @coverText; }
QToolBar QToolButton:disabled { color: @coverMuted; }
QToolBar QToolButton[clickFeedback="true"] { background: @page; color: @ink; }
QMenuBar { background: @cover; color: @coverText; }
QMenuBar::item { background: transparent; padding: 5px 10px; }
QMenuBar::item:selected { background: @coverHover; }
QStatusBar { background: @desk; color: @muted; }
QStatusBar::item { border: none; }

QPushButton, QWidget#welcomePage QToolButton { background: @page; color: @ink; border: 1px solid @rule; border-radius: 5px; padding: 4px 14px; min-height: 18px; }
QPushButton:hover, QWidget#welcomePage QToolButton:hover { background: @hover; border-color: @muted; }
QPushButton:pressed { background: @selection; }
QPushButton:focus { border-color: @felt; }
QPushButton:default { background: @felt; border-color: @felt; color: @feltText; }
QPushButton:default:hover { background: @feltHover; }
QPushButton:disabled { background: transparent; color: @muted; border-color: @grid; }

QLineEdit, QAbstractSpinBox, QPlainTextEdit, QTextEdit { background: @field; color: @ink; border: 1px solid @rule; border-radius: 5px; padding: 4px 7px; selection-background-color: @felt; selection-color: @feltText; }
QLineEdit:focus, QAbstractSpinBox:focus, QPlainTextEdit:focus, QTextEdit:focus { border-color: @felt; }
QLineEdit:disabled, QLineEdit:read-only { background: transparent; color: @muted; border-color: @grid; }

QComboBox { background: @page; color: @ink; border: 1px solid @rule; border-radius: 5px; padding: 4px 8px; min-height: 18px; }
QComboBox:hover { border-color: @muted; }
QComboBox:focus { border-color: @felt; }
QComboBox:disabled { color: @muted; background: transparent; border-color: @grid; }
QComboBox::drop-down { border: none; width: 22px; }
QComboBox::down-arrow { image: url(:/theme/arrow-@icons.png); width: 12px; height: 12px; }
QComboBox QAbstractItemView { background: @page; color: @ink; border: 1px solid @rule; selection-background-color: @selection; selection-color: @ink; }

QCheckBox, QRadioButton { spacing: 7px; }
QCheckBox::indicator, QRadioButton::indicator { width: 14px; height: 14px; background: @page; border: 1px solid @muted; }
QCheckBox::indicator { border-radius: 3px; }
QRadioButton::indicator { border-radius: 8px; }
QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: @felt; }
QCheckBox::indicator:checked { background: @felt; border-color: @felt; image: url(:/theme/check-@icons.png); }
QRadioButton::indicator:checked { border-color: @felt; background: qradialgradient(cx: 0.5, cy: 0.5, radius: 0.5, fx: 0.5, fy: 0.5, stop: 0 @felt, stop: 0.52 @felt, stop: 0.62 @page, stop: 1 @page); }
QCheckBox::indicator:disabled, QRadioButton::indicator:disabled { border-color: @rule; }
QCheckBox:disabled, QRadioButton:disabled { color: @muted; }

QTreeView, QListView, QTableView { background: @page; color: @ink; border: 1px solid @rule; border-radius: 6px; padding: 2px; outline: none; }
QTreeView::item, QListView::item { padding: 5px 2px; border: none; }
QTreeView::item:hover, QListView::item:hover { background: @hover; }
QTreeView::item:selected, QListView::item:selected, QTableView::item:selected { background: @selection; color: @ink; }
QTreeView::branch:hover { background: @hover; }
QTreeView::branch:selected { background: @selection; }
QHeaderView { background: @page; }
QHeaderView::section { background: @page; color: @muted; border: none; border-bottom: 1px solid @rule; padding: 6px 5px; }

QTabWidget::pane { border: 1px solid @rule; border-radius: 6px; border-top-left-radius: 0; background: @page; top: -1px; }
QToolButton, QMenuBar, QMenu, QHeaderView, QStatusBar, QToolTip { font-family: "Alegreya Sans"; font-size: 14px; }
QTabBar::tab { color: @ink; background: @page; border: 1px solid @rule; border-bottom-color: @page; border-top-left-radius: 6px; border-top-right-radius: 6px; padding: 7px 18px; font-family: "Old Standard TT"; font-weight: bold; font-size: 16px; }
QTabWidget QScrollArea, QTabWidget QScrollArea > QWidget > QWidget, QFrame#myFrame { background: @page; border: none; }

QGroupBox { background: transparent; border: none; margin-top: 0; }
QGroupBox[title] { font-weight: normal; }
QGroupBox#modifierUsageControls, QGroupBox#objectGroup { margin-top: 26px; }
QGroupBox::title { subcontrol-origin: margin; left: 0; padding: 2px 0; }
QFrame#Modifier, LayerBox, SPAChannel, REVChannel { border: 1px solid @rule; border-radius: 6px; }

QLabel#objectsListLabel, QLabel#attributesLabel, QLabel#welcomeLabel, QLabel#soundTypeLabel, QLabel#envTypeLabel, QLabel#sieveTypeLabel, QLabel#spaTypeLabel, QLabel#patTypeLabel, QLabel#revTypeLabel, QLabel#filTypeLabel, QLabel#noteTypeLabel { font-family: "Old Standard TT"; font-weight: bold; font-size: 21px; }
QLabel#tempoLabel, QLabel#attributesStandardNumChildrenLabel, QLabel#attributesChildEventDefLabel, QLabel#frequencyLabel, QLabel#modifiersLabel, QLabel#addPartialLabel, QGroupBox::title { font-family: "Old Standard TT"; font-weight: bold; font-size: 17px; }

QLabel#addPartialLabel { margin-top: 10px; }
QLabel#welcomeHintLabel { color: @muted; }

QSplitter::handle { background: transparent; }
QMenu { background: @page; color: @ink; border: 1px solid @rule; padding: 4px 0; }
QMenu::item { padding: 5px 26px 5px 16px; }
QMenu::item:selected { background: @selection; }
QMenu::item:disabled { color: @muted; }
QToolTip { background: @page; color: @ink; border: 1px solid @rule; padding: 4px; }

QScrollBar { background: transparent; border: none; }
QScrollBar:vertical { width: 11px; }
QScrollBar:horizontal { height: 11px; }
QScrollBar::handle { background: @rule; margin: 2px; border-radius: 3px; }
QScrollBar::handle:vertical { min-height: 28px; }
QScrollBar::handle:horizontal { min-width: 28px; }
QScrollBar::handle:hover { background: @muted; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
)";

QString sheetFrom(const Colors& c)
{
    QString s = QString::fromUtf8(sheet);
    // A name that starts another one comes after it (@cover after @coverHover).
    const std::pair<const char*, const char*> values[] = {
        {"@coverHover", c.coverHover}, {"@coverText", c.coverText}, {"@coverMuted", c.coverMuted}, {"@cover", c.cover},
        {"@feltHover", c.feltHover}, {"@feltText", c.feltText}, {"@felt", c.felt},
        {"@selection", c.selection}, {"@desk", c.desk}, {"@page", c.page},
        {"@field", c.field}, {"@rule", c.rule}, {"@icons", c.icons}, {"@ink", c.ink},
        {"@muted", c.muted}, {"@hover", c.hover}, {"@grid", c.grid}};
    for (const auto& [name, value] : values)
        s.replace(QLatin1String(name), QLatin1String(value));
    return s;
}

void apply(QApplication& app)
{
    app.setPalette(paletteFrom(current()));
    app.setStyleSheet(sheetFrom(current()));
}

// Draws one icon on a 24 x 24 grid.
void drawIcon(QPainter& p, Theme::Icon which)
{
    const auto sheetOfPaper = [&p](qreal dx = 0, qreal dy = 0) {
        QPainterPath page(QPointF(6 + dx, 3.5 + dy));
        page.lineTo(14 + dx, 3.5 + dy);
        page.lineTo(18.5 + dx, 8 + dy);
        page.lineTo(18.5 + dx, 20.5 + dy);
        page.lineTo(6 + dx, 20.5 + dy);
        page.closeSubpath();
        page.moveTo(14 + dx, 3.5 + dy);
        page.lineTo(14 + dx, 8 + dy);
        page.lineTo(18.5 + dx, 8 + dy);
        p.drawPath(page);
    };
    const auto disk = [&p](qreal d, bool whole) {
        QPainterPath s(QPointF(4 + d, 4));
        s.lineTo(16 + d, 4);
        s.lineTo(20 + d, 8);
        if (whole) s.lineTo(20 + d, 20);
        else { s.lineTo(20 + d, 11); s.moveTo(11 + d, 20); }
        s.lineTo(4 + d, 20);
        s.lineTo(4 + d, 4);
        p.drawPath(s);
        p.drawPolyline(QPolygonF{{8 + d, 4}, {8 + d, 9}, {14.5 + d, 9}, {14.5 + d, 4}});
    };
    switch (which) {
    case Theme::Icon::NewProject:
        sheetOfPaper();
        p.drawLine(QPointF(12.25, 11), QPointF(12.25, 17));
        p.drawLine(QPointF(9.25, 14), QPointF(15.25, 14));
        break;
    case Theme::Icon::OpenProject: {
        QPainterPath folder(QPointF(3.5, 19.5));
        folder.lineTo(3.5, 5);
        folder.lineTo(9, 5);
        folder.lineTo(11, 7.5);
        folder.lineTo(18.5, 7.5);
        folder.lineTo(18.5, 10.5);
        folder.moveTo(3.5, 19.5);
        folder.lineTo(6.5, 10.5);
        folder.lineTo(21.5, 10.5);
        folder.lineTo(18.5, 19.5);
        folder.closeSubpath();
        p.drawPath(folder);
        break;
    }
    case Theme::Icon::Save:
        disk(0, true);
        p.drawRect(QRectF(7.5, 13, 9, 7));
        break;
    case Theme::Icon::SaveAs: {
        disk(-1, false);
        QPainterPath pencil(QPointF(12.5, 20.5));
        pencil.lineTo(13.3, 17.2);
        pencil.lineTo(19.6, 10.9);
        pencil.lineTo(22.1, 13.4);
        pencil.lineTo(15.8, 19.7);
        pencil.closeSubpath();
        p.drawPath(pencil);
        break;
    }
    case Theme::Icon::NewObject: { // a note, with a plus
        p.save();
        p.translate(8, 18);
        p.rotate(-20);
        p.setBrush(p.pen().color());
        p.drawEllipse(QPointF(0, 0), 3.4, 2.4);
        p.restore();
        p.drawLine(QPointF(11.3, 17), QPointF(11.3, 4));
        p.drawLine(QPointF(17.5, 5), QPointF(17.5, 12));
        p.drawLine(QPointF(14, 8.5), QPointF(21, 8.5));
        break;
    }
    }
}

} // namespace

void Theme::install(QApplication& app)
{
    for (const char* file : {"OldStandard-Bold.ttf", "OldStandard-Italic.ttf",
                             "AlegreyaSans-Regular.ttf", "AlegreyaSans-Bold.ttf",
                             "AlegreyaSans-Italic.ttf"})
        QFontDatabase::addApplicationFont(QStringLiteral(":/theme/fonts/") + file);
    // All text but the headings is in Alegreya Sans, a gentle sans made to go
    // with book serifs, so LASSIE looks and fits the same on every system.
    QFont body(bodyTypeface);
    body.setPixelSize(bodyPixels);
    // Its usual figures are old-style (a 0 like an o); fields want lining ones.
    body.setFeature(QFont::Tag("lnum"), 1);
    app.setFont(body);
    // Fusion draws the same on every system, so one style sheet fits all three.
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    apply(app);
    QObject::connect(app.styleHints(), &QStyleHints::colorSchemeChanged, &app,
                     [&app] { apply(app); });
}

QColor Theme::color(Color which)
{
    const Colors& c = current();
    switch (which) {
    case Color::Page: return c.page;
    case Color::Ink: return c.ink;
    case Color::Muted: return c.muted;
    case Color::Rule: return c.rule;
    case Color::Grid: return c.grid;
    case Color::Error: return c.error;
    case Color::Linear: return c.linear;
    case Color::Exponential: return c.exponential;
    case Color::Spline: return c.spline;
    }
    return c.ink;
}

QString Theme::bodyFamily()
{
    return bodyTypeface;
}

QFont Theme::heading(int pixels, bool italic)
{
    QFont font(headingFamily);
    font.setPixelSize(pixels);
    font.setBold(!italic);
    font.setItalic(italic);
    return font;
}

QIcon Theme::icon(Icon which)
{
    QIcon icon;
    // The cover is dark in both themes, so the icons are always light.
    for (const auto& [mode, opacity] : {std::pair{QIcon::Normal, 1.0}, std::pair{QIcon::Disabled, 0.4}})
        for (const int pixels : {24, 32, 48, 64, 96}) {
            QPixmap pixmap(pixels, pixels);
            pixmap.fill(Qt::transparent);
            QPainter p(&pixmap);
            p.setRenderHint(QPainter::Antialiasing);
            p.setOpacity(opacity);
            p.scale(pixels / 24.0, pixels / 24.0);
            p.setPen(QPen(QColor("#ffffff"), 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            drawIcon(p, which);
            p.end();
            icon.addPixmap(pixmap, mode);
        }
    return icon;
}

// Music signs, drawn here because the bundled fonts have none and the systems'
// fonts differ. Each is centered on its line or note; `gap` is the distance
// between two staff lines.
static void drawTrebleClef(QPainter& p, QPointF gLine, qreal gap, const QColor& color)
{
    p.save();
    p.translate(gLine);
    p.scale(gap, gap);
    // From the curl around the G line, up through the loop at the top, then
    // straight down to the hook below the staff.
    QPainterPath curl(QPointF(0.12, 0.52));
    curl.cubicTo(-0.55, 0.45, -0.55, -0.55, 0.2, -0.62);
    curl.cubicTo(1.05, -0.62, 1.15, 0.95, 0.05, 1.0);
    curl.cubicTo(-1.25, 1.0, -1.45, -0.55, -0.6, -1.5);
    curl.cubicTo(0.0, -2.15, 0.55, -2.6, 0.5, -3.45);
    curl.cubicTo(0.45, -4.3, 0.05, -4.2, -0.12, -3.6);
    curl.cubicTo(-0.3, -2.9, -0.05, -2.2, 0.08, -1.4);
    curl.lineTo(0.5, 1.55);
    curl.cubicTo(0.6, 2.3, -0.1, 2.6, -0.45, 2.2);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(color, 0.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(curl);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(QPointF(-0.35, 1.98), 0.27, 0.27);
    p.restore();
}

static void drawAccidental(QPainter& p, char sign, QPointF center, qreal gap, const QColor& color)
{
    p.save();
    p.translate(center);
    p.scale(gap, gap);
    const QPen thin(color, 0.11, Qt::SolidLine, Qt::FlatCap), thick(color, 0.28, Qt::SolidLine, Qt::FlatCap);
    p.setBrush(Qt::NoBrush);
    p.setPen(thin);
    if (sign == '#') {
        p.drawLine(QPointF(-0.17, -1.25), QPointF(-0.17, 1.4));
        p.drawLine(QPointF(0.17, -1.4), QPointF(0.17, 1.25));
        p.setPen(thick);
        p.drawLine(QPointF(-0.43, -0.32), QPointF(0.43, -0.58));
        p.drawLine(QPointF(-0.43, 0.58), QPointF(0.43, 0.32));
    } else if (sign == 'n') {
        p.drawLine(QPointF(-0.25, -1.4), QPointF(-0.25, 0.6));
        p.drawLine(QPointF(0.25, -0.6), QPointF(0.25, 1.4));
        p.setPen(thick);
        p.drawLine(QPointF(-0.25, -0.38), QPointF(0.25, -0.54));
        p.drawLine(QPointF(-0.25, 0.54), QPointF(0.25, 0.38));
    } else { // 'b'
        p.drawLine(QPointF(-0.28, -1.75), QPointF(-0.28, 0.6));
        QPainterPath bowl(QPointF(-0.28, -0.15));
        bowl.cubicTo(0.1, -0.6, 0.55, -0.3, 0.35, 0.05);
        bowl.cubicTo(0.2, 0.32, -0.05, 0.42, -0.28, 0.6);
        p.setPen(QPen(color, 0.17, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(bowl);
    }
    p.restore();
}

Theme::Cover::Cover(QWidget* parent) : QWidget(parent)
{
    setFixedHeight(200);
}

void Theme::Cover::paintEvent(QPaintEvent*)
{
    const Colors& c = current();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(c.cover));

    const QColor text(c.coverText);
    p.setPen(text);
    p.setFont(heading(58));
    p.drawText(QPointF(30, 76), QStringLiteral("LASSIE"));
    p.setFont(heading(19, true));
    p.drawText(QPointF(33, 104), tr("the score editor of DISSCO"));

    // Two measures of Prof. Tipei's piece Tyche, on a staff that runs off both
    // edges: measures 26 and 27 of the score cmod writes on Linux with the
    // piece's own Seed (qwe), where its fast section begins, 50 seconds in. The
    // professor asked for this music in place of made-up notes.
    // -- Tony Chai, 2026
    const qreal gap = 11, top = height() - 5.4 * gap - 24, bottom = top + 4 * gap;
    QColor line = text;
    line.setAlphaF(0.55F);
    p.setPen(QPen(line, 1));
    for (int i = 0; i < 5; ++i)
        p.drawLine(QPointF(0, top + i * gap), QPointF(width(), top + i * gap));

    // Sixteenth notes in 10/16. `at` counts staff steps from the bottom line (0,
    // the E above middle C) to the top line (8); `sign` is the accidental a
    // printed score shows: '#', 'b', 'n' (natural) or 0.
    struct Note { int at; char sign; };
    static constexpr int perMeasure = 10, perBeam = 5;
    static constexpr Note measures[2][perMeasure] = {
        {{8, 0}, {4, 0}, {0, 0}, {2, 0}, {6, 0}, {4, 0}, {1, 0}, {7, 0}, {7, 'b'}, {4, 0}},
        {{4, 0}, {1, '#'}, {6, 0}, {2, 0}, {6, 0}, {4, 0}, {2, '#'}, {4, 0}, {4, 0}, {6, 0}}};

    // As many whole measures as fit without crowding the accidentals.
    const qreal from = std::max<qreal>(360, width() * 0.36), to = width() - 30;
    const qreal clefWidth = 66, barGap = 14, narrowest = 25;
    const qreal room = to - from - clefWidth;
    const int count = std::min(2, int(room / (perMeasure * narrowest + barGap)));
    if (count < 1)
        return;
    const qreal step = std::min<qreal>(40, (room / count - barGap) / perMeasure);

    drawTrebleClef(p, {from + 14, bottom - gap}, gap, text);
    p.setPen(text);
    p.setFont(heading(27));
    p.drawText(QRectF(from + 30, top - 0.5 * gap, 34, 3 * gap), Qt::AlignCenter, QStringLiteral("10"));
    p.drawText(QRectF(from + 30, top + 1.5 * gap, 34, 3 * gap), Qt::AlignCenter, QStringLiteral("16"));

    for (int measure = 0; measure < count; ++measure) {
        const qreal start = from + clefWidth + measure * (perMeasure * step + barGap);
        for (int first = 0; first < perMeasure; first += perBeam) {
            const Note* notes = measures[measure] + first;
            QPointF heads[perBeam];
            int high = -9, low = 99;
            for (int k = 0; k < perBeam; ++k) {
                heads[k] = {start + (first + k + 0.65) * step, bottom - notes[k].at * gap / 2};
                high = std::max(high, notes[k].at);
                low = std::min(low, notes[k].at);
                if (notes[k].sign)
                    drawAccidental(p, notes[k].sign, heads[k] - QPointF(13, 0), gap, text);
            }
            // As in print: the note farthest from the middle line (4) decides
            // whether the stems go up or down, and the beam leans only a little.
            const int up = 4 - low > high - 4 ? 1 : -1;
            const qreal side = up * 5.8;
            const qreal lean = std::clamp((heads[perBeam - 1].y() - heads[0].y()) * 0.4, -7.0, 7.0);
            const auto beamAt = [&](int k) { return lean * k / (perBeam - 1); };
            qreal beam = up * 1e9;
            for (int k = 0; k < perBeam; ++k) {
                const qreal end = heads[k].y() - up * 2.8 * gap - beamAt(k);
                beam = up > 0 ? std::min(beam, end) : std::max(beam, end);
            }
            p.setPen(QPen(text, 1.3, Qt::SolidLine, Qt::FlatCap));
            for (int k = 0; k < perBeam; ++k)
                p.drawLine(QPointF(heads[k].x() + side, heads[k].y() - up * 1.5),
                           QPointF(heads[k].x() + side, beam + beamAt(k) + up));
            p.setPen(Qt::NoPen);
            p.setBrush(text);
            for (const QPointF& head : heads) {
                p.save();
                p.translate(head);
                p.rotate(-22);
                p.drawEllipse(QPointF(0, 0), 6.6, 4.6);
                p.restore();
            }
            // Sixteenths have two beams.
            const qreal left = heads[0].x() + side - 0.65, right = heads[perBeam - 1].x() + side + 0.65;
            for (const qreal y : {beam, beam + up * 8})
                p.drawPolygon(QPolygonF{{left, y}, {right, y + lean},
                                        {right, y + lean + up * 5}, {left, y + up * 5}});
        }
        const qreal bar = start + perMeasure * step + 0.4 * barGap;
        p.setPen(QPen(text, 1.3));
        p.drawLine(QPointF(bar, top), QPointF(bar, bottom));
    }
}
