// Panel IPC client test.
//
// The Qt panel talks to the compositor over the IPC socket. This test
// drives the panel's own client (IPCClient) against a live compositor
// and checks that the calls it makes reach the compositor:
//
//   1. the client connects to the compositor socket
//   2. get_windows reports the probe window
//   3. focus moves the compositor's focus onto that window
//   4. minimize marks the window minimized
//   5. close removes the window from the window list
//
// Usage: test-panel-ipc <socket-path> <app-id>
//
// The probe window is expected to exist already (the test does not
// create clients); the app id is the one it was mapped with.

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTimer>
#include <QVector>

#include <cstdio>

#include "IPCClient.hpp"

namespace {

int g_failures = 0;

void check(bool ok, const char* what, const QString& detail = QString()) {
    if (ok) {
        std::printf("PASS %s\n", what);
    } else {
        g_failures++;
        if (detail.isEmpty()) {
            std::printf("FAIL %s\n", what);
        } else {
            std::printf("FAIL %s: %s\n", what, detail.toUtf8().constData());
        }
    }
    std::fflush(stdout);
}

// A second connection to the compositor. The client under test makes the
// calls; this one reads the state those calls are supposed to change.
class Query {
public:
    explicit Query(const QString& path) : m_socket(new QLocalSocket()) {
        m_socket->connectToServer(path);
        m_socket->waitForConnected(2000);
    }

    ~Query() {
        m_socket->disconnectFromServer();
        delete m_socket;
    }

    bool connected() const {
        return m_socket->state() == QLocalSocket::ConnectedState;
    }

    QJsonValue call(const QString& method, const QJsonObject& params = QJsonObject()) {
        QJsonObject request;
        request["jsonrpc"] = "2.0";
        request["id"] = m_nextId++;
        request["method"] = method;
        request["params"] = params;
        m_socket->write(QJsonDocument(request).toJson(QJsonDocument::Compact));
        m_socket->write("\n");
        m_socket->flush();

        QByteArray buffer;
        while (!buffer.contains('\n')) {
            if (!m_socket->waitForReadyRead(5000)) return QJsonValue();
            buffer += m_socket->readAll();
        }
        const int newline = buffer.indexOf('\n');
        const QJsonDocument document = QJsonDocument::fromJson(buffer.left(newline));
        if (!document.isObject()) return QJsonValue();
        return document.object().value("result");
    }

private:
    QLocalSocket* m_socket;
    int m_nextId = 1;
};

// Run the event loop until the condition holds or the timeout expires.
// The predicate is checked after every event, so the compositor's
// answers are processed while waiting.
template <typename Predicate>
bool waitFor(Predicate predicate, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate()) {
        if (timer.elapsed() > timeoutMs) return false;
        QEventLoop loop;
        QTimer::singleShot(50, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc < 3) {
        std::printf("usage: test-panel-ipc <socket-path> <app-id>\n");
        return 2;
    }
    const QString socketPath = QString::fromLocal8Bit(argv[1]);
    const QString appId = QString::fromLocal8Bit(argv[2]);

    Query query(socketPath);
    check(query.connected(), "the test can read the compositor over IPC");
    if (!query.connected()) return 1;

    havel::IPCClient client;
    const bool connected = client.connectToSocket(socketPath);
    check(connected, "the panel client connects to the compositor socket");
    if (!connected) return 1;

    // The client's answers arrive through the event loop, so the loop has
    // to run while the client waits for them.
    QEventLoop loop;
    bool gotWindows = false;
    QVector<havel::WindowInfo> listed;
    QObject::connect(&client, &havel::IPCClient::windowsUpdated, &loop,
                     [&](const QVector<havel::WindowInfo>& windows) {
                         listed = windows;
                         gotWindows = true;
                         loop.quit();
                     });
    client.requestWindows();
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    loop.exec();

    check(gotWindows, "the panel client receives the window list");
    if (!gotWindows) return 1;

    quint64 windowId = 0;
    for (const auto& window : listed) {
        if (window.appId == appId) windowId = window.id;
    }
    check(windowId != 0, "the window list holds the probe window",
          QString("listed %1 window(s), none with app id %2").arg(listed.size()).arg(appId));
    if (windowId == 0) return 1;

    // focus: the compositor must report the probe window as focused.
    client.focusWindow(windowId);
    bool focused = false;
    waitFor([&]() {
        const QJsonObject result = query.call("get_focused").toObject();
        focused = result.value("id").toDouble() == static_cast<double>(windowId);
        return focused;
    }, 5000);
    check(focused, "focus moves the compositor focus to the window");

    // minimize: the compositor must report the window as minimized.
    client.minimizeWindow(windowId);
    bool minimized = false;
    waitFor([&]() {
        QJsonObject params;
        params["id"] = static_cast<double>(windowId);
        const QJsonObject result = query.call("get_window", params).toObject();
        minimized = result.value("minimized").toBool();
        return minimized;
    }, 5000);
    check(minimized, "minimize marks the window minimized");

    // close: the window must leave the list.
    client.closeWindow(windowId);
    bool gone = false;
    waitFor([&]() {
        const QJsonArray windows = query.call("get_windows").toArray();
        gone = true;
        for (const QJsonValue& value : windows) {
            const QJsonObject window = value.toObject();
            if (static_cast<quint64>(window.value("id").toDouble()) == windowId) {
                gone = false;
            }
        }
        return gone;
    }, 5000);
    check(gone, "close removes the window from the list");

    if (g_failures > 0) {
        std::printf("panel IPC: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("panel IPC: all checks passed\n");
    return 0;
}
