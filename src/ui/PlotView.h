#pragma once
#include <QColor>
#include <QtCharts/QAreaSeries>
#include <QtCharts/QChartView>
#include <QtCharts/QDateTimeAxis>
#include <QtCharts/QLineSeries>
#include <QtCharts/QScatterSeries>
#include <QtCharts/QValueAxis>
#include <deque>
#include <optional>
#include <vector>

// Colours that were checked for contrast and colour blindness, per theme.
struct ChartTheme {
    static ChartTheme current(const QPalette &palette);
    QColor surface, text, mutedText, grid, band;
    std::vector<QColor> series;
};

// Shared look plus a crosshair with a read-out of all lines.
class PlotView : public QChartView
{
    Q_OBJECT
public:
    explicit PlotView(const QString &title, QWidget *parent = nullptr);

protected:
    void applyTheme();
    void refreshHover(); // after the data has moved
    virtual void themeSeries(const ChartTheme &) {}
    virtual QString xText(double x) const = 0;
    virtual QString yText(double y) const = 0;
    void changeEvent(QEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

    // One entry per name; a line with interruptions consists of several series.
    std::vector<std::vector<QLineSeries *>> m_hoverLines;

private:
    void updateHover(const QPoint &pos);
    QGraphicsLineItem *m_crosshair;
};

// Values against a numeric x axis: spectrum, impulse response, channel response.
class CurvePlot : public PlotView
{
    Q_OBJECT
public:
    CurvePlot(const QString &title, const QString &name, const QString &yTitle, const QString &yUnit, double yStep,
              QWidget *parent = nullptr);
    void setXTitle(const QString &title, const QString &unit);
    void setCurve(const std::vector<QPointF> &points);
    // Shades a range of x, with a legend entry; nullopt removes it.
    void setBand(const QString &name, std::optional<std::pair<double, double>> range);
    void clear();

protected:
    void themeSeries(const ChartTheme &t) override;
    QString xText(double x) const override;
    QString yText(double y) const override;

private:
    void updateBand();
    QLineSeries *m_line, *m_upper, *m_lower;
    QAreaSeries *m_band;
    QValueAxis *m_x, *m_y;
    QString m_xUnit, m_yUnit;
    double m_yStep;
    std::optional<std::pair<double, double>> m_range;
};

// Pilot cells in the complex plane.
class PilotPlot : public PlotView
{
    Q_OBJECT
public:
    explicit PilotPlot(QWidget *parent = nullptr);
    void setCells(const std::vector<QPointF> &cells);

protected:
    void themeSeries(const ChartTheme &t) override;
    QString xText(double x) const override;
    QString yText(double y) const override;
    void resizeEvent(QResizeEvent *e) override;

private:
    void updateAxes();
    double m_extent = 1;
    QScatterSeries *m_cells;
    QValueAxis *m_x, *m_y;
};

// Values over time. A missing value interrupts the line.
class HistoryPlot : public PlotView
{
    Q_OBJECT
public:
    HistoryPlot(const QString &title, const QString &yTitle, const QString &yUnit, double minSpan,
                const QStringList &lines, QWidget *parent = nullptr);
    void setYTitle(const QString &title, const QString &unit);
    void setFixedRange(double low, double high);
    void append(qint64 ms, const std::vector<std::optional<double>> &values);
    void setReference(const QString &name, std::optional<double> value); // dashed line
    void setWindow(int seconds) { m_windowMs = qint64(seconds) * 1000; m_dirty = true; }
    void clear();
    void refresh(qint64 nowMs);

protected:
    void themeSeries(const ChartTheme &t) override;
    QString xText(double x) const override;
    QString yText(double y) const override;

private:
    struct Sample { qint64 ms; std::optional<double> value; };
    std::vector<std::deque<Sample>> m_data;
    QLineSeries *segment(size_t line, size_t index);

    std::vector<std::vector<QLineSeries *>> m_lines; // per line, one series per uninterrupted segment
    QLineSeries *m_reference;
    std::optional<double> m_referenceValue;
    QDateTimeAxis *m_x;
    QValueAxis *m_y;
    QString m_yUnit;
    double m_minSpan;
    std::optional<std::pair<double, double>> m_fixed;
    qint64 m_windowMs = 120000;
    bool m_dirty = true;
};
