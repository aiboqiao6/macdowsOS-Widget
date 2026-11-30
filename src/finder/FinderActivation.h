#pragma once
#include <QObject>
#include <QStringList>
#include <QVector>
#include <functional>
class QLocalServer;

// The endpoint accepts requests to open a directory or reveal a file.
class FinderActivation final : public QObject {
public:
    explicit FinderActivation(QObject *parent = nullptr);
    ~FinderActivation() override;
    bool listen();
    struct Request {
        QStringList folders;
        QString revealFile;
        bool isEmpty() const { return folders.isEmpty() && revealFile.isEmpty(); }
    };
    void setHandler(std::function<void(const Request &)> handler);
    bool enqueue(const Request &request);
    static bool send(const Request &request, QString *error);
private:
    void acceptConnections();
    void scheduleDelivery();
    bool m_deliveryScheduled = false;
    QLocalServer *m_server;
    QVector<Request> m_pending;
    std::function<void(const Request &)> m_handler;
};

