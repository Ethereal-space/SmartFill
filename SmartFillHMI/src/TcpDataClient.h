#pragma once
#include "EthernetProtocol.h"
#include <QObject>
#include <QTcpSocket>
#include <QTimer>
#include <QVector>

// Write-only scheduling: transport connected != equipment ready or motion complete.
// Optional received bytes are logged raw; no handshake, position ACK, or peer heartbeat required.
class TcpDataClient : public QObject {
    Q_OBJECT
public:
    explicit TcpDataClient(QObject *parent = nullptr);
    ~TcpDataClient() override;
    void connectTo(const QString &host, quint16 port);
    void disconnectFromPeer();
    bool start(const QJsonArray &coordinates, int intervalMs, double speedMmS, double accelMmS2);
    void pause();
    void resume();
    void stop(); // Stops scheduling only; it sends no motor-stop command.
    void resetTaskView();
    bool connected() const { return m_socket.state() == QAbstractSocket::ConnectedState; }
    bool active() const { return m_state == "sending" || m_state == "paused" || !m_pending.isEmpty(); }
    bool ready() const { return connected() && !active(); }
    QString state() const { return m_state; }
    QString stateText() const;
    QString error() const { return m_error; }
    int sentCount() const { return m_sent; }
    int total() const { return m_points.size(); }
    QJsonObject snapshot() const;
signals:
    void changed();
    void logMessage(const QString &text);
    void rawData(bool transmit, const QByteArray &bytes);
    void pointSent(int index, quint32 seq, const QJsonArray &target, const QByteArray &frame);
    void finished();
private:
    void sendNext();
    void written(qint64 count);
    void fail(const QString &message);
    void setState(const QString &state);
    QTcpSocket m_socket;
    QTimer m_pace, m_connectTimeout, m_writeTimeout;
    QVector<EthernetProtocol::Point> m_points;
    QVector<QString> m_ids;
    QByteArray m_pending;
    qint64 m_remaining = 0;
    quint32 m_nextSeq = 1, m_pendingSeq = 0, m_lastSeq = 0;
    int m_sent = 0, m_interval = 1000;
    double m_speed = 50, m_accel = 100;
    bool m_haveTarget = false, m_finishing = false;
    EthernetProtocol::Point m_target{};
    QString m_state = "disconnected", m_error;
};
