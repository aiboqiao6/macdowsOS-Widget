#include "FinderActivation.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTimer>
#include <QVariant>
#include <utility>

namespace {
constexpr qsizetype maximumMessage = 65536;
constexpr int maximumFolders = 32;
constexpr int maximumClients = 16;
QString endpoint() {
    const auto user = QCryptographicHash::hash(QDir::homePath().toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
    return QStringLiteral("macdowsOS.Desktop.Finder.v1.") + QString::fromLatin1(user);
}
bool validPath(const QString &path) {
    return !path.isEmpty() && path.size() <= 32767 && !path.contains(QChar::Null)
        && QDir::isAbsolutePath(path);
}
bool validRequest(const FinderActivation::Request &request) {
    if (!request.revealFile.isEmpty())
        return request.folders.isEmpty() && validPath(request.revealFile);
    if (request.folders.isEmpty() || request.folders.size() > maximumFolders) return false;
    for (const auto &path : request.folders)
        if (!validPath(path)) return false;
    return true;
}
}
FinderActivation::FinderActivation(QObject *parent) : QObject(parent), m_server(new QLocalServer(this)) {
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    m_server->setMaxPendingConnections(maximumClients);
    connect(m_server, &QLocalServer::newConnection, this, &FinderActivation::acceptConnections);
}
FinderActivation::~FinderActivation() {
    qApp->setProperty("finderActivationReady", false);
}
bool FinderActivation::listen() {
    const bool ready = m_server->listen(endpoint());
    qApp->setProperty("finderActivationReady", ready);
    return ready;
}
void FinderActivation::setHandler(std::function<void(const Request &)> handler) {
    m_handler = std::move(handler);
    scheduleDelivery();
}
void FinderActivation::scheduleDelivery() {
    if (!m_handler || m_pending.isEmpty() || m_deliveryScheduled) return;
    m_deliveryScheduled = true;
    QTimer::singleShot(0, this, [this] {
        m_deliveryScheduled = false;
        if (!m_handler) return;
        const auto queued = std::exchange(m_pending, {});
        for (const auto &request : queued) {
            if (!m_handler) break;
            m_handler(request);
        }
    });
}
bool FinderActivation::enqueue(const Request &request) {
    if (!validRequest(request) || m_pending.size() >= maximumClients) return false;
    m_pending.append(request);
    scheduleDelivery();
    return true;
}
void FinderActivation::acceptConnections() {
    while (auto *socket = m_server->nextPendingConnection()) {
        if (findChildren<QLocalSocket *>(QString{}, Qt::FindDirectChildrenOnly).size() >= maximumClients) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        socket->setParent(this);
        socket->setReadBufferSize(maximumMessage + 1);
        auto *timeout = new QTimer(socket);
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, socket, [socket] { socket->abort(); socket->deleteLater(); });
        timeout->start(5000);
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        auto receive = [this, socket, timeout] {
            if (socket->property("activationHandled").toBool()) return;
            const auto bytes = socket->peek(maximumMessage + 1);
            const auto newline = bytes.indexOf('\n');
            if (bytes.size() > maximumMessage) { socket->abort(); return; }
            if (newline < 0) return;
            socket->setProperty("activationHandled", true);
            timeout->stop();
            QJsonParseError error;
            const auto doc = QJsonDocument::fromJson(socket->read(newline + 1).trimmed(), &error);
            const auto object = doc.object();
            Request request;
            bool valid = error.error == QJsonParseError::NoError && doc.isObject()
                && object.size() == 2 && object.value("version") == QJsonValue(1);
            if (const auto folders = object.value("folders"); folders.isArray()) {
                for (const auto &path : folders.toArray()) {
                    valid = valid && path.isString();
                    request.folders.append(path.toString());
                }
            } else {
                const auto file = object.value("revealFile");
                valid = valid && file.isString();
                request.revealFile = file.toString();
            }
            const bool accepted = valid && enqueue(request);
            socket->write(accepted ? "accepted\n" : "rejected\n");
            socket->disconnectFromServer();
        };
        connect(socket, &QLocalSocket::readyRead, socket, receive);
        receive();
    }
}
bool FinderActivation::send(const Request &request, QString *error) {
    const auto fail = [error](const QString &message) { if (error) *error = message; return false; };
    if (!validRequest(request)) return fail(QStringLiteral("无效的访达请求"));
    QJsonObject message{{"version", 1}};
    if (request.revealFile.isEmpty())
        message.insert("folders", QJsonArray::fromStringList(request.folders));
    else
        message.insert("revealFile", request.revealFile);
    const auto payload = QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
    if (payload.size() > maximumMessage) return fail(QStringLiteral("访达请求过大"));
    QLocalSocket socket;
    socket.connectToServer(endpoint());
    if (!socket.waitForConnected(3000)) return fail(QStringLiteral("无法连接正在运行的 Desktop，请稍后重试"));
    socket.write(payload);
    if (socket.bytesToWrite() && !socket.waitForBytesWritten(3000)) return fail(QStringLiteral("无法转交文件夹打开请求"));
    QByteArray reply;
    while (!reply.contains('\n') && reply.size() < 32) {
        if (!socket.bytesAvailable() && !socket.waitForReadyRead(3000)) break;
        reply += socket.read(32 - reply.size());
    }
    if (reply != "accepted\n") return fail(QStringLiteral("Desktop 未接受访达请求，请稍后重试"));
    return true;
}


