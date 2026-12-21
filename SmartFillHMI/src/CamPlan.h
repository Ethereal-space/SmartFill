#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

// Model-space millimetres only. These coordinates are not calibrated machine targets.
struct CamPoint { double x = 0, y = 0, z = 0; };
struct CamMarker { QString id; CamPoint center; double radius = 0; bool small = false; };
struct CamInsert {
    QString id;
    CamPoint center;
    int order = 0;
    bool selected = false;
};
struct CamZone {
    int id = 0;
    QString name, type, primaryId;
    CamPoint entry;
    double diameter = 0;
    QVector<CamInsert> inserts;
};

class CamPlan {
public:
    static bool readFile(const QString &path, CamPlan *out, QString *error);
    static bool parse(const QJsonObject &document, CamPlan *out, QString *error);
    QPointF project(const CamPoint &point) const;
    QRectF displayBounds() const;
    // Each entry preserves XYZ and carries an explicit non-executable coordinate frame.
    QJsonArray orderedCoordinates() const;
    int selectedCount() const;
    int insertCount() const;
    bool isEmpty() const { return zones.isEmpty(); }

    QJsonObject document;
    QString sourcePath, sourceModel, plane, scanMode, schema;
    CamPoint boardCenter, boardSize;
    bool hasWorkHeight = false;
    double workHeight = 0;
    QVector<CamMarker> markers;
    QVector<CamZone> zones; // Array order is retained, never re-optimized.
};
