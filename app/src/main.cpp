#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QDir>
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
#include <QSocketNotifier>
#include <QStyle>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QScrollBar>
#include <QToolButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QMainWindow>
#include <csignal>
#include <ctime>

#include "history.h"
#include "sampler.h"
#include "widgets.h"

static int g_sigPipe[2] = {-1, -1};
static void onSigUsr1(int) { char c = 1; if (write(g_sigPipe[1], &c, 1) < 0) {} }

static QIcon makeIcon() {
    QIcon ic;
    for (int s : {16, 22, 32, 48, 64, 128}) {
        QPixmap pm(s, s);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        double u = s / 128.0;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x1e, 0x1f, 0x24));
        p.drawRoundedRect(QRectF(0, 0, s, s), 24 * u, 24 * u);
        p.setBrush(QColor(0x2c, 0x2f, 0x38));
        p.setPen(QPen(QColor(0x5e, 0xc8, 0xff), std::max(1.0, 4 * u)));
        p.drawRoundedRect(QRectF(34 * u, 34 * u, 60 * u, 60 * u), 8 * u, 8 * u);
        p.setPen(QPen(QColor(0x5e, 0xc8, 0xff), std::max(1.0, 5 * u), Qt::SolidLine, Qt::RoundCap));
        for (double o : {48.0, 64.0, 80.0}) {
            p.drawLine(QPointF(o * u, 34 * u), QPointF(o * u, 20 * u));
            p.drawLine(QPointF(o * u, 94 * u), QPointF(o * u, 108 * u));
            p.drawLine(QPointF(34 * u, o * u), QPointF(20 * u, o * u));
            p.drawLine(QPointF(94 * u, o * u), QPointF(108 * u, o * u));
        }
        p.setPen(QPen(QColor(0xff, 0x5a, 0x4d), std::max(1.0, 5 * u), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPolygonF pl;
        pl << QPointF(42 * u, 78 * u) << QPointF(54 * u, 66 * u) << QPointF(64 * u, 74 * u) << QPointF(76 * u, 52 * u) << QPointF(86 * u, 60 * u);
        p.drawPolyline(pl);
        ic.addPixmap(pm);
    }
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

// icon + two-column text, e.g. "Reading  0 bytes/s / Total Read  4.9 GiB"
static QWidget *makeStat(QWidget *icon, QLabel *&label, int minWidth = 230) {
    auto *w = new QWidget;
    auto *l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(8);
    label = new QLabel;
    label->setTextFormat(Qt::RichText);
    label->setMinimumWidth(minWidth);
    l->addWidget(icon);
    l->addWidget(label);
    l->addStretch();
    return w;
}
static QString rows2(const QString &k1, const QString &v1, const QString &k2 = QString(), const QString &v2 = QString()) {
    QString t = QString("<table cellspacing='0' cellpadding='1'><tr><td>%1</td><td align='right' style='padding-left:14px'>%2</td></tr>").arg(k1, v1);
    if (!k2.isEmpty()) t += QString("<tr><td>%1</td><td align='right' style='padding-left:14px'>%2</td></tr>").arg(k2, v2);
    return t + "</table>";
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
        v->setSpacing(5);
        auto *top = new QHBoxLayout;
        auto *title = new QLabel(QString("<b>%1</b> &nbsp;<span style='color:#9a9aa2'>%2 · %3 · %4</span>")
                                     .arg(QString::fromStdString(d.name), QString::fromStdString(d.model).toHtmlEscaped(),
                                          QString::fromStdString(d.type), humanSize10(d.sizeBytes)));
        top->addWidget(title);
        top->addStretch();
        temp_ = new QLabel;
        temp_->setTextFormat(Qt::RichText);
        top->addWidget(temp_);
        v->addLayout(top);
        bar_ = new UsageBar;
        v->addWidget(bar_);

        auto *thr = new ChartWidget("MB/s");
        thr->setMinTop(0.25);
        thr->setYFormatter([](double x) { return humanRate(x); });
        auto *act = new ChartWidget("%");
        act->setFixedY(100);
        thrCell_ = new PlotCell("Read and write", thr);
        actCell_ = new PlotCell("Active time", act);
        auto *ch = new QHBoxLayout;
        ch->setSpacing(10);
        ch->addWidget(thrCell_);
        ch->addWidget(actCell_);
        v->addLayout(ch);
    }
    int idx() const { return idx_; }
    ChartWidget *thr() { return thrCell_->chart(); }
    ChartWidget *act() { return actCell_->chart(); }

    void updateText(const DiskState &d) {
        if (d.totalBytes) {
            double f = d.usedFrac();
            bar_->setValue(f, QString("%1% used · %2 of %3").arg(int(f * 100 + 0.5)).arg(humanBytes(d.usedBytes), humanBytes(d.totalBytes)));
        } else {
            bar_->setValue(-1, "not mounted");
        }
        temp_->setText(std::isnan(d.tempC) ? QString() : QString("<span style='color:#9a9aa2'>Temp</span> %1 °C").arg(d.tempC, 0, 'f', 0));
        thrCell_->setText(QString("<span style='color:#3584e4'>▼ Read</span> %1 &nbsp; <span style='color:#ff7800'>▲ Write</span> %2<br>"
                                  "<span style='color:#9a9aa2'>Total %3 read · %4 written</span>")
                              .arg(humanRate(d.readMBs), humanRate(d.writeMBs), humanBytes(d.totalRead), humanBytes(d.totalWritten)));
        actCell_->setText(QString("<span style='color:#5ec8ff'>●</span> Active %1 %<br>&nbsp;").arg(d.busy, 0, 'f', 0));
    }

private:
    int idx_;
    QLabel *temp_;
    UsageBar *bar_;
    PlotCell *thrCell_, *actCell_;
};

class MainWindow : public QMainWindow {
public:
    bool quitting = false;

    MainWindow(Sampler &s, History &h, UsageRing &ring) : s_(s), h_(h), ring_(ring) {
        setWindowTitle("CPU Stat");
        setWindowIcon(makeIcon());
        resize(1200, 900);

        auto *central = new QWidget;
        auto *root = new QVBoxLayout(central);
        root->setContentsMargins(16, 10, 16, 10);
        root->setSpacing(8);

        auto *head = new QHBoxLayout;
        auto *title = new QLabel("<span style='color:#5ec8ff'>◆</span> <b>CPU Stat</b>");
        title->setStyleSheet("font-size:16px;");
        auto *model = new QLabel(QString("%1 · %2 threads").arg(QString::fromStdString(s.cpuModel)).arg(s.threads.size()));
        model->setStyleSheet("color:#9a9aa2;");
        head->addWidget(title);
        head->addSpacing(12);
        head->addWidget(model);
        head->addStretch();
        auto *grp = new QButtonGroup(this);
        const char *labels[] = {"30 sec", "1 min", "2 min", "5 min"};
        const int secs[] = {30, 60, 120, 300};
        for (int i = 0; i < 4; i++) {
            auto *b = new QPushButton(labels[i]);
            b->setCheckable(true);
            b->setCursor(Qt::PointingHandCursor);
            b->setObjectName("range");
            if (i == 1) b->setChecked(true);
            grp->addButton(b, secs[i]);
            head->addWidget(b);
        }
        connect(grp, &QButtonGroup::idClicked, this, [this](int id) { range_ = id; refresh(); });
        root->addLayout(head);

        auto *content = new QWidget;
        auto *cv = new QVBoxLayout(content);
        cv->setContentsMargins(0, 4, 8, 8);
        cv->setSpacing(14);
        cv->addWidget(buildCpu());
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

        if (QSystemTrayIcon::isSystemTrayAvailable()) {
            tray_ = new QSystemTrayIcon(makeIcon(), this);
            auto *m = new QMenu(this);
            m->addAction("Show", this, [this] { bringUp(); });
            m->addSeparator();
            m->addAction("Quit", this, [this] { quitting = true; close(); QApplication::quit(); });
            tray_->setContextMenu(m);
            tray_->setToolTip("CPU Stat");
            connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
                if (r == QSystemTrayIcon::Trigger) { isVisible() && !isMinimized() ? hide() : bringUp(); }
            });
            tray_->show();
        }
        refresh();
    }

    void bringUp() { showNormal(); raise(); activateWindow(); refresh(); }
    bool shouldDraw() const { return isVisible() && !isMinimized(); }
    bool forceVis_ = false;
    bool vis(const QWidget *w) const { return forceVis_ || (w->isVisible() && !w->visibleRegion().isEmpty()); }
    void prepareShot() { forceVis_ = true; scroll_->widget()->resize(1160, scroll_->widget()->sizeHint().height()); refresh(); }
    QPixmap shot() { forceVis_ = true; refresh(); QWidget *c = scroll_->widget(); c->resize(1160, c->sizeHint().height()); return c->grab(); }

    void tickTray(int tick) {
        if (tray_ && !shouldDraw() && tick % 10 == 0)
            tray_->setToolTip(QString("CPU %1°C avg · %2% · turbo %3")
                                  .arg(s_.avgTemp, 0, 'f', 0).arg(s_.usage, 0, 'f', 0).arg(!s_.turboAvailable() ? "n/a" : s_.turboOff() ? "off" : "on"));
    }

    void refresh() {
        if (!shouldDraw()) return;
        const double warm = s_.tmaxC * 0.70, hot = s_.tmaxC * 0.85, crit = s_.tmaxC * 0.95;
        const time_t now = time(nullptr);
        const int tier = History::tierFor(range_);
        const int step = h_.stepOf(tier);
        auto fetch = [&](int m) { std::vector<float> v; h_.fetch(tier, m, now, range_, v); return v; };

        // ---- CPU
        if (vis(cCpu_)) {
            std::vector<ChartWidget::Series> ts;
            {
                ts.reserve(s_.threads.size());
                for (size_t i = 0; i < s_.threads.size(); i++) {
                    std::vector<float> v;
                    ring_.fetch(int(i), now, range_, v);
                    ts.push_back({QString("CPU%1").arg(i), Col::thread(int(i)), false, std::move(v)});
                }
            }
            cCpu_->setSeries(std::move(ts), now, 1);
        }
        if (vis(legend_)) {
            std::vector<float> u, t, f;
            for (const ThreadState &th : s_.threads) { u.push_back(float(th.usage)); t.push_back(float(th.tempC)); f.push_back(float(th.freqMHz)); }
            legend_->setData(std::move(u), std::move(t), std::move(f), warm, hot, crit);
        }

        // ---- temperature + frequency
        auto colored = [&](double v, const QString &txt) {
            return QString("<span style='color:%1'>%2</span>").arg(Col::heat(v, warm, hot, crit).name(), txt);
        };
        if (vis(cTemp_)) {
            std::vector<ChartWidget::Series> ts;
            ts.push_back({"Average", Col::cyan(), true, fetch(0)});
            ts.push_back({"Hottest core", Col::orange(), false, fetch(1)});
            if (s_.sockets > 1) {
                ts.push_back({"CPU0 package", Col::yellow(), false, fetch(2)});
                ts.push_back({"CPU1 package", Col::pink(), false, fetch(3)});
            }
            cTemp_->setSeries(std::move(ts), now, step);
            cFreq_->setSeries({{"Average", Col::green(), true, fetch(5)}}, now, step);
        }
        if (vis(cTemp_)) {
            pcTemp_->setText(QString("Average %1 · Hottest %2")
                                 .arg(colored(s_.avgTemp, std::isnan(s_.avgTemp) ? "–" : QString("%1 °C").arg(s_.avgTemp, 0, 'f', 1)),
                                      colored(s_.maxTemp, std::isnan(s_.maxTemp) ? "–" : QString("%1 °C").arg(s_.maxTemp, 0, 'f', 1))));
            pcFreq_->setText(QString("Average %1 · CPU usage %2 %")
                                 .arg(std::isnan(s_.avgFreq) ? QString("–") : QString("%1 MHz").arg(s_.avgFreq, 0, 'f', 0)).arg(s_.usage, 0, 'f', 0));
            updateTurboButton();
        }

        // ---- memory + network
        if (vis(cMem_)) {
            cMem_->setSeries({{"Memory", Col::red(), true, fetch(6)}, {"Swap", Col::green(), false, fetch(7)}}, now, step);
            pcMem_->setText(QString("<span style='color:#e01b24'>●</span> %1 (%2%) of %3 · cache %4<br><span style='color:#33d17a'>●</span> Swap %5 (%6%) of %7")
                                .arg(humanBytes(s_.memUsed)).arg(s_.memPct, 0, 'f', 1).arg(humanBytes(s_.memTotal), humanBytes(s_.memCached))
                                .arg(humanBytes(s_.swapUsed)).arg(s_.swapPct, 0, 'f', 1).arg(humanBytes(s_.swapTotal)));
        }
        if (vis(cNet_)) {
            cNet_->setSeries({{"Receiving", Col::blue(), true, fetch(8)}, {"Sending", Col::orange(), true, fetch(9)}}, now, step);
            pcNet_->setText(QString("<span style='color:#3584e4'>▼ Receiving</span> %1 &nbsp; <span style='color:#ff7800'>▲ Sending</span> %2<br>"
                                    "<span style='color:#9a9aa2'>Total %3 received · %4 sent</span>")
                                .arg(humanRate(s_.rxMBs), humanRate(s_.txMBs), humanBytes(s_.rxTotal), humanBytes(s_.txTotal)));
        }

        // ---- disks
        for (DiskBlock *b : blocks_) {
            if (!vis(b)) continue;
            const DiskState &d = s_.disks[b->idx()];
            int m = Sampler::kBaseMetrics + 4 * b->idx();
            b->updateText(d);
            b->act()->setSeries({{"Active time", Col::cyan(), true, fetch(m)}}, now, step);
            b->thr()->setSeries({{"Reading", Col::blue(), false, fetch(m + 1)}, {"Writing", Col::orange(), false, fetch(m + 2)}}, now, step);
        }
    }

private:
    Sampler &s_;
    History &h_;
    UsageRing &ring_;
    QScrollArea *scroll_ = nullptr;
    QSystemTrayIcon *tray_ = nullptr;
    int range_ = 60;
    ChartWidget *cCpu_, *cTemp_, *cFreq_, *cMem_, *cNet_;
    PlotCell *pcTemp_, *pcFreq_, *pcMem_, *pcNet_;
    CpuLegend *legend_;
    QPushButton *turboBtn_ = nullptr;
    int turboState_ = -1;
    std::vector<DiskBlock *> blocks_;

    QWidget *buildCpu() {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(8);
        cCpu_ = new ChartWidget("%");
        cCpu_->setFixedY(100);
        cCpu_->setMinimumHeight(200);
        legend_ = new CpuLegend;
        v->addWidget(cCpu_);
        v->addWidget(legend_);
        return new Section("CPU", w);
    }

    QWidget *buildTemp() {
        auto *g = new ReflowGrid(270);
        cTemp_ = new ChartWidget("°C");
        cTemp_->setMinTop(60);
        pcTemp_ = new PlotCell("Temperature", cTemp_);
        cFreq_ = new ChartWidget("MHz");
        cFreq_->setMinTop(1000);
        pcFreq_ = new PlotCell("Frequency", cFreq_);
        auto *tc = new QWidget;
        auto *tv = new QVBoxLayout(tc);
        tv->setContentsMargins(0, 0, 0, 0);
        auto *tl = new QLabel("Intel Turbo Boost");
        tl->setStyleSheet("font-weight:600;color:#c8c8d0;");
        turboBtn_ = new QPushButton;
        turboBtn_->setObjectName("turbo");
        turboBtn_->setCursor(Qt::PointingHandCursor);
        turboBtn_->setMinimumHeight(64);
        connect(turboBtn_, &QPushButton::clicked, this, [this] { toggleTurbo(); });
        tv->addWidget(tl);
        tv->addWidget(turboBtn_);
        tv->addStretch();
        g->addCell(pcTemp_);
        g->addCell(pcFreq_);
        g->addCell(tc);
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
        auto *g = new ReflowGrid(540);
        for (size_t i = 0; i < s_.disks.size(); i++) {
            auto *b = new DiskBlock(s_.disks[i], int(i));
            blocks_.push_back(b);
            g->addCell(b);
        }
        return new Section("Disks", g);
    }

    void updateTurboButton() {
        if (!s_.turboAvailable()) { turboBtn_->hide(); return; }
        if (turboBtn_->isHidden()) turboBtn_->show();
        bool off = s_.turboOff();
        if (turboState_ == int(off)) return;
        turboState_ = int(off);
        turboBtn_->setText(off ? "OFF (permanent)\nclick to re-enable" : "ON\nclick to disable permanently");
        turboBtn_->setProperty("off", off);
        turboBtn_->style()->unpolish(turboBtn_);
        turboBtn_->style()->polish(turboBtn_);
    }

    void toggleTurbo() {
        bool off = s_.turboOff();
        QString q = off ? "Re-enable Intel Turbo Boost and remove the permanent setting?"
                        : "Disable Intel Turbo Boost PERMANENTLY?\n\nThe CPU will be capped at its base clock, also after every reboot, "
                          "until you re-enable it here. You will be asked for your password.";
        if (QMessageBox::question(this, "Turbo Boost", q) != QMessageBox::Yes) return;
        QString nt = Sampler::kNoTurbo, conf = Sampler::kTurboConf;
        QString script = off ? QString("echo 0 > %1 && rm -f %2").arg(nt, conf)
                             : QString("echo 1 > %1 && echo 'w %1 - - - - 1' > %2").arg(nt, conf);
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

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName("cpustat");
    app.setQuitOnLastWindowClosed(false);
    app.setStyle("Fusion");
    app.setStyleSheet(R"(
        QWidget { background:#2b2b2e; color:#eeeef0; font-size:13px; }
        QLabel { background:transparent; }
        QToolButton#sec { background:transparent; border:0; font-size:15px; font-weight:bold; padding:2px 4px; color:#eeeef0; }
        QPushButton#range { background:#36363a; border:1px solid #46464b; padding:5px 12px; border-radius:6px; color:#c8c8d0; }
        QPushButton#range:checked { background:#2f4a63; border-color:#5ec8ff; color:#ffffff; }
        QPushButton#turbo { background:#36363a; border:1px solid #46464b; border-radius:8px; padding:8px 14px; color:#33d17a; font-weight:600; }
        QPushButton#turbo[off="true"] { color:#ff8700; }
        QPushButton#turbo:hover { border-color:#5ec8ff; }
        QScrollArea { background:transparent; border:0; }
        QScrollBar:vertical { background:#2b2b2e; width:10px; }
        QScrollBar::handle:vertical { background:#4a4a4f; border-radius:5px; min-height:24px; }
        QScrollBar::add-line, QScrollBar::sub-line { height:0; }
        QToolTip { background:#36363a; color:#eeeef0; border:1px solid #4a4a4f; padding:4px; }
    )");


    bool minimized = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--minimized")) minimized = true;
        else if (!strcmp(argv[i], "--help")) { puts("cpustat-app [--minimized]"); return 0; }
    }

    // single instance: if already running, ask it to show its window
    QLockFile lock(QDir::temp().filePath(QString("cpustat-app-%1.lock").arg(getuid())));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0)) {
        qint64 pid;
        QString host, appn;
        if (lock.getLockInfo(&pid, &host, &appn) && pid > 0) kill(pid_t(pid), SIGUSR1);
        return 0;
    }

    Sampler sampler;
    History hist;
    hist.init(sampler.metricCount());

    UsageRing ring;
    ring.init(int(sampler.threads.size()));
    MainWindow win(sampler, hist, ring);

    if (pipe(g_sigPipe) == 0) {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_handler = onSigUsr1;
        sigaction(SIGUSR1, &sa, nullptr);
        auto *sn = new QSocketNotifier(g_sigPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(sn, &QSocketNotifier::activated, [&win] { char b[16]; if (read(g_sigPipe[0], b, sizeof b) < 0) {} win.bringUp(); });
    }

    QTimer timer;
    timer.setInterval(1000);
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
    });
    timer.start();

    // test hook: CPUSTAT_SHOT=/path/prefix saves screenshots of both tabs after a few seconds, then quits
    if (const char *shot = getenv("CPUSTAT_SHOT")) {
        QString pre = shot;
        QTimer::singleShot(15000, [&win] { win.prepareShot(); });
        QTimer::singleShot(20000, [&win, pre] { win.shot().save(pre + "-full.png"); QApplication::quit(); });
    }
    if (!minimized) win.show();
    else if (!QSystemTrayIcon::isSystemTrayAvailable()) win.show();
    return app.exec();
}
