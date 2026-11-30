#pragma once
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QSaveFile>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QScreen>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <QWidget>
#include <array>

inline QString desktopLaunchFixtureReport(const QString &directory, const QStringList &arguments) {
    const auto key = QCryptographicHash::hash(arguments.join(QChar::Null).toUtf8(),
                                             QCryptographicHash::Sha256).toHex();
    return QDir(directory).filePath(QString::fromLatin1(key) + ".json");
}
inline int runDesktopLaunchFixture(QApplication &app, const QString &directory) {
    const auto arguments = app.arguments().mid(1);
    QSaveFile file(desktopLaunchFixtureReport(directory, arguments));
    if (!file.open(QIODevice::WriteOnly))
        return 3;
    file.write(QJsonDocument(QJsonObject{
                   {"executable", app.applicationFilePath()},
                   {"pid", QString::number(QCoreApplication::applicationPid())},
                   {"arguments", QJsonArray::fromStringList(arguments)}})
                   .toJson(QJsonDocument::Compact));
    return file.commit() ? 0 : 4;
}

// Disposable processes exercise real HWND behavior without operating on the
// user's applications, system settings, radios or power state.
inline int runDesktopNativeFixture(QApplication& app, const QString& name) {
    QLocalServer server;
    app.setQuitOnLastWindowClosed(false);
    std::array<QWidget, 3> windows;
    const QRect available = app.primaryScreen()->availableGeometry();
    QJsonArray ids;
    for (int i=0;i<3;++i) {
        auto& window = windows[i];
        window.setWindowTitle(name + QString(" · %1").arg(i+1));
        window.setGeometry(available.left()+70+i*45, available.top()+70+i*35, 420, 270);
        window.setAutoFillBackground(true);
        QPalette colors = window.palette();
        colors.setColor(QPalette::Window, QColor(42+i*30,92,118));
        window.setPalette(colors);
        if (i==2) window.showMinimized(); else window.show();
        ids.append(QString::number(window.winId()));
    }
    QObject::connect(&server,&QLocalServer::newConnection,&app,[&] {
        auto* socket = server.nextPendingConnection();
        if (!socket) return;
        socket->setParent(&server);
        socket->write(QJsonDocument(QJsonObject{{"windows",ids},{"pid",QString::number(QCoreApplication::applicationPid())}}).toJson(QJsonDocument::Compact)+QByteArray(1,char(10)));
        socket->flush();
        QObject::connect(socket,&QLocalSocket::readyRead,&app,[&,socket] {
            while (socket->canReadLine()) {
                const auto line = socket->readLine().trimmed();
                if (line=="quit") { app.quit(); return; }
                if (line=="pause") {
                    socket->write((QByteArray("paused")+char(10)));socket->flush();
                    socket->waitForBytesWritten(100);
                    QThread::msleep(700);
                    socket->write((QByteArray("awake")+char(10)));socket->flush();
                }
            }
        });
    });
    if (!server.listen(name)) return 2;
    QTimer::singleShot(30000,&app,&QApplication::quit);
    return app.exec();
}

class DesktopNativeFixture final {
public:
    ~DesktopNativeFixture() { stop(); }
    bool start(const QString& executable=QCoreApplication::applicationFilePath()) {
        const QString name = "macdows-desktop-test-"+QUuid::createUuid().toString(QUuid::WithoutBraces);
        process.start(executable,{"--desktop-native-fixture",name});
        if (!process.waitForStarted(2500)) { qWarning()<<"fixture start error"<<process.errorString(); return false; }
        QElapsedTimer timeout;timeout.start();
        while (timeout.elapsed()<5000) {
            if (socket.state()!=QLocalSocket::ConnectedState) {
                socket.abort();socket.connectToServer(name);socket.waitForConnected(40);
            }
            if (socket.state()==QLocalSocket::ConnectedState) {
                socket.waitForReadyRead(40);
                if (socket.canReadLine()) {
                    const auto report=QJsonDocument::fromJson(socket.readLine()).object();
                    for (const auto& id:report["windows"].toArray())
                        windows.append(quintptr(id.toString().toULongLong()));
                    if(windows.size()!=3) qWarning()<<"fixture malformed response"<<report;
                    return windows.size()==3;
                }
            }
            if (process.state()==QProcess::NotRunning) { qWarning()<<"fixture exit"<<process.exitCode()<<process.readAllStandardError(); return false; }
        }
        qWarning()<<"fixture handshake timeout"<<socket.errorString()<<process.readAllStandardError();
        return false;
    }
    bool pause() {
        socket.write((QByteArray("pause")+char(10)));socket.flush();
        QElapsedTimer timeout;timeout.start();
        while (timeout.elapsed()<1500) {
            if (!socket.canReadLine()) socket.waitForReadyRead(60);
            if (socket.canReadLine() && socket.readLine().trimmed()=="paused") return true;
        }
        return false;
    }
    void stop() {
        if (process.state()==QProcess::NotRunning) return;
        socket.write((QByteArray("quit")+char(10)));socket.flush();
        if (!process.waitForFinished(1600)) { process.kill(); process.waitForFinished(1000); }
        socket.abort();
    }
    QProcess process;
    QLocalSocket socket;
    QVector<quintptr> windows;
};
