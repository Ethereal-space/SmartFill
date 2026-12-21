#include "MainWindow.h"
#include "BoardCanvas.h"
#include "FillReport.h"
#include "TcpDataClient.h"
#include "FillSimulationClient.h"
#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkInterface>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

void MainWindow::setupTcpIntegration(){
    m_tcpClient=new TcpDataClient(this);
    m_simClient=new FillSimulationClient(this);
    const auto log=[this](const QString &message){
        addLog(QStringLiteral("TCP：")+message);
        showFeedback(message.section(QStringLiteral("；HEX："),0,0),
            m_simClient->state()=="error" || m_tcpClient->state()=="error");
    };
    connect(m_tcpClient,&TcpDataClient::logMessage,this,log);
    connect(m_simClient,&FillSimulationClient::logMessage,this,log);
    connect(m_tcpClient,&TcpDataClient::changed,this,&MainWindow::refreshTcpState);
    connect(m_simClient,&FillSimulationClient::changed,this,&MainWindow::refreshTcpState);
    connect(m_simClient,&FillSimulationClient::positionReceived,this,[this](const QJsonArray &xyz){
        m_overallCanvas->updateCamNozzle(xyz,m_simClient->active());
    });
    connect(m_simClient,&FillSimulationClient::runStarted,this,[this]{
        m_overallCanvas->resetCamProgress();
        m_overallCanvas->updateCamNozzle(EthernetProtocol::array(m_simClient->actual()),true);
        refreshPreviewFooter();
    });
    connect(m_simClient,&FillSimulationClient::insertFilled,this,[this](const QString &id){
        m_overallCanvas->markCamFilled(id);
        refreshPreviewFooter();
        addLog(QStringLiteral("模拟填胶完成：")+id);
    });
    connect(qApp,&QCoreApplication::aboutToQuit,m_tcpClient,&TcpDataClient::disconnectFromPeer);
    connect(qApp,&QCoreApplication::aboutToQuit,m_simClient,&FillSimulationClient::disconnectFromPeer);
}
bool MainWindow::startCamTask(){
    if(m_camPlan.isEmpty()){
        showFeedback(QStringLiteral("请先在路径窗口点击“选择任务”，导入 CAM V3.0 JSON"),true);return false;
    }
    if(taskInProgress() || m_recognizing || m_capturePending || m_editRoute || m_restoring || m_parseImporting){
        showFeedback(QStringLiteral("请先结束当前任务或图像处理"),true);return false;
    }
    if(m_simMode){
        if(!m_simClient->ready()){
            showFeedback(QStringLiteral("请连接仿真下位机并等待实际位置反馈"),true);return false;
        }
        return m_simClient->start(m_camPlan.orderedCoordinates(),m_tcpSpeed,m_tcpAccel,m_fillOpening);
    }
    if(!m_tcpClient->ready()){
        showFeedback(QStringLiteral("请先连接 TCP 测试工具"),true);return false;
    }
    m_overallCanvas->resetCamProgress();refreshPreviewFooter();
    return m_tcpClient->start(m_camPlan.orderedCoordinates(),m_tcpInterval,m_tcpSpeed,m_tcpAccel);
}
void MainWindow::refreshTcpState(){
    if(!m_tcpEngaged || !m_reportDialog)return;
    if(m_simMode){
        const auto state=m_simClient->state();
        const auto description=m_simClient->stateText();
        m_tcpSummary->setText(description+QStringLiteral(" · 已填 %1/%2").arg(m_simClient->completed()).arg(m_simClient->total()));
        if(m_simClient->connected() && m_simClient->validPosition()){
            const QString taskState=m_simClient->active()?(state=="paused"?"paused":"running"):
                state=="completed"?"completed":state=="stopped"?"stopped":"idle";
            QJsonObject feedback{{"operationMode","auto"},{"feedbackIntervalMs",1000},
                {"task",m_reportDialog->taskId()},{"taskState",taskState},{"actualPositionMm",EthernetProtocol::array(m_simClient->actual())},
                {"completedInserts",m_simClient->completed()},{"totalInserts",m_simClient->total()},
                {"currentInsertId",m_simClient->currentId()}};
            if(m_simClient->total())feedback["targetPositionMm"]=EthernetProtocol::array(m_simClient->target());
            updatePlatformFeedback(DeviceHealth::Normal,feedback);
            const auto actual=m_simClient->actual();
            const auto target=m_simClient->target();
            for(int axis=0;axis<3;++axis){
                const QString prefix=QStringLiteral("XYZ").mid(axis,1)+QStringLiteral("：");
                m_actualPosition[axis]->setText(prefix+QString::number(actual[axis],'f',3)+QStringLiteral(" mm"));
                if(m_simClient->total())m_targetPosition[axis]->setText(prefix+QString::number(target[axis],'f',3)+QStringLiteral(" mm"));
            }
            m_deviceModeLabel->setText(QStringLiteral("运动 / PLC 仿真"));
            m_platformSubtitle->setText(QStringLiteral("仿真平台 · ")+description);
            m_deviceConnectionLabel->setText(QStringLiteral("仿真已连接"));
        }else{
            m_taskState="stopped";
            m_pendingCommand.clear();
            updatePlatformFeedback(DeviceHealth::Disconnected,{});
            if(m_overallCanvas->camNozzleVisible())m_overallCanvas->clearCamNozzle();
            m_deviceConnectionLabel->setText(description);
            m_platformSubtitle->setText(QStringLiteral("仿真平台 · ")+description);
        }
    }else{
        const auto state=m_tcpClient->state();
        const auto description=m_tcpClient->stateText();
        m_tcpSummary->setText(description+QStringLiteral(" · 已发送 %1/%2").arg(m_tcpClient->sentCount()).arg(m_tcpClient->total()));
        m_taskState=m_tcpClient->active()?(state=="paused"?"paused":"running"):
            state=="completed"?"completed":"stopped";
        m_platformWatchdog->stop();m_health=DeviceHealth::Disconnected;
        m_deviceConnectionLabel->setText(description);
        m_deviceModeLabel->setText(QStringLiteral("TCP坐标报文测试"));
        m_lastPlatformFeedbackLabel->setText(QStringLiteral("未接入位置反馈"));
        m_platformSubtitle->setText(QStringLiteral("TCP报文测试 · ")+description);
        m_deviceIndicator->setAccessibleName(QStringLiteral("TCP报文测试"));
        m_deviceIndicator->setToolTip(QStringLiteral("TCP连接状态"));
        m_deviceIndicator->setStyleSheet(QStringLiteral("background-color:%1;border:1px solid #424242;border-radius:9px;")
           .arg(m_tcpClient->connected()?"#2196f3":"#ffca28"));
        m_completedInsertsLabel->setText(QStringLiteral("未确认填胶"));
        m_insertProgressLabel->setText(QStringLiteral("已发送 %1/%2").arg(m_tcpClient->sentCount()).arg(m_tcpClient->total()));
        m_currentInsertLabel->setText(m_tcpClient->snapshot().value("lastInsertId").toString(QStringLiteral("未发送")));
        const auto target=m_tcpClient->snapshot().value("lastSentTargetMm").toArray();
        for(int axis=0;axis<3;++axis){
            const auto prefix=QStringLiteral("XYZ").mid(axis,1)+QStringLiteral("：");
            m_actualPosition[axis]->setText(prefix+QStringLiteral("未接入反馈"));
            m_targetPosition[axis]->setText(prefix+(target.size()==3?QString::number(target[axis].toDouble(),'f',3)+QStringLiteral(" mm"):QStringLiteral("未发送")));
        }
    }
    syncTaskButtons();
}
void MainWindow::showTcpIntegration(){
    if(!m_tcpDialog){
        m_tcpDialog=new QDialog(this);m_tcpDialog->setWindowTitle(QStringLiteral("TCP 测试连接与仿真联调"));
        m_tcpDialog->setObjectName("tcpDataDialog");m_tcpDialog->resize(820,660);
        auto *layout=new QVBoxLayout(m_tcpDialog);
        auto *hint=new QLabel(QStringLiteral("通用工具：定时发送模型 XYZ，接收原始 HEX。\n下位机仿真：收到实际位置与到位事件后发送 0x0302，确认填胶及关阀后更新埋件颜色。"));
        hint->setWordWrap(true);layout->addWidget(hint);
        auto *form=new QFormLayout;
        auto *mode=new QComboBox;mode->setObjectName("tcpMode");
        mode->addItem(QStringLiteral("运动与填胶仿真（双向）"));mode->addItem(QStringLiteral("TCP&UDP 测试工具（仅发送）"));
        auto *host=new QLineEdit(QStringLiteral("192.168.50.2"));host->setObjectName("tcpHost");
        auto *port=new QSpinBox;port->setRange(1,65535);port->setValue(5000);port->setObjectName("tcpPort");
        auto *interval=new QSpinBox;interval->setRange(50,60000);interval->setValue(m_tcpInterval);
        auto *speed=new QDoubleSpinBox;speed->setRange(0.1,1000);speed->setValue(m_tcpSpeed);speed->setObjectName("tcpSpeed");
        auto *accel=new QDoubleSpinBox;accel->setRange(0.1,100000);accel->setValue(m_tcpAccel);accel->setObjectName("tcpAcceleration");
        auto *opening=new QSpinBox;opening->setRange(1,1000);opening->setValue(m_fillOpening);
        form->addRow(QStringLiteral("联调方式"),mode);form->addRow(QStringLiteral("下位机 / 工具电脑 IPv4"),host);
        form->addRow(QStringLiteral("TCP 端口"),port);form->addRow(QStringLiteral("仅发送间隔 (ms)"),interval);
        form->addRow(QStringLiteral("速度 (mm/s)"),speed);form->addRow(QStringLiteral("加减速度 (mm/s²)"),accel);
        form->addRow(QStringLiteral("模拟阀开度 (0.1%)"),opening);layout->addLayout(form);
        QStringList addresses;
        for(const auto &iface:QNetworkInterface::allInterfaces()){
            if(!(iface.flags()&QNetworkInterface::IsUp))continue;
            for(const auto &entry:iface.addressEntries())if(entry.ip().protocol()==QAbstractSocket::IPv4Protocol)
                addresses<<iface.humanReadableName()+": "+entry.ip().toString();
        }
        auto *local=new QLabel(QStringLiteral("上位机本机 IPv4：")+addresses.join("；"));
        local->setWordWrap(true);layout->addWidget(local);
        auto *networkHint=new QLabel(QStringLiteral("两台电脑：用下位机网卡的真实 IPv4，服务端监听 0.0.0.0，双方配置同一网段并允许指定 TCP 端口入站。同机测试填写 127.0.0.1。"));
        networkHint->setWordWrap(true);layout->addWidget(networkHint);
        auto *status=new QLabel;status->setObjectName("tcpStatus");status->setWordWrap(true);layout->addWidget(status);
        auto *buttons=new QHBoxLayout;
        auto *open=new QPushButton(QStringLiteral("连接"));open->setObjectName("tcpConnectButton");
        auto *close=new QPushButton(QStringLiteral("断开连接"));auto *loop=new QPushButton(QStringLiteral("同机地址"));
        buttons->addWidget(open);buttons->addWidget(close);buttons->addWidget(loop);layout->addLayout(buttons);
        auto *raw=new QPlainTextEdit;raw->setReadOnly(true);raw->setMaximumBlockCount(500);
        raw->setObjectName("tcpHexLog");layout->addWidget(raw,1);
        auto *showFeedbackFrames=new QCheckBox(QStringLiteral("显示周期位置反馈 HEX"));showFeedbackFrames->setChecked(false);
        auto *clear=new QPushButton(QStringLiteral("清空报文显示"));
        auto *logTools=new QHBoxLayout;logTools->addWidget(showFeedbackFrames);logTools->addStretch();logTools->addWidget(clear);layout->addLayout(logTools);
        connect(clear,&QPushButton::clicked,raw,&QPlainTextEdit::clear);
        const auto display=[raw,showFeedbackFrames](bool tx,const QByteArray &bytes){
            if(!tx && !showFeedbackFrames->isChecked() && bytes.size()==74 &&
               EthernetProtocol::byte(bytes,0)==0xeb && EthernetProtocol::get16(bytes,6)==0x0280)return;
            raw->appendPlainText((tx?QStringLiteral("发送 "):QStringLiteral("接收 "))+QString::number(bytes.size())+
                QStringLiteral(" Byte：")+QString::fromLatin1(bytes.toHex(' ').toUpper()));
        };
        connect(m_tcpClient,&TcpDataClient::rawData,m_tcpDialog,display);
        connect(m_simClient,&FillSimulationClient::rawData,m_tcpDialog,display);
        connect(mode,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this](int index){m_simMode=index==0;refreshTcpState();});
        connect(interval,QOverload<int>::of(&QSpinBox::valueChanged),this,[this](int v){m_tcpInterval=v;});
        connect(speed,QOverload<double>::of(&QDoubleSpinBox::valueChanged),this,[this](double v){m_tcpSpeed=v;});
        connect(accel,QOverload<double>::of(&QDoubleSpinBox::valueChanged),this,[this](double v){m_tcpAccel=v;});
        connect(opening,QOverload<int>::of(&QSpinBox::valueChanged),this,[this](int v){m_fillOpening=quint16(v);});
        connect(loop,&QPushButton::clicked,m_tcpDialog,[host]{host->setText("127.0.0.1");});
        connect(open,&QPushButton::clicked,this,[this,host,port]{
            if(taskInProgress() || (m_health==DeviceHealth::Normal && !m_tcpEngaged)){showFeedback(QStringLiteral("请先停止当前任务并断开其他设备控制接口"),true);return;}
            QHostAddress ip;
            if(!ip.setAddress(host->text().trimmed()) || ip.protocol()!=QAbstractSocket::IPv4Protocol || ip==QHostAddress::AnyIPv4){
                showFeedback(QStringLiteral("请输入下位机实际 IPv4 地址"),true);return;
            }
            m_tcpEngaged=true;
            if(m_simMode)m_simClient->connectTo(ip.toString(),quint16(port->value()));
            else m_tcpClient->connectTo(ip.toString(),quint16(port->value()));
        });
        connect(close,&QPushButton::clicked,this,[this]{
            if(m_simMode)m_simClient->disconnectFromPeer();else m_tcpClient->disconnectFromPeer();
        });
        const auto update=[this,mode,host,port,interval,speed,accel,opening,status,open,close,loop]{
            const auto state=m_simMode?m_simClient->state():m_tcpClient->state();
            const auto connected=m_simMode?m_simClient->connected():m_tcpClient->connected();
            const auto active=m_simMode?m_simClient->active():m_tcpClient->active();
            const auto busy=connected || active || state=="connecting" || state=="waiting";
            mode->setEnabled(!busy);host->setEnabled(!busy);port->setEnabled(!busy);loop->setEnabled(!busy);
            interval->setEnabled(!m_simMode && !active);opening->setEnabled(m_simMode && !active);
            speed->setEnabled(!active);accel->setEnabled(!active);
            open->setEnabled(!busy);close->setEnabled(busy);
            const auto reason=m_simMode?m_simClient->error():m_tcpClient->error();
            status->setText((m_simMode?m_simClient->stateText():m_tcpClient->stateText())+
                (state=="error" && !reason.isEmpty()?QStringLiteral("\n原因：")+reason:QString()));
        };
        connect(m_tcpClient,&TcpDataClient::changed,m_tcpDialog,update);
        connect(m_simClient,&FillSimulationClient::changed,m_tcpDialog,update);
        connect(mode,QOverload<int>::of(&QComboBox::currentIndexChanged),m_tcpDialog,[update](int){update();});
        update();
    }
    m_tcpDialog->show();m_tcpDialog->raise();m_tcpDialog->activateWindow();
}
