#include "CamPlan.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace {
constexpr qint64 maxCamBytes = 2 * 1024 * 1024;
bool number(const QJsonValue &v, double *out) {
    if (!v.isDouble() || !std::isfinite(v.toDouble()) || std::abs(v.toDouble()) > 1e7) return false;
    *out = v.toDouble(); return true;
}
bool point(const QJsonValue &v, CamPoint *out) {
    if (!v.isObject()) return false;
    const auto o = v.toObject();
    return number(o.value("x"), &out->x) && number(o.value("y"), &out->y) && number(o.value("z"), &out->z);
}
bool positiveInt(const QJsonValue &v, int *out) {
    double n = 0;
    if (!number(v, &n) || n < 1 || n > 1000000 || std::floor(n) != n) return false;
    *out = int(n); return true;
}
bool identifier(const QJsonValue &v, QString *out) {
    if (!v.isString() || v.toString().trimmed().isEmpty() || v.toString().size() > 160) return false;
    *out = v.toString().trimmed(); return true;
}
}

bool CamPlan::readFile(const QString &path, CamPlan *out, QString *error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { if (error) *error = QStringLiteral("文件无法读取：") + f.errorString(); return false; }
    if (f.size() > maxCamBytes) { if (error) *error = QStringLiteral("规划 JSON 超过 2 MB，请缩小或分批导出"); return false; }
    const auto bytes = f.read(maxCamBytes + 1);
    if (bytes.size() > maxCamBytes || f.error() != QFile::NoError) {
        if (error) *error = QStringLiteral("规划文件读取失败或超过 2 MB"); return false;
    }
    QJsonParseError e;
    const auto d = QJsonDocument::fromJson(bytes, &e);
    if (e.error != QJsonParseError::NoError || !d.isObject()) {
        if (error) *error = QStringLiteral("不是有效的 JSON 对象：") + e.errorString(); return false;
    }
    CamPlan parsed;
    if (!parse(d.object(), &parsed, error)) return false;
    parsed.sourcePath = QFileInfo(path).absoluteFilePath();
    if (out) *out = parsed;
    return true;
}

bool CamPlan::parse(const QJsonObject &d, CamPlan *out, QString *error) {
    auto fail = [error](const QString &s) { if (error) *error = s; return false; };
    if (QJsonDocument(d).toJson(QJsonDocument::Compact).size() > maxCamBytes)
        return fail(QStringLiteral("规划数据超过 2 MB"));
    CamPlan p;
    if (!identifier(d.value("schema_version"), &p.schema) ||
        !QRegularExpression(QStringLiteral("^3\\.0(?:\\s|$)")).match(p.schema).hasMatch())
        return fail(QStringLiteral("请选择 CAM V3.0 的 semantic JSON；此入口不读取项目、NC、CSV 或旧版语义文件"));
    if (!d.value("metadata").isObject()) return fail(QStringLiteral("缺少 metadata 模型信息"));
    const auto meta = d.value("metadata").toObject();
    if (meta.value("length_unit") != QStringLiteral("mm")) return fail(QStringLiteral("仅接受明确以 mm 为单位的规划文件"));
    if (!identifier(meta.value("source_igs_file"), &p.sourceModel)) return fail(QStringLiteral("缺少模型文件名称"));
    p.plane = meta.value("dominant_panel_plane").toString();
    if (p.plane != "XY" && p.plane != "XZ" && p.plane != "YZ") return fail(QStringLiteral("工作平面必须明确为 XY、XZ 或 YZ"));
    p.scanMode = meta.value("scan_plan_mode").toString();
    if (p.scanMode != "PLAN_A" && p.scanMode != "PLAN_B") return fail(QStringLiteral("扫描方案必须明确为 PLAN_A 或 PLAN_B"));
    if (meta.contains("z_work_height_mm") && !meta.value("z_work_height_mm").isNull()) {
        if (!number(meta.value("z_work_height_mm"), &p.workHeight)) return fail(QStringLiteral("工作高度必须是有效数字"));
        p.hasWorkHeight = true;
    }
    const auto board = d.value("main_panel_bounding_box").toObject();
    const auto dims = board.value("dimensions_mm").toObject();
    if (!point(board.value("center"), &p.boardCenter) || !number(dims.value("dx"), &p.boardSize.x) ||
        !number(dims.value("dy"), &p.boardSize.y) || !number(dims.value("dz"), &p.boardSize.z) ||
        p.boardSize.x < 0 || p.boardSize.y < 0 || p.boardSize.z < 0)
        return fail(QStringLiteral("板材包围盒坐标或尺寸无效"));
    const auto size = p.project(p.boardSize);
    if (size.x() <= 0 || size.y() <= 0) return fail(QStringLiteral("工作平面内的板材尺寸必须大于零"));
    QSet<QString> markerIds;
    for (const QString &key : {QStringLiteral("large_circles"), QStringLiteral("small_circles")}) {
        if (!d.value(key).isArray() || d.value(key).toArray().size() > 2000) return fail(QStringLiteral("圆标记数组缺失或超过 2000 个"));
        for (const auto &value : d.value(key).toArray()) {
            const auto m = value.toObject(); CamMarker marker; double diameter = 0;
            if (!identifier(m.value("marker_id"), &marker.id) || markerIds.contains(marker.id) ||
                !point(m.value("center"), &marker.center) || !number(m.value("diameter"), &diameter) || diameter <= 0)
                return fail(QStringLiteral("圆标记编号重复或几何字段无效"));
            markerIds.insert(marker.id); marker.radius = diameter / 2;
            if (m.contains("radius")) {
                double r = 0;
                if (!number(m.value("radius"), &r) || r <= 0 || std::abs(r * 2 - diameter) > std::max(.02, diameter * .00001))
                    return fail(QStringLiteral("圆的半径与直径不一致：") + marker.id);
            }
            marker.small = key == "small_circles"; p.markers.append(marker);
        }
    }
    if (!d.value("work_zones").isArray() || d.value("work_zones").toArray().isEmpty() || d.value("work_zones").toArray().size() > 1000)
        return fail(QStringLiteral("工作区数组为空、缺失或超过 1000 个"));
    QSet<int> zoneIds; QSet<QString> insertIds; int count = 0;
    for (const auto &value : d.value("work_zones").toArray()) {
        const auto z = value.toObject(); CamZone zone;
        if (!positiveInt(z.value("zone_id"), &zone.id) || zoneIds.contains(zone.id) ||
            !identifier(z.value("zone_name"), &zone.name) || !identifier(z.value("zone_type"), &zone.type) ||
            !point(z.value("entry_center"), &zone.entry)) return fail(QStringLiteral("工作区编号重复或入口坐标无效"));
        zoneIds.insert(zone.id);
        if (z.contains("enclosing_circle_diameter_mm")) {
            if (!number(z.value("enclosing_circle_diameter_mm"), &zone.diameter) || zone.diameter <= 0)
                return fail(QStringLiteral("区域外接圆直径无效"));
        }
        if (!z.value("primary_selected_insert_id").isUndefined() && !z.value("primary_selected_insert_id").isNull() &&
            !identifier(z.value("primary_selected_insert_id"), &zone.primaryId)) return fail(QStringLiteral("首发埋件编号无效"));
        if (!z.value("inserts").isArray() || z.value("inserts").toArray().isEmpty()) return fail(QStringLiteral("区域没有埋件数据"));
        QSet<int> orders; bool foundPrimary = zone.primaryId.isEmpty();
        for (const auto &iv : z.value("inserts").toArray()) {
            if (++count > 5000) return fail(QStringLiteral("埋件总数超过 5000 个，请分批导出"));
            const auto in = iv.toObject(); CamInsert item;
            if (!identifier(in.value("insert_id"), &item.id) || insertIds.contains(item.id) ||
                !point(in.value("center"), &item.center) || !positiveInt(in.value("visit_order_in_zone"), &item.order) ||
                orders.contains(item.order) || !in.value("is_selected").isBool())
                return fail(QStringLiteral("埋件编号/顺序重复，或坐标、选中字段无效（区域 %1）").arg(zone.id));
            insertIds.insert(item.id); orders.insert(item.order); item.selected = in.value("is_selected").toBool();
            if (item.id == zone.primaryId) foundPrimary = true;
            zone.inserts.append(item);
        }
        if (!foundPrimary) return fail(QStringLiteral("首发埋件不在所属区域内"));
        std::sort(zone.inserts.begin(), zone.inserts.end(), [](const CamInsert &a, const CamInsert &b) { return a.order < b.order; });
        p.zones.append(zone);
    }
    if (!p.selectedCount()) return fail(QStringLiteral("没有选中的埋件，无法生成访问坐标表"));
    p.document = d;
    if (out) *out = p;
    if (error) error->clear();
    return true;
}

QPointF CamPlan::project(const CamPoint &v) const {
    if (plane == "XZ") return {v.x, v.z};
    if (plane == "YZ") return {v.y, v.z};
    return {v.x, v.y};
}
QRectF CamPlan::displayBounds() const {
    const auto c = project(boardCenter), s = project(boardSize);
    double left = c.x() - s.x()/2, right = c.x() + s.x()/2;
    double bottom = c.y() - s.y()/2, top = c.y() + s.y()/2;
    auto include = [&](const CamPoint &point, double radius) {
        const auto q = project(point); left = std::min(left, q.x()-radius); right = std::max(right, q.x()+radius);
        bottom = std::min(bottom, q.y()-radius); top = std::max(top, q.y()+radius);
    };
    for (const auto &m : markers) include(m.center,m.radius);
    for (const auto &z : zones) {
        include(z.entry,z.diameter/2);
        for (const auto &i : z.inserts) include(i.center,0);
    }
    return QRectF(left,bottom,right-left,top-bottom);
}
int CamPlan::selectedCount() const { int n=0; for (const auto &z : zones) for (const auto &i : z.inserts) if(i.selected) ++n; return n; }
int CamPlan::insertCount() const { int n=0; for (const auto &z : zones) n+=z.inserts.size(); return n; }
QJsonArray CamPlan::orderedCoordinates() const {
    QJsonArray rows; int seq=0;
    for (const auto &z : zones) for (const auto &i : z.inserts) if(i.selected) {
        QJsonObject row{{"sequence",++seq},{"zoneId",z.id},{"zoneName",z.name},{"insertId",i.id},{"visitOrder",i.order},
                        {"x",i.center.x},{"y",i.center.y},{"z",i.center.z},{"unit","mm"},
                        {"coordinateFrame","model"},{"machineTargetReady",false}};
        if(hasWorkHeight) row.insert("sourceWorkHeightMm",workHeight);
        rows.append(row);
    }
    return rows;
}
