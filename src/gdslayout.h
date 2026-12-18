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

#ifndef GDSLAYOUT_H
#define GDSLAYOUT_H

#include <QHash>
#include <QString>
#include <QVector>
#include <QPolygonF>

/*!*******************************************************************************************************************
 * \struct GdsFlatPolygon
 * \brief One flattened polygon from a GDSII stream, ready for LayoutView.
 *
 * Coordinates in \c pointsUm are in micrometers after applying structure
 * references (SREF/AREF) and the library UNITS scale.
 *
 * \var layer      GDS layer number.
 * \var datatype   GDS datatype.
 * \var pointsUm   Closed polygon vertices in µm (caller may close/open; ≥3 points required to draw).
 * \var properties GDS user properties of the shape (PROPATTR → PROPVALUE), e.g. the EM port settings
 *                 that klayout_em_export keeps under key 200.
 **********************************************************************************************************************/
struct GdsFlatPolygon
{
    int                 layer = -1;
    int                 datatype = 0;
    QPolygonF           pointsUm;
    QHash<int, QString> properties;
};

namespace GdsLayout {

/*!*******************************************************************************************************************
 * \brief Flattens the named top cell of a GDSII file into micrometre polygons.
 *
 * Reads the file with Room's GDS importer. BOUNDARY and BOX become polygons;
 * PATH is stroked from Room's width, end extensions and round flag, including
 * bend corners. Instances keep Room's orientation and magnification. Output
 * polygons use the layout database unit converted to µm.
 *
 * \param filePath  Path to the binary GDSII file.
 * \param topCell   Structure name to flatten (must exist in the file).
 * \param out       Destination vector; cleared on entry when non-null.
 * \param errorMsg  Optional human-readable error on failure.
 * \return          True on success; false on I/O, parse, or missing-cell errors.
 **********************************************************************************************************************/
bool flattenTopCell(const QString &filePath,
                    const QString &topCell,
                    QVector<GdsFlatPolygon> *out,
                    QString *errorMsg = nullptr);

/*!
 * \brief Writes \a polys as BOUNDARY elements of one structure \a cell (1 nm database unit).
 *
 * Coordinates are rounded to the database grid; properties are written as PROPATTR / PROPVALUE.
 * Polygons above the GDSII vertex limit are refused (\a errorMsg names the layer).
 */
bool writeFlat(const QString &filePath,
               const QString &cell,
               const QVector<GdsFlatPolygon> &polys,
               QString *errorMsg = nullptr);

} // namespace GdsLayout

#endif // GDSLAYOUT_H
