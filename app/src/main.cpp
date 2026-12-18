#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QFileSystemWatcher>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLockFile>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSocketNotifier>
#include <QStyle>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QScrollBar>
#include <QToolButton>
#include <QTimer>
#include <QDateTime>
#include <QVBoxLayout>
#include <QMainWindow>
#include <csignal>
#include <map>
#include <ctime>

#include "history.h"
#include "sampler.h"
#include "widgets.h"

static int g_sigPipe[2] = {-1, -1};
static void onSigUsr1(int) { char c = 1; if (write(g_sigPipe[1], &c, 1) < 0) {} }
static void onSigQuit(int) { char c = 'q'; if (write(g_sigPipe[1], &c, 1) < 0) {} }

// App icon: blue-to-teal tile, a monitor showing a plot, and a magnifying glass over its corner.
static QPixmap drawIcon(int s) {
    QPixmap pm(s, s);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const double u = s / 128.0;
    auto W = [&](double w) { return std::max(1.2, w * u); };
    QPainterPath tile;
    tile.addRoundedRect(QRectF(3 * u, 3 * u, s - 6 * u, s - 6 * u), 28 * u, 28 * u);
    QLinearGradient bg(0, 0, s, s);
    bg.setColorAt(0, QColor(0x3b, 0x82, 0xf6));
    bg.setColorAt(1, QColor(0x0d, 0x9f, 0x9b));
    p.fillPath(tile, bg);
    p.setClipPath(tile);
    QLinearGradient sheen(0, 0, 0, s * 0.5);
    sheen.setColorAt(0, QColor(255, 255, 255, 55));
    sheen.setColorAt(1, QColor(255, 255, 255, 0));
    p.fillRect(QRectF(0, 0, s, s * 0.5), sheen);

    // monitor: stand, then screen
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255));
    p.drawRoundedRect(QRectF(54 * u, 80 * u, 20 * u, 18 * u), 3 * u, 3 * u);          // neck
    p.drawRoundedRect(QRectF(38 * u, 94 * u, 52 * u, 10 * u), 5 * u, 5 * u);          // base
    const QRectF scr(16 * u, 20 * u, 96 * u, 64 * u);
    p.drawRoundedRect(scr, 10 * u, 10 * u);                                           // bezel
    p.setBrush(QColor(0x0f, 0x1f, 0x35));
    p.drawRoundedRect(scr.adjusted(6 * u, 6 * u, -6 * u, -6 * u), 5 * u, 5 * u);      // screen
    // plot on the screen
    const std::vector<QPointF> pts = {{26, 70}, {42, 54}, {56, 63}, {74, 38}, {90, 48}, {102, 34}};
    QPainterPath line;
    line.moveTo(pts[0] * u);
    for (size_t i = 0; i + 1 < pts.size(); i++) {
        const QPointF p0 = pts[i ? i - 1 : 0] * u, p1 = pts[i] * u, p2 = pts[i + 1] * u, p3 = pts[std::min(i + 2, pts.size() - 1)] * u;
        line.cubicTo(p1 + (p2 - p0) / 6.0, p2 - (p3 - p1) / 6.0, p2);
    }
    p.setClipPath(tile);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0x5e, 0xf0, 0xa8), W(5.5), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(line);

    // magnifying glass over the bottom-right corner of the screen
    const QPointF c(88 * u, 74 * u);
    const double r = 19 * u;
    p.setPen(QPen(QColor(0xff, 0x78, 0x00), W(10), Qt::SolidLine, Qt::RoundCap));
    p.drawLine(c + QPointF(r * 0.72, r * 0.72), QPointF(116 * u, 104 * u));            // handle
    {   // lens: a zoomed-in piece of the plot
        p.save();
        QPainterPath lens;
        lens.addEllipse(c, r, r);
        p.setClipPath(lens, Qt::IntersectClip);
        p.fillPath(lens, QColor(0x0f, 0x1f, 0x35));
        p.translate(c);
        p.scale(1.9, 1.9);
        p.translate(-QPointF(83, 46) * u);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0x5e, 0xf0, 0xa8), W(4), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(line);
        p.restore();
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0x1d, 0x4e, 0x89, 110), W(13)));
    p.drawEllipse(c, r, r);                                                            // soft edge for contrast
    p.setPen(QPen(QColor(255, 255, 255), W(8)));
    p.drawEllipse(c, r, r);                                                            // lens rim
    return pm;
}

// Small line icons for the Usage / Temperature / Frequency buttons, drawn in code (no image files), two colours:
// normal text colour when unchecked, the highlight colour when the button is selected.
static QPixmap metricGlyph(int kind, const QColor &c) {
    const qreal dpr = 3.0;
    QPixmap pm(int(24 * dpr * 0.75), int(24 * dpr * 0.75));   // 18 x 18 logical px
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(0.75, 0.75);                                       // drawn on a 24 x 24 grid
    QPen pen(c, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    if (kind == 0) {                                           // usage: bar chart
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(QRectF(3.5, 13, 4.5, 8), 1.4, 1.4);
        p.drawRoundedRect(QRectF(9.75, 7, 4.5, 14), 1.4, 1.4);
        p.drawRoundedRect(QRectF(16, 3, 4.5, 18), 1.4, 1.4);
    } else if (kind == 1) {                                    // temperature: thermometer
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(9.5, 2.5, 5, 13), 2.5, 2.5);
        p.drawLine(QPointF(12, 9), QPointF(12, 15));
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawEllipse(QPointF(12, 17.7), 4.4, 4.4);
        p.setPen(pen);
        p.drawLine(QPointF(17.5, 5), QPointF(20, 5));          // scale ticks
        p.drawLine(QPointF(17.5, 9), QPointF(20, 9));
    } else if (kind == 3) {                                    // clear history: trash can
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawLine(QPointF(4, 6.5), QPointF(20, 6.5));         // lid
        QPainterPath handle;
        handle.moveTo(9.5, 6.5); handle.lineTo(9.5, 4.2); handle.lineTo(14.5, 4.2); handle.lineTo(14.5, 6.5);
        p.drawPath(handle);
        p.drawRoundedRect(QRectF(6.5, 9.5, 11, 11), 2.2, 2.2); // bin
        p.drawLine(QPointF(10.2, 12.8), QPointF(10.2, 17.2));
        p.drawLine(QPointF(13.8, 12.8), QPointF(13.8, 17.2));
    } else if (kind == 4) {                                    // video memory: chip with pins
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(5, 6.5, 14, 11), 2.2, 2.2);
        for (double x : {8.5, 12.0, 15.5}) { p.drawLine(QPointF(x, 3.2), QPointF(x, 6.5)); p.drawLine(QPointF(x, 17.5), QPointF(x, 20.8)); }
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(QRectF(8.4, 10, 7.2, 4), 1.2, 1.2);
    } else if (kind == 5) {                                    // fan: three blades in a ring
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(12, 12), 9.3, 9.3);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        for (int i = 0; i < 3; i++) {
            p.save();
            p.translate(12, 12);
            p.rotate(i * 120.0);
            p.drawEllipse(QPointF(0, -4.6), 2.6, 4.2);
            p.restore();
        }
        p.drawEllipse(QPointF(12, 12), 1.6, 1.6);
    } else if (kind == 6) {                                    // power: lightning bolt
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawPolygon(QPolygonF({QPointF(13.5, 2), QPointF(5.5, 13.2), QPointF(11, 13.2), QPointF(10, 22), QPointF(18.5, 10.2), QPointF(13, 10.2)}));
    } else {                                                   // frequency: sine wave
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        QPainterPath path;
        path.moveTo(2.5, 12);
        path.cubicTo(5.2, 2.5, 9.2, 2.5, 12, 12);
        path.cubicTo(14.8, 21.5, 18.8, 21.5, 21.5, 12);
        p.drawPath(path);
    }
    return pm;
}
static QIcon metricIcon(int kind) {
    const bool d = Col::g_dark;
    QIcon ic;
    ic.addPixmap(metricGlyph(kind, d ? QColor("#c8c8d0") : QColor("#3d3846")), QIcon::Normal, QIcon::Off);
    ic.addPixmap(metricGlyph(kind, d ? QColor("#ffffff") : QColor("#10243a")), QIcon::Normal, QIcon::On);
    return ic;
}

static QIcon makeIcon() {
    QIcon ic;
    for (int s : {16, 22, 32, 48, 64, 128, 256}) ic.addPixmap(drawIcon(s));
    return ic;
}

static QString humanBytes(uint64_t b) {
    double v = double(b);
    const char *u[] = {"bytes", "KiB", "MiB", "GiB", "TiB", "PiB"};
    int i = 0;
    while (v >= 1024 && i < 5) { v /= 1024; i++; }
    return i == 0 ? QString("%1 bytes").arg(b) : QString("%1 %2").arg(v, 0, 'f', v >= 100 ? 0 : 1).arg(u[i]);
}
static QString humanRate(double mbs) {  // always megabytes per second
    return QString("%1 MB/s").arg(mbs, 0, 'f', mbs >= 100 ? 0 : (mbs >= 10 ? 1 : 2));
}
static QString humanSize10(uint64_t b) {  // decimal, like the drive label
    double v = double(b);
    const char *u[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    int i = 0;
    while (v >= 1000 && i < 5) { v /= 1000; i++; }
    return QString("%1 %2").arg(v, 0, 'f', i >= 3 ? 1 : 0).arg(u[i]);
}

class Section : public QWidget {
public:
    Section(const QString &title, QWidget *content) {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(6);
        auto *btn = new QToolButton;
        btn->setObjectName("sec");
        btn->setText(title);
        btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        btn->setArrowType(Qt::DownArrow);
        btn->setCheckable(true);
        btn->setChecked(true);
        btn->setAutoRaise(true);
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QToolButton::toggled, this, [btn, content](bool on) {
            content->setVisible(on);
            btn->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        });
        v->addWidget(btn);
        v->addWidget(content);
    }
};

class DiskBlock : public QWidget {
public:
    DiskBlock(const DiskState &d, int idx) : idx_(idx) {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(4);
        name_ = QString::fromStdString(d.name);
        size_ = humanSize10(d.sizeBytes);
        title_ = new QLabel;
        title_->setTextFormat(Qt::RichText);
        title_->setMinimumWidth(0);
        title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        title_->setToolTip(QString("%1\n%2 · %3").arg(QString::fromStdString(d.model), QString::fromStdString(d.type), size_));
        v->addWidget(title_);
        auto *c = new ChartWidget("MB/s");
        c->setMinTop(0.25);
        c->setYFormatter([](double x) { return humanRate(x); });
        cell_ = new PlotCell("", c);
        v->addWidget(cell_);
    }
    int idx() const { return idx_; }
    ChartWidget *chart() { return cell_->chart(); }
    PlotCell *cell() { return cell_; }

    // "nvme0n1 2.0 TB (20.0 GB used) 33 °C"   or   "sdb 12.0 TB (not mounted)"
    void updateText(const DiskState &d) {
        QString state = d.totalBytes ? QString("(%1 used)").arg(humanSize10(d.usedBytes)) : QString("(not mounted)");
        QString temp = std::isnan(d.tempC) ? QString() : QString(" &nbsp;%1 °C").arg(d.tempC, 0, 'f', 0);
        const QString title = QString("<b>%1</b> &nbsp;<span style='color:#9a9aa2'>%2 %3</span>%4").arg(name_, size_, state, temp);
        title_->setText(th(title));
        cell_->setTwinTitle(title);
        cell_->setText(QString("<span style='color:#3584e4'>▼ Read</span> %1 &nbsp; <span style='color:#ff7800'>▲ Write</span> %2<br>"
                               "<span style='color:#33d17a'>● Active time</span> %3 % &nbsp;·&nbsp; Response %4 ms")
                           .arg(humanRate(d.readMBs), humanRate(d.writeMBs)).arg(d.busy, 0, 'f', 0).arg(d.respMs, 0, 'f', 1));
    }

private:
    int idx_;
    QString name_, size_;
    QLabel *title_;
    PlotCell *cell_;
};

// One NVIDIA GPU: name and memory size, buttons to pick what the plot shows, the plot, and a one-line summary below it.
class GpuBlock : public QWidget {
public:
    struct Metric { const char *button, *title; int icon; };
    static const Metric *metrics() {   // order = the GPU's metrics in the history
        static const Metric k[] = {{"Utilization", "utilization", 0}, {"VRAM", "video memory used", 4}, {"Temperature", "temperature", 1},
                                   {"Fan", "fan speed", 5}, {"Power", "power draw", 6}, {"Clock", "graphics clock", 2}};
        return k;
    }
    static constexpr int kCount = Sampler::kGpuMetrics;

    GpuBlock(const GpuState &g, int idx) : idx_(idx) {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(4);
        name_ = QString::fromStdString(g.name);
        auto *title = new QLabel(QString("<b>%1</b> &nbsp;<span style='color:#9a9aa2'>%2</span>").arg(name_, humanBytes(g.memTotal)));
        title->setTextFormat(Qt::RichText);
        v->addWidget(title);
        auto *row = new QHBoxLayout;
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(6);
        auto *grp = new QButtonGroup(this);
        grp->setExclusive(true);
        for (int i = 0; i < kCount; i++) {
            auto *b = new QPushButton(metrics()[i].button);
            b->setObjectName("range");
            b->setCheckable(true);
            b->setCursor(Qt::PointingHandCursor);
            b->setIcon(metricIcon(metrics()[i].icon));
            b->setIconSize(QSize(18, 18));
            if (i == 0) b->setChecked(true);
            grp->addButton(b, i);
            btns_.push_back(b);
            row->addWidget(b);
        }
        row->addStretch();
        connect(grp, &QButtonGroup::idClicked, this, [this](int id) { metric_ = id; if (onChange) onChange(); });
        v->addLayout(row);
        if (const char *e = getenv("SYSTEMSTATUS_GPU_METRIC")) { const int i = atoi(e); if (i > 0 && i < kCount) selectMetric(i); }   // test hook
        chart_ = new ChartWidget("%");
        cell_ = new PlotCell("", chart_);
        v->addWidget(cell_);
    }
    int idx() const { return idx_; }
    int metric() const { return metric_; }
    ChartWidget *chart() { return chart_; }
    PlotCell *cell() { return cell_; }
    const QString &name() const { return name_; }
    QPushButton *button(int i) { return btns_[i]; }
    void refreshIcons() { for (int i = 0; i < kCount; i++) btns_[i]->setIcon(metricIcon(metrics()[i].icon)); }
    void selectMetric(int i) { metric_ = i; btns_[i]->setChecked(true); }
    std::function<void()> onChange;

private:
    int idx_, metric_ = 0;
    QString name_;
    QList<QPushButton *> btns_;
    ChartWidget *chart_;
    PlotCell *cell_;
};

class MainWindow : public QMainWindow {
public:
    bool quitting = false;

    MainWindow(Sampler &s, History &h, UsageRing &ring) : s_(s), h_(h), ring_(ring) {
        setWindowTitle("System Status " APP_VERSION);
        setWindowIcon(makeIcon());
        resize(1200, 900);

        auto *central = new QWidget;
        auto *root = new QVBoxLayout(central);
        root->setContentsMargins(16, 10, 16, 10);
        root->setSpacing(8);

        auto *head = new QHBoxLayout;
        auto *title = new QLabel("<span style='color:#5ec8ff'>◆</span> <b>System Status</b>");
        title->setStyleSheet("font-size:16px;");
        auto *model = new QLabel(QString("%1 · %2 threads").arg(QString::fromStdString(s.cpuModel)).arg(s.threads.size()));
        model->setObjectName("dim");
        head->addWidget(title);
        head->addSpacing(12);
        head->addWidget(model);
        head->addSpacing(14);
        turboBtn_ = new QPushButton;
        turboBtn_->setObjectName("turbo");
        turboBtn_->setCursor(Qt::PointingHandCursor);
        connect(turboBtn_, &QPushButton::clicked, this, [this] { toggleTurbo(); });
        head->addWidget(turboBtn_);
        head->addStretch();
        auto *rangeLbl = new QLabel("Time range");
        rangeLbl->setObjectName("dim");
        head->addWidget(rangeLbl);
        auto *range = new QComboBox;
        range->setObjectName("range");
        range->setCursor(Qt::PointingHandCursor);
        static const struct { const char *label; int secs; } kRanges[] = {
            {"30 seconds", 30}, {"1 minute", 60}, {"5 minutes", 300}, {"30 minutes", 1800}, {"1 hour", 3600},
            {"10 hours", 36000}, {"24 hours", 86400}, {"1 week", 604800}, {"1 month", 2592000}};
        for (const auto &r : kRanges) range->addItem(r.label, r.secs);
        range->setCurrentIndex(1);   // default: 1 minute
        if (const char *e = getenv("SYSTEMSTATUS_RANGE")) if (int i = range->findData(atoi(e)); i >= 0) { range->setCurrentIndex(i); range_ = atoi(e); }   // test hook
        connect(range, &QComboBox::currentIndexChanged, this, [this, range](int i) { range_ = range->itemData(i).toInt(); refresh(); });
        head->addWidget(range);
        head->addSpacing(6);
        clearBtn_ = new QPushButton("Clear history");
        clearBtn_->setObjectName("range");   // same look as the other buttons
        clearBtn_->setCursor(Qt::PointingHandCursor);
        clearBtn_->setIcon(metricIcon(3));
        clearBtn_->setIconSize(QSize(18, 18));
        clearBtn_->setToolTip("Delete all recorded history, also the saved file");
        connect(clearBtn_, &QPushButton::clicked, this, [this] { askClearHistory(); });
        head->addWidget(clearBtn_);
        root->addLayout(head);

        auto *content = new QWidget;
        auto *cv = new QVBoxLayout(content);
        cv->setContentsMargins(0, 4, 8, 8);
        cv->setSpacing(14);
        cv->addWidget(buildCpu());
        if (!s_.gpus.empty()) cv->addWidget(buildGpus());
        cv->addWidget(buildTemp());
        cv->addWidget(buildMemNet());
        cv->addWidget(buildDisks());
        cv->addStretch();
        scroll_ = new QScrollArea;
        scroll_->setWidgetResizable(true);
        scroll_->setFrameShape(QFrame::NoFrame);
        scroll_->setWidget(content);
        connect(scroll_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { QTimer::singleShot(0, this, [this] { refresh(); }); });
        root->addWidget(scroll_, 1);
        setCentralWidget(central);

        // smooth scrolling: ~30 Hz ticker that only slides the pre-rendered plots (and only visible ones, only while shown)
        // the plots to animate. (Not findChildren<ChartWidget*>(): ChartWidget has no Q_OBJECT, so that would match every widget.)
        charts_ = {cCpu_, cTemp_, cFreq_, cMem_, cNet_};
        for (DiskBlock *b : blocks_) charts_.push_back(b->chart());
        for (GpuBlock *b : gpuBlocks_) charts_.push_back(b->chart());

        // Expand icon on every plot: the plot fills the window (a twin chart that mirrors the data), Esc or the icon returns.
        expandHost_ = new QWidget;
        auto *ehl = new QVBoxLayout(expandHost_);
        ehl->setContentsMargins(0, 4, 8, 8);
        expandHost_->hide();
        root->addWidget(expandHost_, 1);
        auto addTwin = [&](ChartWidget *src, PlotCell *srcCell, const QString &title) {
            auto *mc = new ChartWidget("");
            mc->setExpandedLook(true);
            auto *tw = new PlotCell(title, mc, nullptr, true);
            tw->hide();
            ehl->addWidget(tw, 1);
            src->setMirror(mc);
            src->setOnExpand([this, tw] { expand(tw); });
            mc->setOnExpand([this] { collapse(); });
            if (srcCell) srcCell->setTwin(tw);
            twins_[src] = tw;
            expandables_.push_back(src);
            charts_.push_back(mc);
        };
        addTwin(cCpu_, nullptr, "CPU usage");
        addTwin(cTemp_, pcTemp_, "Temperature");
        addTwin(cFreq_, pcFreq_, "Frequency");
        addTwin(cMem_, pcMem_, "Memory and Swap");
        addTwin(cNet_, pcNet_, "Network");
        for (DiskBlock *b : blocks_) addTwin(b->chart(), b->cell(), "");
        for (GpuBlock *b : gpuBlocks_) addTwin(b->chart(), b->cell(), b->name());
        new QShortcut(QKeySequence(Qt::Key_Escape), this, [this] { collapse(); });
        if (const char *e = getenv("SYSTEMSTATUS_EXPAND")) {   // test hook: start with plot number N expanded
            const size_t i = size_t(atoi(e));
            if (i < expandables_.size()) QTimer::singleShot(500, this, [this, i] { expand(twins_[expandables_[i]]); });
        }
        auto *smooth = new QTimer(this);
        smooth->setTimerType(Qt::PreciseTimer);   // the default coarse timer jitters by up to 5%, which shows as stutter
        smooth->setInterval(16);
        connect(smooth, &QTimer::timeout, this, [this] {
            if (!shouldDraw() || !(isActiveWindow() || forceVis_)) return;   // animate only while the window is in use
            for (ChartWidget *c : charts_) if (vis(c)) c->tickScroll();
        });
        smooth->start();

        if (QSystemTrayIcon::isSystemTrayAvailable()) {
            tray_ = new QSystemTrayIcon(makeIcon(), this);
            auto *m = new QMenu(this);
            m->addAction("Show", this, [this] { bringUp(); });
            m->addSeparator();
            m->addAction("Quit", this, [this] { quitting = true; close(); QApplication::quit(); });
            tray_->setContextMenu(m);
            tray_->setToolTip("System Status " APP_VERSION);
            connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
                if (r == QSystemTrayIcon::Trigger) { isVisible() && !isMinimized() ? hide() : bringUp(); }
            });
            tray_->show();
        }
        refresh();
    }

    void bringUp() { showNormal(); raise(); activateWindow(); refresh(); }

    // Full-window view of one plot (its twin cell replaces the scrolling page); collapse() puts the page back.
    void expand(PlotCell *tw) {
        if (expanded_) return;
        expanded_ = tw;
        scroll_->hide();
        tw->show();
        expandHost_->show();
        refresh();
        QTimer::singleShot(0, this, [this] { refresh(); });   // once the new layout has its size
    }
    void collapse() {
        if (!expanded_) return;
        expanded_->hide();
        expandHost_->hide();
        expanded_ = nullptr;
        scroll_->show();
        refresh();
        QTimer::singleShot(0, this, [this] { refresh(); });
    }
    bool shouldDraw() const { return isVisible() && !isMinimized(); }
    bool forceVis_ = false;
    QList<ChartWidget *> charts_;
    bool vis(const QWidget *w) const { return forceVis_ || (w->isVisible() && !w->visibleRegion().isEmpty()); }
    bool visC(const ChartWidget *c) const { return vis(c) || (c->mirror() && c->mirror()->isVisible()); }   // on the page, or expanded
    QPushButton *clearBtn_ = nullptr;
    QWidget *expandHost_ = nullptr;
    PlotCell *expanded_ = nullptr;
    std::map<ChartWidget *, PlotCell *> twins_;
    std::vector<ChartWidget *> expandables_;
    void prepareShot() { forceVis_ = true; scroll_->widget()->resize(1160, scroll_->widget()->sizeHint().height()); refresh(); }
    QPixmap shot() { forceVis_ = true; refresh(); QWidget *c = scroll_->widget(); c->resize(1160, c->sizeHint().height()); return c->grab(); }

    void refreshMetricIcons() {   // after a theme change
        for (int i = 0; i < metricBtns_.size(); i++) metricBtns_[i]->setIcon(metricIcon(i));
        clearBtn_->setIcon(metricIcon(3));
        for (GpuBlock *b : gpuBlocks_) b->refreshIcons();
    }

    // Set by main(): empties the history in memory and removes the saved file.
    std::function<void()> clearHistory;
    void askClearHistory() {
        QMessageBox box(QMessageBox::Question, "Clear history", "Delete all recorded history?", QMessageBox::NoButton, this);
        box.setInformativeText("The graphs start empty again, also after a restart. This cannot be undone.");
        QPushButton *yes = box.addButton("Clear history", QMessageBox::DestructiveRole);
        QPushButton *no = box.addButton("Cancel", QMessageBox::RejectRole);
        box.setDefaultButton(no);
        box.exec();
        if (box.clickedButton() == yes && clearHistory) { clearHistory(); refresh(); }
    }

    void tickTray(int tick) {
        if (tray_ && !shouldDraw() && tick % 10 == 0)
            tray_->setToolTip(QString("CPU %1°C avg · %2% · turbo %3")
                                  .arg(s_.avgTemp, 0, 'f', 0).arg(s_.usage, 0, 'f', 0).arg(!s_.turboAvailable() ? "n/a" : s_.turboOff() ? "off" : "on"));
    }

    void refresh() {
        if (!shouldDraw()) return;
        const double warm = s_.tmaxC * 0.70, hot = s_.tmaxC * 0.85, crit = s_.tmaxC * 0.95;
        const time_t now = time(nullptr);
        const int step = bucketFor(range_);           // seconds per plotted point
        auto fetch = [&](int m) { std::vector<float> v; h_.fetch(m, now, range_, v); return v; };

        updateTurboButton();

        // ---- CPU
        if (visC(cCpu_)) {
            twins_[cCpu_]->setTitle(cpuMetric_ == 0 ? "CPU usage" : cpuMetric_ == 1 ? "CPU temperature, all threads" : "CPU frequency, all threads");
            static const UsageRing::Metric kMet[] = {UsageRing::Usage, UsageRing::Temp, UsageRing::Freq};
            const bool fr = cpuMetric_ == 2;
            cCpu_->setMinY(cpuMetric_ == 1 ? 25 : cpuMetric_ == 2 ? s_.minFreqMHz / 1000.0 : 0);
            if (cpuMetric_ == 0) { cCpu_->setUnit("%");   cCpu_->setFixedY(100); cCpu_->setMinTop(0);  cCpu_->setYFormatter(nullptr); }
            if (cpuMetric_ == 1) { cCpu_->setUnit("°C");  cCpu_->setFixedY(0);   cCpu_->setMinTop(60); cCpu_->setYFormatter(nullptr); }
            if (fr)              { cCpu_->setUnit("GHz"); cCpu_->setFixedY(freqCapGHz()); cCpu_->setMinTop(1.0);
                                   cCpu_->setYFormatter([](double x) { return QString("%1 GHz").arg(x, 0, 'f', 2); }); }
            std::vector<ChartWidget::Series> ts;
            ts.reserve(s_.threads.size() + 1);
            for (size_t i = 0; i < s_.threads.size(); i++) {
                std::vector<float> v;
                ring_.fetch(int(i), now, range_, v, kMet[cpuMetric_]);
                if (fr) for (float &x : v) x /= 1000.0f;   // MHz -> GHz
                ts.push_back({QString("CPU%1").arg(i), Col::thread(int(i)), false, std::move(v)});
            }
            {   // mean over all threads, drawn last (on top) as a thick orange line
                std::vector<float> mean;
                if (!ts.empty()) {
                    const size_t n = ts[0].data.size();
                    mean.assign(n, NAN);
                    for (size_t j = 0; j < n; j++) {
                        double sum = 0; int k = 0;
                        for (const auto &s : ts) if (j < s.data.size() && !std::isnan(s.data[j])) { sum += s.data[j]; k++; }
                        if (k) mean[j] = float(sum / k);
                    }
                }
                ChartWidget::Series ms{"Mean", Col::mean(), false, std::move(mean)};
                ms.width = 3.2f;
                ts.push_back(std::move(ms));
            }
            cCpu_->setSeries(std::move(ts), now, step);
        }
        if (vis(legend_)) {
            std::vector<float> u, t, f;
            for (const ThreadState &th : s_.threads) { u.push_back(float(th.usage)); t.push_back(float(th.tempC)); f.push_back(float(th.freqMHz)); }
            legend_->setData(std::move(u), std::move(t), std::move(f), warm, hot, crit, s_.baseFreqMHz);
        }

        // ---- temperature + frequency
        auto colored = [&](double v, const QString &txt) {
            return QString("<span style='color:%1'>%2</span>").arg(Col::heat(v, warm, hot, crit).name(), txt);
        };
        if (visC(cTemp_) || visC(cFreq_)) {
            std::vector<ChartWidget::Series> ts;
            ts.push_back({"Average", Col::cyan(), true, fetch(0)});
            ts.push_back({"Hottest core", Col::orange(), false, fetch(1)});
            if (s_.sockets > 1) {
                ts.push_back({"CPU0 package", Col::yellow(), false, fetch(2)});
                ts.push_back({"CPU1 package", Col::pink(), false, fetch(3)});
            }
            cTemp_->setSeries(std::move(ts), now, step);
            {
                std::vector<float> f = fetch(5);
                for (float &x : f) x /= 1000.0f;   // MHz -> GHz
                cFreq_->setFixedY(freqCapGHz());
                cFreq_->setMinY(s_.minFreqMHz / 1000.0);
                cFreq_->setSeries({{"Average", Col::green(), true, std::move(f)}}, now, step);
            }
        }
        if (visC(cTemp_) || visC(cFreq_)) {
            pcTemp_->setText(QString("Average %1 · Hottest %2")
                                 .arg(colored(s_.avgTemp, std::isnan(s_.avgTemp) ? "–" : QString("%1 °C").arg(s_.avgTemp, 0, 'f', 1)),
                                      colored(s_.maxTemp, std::isnan(s_.maxTemp) ? "–" : QString("%1 °C").arg(s_.maxTemp, 0, 'f', 1))));
            pcFreq_->setText(QString("Average %1 · CPU usage %2 %")
                                 .arg(std::isnan(s_.avgFreq) ? QString("–") : QString("%1 GHz").arg(s_.avgFreq / 1000.0, 0, 'f', 2)).arg(s_.usage, 0, 'f', 0));
        }

        // ---- memory + network
        if (visC(cMem_)) {
            cMem_->setSeries({{"Memory", Col::red(), true, fetch(6)}, {"Swap", Col::green(), false, fetch(7)}}, now, step);
            pcMem_->setText(QString("<span style='color:#e01b24'>●</span> %1 (%2%) of %3 · cache %4<br><span style='color:#33d17a'>●</span> Swap %5 (%6%) of %7")
                                .arg(humanBytes(s_.memUsed)).arg(s_.memPct, 0, 'f', 0).arg(humanBytes(s_.memTotal), humanBytes(s_.memCached))
                                .arg(humanBytes(s_.swapUsed)).arg(s_.swapPct, 0, 'f', 0).arg(humanBytes(s_.swapTotal)));
        }
        if (visC(cNet_)) {
            cNet_->setSeries({{"Receiving", Col::blue(), true, fetch(8)}, {"Sending", Col::orange(), true, fetch(9)}}, now, step);
            pcNet_->setText(QString("<span style='color:#3584e4'>▼ Receiving</span> %1 &nbsp; <span style='color:#ff7800'>▲ Sending</span> %2<br>"
                                    "<span style='color:#9a9aa2'>Total %3 received · %4 sent</span>")
                                .arg(humanRate(s_.rxMBs), humanRate(s_.txMBs), humanBytes(s_.rxTotal), humanBytes(s_.txTotal)));
        }

        // ---- GPUs
        for (GpuBlock *b : gpuBlocks_) {
            if (!visC(b->chart())) continue;
            const GpuState &g = s_.gpus[b->idx()];
            const int gm = s_.gpuMetric(b->idx());
            const double cur[GpuBlock::kCount] = {g.util, g.memPct, g.tempC, g.fanPct, g.powerW, g.clockMHz};
            for (int i = 0; i < GpuBlock::kCount; i++) b->button(i)->setEnabled(!std::isnan(cur[i]) || i == b->metric());   // not reported by this card
            if (std::isnan(cur[b->metric()]) && b->metric() != 0 && !std::isnan(cur[0])) b->selectMetric(0);
            const int k = b->metric();
            ChartWidget *c = b->chart();
            c->setMinY(0); c->setMinTop(0); c->setFixedY(0); c->setYFormatter(nullptr);
            std::vector<float> v = fetch(gm + k);
            QColor col = Col::blue();
            switch (k) {
            case 0: c->setUnit("%"); c->setFixedY(100); col = Col::blue(); break;
            case 1: c->setUnit("%"); c->setFixedY(100); col = Col::green(); break;
            case 2: c->setUnit("°C"); c->setMinTop(60); c->setMinY(25); col = Col::orange(); break;
            case 3: c->setUnit("%"); c->setFixedY(100); col = Col::cyan(); break;
            case 4: c->setUnit("W"); c->setMinTop(20); col = Col::yellow();
                    if (!std::isnan(g.powerLimitW)) c->setFixedY(g.powerLimitW);
                    c->setYFormatter([](double x) { return QString("%1 W").arg(x, 0, 'f', 0); }); break;
            case 5: c->setUnit("GHz"); c->setMinTop(1.0); col = Col::pink();
                    for (float &x : v) x /= 1000.0f;   // MHz -> GHz
                    c->setYFormatter([](double x) { return QString("%1 GHz").arg(x, 0, 'f', 2); }); break;
            }
            twins_[c]->setTitle(QString("<b>%1</b> &nbsp;<span style='color:#9a9aa2'>%2</span>").arg(b->name(), GpuBlock::metrics()[k].title));
            c->setSeries({{GpuBlock::metrics()[k].title, col, true, std::move(v)}}, now, step);
            auto num = [](double x, int dec, const char *unit) { return QString("%1 %2").arg(x, 0, 'f', dec).arg(unit); };
            QStringList parts;
            if (!std::isnan(g.util)) parts << QString("GPU %1").arg(num(g.util, 0, "%"));
            if (!std::isnan(g.memPct)) parts << QString("VRAM %1 of %2 (%3)").arg(humanBytes(g.memUsed), humanBytes(g.memTotal), num(g.memPct, 0, "%"));
            if (!std::isnan(g.tempC)) parts << num(g.tempC, 0, "°C");
            if (!std::isnan(g.fanPct)) parts << QString("Fan %1").arg(num(g.fanPct, 0, "%"));
            if (!std::isnan(g.powerW)) parts << (std::isnan(g.powerLimitW) ? num(g.powerW, 0, "W") : QString("%1 of %2").arg(num(g.powerW, 0, "W"), num(g.powerLimitW, 0, "W")));
            if (!std::isnan(g.clockMHz)) parts << num(g.clockMHz, 0, "MHz");
            b->cell()->setText(parts.join(" &nbsp;·&nbsp; "));
        }

        // ---- disks
        for (DiskBlock *b : blocks_) {
            if (!visC(b->chart())) continue;
            const DiskState &d = s_.disks[b->idx()];
            int m = Sampler::kBaseMetrics + 4 * b->idx();
            b->updateText(d);
            b->chart()->setSeries({{"Reading", Col::blue(), false, fetch(m + 1)},
                                   {"Writing", Col::orange(), false, fetch(m + 2)},
                                   {"Active time", Col::green(), false, fetch(m), true}}, now, step);
        }
    }

private:
    Sampler &s_;
    History &h_;
    UsageRing &ring_;
    QScrollArea *scroll_ = nullptr;
    QSystemTrayIcon *tray_ = nullptr;
    int range_ = 60;
    QList<QPushButton *> metricBtns_;
    int cpuMetric_ = getenv("SYSTEMSTATUS_METRIC") ? atoi(getenv("SYSTEMSTATUS_METRIC")) : 0;   // top plot: 0 usage, 1 temperature, 2 frequency (env = test hook)
    ChartWidget *cCpu_, *cTemp_, *cFreq_, *cMem_, *cNet_;
    PlotCell *pcTemp_, *pcFreq_, *pcMem_, *pcNet_;
    CpuLegend *legend_;
    QPushButton *turboBtn_ = nullptr;
    int turboState_ = -1;
    std::vector<DiskBlock *> blocks_;
    std::vector<GpuBlock *> gpuBlocks_;

    QWidget *buildGpus() {
        auto *g = new ReflowGrid(640);
        for (size_t i = 0; i < s_.gpus.size(); i++) {
            auto *b = new GpuBlock(s_.gpus[i], int(i));
            b->onChange = [this] { refresh(); };
            gpuBlocks_.push_back(b);
            g->addCell(b);
        }
        return new Section("Graphics (NVIDIA)", g);
    }

    QWidget *buildCpu() {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(8);
        cCpu_ = new ChartWidget("%");
        cCpu_->setFixedY(100);
        cCpu_->setMinimumHeight(200);
        legend_ = new CpuLegend;
        {   // switch the top plot between usage / temperature / frequency
            auto *row = new QHBoxLayout;
            row->setContentsMargins(0, 0, 0, 0);
            row->setSpacing(6);
            auto *grp = new QButtonGroup(w);
            grp->setExclusive(true);
            const char *names[] = {"Usage", "Temperature", "Frequency"};
            for (int i = 0; i < 3; i++) {
                auto *b = new QPushButton(names[i]);
                b->setObjectName("range");
                b->setCheckable(true);
                b->setCursor(Qt::PointingHandCursor);
                b->setIcon(metricIcon(i));
                b->setIconSize(QSize(18, 18));
                metricBtns_.push_back(b);
                if (i == 0) b->setChecked(true);
                grp->addButton(b, i);
                row->addWidget(b);
            }
            row->addStretch();
            connect(grp, &QButtonGroup::idClicked, this, [this](int id) { cpuMetric_ = id; refresh(); });
            v->addLayout(row);
        }
        v->addWidget(cCpu_);
        v->addWidget(legend_);
        return new Section("CPU", w);
    }

    QWidget *buildTemp() {
        auto *g = new ReflowGrid(270);
        cTemp_ = new ChartWidget("°C");
        cTemp_->setMinTop(60);
        cTemp_->setMinY(25);
        pcTemp_ = new PlotCell("Temperature", cTemp_);
        cFreq_ = new ChartWidget("GHz");
        cFreq_->setMinTop(1.0);
        cFreq_->setYFormatter([](double x) { return QString("%1 GHz").arg(x, 0, 'f', 2); });
        pcFreq_ = new PlotCell("Frequency", cFreq_);
        g->addCell(pcTemp_);
        g->addCell(pcFreq_);
        return new Section("Temperature and Frequency", g);
    }

    QWidget *buildMemNet() {
        auto *g = new ReflowGrid(270);
        auto fmt = [](double x) { return QString("%1 MB/s").arg(x, 0, 'f', x >= 10 ? 1 : 2); };
        cMem_ = new ChartWidget("%");
        cMem_->setFixedY(100);
        pcMem_ = new PlotCell("Memory and Swap", cMem_);
        cNet_ = new ChartWidget("MB/s");
        cNet_->setMinTop(0.05);
        cNet_->setYFormatter(fmt);
        pcNet_ = new PlotCell("Network", cNet_);
        g->addCell(pcMem_);
        g->addCell(pcNet_);
        return new Section("Memory and Network", g);
    }

    QWidget *buildDisks() {
        auto *g = new ReflowGrid(270);
        for (size_t i = 0; i < s_.disks.size(); i++) {
            auto *b = new DiskBlock(s_.disks[i], int(i));
            blocks_.push_back(b);
            g->addCell(b);
        }
        return new Section("Disks", g);
    }

    // top of the frequency axes: the base clock while turbo is off, the full turbo maximum while it is on
    double freqCapGHz() const {
        double mhz = (s_.turboOff() && s_.baseFreqMHz > 0) ? s_.baseFreqMHz : s_.maxFreqMHz;
        mhz = std::max(mhz, s_.curMaxFreqMHz);   // unknown limits (VMs, odd drivers): never clip what the CPU actually does
        return mhz > 0 ? mhz / 1000.0 : 0;
    }

    void updateTurboButton() {
        if (!s_.turboAvailable()) { turboBtn_->hide(); return; }
        if (turboBtn_->isHidden()) turboBtn_->show();
        bool off = s_.turboOff();
        if (turboState_ == int(off)) return;
        turboState_ = int(off);
        turboBtn_->setText(off ? "○  CPU Turbo Boost: OFF" : "●  CPU Turbo Boost: ON");
        turboBtn_->setToolTip(off ? "Turbo Boost is disabled permanently (also after reboot). Click to re-enable."
                                  : "Turbo Boost is enabled. Click to disable it permanently (also after reboot).");
        turboBtn_->setProperty("off", off);
        turboBtn_->style()->unpolish(turboBtn_);
        turboBtn_->style()->polish(turboBtn_);
    }

    void toggleTurbo() {
        bool off = s_.turboOff();
        QString q = off ? "Re-enable Turbo Boost and remove the permanent setting?"
                        : "Disable Turbo Boost PERMANENTLY?\n\nThe CPU will be capped at its base clock, also after every reboot, "
                          "until you re-enable it here. You will be asked for your password.";
        if (QMessageBox::question(this, "Turbo Boost", q) != QMessageBox::Yes) return;
        const QString nt = QString::fromStdString(s_.turboPath), conf = Sampler::kTurboConf;
        const QString offV = s_.turboOffValue(), onV = s_.turboOnValue();
        QString script = off ? QString("echo %3 > %1 && rm -f %2").arg(nt, conf, onV)
                             : QString("echo %3 > %1 && echo 'w %1 - - - - %3' > %2").arg(nt, conf, offV);
        auto *p = new QProcess(this);
        connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError) {
            QMessageBox::warning(this, "Turbo Boost", "Could not start pkexec (polkit). Install policykit-1 or use the terminal version (press T).");
            p->deleteLater();
        });
        connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus) {
            if (code != 0 && code != 126 && code != 127) QMessageBox::warning(this, "Turbo Boost", "The change was not applied.");
            p->deleteLater();
            refresh();
        });
        p->start("pkexec", {"sh", "-c", script});
    }

protected:
    void closeEvent(QCloseEvent *e) override {
        if (tray_ && !quitting) { hide(); e->ignore(); }
        else e->accept();
    }
    void changeEvent(QEvent *e) override {
        QMainWindow::changeEvent(e);
        if (e->type() == QEvent::WindowStateChange && shouldDraw()) refresh();
    }
    void showEvent(QShowEvent *e) override { QMainWindow::showEvent(e); QTimer::singleShot(0, this, [this] { refresh(); }); }
};

// ---- theme: follow the desktop's dark / light setting --------------------------------------------------------------
static bool detectDark(const QPalette &fallback) {
    auto gs = [](const QStringList &args) {
        QProcess p;
        p.start("gsettings", args);
        if (!p.waitForFinished(500)) { p.kill(); return QString(); }
        return QString::fromUtf8(p.readAllStandardOutput()).trimmed().toLower();
    };
    const QString scheme = gs({"get", "org.gnome.desktop.interface", "color-scheme"});
    if (scheme.contains("prefer-dark")) return true;
    if (scheme.contains("prefer-light")) return false;
    QString th = gs({"get", "org.cinnamon.desktop.interface", "gtk-theme"});      // Cinnamon / Linux Mint
    if (th.isEmpty()) th = gs({"get", "org.gnome.desktop.interface", "gtk-theme"});  // GNOME, MATE, ...
    if (th.isEmpty()) th = QString::fromUtf8(qgetenv("GTK_THEME")).toLower();
    if (!th.isEmpty()) return th.contains("dark");
    return fallback.color(QPalette::Window).lightness() < 128;
}

static void applyTheme(QApplication &app, bool dark) {
    Col::g_dark = dark;
    auto pick = [&](const char *d, const char *l) { return QColor(dark ? d : l); };
    QPalette pal;
    pal.setColor(QPalette::Window, Col::window());
    pal.setColor(QPalette::WindowText, Col::text());
    pal.setColor(QPalette::Base, Col::plotBg());
    pal.setColor(QPalette::AlternateBase, Col::window());
    pal.setColor(QPalette::Text, Col::text());
    pal.setColor(QPalette::Button, pick("#36363a", "#ffffff"));
    pal.setColor(QPalette::ButtonText, Col::text());
    pal.setColor(QPalette::ToolTipBase, pick("#36363a", "#ffffff"));
    pal.setColor(QPalette::ToolTipText, Col::text());
    pal.setColor(QPalette::Highlight, pick("#2f4a63", "#3584e4"));
    pal.setColor(QPalette::HighlightedText, QColor("#ffffff"));
    pal.setColor(QPalette::PlaceholderText, Col::dim());
    app.setPalette(pal);

    QString css = R"(
        QWidget { background:@BG@; color:@FG@; font-size:13px; }
        QLabel { background:transparent; }
        QLabel#dim { color:@DIM@; }
        QLabel#plotTitle { font-weight:600; color:@FG@; }
        QToolButton#sec { background:transparent; border:0; font-size:15px; font-weight:bold; padding:2px 4px; color:@FG@; }
        QPushButton#range { background:@BTN@; border:1px solid @BTNB@; padding:5px 12px; border-radius:6px; color:@BTNT@; }
        QComboBox#range { background:@BTN@; border:1px solid @BTNB@; padding:4px 10px; border-radius:6px; color:@BTNT@; min-width:96px; }
        QComboBox#range:hover { border-color:@SELB@; }
        QComboBox#range QAbstractItemView { background:@BG@; color:@FG@; selection-background-color:@SEL@; selection-color:@SELT@; border:1px solid @BTNB@; outline:0; }
        QPushButton#range:checked { background:@SEL@; border-color:@SELB@; color:@SELT@; }
        QPushButton#turbo { background:@ONBG@; border:1px solid @ONB@; border-radius:14px; padding:4px 14px; color:@ONT@; font-weight:600; }
        QPushButton#turbo[off="true"] { background:@OFFBG@; border-color:@OFFB@; color:@OFFT@; }
        QPushButton#turbo:hover { background:@ONH@; }
        QPushButton#turbo[off="true"]:hover { background:@OFFH@; }
        QScrollArea { background:transparent; border:0; }
        QScrollBar:vertical { background:@BG@; width:10px; }
        QScrollBar::handle:vertical { background:@HANDLE@; border-radius:5px; min-height:24px; }
        QScrollBar::add-line, QScrollBar::sub-line { height:0; }
        QToolTip { background:@BTN@; color:@FG@; border:1px solid @HANDLE@; padding:4px; }
    )";
    const QList<QPair<QString, QString>> map = {
        {"@BG@", Col::window().name()},   {"@FG@", Col::text().name()},        {"@DIM@", Col::dim().name()},
        {"@BTN@", pick("#36363a", "#ffffff").name()},   {"@BTNB@", pick("#46464b", "#c0bfbc").name()},
        {"@BTNT@", pick("#c8c8d0", "#3d3846").name()},   {"@SEL@", pick("#2f4a63", "#d4e6fa").name()},
        {"@SELB@", pick("#5ec8ff", "#3584e4").name()},   {"@SELT@", pick("#ffffff", "#10243a").name()},
        {"@HANDLE@", pick("#4a4a4f", "#b5b4b0").name()},
        {"@ONBG@", pick("#1f3b2c", "#dff5e8").name()},   {"@ONB@", pick("#33d17a", "#26a269").name()},
        {"@ONT@", pick("#5ff0a0", "#1a7a4c").name()},    {"@ONH@", pick("#285038", "#cdeedb").name()},
        {"@OFFBG@", pick("#43301a", "#fff0dc").name()},  {"@OFFB@", pick("#ff8700", "#e66100").name()},
        {"@OFFT@", pick("#ffa640", "#b34700").name()},   {"@OFFH@", pick("#573d20", "#ffe4c2").name()}};
    for (const auto &kv : map) css.replace(kv.first, kv.second);
    app.setStyleSheet(css);
    for (QWidget *w : app.allWidgets()) w->update();   // custom-painted charts pick up the new colours
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--version") || !strcmp(argv[i], "-V")) { puts("System Status " APP_VERSION); return 0; }   // before any GUI start-up
    // On X11, Qt's XInput2 path loses the mouse wheel after the mouse is re-plugged (USB hub or KVM switch re-attaching it)
    // until the app is restarted. Plain X mouse events do not have that problem; set before the platform plugin loads.
    if (!qEnvironmentVariableIsSet("QT_XCB_NO_XI2")) qputenv("QT_XCB_NO_XI2", "1");
    QApplication app(argc, argv);
    const QPalette sysPalette = app.palette();
    app.setApplicationName("systemstatus");
    app.setQuitOnLastWindowClosed(false);
    app.setStyle("Fusion");
    applyTheme(app, [&] {
        const char *f = getenv("SYSTEMSTATUS_THEME");   // test hook: light | dark
        return f ? strcmp(f, "light") != 0 : detectDark(sysPalette);
    }());

    bool minimized = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--minimized")) minimized = true;
        else if (!strcmp(argv[i], "--export-icons") && i + 1 < argc) {   // used by the packaging: writes systemstatus-<size>.png
            QDir().mkpath(argv[i + 1]);
            for (int s : {16, 24, 32, 48, 64, 128, 256, 512}) drawIcon(s).save(QString("%1/systemstatus-%2.png").arg(argv[i + 1]).arg(s));
            return 0;
        }
        else if (!strcmp(argv[i], "--help")) { puts("systemstatus [--minimized] [--export-icons DIR] [--version]"); return 0; }
    }

    // single instance: if already running, ask it to show its window
    QLockFile lock(QDir::temp().filePath(QString("systemstatus-%1%2.lock").arg(getuid()).arg(getenv("SYSTEMSTATUS_SHOT") ? "-test" : "")));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0)) {
        qint64 pid;
        QString host, appn;
        if (lock.getLockInfo(&pid, &host, &appn) && pid > 0) kill(pid_t(pid), SIGUSR1);
        return 0;
    }

    Sampler sampler;
    History hist;
    hist.init(sampler.metricCount(), Sampler::kGpuMetrics * int(sampler.gpus.size()));

    UsageRing ring;
    ring.init(int(sampler.threads.size()));

    // The two coarse tiers (1 min / 10 min slots) are kept in a file, so the 10 h ... 1 month views survive a restart.
    // SYSTEMSTATUS_HISTORY_FILE=path overrides the location; screenshot runs use no file unless one is given.
    std::string histPath;
    if (const char *e = getenv("SYSTEMSTATUS_HISTORY_FILE")) histPath = e;
    else if (!getenv("SYSTEMSTATUS_SHOT")) {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);   // ~/.local/share/systemstatus
        if (!dir.isEmpty() && QDir().mkpath(dir)) histPath = (dir + "/history.bin").toStdString();
    }
    if (!histPath.empty()) loadHistory(histPath, hist, ring);
    auto saveNow = [&] { if (!histPath.empty()) saveHistory(histPath, hist, ring); };
    QTimer saveTimer;
    saveTimer.setInterval(30 * 60 * 1000);
    QObject::connect(&saveTimer, &QTimer::timeout, saveNow);
    saveTimer.start();
    QObject::connect(&app, &QCoreApplication::aboutToQuit, saveNow);
    MainWindow win(sampler, hist, ring);
    win.clearHistory = [&] {
        hist.init(hist.metrics(), hist.gpuMetrics());
        ring.init(ring.threads());
        if (!histPath.empty()) std::remove(histPath.c_str());
    };

    if (pipe(g_sigPipe) == 0) {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_handler = onSigUsr1;
        sigaction(SIGUSR1, &sa, nullptr);
        sa.sa_handler = onSigQuit;   // logout / shutdown / kill: leave the event loop normally so the history gets saved
        for (int sig : {SIGTERM, SIGINT, SIGHUP}) sigaction(sig, &sa, nullptr);
        auto *sn = new QSocketNotifier(g_sigPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(sn, &QSocketNotifier::activated, [&win] {
            char b[16];
            const ssize_t n = read(g_sigPipe[0], b, sizeof b);
            bool quit = false;
            for (ssize_t i = 0; i < n; i++) quit = quit || b[i] == 'q';
            if (quit) { win.quitting = true; QApplication::quit(); }
            else win.bringUp();
        });
    }

    // sample exactly once per wall-clock second (just after the second changes): a free-running 1000 ms timer drifts against
    // the wall-clock seconds the history is indexed by, which sooner or later doubles one second and skips the next (a hitch)
    QTimer timer;
    timer.setSingleShot(true);
    timer.setTimerType(Qt::PreciseTimer);
    auto arm = [&timer] { timer.start(1000 - int(QDateTime::currentMSecsSinceEpoch() % 1000) + 20); };
    int tick = 0;
    std::vector<float> m;
    QObject::connect(&timer, &QTimer::timeout, [&] {
        sampler.sample();
        sampler.metrics(m);
        hist.add(time(nullptr), m);
        ring.add(time(nullptr), sampler.threads);
        win.refresh();
        win.tickTray(tick);
        ++tick;
        arm();
    });
    arm();

    // test hook: SYSTEMSTATUS_SHOT=/path/prefix saves screenshots of both tabs after a few seconds, then quits
    if (const char *shot = getenv("SYSTEMSTATUS_SHOT")) {
        QString pre = shot;
        const int secs = std::max(6, qEnvironmentVariableIntValue("SYSTEMSTATUS_SHOT_SECS") ?: 20);   // when to capture (default 20 s)
        int sw = 0, sh = 0;                                                                        // SYSTEMSTATUS_SHOT_SIZE=WxH: window size for the screenshot
        if (const char *sz = getenv("SYSTEMSTATUS_SHOT_SIZE"); sz && sscanf(sz, "%dx%d", &sw, &sh) == 2 && sw > 300 && sh > 300) win.resize(sw, sh);
        QTimer::singleShot((secs - 5) * 1000, [&win] { win.prepareShot(); });
        QTimer::singleShot(secs * 1000, [&win, pre] { win.grab().save(pre + "-window.png"); win.shot().save(pre + "-full.png"); QApplication::quit(); });
    }
    // follow theme changes made while the app is running (dconf holds the desktop settings)
    QFileSystemWatcher themeWatch;
    QTimer themeDebounce;
    themeDebounce.setSingleShot(true);
    themeDebounce.setInterval(700);
    const QString dconfDir = QDir::homePath() + "/.config/dconf";
    if (QDir(dconfDir).exists() && !getenv("SYSTEMSTATUS_THEME")) themeWatch.addPath(dconfDir);
    QObject::connect(&themeWatch, &QFileSystemWatcher::directoryChanged, &themeDebounce, qOverload<>(&QTimer::start));
    QObject::connect(&themeDebounce, &QTimer::timeout, [&] {
        bool d = detectDark(sysPalette);
        if (d != Col::g_dark) { applyTheme(app, d); win.refreshMetricIcons(); }
    });
    if (!minimized) win.show();
    else if (!QSystemTrayIcon::isSystemTrayAvailable()) win.show();
    return app.exec();
}
