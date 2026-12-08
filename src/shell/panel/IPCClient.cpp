#include "IPCClient.hpp"

#include <QLocalSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>

namespace havel {

IPCClient::IPCClient(QObject* parent)
    : QObject(parent)
    , m_socket(new QLocalSocket(this))
{
    connect(m_socket, &QLocalSocket::connected, this, &IPCClient::onConnected);
    connect(m_socket, &QLocalSocket::disconnected, this, &IPCClient::onDisconnected);
    connect(m_socket, &QLocalSocket::readyRead, this, &IPCClient::onDataReceived);
    connect(m_socket, &QLocalSocket::errorOccurred, this, &IPCClient::onSocketError);
}

IPCClient::~IPCClient() {
    disconnect();
}

bool IPCClient::connectToSocket(const QString& socketPath) {
    m_socketPath = socketPath;
    m_socket->connectToServer(socketPath);
    return m_socket->waitForConnected(1000);
}

void IPCClient::disconnect() {
    if (m_socket->state() == QLocalSocket::ConnectedState) {
        m_socket->disconnectFromServer();
    }
    m_connected = false;
    m_windows.clear();
    m_pending.clear();
}

void IPCClient::requestWindows() {
    sendRequest("get_windows", QJsonObject());
}

void IPCClient::requestFocused() {
    sendRequest("get_focused", QJsonObject());
}

void IPCClient::focusWindow(quint64 id) {
    QJsonObject params;
    params["id"] = static_cast<double>(id);
    sendRequest("focus", params);
}

void IPCClient::minimizeWindow(quint64 id) {
    QJsonObject params;
    params["id"] = static_cast<double>(id);
    sendRequest("minimize", params);
}

void IPCClient::maximizeWindow(quint64 id) {
    QJsonObject params;
    params["id"] = static_cast<double>(id);
    sendRequest("maximize", params);
}

void IPCClient::restoreWindow(quint64 id) {
    QJsonObject params;
    params["id"] = static_cast<double>(id);
    sendRequest("restore", params);
}

void IPCClient::closeWindow(quint64 id) {
    QJsonObject params;
    params["id"] = static_cast<double>(id);
    sendRequest("close", params);
}

void IPCClient::sendRequest(const QString& method, const QJsonObject& params) {
    if (!m_connected) return;

    int id = m_nextRequestId++;
    QJsonObject request;
    request["jsonrpc"] = "2.0";
    request["id"] = id;
    request["method"] = method;
    request["params"] = params;
    m_pending.insert(id, method);

    QByteArray payload = QJsonDocument(request).toJson(QJsonDocument::Compact);
    payload.append('\n');
    m_socket->write(payload);
    m_socket->flush();
}

void IPCClient::onConnected() {
    m_connected = true;
    emit connected();
}

void IPCClient::onDisconnected() {
    m_connected = false;
    m_windows.clear();
    m_pending.clear();
    emit disconnected();
}

void IPCClient::onSocketError(QLocalSocket::LocalSocketError error) {
    Q_UNUSED(error);
    emit socketError(m_socket->errorString());
}

void IPCClient::onDataReceived() {
    m_buffer += m_socket->readAll();

    int newline;
    while ((newline = m_buffer.indexOf('\n')) >= 0) {
        QByteArray line = m_buffer.left(newline).trimmed();
        m_buffer.remove(0, newline + 1);
        if (line.isEmpty()) continue;

        QJsonParseError parseError;
        QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            emit socketError(QString("malformed IPC answer: %1").arg(line.left(120)));
            continue;
        }

        QJsonObject message = document.object();
        if (!message.contains("id")) {
            // A server-pushed event. The panel polls, so there is nothing
            // to route it to.
            continue;
        }

        int id = message.value("id").toInt(-1);
        QString method = m_pending.take(id);
        if (method.isEmpty()) {
            // Not an answer to a request of ours.
            continue;
        }

        if (message.contains("error")) {
            QJsonObject error = message.value("error").toObject();
            emit socketError(error.value("message").toString(
                QString("IPC call %1 failed").arg(method)));
            continue;
        }

        handleResponse(method, message.value("result"));
    }
}

void IPCClient::handleResponse(const QString& method, const QJsonValue& result) {
    if (method == "get_windows") {
        QVector<WindowInfo> windows;
        const QJsonArray array = result.toArray();
        for (const QJsonValue& value : array) {
            if (!value.isObject()) continue;
            WindowInfo info = parseWindow(value.toObject());
            info.focused = (info.id == m_focusedWindowId);
            windows.append(info);
        }
        m_windows = windows;
        emit windowsUpdated(m_windows);
    } else if (method == "get_focused") {
        m_focusedWindowId = static_cast<quint64>(result.toObject().value("id").toDouble());
        emit focusedChanged(m_focusedWindowId);
    }
}

WindowInfo IPCClient::parseWindow(const QJsonObject& object) {
    WindowInfo info;
    info.id = static_cast<quint64>(object.value("id").toDouble());
    info.appId = object.value("appId").toString();
    info.title = object.value("title").toString();
    info.workspace = static_cast<quint32>(object.value("workspace").toDouble());
    info.minimized = object.value("minimized").toBool();
    info.floating = object.value("floating").toBool();
    info.fullscreen = object.value("fullscreen").toBool();
    info.maximized = object.value("maximized").toBool();
    info.opacity = object.value("opacity").toDouble(1.0);
    return info;
}

} // namespace havel
