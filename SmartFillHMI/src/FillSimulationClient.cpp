#include "FillSimulationClient.h"
#include <QMap>
#include <QDateTime>
#include <QNetworkProxy>
using namespace EthernetProtocol;

FillSimulationClient::FillSimulationClient(QObject *parent):QObject(parent) {
    m_uptime.start();
    for(auto *timer:{&m_connectTimer,&m_feedbackTimer,&m_actionTimer}) timer->setSingleShot(true);
    connect(&m_connectTimer,&QTimer::timeout,this,[this]{fail(QStringLiteral("连接或仿真就绪反馈超时"));});
    connect(&m_feedbackTimer,&QTimer::timeout,this,[this]{fail(QStringLiteral("仿真实际位置反馈超时，任务中止"));});
    connect(&m_actionTimer,&QTimer::timeout,this,[this]{fail(QStringLiteral("动作确认超时，任务结果未知"));});
    connect(&m_socket,&QTcpSocket::connected,this,[this]{
        m_socket.setSocketOption(QAbstractSocket::KeepAliveOption,1);
        setState("waiting"); m_heartbeat.start(1000);
    });
    connect(&m_socket,&QTcpSocket::readyRead,this,&FillSimulationClient::receive);
    connect(&m_socket,&QTcpSocket::disconnected,this,[this]{
        if(!m_failing && m_state!="disconnected") fail(QStringLiteral("仿真连接已断开，已中止任务"));
    });
#if QT_VERSION >= QT_VERSION_CHECK(5,15,0)
    connect(&m_socket,&QTcpSocket::errorOccurred,this,[this](QAbstractSocket::SocketError){
#else
    connect(&m_socket,QOverload<QAbstractSocket::SocketError>::of(&QAbstractSocket::error),this,[this](QAbstractSocket::SocketError){
#endif
        if(!m_failing && m_state!="disconnected") fail(m_socket.errorString());
    });
    connect(&m_heartbeat,&QTimer::timeout,this,[this]{
        if(!connected()) return;
        QByteArray p; p.append(char(1)); p.append(char(active()?2:1)); u32(p,quint32(m_uptime.elapsed())); u16(p,0);
        m_socket.write(frame(0x0100,m_nextSeq++,p));
    });
}
FillSimulationClient::~FillSimulationClient(){m_socket.disconnect(this);m_socket.abort();}
bool FillSimulationClient::active() const {
    return m_state=="moving" || m_state=="filling" || m_state=="closing" ||
           m_state=="paused" || m_state=="stopping";
}
QString FillSimulationClient::stateText() const {
    static const QMap<QString,QString> names{
        {"disconnected",QStringLiteral("未连接")},{"connecting",QStringLiteral("正在连接")},
        {"waiting",QStringLiteral("TCP已连接，等待仿真位置反馈")},{"ready",QStringLiteral("仿真就绪")},
        {"moving",QStringLiteral("喷嘴运动中")},{"filling",QStringLiteral("填胶中")},
        {"closing",QStringLiteral("关闭送料阀")},{"paused",QStringLiteral("已暂停")},
        {"stopping",QStringLiteral("正在停止")},{"stopped",QStringLiteral("已停止")},
        {"completed",QStringLiteral("全部埋件填胶完成")},{"error",QStringLiteral("通信或动作异常")}};
    return m_pauseRequested && active() && m_state!="paused"?
        names.value(m_state)+QStringLiteral("（当前点完成后暂停）"):names.value(m_state,m_state);
}
void FillSimulationClient::setState(const QString &state){m_state=state;emit changed();}
void FillSimulationClient::connectTo(const QString &host,quint16 port){
    if(active()) return;
    disconnectFromPeer(); resetTask(); m_reader.clear();m_error.clear();
    setState("connecting");m_connectTimer.start(5000);
    m_socket.setProxy(QNetworkProxy::NoProxy);
    m_socket.connectToHost(host.trimmed(),port);
}
void FillSimulationClient::disconnectFromPeer(){
    m_connectTimer.stop();m_feedbackTimer.stop();m_actionTimer.stop();m_heartbeat.stop();
    m_waitSeq=0;m_valid=false;m_pauseRequested=false;m_stopRequested=false;m_reader.clear();
    m_failing=true;m_socket.abort();m_failing=false;setState("disconnected");
}
void FillSimulationClient::resetTask(){
    if(active()) return;
    m_points.clear();m_ids.clear();m_index=0;
    if(ready()) setState("ready"); else emit changed();
}
void FillSimulationClient::fail(const QString &reason){
    if(m_failing) return;
    m_failing=true;m_error=reason;
    m_connectTimer.stop();m_feedbackTimer.stop();m_actionTimer.stop();m_heartbeat.stop();
    m_waitSeq=0;m_valid=false;m_pauseRequested=false;m_stopRequested=false;m_reader.clear();
    m_socket.abort();setState("error");emit logMessage(reason);m_failing=false;
}
bool FillSimulationClient::start(const QJsonArray &rows,double speed,double accel,quint16 opening){
    if(!ready() || rows.isEmpty() || rows.size()>5000 || !fixedPositive(speed) ||
       !fixedPositive(accel) || opening>1000 || !opening){
        emit logMessage(QStringLiteral("请先连接仿真下位机并确认参数及规划"));return false;
    }
    QVector<Point> points;QVector<QString> ids;
    for(const auto &value:rows){
        Point p{};
        const auto row=value.toObject();
        if(!point(row,&p) || row.value("insertId").toString().isEmpty()){
            emit logMessage(QStringLiteral("模型坐标或埋件编号无效"));return false;
        }
        points.append(p);ids.append(row.value("insertId").toString());
    }
    m_points=points;m_ids=ids;m_index=0;m_speed=speed;m_accel=accel;m_opening=opening;
    m_pauseRequested=false;m_stopRequested=false;
    emit runStarted();
    sendMove();
    return m_state!="error";
}
void FillSimulationClient::sendCommand(quint16 id,const QByteArray &bytes,int timeout){
    if(!connected() || bytes.isEmpty()){fail(QStringLiteral("发送失败"));return;}
    m_waitId=id;m_waitSeq=get32(bytes,8);m_ack=false;
    m_actionTimer.start(timeout);
    if(m_socket.write(bytes)!=bytes.size()){fail(QStringLiteral("报文写入失败"));return;}
    emit rawData(true,bytes);
    emit logMessage(QStringLiteral("发送 ID 0x%1，seq %2").arg(id,4,16,QChar('0')).arg(m_waitSeq));
}
void FillSimulationClient::sendMove(){
    m_newMotionFeedback=false;
    const double seconds=distance(m_actual,m_points[m_index])/m_speed+2*m_speed/m_accel;
    const int timeout=int(qBound(10000.0,seconds*1000+10000,3600000.0));
    setState("moving");sendCommand(0x0200,xyzFrame(m_nextSeq++,m_points[m_index],m_speed,m_accel,1),timeout);
}
void FillSimulationClient::sendFill(bool on){
    setState(m_stopRequested?"stopping":(on?"filling":"closing"));
    sendCommand(0x0302,fillFrame(m_nextSeq++,on,m_opening),15000);
}
void FillSimulationClient::sendStop(){
    setState("stopping");sendCommand(0x0200,stopFrame(m_nextSeq++),10000);
}
void FillSimulationClient::pause(){
    if(!active() || m_state=="paused" || m_stopRequested) return;
    m_pauseRequested=true;emit changed();
}
void FillSimulationClient::resume(){
    if(m_state!="paused" || !connected() || !m_valid || !m_arrived) return;
    m_pauseRequested=false;sendMove();
}
void FillSimulationClient::stop(){
    if(!active() || m_stopRequested) return;
    m_stopRequested=true;m_pauseRequested=false;
    if(m_state=="filling" || m_state=="closing") sendFill(false);
    else sendStop();
}
void FillSimulationClient::receive(){
    const auto bytes=m_socket.readAll();
    emit rawData(false,bytes);
    QVector<Message> messages;QString error;
    if(!m_reader.append(bytes,&messages,&error)){fail(error);return;}
    for(const auto &m:messages){if(m_state=="error" || m_state=="disconnected")break;accept(m);}
}
void FillSimulationClient::accept(const Message &m){
    if(m.id==0x0280){
        if(!decodeMotionState(m,&m_actual,&m_reportedTarget,&m_arrived)){
            fail(QStringLiteral("仿真位置反馈无效或存在故障"));return;
        }
        m_valid=true;m_newMotionFeedback=true;
        m_feedbackTimer.start(2000);
        if(m_state=="waiting" && m_arrived){m_connectTimer.stop();setState("ready");}
        emit positionReceived(array(m_actual));emit changed();return;
    }
    if(m.id!=0x0001 && m.id!=0x0002) return;
    const auto &p=m.payload;
    if(m.flags!=2 || p.size()!=12){fail(QStringLiteral("动作应答格式无效"));return;}
    if(!m_waitSeq || m.seq!=m_waitSeq || get32(p,2)!=m_waitSeq || get16(p,0)!=m_waitId) return;
    if(byte(p,6)!=0){fail(QStringLiteral("动作被拒绝或未成功，ID 0x%1，结果 %2").arg(m_waitId,4,16,QChar('0')).arg(byte(p,6)));return;}
    if(m.id==0x0001){m_ack=true;return;}
    if(!m_ack){fail(QStringLiteral("收到未确认的动作完成事件"));return;}
    m_actionTimer.stop();m_waitSeq=0;
    if(m_state=="moving"){
        if(!m_valid || !m_newMotionFeedback || !m_arrived || distance(m_actual,m_points[m_index])>0.002 ||
           distance(m_reportedTarget,m_points[m_index])>0.002){
            fail(QStringLiteral("运动完成但实际坐标未确认到位"));return;
        }
        sendFill(true);
    } else if(m_state=="filling") {
        sendFill(false);
    } else if(m_state=="closing") {
        emit insertFilled(m_ids[m_index]);++m_index;
        if(m_index==m_points.size()) {m_pauseRequested=false;setState("completed");emit logMessage(QStringLiteral("全部埋件仿真填胶完成"));}
        else if(m_pauseRequested){m_pauseRequested=false;setState("paused");}
        else sendMove();
    } else if(m_state=="stopping"){
        if(m_waitId==0x0302) sendStop();
        else {m_stopRequested=false;setState("stopped");}
    }
}
