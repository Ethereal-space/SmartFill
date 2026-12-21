#pragma once
#include "EthernetProtocol.h"
#include <QObject>
#include <QTcpSocket>
#include <QTimer>
#include <QElapsedTimer>

class FillSimulationClient : public QObject {
    Q_OBJECT
public:
    explicit FillSimulationClient(QObject *parent=nullptr);
    ~FillSimulationClient() override;
    void connectTo(const QString &host, quint16 port);
    void disconnectFromPeer();
    bool start(const QJsonArray &rows, double speed, double accel, quint16 opening);
    void pause();
    void resume();
    void stop();
    void resetTask();
    bool connected() const { return m_socket.state()==QAbstractSocket::ConnectedState; }
    bool ready() const { return connected() && m_valid && m_arrived && (m_state=="ready" || m_state=="completed" || m_state=="stopped"); }
    bool active() const;
    bool validPosition() const { return m_valid; }
    bool hasTarget() const { return m_index<m_points.size(); }
    EthernetProtocol::Point actual() const { return m_actual; }
    EthernetProtocol::Point target() const { return hasTarget()?m_points[m_index]:m_actual; }
    QString state() const { return m_state; }
    QString error() const {return m_error;}
    QString stateText() const;
    QString currentId() const { return hasTarget()?m_ids[m_index]:m_ids.value(m_index-1); }
    int completed() const { return m_index; }
    int total() const { return m_points.size(); }
signals:
    void changed();
    void rawData(bool transmit,const QByteArray &bytes);
    void logMessage(const QString &text);
    void positionReceived(const QJsonArray &xyz);
    void runStarted();
    void insertFilled(const QString &id);
private:
    void receive();
    void accept(const EthernetProtocol::Message &message);
    void sendCommand(quint16 id,const QByteArray &bytes,int timeout);
    void sendMove();
    void sendFill(bool on);
    void sendStop();
    void fail(const QString &reason);
    void setState(const QString &state);
    QTcpSocket m_socket;
    QTimer m_connectTimer,m_feedbackTimer,m_actionTimer,m_heartbeat;
    QElapsedTimer m_uptime;
    EthernetProtocol::Reader m_reader;
    QVector<EthernetProtocol::Point> m_points;
    QVector<QString> m_ids;
    EthernetProtocol::Point m_actual{},m_reportedTarget{};
    QString m_state="disconnected",m_error;
    quint32 m_nextSeq=1,m_waitSeq=0;
    quint16 m_waitId=0,m_opening=500;
    int m_index=0;
    double m_speed=50,m_accel=100;
    bool m_valid=false,m_arrived=false,m_newMotionFeedback=false,m_ack=false;
    bool m_pauseRequested=false,m_stopRequested=false,m_failing=false;
};
