// Icons from the device's PocketBook theme (InkView GetResource), so the app
// looks like the stock apps. Falls back to the app's own SVG icons when the
// theme has no matching bitmap (and in the emulator).
// QML: "image://theme/<app icon name>" or "image://theme/<app icon name>/inv".
#pragma once
#include <QQuickImageProvider>

class ThemeIconProvider : public QQuickImageProvider {
public:
    ThemeIconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override;
};
