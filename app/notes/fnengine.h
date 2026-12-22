// FineNotes' own notebook code (finenotes/finenotes.js) in a small
// JavaScript engine (quickjs/), on a thread of its own so that a save never
// holds up the pen.
#pragma once
#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QThread>
#include <functional>
#include <vector>

struct JSRuntime;
struct JSContext;

// The parts done in C++ because JavaScript is slow at them (see compress-native.ts).
namespace fnnative {
QByteArray inflate(const QByteArray &base64, double maxBytes, QString *error);  // UTF-8 text
QByteArray deflate(const QByteArray &utf8, int level);                          // base64
}

class FnEngine : public QObject {
    Q_OBJECT
public:
    explicit FnEngine(QObject *parent = nullptr);
    ~FnEngine() override;
    // Runs one engine function and waits for it (after anything queued before).
    QJsonObject call(const char *fn, const QJsonObject &arg);
    // Runs `job` on the engine's thread, after what was queued before. `done`
    // (may be empty) then runs on the caller's thread.
    void queue(std::function<void()> job, std::function<void()> done = {});
    // Points (x, y, pressure; FineNotes page pixels) of the strokes named by
    // handle in the last open or reload. Take them right after call().
    QHash<int, std::vector<float>> takePoints() { return std::move(m_points); }
    void drain();                                                 // waits for everything queued
    QJsonObject run(const char *fn, const QJsonObject &arg);      // on the engine's thread only

private:
    bool start();
    QThread m_thread;
    QObject *m_worker;          // lives on m_thread
    JSRuntime *m_rt = nullptr;  // made on first use, on m_thread
    JSContext *m_js = nullptr;
    bool m_ok = false;
    friend struct FnPoints;
    QHash<int, std::vector<float>> m_points;
};
