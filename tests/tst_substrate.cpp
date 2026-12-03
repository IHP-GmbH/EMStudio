/************************************************************************
 *  EMStudio – GUI tool for setting up, running and analysing
 *  electromagnetic simulations with IHP PDKs.
 *
 *  Copyright (C) 2023–2026 IHP Authors
 ************************************************************************/

#include "tst_substrate.h"

#include <QtTest/QtTest>
#include <QFile>
#include <QTemporaryDir>
#include <QTextStream>

#include "substrate.h"

void SubstrateTest::parseGoldenXml_andResolve()
{
    const QString path = QFINDTESTDATA("golden/SG13G2_200um.xml");
    QVERIFY2(!path.isEmpty(), "golden/SG13G2_200um.xml not found");

    Substrate sub;
    QVERIFY(sub.parseXmlFile(path));
    QVERIFY(!sub.materials().isEmpty());
    QVERIFY(!sub.dielectrics().isEmpty());
    QVERIFY(!sub.layers().isEmpty());
    QCOMPARE(sub.substrateOffset(), 183.75);
    QCOMPARE(sub.lengthUnit(), QStringLiteral("um"));

    QString err;
    QVERIFY2(sub.resolve({}, &err), qPrintable(err));

    bool foundM1 = false;
    for (const Layer &lay : sub.layers()) {
        if (lay.name() != QLatin1String("Metal1"))
            continue;
        foundM1 = true;
        QCOMPARE(lay.zmin(), 1.04);
        QCOMPARE(lay.zmax(), 1.46);
    }
    QVERIFY(foundM1);
}

void SubstrateTest::writeRoundTrip_withThermalDerivedAndDescription()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("full_stack.xml"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        QTextStream out(&f);
        out << "<?xml version='1.0' encoding='UTF-8'?>\n"
            << "<Stackup schemaVersion=\"3.1\">\n"
            << "<!-- Created/modified using the XML Stackup Editor in EMStudio -->\n"
            << "<!-- ============================================================ -->\n"
            << "<!-- Round-trip description line 1 -->\n"
            << "<!-- line 2 -->\n"
            << "<!-- ============================================================ -->\n"
            << "  <Variables>\n"
            << "    <Variable Name=\"t_sub\" Value=\"100\" />\n"
            << "    <Variable Name=\"t_ox\" Value=\"=t_sub/10\" />\n"
            << "    <Variable Name=\"label\" Value=\"demo\" Type=\"string\" />\n"
            << "  </Variables>\n"
            << "  <Materials>\n"
            << "    <Material Name=\"Si\" Type=\"Semiconductor\" Permittivity=\"11.9\" "
               "Conductivity=\"2\" ThermalConductivity=\"=150\" "
               "ThermalConductivityTable=\"kSi\" Color=\"01e0ff\"/>\n"
            << "    <Material Name=\"Metal\" Type=\"Conductor\" Conductivity=\"1e7\" Color=\"ff0000\"/>\n"
            << "  </Materials>\n"
            << "  <ELayers LengthUnit=\"um\">\n"
            << "    <Dielectrics>\n"
            << "      <Dielectric Name=\"Ox\" Material=\"Si\" Thickness=\"=t_ox\" />\n"
            << "      <Dielectric Name=\"Sub\" Material=\"Si\" Thickness=\"=t_sub\" />\n"
            << "    </Dielectrics>\n"
            << "    <Layers>\n"
            << "      <Substrate Offset=\"=t_sub\" />\n"
            << "      <Layer Name=\"M1\" Type=\"conductor\" Material=\"Metal\" Layer=\"1\" "
               "Zmin=\"0\" Zmax=\"1\" />\n"
            << "      <Layer Name=\"M2\" Type=\"conductor\" Material=\"Metal\" Layer=\"2\" "
               "Reference=\"M1\" ReferenceEdge=\"top\" Zmin=\"0.5\" Zmax=\"1.5\" />\n"
            << "    </Layers>\n"
            << "    <DerivedLayers>\n"
            << "      <DerivedLayer Name=\"OR12\" Layer=\"99\" Operation=\"OR\">\n"
            << "        <Operand Layer=\"1\" />\n"
            << "        <Operand Layer=\"2\" />\n"
            << "      </DerivedLayer>\n"
            << "      <DerivedLayer Name=\"SZ\" Layer=\"100\" Operation=\"SIZE\" Size=\"0.1\">\n"
            << "        <Operand Layer=\"1\" />\n"
            << "      </DerivedLayer>\n"
            << "    </DerivedLayers>\n"
            << "  </ELayers>\n"
            << "  <Tables>\n"
            << "    <Table Name=\"kSi\">\n"
            << "      <Entry Temperature=\"300\" Value=\"148\" />\n"
            << "      <Entry Temperature=\"400\" Value=\"110\" />\n"
            << "    </Table>\n"
            << "  </Tables>\n"
            << "</Stackup>\n";
    }

    Substrate sub;
    QVERIFY2(sub.parseXmlFile(path), "parse failed");
    QVERIFY(sub.description().contains(QStringLiteral("Round-trip")));
    QCOMPARE(sub.variables().size(), 3);
    QCOMPARE(sub.derivedLayers().size(), 2);
    QCOMPARE(sub.thermalTables().size(), 1);
    QCOMPARE(sub.thermalTables().at(0).points.size(), 2);
    QCOMPARE(sub.substrateOffset(), 100.0);
    QCOMPARE(sub.computeMinimumSchemaVersion(), QStringLiteral("3.1"));

    const QList<StackupVariable> overs = sub.overridableVariables();
    QVERIFY(overs.size() >= 2); // t_sub + label (not computed)

    const QString outPath = dir.filePath(QStringLiteral("rewritten.xml"));
    sub.setDescription(QStringLiteral("Saved by test"));
    QVERIFY(sub.writeXmlFile(outPath));

    Substrate again;
    QVERIFY(again.parseXmlFile(outPath));
    QCOMPARE(again.derivedLayers().size(), 2);
    QCOMPARE(again.thermalTables().at(0).name, QStringLiteral("kSi"));
    QCOMPARE(again.description(), QStringLiteral("Saved by test"));
    QCOMPARE(again.substrateOffsetRaw(), QStringLiteral("=t_sub"));
}

void SubstrateTest::resolve_overridesComputedVariables()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("ovr.xml"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        QTextStream(&f)
            << "<Stackup schemaVersion=\"3.1\">\n"
            << "  <Variables>\n"
            << "    <Variable Name=\"base\" Value=\"10\" />\n"
            << "    <Variable Name=\"thick\" Value=\"=base*2\" />\n"
            << "  </Variables>\n"
            << "  <Materials><Material Name=\"Si\" Type=\"Dielectric\" Color=\"ffffff\"/></Materials>\n"
            << "  <ELayers LengthUnit=\"um\">\n"
            << "    <Dielectrics>\n"
            << "      <Dielectric Name=\"D\" Material=\"Si\" Thickness=\"=thick\" />\n"
            << "    </Dielectrics>\n"
            << "    <Layers/>\n"
            << "  </ELayers>\n"
            << "</Stackup>\n";
    }

    Substrate sub;
    QVERIFY(sub.parseXmlFile(path));
    QCOMPARE(sub.dielectrics().first().thickness(), 20.0);

    QHash<QString, QVariant> ovr;
    ovr.insert(QStringLiteral("base"), 7.0);
    QString err;
    QVERIFY2(sub.resolve(ovr, &err), qPrintable(err));
    QCOMPARE(sub.dielectrics().first().thickness(), 14.0);
}

void SubstrateTest::computeMinimumSchemaVersion_detectsFeatures()
{
    Substrate plain;
    plain.setSchemaVersion(QStringLiteral("2.0"));
    QCOMPARE(plain.computeMinimumSchemaVersion(), QStringLiteral("2.0"));

    DerivedLayer dl;
    dl.name = QStringLiteral("X");
    dl.operation = QStringLiteral("OR");
    plain.derivedLayers().append(dl);
    QCOMPARE(plain.computeMinimumSchemaVersion(), QStringLiteral("3.0"));
}

void SubstrateTest::parseMissingFile_fails()
{
    Substrate sub;
    QVERIFY(!sub.parseXmlFile(QStringLiteral("Z:/missing/stackup.xml")));
    QVERIFY(!sub.writeXmlFile(QStringLiteral("Z:/missing/dir/out.xml")));
}

void SubstrateTest::resolve_dielectricAndLayerReferences()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("refs.xml"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        QTextStream(&f)
            << "<Stackup schemaVersion=\"3.0\">\n"
            << "  <Materials>\n"
            << "    <Material Name=\"Si\" Type=\"Dielectric\" Color=\"ffffff\"/>\n"
            << "    <Material Name=\"Met\" Type=\"Conductor\" Color=\"ff0000\"/>\n"
            << "  </Materials>\n"
            << "  <ELayers LengthUnit=\"um\">\n"
            << "    <Dielectrics>\n"
            << "      <Dielectric Name=\"Base\" Material=\"Si\" Thickness=\"10\" />\n"
            << "      <Dielectric Name=\"TopD\" Material=\"Si\" Thickness=\"5\" "
               "Reference=\"Base\" ReferenceEdge=\"Top\" />\n"
            << "    </Dielectrics>\n"
            << "    <Layers>\n"
            << "      <Layer Name=\"M1\" Type=\"conductor\" Material=\"Met\" Layer=\"1\" "
               "Zmin=\"0\" Zmax=\"1\" />\n"
            << "      <Layer Name=\"M2\" Type=\"conductor\" Material=\"Met\" Layer=\"2\" "
               "Reference=\"M1\" ReferenceEdge=\"top\" Zmin=\"0.2\" Zmax=\"1.2\" />\n"
            << "    </Layers>\n"
            << "  </ELayers>\n"
            << "</Stackup>\n";
    }

    Substrate sub;
    QVERIFY(sub.parseXmlFile(path));
    QString err;
    QVERIFY2(sub.resolve({}, &err), qPrintable(err));

    bool foundTopD = false;
    for (const Dielectric &d : sub.dielectrics()) {
        if (d.name() != QLatin1String("TopD"))
            continue;
        foundTopD = true;
        QCOMPARE(d.resolvedZmin(), 10.0);
        QCOMPARE(d.resolvedZmax(), 15.0);
    }
    QVERIFY(foundTopD);

    bool foundM2 = false;
    for (const Layer &lay : sub.layers()) {
        if (lay.name() != QLatin1String("M2"))
            continue;
        foundM2 = true;
        QCOMPARE(lay.zmin(), 1.2);  // M1 top (1.0) + 0.2
        QCOMPARE(lay.zmax(), 2.2);  // M1 top + 1.2
    }
    QVERIFY(foundM2);
    QCOMPARE(sub.computeMinimumSchemaVersion(), QStringLiteral("3.0"));
}

void SubstrateTest::resolve_dielectricReferencesApplySubstrateOffset()
{
    // Reference-chained dielectrics must use the same frame as legacy stacking:
    // Layer Z is relative to the substrate top, so the substrate sits at -Offset.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("refs_offset.xml"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        QTextStream(&f)
            << "<Stackup schemaVersion=\"3.0\">\n"
            << "  <Materials>\n"
            << "    <Material Name=\"Si\" Type=\"Dielectric\" Color=\"ffffff\"/>\n"
            << "    <Material Name=\"Met\" Type=\"Conductor\" Color=\"ff0000\"/>\n"
            << "  </Materials>\n"
            << "  <ELayers LengthUnit=\"um\">\n"
            << "    <Dielectrics>\n"
            << "      <Dielectric Name=\"Ox\" Material=\"Si\" Thickness=\"12\" "
               "Reference=\"Sub\" ReferenceEdge=\"Top\" />\n"
            << "      <Dielectric Name=\"Sub\" Material=\"Si\" Thickness=\"250\" />\n"
            << "    </Dielectrics>\n"
            << "    <Layers>\n"
            << "      <Substrate Offset=\"250\" />\n"
            << "      <Layer Name=\"M1\" Type=\"conductor\" Material=\"Met\" Layer=\"1\" "
               "Zmin=\"0.6\" Zmax=\"1.0\" />\n"
            << "    </Layers>\n"
            << "  </ELayers>\n"
            << "</Stackup>\n";
    }

    Substrate sub;
    QVERIFY(sub.parseXmlFile(path));
    QString err;
    QVERIFY2(sub.resolve({}, &err), qPrintable(err));

    int found = 0;
    for (const Dielectric &d : sub.dielectrics()) {
        if (d.name() == QLatin1String("Sub")) {
            QCOMPARE(d.resolvedZmin(), -250.0);
            QCOMPARE(d.resolvedZmax(), 0.0);
            ++found;
        } else if (d.name() == QLatin1String("Ox")) {
            QCOMPARE(d.resolvedZmin(), 0.0);
            QCOMPARE(d.resolvedZmax(), 12.0);
            ++found;
        }
    }
    QCOMPARE(found, 2);
}

/*!*******************************************************************************************************************
 * \brief thinnestDielectric finds the gap between two metals (gds2palace: MIM 0.0243 µm above Metal5) and the
 *        thickness of a layer made of a dielectric material (openEMS: MIM_DK, 0.1 µm); a via spanning the gap
 *        doesn't close it.
 **********************************************************************************************************************/
void SubstrateTest::thinnestDielectric_findsMetalGapAndDielectricLayer()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto write = [&](const QString &name, const QString &layers) {
        const QString path = dir.filePath(name);
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
            return QString();
        QTextStream(&f)
            << "<Stackup schemaVersion=\"3.0\">\n"
            << "  <Materials>\n"
            << "    <Material Name=\"Ox\" Type=\"Dielectric\" Color=\"ffffff\"/>\n"
            << "    <Material Name=\"Met\" Type=\"Conductor\" Color=\"ff0000\"/>\n"
            << "  </Materials>\n"
            << "  <ELayers LengthUnit=\"um\">\n"
            << "    <Dielectrics>\n"
            << "      <Dielectric Name=\"Oxide\" Material=\"Ox\" Thickness=\"10\" />\n"
            << "    </Dielectrics>\n"
            << "    <Layers>\n"
            << layers
            << "    </Layers>\n"
            << "  </ELayers>\n"
            << "</Stackup>\n";
        return path;
    };

    // gds2palace style: the MIM 0.0243 µm above Metal5, TopVia1 from Metal5 past the MIM to TopMetal1
    const QString palace = write(QStringLiteral("palace.xml"),
        QStringLiteral("      <Layer Name=\"Metal5\" Type=\"conductor\" Material=\"Met\" Layer=\"67\" "
                       "Zmin=\"4.1\" Zmax=\"4.59\" />\n"
                       "      <Layer Name=\"MIM\" Type=\"conductor\" Material=\"Met\" Layer=\"36\" "
                       "Reference=\"Metal5\" ReferenceEdge=\"Top\" Zmin=\"0.0243\" Zmax=\"0.174\" />\n"
                       "      <Layer Name=\"TopVia1\" Type=\"via\" Material=\"Met\" Layer=\"125\" "
                       "Zmin=\"4.59\" Zmax=\"5.44\" />\n"
                       "      <Layer Name=\"TopMetal1\" Type=\"conductor\" Material=\"Met\" Layer=\"126\" "
                       "Zmin=\"5.44\" Zmax=\"7.44\" />\n"));
    QVERIFY(!palace.isEmpty());
    Substrate sub;
    QVERIFY(sub.parseXmlFile(palace));
    QString err;
    QVERIFY2(sub.resolve({}, &err), qPrintable(err));
    ThinDielectric thin = sub.thinnestDielectric();
    QVERIFY(qAbs(thin.thicknessUm - 0.0243) < 1e-9);
    QCOMPARE(thin.below, QStringLiteral("Metal5"));
    QCOMPARE(thin.above, QStringLiteral("MIM"));

    // openEMS style: a 0.1 µm MIM_DK layer of dielectric material between Metal5 and the MIM
    const QString openems = write(QStringLiteral("openems.xml"),
        QStringLiteral("      <Layer Name=\"Metal5\" Type=\"conductor\" Material=\"Met\" Layer=\"67\" "
                       "Zmin=\"4.1\" Zmax=\"5.58\" />\n"
                       "      <Layer Name=\"MIM_DK\" Type=\"conductor\" Material=\"Ox\" Layer=\"36\" "
                       "Zmin=\"5.58\" Zmax=\"5.68\" />\n"
                       "      <Layer Name=\"MIM\" Type=\"conductor\" Material=\"Met\" Layer=\"36\" "
                       "Zmin=\"5.68\" Zmax=\"6.43\" />\n"));
    QVERIFY(!openems.isEmpty());
    Substrate sub2;
    QVERIFY(sub2.parseXmlFile(openems));
    QVERIFY2(sub2.resolve({}, &err), qPrintable(err));
    thin = sub2.thinnestDielectric();
    QVERIFY(qAbs(thin.thicknessUm - 0.1) < 1e-9);
    QVERIFY(thin.below == QLatin1String("MIM_DK") || thin.above == QLatin1String("MIM"));
}
void SubstrateTest::schema32_priorityDirectionalAndAllowedValues()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("s32.xml"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
        QTextStream(&f)
            << "<Stackup schemaVersion=\"3.2\">\n"
            << "  <Variables>\n"
            << "    <Variable Name=\"die_thickness\" Value=\"200\" Min=\"0\" Description=\"die um\" />\n"
            << "    <Variable Name=\"mold_thickness\" Value=\"400\" Min=\"=die_thickness\" />\n"
            << "  </Variables>\n"
            << "  <Materials>\n"
            << "    <Material Name=\"Mold\" Type=\"Dielectric\" ThermalConductivity=\"1.0\" Color=\"a0a0a0\"/>\n"
            << "    <Material Name=\"Laminate\" Type=\"Dielectric\" "
               "ThermalConductivity.xy=\"1.0\" ThermalConductivity.z=\"0.3\" Color=\"b5d68c\"/>\n"
            << "    <Material Name=\"Met\" Type=\"Conductor\" Color=\"ff0000\"/>\n"
            << "  </Materials>\n"
            << "  <ELayers LengthUnit=\"um\">\n"
            << "    <Dielectrics>\n"
            << "      <Dielectric Name=\"Mold\" Material=\"Mold\" Zmin=\"0\" Zmax=\"=mold_thickness\" "
               "Boundary=\"301\" Priority=\"-1\" />\n"
            << "      <Dielectric Name=\"Die\" Material=\"Laminate\" Zmin=\"0\" Zmax=\"=die_thickness\" "
               "Boundary=\"302\" />\n"
            << "    </Dielectrics>\n"
            << "    <Layers>\n"
            << "      <Layer Name=\"Hot\" Type=\"conductor\" Material=\"Met\" Layer=\"310\" Datatype=\"20\" "
               "Zmin=\"0\" Zmax=\"1\" Priority=\"1\" />\n"
            << "    </Layers>\n"
            << "    <DerivedLayers>\n"
            << "      <DerivedLayer Name=\"OR12\" Layer=\"99\" Operation=\"OR\">\n"
            << "        <Operand Layer=\"68\" Datatype=\"20\"/>\n"
            << "        <Operand Layer=\"69\"/>\n"
            << "      </DerivedLayer>\n"
            << "    </DerivedLayers>\n"
            << "  </ELayers>\n"
            << "</Stackup>\n";
    }

    Substrate sub;
    QVERIFY2(sub.parseXmlFile(path), "parse 3.2 failed");
    QCOMPARE(sub.computeMinimumSchemaVersion(), QStringLiteral("3.2"));
    QCOMPARE(sub.materials().at(1).thermalConductivityXyRaw(), QStringLiteral("1.0"));
    QCOMPARE(sub.materials().at(1).thermalConductivityZRaw(), QStringLiteral("0.3"));
    QCOMPARE(sub.dielectrics().at(0).priorityRaw(), QStringLiteral("-1"));
    QCOMPARE(sub.dielectrics().at(0).boundary(), QStringLiteral("301"));
    QVERIFY(sub.dielectrics().at(0).hasAbsoluteZ());
    QCOMPARE(sub.layers().at(0).datatype(), QStringLiteral("20"));
    QCOMPARE(sub.layers().at(0).priorityRaw(), QStringLiteral("1"));
    QCOMPARE(sub.derivedLayers().at(0).operands.size(), 2);
    QCOMPARE(sub.derivedLayers().at(0).operands.at(0).datatype, QStringLiteral("20"));
    QCOMPARE(sub.variables().at(0).minRaw(), QStringLiteral("0"));
    QCOMPARE(sub.variables().at(0).description, QStringLiteral("die um"));

    QString err;
    QVERIFY2(sub.resolve({}, &err), qPrintable(err));
    QCOMPARE(sub.dielectrics().at(0).resolvedZmax(), 400.0);

    const QString outPath = dir.filePath(QStringLiteral("s32_out.xml"));
    QVERIFY(sub.writeXmlFile(outPath));

    // Override below Min of mold (=die) must fail
    QVERIFY(!sub.resolve({{QStringLiteral("mold_thickness"), 150}}, &err));
    QVERIFY(err.contains(QStringLiteral("mold_thickness")));
    Substrate again;
    QVERIFY(again.parseXmlFile(outPath));
    QCOMPARE(again.computeMinimumSchemaVersion(), QStringLiteral("3.2"));
    QCOMPARE(again.materials().at(1).thermalConductivityXyRaw(), QStringLiteral("1.0"));
    QCOMPARE(again.derivedLayers().at(0).operands.at(0).datatype, QStringLiteral("20"));
    QFile out(outPath);
    QVERIFY(out.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString xml = QString::fromUtf8(out.readAll());
    QVERIFY(xml.contains(QStringLiteral("ThermalConductivity.xy")));
    QVERIFY(xml.contains(QStringLiteral("Datatype=\"20\"")));
    QVERIFY(xml.contains(QStringLiteral("Priority=\"-1\"")));
}
