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

#include <QDir>
#include <QMap>
#include <QDebug>
#include <QString>
#include <QProcess>
#include <QVariant>
#include <QFileInfo>
#include <QVBoxLayout>

#include "extension/variantmanager.h"
#include "extension/variantfactory.h"

#include "QtPropertyBrowser/qtvariantproperty.h"
#include "QtPropertyBrowser/qttreepropertybrowser.h"

#include "wslHelper.h"
#include "preferences.h"
#include "ui_preferences.h"

/*!*******************************************************************************************************************
 * \brief Constructs the Preferences dialog and initializes the settings panel.
 *
 * \param preferences A reference to the application's preferences map to be modified by the dialog.
 * \param parent      Pointer to the parent widget, typically the main window.
 **********************************************************************************************************************/
Preferences::Preferences(QMap<QString, QVariant> &preferences, QWidget *parent)
    : QDialog(parent)
    , m_ui(new Ui::Preferences)
    , m_preferences(preferences)
{
    m_ui->setupUi(this);
    setupPreferencesPanel();
    setWindowTitle("Preferences");
}

/*!*******************************************************************************************************************
 * \brief Destructor for the Preferences dialog. Cleans up the UI.
 **********************************************************************************************************************/
Preferences::~Preferences()
{
    delete m_ui;
}

/*!*******************************************************************************************************************
 * \brief Closes the Preferences dialog without applying any changes.
 **********************************************************************************************************************/
void Preferences::on_btnCancel_clicked()
{
    close();
}

/*!*******************************************************************************************************************
 * \brief Builds the Preferences property browser UI and initializes all configuration fields.
 *
 * Creates a QtTreePropertyBrowser with a custom VariantManager/VariantFactory and populates it with
 * grouped settings:
 *  - EMStudio: paths to model templates shipped with (or used by) the application.
 *  - OpenEMS: Python executable and OpenEMS install root.
 *  - Palace: WSL Python, run mode (executable vs. script) and corresponding path.
 *  - Elmer: path to ElmerSolver executable.
 *  - KLayout: executable path and optional launch options.
 *
 * For MODEL_TEMPLATES_DIR the function attempts the following initialization order:
 *  1) Use saved value from \c m_preferences if it points to a folder containing required templates.
 *  2) Otherwise, fallback to "<applicationDir>/scripts" if it exists and contains templates.
 *  3) Otherwise, leave the field empty.
 *
 * Field hints (WhatsThis/tooltips) are provided to help the user understand expected values.
 **********************************************************************************************************************/
void Preferences::setupPreferencesPanel()
{
    m_propertyBrowser = new QtTreePropertyBrowser(this);
    m_variantManager  = new VariantManager(m_propertyBrowser);

    m_propertyBrowser->setResizeMode(QtTreePropertyBrowser::ResizeToContents);
    m_propertyBrowser->setPropertiesWithoutValueMarked(true);
    m_propertyBrowser->setHeaderVisible(false);

    QVBoxLayout *layout = new QVBoxLayout(m_ui->wgtPreferences);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_propertyBrowser);

    QtVariantEditorFactory *factory = new VariantFactory();
    m_propertyBrowser->setFactoryForManager(m_variantManager, factory);

    // -------------------------------------------------------------------------------------------------------------
    // EMStudio
    // -------------------------------------------------------------------------------------------------------------
    QtVariantProperty *emstudioGroup =
        m_variantManager->addProperty(QtVariantPropertyManager::groupTypeId(), tr("EMStudio"));

    QtVariantProperty *tmplDirProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(), QLatin1String("MODEL_TEMPLATES_DIR"));
    tmplDirProp->setWhatsThis("folder");
    tmplDirProp->setToolTip(tr("Folder containing EMStudio Python model templates.\n\n"
                               "Expected files:\n"
                               "  - palace_model.py\n"
                               "  - openems_model.py\n\n"
                               "If empty, EMStudio will try to use the templates shipped with the application "
                               "(<app>/scripts)."));

    auto dirLooksValid = [](const QString& p) -> bool {
        const QString pp = p.trimmed();
        if (pp.isEmpty()) return false;

        QDir d(pp);
        if (!d.exists()) return false;

        return QFileInfo(d.filePath(QStringLiteral("palace_model.py"))).exists() &&
               QFileInfo(d.filePath(QStringLiteral("openems_model.py"))).exists();
    };

    QString tmplDir = m_preferences.value(QStringLiteral("MODEL_TEMPLATES_DIR")).toString().trimmed();

    if (!dirLooksValid(tmplDir)) {
        const QString appLoc    = QCoreApplication::applicationDirPath();
        const QString scriptsDir = QDir(appLoc).filePath(QStringLiteral("scripts"));
        if (dirLooksValid(scriptsDir))
            tmplDir = scriptsDir;
        else
            tmplDir.clear();
    }

    tmplDirProp->setValue(QDir::toNativeSeparators(tmplDir));
    emstudioGroup->addSubProperty(tmplDirProp);

    // Stackup file dialog start folders: FDTD (openEMS) and FEM (Palace, Elmer) stackups differ.
    const QList<QPair<QString, QString>> stackupDirs = {
        {QStringLiteral("STACKUP_DIR_OPENEMS"), tr("OpenEMS (FDTD)")},
        {QStringLiteral("STACKUP_DIR_FEM"), tr("Palace, Elmer EM and Elmer Thermal (FEM)")}};
    for (const auto &sd : stackupDirs) {
        QtVariantProperty *prop = m_variantManager->addProperty(VariantManager::filePathTypeId(), sd.first);
        prop->setWhatsThis("folder");
        prop->setToolTip(tr("Folder where the XML stackup file dialog (Substrate tab) starts for %1 models.\n\n"
                            "If empty or not an existing folder, the dialog starts in the folder of the\n"
                            "last stackup file used, else in your home folder.").arg(sd.second));
        prop->setValue(m_preferences.value(sd.first).toString());
        emstudioGroup->addSubProperty(prop);
    }

    m_propertyBrowser->addProperty(emstudioGroup);

    // -------------------------------------------------------------------------------------------------------------
    // Assistant (LLM agent)
    // -------------------------------------------------------------------------------------------------------------
    QtVariantProperty *assistantGroup =
        m_variantManager->addProperty(QtVariantPropertyManager::groupTypeId(), tr("Assistant"));

    QtVariantProperty *assistantBaseUrlProp =
        m_variantManager->addProperty(QVariant::String, QLatin1String("ASSISTANT_BASE_URL"));
    assistantBaseUrlProp->setToolTip(tr(
        "OpenAI-compatible Chat Completions base URL.\n\n"
        "Examples:\n"
        "  - https://api.openai.com/v1\n"
        "  - http://localhost:11434/v1   (Ollama)\n"
        "  - http://127.0.0.1:1234/v1    (LM Studio)\n\n"
        "Leave empty to use the keyword-only Assistant (no LLM)."));
    assistantBaseUrlProp->setValue(
        m_preferences.value(QStringLiteral("ASSISTANT_BASE_URL"),
                            QStringLiteral("https://api.openai.com/v1")).toString());
    assistantGroup->addSubProperty(assistantBaseUrlProp);

    QtVariantProperty *assistantModelProp =
        m_variantManager->addProperty(QVariant::String, QLatin1String("ASSISTANT_MODEL"));
    assistantModelProp->setToolTip(tr(
        "Chat model id.\n\n"
        "Examples:\n"
        "  - gpt-4o-mini\n"
        "  - gpt-4o\n"
        "  - llama3.1  (Ollama)\n"
        "  - qwen2.5-coder"));
    assistantModelProp->setValue(
        m_preferences.value(QStringLiteral("ASSISTANT_MODEL"),
                            QStringLiteral("gpt-4o-mini")).toString());
    assistantGroup->addSubProperty(assistantModelProp);

    QtVariantProperty *assistantKeyProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(),
                                      QLatin1String("ASSISTANT_API_KEY"));
    assistantKeyProp->setWhatsThis(QStringLiteral("password"));
    assistantKeyProp->setToolTip(tr(
        "API key for the LLM provider (Bearer token).\n"
        "Required for OpenAI / cloud APIs. Optional for local Ollama / LM Studio.\n\n"
        "Shown masked in Preferences. Stored encrypted with Windows DPAPI "
        "(current user only) — never written to settings in cleartext."));
    assistantKeyProp->setValue(
        m_preferences.value(QStringLiteral("ASSISTANT_API_KEY"), QString()).toString());
    assistantGroup->addSubProperty(assistantKeyProp);

    m_propertyBrowser->addProperty(assistantGroup);

    // -------------------------------------------------------------------------------------------------------------
    // OpenEMS
    // -------------------------------------------------------------------------------------------------------------
    QtVariantProperty *openemsGroup =
        m_variantManager->addProperty(QtVariantPropertyManager::groupTypeId(), tr("OpenEMS"));

    QtVariantProperty *pythonPathProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(), QLatin1String("Python Path"));
    pythonPathProp->setWhatsThis("file");
    pythonPathProp->setToolTip(tr("Path to the Python executable used to run OpenEMS models.\n"
                                  "Examples:\n"
                                  "  - C:\\\\Python311\\\\python.exe\n"
                                  "  - /usr/bin/python3"));
    pythonPathProp->setValue(m_preferences.value(QStringLiteral("Python Path"), QString()));
    openemsGroup->addSubProperty(pythonPathProp);

    QtVariantProperty *openemsInstallProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(),
                                      QLatin1String("OPENEMS_INSTALL_PATH"));
    openemsInstallProp->setWhatsThis("folder");
    openemsInstallProp->setToolTip(tr("Directory that contains the openEMS executable "
                                      "(openEMS.exe / openEMS).\n"
                                      "Used to prepend that folder to PATH when launching models.\n"
                                      "Examples:\n"
                                      "  - C:\\\\Work\\\\OpenEMS\\\\openEMS\n"
                                      "  - /usr/local"));
    openemsInstallProp->setValue(m_preferences.value(QStringLiteral("OPENEMS_INSTALL_PATH"), QString()));
    openemsGroup->addSubProperty(openemsInstallProp);

    // -------------------------------------------------------------------------------------------------------------
    // Palace
    // -------------------------------------------------------------------------------------------------------------
    QtVariantProperty *palaceGroup =
        m_variantManager->addProperty(QtVariantPropertyManager::groupTypeId(), tr("Palace"));

    QtVariantProperty *pythonWslPathProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(), QLatin1String("PALACE_PYTHON"));
    pythonWslPathProp->setWhatsThis("file");
#ifdef Q_OS_WIN
    pythonWslPathProp->setToolTip(tr(
        "Windows Python used for gds2palace (mesh / config.json).\n"
        "Must have gds2palace installed. WSL paths (/home/...) are ignored;\n"
        "the Palace solver itself still runs in WSL.\n"
        "Examples:\n"
        "  - C:\\\\Users\\\\…\\\\python.exe\n"
        "  - py (via PATH)\n\n"
        "If empty or WSL-only, EMStudio falls back to ELMER_PYTHON / Python Path."));
#else
    pythonWslPathProp->setToolTip(tr(
        "Python executable used for Palace / gds2palace preprocessing.\n"
        "Example:\n"
        "  - /usr/bin/python3"));
#endif
    pythonWslPathProp->setValue(m_preferences.value(QStringLiteral("PALACE_PYTHON"), QString()));
    palaceGroup->addSubProperty(pythonWslPathProp);

#ifdef Q_OS_WIN
    QtVariantProperty *wslDistroProp =
        m_variantManager->addProperty(QtVariantPropertyManager::enumTypeId(),
                                      QLatin1String("WSL_DISTRO"));

    wslDistroProp->setToolTip(tr("WSL distribution used for Palace checks and commands.\n\n"
                                 "EMStudio will pass \"wsl.exe -d <distro>\".\n"
                                 "If empty, the default WSL distro will be used."));

    QStringList distros = listWslDistrosFromSystem(); // uses: wsl.exe -l -v (parsed)
    distros.removeDuplicates();

    QString savedDistro = m_preferences.value(QStringLiteral("WSL_DISTRO")).toString().trimmed();

    bool okNum = false;
    const int savedIdx = savedDistro.toInt(&okNum);
    if (okNum && savedIdx >= 0 && savedIdx < distros.size()) {
        savedDistro = distros.at(savedIdx).trimmed();
    }

    if (distros.isEmpty()) {
        distros << QStringLiteral("No WSL distros found");
        wslDistroProp->setEnabled(false);
    }

    if (!savedDistro.isEmpty() && !distros.contains(savedDistro)) {
        distros << savedDistro;
    }

    wslDistroProp->setAttribute(QStringLiteral("enumNames"), distros);

    int idx = 0;
    if (!savedDistro.isEmpty()) {
        const int found = distros.indexOf(savedDistro);
        if (found >= 0)
            idx = found;
    }

    wslDistroProp->setValue(idx);
    palaceGroup->addSubProperty(wslDistroProp);
#endif

    m_palaceRunModeProp =
        m_variantManager->addProperty(QtVariantPropertyManager::enumTypeId(), QLatin1String("PALACE_RUN_MODE"));
    m_palaceRunModeProp->setToolTip(tr("Select how Palace should be launched:\n"
                                       "  - Executable: run Palace from PALACE_INSTALL_PATH/bin/palace\n"
                                       "  - Script: run a custom launcher script specified by PALACE_RUN_SCRIPT"));
    {
        QStringList modes;
        modes << tr("Executable") << tr("Script");
        m_palaceRunModeProp->setAttribute(QStringLiteral("enumNames"), modes);
        m_palaceRunModeProp->setValue(m_preferences.value(QStringLiteral("PALACE_RUN_MODE"), 0));
    }
    palaceGroup->addSubProperty(m_palaceRunModeProp);

    m_palaceInstallPathProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(), QLatin1String("PALACE_INSTALL_PATH"));
    m_palaceInstallPathProp->setWhatsThis("folder");
    m_palaceInstallPathProp->setToolTip(tr("Palace installation root folder.\n\n"
                                           "Used when PALACE_RUN_MODE is set to 'Executable'.\n"
                                           "Expected executable: <path>\n"
                                           "EMStudio will automatically append the required sub-path "
                                           "(e.g. bin/palace)."));
    m_palaceInstallPathProp->setValue(m_preferences.value(QStringLiteral("PALACE_INSTALL_PATH"), QString()));
    palaceGroup->addSubProperty(m_palaceInstallPathProp);

    m_palaceRunScriptProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(), QLatin1String("PALACE_RUN_SCRIPT"));
    m_palaceRunScriptProp->setWhatsThis("file");
    m_palaceRunScriptProp->setToolTip(tr("Custom Palace launcher script.\n\n"
                                         "Used when PALACE_RUN_MODE is set to 'Script'.\n"
                                         "On Windows with WSL: use a bash script (e.g. run_palace from gds2palace),\n"
                                         "not a .cmd file. Windows .cmd launchers are supported but Palace itself\n"
                                         "normally runs inside WSL.\n"
                                         "Do not point to EMStudio/tests/tools/palace_launcher_stub.* (test only)."));
    m_palaceRunScriptProp->setValue(m_preferences.value(QStringLiteral("PALACE_RUN_SCRIPT"), QString()));
    palaceGroup->addSubProperty(m_palaceRunScriptProp);

    // -------------------------------------------------------------------------------------------------------------
    // Elmer
    // -------------------------------------------------------------------------------------------------------------
    QtVariantProperty *elmerGroup =
        m_variantManager->addProperty(QtVariantPropertyManager::groupTypeId(), tr("Elmer"));

    QtVariantProperty *elmerSolverPathProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(), QLatin1String("ELMER_SOLVER_PATH"));
    elmerSolverPathProp->setWhatsThis("file");
    elmerSolverPathProp->setToolTip(tr("Path to the ElmerSolver executable (Windows native).\n"
                                       "ElmerGrid must be in the same bin folder.\n"
                                       "Elmer workflows run natively on Windows without WSL.\n"
                                       "Example:\n"
                                       "  - C:\\\\ElmerFEM-gui-nompi-Windows-AMD64\\\\bin\\\\ElmerSolver.exe"));
    elmerSolverPathProp->setValue(m_preferences.value(QStringLiteral("ELMER_SOLVER_PATH"), QString()));
    elmerGroup->addSubProperty(elmerSolverPathProp);

    QtVariantProperty *elmerPythonPathProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(), QLatin1String("ELMER_PYTHON"));
    elmerPythonPathProp->setWhatsThis("file");
    elmerPythonPathProp->setToolTip(tr("Path to the Windows Python executable for Elmer/gds2palace preprocessing.\n"
                                       "Leave empty to use python from PATH.\n"
                                       "Example:\n"
                                       "  - C:\\\\Python312\\\\python.exe"));
    elmerPythonPathProp->setValue(m_preferences.value(QStringLiteral("ELMER_PYTHON"), QString()));
    elmerGroup->addSubProperty(elmerPythonPathProp);

    // -------------------------------------------------------------------------------------------------------------
    // KLayout
    // -------------------------------------------------------------------------------------------------------------
    QtVariantProperty *klayoutGroup =
        m_variantManager->addProperty(QtVariantPropertyManager::groupTypeId(), tr("KLayout"));

    QtVariantProperty *klayoutExePathProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(), QLatin1String("KLAYOUT_EXE"));
    klayoutExePathProp->setWhatsThis("file");
    klayoutExePathProp->setToolTip(tr("Path to the KLayout executable (quotes are optional).\n"
                                      "Examples:\n"
                                      "  - C:\\\\Users\\\\anton\\\\Documents\\\\KLayout\\\\bin-release\\\\klayout.exe\n"
                                      "  - \"C:\\\\Program Files\\\\KLayout\\\\klayout_app.exe\""));
    klayoutExePathProp->setValue(m_preferences.value(QStringLiteral("KLAYOUT_EXE"), QString()));
    klayoutGroup->addSubProperty(klayoutExePathProp);

    QtVariantProperty *klayoutOptionsProp =
        m_variantManager->addProperty(QVariant::String, QLatin1String("KLAYOUT_OPTIONS"));
    klayoutOptionsProp->setToolTip(tr("Optional KLayout command-line options.\n"
                                      "Examples:\n"
                                      "  - -e\n"
                                      "  - -e -n sg13g2\n\n"
                                      "Use -n <tech> so opened GDS gets a technology (needed for PDK PCells).\n"
                                      "If KLAYOUT_EXE is a PDK .bat that already passes -nn, -n is optional.\n"
                                      "EMStudio appends helper options for top-cell selection and the GDS path."));
    klayoutOptionsProp->setValue(m_preferences.value(QStringLiteral("KLAYOUT_OPTIONS"), QString()));
    klayoutGroup->addSubProperty(klayoutOptionsProp);

    QtVariantProperty *roomPathProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(), QLatin1String("ROOM_PATH"));
    roomPathProp->setWhatsThis("folder");
    roomPathProp->setToolTip(tr(
        "Path to the Room checkout (…/Room) or its python package (…/Room/python).\n"
        "Converters such as room_to_gds are looked up under this tree (build/, build-*/).\n"
        "Same idea as Door → Preferences → Room → Path."));
    roomPathProp->setValue(m_preferences.value(QStringLiteral("ROOM_PATH"), QString()));
    klayoutGroup->addSubProperty(roomPathProp);

    QtVariantProperty *roomToGdsProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(), QLatin1String("ROOM_TO_GDS"));
    roomToGdsProp->setWhatsThis("file");
    roomToGdsProp->setToolTip(tr(
        "Room room_to_gds converter (ROOM layout → GDS for preview and solvers).\n"
        "Usually shipped with Door under lib/room-stack/door/.../bin/room_to_gds.\n"
        "Required when Layout File is a *.layout.room.\n"
        "Leave empty to auto-detect (Door next to EMStudio / build-mingw, "
        "<ROOM_PATH>/build*, then PATH). Door sets ROOM_TO_GDS when launching EMStudio."));
    roomToGdsProp->setValue(m_preferences.value(QStringLiteral("ROOM_TO_GDS"), QString()));
    klayoutGroup->addSubProperty(roomToGdsProp);

    // -------------------------------------------------------------------------------------------------------------
    // Layout Field view
    // -------------------------------------------------------------------------------------------------------------
    QtVariantProperty *layoutFieldGroup =
        m_variantManager->addProperty(QtVariantPropertyManager::groupTypeId(), tr("Layout Field"));

    QtVariantProperty *fieldPythonProp =
        m_variantManager->addProperty(VariantManager::filePathTypeId(),
                                      QLatin1String("FIELD_VIEWER_PYTHON"));
    fieldPythonProp->setWhatsThis("file");
    fieldPythonProp->setToolTip(tr(
        "Optional host Python for Layout Field 2D / Field 3D (PyVista + Pillow).\n"
        "Windows installer ships field_viewer_python\\ next to EMStudio.exe — leave empty to use it.\n"
        "Otherwise reuse OpenEMS / Elmer / Palace Python, or set an explicit python.exe."));
    fieldPythonProp->setValue(m_preferences.value(QStringLiteral("FIELD_VIEWER_PYTHON"), QString()));
    layoutFieldGroup->addSubProperty(fieldPythonProp);

    // -------------------------------------------------------------------------------------------------------------
    // Layout preview
    // -------------------------------------------------------------------------------------------------------------
    QtVariantProperty *layoutPreviewGroup =
        m_variantManager->addProperty(QtVariantPropertyManager::groupTypeId(), tr("Layout Preview"));
    QtVariantProperty *maxViaProp =
        m_variantManager->addProperty(QVariant::Int, QLatin1String("LAYOUT_MAX_VIA_POLYGONS"));
    maxViaProp->setAttribute(QLatin1String("minimum"), 1);
    maxViaProp->setAttribute(QLatin1String("maximum"), 10000000);
    maxViaProp->setToolTip(tr(
        "Most polygons a via layer may have (after via array merging with the model's\n"
        "merge_polygon_size) before the 2D / 3D layout preview shows a message instead.\n"
        "Thousands of single vias make the preview slow. Default: 100."));
    maxViaProp->setValue(m_preferences.value(QStringLiteral("LAYOUT_MAX_VIA_POLYGONS"), 100).toInt());
    layoutPreviewGroup->addSubProperty(maxViaProp);

    m_propertyBrowser->addProperty(openemsGroup);
    m_propertyBrowser->addProperty(palaceGroup);
    m_propertyBrowser->addProperty(elmerGroup);
    m_propertyBrowser->addProperty(klayoutGroup);
    m_propertyBrowser->addProperty(layoutFieldGroup);
    m_propertyBrowser->addProperty(layoutPreviewGroup);

    connect(m_variantManager, &QtVariantPropertyManager::valueChanged,
            this, &Preferences::onVariantValueChanged);

    onVariantValueChanged(m_palaceRunModeProp, m_palaceRunModeProp->value());
}

/*!*******************************************************************************************************************
 * \brief Updates the internal preferences map when a property value changes
 *        and maintains the mutual exclusivity between Palace install path
 *        and Palace run script.
 *
 * This slot is connected to QtVariantPropertyManager::valueChanged and keeps
 * the QMap-based preferences in sync with the property browser. When either
 * PALACE_INSTALL_PATH or PALACE_RUN_SCRIPT is edited, it enables one of them
 * and disables the other depending on which value is currently set.
 **********************************************************************************************************************/
void Preferences::onVariantValueChanged(QtProperty *property, const QVariant &value)
{
    if (!property)
        return;

    const QString name = property->propertyName();

#ifdef Q_OS_WIN
    if (name == QLatin1String("WSL_DISTRO")) {
        const int idx = value.toInt();
        const QStringList distros =
            m_variantManager->attributeValue(property, QStringLiteral("enumNames")).toStringList();

        const QString selected = distros.value(idx).trimmed();

        if (selected.isEmpty() || selected == QLatin1String("No WSL distros found")) {
            m_preferences[QStringLiteral("WSL_DISTRO")] = QString();
        } else {
            m_preferences[QStringLiteral("WSL_DISTRO")] = selected;
        }
        return;
    }
#endif

    m_preferences.insert(name, value);

    if (name == QLatin1String("PALACE_RUN_MODE")) {
        const int mode = value.toInt();
        const bool useExecutable = (mode == 0);

        if (m_palaceInstallPathProp)
            m_palaceInstallPathProp->setEnabled(useExecutable);

        if (m_palaceRunScriptProp)
            m_palaceRunScriptProp->setEnabled(!useExecutable);
    }
}


/*!*******************************************************************************************************************
 * \brief Applies changes made in the preferences UI to the internal preferences map and closes the dialog.
 **********************************************************************************************************************/
void Preferences::on_btnApply_clicked()
{
    for (QtProperty* topLevelProp : m_propertyBrowser->properties()) {
        for (QtProperty* prop : topLevelProp->subProperties()) {
            const QString name = prop->propertyName();

#ifdef Q_OS_WIN
            if (name == QLatin1String("WSL_DISTRO")) {
                const int idx = m_variantManager->value(prop).toInt();
                const QStringList distros =
                    m_variantManager->attributeValue(prop, QStringLiteral("enumNames")).toStringList();

                const QString selected = distros.value(idx).trimmed();

                if (selected.isEmpty() || selected == QLatin1String("No WSL distros found")) {
                    m_preferences[name] = QString();
                } else {
                    m_preferences[name] = selected;
                }
                continue;
            }
#endif

            const QVariant value = m_variantManager->value(prop);
            if (m_preferences.value(name) != value) {
                m_preferences[name] = value;
            }
        }
    }

    close();
}
