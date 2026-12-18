/************************************************************************
 *  EMStudio – GUI tool for setting up, running and analysing
 *  electromagnetic simulations with IHP PDKs.
 *
 *  Copyright (C) 2023–2026 IHP Authors
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 ************************************************************************/

#include "gdslayout.h"

#include "cell.h"
#include "cell_content.h"
#include "database.h"
#include "gds_importer.h"
#include "gds_property_codec.h"
#include "instance.h"
#include "layer_spec.h"
#include "shape.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QPoint>
#include <cmath>

namespace {

/*!*******************************************************************************************************************
 * \struct Aff2
 * \brief 2D affine transform (linear 2×2 + translation) used while flattening hierarchy.
 *
 * Maps a point (x, y) as: (a00·x + a01·y + tx, a10·x + a11·y + ty).
 **********************************************************************************************************************/
struct Aff2
{
    double a00 = 1, a01 = 0, a10 = 0, a11 = 1;
    double tx = 0, ty = 0;

    /*! \brief Returns the identity transform. */
    static Aff2 identity() { return {}; }

    /*! \brief Applies this transform to a point in database units. */
    QPointF map(double x, double y) const
    {
        return QPointF(a00 * x + a01 * y + tx, a10 * x + a11 * y + ty);
    }

    /*! \brief Returns this ∘ \a inner (apply \a inner first, then this). */
    Aff2 composedWith(const Aff2 &inner) const
    {
        Aff2 o;
        o.a00 = a00 * inner.a00 + a01 * inner.a10;
        o.a01 = a00 * inner.a01 + a01 * inner.a11;
        o.a10 = a10 * inner.a00 + a11 * inner.a10;
        o.a11 = a10 * inner.a01 + a11 * inner.a11;
        o.tx  = a00 * inner.tx + a01 * inner.ty + tx;
        o.ty  = a10 * inner.tx + a11 * inner.ty + ty;
        return o;
    }
};

/*!*******************************************************************************************************************
 * \brief ROOM Orient as the same point map KLayout uses for the matching FTrans.
 *
 * Room stores GDS reflect+0° as Orient::MY, and mroom loads that as KLayout m0
 * (mirror at the X axis, y negated). Magnification scales the oriented point.
 **********************************************************************************************************************/
Aff2 fromRoomTransform(const room::Transform &t, double extraTx = 0.0, double extraTy = 0.0)
{
    const double m = (t.mag > 0.0) ? t.mag : 1.0;
    Aff2 o;
    switch (t.orient) {
    case room::Orient::R90:
        o.a00 = 0; o.a01 = -1; o.a10 = 1; o.a11 = 0;
        break;
    case room::Orient::R180:
        o.a00 = -1; o.a01 = 0; o.a10 = 0; o.a11 = -1;
        break;
    case room::Orient::R270:
        o.a00 = 0; o.a01 = 1; o.a10 = -1; o.a11 = 0;
        break;
    case room::Orient::MY: // KLayout m0
        o.a00 = 1; o.a01 = 0; o.a10 = 0; o.a11 = -1;
        break;
    case room::Orient::MY90: // KLayout m45
        o.a00 = 0; o.a01 = 1; o.a10 = 1; o.a11 = 0;
        break;
    case room::Orient::MX: // KLayout m90
        o.a00 = -1; o.a01 = 0; o.a10 = 0; o.a11 = 1;
        break;
    case room::Orient::MX90: // KLayout m135
        o.a00 = 0; o.a01 = -1; o.a10 = -1; o.a11 = 0;
        break;
    case room::Orient::R0:
    default:
        break;
    }
    o.a00 *= m;
    o.a01 *= m;
    o.a10 *= m;
    o.a11 *= m;
    o.tx = double(t.x) + extraTx;
    o.ty = double(t.y) + extraTy;
    return o;
}

QPointF pathLeftNormal(const QPointF &dir)
{
    return QPointF(-dir.y(), dir.x());
}

/*! Rectangle of one path segment, optionally lengthened past the centre-line ends. */
QVector<QPointF> pathSegment(QPointF a, QPointF b, double half, double beginExt, double endExt)
{
    const QPointF d = b - a;
    const double len = std::hypot(d.x(), d.y());
    if (len < 1e-12)
        return {};
    const QPointF dir(d.x() / len, d.y() / len);
    a -= dir * beginExt;
    b += dir * endExt;
    const QPointF n = pathLeftNormal(dir) * half;
    return QVector<QPointF>{a + n, b + n, b - n, a - n};
}

/*! Outer-corner quad where two stroked segments meet. Empty when the joint is straight. */
QVector<QPointF> pathCorner(const QPointF &a, const QPointF &b, const QPointF &c, double half)
{
    const QPointF d1 = b - a;
    const QPointF d2 = c - b;
    const double len1 = std::hypot(d1.x(), d1.y());
    const double len2 = std::hypot(d2.x(), d2.y());
    if (len1 < 1e-12 || len2 < 1e-12)
        return {};
    const QPointF dir1(d1.x() / len1, d1.y() / len1);
    const QPointF dir2(d2.x() / len2, d2.y() / len2);
    const double cross = dir1.x() * dir2.y() - dir1.y() * dir2.x();
    if (std::abs(cross) < 1e-9)
        return {};
    // Left turn leaves the gap on the right; a right turn leaves it on the left.
    const QPointF n1 = ((cross > 0.0) ? -1.0 : 1.0) * pathLeftNormal(dir1);
    const QPointF n2 = ((cross > 0.0) ? -1.0 : 1.0) * pathLeftNormal(dir2);
    const QPointF p1 = b + n1 * half;
    const QPointF p2 = b + n2 * half;
    const double denom = dir1.x() * dir2.y() - dir1.y() * dir2.x();
    const QPointF delta = p2 - p1;
    const double t = (delta.x() * dir2.y() - delta.y() * dir2.x()) / denom;
    const QPointF miter = p1 + dir1 * t;
    return QVector<QPointF>{p1, miter, p2, b};
}

/*! Semicircle past \a centre, bulging along \a outward. */
QVector<QPointF> pathRoundCap(const QPointF &centre, const QPointF &outward, double half)
{
    const QPointF n = pathLeftNormal(outward);
    QVector<QPointF> cap;
    const int steps = 16;
    cap.reserve(steps + 1);
    for (int i = 0; i <= steps; ++i) {
        const double phi = 3.14159265358979323846 * double(i) / double(steps);
        cap << centre + half * (std::cos(phi) * n + std::sin(phi) * outward);
    }
    return cap;
}

/*! Stroke a Room PATH into local database-unit polygons: segment rectangles, bend corners, end style. */
void strokePath(const room::Shape::PathData &path, QVector<QVector<QPointF>> *out)
{
    if (path.points.size() < 2 || !out)
        return;

    QVector<QPointF> xy;
    xy.reserve(int(path.points.size()));
    for (const room::Point &p : path.points)
        xy << QPointF(double(p.x), double(p.y));

    const std::int32_t signedWidth = static_cast<std::int32_t>(path.width);
    const double half = (signedWidth != 0) ? (0.5 * std::abs(double(signedWidth))) : 0.5;
    // Room stores type-1 half-width in bgnExt/endExt together with round=true.
    // A round end is a semicircle on the centre-line end, not a square extension.
    const double beginExt = path.round ? 0.0 : double(path.bgnExt);
    const double finishExt = path.round ? 0.0 : double(path.endExt);

    int first = -1;
    int last = -1;
    for (int i = 0; i + 1 < xy.size(); ++i) {
        const QPointF d = xy.at(i + 1) - xy.at(i);
        if (std::hypot(d.x(), d.y()) < 1e-12)
            continue;
        if (first < 0)
            first = i;
        last = i;
    }
    if (first < 0)
        return;

    for (int i = 0; i + 1 < xy.size(); ++i) {
        const double bgn = (i == first) ? beginExt : 0.0;
        const double end = (i == last) ? finishExt : 0.0;
        const QVector<QPointF> seg = pathSegment(xy.at(i), xy.at(i + 1), half, bgn, end);
        if (seg.size() >= 3)
            out->push_back(seg);
    }
    for (int i = 1; i + 1 < xy.size(); ++i) {
        const QVector<QPointF> corner = pathCorner(xy.at(i - 1), xy.at(i), xy.at(i + 1), half);
        if (corner.size() >= 3)
            out->push_back(corner);
    }
    if (path.round) {
        const QPointF d0 = xy.at(first + 1) - xy.at(first);
        const double len0 = std::hypot(d0.x(), d0.y());
        const QPointF dir0(d0.x() / len0, d0.y() / len0);
        const QPointF d1 = xy.at(last + 1) - xy.at(last);
        const double len1 = std::hypot(d1.x(), d1.y());
        const QPointF dir1(d1.x() / len1, d1.y() / len1);
        out->push_back(pathRoundCap(xy.at(first), -dir0, half));
        out->push_back(pathRoundCap(xy.at(last + 1), dir1, half));
    }
}

QHash<int, QString> gdsProperties(const std::vector<room::Property> &props)
{
    QHash<int, QString> out;
    for (const room::Property &prop : props) {
        const std::optional<std::int16_t> attr = room::gds_prop::attrOf(prop);
        if (!attr)
            continue;
        QString value = QString::fromStdString(prop.value);
        if (value.startsWith(QLatin1String("s:")))
            value = value.mid(2);
        else if (value.startsWith(QLatin1String("i2:")) || value.startsWith(QLatin1String("i4:")))
            value = value.mid(3);
        out.insert(int(*attr), value);
    }
    return out;
}

bool layerOf(const room::CellContent &content, std::uint32_t layerId, int *layer, int *datatype)
{
    const std::vector<room::LayerSpec> &layers = content.layers();
    if (layerId >= layers.size())
        return false;
    *layer = int(layers[layerId].layerNum);
    *datatype = int(layers[layerId].dataType);
    return true;
}

void emitPolygon(int layer, int datatype, const QHash<int, QString> &props,
                 const QVector<QPointF> &xy, const Aff2 &xf, double scaleUm,
                 QVector<GdsFlatPolygon> *out)
{
    if (xy.size() < 3 || !out)
        return;
    GdsFlatPolygon poly;
    poly.layer = layer;
    poly.datatype = datatype;
    poly.properties = props;
    poly.pointsUm.reserve(xy.size());
    for (const QPointF &p : xy) {
        const QPointF m = xf.map(p.x(), p.y());
        poly.pointsUm << QPointF(m.x() * scaleUm, m.y() * scaleUm);
    }
    out->push_back(poly);
}

void emitShape(const room::CellContent &content, const room::Shape &shape,
               const Aff2 &xf, double scaleUm, QVector<GdsFlatPolygon> *out)
{
    const QHash<int, QString> props = gdsProperties(shape.properties());
    int layer = 0;
    int datatype = 0;

    auto emitCopies = [&](std::uint32_t layerId, const QVector<QPointF> &xy,
                          std::uint32_t columns, std::uint32_t rows,
                          std::int64_t stepX, std::int64_t stepY,
                          std::int64_t colY, std::int64_t rowX,
                          const std::vector<room::Point> &copies) {
        if (!layerOf(content, layerId, &layer, &datatype))
            return;
        const int nc = (columns > 1 || rows > 1) ? int(qMax(1u, columns)) : 1;
        const int nr = (columns > 1 || rows > 1) ? int(qMax(1u, rows)) : 1;
        auto emitAt = [&](double dx, double dy) {
            QVector<QPointF> shifted;
            shifted.reserve(xy.size());
            for (const QPointF &p : xy)
                shifted << QPointF(p.x() + dx, p.y() + dy);
            emitPolygon(layer, datatype, props, shifted, xf, scaleUm, out);
        };
        if (columns > 1 || rows > 1) {
            for (int row = 0; row < nr; ++row) {
                for (int col = 0; col < nc; ++col) {
                    emitAt(double(col) * double(stepX) + double(row) * double(rowX),
                           double(col) * double(colY) + double(row) * double(stepY));
                }
            }
        } else if (copies.size() > 1) {
            for (const room::Point &off : copies)
                emitAt(double(off.x), double(off.y));
        } else {
            emitAt(0.0, 0.0);
        }
    };

    switch (shape.type()) {
    case room::Shape::Type::Rect:
        if (const room::Shape::RectData *rect = shape.rect()) {
            const QVector<QPointF> xy{
                QPointF(double(rect->box.llx), double(rect->box.lly)),
                QPointF(double(rect->box.urx), double(rect->box.lly)),
                QPointF(double(rect->box.urx), double(rect->box.ury)),
                QPointF(double(rect->box.llx), double(rect->box.ury))
            };
            emitCopies(rect->layerId, xy, rect->columns, rect->rows,
                       rect->stepX, rect->stepY, rect->colY, rect->rowX, rect->copies);
        }
        break;
    case room::Shape::Type::Polygon:
        if (const room::Shape::PolygonData *poly = shape.polygon()) {
            QVector<QPointF> xy;
            xy.reserve(int(poly->points.size()));
            for (const room::Point &p : poly->points)
                xy << QPointF(double(p.x), double(p.y));
            emitCopies(poly->layerId, xy, poly->columns, poly->rows,
                       poly->stepX, poly->stepY, poly->colY, poly->rowX, poly->copies);
        }
        break;
    case room::Shape::Type::Path:
        if (const room::Shape::PathData *path = shape.path()) {
            QVector<QVector<QPointF>> pieces;
            strokePath(*path, &pieces);
            for (const QVector<QPointF> &piece : pieces) {
                emitCopies(path->layerId, piece, path->columns, path->rows,
                           path->stepX, path->stepY, path->colY, path->rowX, path->copies);
            }
        }
        break;
    case room::Shape::Type::Text:
    case room::Shape::Type::Arc:
        break;
    }
}

/*!*******************************************************************************************************************
 * \brief Recursively flattens a named cell and its instances.
 *
 * Depth is capped at 64 to avoid runaway recursion on cyclic references.
 **********************************************************************************************************************/
void flattenCell(const room::Database &db,
                 const QString &name,
                 const Aff2 &xf,
                 double scaleUm,
                 int depth,
                 QVector<GdsFlatPolygon> *out)
{
    if (depth > 64 || !out)
        return;
    const room::Cell *cell = db.lib().findCell(name.toStdString());
    if (!cell)
        return;
    const room::CellContent *content = cell->findContent(room::ViewType::Layout);
    if (!content)
        return;

    const room::Block &block = content->block();
    for (const room::Shape &shape : block.shapes())
        emitShape(*content, shape, xf, scaleUm, out);

    for (const room::Instance &inst : block.instances()) {
        const bool array = inst.columns() > 1 || inst.rows() > 1;
        const int nc = array ? int(qMax(1u, inst.columns())) : 1;
        const int nr = array ? int(qMax(1u, inst.rows())) : 1;
        const QString child = QString::fromStdString(inst.cellName());
        if (!array && inst.offsets().size() > 1) {
            for (const room::Point &off : inst.offsets()) {
                const Aff2 local = fromRoomTransform(inst.transform(), double(off.x), double(off.y));
                flattenCell(db, child, xf.composedWith(local), scaleUm, depth + 1, out);
            }
            continue;
        }
        for (int row = 0; row < nr; ++row) {
            for (int col = 0; col < nc; ++col) {
                const double dx = array ? (double(col) * double(inst.stepX()) + double(row) * double(inst.rowX())) : 0.0;
                const double dy = array ? (double(col) * double(inst.colY()) + double(row) * double(inst.stepY())) : 0.0;
                const Aff2 local = fromRoomTransform(inst.transform(), dx, dy);
                flattenCell(db, child, xf.composedWith(local), scaleUm, depth + 1, out);
            }
        }
    }
}

QString roomPath(const QString &filePath)
{
    return QDir::toNativeSeparators(QFileInfo(filePath).absoluteFilePath());
}

} // namespace

/*!*******************************************************************************************************************
 * \brief Flattens the named top cell of a GDSII file into micrometre polygons.
 *
 * Reads the file with Room's GDS importer, then recursively expands instances under
 * \a topCell. BOUNDARY/BOX become polygons; PATH uses the width, extensions and
 * round flag Room stored. Coordinates are scaled from the layout DBU to µm.
 **********************************************************************************************************************/
bool GdsLayout::flattenTopCell(const QString &filePath,
                               const QString &topCell,
                               QVector<GdsFlatPolygon> *out,
                               QString *errorMsg)
{
    if (!out)
        return false;
    out->clear();

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorMsg)
            *errorMsg = QStringLiteral("Cannot open GDS: %1").arg(file.errorString());
        return false;
    }
    file.close();

    room::GdsImporter importer;
    room::Database db;
    try {
        db = importer.importFile(roomPath(filePath).toLocal8Bit().constData());
    } catch (const std::exception &ex) {
        if (errorMsg)
            *errorMsg = QStringLiteral("Failed to parse GDS file: %1").arg(QString::fromUtf8(ex.what()));
        return false;
    }
    if (!importer.errors().empty()) {
        if (errorMsg) {
            *errorMsg = QStringLiteral("Failed to parse GDS file: %1")
                            .arg(QString::fromStdString(importer.errors().front()));
        }
        return false;
    }

    const QString top = topCell.trimmed();
    const room::Cell *cell = top.isEmpty() ? nullptr : db.lib().findCell(top.toStdString());
    if (!cell) {
        if (errorMsg)
            *errorMsg = QStringLiteral("Top cell '%1' not found in GDS.").arg(top);
        return false;
    }

    double dbuPerMicron = 1000.0;
    if (const room::CellContent *content = cell->findContent(room::ViewType::Layout)) {
        if (content->dbuPerMicron() > 0.0)
            dbuPerMicron = content->dbuPerMicron();
    }
    flattenCell(db, top, Aff2::identity(), 1.0 / dbuPerMicron, 0, out);
    return true;
}

namespace {

QByteArray gdsRecord(quint8 type, quint8 dataType, const QByteArray &payloadIn = QByteArray())
{
    QByteArray payload = payloadIn;
    if (payload.size() % 2)
        payload.append('\0');
    QByteArray rec;
    const int size = payload.size() + 4;
    rec.append(char((size >> 8) & 0xFF));
    rec.append(char(size & 0xFF));
    rec.append(char(type));
    rec.append(char(dataType));
    return rec + payload;
}

QByteArray gdsInt16(int v)
{
    QByteArray b;
    b.append(char((v >> 8) & 0xFF));
    b.append(char(v & 0xFF));
    return b;
}

QByteArray gdsInt32(qint32 v)
{
    QByteArray b;
    for (int shift = 24; shift >= 0; shift -= 8)
        b.append(char((quint32(v) >> shift) & 0xFF));
    return b;
}

/*! GDSII REAL8: sign, excess-64 base-16 exponent, 56-bit mantissa. */
QByteArray gdsReal8(double v)
{
    QByteArray b(8, '\0');
    if (v == 0.0)
        return b;
    const bool neg = v < 0;
    double m = std::abs(v);
    int exp = 64;
    while (m >= 1.0) { m /= 16.0; ++exp; }
    while (m < 1.0 / 16.0) { m *= 16.0; --exp; }
    quint64 mant = quint64(std::llround(m * std::pow(2.0, 56)));
    if (mant >> 56) { mant >>= 4; ++exp; }
    b[0] = char((neg ? 0x80 : 0) | (exp & 0x7F));
    for (int i = 1; i < 8; ++i)
        b[i] = char((mant >> (8 * (7 - i))) & 0xFF);
    return b;
}

} // namespace

bool GdsLayout::writeFlat(const QString &filePath,
                          const QString &cell,
                          const QVector<GdsFlatPolygon> &polys,
                          QString *errorMsg)
{
    const QByteArray timestamp = QByteArray(24, '\0');
    QByteArray g;
    g += gdsRecord(0x00, 0x02, gdsInt16(600));                    // HEADER
    g += gdsRecord(0x01, 0x02, timestamp);                        // BGNLIB
    g += gdsRecord(0x02, 0x06, "LIB");                            // LIBNAME
    g += gdsRecord(0x03, 0x05, gdsReal8(1e-3) + gdsReal8(1e-9));  // UNITS: 1 nm, user unit µm
    g += gdsRecord(0x05, 0x02, timestamp);                        // BGNSTR
    g += gdsRecord(0x06, 0x06, cell.toLatin1());                  // STRNAME
    for (const GdsFlatPolygon &p : polys) {
        QVector<QPoint> pts;
        pts.reserve(p.pointsUm.size() + 1);
        for (const QPointF &pt : p.pointsUm) {
            const QPoint q(int(std::llround(pt.x() * 1000.0)), int(std::llround(pt.y() * 1000.0)));
            if (pts.isEmpty() || pts.last() != q)
                pts << q;
        }
        if (pts.size() > 1 && pts.first() == pts.last())
            pts.removeLast();
        if (pts.size() < 2)
            continue;
        pts << pts.first();                                       // GDSII closes the boundary explicitly
        if (pts.size() > 8191) {
            if (errorMsg)
                *errorMsg = QStringLiteral("A polygon on layer %1/%2 has %3 points (GDSII allows 8191).")
                                .arg(p.layer).arg(p.datatype).arg(pts.size());
            return false;
        }
        while (pts.size() < 4) {                                  // a zero-width port: a degenerate box
            const QPoint corner = pts.at(1);
            pts.insert(1, corner);
        }
        QByteArray xy;
        for (const QPoint &q : pts)
            xy += gdsInt32(q.x()) + gdsInt32(q.y());
        g += gdsRecord(0x08, 0x00);                               // BOUNDARY
        g += gdsRecord(0x0D, 0x02, gdsInt16(p.layer));
        g += gdsRecord(0x0E, 0x02, gdsInt16(p.datatype));
        g += gdsRecord(0x10, 0x03, xy);
        for (auto it = p.properties.cbegin(); it != p.properties.cend(); ++it) {
            g += gdsRecord(0x2B, 0x02, gdsInt16(it.key()));
            g += gdsRecord(0x2C, 0x06, it.value().toLatin1());
        }
        g += gdsRecord(0x11, 0x00);                               // ENDEL
    }
    g += gdsRecord(0x07, 0x00);                                   // ENDSTR
    g += gdsRecord(0x04, 0x00);                                   // ENDLIB

    QFile f(filePath);
    if (!f.open(QIODevice::WriteOnly) || f.write(g) != g.size()) {
        if (errorMsg)
            *errorMsg = QStringLiteral("Cannot write %1: %2").arg(filePath, f.errorString());
        return false;
    }
    return true;
}
