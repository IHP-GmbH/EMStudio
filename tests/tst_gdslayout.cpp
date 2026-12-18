/************************************************************************
 *  EMStudio – GUI tool for setting up, running and analysing
 *  electromagnetic simulations with IHP PDKs.
 *
 *  Copyright (C) 2023–2026 IHP Authors
 ************************************************************************/

#include "tst_gdslayout.h"

#include <QtTest/QtTest>
#include <QFile>
#include <QTemporaryDir>
#include <cmath>

#include "gdslayout.h"
#include "test_utils.h"

void GdsLayoutTest::flattenTopCell_goldenGds_returnsPolygons()
{
    const QString gds = QFINDTESTDATA("golden/line_simple_viaport.gds");
    QVERIFY2(!gds.isEmpty(), "golden/line_simple_viaport.gds missing");

    QVector<GdsFlatPolygon> polys;
    QString err;
    QVERIFY2(GdsLayout::flattenTopCell(gds, QStringLiteral("t1"), &polys, &err),
             qPrintable(err));
    QVERIFY(polys.size() >= 1);
    for (const GdsFlatPolygon &p : polys) {
        QVERIFY(p.layer >= 0);
        QVERIFY(p.pointsUm.size() >= 3);
    }

    // Second call with null error pointer and reuse of out vector.
    QVERIFY(GdsLayout::flattenTopCell(gds, QStringLiteral("t1"), &polys, nullptr));
}

void GdsLayoutTest::flattenTopCell_missingFileOrCell_fails()
{
    QVector<GdsFlatPolygon> polys;
    QString err;
    QVERIFY(!GdsLayout::flattenTopCell(QStringLiteral("C:/no/such/file.gds"),
                                       QStringLiteral("t1"), &polys, &err));
    QVERIFY(!err.isEmpty());

    const QString gds = QFINDTESTDATA("golden/line_simple_viaport.gds");
    QVERIFY(!gds.isEmpty());
    err.clear();
    QVERIFY(!GdsLayout::flattenTopCell(gds, QStringLiteral("MISSING_CELL"), &polys, &err));
    QVERIFY(!err.isEmpty());

    // null out vector is a soft failure / no crash
    QVERIFY(!GdsLayout::flattenTopCell(gds, QStringLiteral("t1"), nullptr, &err));
}

namespace {

QRectF boundsOf(const GdsFlatPolygon &p) { return p.pointsUm.boundingRect(); }

} // namespace

/*!*******************************************************************************************************************
 * \brief STRANS reflection is about the X axis (applied before the rotation), AREF corner points are
 *        the origin plus cols / rows pitches, and a TEXT's MAG does not leak into the next reference.
 *        (KLayout shows these layouts the same way.)
 **********************************************************************************************************************/
void GdsLayoutTest::flattenTopCell_mirrorArraysAndTextMag_matchGdsSpec()
{
    // CHILD: one rectangle x 1..4, y 2..3 µm (1 nm database unit, the reader's default).
    const QVector<QPoint> rect = {QPoint(1000, 2000), QPoint(4000, 2000), QPoint(4000, 3000),
                                  QPoint(1000, 3000), QPoint(1000, 2000)};
    QByteArray g;
    g += GdsTestWriter::record(0x00, 0x02, GdsTestWriter::int16(600));                         // HEADER
    g += GdsTestWriter::record(0x01, 0x02, QByteArray(24, '\0'));                  // BGNLIB
    g += GdsTestWriter::record(0x02, 0x06, "LIB");                                 // LIBNAME
    g += GdsTestWriter::record(0x05, 0x02, QByteArray(24, '\0'));                  // BGNSTR
    g += GdsTestWriter::record(0x06, 0x06, "CHILD");                               // STRNAME
    g += GdsTestWriter::record(0x08, 0x00) + GdsTestWriter::record(0x0D, 0x02, GdsTestWriter::int16(1)) + GdsTestWriter::record(0x0E, 0x02, GdsTestWriter::int16(0))
         + GdsTestWriter::xy(rect) + GdsTestWriter::record(0x11, 0x00);                        // BOUNDARY … ENDEL
    g += GdsTestWriter::record(0x07, 0x00);                                        // ENDSTR

    g += GdsTestWriter::record(0x05, 0x02, QByteArray(24, '\0'));
    g += GdsTestWriter::record(0x06, 0x06, "TOP");
    // TEXT with MAG 5 (text size), then a plain SREF at x = 100 µm.
    g += GdsTestWriter::record(0x0C, 0x00) + GdsTestWriter::record(0x0D, 0x02, GdsTestWriter::int16(63)) + GdsTestWriter::record(0x16, 0x02, GdsTestWriter::int16(0))
         + GdsTestWriter::record(0x1A, 0x01, GdsTestWriter::int16(0)) + GdsTestWriter::record(0x1B, 0x05, GdsTestWriter::real8(5.0))
         + GdsTestWriter::xy({QPoint(0, 0)}) + GdsTestWriter::record(0x19, 0x06, "label") + GdsTestWriter::record(0x11, 0x00);
    g += GdsTestWriter::record(0x0A, 0x00) + GdsTestWriter::record(0x12, 0x06, "CHILD") + GdsTestWriter::xy({QPoint(100000, 0)})
         + GdsTestWriter::record(0x11, 0x00);
    // Mirrored SREF (m0) at x = 200 µm.
    g += GdsTestWriter::record(0x0A, 0x00) + GdsTestWriter::record(0x12, 0x06, "CHILD") + GdsTestWriter::record(0x1A, 0x01, GdsTestWriter::int16(0x8000))
         + GdsTestWriter::xy({QPoint(200000, 0)}) + GdsTestWriter::record(0x11, 0x00);
    // Mirrored and rotated by 180° (m90) at x = 300 µm.
    g += GdsTestWriter::record(0x0A, 0x00) + GdsTestWriter::record(0x12, 0x06, "CHILD") + GdsTestWriter::record(0x1A, 0x01, GdsTestWriter::int16(0x8000))
         + GdsTestWriter::record(0x1C, 0x05, GdsTestWriter::real8(180.0)) + GdsTestWriter::xy({QPoint(300000, 0)}) + GdsTestWriter::record(0x11, 0x00);
    // AREF 3 columns x 2 rows at (0, 100) µm: pitch 20 µm in x, 10 µm in y.
    g += GdsTestWriter::record(0x0B, 0x00) + GdsTestWriter::record(0x12, 0x06, "CHILD")
         + GdsTestWriter::record(0x13, 0x02, GdsTestWriter::int16(3) + GdsTestWriter::int16(2))
         + GdsTestWriter::xy({QPoint(0, 100000), QPoint(60000, 100000), QPoint(0, 120000)}) + GdsTestWriter::record(0x11, 0x00);
    g += GdsTestWriter::record(0x07, 0x00);
    g += GdsTestWriter::record(0x04, 0x00);                                        // ENDLIB

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("spec.gds"));
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(g);
    f.close();

    QVector<GdsFlatPolygon> polys;
    QString err;
    QVERIFY2(GdsLayout::flattenTopCell(path, QStringLiteral("TOP"), &polys, &err), qPrintable(err));
    QCOMPARE(polys.size(), 3 + 6);

    QVector<QRectF> got;
    for (const GdsFlatPolygon &p : polys)
        got << boundsOf(p);
    auto has = [&got](qreal x0, qreal y0, qreal x1, qreal y1) {
        for (const QRectF &r : got)
            if (std::abs(r.left() - x0) < 1e-6 && std::abs(r.top() - y0) < 1e-6
                && std::abs(r.right() - x1) < 1e-6 && std::abs(r.bottom() - y1) < 1e-6)
                return true;
        return false;
    };
    QVERIFY2(has(101, 2, 104, 3), "SREF after a magnified TEXT keeps magnification 1");
    QVERIFY2(has(201, -3, 204, -2), "m0: reflection about the X axis negates y");
    QVERIFY2(has(296, 2, 299, 3), "m90: reflect, then rotate by 180 degrees");
    for (int row = 0; row < 2; ++row)
        for (int col = 0; col < 3; ++col)
            QVERIFY2(has(1 + 20 * col, 102 + 10 * row, 4 + 20 * col, 103 + 10 * row),
                     qPrintable(QStringLiteral("AREF element col %1 row %2").arg(col).arg(row)));
}

/*!*******************************************************************************************************************
 * \brief Wide multi-segment PATH (IHP Metal5-style guard ring) strokes as per-segment
 *        rectangles — not one sheared outline polygon.
 **********************************************************************************************************************/
void GdsLayoutTest::flattenTopCell_widePath_strokesAxisAlignedSegments()
{
    // 10 µm-wide U-path: (0,0)→(100,0)→(100,50)→(0,50) µm, WIDTH=10000 DBU (10 µm).
    const QVector<QPoint> centerline = {QPoint(0, 0), QPoint(100000, 0), QPoint(100000, 50000),
                                        QPoint(0, 50000)};
    QByteArray g;
    g += GdsTestWriter::record(0x00, 0x02, GdsTestWriter::int16(600));
    g += GdsTestWriter::record(0x01, 0x02, QByteArray(24, '\0'));
    g += GdsTestWriter::record(0x02, 0x06, "LIB");
    g += GdsTestWriter::record(0x03, 0x05, GdsTestWriter::real8(1e-3) + GdsTestWriter::real8(1e-9));
    g += GdsTestWriter::record(0x05, 0x02, QByteArray(24, '\0'));
    g += GdsTestWriter::record(0x06, 0x06, "TOP");
    g += GdsTestWriter::record(0x09, 0x00); // PATH
    g += GdsTestWriter::record(0x0D, 0x02, GdsTestWriter::int16(67));
    g += GdsTestWriter::record(0x0E, 0x02, GdsTestWriter::int16(0));
    g += GdsTestWriter::record(0x0F, 0x03, GdsTestWriter::int32(10000)); // WIDTH
    g += GdsTestWriter::xy(centerline);
    g += GdsTestWriter::record(0x11, 0x00);
    g += GdsTestWriter::record(0x07, 0x00);
    g += GdsTestWriter::record(0x04, 0x00);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("wide_path.gds"));
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(g);
    f.close();

    QVector<GdsFlatPolygon> polys;
    QString err;
    QVERIFY2(GdsLayout::flattenTopCell(path, QStringLiteral("TOP"), &polys, &err), qPrintable(err));
    QCOMPARE(polys.size(), 5); // three segments and two outer corners

    int segments = 0;
    for (const GdsFlatPolygon &p : polys) {
        QCOMPARE(p.layer, 67);
        QCOMPARE(p.pointsUm.size(), 4);
        // Every edge must be axis-aligned (no shear from the old outline walk).
        for (int i = 0; i < p.pointsUm.size(); ++i) {
            const QPointF a = p.pointsUm.at(i);
            const QPointF b = p.pointsUm.at((i + 1) % p.pointsUm.size());
            QVERIFY2(qFuzzyCompare(a.x(), b.x()) || qFuzzyCompare(a.y(), b.y()),
                     "PATH stroke edge must be manhattan");
        }
        const QRectF bb = p.pointsUm.boundingRect();
        if (std::abs(bb.width() - 10.0) < 1e-6 || std::abs(bb.height() - 10.0) < 1e-6)
            ++segments;
    }
    QCOMPARE(segments, 3);
}

namespace {

QByteArray pathLibrary(const QVector<QPoint> &center, int width, int pathType, int bgnExt, int endExt)
{
    QByteArray g;
    g += GdsTestWriter::record(0x00, 0x02, GdsTestWriter::int16(600));
    g += GdsTestWriter::record(0x01, 0x02, QByteArray(24, '\0'));
    g += GdsTestWriter::record(0x02, 0x06, "LIB");
    g += GdsTestWriter::record(0x03, 0x05, GdsTestWriter::real8(1e-3) + GdsTestWriter::real8(1e-9));
    g += GdsTestWriter::record(0x05, 0x02, QByteArray(24, '\0'));
    g += GdsTestWriter::record(0x06, 0x06, "TOP");
    g += GdsTestWriter::record(0x09, 0x00);
    g += GdsTestWriter::record(0x0D, 0x02, GdsTestWriter::int16(134));
    g += GdsTestWriter::record(0x0E, 0x02, GdsTestWriter::int16(0));
    g += GdsTestWriter::record(0x0F, 0x03, GdsTestWriter::int32(width));
    if (pathType != 0)
        g += GdsTestWriter::record(0x21, 0x02, GdsTestWriter::int16(pathType));
    if (pathType == 4) {
        g += GdsTestWriter::record(0x30, 0x03, GdsTestWriter::int32(bgnExt));
        g += GdsTestWriter::record(0x31, 0x03, GdsTestWriter::int32(endExt));
    }
    g += GdsTestWriter::xy(center);
    g += GdsTestWriter::record(0x11, 0x00);
    g += GdsTestWriter::record(0x07, 0x00);
    g += GdsTestWriter::record(0x04, 0x00);
    return g;
}

bool covered(const QVector<GdsFlatPolygon> &polys, const QPointF &p)
{
    for (const GdsFlatPolygon &poly : polys) {
        if (poly.pointsUm.containsPoint(p, Qt::OddEvenFill) || poly.pointsUm.containsPoint(p, Qt::WindingFill))
            return true;
        // A point exactly on an edge is part of the metal.
        for (int i = 0; i < poly.pointsUm.size(); ++i) {
            const QPointF a = poly.pointsUm.at(i);
            const QPointF b = poly.pointsUm.at((i + 1) % poly.pointsUm.size());
            const QPointF d = b - a;
            const double len2 = d.x() * d.x() + d.y() * d.y();
            if (len2 < 1e-18)
                continue;
            const double t = ((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / len2;
            if (t < -1e-9 || t > 1.0 + 1e-9)
                continue;
            const QPointF q = a + t * d;
            if (std::hypot(p.x() - q.x(), p.y() - q.y()) < 1e-6)
                return true;
        }
    }
    return false;
}

} // namespace

/*!*******************************************************************************************************************
 * \brief PATH bends keep the outer corner, and path types 1, 2 and 4 keep the end metal (EMStudio #60).
 **********************************************************************************************************************/
void GdsLayoutTest::flattenTopCell_pathBendsAndEnds_keepMetal()
{
    const QVector<QPoint> bend = {QPoint(0, 0), QPoint(60000, 0), QPoint(60000, 50000)};
    auto load = [](const QByteArray &g, QVector<GdsFlatPolygon> *polys) {
        QTemporaryDir dir;
        if (!dir.isValid())
            return false;
        const QString path = dir.filePath(QStringLiteral("path.gds"));
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly) || f.write(g) != g.size())
            return false;
        f.close();
        QString err;
        return GdsLayout::flattenTopCell(path, QStringLiteral("TOP"), polys, &err);
    };

    QVector<GdsFlatPolygon> flat;
    QVERIFY(load(pathLibrary(bend, 8000, 0, 0, 0), &flat));
    QVERIFY2(covered(flat, QPointF(63, -3)), "90 degree bend lost the outer corner");
    QVERIFY2(covered(flat, QPointF(30, 0)), "straight part of the path is missing");
    QVERIFY2(!covered(flat, QPointF(-2, 0)), "flat path end grew past the centre-line end");

    QVERIFY(load(pathLibrary(bend, 8000, 2, 0, 0), &flat));
    QVERIFY2(covered(flat, QPointF(-3, 0)), "path type 2 did not extend the start by half the width");
    QVERIFY2(covered(flat, QPointF(60, 53)), "path type 2 did not extend the end by half the width");
    QVERIFY2(covered(flat, QPointF(63, -3)), "path type 2 lost the outer corner");

    QVERIFY(load(pathLibrary(bend, 8000, 4, 5000, 5000), &flat));
    QVERIFY2(covered(flat, QPointF(-4, 0)), "path type 4 did not apply BGNEXTN");
    QVERIFY2(covered(flat, QPointF(60, 54)), "path type 4 did not apply ENDEXTN");

    QVERIFY(load(pathLibrary(bend, 8000, 1, 0, 0), &flat));
    QVERIFY2(covered(flat, QPointF(-3, 0)), "path type 1 did not add a round start cap");
    QVERIFY2(covered(flat, QPointF(60, 53)), "path type 1 did not add a round end cap");
}
