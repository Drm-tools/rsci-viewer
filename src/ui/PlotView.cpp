#include "PlotView.h"

#include <QCursor>
#include <QDateTime>
#include <QEvent>
#include <QGraphicsLayout>
#include <QMouseEvent>
#include <QToolTip>
#include <QtCharts/QLegendMarker>
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr qint64 KeepMs = 3600 * 1000; // longest selectable window
constexpr qint64 GapMs = 3000;         // no packets for this long interrupts a line
constexpr size_t MaxSegments = 40;     // per line; beyond that the shortest interruptions are bridged
constexpr int MaxPoints = 1500;        // per line; more than the pixels available

// Rounds a data range outwards to multiples of a step that gives 4 to 8 intervals.
void setNiceRange(QValueAxis *axis, double low, double high, double minSpan)
{
    if (high - low < minSpan) {
        const double middle = (low + high) / 2;
        const double start = middle - minSpan / 2;
        low = low >= 0 ? std::max(0.0, start) : start; // no negative range for positive values
        high = low + minSpan;
    }
    const double raw = (high - low) / 5;
    const double power = std::pow(10.0, std::floor(std::log10(raw)));
    double step = 10 * power;
    for (double m : {1.0, 2.0, 5.0})
        if (m * power >= raw * 0.999) {
            step = m * power;
            break;
        }
    low = std::floor(low / step + 1e-9) * step + 0.0; // + 0.0 turns -0 into 0
    high = std::ceil(high / step - 1e-9) * step;
    axis->setRange(low, high);
    axis->setTickCount(int(std::lround((high - low) / step)) + 1);
    axis->setLabelFormat(QStringLiteral("%.%1f").arg(std::max(0, int(-std::floor(std::log10(step) + 1e-9)))));
}
} // namespace

ChartTheme ChartTheme::current(const QPalette &palette)
{
    const bool dark = palette.color(QPalette::Window).lightness() < 128;
    ChartTheme t;
    if (dark) {
        t.surface = QColor(0x19, 0x19, 0x19);
        t.text = QColor(0xEF, 0xEF, 0xEF);
        t.mutedText = QColor(0x9C, 0x9C, 0x9C);
        t.grid = QColor(0x33, 0x33, 0x33);
        t.band = QColor(255, 255, 255, 18);
        t.series = {QColor(0x33, 0x8C, 0xED), QColor(0xE7, 0x66, 0x24), QColor(0x00, 0xA8, 0x88), QColor(0xD2, 0x8E, 0x05)};
    } else {
        t.surface = Qt::white;
        t.text = QColor(0x19, 0x19, 0x19);
        t.mutedText = QColor(0x66, 0x66, 0x66);
        t.grid = QColor(0xE6, 0xE6, 0xE6);
        t.band = QColor(0, 0, 0, 14);
        t.series = {QColor(0x25, 0x7D, 0xE0), QColor(0xF4, 0x72, 0x30), QColor(0x00, 0xB8, 0x94), QColor(0xF2, 0xA6, 0x00)};
    }
    return t;
}

PlotView::PlotView(const QString &title, QWidget *parent) : QChartView(parent)
{
    setRenderHint(QPainter::Antialiasing);
    setMouseTracking(true);
    setViewportUpdateMode(QGraphicsView::FullViewportUpdate); // partial updates leave traces
    setMinimumSize(320, 190);
    setFrameShape(QFrame::NoFrame);
    chart()->setTitle(title);
    chart()->setMargins(QMargins(4, 0, 8, 2));
    chart()->layout()->setContentsMargins(0, 0, 0, 0);
    chart()->setBackgroundRoundness(4);
    chart()->legend()->setAlignment(Qt::AlignTop);
    chart()->legend()->setMarkerShape(QLegend::MarkerShapeFromSeries);
    m_crosshair = new QGraphicsLineItem(chart());
    m_crosshair->setZValue(20);
    m_crosshair->hide();
}

void PlotView::applyTheme()
{
    const ChartTheme t = ChartTheme::current(palette());
    chart()->setBackgroundBrush(t.surface);
    QFont titleFont = font();
    titleFont.setBold(true);
    chart()->setTitleFont(titleFont);
    chart()->setTitleBrush(t.text);
    chart()->legend()->setLabelColor(t.text);
    QFont small = font();
    small.setPointSizeF(std::max(7.5, small.pointSizeF() * 0.88));
    chart()->legend()->setFont(small);
    for (QAbstractAxis *axis : chart()->axes()) {
        axis->setGridLinePen(QPen(t.grid, 1));
        axis->setLinePen(QPen(t.grid, 1));
        axis->setLabelsColor(t.mutedText);
        axis->setTitleBrush(t.mutedText);
        axis->setLabelsFont(small);
        axis->setTitleFont(small);
    }
    m_crosshair->setPen(QPen(t.mutedText, 1));
    themeSeries(t);
}

void PlotView::changeEvent(QEvent *e)
{
    QChartView::changeEvent(e);
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::FontChange)
        applyTheme();
}

void PlotView::mouseMoveEvent(QMouseEvent *e)
{
    QChartView::mouseMoveEvent(e);
    updateHover(e->pos());
}

void PlotView::leaveEvent(QEvent *e)
{
    m_crosshair->hide();
    QToolTip::hideText();
    QChartView::leaveEvent(e);
}

void PlotView::resizeEvent(QResizeEvent *e)
{
    m_crosshair->hide();
    QChartView::resizeEvent(e);
}

void PlotView::updateHover(const QPoint &pos)
{
    const QPointF inChart = chart()->mapFromScene(mapToScene(pos));
    const QRectF area = chart()->plotArea();
    if (m_hoverLines.empty() || !area.contains(inChart)) {
        m_crosshair->hide();
        QToolTip::hideText();
        return;
    }
    QLineSeries *const reference = m_hoverLines.front().front();
    const double x = chart()->mapToValue(inChart, reference).x();
    const double reach = std::abs(chart()->mapToValue(inChart + QPointF(15, 0), reference).x() - x);
    QString text;
    double shownX = x;
    double best = std::numeric_limits<double>::max();
    for (const auto &segments : m_hoverLines) {
        std::optional<QPointF> nearest;
        for (const QLineSeries *line : segments) {
            const auto points = line->points();
            auto it = std::lower_bound(points.begin(), points.end(), x, [](const QPointF &p, double v) { return p.x() < v; });
            const qsizetype after = it - points.begin();
            for (qsizetype i = std::max<qsizetype>(0, after - 1); i <= after && i < points.size(); ++i)
                if (!nearest || std::abs(points[i].x() - x) < std::abs(nearest->x() - x))
                    nearest = points[i];
        }
        if (!nearest || std::abs(nearest->x() - x) > reach)
            continue;
        if (std::abs(nearest->x() - x) < best) {
            best = std::abs(nearest->x() - x);
            shownX = nearest->x();
        }
        text += QStringLiteral("<br>%1: <b>%2</b>").arg(segments.front()->name().toHtmlEscaped(), yText(nearest->y()));
    }
    if (text.isEmpty()) {
        m_crosshair->hide();
        QToolTip::hideText();
        return;
    }
    const double cx = std::clamp(chart()->mapToPosition(QPointF(shownX, 0), reference).x(), area.left(), area.right());
    m_crosshair->setLine(cx, area.top(), cx, area.bottom());
    m_crosshair->show();
    QToolTip::showText(mapToGlobal(pos + QPoint(12, 0)), xText(shownX) + text, this);
}

void PlotView::refreshHover()
{
    if (m_crosshair->isVisible())
        updateHover(mapFromGlobal(QCursor::pos()));
}

// ---------------------------------------------------------------- CurvePlot

CurvePlot::CurvePlot(const QString &title, const QString &name, const QString &yTitle, const QString &yUnit, double yStep,
                     QWidget *parent)
    : PlotView(title, parent), m_line(new QLineSeries), m_upper(new QLineSeries(this)), m_lower(new QLineSeries(this)),
      m_band(new QAreaSeries(m_upper, m_lower)), m_x(new QValueAxis), m_y(new QValueAxis), m_yUnit(yUnit), m_yStep(yStep)
{
    m_line->setName(name);
    chart()->addSeries(m_band);
    chart()->addSeries(m_line);
    chart()->addAxis(m_x, Qt::AlignBottom);
    chart()->addAxis(m_y, Qt::AlignLeft);
    for (QAbstractSeries *s : chart()->series()) {
        s->attachAxis(m_x);
        s->attachAxis(m_y);
    }
    m_x->setRange(-8, 8); // an axis without a range loses its layout
    m_x->setTickType(QValueAxis::TicksDynamic);
    m_x->setTickInterval(2);
    m_x->setLabelFormat(QStringLiteral("%.0f"));
    m_y->setTitleText(yTitle);
    m_y->setRange(-60, 0);
    m_y->setTickCount(7);
    m_y->setLabelFormat(QStringLiteral("%.0f"));
    m_band->hide();
    chart()->legend()->hide();
    m_hoverLines = {{m_line}};
    applyTheme();
}

void CurvePlot::setXTitle(const QString &title, const QString &unit)
{
    m_x->setTitleText(title);
    m_xUnit = unit;
}

void CurvePlot::setCurve(const std::vector<QPointF> &points)
{
    QList<QPointF> valid;
    valid.reserve(qsizetype(points.size()));
    double low = 1e9, high = -1e9;
    for (const QPointF &p : points)
        if (std::isfinite(p.y())) {
            valid << p;
            low = std::min(low, p.y());
            high = std::max(high, p.y());
        }
    if (valid.size() < 2) {
        m_line->clear();
        return;
    }
    const double x0 = points.front().x(), x1 = points.back().x();
    const double raw = (x1 - x0) / 8, power = std::pow(10.0, std::floor(std::log10(raw)));
    const double step = raw / power > 5 ? 10 * power : raw / power > 2 ? 5 * power : raw / power > 1 ? 2 * power : power;
    m_x->setRange(x0, x1);
    m_x->setTickAnchor(0);
    m_x->setTickInterval(step);
    m_x->setLabelFormat(step < 1 ? QStringLiteral("%.1f") : QStringLiteral("%.0f"));

    // Grow at once, shrink only when clearly too large, so that the axis does not flicker.
    low = std::floor(low / m_yStep) * m_yStep;
    high = std::ceil(high / m_yStep) * m_yStep;
    const bool first = m_line->count() == 0;
    if (first || low < m_y->min() || low > m_y->min() + 2 * m_yStep || high > m_y->max() || high < m_y->max() - 2 * m_yStep) {
        if (high - low < 2 * m_yStep)
            low = high - 2 * m_yStep;
        m_y->setRange(low, high);
        const int intervals = int(std::lround((high - low) / m_yStep));
        m_y->setTickCount(intervals > 10 && intervals % 2 == 0 ? intervals / 2 + 1 : std::min(intervals, 14) + 1);
        m_y->setLabelFormat(QStringLiteral("%.0f"));
    }
    m_line->replace(valid);
    updateBand();
    refreshHover();
}

void CurvePlot::setBand(const QString &name, std::optional<std::pair<double, double>> range)
{
    m_range = range;
    if (m_band->name() != name) {
        m_band->setName(name);
        m_band->show();
        chart()->legend()->show();
    }
    updateBand();
}

void CurvePlot::updateBand()
{
    // Emptied rather than hidden: Qt cuts off legend texts of series that appear later.
    if (!m_range || m_line->count() == 0) {
        m_upper->clear();
        m_lower->clear();
        return;
    }
    const double left = std::max(m_range->first, m_x->min()), right = std::min(m_range->second, m_x->max());
    m_upper->replace({{left, m_y->max()}, {right, m_y->max()}});
    m_lower->replace({{left, m_y->min()}, {right, m_y->min()}});
}

void CurvePlot::clear()
{
    m_line->clear();
    updateBand();
}

void CurvePlot::themeSeries(const ChartTheme &t)
{
    m_line->setPen(QPen(t.series[0], 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    m_band->setPen(Qt::NoPen);
    m_band->setBrush(t.band);
}

QString CurvePlot::xText(double x) const { return QStringLiteral("%1 %2").arg(QString::number(x, 'f', m_xUnit.isEmpty() ? 0 : 2), m_xUnit); }
QString CurvePlot::yText(double y) const { return QStringLiteral("%1 %2").arg(QString::number(y, 'f', 1), m_yUnit); }

// ---------------------------------------------------------------- PilotPlot

PilotPlot::PilotPlot(QWidget *parent)
    : PlotView(tr("Gain reference pilots, I/Q (rpil)"), parent), m_cells(new QScatterSeries), m_x(new QValueAxis), m_y(new QValueAxis)
{
    m_cells->setName(tr("Pilots"));
    m_cells->setMarkerSize(5);
    chart()->addSeries(m_cells);
    chart()->addAxis(m_x, Qt::AlignBottom);
    chart()->addAxis(m_y, Qt::AlignLeft);
    m_cells->attachAxis(m_x);
    m_cells->attachAxis(m_y);
    m_x->setTitleText(tr("I"));
    m_y->setTitleText(tr("Q"));
    for (QValueAxis *axis : {m_x, m_y}) {
        axis->setTickType(QValueAxis::TicksDynamic);
        axis->setTickAnchor(0);
    }
    updateAxes();
    chart()->legend()->hide();
    applyTheme();
}

// The same scale on both axes, so that a circle looks like one.
void PilotPlot::updateAxes()
{
    const QRectF area = chart()->plotArea();
    const double ratio = area.height() > 10 ? area.width() / area.height() : 1;
    const double y = ratio >= 1 ? m_extent : m_extent / ratio;
    const double power = std::pow(10.0, std::floor(std::log10(m_extent)));
    const double step = m_extent / power >= 5 ? 2 * power : m_extent / power >= 2 ? power : power / 2;
    m_y->setRange(-y, y);
    m_x->setRange(-y * ratio, y * ratio);
    for (QValueAxis *axis : {m_x, m_y}) {
        axis->setTickInterval(step);
        axis->setLabelFormat(m_extent < 1e4 && m_extent > 0.1 ? QStringLiteral("%.1f") : QStringLiteral("%.1e"));
    }
}

void PilotPlot::resizeEvent(QResizeEvent *e)
{
    PlotView::resizeEvent(e);
    updateAxes();
}

void PilotPlot::setCells(const std::vector<QPointF> &cells)
{
    // Every point is a graphics item, so a full frame of over 1000 would be slow.
    const size_t stride = cells.size() / 400 + 1;
    QList<QPointF> points;
    double extent = 0;
    for (size_t i = 0; i < cells.size(); ++i) {
        extent = std::max({extent, std::abs(cells[i].x()), std::abs(cells[i].y())});
        if (i % stride == 0)
            points << cells[i];
    }
    if (extent > m_extent || (extent > 0 && extent < m_extent / 2)) // hysteresis against flicker
        m_extent = extent * 1.15;
    updateAxes();
    m_cells->replace(points);
}

void PilotPlot::themeSeries(const ChartTheme &t)
{
    QColor c = t.series[0];
    c.setAlpha(170);
    m_cells->setColor(c);
    m_cells->setBorderColor(Qt::transparent);
}

QString PilotPlot::xText(double x) const { return QString::number(x, 'g', 3); }
QString PilotPlot::yText(double y) const { return QString::number(y, 'g', 3); }

// -------------------------------------------------------------- HistoryPlot

HistoryPlot::HistoryPlot(const QString &title, const QString &yTitle, const QString &yUnit, double minSpan,
                         const QStringList &lines, QWidget *parent)
    : PlotView(title, parent), m_data(size_t(lines.size())), m_reference(new QLineSeries), m_x(new QDateTimeAxis),
      m_y(new QValueAxis), m_minSpan(minSpan)
{
    chart()->addAxis(m_x, Qt::AlignBottom);
    chart()->addAxis(m_y, Qt::AlignLeft);
    for (const QString &name : lines) {
        m_lines.emplace_back();
        segment(m_lines.size() - 1, 0)->setName(name);
    }
    chart()->addSeries(m_reference);
    m_reference->attachAxis(m_x);
    m_reference->attachAxis(m_y);
    m_reference->hide();
    m_x->setFormat(QStringLiteral("HH:mm:ss"));
    m_x->setTickCount(5);
    chart()->legend()->setVisible(lines.size() > 1);
    m_hoverLines = m_lines;
    setYTitle(yTitle, yUnit);
    setNiceRange(m_y, 0, minSpan, minSpan);
    applyTheme();
}

QLineSeries *HistoryPlot::segment(size_t line, size_t index)
{
    auto &segments = m_lines[line];
    while (segments.size() <= index) {
        auto *s = new QLineSeries;
        if (!segments.empty()) {
            s->setName(segments.front()->name());
            s->setPen(segments.front()->pen());
        }
        chart()->addSeries(s);
        s->attachAxis(m_x);
        s->attachAxis(m_y);
        if (!segments.empty()) {
            for (QLegendMarker *marker : chart()->legend()->markers(s))
                marker->setVisible(false); // the first segment stands for the line
        }
        segments.push_back(s);
        m_hoverLines = m_lines;
    }
    return segments[index];
}

void HistoryPlot::setYTitle(const QString &title, const QString &unit)
{
    m_y->setTitleText(title);
    m_yUnit = unit;
}

void HistoryPlot::setFixedRange(double low, double high)
{
    m_fixed = std::pair(low, high);
    setNiceRange(m_y, low, high, 0);
}

void HistoryPlot::append(qint64 ms, const std::vector<std::optional<double>> &values)
{
    for (size_t i = 0; i < m_data.size(); ++i) {
        m_data[i].push_back({ms, i < values.size() ? values[i] : std::nullopt});
        while (!m_data[i].empty() && m_data[i].front().ms < ms - KeepMs)
            m_data[i].pop_front();
    }
    m_dirty = true;
}

void HistoryPlot::setReference(const QString &name, std::optional<double> value)
{
    m_reference->setName(name);
    m_referenceValue = value;
    m_reference->setVisible(value.has_value());
    chart()->legend()->setVisible(m_lines.size() > 1 || value);
    m_dirty = true;
}

void HistoryPlot::clear()
{
    for (auto &d : m_data)
        d.clear();
    for (auto &segments : m_lines)
        for (QLineSeries *s : segments)
            s->clear();
    m_dirty = true;
}

void HistoryPlot::refresh(qint64 nowMs)
{
    if (!m_dirty)
        return;
    m_dirty = false;
    const qint64 from = nowMs - m_windowMs;
    double low = 1e9, high = -1e9;
    for (size_t i = 0; i < m_data.size(); ++i) {
        const auto &d = m_data[i];
        auto it = std::lower_bound(d.begin(), d.end(), from, [](const Sample &s, qint64 v) { return s.ms < v; });
        const qint64 bucket = std::max<qint64>(1, (d.end() - it) * 2 / MaxPoints);
        std::vector<QList<QPointF>> segments;
        bool gap = true;
        qint64 previous = 0;
        while (it != d.end()) {
            // Keep the extremes of every bucket, so that short dips stay visible.
            std::optional<Sample> lowest, highest;
            bool missing = false;
            for (qint64 n = 0; n < bucket && it != d.end(); ++n, ++it) {
                if (!it->value) {
                    missing = true;
                    continue;
                }
                if (!lowest || *it->value < *lowest->value)
                    lowest = *it;
                if (!highest || *it->value > *highest->value)
                    highest = *it;
            }
            if (!lowest) {
                gap = true;
                continue;
            }
            if (lowest->ms > highest->ms)
                std::swap(lowest, highest);
            if (gap || lowest->ms - previous > GapMs)
                segments.emplace_back();
            segments.back() << QPointF(double(lowest->ms), *lowest->value);
            if (highest->ms != lowest->ms)
                segments.back() << QPointF(double(highest->ms), *highest->value);
            low = std::min({low, *lowest->value, *highest->value});
            high = std::max({high, *lowest->value, *highest->value});
            previous = highest->ms;
            gap = missing;
        }
        if (segments.size() > MaxSegments) {
            std::vector<double> gaps;
            for (size_t k = 1; k < segments.size(); ++k)
                gaps.push_back(segments[k].front().x() - segments[k - 1].back().x());
            const auto limit = gaps.end() - qptrdiff(MaxSegments);
            std::nth_element(gaps.begin(), limit, gaps.end());
            const double longest = *limit; // only gaps longer than this stay
            std::vector<QList<QPointF>> merged{segments.front()};
            for (size_t k = 1; k < segments.size(); ++k) {
                if (segments[k].front().x() - merged.back().back().x() > longest)
                    merged.push_back(segments[k]);
                else
                    merged.back() += segments[k];
            }
            segments = std::move(merged);
        }
        for (size_t k = 0; k < std::max(segments.size(), m_lines[i].size()); ++k) {
            QList<QPointF> points = k < segments.size() ? segments[k] : QList<QPointF>();
            if (points.size() == 1) // a single point has no line
                points << points.front() + QPointF(double(m_windowMs) / 500, 0);
            segment(i, k)->replace(points);
        }
    }
    m_x->setRange(QDateTime::fromMSecsSinceEpoch(from), QDateTime::fromMSecsSinceEpoch(nowMs));
    if (m_referenceValue) {
        m_reference->replace({{double(from), *m_referenceValue}, {double(nowMs), *m_referenceValue}});
        low = std::min(low, *m_referenceValue);
        high = std::max(high, *m_referenceValue);
    }
    if (!m_fixed && low <= high)
        setNiceRange(m_y, low, high, m_minSpan);
    refreshHover();
}

void HistoryPlot::themeSeries(const ChartTheme &t)
{
    for (size_t i = 0; i < m_lines.size(); ++i)
        for (QLineSeries *s : m_lines[i])
            s->setPen(QPen(t.series[i % t.series.size()], 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    m_reference->setPen(QPen(t.mutedText, 1, Qt::DashLine));
}

QString HistoryPlot::xText(double x) const { return QDateTime::fromMSecsSinceEpoch(qint64(x)).toString(QStringLiteral("HH:mm:ss.zzz")); }
QString HistoryPlot::yText(double y) const { return QStringLiteral("%1 %2").arg(QString::number(y, 'f', m_minSpan < 5 ? 2 : 1), m_yUnit); }
