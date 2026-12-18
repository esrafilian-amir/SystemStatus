// Hand-drawn widgets (QPainter only: no QtCharts / QML / OpenGL) to keep the footprint tiny.
// Visual style follows GNOME System Monitor's "Resources" page.
#pragma once
#include <QDateTime>
#include "history.h"
#include <QMouseEvent>
#include <QPainter>
#include <QLinearGradient>
#include <QPainterPath>
#include <QPolygonF>
#include <QGridLayout>
#include <QLabel>
#include <QResizeEvent>
#include <QVBoxLayout>
#include <QToolTip>
#include <QWidget>
#include <cmath>
#include <functional>
#include <vector>

namespace Col {
inline bool g_dark = true;   // follows the desktop theme (set from main.cpp)
inline QColor window() { return g_dark ? QColor(0x2b, 0x2b, 0x2e) : QColor(0xf6, 0xf5, 0xf4); }
inline QColor plotBg() { return g_dark ? QColor(0x1e, 0x1e, 0x20) : QColor(0xff, 0xff, 0xff); }
inline QColor grid()   { return g_dark ? QColor(0x3a, 0x3a, 0x3e) : QColor(0xe3, 0xe2, 0xdf); }
inline QColor frame()  { return g_dark ? QColor(0x4a, 0x4a, 0x4f) : QColor(0xc0, 0xbf, 0xbc); }
inline QColor text()   { return g_dark ? QColor(0xee, 0xee, 0xf0) : QColor(0x2e, 0x34, 0x36); }
inline QColor dim()    { return g_dark ? QColor(0x9a, 0x9a, 0xa2) : QColor(0x6b, 0x6b, 0x73); }
inline QColor mean()   { return g_dark ? QColor(0xff, 0xff, 0xff) : QColor(0x00, 0x00, 0x00); }
inline QColor cyan()   { return QColor(0x5e, 0xc8, 0xff); }
inline QColor blue()   { return QColor(0x35, 0x84, 0xe4); }
inline QColor orange() { return g_dark ? QColor(0xff, 0x78, 0x00) : QColor(0xe6, 0x61, 0x00); }
inline QColor red()    { return QColor(0xe0, 0x1b, 0x24); }
inline QColor green()  { return g_dark ? QColor(0x33, 0xd1, 0x7a) : QColor(0x26, 0xa2, 0x69); }
inline QColor yellow() { return g_dark ? QColor(0xf6, 0xd3, 0x2d) : QColor(0xc8, 0x88, 0x00); }
inline QColor pink()   { return QColor(0xff, 0x7a, 0xc6); }
inline QColor heat(double v, double warm, double hot, double crit) {
    if (std::isnan(v)) return dim();
    if (v >= crit) return QColor(0xff, 0x3b, 0x30);
    if (v >= hot) return QColor(0xff, 0x87, 0x00);
    if (v >= warm) return yellow();
    return green();
}
inline QColor thread(int i) {
    QColor c;
    c.setHsvF(std::fmod(i * 0.6180339887, 1.0), (i % 3 == 0) ? 0.85 : 0.6, (i % 2) ? 0.95 : 0.85);
    return c;
}
}  // namespace Col

// HTML snippets are written with the dark-theme colour literals; remap them for the light theme
inline QString th(QString s) {
    if (Col::g_dark) return s;
    s.replace("#33d17a", Col::green().name());
    s.replace("#ff7800", Col::orange().name());
    s.replace("#9a9aa2", Col::dim().name());
    s.replace("#eeeef0", Col::text().name());
    return s;
}

inline QString relDur(int s) {
    if (s < 60) return QString("%1 secs").arg(s);
    if (s < 3600) return s % 60 == 0 ? QString("%1 min").arg(s / 60) : QString("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
    if (s < 86400) return s % 3600 == 0 ? QString("%1 hour%2").arg(s / 3600).arg(s / 3600 == 1 ? "" : "s") : QString("%1 h %2 min").arg(s / 3600).arg((s % 3600) / 60);
    return QString("%1 day%2").arg(s / 86400).arg(s / 86400 == 1 ? "" : "s");
}

class ChartWidget : public QWidget {
public:
    struct Series {
        QString name;
        QColor color;
        bool fill = false;
        std::vector<float> data;
        bool secondary = false;   // plotted against its own fixed 0-100 % axis on the right
        float width = 0;          // >0: thick highlight line (e.g. the mean), drawn at this width
    };

    explicit ChartWidget(const QString &unit, QWidget *parent = nullptr) : QWidget(parent), unit_(unit) {
        setMouseTracking(true);
        setAttribute(Qt::WA_OpaquePaintEvent);   // paintEvent covers every pixel: no parent repaint behind it
        setMinimumHeight(100);
        setMinimumWidth(150);
    }
    // Every setting is forwarded to the mirror, the chart that shows the same data when this one is expanded to the full window.
    void setFixedY(double hi) { fixedHi_ = hi; if (mirror_) mirror_->setFixedY(hi); }
    void setUnit(const QString &u) { if (u != unit_) holdTop_ = 0; unit_ = u; if (mirror_) mirror_->setUnit(u); }
    void setMinTop(double v) { minTop_ = v; if (mirror_) mirror_->setMinTop(v); }
    void setMinY(double v) { if (v != loY_) holdTop_ = 0; loY_ = v; if (mirror_) mirror_->setMinY(v); }   // axis starts here instead of 0 (e.g. 25 degC for temperatures)
    void setDecimals(int d) { dec_ = d; if (mirror_) mirror_->setDecimals(d); }
    void setYFormatter(std::function<QString(double)> f) { fmt_ = f; if (mirror_) mirror_->setYFormatter(std::move(f)); }

    // The expand icon in the plot's corner: click calls f (the window expands or collapses this chart).
    void setOnExpand(std::function<void()> f) { onExpand_ = std::move(f); update(); }
    void setExpandedLook(bool on) { expanded_ = on; update(); }
    ChartWidget *mirror() const { return mirror_; }
    void setMirror(ChartWidget *m) {
        mirror_ = m;
        if (!m) return;
        m->setUnit(unit_); m->setFixedY(fixedHi_); m->setMinTop(minTop_); m->setMinY(loY_); m->setDecimals(dec_); m->setYFormatter(fmt_);
    }

    void setSeries(std::vector<Series> s, time_t end, int step) {
        if (mirror_ && mirror_->isVisible()) mirror_->setSeries(s, end, step);   // only copied while the expanded view is on screen
        series_ = std::move(s);
        end_ = end;
        step_ = step;
        dirty_ = true;
        update();
    }

    // Called by the window's ~30 Hz ticker: slide the pre-rendered plot sideways between samples (smooth scrolling).
    // Cheap: nothing is redrawn, an update() is only requested when the pixel offset actually changed.
    void tickScroll() {
        if (dirty_ || shift_P_ <= 0) return;
        const int off = scrollOffset();
        // repaint only when the plot has moved a visible amount: >= 1 px for slow plots, but at most ~15 repaints/s for fast ones
        static const int fps = [] { const char *e = getenv("SYSTEMSTATUS_FPS"); int v = e ? atoi(e) : 30; return v >= 2 && v <= 60 ? v : 30; }();
        const int minStep = std::max(1, shift_P_ / fps);
        if (std::abs(off - lastOff_) >= minStep) update(plot_);
    }

protected:
    void paintEvent(QPaintEvent *ev) override {
        QPainter p(this);
        const bool compact = width() < 420;
        bool sec = false;
        for (const Series &s : series_) sec = sec || s.secondary;
        const int L = sec ? 38 : 6, R = sec ? 34 : (compact ? 50 : 64), T = sec ? 18 : 6, B = 22;
        plot_ = QRect(L, T, width() - L - R, height() - T - B);
        if (plot_.width() < 20 || plot_.height() < 20) return;
        const int W = plot_.width();
bool rerendered = false;
        if (dirty_ || content_.isNull() || contentSize_ != plot_.size() || contentDark_ != Col::g_dark || decor_.size() != size()) { renderContent(sec, L, R, compact); rerendered = true; }

        // the plot itself: a window onto the pre-rendered content, slid sideways by the time since the last sample
        const int off = scrollOffset();
        lastOff_ = off;

        const bool scrollOnly = !decor_.isNull() && !rerendered && plot_.contains(ev->rect());   // a scroll step: margins are unchanged
        if (scrollOnly) p.drawPixmap(plot_.topLeft(), decor_, plot_);   // static background + grid of the plot area
        else p.drawPixmap(0, 0, decor_);                                // everything (also labels and axes)
        p.drawPixmap(plot_.topLeft(), content_, QRect(off, 0, W, plot_.height()));   // the plotted lines, on top of the grid
        p.setPen(QPen(Col::frame(), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(plot_);
        if (hoverX_ >= plot_.left() && hoverX_ <= plot_.right()) {
            p.setPen(QPen(Col::dim(), 1, Qt::DashLine));
            p.drawLine(hoverX_, plot_.top(), hoverX_, plot_.bottom());
            if (hoverY_ >= plot_.top() && hoverY_ <= plot_.bottom()) drawHoverY(p, sec);
        }
        drawExpandIcon(p);
    }

    // Horizontal guide at the mouse height, with the value under it written on the y axis (a chip over the axis labels).
    void drawHoverY(QPainter &p, bool sec) {
        const double f = std::min(1.0, std::max(0.0, double(plot_.bottom() - hoverY_) / std::max(1, plot_.height() - 1)));
        p.setPen(QPen(Col::dim(), 1, Qt::DashLine));
        p.drawLine(plot_.left(), hoverY_, plot_.right(), hoverY_);
        auto chip = [&](const QString &txt, bool rightSide) {
            const QFontMetrics fm(p.font());
            const int w = fm.horizontalAdvance(txt) + 10, h = fm.height() + 2;
            const int x = rightSide ? plot_.right() + 3 : plot_.left() - 3 - w;
            const int y = std::min(height() - h, std::max(0, hoverY_ - h / 2));
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(QPen(Col::frame(), 1));
            p.setBrush(Col::plotBg());
            p.drawRoundedRect(QRectF(x + 0.5, y + 0.5, w, h), 4, 4);
            p.setPen(Col::text());
            p.drawText(QRect(x, y, w + 1, h + 1), Qt::AlignCenter, txt);
            p.setRenderHint(QPainter::Antialiasing, false);
        };
        chip(yText(loY_ + f * (ymax_ - loY_)), true);
        if (sec) chip(QString::number(f * 100.0, 'f', 0) + " %", false);
    }

    // Four corner brackets pointing outwards (expand) or inwards (back to normal size), in a small translucent tile.
    void drawExpandIcon(QPainter &p) {
        if (!onExpand_ || plot_.width() < 80) return;
        iconRect_ = QRect(plot_.right() - 23, plot_.top() + 4, 19, 19);
        p.setRenderHint(QPainter::Antialiasing, true);
        QColor bg = Col::plotBg();
        bg.setAlpha(iconHover_ ? 240 : 175);
        p.setPen(Qt::NoPen);
        p.setBrush(bg);
        p.drawRoundedRect(iconRect_, 4, 4);
        p.setPen(QPen(iconHover_ ? Col::text() : Col::dim(), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        const QRectF r = QRectF(iconRect_).adjusted(5, 5, -5, -5);
        const double l = r.left(), t = r.top(), rr = r.right(), b = r.bottom(), a = 3.4;
        if (!expanded_) {
            p.drawPolyline(QPolygonF({QPointF(l, t + a), QPointF(l, t), QPointF(l + a, t)}));
            p.drawPolyline(QPolygonF({QPointF(rr - a, t), QPointF(rr, t), QPointF(rr, t + a)}));
            p.drawPolyline(QPolygonF({QPointF(rr, b - a), QPointF(rr, b), QPointF(rr - a, b)}));
            p.drawPolyline(QPolygonF({QPointF(l + a, b), QPointF(l, b), QPointF(l, b - a)}));
        } else {
            p.drawPolyline(QPolygonF({QPointF(l, t + a), QPointF(l + a, t + a), QPointF(l + a, t)}));
            p.drawPolyline(QPolygonF({QPointF(rr - a, t), QPointF(rr - a, t + a), QPointF(rr, t + a)}));
            p.drawPolyline(QPolygonF({QPointF(rr, b - a), QPointF(rr - a, b - a), QPointF(rr - a, b)}));
            p.drawPolyline(QPolygonF({QPointF(l + a, b), QPointF(l + a, b - a), QPointF(l, b - a)}));
        }
    }

    // No pixmaps are kept while the chart is hidden (collapsed section, expanded sibling, window in the tray).
    void hideEvent(QHideEvent *e) override {
        content_ = QPixmap();
        decor_ = QPixmap();
        dirty_ = true;
        QWidget::hideEvent(e);
    }

    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && onExpand_ && iconRect_.contains(e->position().toPoint())) { QToolTip::hideText(); onExpand_(); return; }
        QWidget::mousePressEvent(e);
    }

    // Renders background, grid and every series once per sample into content_, one sample wider than the visible plot.
    void renderContent(bool sec, int L, int R, bool compact) {
        const int W = plot_.width(), H = plot_.height();
        const int nAll = series_.empty() ? 0 : int(series_[0].data.size());
        // The first kExtra points lie before the start of the range: the plot runs a little behind real time, so the left edge
        // needs older data to reach the axis. n = the points of the range itself.
        extra_ = nAll - hist::kExtra >= 3 ? hist::kExtra : 0;
        const int n = nAll - extra_;
        // content width Wp = W*n/(n-1): sliding the view by P = Wp - W pixels moves exactly one sample interval
        const int Wp = n >= 3 ? int(std::lround(double(W) * n / (n - 1))) : W;
        shift_P_ = Wp - W;
        const int M = (1 + extra_) * shift_P_;   // left margin of the content: the extra points and one spare spacing
        contentSize_ = plot_.size();
        contentDark_ = Col::g_dark;
        content_ = QPixmap(Wp + M + shift_P_, H);   // spare spacing on the right too: late samples
        content_.fill(Qt::transparent);   // only the lines scroll; background and grid live in the static decor layer, underneath
        QPainter p(&content_);
        p.translate(M, 0);                         // the drawing area starts after the margin
        const QRect rc(0, 0, Wp, H);

        // y scale from the raw samples
        double ymax = fixedHi_ > 0 ? fixedHi_ : minTop_;
        if (fixedHi_ <= 0)
            for (const Series &sr : series_)
                if (!sr.secondary) for (float v : sr.data) if (!std::isnan(v)) ymax = std::max(ymax, double(v));
        if (fixedHi_ <= 0) {
            if (loY_ > 0) {   // axis from loY_ to a top that makes the four grid steps round numbers (e.g. 25 / 45 / 65 / 85 / 105)
                const double raw = (std::max(ymax * 1.04, loY_ + 4) - loY_) / 4;
                double step = 100;
                for (double st : {2.0, 5.0, 10.0, 20.0, 25.0, 50.0}) if (st >= raw) { step = st; break; }
                ymax = loY_ + 4 * step;
            } else {
                ymax = niceCeil(ymax * 1.08);
            }
        }
        if (fixedHi_ <= 0) {
            // keep the axis top steady: it grows at once but only shrinks when the data falls below half of it, so a single
            // peak sliding out of the window does not rescale (and visibly change) the whole plot
            const long long key = (long long)n * step_ * 1000 + (long long)series_.size();
            if (key != holdKey_) { holdKey_ = key; holdTop_ = 0; }
            if (holdTop_ > 0 && ymax < holdTop_ && (ymax - loY_) > (holdTop_ - loY_) * 0.5) ymax = holdTop_;
            holdTop_ = ymax;
        }
        ymax_ = ymax;

        // series: points every few pixels joined by a Catmull-Rom spline (smooth, like System Monitor)
        p.setClipRect(QRect(-M, 0, M + Wp + shift_P_ + 1, H));
        p.setRenderHint(QPainter::Antialiasing, true);
        const bool many = series_.size() > 8;
        const double top = rc.top(), bottom = rc.bottom();
        for (size_t s = 0; s < series_.size(); s++) {
            std::vector<QPointF> pts;
            auto flush = [&]() {
                const int n = int(pts.size());
                if (n == 1) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(series_[s].color);
                    p.drawEllipse(pts[0], 1.8, 1.8);
                } else if (n >= 2 && many) {
                    // cheap smooth line: Catmull-Rom sampled 3x per segment, drawn as one cosmetic polyline
                    QPolygonF poly;
                    // chords of about 2.5 px: long segments (short time ranges) get many sub-points, so curves look round, not angular
                    const int sub = std::max(3, std::min(24, int(std::ceil((pts[1].x() - pts[0].x()) / 2.5))));
                    poly.reserve(n * sub);
                    for (int i = 0; i < n - 1; i++) {
                        const QPointF &p0 = pts[std::max(i - 1, 0)], &p1 = pts[i], &p2 = pts[i + 1], &p3 = pts[std::min(i + 2, n - 1)];
                        for (int k = 0; k < sub; k++) {
                            double t = double(k) / sub, t2 = t * t, t3 = t2 * t;
                            double x = 0.5 * ((2 * p1.x()) + (-p0.x() + p2.x()) * t + (2 * p0.x() - 5 * p1.x() + 4 * p2.x() - p3.x()) * t2 + (-p0.x() + 3 * p1.x() - 3 * p2.x() + p3.x()) * t3);
                            double y = 0.5 * ((2 * p1.y()) + (-p0.y() + p2.y()) * t + (2 * p0.y() - 5 * p1.y() + 4 * p2.y() - p3.y()) * t2 + (-p0.y() + 3 * p1.y() - 3 * p2.y() + p3.y()) * t3);
                            poly << QPointF(x, std::min(bottom, std::max(top, y)));
                        }
                    }
                    poly << pts.back();
                    QPen pen(series_[s].color, series_[s].width > 0 ? series_[s].width : 1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
                    pen.setCosmetic(true);
                    p.setPen(pen);
                    p.drawPolyline(poly);
                } else if (n >= 2) {
                    QPainterPath path;
                    path.moveTo(pts[0]);
                    for (int i = 0; i < n - 1; i++) {
                        const QPointF &p0 = pts[std::max(i - 1, 0)], &p1 = pts[i], &p2 = pts[i + 1], &p3 = pts[std::min(i + 2, n - 1)];
                        QPointF c1 = p1 + (p2 - p0) / 6.0, c2 = p2 - (p3 - p1) / 6.0;
                        c1.setY(std::min(bottom, std::max(top, c1.y())));
                        c2.setY(std::min(bottom, std::max(top, c2.y())));
                        path.cubicTo(c1, c2, p2);
                    }
                    if (series_[s].fill) {
                        QPainterPath fp = path;
                        fp.lineTo(pts.back().x(), bottom);
                        fp.lineTo(pts.front().x(), bottom);
                        fp.closeSubpath();
                        QLinearGradient g(0, top, 0, bottom);
                        QColor c1 = series_[s].color, c2 = series_[s].color;
                        c1.setAlpha(110); c2.setAlpha(8);
                        g.setColorAt(0, c1); g.setColorAt(1, c2);
                        p.fillPath(fp, g);
                    }
                    p.setPen(QPen(series_[s].color, many ? 1.1 : 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                    p.setBrush(Qt::NoBrush);
                    p.drawPath(path);
                }
                pts.clear();
            };
            // One point per sample (or per group of samples when they are denser than ~4 px), placed at the sample's exact
            // position: the content slides by exactly one sample spacing per second, so what is already drawn never changes.
            // Groups are tied to absolute sample times, so their boundaries do not move when the data window moves.
            const std::vector<float> &d = series_[s].data;
            const int nn = int(d.size());
            const double spacing = double(Wp) / std::max(1, nn - extra_);
            const int g = many ? std::max(1, int(std::ceil(4.0 / spacing))) : 1;
            const long long absBase = (long long)(end_ / std::max(1, step_)) - (nn - 1);
            auto floorDiv = [](long long a, long long b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
            long long curG = 0; double sumV = 0, sumX = 0; int k = 0;
            auto addPt = [&]() {
                if (!k) return;
                const double v = sumV / k;
                const double y = bottom - std::min(1.0, std::max(0.0, series_[s].secondary ? v / 100.0 : (v - loY_) / (ymax - loY_))) * (rc.height() - 1);
                pts.emplace_back(rc.left() + sumX / k, y);
                sumV = sumX = 0; k = 0;
            };
            for (int i = 0; i < nn; i++) {
                if (std::isnan(d[i])) { addPt(); flush(); continue; }
                const long long gid = floorDiv(absBase + i, g);
                if (k && gid != curG) addPt();
                curG = gid;
                sumV += d[i]; sumX += (i + 1.0 - extra_) * spacing; k++;   // the newest sample sits at the very end of the content: the line always reaches the right edge
            }
            addPt();
            flush();
        }
        p.setClipping(false);
        p.end();
        renderDecor(sec, L, R, compact);
        dirty_ = false;
    }

    // Window colour, time labels and y labels, cached so a scroll step only has to copy pixmaps.
    void renderDecor(bool sec, int L, int R, bool compact) {
        decor_ = QPixmap(size());
        QPainter p(&decor_);
        p.fillRect(rect(), Col::window());
        p.fillRect(plot_, Col::plotBg());
        const int W = plot_.width();
        const double ymax = ymax_;
        // time labels (fixed, relative to now) and y labels
        const int span = series_.empty() ? 0 : (int(series_[0].data.size()) - extra_) * step_;   // the range itself, without the extra points before it
        int nt = 6;
        if (span >= 604800) nt = 7; else if (span == 300 || span == 900 || span == 36000) nt = 5;
        p.setPen(QPen(Col::grid(), 1));   // static grid: it never moves, only the plotted lines do
        for (int i = 1; i < 4; i++) {
            int y = plot_.bottom() - i * (plot_.height() - 1) / 4;
            p.drawLine(plot_.left(), y, plot_.right(), y);
        }
        for (int k = 1; k < nt; k++) {
            int x = plot_.left() + k * (W - 1) / nt;
            p.drawLine(x, plot_.top(), x, plot_.bottom());
        }
        QFont f = font();
        f.setPixelSize(compact ? 10 : 11);
        p.setFont(f);
        const int every = W < 260 ? 2 : 1;
        for (int k = 0; k < nt; k++) {
            int x = plot_.left() + k * (W - 1) / nt;
            if (span && k % every == 0) {
                p.setPen(Col::dim());
                p.drawText(QRect(x + 4, plot_.bottom() + 4, 80, 14), Qt::AlignLeft | Qt::AlignVCenter, relDur(span * (nt - k) / nt));
            }
        }
        // y labels: right side normally. With a second axis: only "0" and the top value on each side,
        // the unit once above the axis (left: primary, right: green secondary).
        if (sec) {
            QFont uf = font();
            uf.setPixelSize(10);
            p.setFont(uf);
            p.setPen(Col::dim());
            p.drawText(QRect(0, 1, L - 5, 14), Qt::AlignRight | Qt::AlignVCenter, unit_);
            p.drawText(QRect(0, plot_.top() - 7, L - 5, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(ymax, 'g', 3));
            p.drawText(QRect(0, plot_.bottom() - 7, L - 5, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(loY_, 'g', 3));
            p.setPen(Col::green());
            p.drawText(QRect(plot_.right() + 6, 1, R - 6, 14), Qt::AlignLeft | Qt::AlignVCenter, "%");
            p.drawText(QRect(plot_.right() + 6, plot_.top() - 7, R - 6, 14), Qt::AlignLeft | Qt::AlignVCenter, "100");
            p.drawText(QRect(plot_.right() + 6, plot_.bottom() - 7, R - 6, 14), Qt::AlignLeft | Qt::AlignVCenter, "0");
            p.setFont(f);
        } else {
            p.setPen(Col::dim());
            for (int i = 4; i >= 0; i--) {   // a label on every grid line: 0, 25, 50, 75, 100 %
                int y = plot_.bottom() - i * (plot_.height() - 1) / 4;
                p.drawText(QRect(plot_.right() + 6, y - 8, R - 6, 16), Qt::AlignLeft | Qt::AlignVCenter, (i == 0 && loY_ <= 0) ? QString("0") : yText(loY_ + (ymax - loY_) * i / 4.0));
            }
        }

    }

    int scrollOffset() const {
        if (shift_P_ <= 0 || dirty_) return 0;
        // Position = wall-clock time since the newest plotted bucket began, in sample spacings. It depends only on the time of
        // day, so a late sample, a slow render or a timer hiccup can never make the plot stand still; the swap to freshly
        // rendered content (which is shifted by exactly one spacing) is seamless. Up to two spacings are allowed.
        const double bs = 1000.0 * std::max(1, step_);
        const double start = double(end_ / std::max(1, step_)) * bs;
        // Display buffer: the plot runs kDelayMs behind real time, so a sample that arrives a little late (sampling and
        // rendering take time) is already in place before the line has to show it. Phase 1 = the newest sample at the edge.
        static const double kDelayMs = [] { const char *e = getenv("SYSTEMSTATUS_DELAY_MS"); return e ? atof(e) : 500.0; }();
        const double ph = std::min(2.0, std::max(-1.0, (double(QDateTime::currentMSecsSinceEpoch()) - start - kDelayMs) / bs));
        return int(std::lround((ph + 1.0 + extra_) * shift_P_));   // the content has the extra points and one spare spacing on the left
    }

    void mouseMoveEvent(QMouseEvent *e) override {
        const bool onIcon = onExpand_ && iconRect_.contains(e->position().toPoint());
        if (onIcon != iconHover_) { iconHover_ = onIcon; setCursor(onIcon ? Qt::PointingHandCursor : Qt::ArrowCursor); }
        if (onIcon) {
            hoverX_ = hoverY_ = -1;
            update();
            QToolTip::showText(e->globalPosition().toPoint() + QPoint(14, 14), expanded_ ? "Back to normal size (Esc)" : "Expand to the full window", this);
            return;
        }
        hoverX_ = int(e->position().x());
        hoverY_ = int(e->position().y());
        update();
        if (series_.empty() || plot_.width() < 20) return;
        const int n = int(series_[0].data.size());
        int c = hoverX_ - plot_.left();
        if (c < 0 || c >= plot_.width() || n < 1) { QToolTip::hideText(); return; }
        // pixel -> sample: sample i is drawn at (i + 1) * spacing in the content, which starts shift_P_ before the plot
        const double spacing = double(plot_.width() + shift_P_) / std::max(1, n - extra_);
        const int idx = std::min(n - 1, std::max(0, int(std::lround((c + lastOff_ - (1 + extra_) * shift_P_) / spacing)) - 1 + extra_));
        const time_t t = time_t((end_ / std::max(1, step_)) - (n - 1 - idx)) * std::max(1, step_);
        QString tip = QDateTime::fromSecsSinceEpoch(t).toString("ddd dd MMM hh:mm:ss");
        const size_t maxLines = 12;
        for (size_t s = 0; s < series_.size() && s < maxLines; s++) {
            const float v = idx < int(series_[s].data.size()) ? series_[s].data[idx] : float(NAN);
            tip += QString("\n%1: %2").arg(series_[s].name, std::isnan(v) ? QString("–") : (series_[s].secondary ? QString("%1 %").arg(v, 0, 'f', 0) : (fmt_ ? fmt_(v) : QString("%1 %2").arg(v, 0, 'f', dec_).arg(unit_))));
        }
        if (series_.size() > maxLines) tip += QString("\n… %1 more").arg(series_.size() - maxLines);
        QToolTip::showText(e->globalPosition().toPoint() + QPoint(14, 14), tip, this);
    }
    void leaveEvent(QEvent *) override { hoverX_ = hoverY_ = -1; iconHover_ = false; unsetCursor(); QToolTip::hideText(); update(); }

private:
    QString unit_;
    std::vector<Series> series_;
    std::function<QString(double)> fmt_;
    time_t end_ = 0;
    int step_ = 1, dec_ = 1, hoverX_ = -1, hoverY_ = -1;
    double fixedHi_ = 0, minTop_ = 1, ymax_ = 1, loY_ = 0;
    double holdTop_ = 0;       // y-axis top kept between renders (see renderContent)
    long long holdKey_ = 0;
    QRect plot_;
    QPixmap content_, decor_;       // pre-rendered plot area (one sample wider than the view) / labels and background
    QSize contentSize_;
    bool contentDark_ = true, dirty_ = true;
    int shift_P_ = 0, lastOff_ = -1, extra_ = 0;
    ChartWidget *mirror_ = nullptr;   // the full-window twin of this chart
    std::function<void()> onExpand_;
    QRect iconRect_;
    bool expanded_ = false, iconHover_ = false;

    QString yText(double v) const {
        if (fmt_) return fmt_(v);
        return QString::number(v, 'f', v >= 10 ? 0 : 1) + " " + unit_;
    }
    static double niceCeil(double v) {
        if (v <= 0) return 1;
        double e = std::pow(10.0, std::floor(std::log10(v)));
        for (double m : {1.0, 2.0, 2.5, 5.0, 10.0}) if (m * e >= v) return m * e;
        return 10 * e;
    }
};

// System Monitor style CPU legend: colour swatch, name, usage, plus temperature and frequency.
class CpuLegend : public QWidget {
public:
    explicit CpuLegend(QWidget *parent = nullptr) : QWidget(parent) {}
    void setData(std::vector<float> use, std::vector<float> temp, std::vector<float> freq, double warm, double hot, double crit, double base = 0) {
        base_ = base;
        bool sizeChanged = use.size() != use_.size();
        use_ = std::move(use); temp_ = std::move(temp); freq_ = std::move(freq);
        warm_ = warm; hot_ = hot; crit_ = crit;
        if (sizeChanged) updateGeometry();
        update();
    }
    QSize sizeHint() const override { return QSize(800, rowsFor(width() > 0 ? width() : 1100) * kRow + 4); }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override { return rowsFor(w) * kRow + 4; }
    void resizeEvent(QResizeEvent *) override { updateGeometry(); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        const int n = int(use_.size());
        if (!n) return;
        const int cols = colsFor(width()), rows = rowsFor(width());
        const int cw = width() / cols;
        QFont f = font();
        f.setPixelSize(13);
        p.setFont(f);
        for (int i = 0; i < n; i++) {
            const int cx = (i / rows) * cw, y = (i % rows) * kRow + 2;
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(Qt::NoPen);
            QColor tc = Col::thread(i);
            QLinearGradient g(0, y + 4, 0, y + 18);              // subtle top-to-bottom shading
            g.setColorAt(0, tc.lighter(118));
            g.setColorAt(1, tc.darker(108));
            p.setBrush(g);
            p.drawRoundedRect(QRectF(cx + 3, y + 4, 18, 14), 5, 5);
            p.setRenderHint(QPainter::Antialiasing, false);
            p.setPen(Col::text());
            p.drawText(QRect(cx + 30, y, 58, kRow), Qt::AlignLeft | Qt::AlignVCenter, QString("CPU%1").arg(i));
            p.drawText(QRect(cx + 72, y, 44, kRow), Qt::AlignRight | Qt::AlignVCenter, QString::number(use_[i], 'f', 0) + "%");
            p.setPen(Col::heat(temp_[i], warm_, hot_, crit_));
            p.drawText(QRect(cx + 120, y, 36, kRow), Qt::AlignRight | Qt::AlignVCenter, std::isnan(temp_[i]) ? QString("–") : QString::number(temp_[i], 'f', 0) + "°");
            p.setPen((base_ > 0 && freq_[i] > base_ + 50) ? Col::blue() : Col::dim());   // blue = running in turbo
            p.drawText(QRect(cx + 162, y, 66, kRow), Qt::AlignRight | Qt::AlignVCenter, std::isnan(freq_[i]) ? QString("–") : QString::number(freq_[i] / 1000.0, 'f', 2) + " GHz");
        }
    }

private:
    static constexpr int kRow = 22;
    std::vector<float> use_, temp_, freq_;
    double warm_ = 66, hot_ = 80, crit_ = 89, base_ = 0;
    static int colsFor(int w) { return std::max(1, w / 240); }
    int rowsFor(int w) const { return std::max(1, (int(use_.size()) + colsFor(w) - 1) / colsFor(w)); }
};

// Capacity bar with percentage inside.
class UsageBar : public QWidget {
public:
    explicit UsageBar(QWidget *parent = nullptr) : QWidget(parent) { setFixedHeight(16); }
    void setValue(double frac, const QString &label) {
        if (frac == frac_ && label == label_) return;
        frac_ = frac; label_ = label;
        update();
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        QRectF r = rect().adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(Qt::NoPen);
        p.setBrush(Col::plotBg());
        p.drawRoundedRect(r, 4, 4);
        if (frac_ >= 0) {
            QColor c = frac_ >= 0.95 ? QColor(0xff, 0x3b, 0x30) : frac_ >= 0.85 ? QColor(0xff, 0x87, 0x00) : frac_ >= 0.70 ? Col::yellow() : Col::green();
            p.setBrush(c);
            p.drawRoundedRect(QRectF(r.left(), r.top(), std::max(8.0, r.width() * frac_), r.height()), 4, 4);
        }
        QFont f = font();
        f.setPixelSize(10);
        f.setBold(true);
        p.setFont(f);
        p.setPen(frac_ > 0.45 ? QColor(0x10, 0x12, 0x16) : (frac_ >= 0 ? Col::text() : Col::dim()));
        p.drawText(r.adjusted(6, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, label_);
    }
private:
    double frac_ = -2;
    QString label_;
};

// Small arrow / dot icons used next to the statistics (like System Monitor).
class IconWidget : public QWidget {
public:
    enum Kind { Down, Up, Dot };
    IconWidget(Kind k, QColor c, QWidget *parent = nullptr) : QWidget(parent), kind_(k), col_(c) { setFixedSize(40, 40); }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(col_);
        if (kind_ == Dot) { p.drawEllipse(QPointF(20, 20), 7, 7); return; }
        QPolygonF a;
        if (kind_ == Down) a << QPointF(12, 4) << QPointF(28, 4) << QPointF(28, 18) << QPointF(36, 18) << QPointF(20, 36) << QPointF(4, 18) << QPointF(12, 18);
        else a << QPointF(12, 36) << QPointF(28, 36) << QPointF(28, 22) << QPointF(36, 22) << QPointF(20, 4) << QPointF(4, 22) << QPointF(12, 22);
        p.drawPolygon(a);
    }
private:
    Kind kind_;
    QColor col_;
};

// Grid whose column count follows the available width (cells wrap horizontally and stack vertically).
class ReflowGrid : public QWidget {
public:
    explicit ReflowGrid(int minCellWidth, QWidget *parent = nullptr) : QWidget(parent), minW_(minCellWidth) {
        grid_ = new QGridLayout(this);
        grid_->setContentsMargins(0, 0, 0, 0);
        grid_->setHorizontalSpacing(12);
        grid_->setVerticalSpacing(12);
    }
    void addCell(QWidget *w) { cells_.push_back(w); relayout(std::max(1, cols_)); }
protected:
    void resizeEvent(QResizeEvent *e) override {
        QWidget::resizeEvent(e);
        int c = std::max(1, (width() + 12) / (minW_ + 12));
        if (c != cols_) relayout(c);
    }
private:
    int minW_, cols_ = 0;
    QGridLayout *grid_;
    std::vector<QWidget *> cells_;
    void relayout(int cols) {
        for (int i = 0; i < grid_->columnCount(); i++) grid_->setColumnStretch(i, 0);
        while (grid_->count()) delete grid_->takeAt(0);
        cols_ = cols;
        for (size_t i = 0; i < cells_.size(); i++) grid_->addWidget(cells_[i], int(i) / cols, int(i) % cols, Qt::AlignTop);
        for (int i = 0; i < cols; i++) grid_->setColumnStretch(i, 1);
        grid_->setRowStretch(int(cells_.size() + cols - 1) / cols, 1);
        updateGeometry();
    }
};

// Captioned plot: title above, value text below. The "big" variant (the expanded twin) has no height limit.
class PlotCell : public QWidget {
public:
    PlotCell(const QString &title, ChartWidget *chart, QWidget *parent = nullptr, bool big = false) : QWidget(parent), chart_(chart) {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(3);
        title_ = new QLabel(title);
        title_->setObjectName("plotTitle");
        title_->setTextFormat(Qt::RichText);
        title_->setVisible(!title.isEmpty());
        v->addWidget(title_);
        if (big) {
            chart->setMinimumHeight(220);
        } else {
            chart->setMinimumHeight(104);
            chart->setMaximumHeight(130);
        }
        v->addWidget(chart, big ? 1 : 0);
        value_ = new QLabel;
        value_->setTextFormat(Qt::RichText);
        value_->setStyleSheet("font-size:12px;");
        v->addWidget(value_);
    }
    ChartWidget *chart() { return chart_; }
    // Text and title are copied to the twin, the cell shown in the expanded view.
    void setTwin(PlotCell *t) { twin_ = t; }
    void setText(const QString &t) { value_->setText(th(t)); if (twin_) twin_->setText(t); }
    void setTitle(const QString &t) { title_->setText(th(t)); title_->setVisible(!t.isEmpty()); }
    void setTwinTitle(const QString &t) { if (twin_) twin_->setTitle(t); }
private:
    ChartWidget *chart_;
    QLabel *title_, *value_;
    PlotCell *twin_ = nullptr;
};
