#include "../ui/Theme.hpp"
#include "EnvLibDrawingArea.hpp"
#include "../windows/EnvelopeLibraryWindow.hpp"
#include "../core/EnvelopeLibraryEntry.hpp"

#include <QPainter>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QtGlobal>
#include <cmath>

#include "../utilities.hpp"
#include "../../LASS/src/SplineCurve.h"

/**
 * @brief Constructor: set up state, enable mouse tracking, and build context menu
 * @param _envelopeLibraryWindow  parent window reference
 * @param parent  parent widget
 */
EnvLibDrawingArea::EnvLibDrawingArea(EnvelopeLibraryWindow* _envelopeLibraryWindow,
                                     QWidget* parent)
  : QWidget(parent),
    envelopeLibraryWindow(_envelopeLibraryWindow),
    activeSegment(nullptr),
    activeNode(nullptr),
    mouseLeftButtonPressedDown(false),
    upperY(1.0),
    lowerY(0.0),
    head(nullptr),
    tail(nullptr)
{
    // Enable mouse tracking so mouseMoveEvent fires without press
    setMouseTracking(true);

    // Build context-menu actions
    actionInsert = new QAction(tr("Insert Node"), this);
    connect(actionInsert, &QAction::triggered, this, &EnvLibDrawingArea::insertEnvelopeSegment);

    actionRemove = new QAction(tr("Remove Node"), this);
    connect(actionRemove, &QAction::triggered, this, &EnvLibDrawingArea::removeNode);

    actionSetFlexible = new QAction(tr("Set Flexible"), this);
    connect(actionSetFlexible, &QAction::triggered, this, &EnvLibDrawingArea::setFlexible);

    actionSetFixed = new QAction(tr("Set Fixed"), this);
    connect(actionSetFixed, &QAction::triggered, this, &EnvLibDrawingArea::setFixed);

    actionSetLinear = new QAction(tr("Set Linear"), this);
    connect(actionSetLinear, &QAction::triggered, this, &EnvLibDrawingArea::setLinear);

    actionSetSpline = new QAction(tr("Set Spline"), this);
    connect(actionSetSpline, &QAction::triggered, this, &EnvLibDrawingArea::setSpline);

    actionSetExponential = new QAction(tr("Set Exponential"), this);
    connect(actionSetExponential, &QAction::triggered, this, &EnvLibDrawingArea::setExponential);

    // Assemble QMenu
    m_pMenuPopup = new QMenu(this);
    m_pMenuPopup->addAction(actionInsert);
    m_pMenuPopup->addAction(actionRemove);
    m_pMenuPopup->addSeparator();
    m_pMenuPopup->addAction(actionSetFixed);
    m_pMenuPopup->addAction(actionSetFlexible);
    m_pMenuPopup->addSeparator();
    m_pMenuPopup->addAction(actionSetLinear);
    m_pMenuPopup->addAction(actionSetSpline);
    m_pMenuPopup->addAction(actionSetExponential);
}

/**
 * @brief Destructor: Qt parent-child cleanup handles everything
 */
EnvLibDrawingArea::~EnvLibDrawingArea()
{
    // Qt parent-child cleanup handles everything
}

/**
 * @brief Reset all internal fields to their defaults
 */
void EnvLibDrawingArea::resetFields()
{
    activeNode = nullptr;
    activeSegment = nullptr;
    mouseLeftButtonPressedDown = false;
    moveLeftBound = moveRightBound = 0.0;
    head = nullptr;
    tail = nullptr;
    upperY = 1.0;
    lowerY = 0.0;
}

/*
 * Trigger a redraw of the envelope library's active envelope.
 * The _envelope parameter is unused.
 */
void EnvLibDrawingArea::showGraph(EnvelopeLibraryEntry* /*_envelope*/)
{
    // schedule a repaint
    update();
}

/**
 * @brief Clear the drawing area (background will repaint white)
 */
void EnvLibDrawingArea::clearGraph()
{
    // repaint background white
    update();
}

/**
 * @brief Update the active node's coords from external input
 * @param _x  x-coordinate value
 * @param _y  y-coordinate value
 */
void EnvLibDrawingArea::setActiveNodeCoordinate(const QString& _x, const QString& _y)
{
    // Update the selected node's x/y from user text fields
    EnvelopeLibraryEntry* env = envelopeLibraryWindow->getActiveEnvelope();
    if (!env || !activeNode) return;

    double newX = _x.toDouble();
    double newY = _y.toDouble();
    
    // Apply boundary constraints
    if (activeNode->leftSeg && activeNode->rightSeg) {
        // Middle nodes: constrain X between adjacent nodes
        double leftBound = activeNode->leftSeg->leftNode->x + 0.001;
        double rightBound = activeNode->rightSeg->rightNode->x - 0.001;
        newX = qBound(leftBound, newX, rightBound);
    } else {
        // Head/tail nodes: only constrain Y
        newX = activeNode->x; // Keep X unchanged for head/tail
    }
    
    // Constrain Y to [0, 10]
    newY = qBound(0.0, newY, 10.0);
    
    activeNode->x = newX;
    activeNode->y = newY;
    
    MUtilities::modified();
    adjustBoundary(env);
    showGraph(env);
}

/**
 * @brief The curve cmod plays for a Spline segment (see LASS's SplineCurve.h)
 * @param envelope  the envelope the segment belongs to
 * @param segment   the segment
 */
static SplineCurve splineCurve(const EnvelopeLibraryEntry* envelope, const EnvLibEntrySeg* segment)
{
    std::vector<double> times, values;
    std::size_t index = 0;
    for (auto* node = envelope->head; node;
         node = node->rightSeg ? node->rightSeg->rightNode : nullptr) {
        if (node == segment->leftNode) index = times.size();
        times.push_back(node->x);
        values.push_back(node->y);
    }
    return SplineCurve::between(times, values, index);
}

/**
 * @brief Recompute upperY/lowerY based on envelope data
 * @param _envelope  envelope to analyze
 */
void EnvLibDrawingArea::adjustBoundary(EnvelopeLibraryEntry* _envelope)
{
    // Keep the mouse-to-value mapping stable for the entire drag. Otherwise
    // moving the highest node changes the scale underneath the pointer.
    if (!_envelope || mouseLeftButtonPressedDown) return;
    double maxVal = 1.0;
    for (auto* node = _envelope->head; node;
         node = node->rightSeg ? node->rightSeg->rightNode : nullptr) {
        maxVal = qMax(maxVal, node->y);
        // A Spline segment can rise a little above its points.
        if (node->rightSeg && node->rightSeg->segmentType == envSegmentTypeSpline) {
            const SplineCurve curve = splineCurve(_envelope, node->rightSeg);
            for (int i = 1; i < 32; ++i) maxVal = qMax(maxVal, curve.at(i / 32.0));
        }
    }
    upperY = maxVal;
    lowerY = 0.0;
}

QRectF EnvLibDrawingArea::graphRect() const
{
    // Leave room for labels and the full endpoint handles, including Y=0
    // and the highest node. Every editing operation uses this same rectangle.
    return QRectF(44, 16, qMax(1, width() - 60), qMax(1, height() - 44));
}

QPointF EnvLibDrawingArea::nodePosition(double x, double y) const
{
    const QRectF plot = graphRect();
    return QPointF(plot.left() + x * plot.width(),
                   plot.bottom() - getAdjustedY(y) * plot.height());
}

QPointF EnvLibDrawingArea::valueAtPosition(const QPointF& position) const
{
    const QRectF plot = graphRect();
    return QPointF((position.x() - plot.left()) / plot.width(),
                   mouseAdjustY((plot.bottom() - position.y()) / plot.height()));
}

/*
 * Paint the envelope graph. The event parameter is unused.
 */
void EnvLibDrawingArea::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Theme::color(Theme::Color::Rule));
    painter.setBrush(Theme::color(Theme::Color::Page));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    painter.setBrush(Qt::NoBrush);

    EnvelopeLibraryEntry* env = envelopeLibraryWindow->getActiveEnvelope();
    if (!env) return;

    adjustBoundary(env);

    const QRectF plot = graphRect();

    // Draw grid lines
    painter.save();
    QPen gridPen(Theme::color(Theme::Color::Grid));
    gridPen.setStyle(Qt::DashLine);
    painter.setPen(gridPen);
    // Y-axis: four equal intervals across the current range.
    for (int i = 1; i < 4; ++i) {
        const double y = plot.bottom() - i * plot.height() / 4.0;
        painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
    }

    // X-axis: lines every 0.2 (5 intervals)
    for (int i = 1; i < 5; ++i) {
        const double x = plot.left() + i * plot.width() / 5.0;
        painter.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
    }
    // Y=1 remains a useful reference even when the graph includes higher values.
    gridPen.setStyle(Qt::SolidLine);
    gridPen.setColor(Theme::color(Theme::Color::Rule));
    painter.setPen(gridPen);
    const double unityY = nodePosition(0.0, 1.0).y();
    painter.drawLine(QPointF(plot.left(), unityY), QPointF(plot.right(), unityY));
    painter.restore();

    // Draw axis labels
    QFont font = painter.font();
    font.setPointSize(10);
    painter.setFont(font);
    painter.setPen(Theme::color(Theme::Color::Ink));
    // Y-axis labels sit outside the plot so they do not cover endpoint handles.
    for (int i = 0; i <= 4; ++i) {
        const double y = plot.bottom() - i * plot.height() / 4.0;
        double value = lowerY + (upperY - lowerY) * i / 4.0;
        QString label = QString::number(value, 'f', 2);
        painter.drawText(QRectF(0, y - 10, plot.left() - 8, 20),
                         Qt::AlignRight | Qt::AlignVCenter, label);
    }
    // X-axis labels along bottom at each grid line
    for (int i = 0; i <= 5; ++i) {
        const double x = plot.left() + i * plot.width() / 5.0;
        QString label = QString::number(i * 0.2, 'f', 1);
        painter.drawText(QRectF(x - 14, plot.bottom() + 8, 28, 20),
                         Qt::AlignHCenter | Qt::AlignTop, label);
    }

    // Draw each segment
    EnvLibEntrySeg* seg = env->head ? env->head->rightSeg : nullptr;
    while (seg) {
        EnvLibEntryNode* L = seg->leftNode;
        EnvLibEntryNode* R = seg->rightNode;
        const QPointF leftPosition = nodePosition(L->x, L->y);
        const QPointF rightPosition = nodePosition(R->x, R->y);
        const double x1 = leftPosition.x(), y1 = leftPosition.y();
        const double x2 = rightPosition.x(), y2 = rightPosition.y();

        QPen pen;
        // color by type (use dark/contrasting colors)
        if (seg->segmentType == envSegmentTypeLinear)
            pen.setColor(Theme::color(Theme::Color::Linear)); // Blue for linear
        else if (seg->segmentType == envSegmentTypeExponential)
            pen.setColor(Theme::color(Theme::Color::Exponential)); // Red for exponential
        else
            pen.setColor(Theme::color(Theme::Color::Spline)); // Green for spline

        pen.setWidth(seg->segmentProperty == envSegmentPropertyFixed ? 1 : 3);
        painter.setPen(pen);

        // Draw exponential curve for exponential segments
        if (seg->segmentType == envSegmentTypeExponential) {
            // Ensure x1 < x2 for the exponential calculation
            double startx = x1, starty = y1, endx = x2, endy = y2;
            if (startx > endx) {
                std::swap(startx, endx);
                std::swap(starty, endy);
            }
            
            // Draw exponential curve using small line segments
            const double step = 2.0; // Step size in pixels
            double tempx = startx;
            
            // Use the exact LASS exponential formula:
            // value = y1 + (y2 - y1) * ((1 - pow(base, (I * alpha))) / (1 - pow(base, alpha)))
            const double base = 2.718282; // e
            double alpha = 3.0;
            if (starty < endy) {
                alpha = -alpha; // Reverse curve direction
            }
            
            while (tempx < endx - step) {
                double I = (tempx - startx) / (endx - startx); // normalized time [0,1]
                double exp_term = (1.0 - pow(base, I * alpha)) / (1.0 - pow(base, alpha));
                double tempy = starty + (endy - starty) * exp_term;
                
                double nextx = tempx + step;
                double nextI = (nextx - startx) / (endx - startx);
                double next_exp_term = (1.0 - pow(base, nextI * alpha)) / (1.0 - pow(base, alpha));
                double nexty = starty + (endy - starty) * next_exp_term;
                
                painter.drawLine(QPointF(tempx, tempy), QPointF(nextx, nexty));
                tempx = nextx;
            }
            
            // Draw final line to endpoint
            double finalI = (tempx - startx) / (endx - startx);
            double final_exp_term = (1.0 - pow(base, finalI * alpha)) / (1.0 - pow(base, alpha));
            painter.drawLine(QPointF(tempx, starty + (endy - starty) * final_exp_term), 
                           QPointF(endx, endy));
        } else if (seg->segmentType == envSegmentTypeSpline) {
            const SplineCurve curve = splineCurve(env, seg);
            const int steps = qMax(1, static_cast<int>(std::abs(x2 - x1) / 2));
            QPolygonF points;
            for (int i = 0; i <= steps; ++i) {
                const double part = static_cast<double>(i) / steps;
                points << nodePosition(L->x + (R->x - L->x) * part, curve.at(part));
            }
            painter.setBrush(Qt::NoBrush);
            painter.drawPolyline(points);
        } else {
            // Draw straight line for linear segments
            painter.drawLine(QPointF(x1,y1), QPointF(x2,y2));
        }

        // draw endpoints
        painter.setBrush(Theme::color(Theme::Color::Ink)); // Node points
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(QPointF(x1,y1), 5,5);
        painter.drawEllipse(QPointF(x2,y2), 5,5);

        seg = R->rightSeg;
    }

    // highlight active node
    if (activeNode) {
        painter.setBrush(Qt::magenta); // Magenta for active node
        painter.drawEllipse(nodePosition(activeNode->x, activeNode->y), 8,8);
    }
}

/**
 * @brief Track mouse movement (update coords display & drag)
 * @param event  mouse move event
 */
void EnvLibDrawingArea::mouseMoveEvent(QMouseEvent* event)
{
    const QPointF value = valueAtPosition(event->position());
    double x = value.x();
    double y = value.y();

    // round to 3 decimals
    x = qRound(x*1000)/1000.0;
    y = qRound(y*1000)/1000.0;
    x = qBound(0.0, x, 1.0);
    // Constrain Y to [0, 10]. Only dragging snaps; typed values stay exact.
    y = qBound(0.0, y, 10.0);
    if (qAbs(event->position().y() - nodePosition(0.0, 1.0).y()) <= 5.0)
        y = 1.0;

    if (mouseLeftButtonPressedDown) {
        mouseX = x;
        mouseY = y;
        moveNode();
    }
    QWidget::mouseMoveEvent(event);
}

/**
 * @brief Handle presses (select node, start drag, show popup)
 * @param event  mouse press event
 */
void EnvLibDrawingArea::mousePressEvent(QMouseEvent* event)
{
    EnvelopeLibraryEntry* env = envelopeLibraryWindow->getActiveEnvelope();
    if (!env) { QWidget::mousePressEvent(event); return; }

    activeSegment = nullptr;
    adjustBoundary(env);
    const QPointF value = valueAtPosition(event->position());
    mouseX = qBound(0.0, qRound(value.x() * 1000) / 1000.0, 1.0);
    mouseY = qBound(0.0, qRound(value.y() * 1000) / 1000.0, 10.0);

    // Include the full 8-pixel selected handle when picking a node.
    EnvLibEntryNode* cand = env->head;
    bool found = false;
    while (cand) {
        const QPointF position = nodePosition(cand->x, cand->y);
        if (qAbs(event->position().x() - position.x()) <= 8
            && qAbs(event->position().y() - position.y()) <= 8) {
            activeNode = cand;
            found = true;
            break;
        }
        if (!cand->rightSeg) break;
        cand = cand->rightSeg->rightNode;
    }
    if (!found) {
        activeNode = nullptr;
        envelopeLibraryWindow->setEntries("",""); 
    } else {
        envelopeLibraryWindow->setEntries(
          QString::number(activeNode->x,'f',4),
          QString::number(activeNode->y,'f',4));
    }
    adjustBoundary(env);
    showGraph(env);

    // right-click → context menu
    if (event->button() == Qt::RightButton) {
        actionRemove->setEnabled(activeNode && activeNode->leftSeg && activeNode->rightSeg);
        m_pMenuPopup->exec(event->globalPosition().toPoint());
    }
    // left-click → start drag
    else if (event->button() == Qt::LeftButton) {
        mouseLeftButtonPressedDown = activeNode != nullptr;
    }
    QWidget::mousePressEvent(event);
}

/**
 * @brief Handle releases (end drag)
 * @param event  mouse release event
 */
void EnvLibDrawingArea::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        mouseLeftButtonPressedDown = false;
        activeSegment = nullptr;
        adjustBoundary(envelopeLibraryWindow->getActiveEnvelope());
        update();
    }
    QWidget::mouseReleaseEvent(event);
}

/**
 * @brief Fallback for context menu key events
 * @param event  context menu event
 */
void EnvLibDrawingArea::contextMenuEvent(QContextMenuEvent* event)
{
    // ensure correct sensitivity
    actionRemove->setEnabled(activeNode && activeNode->leftSeg && activeNode->rightSeg);
    m_pMenuPopup->exec(event->globalPos());
}

/**
 * @brief Insert a new node at the mouse position
 */
void EnvLibDrawingArea::insertEnvelopeSegment()
{
    EnvelopeLibraryEntry* env = envelopeLibraryWindow->getActiveEnvelope();
    if (!env) return;
    const double ix = mouseX, iy = mouseY;

    EnvLibEntryNode* L = env->head;
    EnvLibEntryNode* R = L->rightSeg->rightNode;
    while (L->x < ix && R->x < ix) {
        L = R;
        R = R->rightSeg->rightNode;
    }
    // Endpoints already exist; do not create zero-length segments.
    if (ix - L->x < 0.001 || R->x - ix < 0.001) return;
    MUtilities::modified();

    // splice in new node & segment
    EnvLibEntryNode* newN = new EnvLibEntryNode(ix, iy);
    EnvLibEntrySeg*  newS = new EnvLibEntrySeg();
    L->rightSeg->rightNode = newN;
    newN->leftSeg = L->rightSeg;
    newN->rightSeg = newS;
    newS->leftNode = newN;
    newS->rightNode = R;
    R->leftSeg     = newS;
    newS->segmentType     = L->rightSeg->segmentType;
    newS->segmentProperty = L->rightSeg->segmentProperty;
    activeNode = newN;
    envelopeLibraryWindow->setEntries(QString::number(ix, 'f', 4),
                                     QString::number(iy, 'f', 4));

    adjustBoundary(env);
    showGraph(env);
}

/**
 * @brief Set the segment at mouse position to fixed length
 */
void EnvLibDrawingArea::setFixed()
{
    EnvelopeLibraryEntry* env = envelopeLibraryWindow->getActiveEnvelope();
    if (!env) return;
    MUtilities::modified();

    double ix = mouseX;
    EnvLibEntryNode* L = env->head;
    EnvLibEntryNode* R = L->rightSeg->rightNode;
    while (L->x < ix && R->x < ix) {
        L = R;
        R = R->rightSeg->rightNode;
    }
    L->rightSeg->segmentProperty = envSegmentPropertyFixed;
    adjustBoundary(env);
    showGraph(env);
}

/**
 * @brief Set the segment at mouse position to flexible length
 */
void EnvLibDrawingArea::setFlexible()
{
    EnvelopeLibraryEntry* env = envelopeLibraryWindow->getActiveEnvelope();
    if (!env) return;
    MUtilities::modified();

    double ix = mouseX;
    EnvLibEntryNode* L = env->head;
    EnvLibEntryNode* R = L->rightSeg->rightNode;
    while (L->x < ix && R->x < ix) {
        L = R;
        R = R->rightSeg->rightNode;
    }
    L->rightSeg->segmentProperty = envSegmentPropertyFlexible;
    showGraph(env);
}

/**
 * @brief Set the segment at mouse position to linear interpolation
 */
void EnvLibDrawingArea::setLinear()
{
    EnvelopeLibraryEntry* env = envelopeLibraryWindow->getActiveEnvelope();
    if (!env) return;
    MUtilities::modified();

    double ix = mouseX;
    EnvLibEntryNode* L = env->head;
    EnvLibEntryNode* R = L->rightSeg->rightNode;
    while (L->x < ix && R->x < ix) {
        L = R;
        R = R->rightSeg->rightNode;
    }
    L->rightSeg->segmentType = envSegmentTypeLinear;
    showGraph(env);
}

/**
 * @brief Set the segment at mouse position to spline interpolation
 */
void EnvLibDrawingArea::setSpline()
{
    EnvelopeLibraryEntry* env = envelopeLibraryWindow->getActiveEnvelope();
    if (!env) return;
    MUtilities::modified();

    double ix = mouseX;
    EnvLibEntryNode* L = env->head;
    EnvLibEntryNode* R = L->rightSeg->rightNode;
    while (L->x < ix && R->x < ix) {
        L = R;
        R = R->rightSeg->rightNode;
    }
    L->rightSeg->segmentType = envSegmentTypeSpline;
    showGraph(env);
}

/**
 * @brief Set the segment at mouse position to exponential interpolation
 */
void EnvLibDrawingArea::setExponential()
{
    EnvelopeLibraryEntry* env = envelopeLibraryWindow->getActiveEnvelope();
    if (!env) return;
    MUtilities::modified();

    double ix = mouseX;
    EnvLibEntryNode* L = env->head;
    EnvLibEntryNode* R = L->rightSeg->rightNode;
    while (L->x < ix && R->x < ix) {
        L = R;
        R = R->rightSeg->rightNode;
    }
    L->rightSeg->segmentType = envSegmentTypeExponential;
    showGraph(env);
}

/**
 * @brief Remove the currently active node
 */
void EnvLibDrawingArea::removeNode()
{
    if (!activeNode || !activeNode->leftSeg || !activeNode->rightSeg) return;
    activeNode->leftSeg->rightNode = activeNode->rightSeg->rightNode;
    activeNode->rightSeg->rightNode->leftSeg = activeNode->leftSeg;
    delete activeNode->rightSeg;
    delete activeNode;
    activeNode = nullptr;

    EnvelopeLibraryEntry* env = envelopeLibraryWindow->getActiveEnvelope();
    MUtilities::modified();
    adjustBoundary(env);
    showGraph(env);
}

/**
 * @brief Actually move the active node during drag
 */
void EnvLibDrawingArea::moveNode()
{
    EnvelopeLibraryEntry* env = envelopeLibraryWindow->getActiveEnvelope();
    if (!env || !activeNode) return;
    MUtilities::modified();

    double lb = activeNode->leftSeg  ? activeNode->leftSeg->leftNode->x + 0.001 : 0.0;
    double rb = activeNode->rightSeg ? activeNode->rightSeg->rightNode->x - 0.001 : 1.0;

    if (!activeNode->leftSeg || !activeNode->rightSeg) {
        activeNode->y = qBound(0.0, mouseY, 10.0);
    } else {
        activeNode->x = qBound(lb, mouseX, rb);
        activeNode->y = qBound(0.0, mouseY, 10.0);
    }

    envelopeLibraryWindow->setEntries(
      QString::number(activeNode->x,'f',4),
      QString::number(activeNode->y,'f',4));

    adjustBoundary(env);
    showGraph(env);
}

/**
 * @brief Map true y → [0,1] for drawing
 * @param y  true y-coordinate
 * @return adjusted y-coordinate for drawing
 */
double EnvLibDrawingArea::getAdjustedY(double y) const
{
    return y/(upperY-lowerY) + qAbs(lowerY)/(upperY-lowerY);
}

/**
 * @brief Map [0,1] mouse y back to true y
 * @param y  mouse y-coordinate [0,1]
 * @return true y-coordinate
 */
double EnvLibDrawingArea::mouseAdjustY(double y) const
{
    return y*(upperY-lowerY) + lowerY;
}
