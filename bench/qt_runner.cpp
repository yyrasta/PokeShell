// SPDX-License-Identifier: MIT
// qt_runner: loads qt_bar.qml / qt_panel.qml (same scene as wl_cairo_bar) in a QQuickView.
//
//   qt_runner --mode bar|island|panel|full [--anim-fps N] [--qml-dir DIR] [--out-w W] [--out-h H]
//
// Why this is a plain xdg_toplevel and not a layer-shell surface: layer-shell-qt is only packaged for Qt5 in the
// sandbox distro, and the layer role does not change the toolkit's resident cost or CPU. The scene-graph backend is
// forced to "software" because a GPU-less sandbox cannot represent Qt's default RHI/OpenGL path. See bench/README.md.
//
// stdout protocol (same as the other clients): COMMIT/READY <realtime_ns> on first frameSwapped,
// COMMITS <n> on SIGUSR1, BACKEND <name>.
#include <QGuiApplication>
#include <QImage>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickImageProvider>
#include <QQuickView>
#include <QQuickWindow>
#include <QSocketNotifier>
#include <QString>
#include <QSurfaceFormat>

#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <sys/signalfd.h>
#include <unistd.h>

static unsigned long long ns_realtime() {
  timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return (unsigned long long)ts.tv_sec * 1000000000ull + (unsigned long long)ts.tv_nsec;
}

class SpriteProvider : public QQuickImageProvider {
 public:
  SpriteProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
  QImage requestImage(const QString& id, QSize* size, const QSize&) override {
    static const char* A[12] = {"....oooo....", "..oooooooo..", ".oooooooooo.", ".ooWKooWKoo.", ".oooooooooo.", ".ooooRRoooo.",
                                ".oooooooooo.", "..oooooooo..", "..o.oooo.o..", "..o..oo..o..", "............", "............"};
    static const char* B[12] = {"....oooo....", "..oooooooo..", ".oooooooooo.", ".oKKooKKooo.", ".oooooooooo.", ".ooooRRoooo.",
                                ".oooooooooo.", "..oooooooo..", ".o..oooo..o.", "....oooo....", "............", "............"};
    const char** rows = id == QLatin1String("1") ? B : A;
    QImage img(12, 12, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    for (int y = 0; y < 12; ++y)
      for (int x = 0; x < 12; ++x) {
        QRgb c = 0;
        switch (rows[y][x]) {
          case 'o': c = qRgba(0x5a, 0xa4, 0x69, 0xff); break;
          case 'W': c = qRgba(0xf4, 0xf4, 0xf4, 0xff); break;
          case 'K': c = qRgba(0x1a, 0x1a, 0x1a, 0xff); break;
          case 'R': c = qRgba(0xe0, 0x60, 0x70, 0xff); break;
          default: break;
        }
        if (c) img.setPixel(x, y, c);
      }
    if (size) *size = img.size();
    return img;
  }
};

int main(int argc, char** argv) {
  QString mode = "bar", qmlDir = ".";
  int animFps = 0, outW = 1366, outH = 768;
  for (int i = 1; i < argc; ++i) {
    auto val = [&]() { return i + 1 < argc ? QString::fromLocal8Bit(argv[++i]) : QString(); };
    if (!std::strcmp(argv[i], "--mode")) mode = val();
    else if (!std::strcmp(argv[i], "--anim-fps")) animFps = val().toInt();
    else if (!std::strcmp(argv[i], "--qml-dir")) qmlDir = val();
    else if (!std::strcmp(argv[i], "--out-w")) outW = val().toInt();
    else if (!std::strcmp(argv[i], "--out-h")) outH = val().toInt();
    else {
      std::fprintf(stderr, "unknown option %s\n", argv[i]);
      return 2;
    }
  }

  // Signals through signalfd + QSocketNotifier (blocked before Qt spawns any thread).
  sigset_t sigs;
  sigemptyset(&sigs);
  sigaddset(&sigs, SIGUSR1);
  sigaddset(&sigs, SIGTERM);
  sigaddset(&sigs, SIGINT);
  sigprocmask(SIG_BLOCK, &sigs, nullptr);
  const int sfd = signalfd(-1, &sigs, SFD_CLOEXEC | SFD_NONBLOCK);

  QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
  QGuiApplication app(argc, argv);

  QSize sz;
  QString qml = "qt_bar.qml";
  if (mode == "bar") sz = QSize(outW, 34);
  else if (mode == "island") sz = QSize(640, 40);
  else if (mode == "panel") { sz = QSize(420, 520); qml = "qt_panel.qml"; }
  else if (mode == "full") sz = QSize(outW, outH);
  else {
    std::fprintf(stderr, "unknown mode %s\n", qPrintable(mode));
    return 2;
  }

  QQuickView view;
  view.engine()->addImageProvider("sprite", new SpriteProvider);
  view.rootContext()->setContextProperty("mode", mode);
  view.rootContext()->setContextProperty("animFps", animFps);
  QSurfaceFormat fmt;
  fmt.setAlphaBufferSize(8);
  view.setFormat(fmt);
  view.setColor(Qt::transparent);
  view.setFlags(Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
  view.setTitle("pokeshell-bench-qt-" + mode);
  view.setResizeMode(QQuickView::SizeRootObjectToView);
  view.setMinimumSize(sz);  // min == max => sway floats it and keeps the size
  view.setMaximumSize(sz);
  view.resize(sz);
  view.setSource(QUrl::fromLocalFile(qmlDir + "/" + qml));
  if (view.status() != QQuickView::Ready) {
    std::fprintf(stderr, "QML load failed\n");
    for (const auto& e : view.errors()) std::fprintf(stderr, "%s\n", qPrintable(e.toString()));
    return 3;
  }

  unsigned long frames = 0;
  bool first = false;
  QObject::connect(&view, &QQuickWindow::frameSwapped, &view, [&]() {
    ++frames;
    if (!first) {
      first = true;
      unsigned long long t = ns_realtime();
      std::printf("COMMIT %llu\nREADY %llu\n", t, t);
      std::fflush(stdout);
    }
  });

  QSocketNotifier sn(sfd, QSocketNotifier::Read);
  QObject::connect(&sn, &QSocketNotifier::activated, [&]() {
    signalfd_siginfo si;
    while (read(sfd, &si, sizeof si) == ssize_t(sizeof si)) {
      if (si.ssi_signo == SIGUSR1) {
        std::printf("COMMITS %lu\n", frames);
        std::fflush(stdout);
      } else {
        app.quit();
      }
    }
  });

  view.show();
  std::printf("BACKEND %s\n", view.rendererInterface() ? "has-renderer-interface" : "none");
  std::fflush(stdout);
  return app.exec();
}
