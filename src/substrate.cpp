/************************************************************************
 *  EMStudio – GUI tool for setting up, running and analysing
 *  electromagnetic simulations with IHP PDKs.
 *
 *  Copyright (C) 2023–2025 IHP Authors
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

#include "substrate.h"
#include "stackupexpr.h"

#include <QFile>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QDebug>
#include <QSet>

#include <algorithm>

namespace {

const QString kGeneratorCommentPrefix =
    QStringLiteral("Created/modified using the XML Stackup Editor in");
const QString kLegacyGeneratorPrefix =
    QStringLiteral("Created/modified using the EMStudio Stackup Editor");
const QString kLegacyDescriptionPrefix = QStringLiteral("File description:");
const QString kHeaderSeparator = QString(60, QLatin1Char('='));

QString sanitizeXmlCommentText(QString text)
{
    text.replace(QStringLiteral("--"), QStringLiteral("- -"));
    while (text.endsWith(QLatin1Char('-')))
        text.chop(1);
    return text;
}

QString extractDescriptionFromHeaderComments(const QStringList &comments)
{
    if (comments.size() >= 2) {
        const QString first = comments.at(0).trimmed();
        if (first.startsWith(kGeneratorCommentPrefix, Qt::CaseInsensitive)
            || first.startsWith(kLegacyGeneratorPrefix, Qt::CaseInsensitive)) {
            if (comments.at(1).trimmed() == kHeaderSeparator) {
                QStringList lines;
                int i = 2;
                for (; i < comments.size(); ++i) {
                    const QString line = comments.at(i).trimmed();
                    if (line == kHeaderSeparator)
                        break;
                    lines << line;
                }
                if (i < comments.size())
                    return lines.join(QLatin1Char('\n'));
            }

            // Legacy setupEM format: generator + separator + single "File description:" comment.
            if (comments.size() >= 3 && comments.at(2).trimmed().startsWith(
                    kLegacyDescriptionPrefix, Qt::CaseInsensitive)) {
                return comments.at(2).trimmed().mid(kLegacyDescriptionPrefix.size()).trimmed();
            }
        }
    }

    for (const QString &comment : comments) {
        const QString text = comment.trimmed();
        if (text.startsWith(kLegacyDescriptionPrefix, Qt::CaseInsensitive))
            return text.mid(kLegacyDescriptionPrefix.size()).trimmed();
    }

    return {};
}

void writeStackupHeaderComments(QXmlStreamWriter &xml, const QString &description)
{
    xml.writeComment(QStringLiteral(" %1 EMStudio ")
                         .arg(sanitizeXmlCommentText(kGeneratorCommentPrefix)));

    const QString trimmed = description.trimmed();
    if (trimmed.isEmpty())
        return;

    xml.writeComment(QStringLiteral(" %1 ").arg(kHeaderSeparator));
    const QStringList lines = trimmed.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    for (const QString &line : lines)
        xml.writeComment(QStringLiteral(" %1 ").arg(sanitizeXmlCommentText(line)));
    xml.writeComment(QStringLiteral(" %1 ").arg(kHeaderSeparator));
}

} // namespace

Substrate::Substrate() = default;

bool Substrate::parseXmlFile(const QString &filePath)
{
    m_variables.clear();
    m_materials.clear();
    m_dielectrics.clear();
    m_layers.clear();
    m_derivedLayers.clear();
    m_thermalTables.clear();
    m_substrateOffset = 0.0;
    m_substrateOffsetRaw.clear();
    m_schemaVersion.clear();
    m_lengthUnit = QStringLiteral("um");
    m_description.clear();

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning() << "Failed to open substrate XML:" << filePath;
        return false;
    }

    QXmlStreamReader xml(&file);

    auto attrS = [](const QXmlStreamAttributes &a, const char *name, const QString &def = {}) {
        return a.hasAttribute(QLatin1String(name)) ? a.value(QLatin1String(name)).toString() : def;
    };
    auto attrI = [](const QXmlStreamAttributes &a, const char *name, int def = 0) {
        bool ok = false;
        const int v = a.hasAttribute(QLatin1String(name))
                          ? a.value(QLatin1String(name)).toInt(&ok)
                          : def;
        return ok ? v : def;
    };

    ThermalTable *currentTable = nullptr;
    bool inStackup = false;
    bool collectingStackupHeader = false;
    QStringList stackupHeaderComments;

    while (!xml.atEnd() && !xml.hasError()) {
        const auto token = xml.readNext();

        if (token == QXmlStreamReader::Comment) {
            const QString c = xml.text().toString().trimmed();
            if (collectingStackupHeader) {
                stackupHeaderComments.append(c);
            } else if (m_description.isEmpty()
                       && c.startsWith(kLegacyDescriptionPrefix, Qt::CaseInsensitive)) {
                m_description = c.mid(kLegacyDescriptionPrefix.size()).trimmed();
            }
            continue;
        }

        if (!xml.isStartElement())
            continue;

        const QString name = xml.name().toString();
        const auto attrs = xml.attributes();

        if (name == QLatin1String("Stackup")) {
            inStackup = true;
            collectingStackupHeader = true;
            stackupHeaderComments.clear();
            m_schemaVersion = attrS(attrs, "schemaVersion");
            continue;
        }

        if (collectingStackupHeader && inStackup) {
            m_description = extractDescriptionFromHeaderComments(stackupHeaderComments);
            collectingStackupHeader = false;
        }

        if (name == QLatin1String("ELayers")) {
            m_lengthUnit = attrS(attrs, "LengthUnit", QStringLiteral("um"));
        } else if (name == QLatin1String("Substrate")) {
            m_substrateOffsetRaw = attrS(attrs, "Offset").trimmed();
            bool ok = false;
            m_substrateOffset = m_substrateOffsetRaw.toDouble(&ok);
            if (!ok)
                m_substrateOffset = 0.0; // may still be an "=expr"; resolved in resolveGeometry()
        } else if (name == QLatin1String("Variable")) {
            StackupVariable v;
            v.name = attrS(attrs, "Name");
            v.valueRaw = attrS(attrs, "Value");
            v.type = attrS(attrs, "Type");
            v.minRaw = attrS(attrs, "Min");
            v.maxRaw = attrS(attrs, "Max");
            v.listRaw = attrS(attrs, "List");
            v.stepRaw = attrS(attrs, "Step");
            v.description = attrS(attrs, "Description");
            if (!v.name.isEmpty())
                m_variables << v;
        } else if (name == QLatin1String("Material")) {
            Material mat;
            mat.setName(attrS(attrs, "Name"));
            mat.setType(attrS(attrs, "Type").toLower());
            if (attrs.hasAttribute(QStringLiteral("Permittivity")))
                mat.setPermittivityRaw(attrS(attrs, "Permittivity"));
            if (attrs.hasAttribute(QStringLiteral("DielectricLossTangent")))
                mat.setLossTangentRaw(attrS(attrs, "DielectricLossTangent"));
            if (attrs.hasAttribute(QStringLiteral("Conductivity")))
                mat.setConductivityRaw(attrS(attrs, "Conductivity"));
            if (attrs.hasAttribute(QStringLiteral("Color")))
                mat.setColorHex(attrS(attrs, "Color"));
            if (attrs.hasAttribute(QStringLiteral("ThermalConductivity")))
                mat.setThermalConductivityRaw(attrS(attrs, "ThermalConductivity"));
            if (attrs.hasAttribute(QStringLiteral("ThermalConductivityTable")))
                mat.setThermalConductivityTable(attrS(attrs, "ThermalConductivityTable"));
            if (attrs.hasAttribute(QStringLiteral("ThermalConductivity.xy")))
                mat.setThermalConductivityXyRaw(attrS(attrs, "ThermalConductivity.xy"));
            if (attrs.hasAttribute(QStringLiteral("ThermalConductivity.z")))
                mat.setThermalConductivityZRaw(attrS(attrs, "ThermalConductivity.z"));
            if (attrs.hasAttribute(QStringLiteral("ThermalConductivityTable.xy")))
                mat.setThermalConductivityTableXy(attrS(attrs, "ThermalConductivityTable.xy"));
            if (attrs.hasAttribute(QStringLiteral("ThermalConductivityTable.z")))
                mat.setThermalConductivityTableZ(attrS(attrs, "ThermalConductivityTable.z"));
            if (attrs.hasAttribute(QStringLiteral("Rs")))
                mat.setRsRaw(attrS(attrs, "Rs"));
            m_materials << mat;
        } else if (name == QLatin1String("Dielectric")) {
            Dielectric d;
            d.setName(attrS(attrs, "Name"));
            d.setMaterial(attrS(attrs, "Material"));
            if (attrs.hasAttribute(QStringLiteral("Thickness")))
                d.setThicknessRaw(attrS(attrs, "Thickness"));
            if (attrs.hasAttribute(QStringLiteral("Zmin")))
                d.setZminRaw(attrS(attrs, "Zmin"));
            if (attrs.hasAttribute(QStringLiteral("Zmax")))
                d.setZmaxRaw(attrS(attrs, "Zmax"));
            d.setBoundary(attrS(attrs, "Boundary"));
            d.setBoundaryDatatype(attrS(attrs, "BoundaryDatatype"));
            d.setPriorityRaw(attrS(attrs, "Priority"));
            d.setReference(attrS(attrs, "Reference"));
            d.setReferenceEdge(attrS(attrs, "ReferenceEdge"));
            m_dielectrics << d;
        } else if (name == QLatin1String("Layer") && xml.prefix().isEmpty()) {
            // Distinguish from DerivedLayer Operand Layer attribute by element name only
            Layer lay;
            lay.setName(attrS(attrs, "Name"));
            lay.setType(attrS(attrs, "Type").toLower());
            lay.setZminRaw(attrS(attrs, "Zmin", QStringLiteral("0")));
            lay.setZmaxRaw(attrS(attrs, "Zmax", QStringLiteral("0")));
            lay.setMaterial(attrS(attrs, "Material"));
            lay.setLayerNumber(attrI(attrs, "Layer"));
            lay.setDatatype(attrS(attrs, "Datatype"));
            lay.setPriorityRaw(attrS(attrs, "Priority"));
            lay.setReference(attrS(attrs, "Reference"));
            lay.setReferenceEdge(attrS(attrs, "ReferenceEdge"));
            m_layers << lay;
        } else if (name == QLatin1String("DerivedLayer")) {
            DerivedLayer dl;
            dl.name = attrS(attrs, "Name");
            dl.layerNumber = attrI(attrs, "Layer");
            dl.operation = attrS(attrs, "Operation").toUpper();
            dl.sizeValue = attrS(attrs, "Size");
            m_derivedLayers << dl;
        } else if (name == QLatin1String("Operand")) {
            if (!m_derivedLayers.isEmpty()) {
                DerivedOperand op;
                op.layer = attrI(attrs, "Layer");
                op.datatype = attrS(attrs, "Datatype");
                m_derivedLayers.last().operands << op;
            }
        } else if (name == QLatin1String("Table")) {
            ThermalTable t;
            t.name = attrS(attrs, "Name");
            m_thermalTables << t;
            currentTable = &m_thermalTables.last();
        } else if (name == QLatin1String("Entry") || name == QLatin1String("Point")) {
            if (currentTable) {
                ThermalTablePoint p;
                p.temperatureRaw = attrS(attrs, "Temperature", attrS(attrs, "T"));
                p.valueRaw = attrS(attrs, "Value", attrS(attrs, "Conductivity"));
                currentTable->points << p;
            }
        }
    }

    file.close();

    if (collectingStackupHeader && m_description.isEmpty())
        m_description = extractDescriptionFromHeaderComments(stackupHeaderComments);

    if (xml.hasError()) {
        qWarning() << "XML parsing error:" << xml.errorString();
        return false;
    }

    QString err;
    if (!resolve({}, &err))
        qWarning() << "Stackup resolve warning:" << err;

    return true;
}

bool Substrate::writeXmlFile(const QString &filePath) const
{
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        qWarning() << "Failed to write substrate XML:" << filePath;
        return false;
    }

    QXmlStreamWriter xml(&file);
    xml.setAutoFormatting(true);
    xml.setAutoFormattingIndent(2);
    xml.writeStartDocument();

    const QString schema = computeMinimumSchemaVersion();
    xml.writeStartElement(QStringLiteral("Stackup"));
    xml.writeAttribute(QStringLiteral("schemaVersion"), schema);

    writeStackupHeaderComments(xml, m_description);

    if (!m_variables.isEmpty()) {
        xml.writeStartElement(QStringLiteral("Variables"));
        for (const StackupVariable &v : m_variables) {
            xml.writeEmptyElement(QStringLiteral("Variable"));
            xml.writeAttribute(QStringLiteral("Name"), v.name);
            xml.writeAttribute(QStringLiteral("Value"), v.valueRaw);
            if (!v.type.isEmpty())
                xml.writeAttribute(QStringLiteral("Type"), v.type);
            if (!v.minRaw.isEmpty())
                xml.writeAttribute(QStringLiteral("Min"), v.minRaw);
            if (!v.maxRaw.isEmpty())
                xml.writeAttribute(QStringLiteral("Max"), v.maxRaw);
            if (!v.listRaw.isEmpty())
                xml.writeAttribute(QStringLiteral("List"), v.listRaw);
            if (!v.stepRaw.isEmpty())
                xml.writeAttribute(QStringLiteral("Step"), v.stepRaw);
            if (!v.description.isEmpty())
                xml.writeAttribute(QStringLiteral("Description"), v.description);
        }
        xml.writeEndElement();
    }

    xml.writeStartElement(QStringLiteral("Materials"));
    for (const Material &mat : m_materials) {
        xml.writeEmptyElement(QStringLiteral("Material"));
        xml.writeAttribute(QStringLiteral("Name"), mat.name());
        const QString type = mat.type().isEmpty()
                                 ? QStringLiteral("Dielectric")
                                 : (mat.type().left(1).toUpper() + mat.type().mid(1));
        xml.writeAttribute(QStringLiteral("Type"), type);
        if (!mat.permittivityRaw().isEmpty())
            xml.writeAttribute(QStringLiteral("Permittivity"), mat.permittivityRaw());
        if (!mat.lossTangentRaw().isEmpty())
            xml.writeAttribute(QStringLiteral("DielectricLossTangent"), mat.lossTangentRaw());
        if (!mat.conductivityRaw().isEmpty())
            xml.writeAttribute(QStringLiteral("Conductivity"), mat.conductivityRaw());
        if (!mat.rsRaw().isEmpty())
            xml.writeAttribute(QStringLiteral("Rs"), mat.rsRaw());
        if (!mat.thermalConductivityRaw().isEmpty())
            xml.writeAttribute(QStringLiteral("ThermalConductivity"), mat.thermalConductivityRaw());
        if (!mat.thermalConductivityTable().isEmpty())
            xml.writeAttribute(QStringLiteral("ThermalConductivityTable"), mat.thermalConductivityTable());
        if (!mat.thermalConductivityXyRaw().isEmpty())
            xml.writeAttribute(QStringLiteral("ThermalConductivity.xy"), mat.thermalConductivityXyRaw());
        if (!mat.thermalConductivityZRaw().isEmpty())
            xml.writeAttribute(QStringLiteral("ThermalConductivity.z"), mat.thermalConductivityZRaw());
        if (!mat.thermalConductivityTableXy().isEmpty())
            xml.writeAttribute(QStringLiteral("ThermalConductivityTable.xy"), mat.thermalConductivityTableXy());
        if (!mat.thermalConductivityTableZ().isEmpty())
            xml.writeAttribute(QStringLiteral("ThermalConductivityTable.z"), mat.thermalConductivityTableZ());
        if (!mat.colorHex().isEmpty())
            xml.writeAttribute(QStringLiteral("Color"), mat.colorHex());
    }
    xml.writeEndElement();

    xml.writeStartElement(QStringLiteral("ELayers"));
    xml.writeAttribute(QStringLiteral("LengthUnit"), m_lengthUnit);

    xml.writeStartElement(QStringLiteral("Dielectrics"));
    for (const Dielectric &d : m_dielectrics) {
        xml.writeEmptyElement(QStringLiteral("Dielectric"));
        xml.writeAttribute(QStringLiteral("Name"), d.name());
        if (!d.reference().isEmpty()) {
            xml.writeAttribute(QStringLiteral("Reference"), d.reference());
            if (!d.referenceEdge().isEmpty())
                xml.writeAttribute(QStringLiteral("ReferenceEdge"), d.referenceEdge());
        }
        xml.writeAttribute(QStringLiteral("Material"), d.material());
        if (d.hasAbsoluteZ()) {
            xml.writeAttribute(QStringLiteral("Zmin"),
                               d.zminRaw().isEmpty() ? QString::number(d.resolvedZmin(), 'f', 4)
                                                     : d.zminRaw());
            xml.writeAttribute(QStringLiteral("Zmax"),
                               d.zmaxRaw().isEmpty() ? QString::number(d.resolvedZmax(), 'f', 4)
                                                     : d.zmaxRaw());
        } else {
            xml.writeAttribute(QStringLiteral("Thickness"),
                               d.thicknessRaw().isEmpty()
                                   ? QString::number(d.thickness(), 'f', 4)
                                   : d.thicknessRaw());
        }
        if (!d.boundary().isEmpty())
            xml.writeAttribute(QStringLiteral("Boundary"), d.boundary());
        if (!d.boundaryDatatype().isEmpty())
            xml.writeAttribute(QStringLiteral("BoundaryDatatype"), d.boundaryDatatype());
        if (!d.priorityRaw().isEmpty())
            xml.writeAttribute(QStringLiteral("Priority"), d.priorityRaw());
    }
    xml.writeEndElement();

    xml.writeStartElement(QStringLiteral("Layers"));
    if (!m_substrateOffsetRaw.isEmpty()
        || m_substrateOffset != 0.0) {
        xml.writeEmptyElement(QStringLiteral("Substrate"));
        xml.writeAttribute(QStringLiteral("Offset"),
                           m_substrateOffsetRaw.isEmpty()
                               ? QString::number(m_substrateOffset)
                               : m_substrateOffsetRaw);
    }
    for (const Layer &lay : m_layers) {
        xml.writeEmptyElement(QStringLiteral("Layer"));
        xml.writeAttribute(QStringLiteral("Name"), lay.name());
        xml.writeAttribute(QStringLiteral("Type"), lay.type());
        if (!lay.reference().isEmpty()) {
            xml.writeAttribute(QStringLiteral("Reference"), lay.reference());
            if (!lay.referenceEdge().isEmpty())
                xml.writeAttribute(QStringLiteral("ReferenceEdge"), lay.referenceEdge());
        }
        xml.writeAttribute(QStringLiteral("Material"), lay.material());
        xml.writeAttribute(QStringLiteral("Layer"), QString::number(lay.layerNumber()));
        if (!lay.datatype().isEmpty())
            xml.writeAttribute(QStringLiteral("Datatype"), lay.datatype());
        xml.writeAttribute(QStringLiteral("Zmin"),
                           lay.zminRaw().isEmpty() ? QString::number(lay.zmin(), 'f', 4)
                                                   : lay.zminRaw());
        xml.writeAttribute(QStringLiteral("Zmax"),
                           lay.zmaxRaw().isEmpty() ? QString::number(lay.zmax(), 'f', 4)
                                                   : lay.zmaxRaw());
        if (!lay.priorityRaw().isEmpty())
            xml.writeAttribute(QStringLiteral("Priority"), lay.priorityRaw());
    }
    xml.writeEndElement();

    if (!m_derivedLayers.isEmpty()) {
        xml.writeStartElement(QStringLiteral("DerivedLayers"));
        for (const DerivedLayer &dl : m_derivedLayers) {
            xml.writeStartElement(QStringLiteral("DerivedLayer"));
            xml.writeAttribute(QStringLiteral("Name"), dl.name);
            xml.writeAttribute(QStringLiteral("Layer"), QString::number(dl.layerNumber));
            xml.writeAttribute(QStringLiteral("Operation"), dl.operation);
            if (!dl.sizeValue.isEmpty())
                xml.writeAttribute(QStringLiteral("Size"), dl.sizeValue);
            for (const DerivedOperand &op : dl.operands) {
                xml.writeEmptyElement(QStringLiteral("Operand"));
                xml.writeAttribute(QStringLiteral("Layer"), QString::number(op.layer));
                if (!op.datatype.isEmpty())
                    xml.writeAttribute(QStringLiteral("Datatype"), op.datatype);
            }
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }

    xml.writeEndElement(); // ELayers

    if (!m_thermalTables.isEmpty()) {
        xml.writeStartElement(QStringLiteral("Tables"));
        for (const ThermalTable &t : m_thermalTables) {
            xml.writeStartElement(QStringLiteral("Table"));
            xml.writeAttribute(QStringLiteral("Name"), t.name);
            for (const ThermalTablePoint &p : t.points) {
                xml.writeEmptyElement(QStringLiteral("Entry"));
                xml.writeAttribute(QStringLiteral("Temperature"), p.temperatureRaw);
                xml.writeAttribute(QStringLiteral("Value"), p.valueRaw);
            }
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }

    xml.writeEndElement(); // Stackup
    xml.writeEndDocument();
    return true;
}

bool Substrate::resolve(const QHash<QString, QVariant> &overrides, QString *error)
{
    QHash<QString, QVariant> vars;
    if (!resolveVariables(overrides, &vars, error))
        return false;
    return resolveGeometry(vars, error);
}

bool Substrate::resolveVariables(const QHash<QString, QVariant> &overrides,
                                 QHash<QString, QVariant> *outVars,
                                 QString *error)
{
    QHash<QString, QVariant> vars;

    // Seed with plain literals / overridden values first
    for (StackupVariable &v : m_variables) {
        if (overrides.contains(v.name)) {
            vars.insert(v.name, overrides.value(v.name));
            v.resolved = overrides.value(v.name).toString();
            continue;
        }
        if (!v.isComputed()) {
            if (v.type.compare(QLatin1String("string"), Qt::CaseInsensitive) == 0) {
                vars.insert(v.name, v.valueRaw);
                v.resolved = v.valueRaw;
            } else {
                bool ok = false;
                const double d = v.valueRaw.toDouble(&ok);
                if (ok) {
                    vars.insert(v.name, d);
                    v.resolved = QString::number(d);
                } else {
                    vars.insert(v.name, v.valueRaw);
                    v.resolved = v.valueRaw;
                }
            }
        }
    }

    // Resolve computed variables (multi-pass for dependency order)
    for (int pass = 0; pass < m_variables.size() + 2; ++pass) {
        bool progress = false;
        bool pending = false;
        for (StackupVariable &v : m_variables) {
            if (overrides.contains(v.name))
                continue;
            if (!v.isComputed())
                continue;
            if (vars.contains(v.name) && pass > 0)
                continue;

            QString err;
            const QVariant val = StackupExpr::eval(v.valueRaw, vars, &err);
            if (!err.isEmpty() || !val.isValid()) {
                pending = true;
                continue;
            }
            vars.insert(v.name, val);
            v.resolved = (val.type() == QVariant::String) ? val.toString()
                                                          : QString::number(val.toDouble());
            progress = true;
        }
        if (!pending)
            break;
        if (!progress) {
            if (error)
                *error = QStringLiteral("Failed to resolve stackup variables (cycle or unknown name)");
            return false;
        }
    }

    // schema 3.2: Allowed values (Min/Max/List), checked after resolve
    for (const StackupVariable &v : m_variables) {
        if (!v.hasAllowedValues() || !vars.contains(v.name))
            continue;
        const QVariant val = vars.value(v.name);
        if (!v.listRaw.trimmed().isEmpty()) {
            const QStringList allowed = v.listRaw.split(QLatin1Char(';'), Qt::SkipEmptyParts);
            const QString text = val.toString().trimmed();
            bool okNum = false;
            const double dVal = val.toDouble(&okNum);
            bool match = false;
            for (QString a : allowed) {
                a = a.trimmed();
                bool aOk = false;
                const double aNum = a.toDouble(&aOk);
                if (okNum && aOk) {
                    if (qFuzzyCompare(1.0 + dVal, 1.0 + aNum)) {
                        match = true;
                        break;
                    }
                } else if (text.compare(a, Qt::CaseSensitive) == 0) {
                    match = true;
                    break;
                }
            }
            if (!match) {
                if (error) {
                    *error = QStringLiteral("Variable \"%1\": value %2 is not allowed, it must be one of %3")
                                 .arg(v.name, text, allowed.join(QLatin1String(", ")));
                }
                return false;
            }
            continue;
        }

        auto evalBound = [&](const QString &raw, double *out) -> bool {
            if (raw.trimmed().isEmpty())
                return false;
            QString err;
            return StackupExpr::evalNumber(raw, vars, out, &err);
        };
        double minV = 0.0, maxV = 0.0;
        const bool hasMin = evalBound(v.minRaw, &minV);
        const bool hasMax = evalBound(v.maxRaw, &maxV);
        bool okNum = false;
        const double dVal = val.toDouble(&okNum);
        if (!okNum)
            continue;
        if (hasMin && dVal < minV) {
            if (error) {
                *error = QStringLiteral("Variable \"%1\": %2 is below its minimum %3")
                             .arg(v.name, QString::number(dVal), QString::number(minV));
            }
            return false;
        }
        if (hasMax && dVal > maxV) {
            if (error) {
                *error = QStringLiteral("Variable \"%1\": %2 is above its maximum %3")
                             .arg(v.name, QString::number(dVal), QString::number(maxV));
            }
            return false;
        }
    }

    *outVars = vars;
    return true;
}

bool Substrate::resolveGeometry(const QHash<QString, QVariant> &vars, QString *error)
{
    auto evalT = [&](const QString &raw, double *out) -> bool {
        QString err;
        if (!StackupExpr::evalNumber(raw.isEmpty() ? QStringLiteral("0") : raw, vars, out, &err)) {
            if (error)
                *error = err;
            return false;
        }
        return true;
    };

    // Substrate Offset may be a literal or "=expr" (e.g. "=substrate_thickness").
    {
        const QString raw = m_substrateOffsetRaw.isEmpty()
                                ? QString::number(m_substrateOffset)
                                : m_substrateOffsetRaw;
        double off = 0.0;
        if (!evalT(raw, &off))
            return false;
        m_substrateOffset = off;
    }

    // Resolve dielectric thicknesses / absolute Z
    for (Dielectric &d : m_dielectrics) {
        if (d.hasAbsoluteZ()) {
            double z0 = 0.0, z1 = 0.0;
            if (!evalT(d.zminRaw().isEmpty() ? QStringLiteral("0") : d.zminRaw(), &z0)
                || !evalT(d.zmaxRaw().isEmpty() ? QStringLiteral("0") : d.zmaxRaw(), &z1))
                return false;
            d.setResolvedZmin(z0);
            d.setResolvedZmax(z1);
            d.setThickness(z1 - z0);
        } else {
            double t = 0.0;
            if (!evalT(d.thicknessRaw().isEmpty() ? QString::number(d.thickness())
                                                  : d.thicknessRaw(),
                       &t))
                return false;
            d.setThickness(t);
        }
    }

    const bool hasDielectricRefs = std::any_of(
        m_dielectrics.begin(), m_dielectrics.end(),
        [](const Dielectric &d) { return !d.reference().isEmpty(); });
    const bool anyAbsoluteDiel = std::any_of(
        m_dielectrics.begin(), m_dielectrics.end(),
        [](const Dielectric &d) { return d.hasAbsoluteZ(); });

    QHash<QString, QPair<double, double>> dielBounds; // name -> (zmin,zmax)

    // Absolute-Z dielectrics already have resolved bounds
    for (Dielectric &d : m_dielectrics) {
        if (d.hasAbsoluteZ())
            dielBounds.insert(d.name(), qMakePair(d.resolvedZmin(), d.resolvedZmax()));
    }

    if (!hasDielectricRefs && !anyAbsoluteDiel) {
        // Legacy: reverse stack from bottom (after reversing file order which is top-first)
        QList<Dielectric> bottomUp = m_dielectrics;
        std::reverse(bottomUp.begin(), bottomUp.end());
        double z = -m_substrateOffset;
        for (Dielectric &d : bottomUp) {
            d.setResolvedZmin(z);
            d.setResolvedZmax(z + d.thickness());
            dielBounds.insert(d.name(), qMakePair(d.resolvedZmin(), d.resolvedZmax()));
            z += d.thickness();
        }
        // Write resolved values back into m_dielectrics by name
        for (Dielectric &d : m_dielectrics) {
            if (dielBounds.contains(d.name())) {
                d.setResolvedZmin(dielBounds.value(d.name()).first);
                d.setResolvedZmax(dielBounds.value(d.name()).second);
            }
        }
    } else if (hasDielectricRefs || anyAbsoluteDiel) {
        QSet<QString> placed;
        for (Dielectric &d : m_dielectrics) {
            if (d.hasAbsoluteZ())
                placed.insert(d.name());
        }
        for (int pass = 0; pass < m_dielectrics.size() + 2; ++pass) {
            bool progress = false;
            for (Dielectric &d : m_dielectrics) {
                if (placed.contains(d.name()))
                    continue;
                if (d.hasAbsoluteZ()) {
                    placed.insert(d.name());
                    progress = true;
                    continue;
                }

                if (d.reference().isEmpty()) {
                    // Same frame as the legacy branch: Layer Z values are relative to the
                    // substrate top (gds2palace adds Offset to the metals instead).
                    d.setResolvedZmin(-m_substrateOffset);
                    d.setResolvedZmax(-m_substrateOffset + d.thickness());
                    dielBounds.insert(d.name(), qMakePair(d.resolvedZmin(), d.resolvedZmax()));
                    placed.insert(d.name());
                    progress = true;
                    continue;
                }

                if (!dielBounds.contains(d.reference()))
                    continue;

                const auto ref = dielBounds.value(d.reference());
                const bool fromTop =
                    d.referenceEdge().compare(QLatin1String("Top"), Qt::CaseInsensitive) == 0;
                const double edge = fromTop ? ref.second : ref.first;
                d.setResolvedZmin(edge);
                d.setResolvedZmax(edge + d.thickness());
                dielBounds.insert(d.name(), qMakePair(d.resolvedZmin(), d.resolvedZmax()));
                placed.insert(d.name());
                progress = true;
            }
            if (placed.size() == m_dielectrics.size())
                break;
            if (!progress) {
                if (error)
                    *error = QStringLiteral("Failed to resolve dielectric Reference chain");
                return false;
            }
        }
    }

    // Also index layers already placed for layer-to-layer references
    QHash<QString, QPair<double, double>> layerBounds;

    const bool hasLayerRefs = std::any_of(
        m_layers.begin(), m_layers.end(),
        [](const Layer &l) { return !l.reference().isEmpty(); });

    auto edgeOf = [&](const QString &refName, const QString &edge, bool *ok) -> double {
        *ok = true;
        if (dielBounds.contains(refName)) {
            const auto b = dielBounds.value(refName);
            return edge.compare(QLatin1String("Top"), Qt::CaseInsensitive) == 0 ? b.second
                                                                               : b.first;
        }
        if (layerBounds.contains(refName)) {
            const auto b = layerBounds.value(refName);
            return edge.compare(QLatin1String("Top"), Qt::CaseInsensitive) == 0 ? b.second
                                                                               : b.first;
        }
        *ok = false;
        return 0.0;
    };

    if (!hasLayerRefs) {
        for (Layer &lay : m_layers) {
            double z0 = 0.0, z1 = 0.0;
            if (!evalT(lay.zminRaw(), &z0) || !evalT(lay.zmaxRaw(), &z1))
                return false;
            lay.setZmin(z0);
            lay.setZmax(z1);
            layerBounds.insert(lay.name(), qMakePair(z0, z1));
        }
    } else {
        QSet<QString> placed;
        for (int pass = 0; pass < m_layers.size() + 2; ++pass) {
            bool progress = false;
            for (Layer &lay : m_layers) {
                if (placed.contains(lay.name()))
                    continue;

                double off0 = 0.0, off1 = 0.0;
                if (!evalT(lay.zminRaw(), &off0) || !evalT(lay.zmaxRaw(), &off1))
                    return false;

                if (lay.reference().isEmpty()) {
                    lay.setZmin(off0);
                    lay.setZmax(off1);
                    layerBounds.insert(lay.name(), qMakePair(off0, off1));
                    placed.insert(lay.name());
                    progress = true;
                    continue;
                }

                bool ok = false;
                const double edge = edgeOf(lay.reference(),
                                           lay.referenceEdge().isEmpty()
                                               ? QStringLiteral("Top")
                                               : lay.referenceEdge(),
                                           &ok);
                if (!ok)
                    continue;

                lay.setZmin(edge + off0);
                lay.setZmax(edge + off1);
                layerBounds.insert(lay.name(), qMakePair(lay.zmin(), lay.zmax()));
                placed.insert(lay.name());
                progress = true;
            }
            if (placed.size() == m_layers.size())
                break;
            if (!progress) {
                if (error)
                    *error = QStringLiteral("Failed to resolve layer Reference chain");
                return false;
            }
        }
    }

    // Resolve material numeric fields that may be expressions
    for (Material &mat : m_materials) {
        double v = 0.0;
        if (!mat.permittivityRaw().isEmpty() && evalT(mat.permittivityRaw(), &v))
            mat.setPermittivity(v);
        if (!mat.lossTangentRaw().isEmpty() && evalT(mat.lossTangentRaw(), &v))
            mat.setLossTangent(v);
        if (!mat.conductivityRaw().isEmpty() && evalT(mat.conductivityRaw(), &v))
            mat.setConductivity(v);
    }

    return true;
}

const QList<StackupVariable> &Substrate::variables() const { return m_variables; }
QList<StackupVariable> &Substrate::variables() { return m_variables; }

const QList<Material> &Substrate::materials() const { return m_materials; }
QList<Material> &Substrate::materials() { return m_materials; }

const QList<Dielectric> &Substrate::dielectrics() const { return m_dielectrics; }
QList<Dielectric> &Substrate::dielectrics() { return m_dielectrics; }

const QList<Layer> &Substrate::layers() const { return m_layers; }
QList<Layer> &Substrate::layers() { return m_layers; }

const QList<DerivedLayer> &Substrate::derivedLayers() const { return m_derivedLayers; }
QList<DerivedLayer> &Substrate::derivedLayers() { return m_derivedLayers; }

const QList<ThermalTable> &Substrate::thermalTables() const { return m_thermalTables; }
QList<ThermalTable> &Substrate::thermalTables() { return m_thermalTables; }

double Substrate::substrateOffset() const { return m_substrateOffset; }
void Substrate::setSubstrateOffset(double offset)
{
    m_substrateOffset = offset;
    m_substrateOffsetRaw = QString::number(offset);
}

QString Substrate::substrateOffsetRaw() const { return m_substrateOffsetRaw; }
void Substrate::setSubstrateOffsetRaw(const QString &raw)
{
    m_substrateOffsetRaw = raw.trimmed();
    bool ok = false;
    const double d = m_substrateOffsetRaw.toDouble(&ok);
    m_substrateOffset = ok ? d : 0.0;
}

const QString &Substrate::schemaVersion() const { return m_schemaVersion; }
void Substrate::setSchemaVersion(const QString &v) { m_schemaVersion = v; }

const QString &Substrate::lengthUnit() const { return m_lengthUnit; }
void Substrate::setLengthUnit(const QString &u) { m_lengthUnit = u; }

const QString &Substrate::description() const { return m_description; }
void Substrate::setDescription(const QString &d) { m_description = d; }

/*!*******************************************************************************************************************
 * \brief Finds the thinnest dielectric of the resolved stackup: the smallest vertical gap between two layers that
 *        aren't dielectric (filled by the background dielectric, e.g. Metal5 → MIM in gds2palace stackups), or the
 *        thinnest Dielectric or layer of a dielectric material (e.g. MIM_DK in openEMS stackups).
 *        Layers that touch or overlap in z leave no gap. Call after resolve().
 * \return Thickness in µm (LengthUnit nm / mm / m converted) and the layer names; thicknessUm < 0 when there is none.
 **********************************************************************************************************************/
ThinDielectric Substrate::thinnestDielectric() const
{
    double toUm = 1.0;
    const QString unit = m_lengthUnit.trimmed().toLower();
    if (unit == QLatin1String("nm"))
        toUm = 1e-3;
    else if (unit == QLatin1String("mm"))
        toUm = 1e3;
    else if (unit == QLatin1String("m"))
        toUm = 1e6;

    QSet<QString> dielectricMaterials;
    for (const Material &mat : m_materials) {
        if (mat.type().compare(QLatin1String("Dielectric"), Qt::CaseInsensitive) == 0)
            dielectricMaterials.insert(mat.name());
    }

    ThinDielectric thinnest;
    auto consider = [&](double thickness, const QString &below, const QString &above) {
        if (thickness <= 1e-9)
            return;
        if (thinnest.thicknessUm < 0.0 || thickness * toUm < thinnest.thicknessUm) {
            thinnest.thicknessUm = thickness * toUm;
            thinnest.below = below;
            thinnest.above = above;
        }
    };

    for (const Dielectric &d : m_dielectrics)
        consider(d.thickness(), d.name(), QString());

    QList<const Layer *> solid;
    for (const Layer &lay : m_layers) {
        if (dielectricMaterials.contains(lay.material()))
            consider(lay.zmax() - lay.zmin(), lay.name(), QString());
        else
            solid << &lay;
    }

    for (const Layer *lower : solid) {
        const Layer *next = nullptr;
        for (const Layer *upper : solid) {
            if (upper->zmin() > lower->zmax() + 1e-9 && (!next || upper->zmin() < next->zmin()))
                next = upper;
        }
        // a layer spanning the gap (e.g. TopVia1 past the MIM) doesn't close it: it lies elsewhere in the layout
        if (next)
            consider(next->zmin() - lower->zmax(), lower->name(), next->name());
    }
    return thinnest;
}

QList<StackupVariable> Substrate::overridableVariables() const
{
    QList<StackupVariable> out;
    for (const StackupVariable &v : m_variables) {
        if (!v.isComputed())
            out << v;
    }
    return out;
}

QString Substrate::computeMinimumSchemaVersion() const
{
    bool needs32 = false;
    bool needs31 = !m_variables.isEmpty();
    bool needs30 = !m_derivedLayers.isEmpty();

    auto looksExpr = [](const QString &s) {
        return s.trimmed().startsWith(QLatin1Char('='));
    };

    for (const StackupVariable &v : m_variables) {
        if (v.hasAllowedValues() || !v.description.trimmed().isEmpty()
            || !v.stepRaw.trimmed().isEmpty())
            needs32 = true;
    }
    for (const Dielectric &d : m_dielectrics) {
        if (!d.reference().isEmpty())
            needs30 = true;
        if (looksExpr(d.thicknessRaw()) || looksExpr(d.zminRaw()) || looksExpr(d.zmaxRaw()))
            needs31 = true;
        if (!d.priorityRaw().isEmpty() || !d.boundaryDatatype().isEmpty())
            needs32 = true;
    }
    for (const Layer &l : m_layers) {
        if (!l.reference().isEmpty())
            needs30 = true;
        if (looksExpr(l.zminRaw()) || looksExpr(l.zmaxRaw()))
            needs31 = true;
        if (!l.datatype().isEmpty() || !l.priorityRaw().isEmpty())
            needs32 = true;
    }
    for (const Material &m : m_materials) {
        if (looksExpr(m.permittivityRaw()) || looksExpr(m.conductivityRaw())
            || looksExpr(m.lossTangentRaw()) || looksExpr(m.thermalConductivityTable())
            || looksExpr(m.thermalConductivityRaw()))
            needs31 = true;
        if (m.hasDirectionalThermal())
            needs32 = true;
    }
    for (const DerivedLayer &dl : m_derivedLayers) {
        for (const DerivedOperand &op : dl.operands) {
            if (!op.datatype.isEmpty())
                needs32 = true;
        }
    }

    if (needs32)
        return QStringLiteral("3.2");
    if (needs31)
        return QStringLiteral("3.1");
    if (needs30)
        return QStringLiteral("3.0");
    if (!m_schemaVersion.isEmpty())
        return m_schemaVersion;
    return QStringLiteral("2.0");
}
