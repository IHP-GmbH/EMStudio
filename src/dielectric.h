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

#ifndef DIELECTRIC_H
#define DIELECTRIC_H

#include <QString>

class Dielectric
{
public:
    Dielectric();

    QString             name() const;
    void                setName(const QString &name);

    QString             material() const;
    void                setMaterial(const QString &material);

    QString             thicknessRaw() const;
    void                setThicknessRaw(const QString &raw);

    double              thickness() const;
    void                setThickness(double thickness);

    /*! Absolute Z (schema 3.x): used instead of Thickness when set. */
    QString             zminRaw() const;
    void                setZminRaw(const QString &raw);
    QString             zmaxRaw() const;
    void                setZmaxRaw(const QString &raw);
    bool                hasAbsoluteZ() const;

    QString             boundary() const;
    void                setBoundary(const QString &boundary);
    QString             boundaryDatatype() const;
    void                setBoundaryDatatype(const QString &datatype);

    QString             priorityRaw() const;
    void                setPriorityRaw(const QString &raw);

    QString             reference() const;
    void                setReference(const QString &reference);

    QString             referenceEdge() const;
    void                setReferenceEdge(const QString &edge);

    double              resolvedZmin() const;
    void                setResolvedZmin(double z);

    double              resolvedZmax() const;
    void                setResolvedZmax(double z);

private:
    QString             m_name;
    QString             m_material;
    QString             m_thicknessRaw;
    double              m_thickness = 0.0;
    QString             m_zminRaw;
    QString             m_zmaxRaw;
    QString             m_boundary;
    QString             m_boundaryDatatype;
    QString             m_priorityRaw;
    QString             m_reference;
    QString             m_referenceEdge;
    double              m_resolvedZmin = 0.0;
    double              m_resolvedZmax = 0.0;
};

#endif // DIELECTRIC_H
