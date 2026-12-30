#include "fnengine.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QtDebug>
#include <zlib.h>

#include "quickjs/quickjs.h"

namespace fnnative {

QByteArray inflate(const QByteArray &base64, double maxBytes, QString *error) {
    const auto r = QByteArray::fromBase64Encoding(base64.trimmed(), QByteArray::AbortOnBase64DecodingErrors);
    if (!r) { *error = QStringLiteral("payload is not base64"); return {}; }
    const QByteArray &in = *r;
    z_stream z{};
    if (inflateInit2(&z, -15) != Z_OK) { *error = QStringLiteral("zlib"); return {}; }
    QByteArray out;
    z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(in.constData()));
    z.avail_in = (uInt)in.size();
    int rc = Z_OK;
    while (rc == Z_OK) {
        const qsizetype at = out.size();
        out.resize(at + std::max<qsizetype>(65536, in.size() * 2));
        z.next_out = reinterpret_cast<Bytef *>(out.data() + at);
        z.avail_out = (uInt)(out.size() - at);
        rc = ::inflate(&z, Z_NO_FLUSH);
        const bool full = z.avail_out == 0;
        out.resize(out.size() - z.avail_out);
        if ((double)out.size() > maxBytes) { *error = QStringLiteral("payload unpacks to too much"); break; }
        if (rc == Z_OK && z.avail_in == 0 && !full) break;  // cut short
    }
    inflateEnd(&z);
    if (error->isEmpty() && rc != Z_STREAM_END) *error = QStringLiteral("payload is incomplete or damaged");
    return error->isEmpty() ? out : QByteArray();
}

QByteArray deflate(const QByteArray &in, int level) {
    z_stream z{};
    if (deflateInit2(&z, level, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) return {};
    QByteArray out((qsizetype)deflateBound(&z, (uLong)in.size()), Qt::Uninitialized);
    z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(in.constData()));
    z.avail_in = (uInt)in.size();
    z.next_out = reinterpret_cast<Bytef *>(out.data());
    z.avail_out = (uInt)out.size();
    ::deflate(&z, Z_FINISH);
    out.resize((qsizetype)z.total_out);
    deflateEnd(&z);
    return out.toBase64();
}

}  // namespace fnnative

static QByteArray bytesOf(JSContext *c, JSValueConst v) {
    size_t n = 0;
    const char *s = JS_ToCStringLen(c, &n, v);
    QByteArray out(s, s ? (qsizetype)n : 0);
    JS_FreeCString(c, s);
    return out;
}
static JSValue jsText(JSContext *c, const QByteArray &b) { return JS_NewStringLen(c, b.constData(), (size_t)b.size()); }

static JSValue jsInflate(JSContext *c, JSValueConst, int, JSValueConst *a) {
    double max = 0;
    JS_ToFloat64(c, &max, a[1]);
    QString error;
    const QByteArray out = fnnative::inflate(bytesOf(c, a[0]), max, &error);
    return error.isEmpty() ? jsText(c, out) : JS_ThrowRangeError(c, "%s", error.toUtf8().constData());
}
static JSValue jsDeflate(JSContext *c, JSValueConst, int, JSValueConst *a) {
    int32_t level = 6;
    JS_ToInt32(c, &level, a[1]);
    return jsText(c, fnnative::deflate(bytesOf(c, a[0]), level));
}

struct FnPoints {
    static JSValue take(JSContext *c, JSValueConst, int, JSValueConst *a) {
        int32_t h = 0;
        int64_t n = 0;
        JS_ToInt32(c, &h, a[0]);
        JS_GetLength(c, a[1], &n);
        std::vector<float> v((size_t)n);
        for (int64_t i = 0; i < n; i++) {
            JSValue e = JS_GetPropertyUint32(c, a[1], (uint32_t)i);
            double d = 0;
            JS_ToFloat64(c, &d, e);  // a number, so nothing to free
            v[(size_t)i] = (float)d;
        }
        static_cast<FnEngine *>(JS_GetContextOpaque(c))->m_points.insert(h, std::move(v));
        return JS_UNDEFINED;
    }
};

static QString failure(JSContext *c) {
    JSValue e = JS_GetException(c);
    JSValue stack = JS_GetPropertyStr(c, e, "stack");
    const QString out = QString::fromUtf8(bytesOf(c, e)) + QLatin1Char(' ') + QString::fromUtf8(bytesOf(c, stack)).left(600);
    JS_FreeValue(c, stack);
    JS_FreeValue(c, e);
    return out;
}

FnEngine::FnEngine(QObject *parent) : QObject(parent), m_worker(new QObject) {
    m_thread.setObjectName(QStringLiteral("finenotes"));
    m_thread.setStackSize(4 * 1024 * 1024);  // the JavaScript engine recurses deeply
    m_worker->moveToThread(&m_thread);
    QObject::connect(&m_thread, &QThread::finished, m_worker, [this] {
        if (m_js) JS_FreeContext(m_js);
        if (m_rt) JS_FreeRuntime(m_rt);
        m_js = nullptr;
        m_rt = nullptr;
    }, Qt::DirectConnection);
    m_thread.start();
}

FnEngine::~FnEngine() {
    drain();
    m_thread.quit();
    m_thread.wait();
    delete m_worker;
}

bool FnEngine::start() {
    if (m_js) return m_ok;
    QElapsedTimer t;
    t.start();
    m_rt = JS_NewRuntime();
    JS_SetMaxStackSize(m_rt, 3 * 1024 * 1024);
    m_js = JS_NewContext(m_rt);
    JSValue global = JS_GetGlobalObject(m_js), native = JS_NewObject(m_js);
    JS_SetPropertyStr(m_js, native, "inflate", JS_NewCFunction(m_js, jsInflate, "inflate", 2));
    JS_SetPropertyStr(m_js, native, "deflate", JS_NewCFunction(m_js, jsDeflate, "deflate", 2));
    JS_SetPropertyStr(m_js, native, "points", JS_NewCFunction(m_js, FnPoints::take, "points", 2));
    JS_SetContextOpaque(m_js, this);
    JS_SetPropertyStr(m_js, global, "native", native);
    JS_FreeValue(m_js, global);
    QFile f(qEnvironmentVariable("INKNOTES_FINENOTES_JS", QStringLiteral(":/notes/finenotes/finenotes.js")));
    if (!f.open(QIODevice::ReadOnly)) {
        qWarning() << "finenotes.js missing";
        return false;
    }
    const QByteArray code = f.readAll();  // NUL-terminated, as JS_Eval wants
    JSValue r = JS_Eval(m_js, code.constData(), (size_t)code.size(), "finenotes.js", JS_EVAL_TYPE_GLOBAL);
    m_ok = !JS_IsException(r);
    if (!m_ok) qWarning().noquote() << "finenotes.js:" << failure(m_js);
    JS_FreeValue(m_js, r);
    qInfo() << "FineNotes engine started in" << t.elapsed() << "ms";
    return m_ok;
}

QJsonObject FnEngine::run(const char *fn, const QJsonObject &arg) {
    Q_ASSERT(QThread::currentThread() == &m_thread);
    if (!start()) return {{QStringLiteral("error"), QStringLiteral("FineNotes engine did not start")}};
    QElapsedTimer t;
    t.start();
    JS_UpdateStackTop(m_rt);
    JSValue global = JS_GetGlobalObject(m_js), f = JS_GetPropertyStr(m_js, global, "inkpadFineNotes");
    JSValue a[2] = {JS_NewString(m_js, fn), jsText(m_js, QJsonDocument(arg).toJson(QJsonDocument::Compact))};
    JSValue r = JS_Call(m_js, f, global, 2, a);
    QJsonObject out;
    qint64 js = 0;
    if (JS_IsException(r)) {
        out[QStringLiteral("error")] = failure(m_js);
    } else {
        const QByteArray text = bytesOf(m_js, r);
        js = t.restart();
        out = QJsonDocument::fromJson(text).object();
    }
    for (JSValue v : {r, a[0], a[1], f, global}) JS_FreeValue(m_js, v);
    if (out.contains(QStringLiteral("error")))
        qWarning().noquote() << "FineNotes" << fn << "failed:" << out[QStringLiteral("error")].toString() << out[QStringLiteral("stack")].toString().left(600);
    if (js > 30) qInfo() << "FineNotes" << fn << js << "ms, reading the answer" << t.elapsed() << "ms";
    return out;
}

QJsonObject FnEngine::call(const char *fn, const QJsonObject &arg) {
    QJsonObject out;
    QMetaObject::invokeMethod(m_worker, [&] { out = run(fn, arg); }, Qt::BlockingQueuedConnection);
    return out;
}

void FnEngine::queue(std::function<void()> job, std::function<void()> done) {
    QMetaObject::invokeMethod(m_worker, [this, job = std::move(job), done = std::move(done)] {
        job();
        if (done) QMetaObject::invokeMethod(this, done, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void FnEngine::drain() {
    if (m_thread.isRunning()) QMetaObject::invokeMethod(m_worker, [] {}, Qt::BlockingQueuedConnection);
}
