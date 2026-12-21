#include "TcpDataClient.h"
#include <QMap>
#include <QNetworkProxy>

TcpDataClient::TcpDataClient(QObject *parent) : QObject(parent) {
    m_pace.setSingleShot(true); m_connectTimeout.setSingleShot(true); m_writeTimeout.setSingleShot(true);
    m_socket.setReadBufferSize(65536);
    connect(&m_pace, &QTimer::timeout, this, &TcpDataClient::sendNext);
    connect(&m_connectTimeout, &QTimer::timeout, this, [this] { fail(QStringLiteral("TCP连接超时，请检查服务端IP、端口和网络")); });
    connect(&m_writeTimeout, &QTimer::timeout, this, [this] { fail(QStringLiteral("本机发送队列超时，发送任务已中止")); });
    connect(&m_socket, &QTcpSocket::connected, this, [this] {
        m_connectTimeout.stop(); m_error.clear(); setState("ready");
        emit logMessage(QStringLiteral("TCP已连接，可直接发送；无需接收端握手或位置反馈"));
    });
    connect(&m_socket, &QTcpSocket::disconnected, this, [this] {
        m_pace.stop(); m_connectTimeout.stop(); m_writeTimeout.stop();
        const bool interrupted = active(); m_pending.clear(); m_remaining = 0;
        if (m_state != "error") {
            if (interrupted) m_error = QStringLiteral("对端已断开，已停止后续发送；重连后需人工启动");
            setState("disconnected");
            emit logMessage(m_error.isEmpty() ? QStringLiteral("TCP已断开") : m_error);
        }
    });
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    connect(&m_socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
#else
    connect(&m_socket, QOverload<QAbstractSocket::SocketError>::of(&QAbstractSocket::error),
            this, [this](QAbstractSocket::SocketError) {
#endif
        if (m_state != "disconnected" && m_state != "error") fail(QStringLiteral("TCP错误：") + m_socket.errorString());
    });
    connect(&m_socket, &QTcpSocket::bytesWritten, this, &TcpDataClient::written);
    connect(&m_socket, &QTcpSocket::readyRead, this, [this] {
        while (m_socket.bytesAvailable()) {
            const auto bytes = m_socket.read(4096);
            emit rawData(false, bytes); // Arbitrary text/HEX from a generic debugger is allowed.
            emit logMessage(QStringLiteral("接收原始字节 %1 Byte：%2").arg(bytes.size()).arg(QString::fromLatin1(bytes.toHex(' ').toUpper())));
        }
    });
}
TcpDataClient::~TcpDataClient() { m_socket.disconnect(this); m_socket.abort(); }
void TcpDataClient::setState(const QString &s) { m_state = s; emit changed(); }
QString TcpDataClient::stateText() const {
    const QMap<QString, QString> texts{{"disconnected", "未连接"}, {"connecting", "正在连接"},
        {"ready", "TCP已连接，可发送"}, {"sending", "正在按间隔发送"}, {"paused", "已暂停发送"},
        {"stopped", "已停止后续发送"}, {"completed", "全部坐标报文已写出"}, {"error", "连接或发送异常"}};
    return texts.value(m_state, m_state);
}
void TcpDataClient::fail(const QString &text) {
    if (m_finishing) return;
    m_finishing = true; m_error = text;
    m_pace.stop(); m_connectTimeout.stop(); m_writeTimeout.stop();
    m_pending.clear(); m_remaining = 0; setState("error"); m_socket.abort();
    emit logMessage(text); m_finishing = false;
}
void TcpDataClient::connectTo(const QString &host, quint16 port) {
    disconnectFromPeer(); m_error.clear(); resetTaskView();
    if (host.trimmed().isEmpty() || port == 0) { fail(QStringLiteral("请填写有效服务端IP和端口")); return; }
    setState("connecting"); m_connectTimeout.start(5000); m_socket.setProxy(QNetworkProxy::NoProxy); m_socket.connectToHost(host.trimmed(), port);
}
void TcpDataClient::disconnectFromPeer() {
    m_pace.stop(); m_connectTimeout.stop(); m_writeTimeout.stop();
    m_pending.clear(); m_remaining = 0; setState("disconnected"); m_socket.abort();
}
void TcpDataClient::resetTaskView() {
    if (active()) return;
    m_points.clear(); m_ids.clear(); m_sent = 0; m_haveTarget = false; m_lastSeq = 0;
    if (connected()) setState("ready"); else emit changed();
}
QJsonObject TcpDataClient::snapshot() const {
    QJsonObject o{{"state", m_state}, {"connected", connected()}, {"sentPoints", m_sent},
        {"totalPoints", m_points.size()}, {"lastSeq", double(m_lastSeq)}, {"messageId", "0x0200"},
        {"intervalMs", m_interval}, {"motionConfirmed", false}, {"error", m_error}};
    if (m_haveTarget) o["lastSentTargetMm"] = EthernetProtocol::array(m_target);
    if (m_sent > 0 && m_sent <= m_ids.size()) o["lastInsertId"] = m_ids[m_sent - 1];
    return o;
}
bool TcpDataClient::start(const QJsonArray &rows, int interval, double speed, double accel) {
    if (!ready() || rows.isEmpty() || rows.size() > 50000 || interval < 50 || interval > 60000 ||
        !EthernetProtocol::fixedPositive(speed) || !EthernetProtocol::fixedPositive(accel)) {
        m_error = QStringLiteral("请先连接TCP服务端；检查点数、间隔(50～60000ms)、速度和加速度");
        emit logMessage(m_error); return false;
    }
    // Validate the whole task before sending even one frame; don't emit a truncated path.
    QVector<EthernetProtocol::Point> points; QVector<QString> ids;
    for (const auto &v : rows) {
        EthernetProtocol::Point p;
        if (!v.isObject() || !EthernetProtocol::point(v.toObject(), &p)) {
            m_error = QStringLiteral("规划坐标无效，或超出int32×0.001mm范围；本次未发送任何点"); emit logMessage(m_error); return false;
        }
        points.append(p); ids.append(v.toObject().value("insertId").toString());
    }
    if (!m_nextSeq || quint64(m_nextSeq) + quint64(points.size()) - 1 > std::numeric_limits<quint32>::max()) {
        m_error = QStringLiteral("请求序号已耗尽，请退出并重启程序"); emit logMessage(m_error); return false;
    }
    m_points = points; m_ids = ids; m_interval = interval; m_speed = speed; m_accel = accel;
    m_sent = 0; m_haveTarget = false; m_lastSeq = 0; m_error.clear(); setState("sending");
    emit logMessage(QStringLiteral("开始报文发送测试：共%1点；间隔%2ms；EB90协议/ID 0x0200；不等待应答或到位")
        .arg(m_points.size()).arg(m_interval));
    m_pace.start(0); return true;
}
void TcpDataClient::sendNext() {
    if (m_state != "sending" || !m_pending.isEmpty()) return;
    if (!connected()) { fail(QStringLiteral("TCP未连接，未发送后续点")); return; }
    if (m_sent >= m_points.size()) return;
    m_pendingSeq = m_nextSeq++;
    m_pending = EthernetProtocol::xyzFrame(m_pendingSeq, m_points[m_sent], m_speed, m_accel);
    if (m_pending.size() != 54 || m_socket.bytesToWrite() != 0) { fail(QStringLiteral("报文编码或发送队列异常")); return; }
    m_remaining = m_pending.size(); m_writeTimeout.start(5000);
    if (m_socket.write(m_pending) != m_pending.size()) fail(QStringLiteral("报文未完整加入发送队列"));
}
void TcpDataClient::written(qint64 count) {
    if (m_pending.isEmpty()) return;
    m_remaining -= count;
    if (m_remaining > 0) return;
    m_writeTimeout.stop(); const auto bytes = m_pending; m_pending.clear();
    m_target = m_points[m_sent]; m_haveTarget = true; m_lastSeq = m_pendingSeq; ++m_sent;
    emit rawData(true, bytes);
    emit logMessage(QStringLiteral("发送 %1/%2：ID=0x0200 seq=%3；X=%4 Y=%5 Z=%6 mm；HEX：%7")
        .arg(m_sent).arg(m_points.size()).arg(m_lastSeq).arg(m_target[0]).arg(m_target[1]).arg(m_target[2])
        .arg(QString::fromLatin1(bytes.toHex(' ').toUpper())));
    emit pointSent(m_sent, m_lastSeq, EthernetProtocol::array(m_target), bytes);
    emit changed();
    // bytesWritten means local transport write, not receiver ACK or equipment movement.
    if (m_sent == m_points.size() && (m_state == "sending" || m_state == "paused")) {
        setState("completed"); emit logMessage(QStringLiteral("全部坐标报文已写出；请在测试工具核对接收，不代表设备到位或填胶完成")); emit finished();
    } else if (m_state == "sending") m_pace.start(m_interval);
}
void TcpDataClient::pause() {
    if (m_state != "sending") return;
    m_pace.stop(); setState("paused"); emit logMessage(QStringLiteral("已暂停后续报文；已提交的字节无法撤回"));
}
void TcpDataClient::resume() {
    if (m_state != "paused" || !connected()) return;
    setState("sending"); if (m_pending.isEmpty()) m_pace.start(0);
}
void TcpDataClient::stop() {
    if (!active()) return;
    m_pace.stop(); setState("stopped");
    emit logMessage(QStringLiteral("已停止后续坐标发送；已发送字节不撤回，本按钮不发送设备停止指令"));
}
