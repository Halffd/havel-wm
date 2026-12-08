#pragma once

#include <QObject>
#include <QString>
#include <QVector>
#include <QLocalSocket>
#include <QHash>
#include <QJsonObject>
#include <QJsonValue>

namespace havel {

// One window as the compositor reports it over IPC.
struct WindowInfo {
    quint64 id = 0;
    QString appId;
    QString title;
    quint32 workspace = 0;
    bool focused = false;
    bool minimized = false;
    bool floating = false;
    bool fullscreen = false;
    bool maximized = false;
    double opacity = 1.0;
};

/**
 * IPC client for communicating with the compositor.
 *
 * The compositor speaks JSON-RPC 2.0 (see IPC_API.md): a request is
 * {"jsonrpc":"2.0","id":N,"method":"...","params":{...}} and the answer
 * is {"id":N,"result":...} or {"id":N,"error":{"code":..,"message":..}}.
 * One request per line, one answer per line.
 */
class IPCClient : public QObject {
    Q_OBJECT

public:
    explicit IPCClient(QObject* parent = nullptr);
    ~IPCClient();

    // Connect to compositor IPC socket
    bool connectToSocket(const QString& socketPath);
    void disconnect();
    bool isConnected() const { return m_connected; }

    // Query window data
    void requestWindows();
    void requestFocused();

    // Window actions
    void focusWindow(quint64 id);
    void minimizeWindow(quint64 id);
    void maximizeWindow(quint64 id);
    void restoreWindow(quint64 id);
    void closeWindow(quint64 id);

    // Get current window list
    const QVector<WindowInfo>& windows() const { return m_windows; }

    // The window the compositor reports as focused
    quint64 focusedWindowId() const { return m_focusedWindowId; }

signals:
    void connected();
    void disconnected();
    void windowsUpdated(const QVector<WindowInfo>& windows);
    void focusedChanged(quint64 windowId);
    void socketError(const QString& message);

private slots:
    void onDataReceived();
    void onConnected();
    void onDisconnected();
    void onSocketError(QLocalSocket::LocalSocketError error);

private:
    void sendRequest(const QString& method, const QJsonObject& params);
    void handleResponse(const QString& method, const QJsonValue& result);
    static WindowInfo parseWindow(const QJsonObject& object);

    QLocalSocket* m_socket;
    QString m_socketPath;
    bool m_connected = false;
    QVector<WindowInfo> m_windows;
    QByteArray m_buffer;
    int m_nextRequestId = 1;
    // Request id -> method, so an answer can be routed to its caller.
    QHash<int, QString> m_pending;
    quint64 m_focusedWindowId = 0;
};

} // namespace havel
