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

#ifndef LAYER_H
#define LAYER_H

#include <QString>

class Layer
{
public:
    Layer();

    QString             name() const;
    void                setName(const QString &name);

    QString             type() const;
    void                setType(const QString &type);

    QString             zminRaw() const;
    void                setZminRaw(const QString &raw);

    QString             zmaxRaw() const;
    void                setZmaxRaw(const QString &raw);

    double              zmin() const;
    void                setZmin(double zmin);

    double              zmax() const;
    void                setZmax(double zmax);

    QString             material() const;
    void                setMaterial(const QString &material);

    int                 layerNumber() const;
    void                setLayerNumber(int number);

    /*! schema 3.2: GDS datatype this layer is read from (empty = purposelist). */
    QString             datatype() const;
    void                setDatatype(const QString &datatype);

    /*! schema 3.2: overlap priority (higher wins); empty = default 0. */
    QString             priorityRaw() const;
    void                setPriorityRaw(const QString &raw);

    QString             reference() const;
    void                setReference(const QString &reference);

    QString             referenceEdge() const;
    void                setReferenceEdge(const QString &edge);

private:
    QString             m_name;
    QString             m_type;
    QString             m_zminRaw;
    QString             m_zmaxRaw;
    double              m_zmin = 0.0;
    double              m_zmax = 0.0;
    QString             m_material;
    int                 m_layerNumber = 0;
    QString             m_datatype;
    QString             m_priorityRaw;
    QString             m_reference;
    QString             m_referenceEdge;
};

#endif // LAYER_H
