#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QJsonArray>
#include <QStringList>
#include <QVector>
#include <array>
#include <cmath>
#include <limits>

// Project custom frame, not Modbus TCP or the vendor SDK wire protocol.
// Word: 蜂窝填充以太网通信协议2.docx. All offsets below are payload offsets.
namespace EthernetProtocol {
using Point = std::array<double, 3>;
inline quint16 crc16(const QByteArray &bytes) {
    quint16 crc = 0xffff;
    for (unsigned char byte : bytes) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) crc = (crc & 1) ? (crc >> 1) ^ 0xa001 : crc >> 1;
    }
    return crc;
}
inline void u16(QByteArray &out, quint16 value) {
    out.append(char(value & 0xff)); out.append(char((value >> 8) & 0xff));
}
inline void u32(QByteArray &out, quint32 value) {
    for (int i = 0; i < 4; ++i) out.append(char((value >> (8 * i)) & 0xff));
}
inline bool fixedSigned(double mm, qint32 *value = nullptr) {
    if (!std::isfinite(mm)) return false;
    const double scaled = std::round(mm * 1000.0);
    if (!std::isfinite(scaled) || scaled < std::numeric_limits<qint32>::min() ||
        scaled > std::numeric_limits<qint32>::max()) return false;
    if (value) *value = static_cast<qint32>(scaled);
    return true;
}
inline bool fixedPositive(double physical, quint32 *value = nullptr) {
    if (!std::isfinite(physical) || physical <= 0) return false;
    const double scaled = std::round(physical * 1000.0);
    if (!std::isfinite(scaled) || scaled < 1 || scaled > std::numeric_limits<quint32>::max()) return false;
    if (value) *value = static_cast<quint32>(scaled);
    return true;
}
inline bool point(const QJsonObject &row, Point *value) {
    if (row.value("unit").toString() != "mm" || row.value("coordinateFrame").toString() != "model") return false;
    const QStringList keys{"x", "y", "z"}; Point p{};
    for (int i = 0; i < 3; ++i) {
        if (!row.value(keys[i]).isDouble() || !fixedSigned(row.value(keys[i]).toDouble())) return false;
        p[i] = row.value(keys[i]).toDouble();
    }
    *value = p; return true;
}
inline QJsonArray array(const Point &p) { return {p[0], p[1], p[2]}; }
inline QByteArray frame(quint16 id, quint32 seq, const QByteArray &payload, quint8 flags = 0) {
    if (!seq || payload.size() > 1024) return {};
    QByteArray out; out.append(char(0xeb)); out.append(char(0x90));
    out.append(char(1)); out.append(char(flags)); // Test sender requests no ACK; receiver may remain silent.
    u16(out, static_cast<quint16>(payload.size())); u16(out, id); u32(out, seq);
    out.append(payload); u16(out, crc16(out)); return out;
}
inline QByteArray xyzFrame(quint32 seq, const Point &p, double speed, double accel, quint8 flags = 0) {
    qint32 xyz[3]; quint32 velocity, acceleration;
    for (int i = 0; i < 3; ++i) if (!fixedSigned(p[i], &xyz[i])) return {};
    if (!fixedPositive(speed, &velocity) || !fixedPositive(accel, &acceleration)) return {};
    QByteArray payload;
    payload.append(char(3)); // 0x0200 opcode 3: XYZ straight line, test data only.
    payload.append(char(7)); // Select X/Y-group/Z, absolute coordinates, other bits zero.
    u16(payload, 0); // No command-validity watchdog for this non-JOG frame.
    for (auto coordinate : xyz) u32(payload, static_cast<quint32>(coordinate));
    for (int i = 0; i < 3; ++i) u32(payload, 0); // Per-axis velocity unused by opcode 3.
    u32(payload, velocity); u32(payload, acceleration); u32(payload, acceleration);
    return frame(0x0200, seq, payload, flags);
}

// All offsets below refer to the payload, in little endian.
inline quint8 byte(const QByteArray &b, int pos) { return quint8(b.at(pos)); }
inline quint16 get16(const QByteArray &b, int pos) {
    return quint16(byte(b,pos)) | (quint16(byte(b,pos+1)) << 8);
}
inline quint32 get32(const QByteArray &b, int pos) {
    return quint32(byte(b,pos)) | (quint32(byte(b,pos+1)) << 8) |
           (quint32(byte(b,pos+2)) << 16) | (quint32(byte(b,pos+3)) << 24);
}
inline double coordinate(const QByteArray &b, int pos) {
    return double(qint32(get32(b,pos))) / 1000.0;
}
struct Message {
    quint16 id = 0;
    quint32 seq = 0;
    quint8 flags = 0;
    QByteArray payload;
};
class Reader {
public:
    void clear() { buffer.clear(); }
    // TCP chunks may contain partial or multiple frames. Reject malformed frames.
    bool append(const QByteArray &chunk, QVector<Message> *messages, QString *error) {
        buffer += chunk;
        while (buffer.size() >= 12) {
            if (byte(buffer,0)!=0xeb || byte(buffer,1)!=0x90 || byte(buffer,2)!=1 ||
                (byte(buffer,3)&0xfc) || get16(buffer,4)>1024 || !get32(buffer,8)) {
                *error=QStringLiteral("应用帧头、版本、长度或序号无效"); return false;
            }
            const int size=14+get16(buffer,4);
            if (buffer.size()<size) break;
            if (crc16(buffer.left(size-2))!=get16(buffer,size-2)) {
                *error=QStringLiteral("应用帧 CRC 校验失败"); return false;
            }
            Message m; m.flags=byte(buffer,3); m.id=get16(buffer,6); m.seq=get32(buffer,8);
            m.payload=buffer.mid(12,size-14); messages->append(m); buffer.remove(0,size);
        }
        return true;
    }
private:
    QByteArray buffer;
};
inline QByteArray stopFrame(quint32 seq) {
    QByteArray p(40,char(0)); p[1]=char(7);
    return frame(0x0200,seq,p,1);
}
inline QByteArray fillFrame(quint32 seq, bool on, quint16 opening = 500, quint16 frequency = 0) {
    QByteArray p; p.append(char(on?1:0)); u16(p,on?opening:0); u16(p,on?frequency:0);
    return frame(0x0302,seq,p,1);
}
inline QByteArray resultFrame(quint16 type, quint16 originalId, quint32 seq, quint8 code, quint32 ms) {
    QByteArray p; u16(p,originalId); u32(p,seq); p.append(char(code)); p.append(char(0)); u32(p,ms);
    return frame(type,seq,p,2);
}
inline double distance(const Point &a,const Point &b) {
    const double x=a[0]-b[0], y=a[1]-b[1], z=a[2]-b[2];
    return std::sqrt(x*x+y*y+z*z);
}
// Simulation convention: 1000 pulses/mm on each axis, zero offset, positive direction.
inline QByteArray motionState(quint32 seq, const Point &actual, const Point &target, bool moving) {
    QByteArray p; p.append(char(0x1f | (moving?0x20:0))); p.append(char(0x88 | (moving?0:7)));
    u16(p,0);
    for(int i=0;i<4;++i) u32(p,0); // Vendor-specific status words unavailable in simulation.
    for(const auto &xyz : {target,actual}) {
        for(int axis : {0,1,1,2}) { qint32 n=0; fixedSigned(xyz[axis],&n); u32(p,quint32(n)); }
    }
    u32(p,0); u32(p,0);
    return frame(0x0280,seq,p);
}
inline bool decodeMotionState(const Message &m, Point *actual, Point *target, bool *arrived) {
    const auto &p=m.payload;
    if(m.id!=0x0280 || m.flags!=0 || p.size()!=60 || (byte(p,0)&0xdf)!=0x1f ||
       !(byte(p,1)&0x80) || (byte(p,1)&0x70) || get16(p,2)!=0 ||
       std::abs(coordinate(p,52))>0.002) return false;
    for(int i=0;i<3;++i) {
        const int axis=i==2?3:i;
        (*actual)[i]=coordinate(p,36+4*axis);
        (*target)[i]=coordinate(p,20+4*axis);
    }
    if(std::abs(coordinate(p,40)-coordinate(p,44))>0.002) return false;
    *arrived=!(byte(p,0)&0x20) && (byte(p,1)&7)==7;
    return true;
}
}
