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

#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QDir>
#include <QMap>
#include <QSet>
#include <QHash>
#include <QPair>
#include <QVariant>
#include <QPointer>
#include <QMainWindow>
#include <QProcess>
#include <QJsonObject>

#include <functional>

#include "pythonparser.h"
#include "sanitycheck.h"
#include "navigationstyle.h"
#include "layoutview.h"

class QProcess;
class QProcessEnvironment;
class QLineEdit;
class QComboBox;
class QTableWidget;
class QTimer;
class QFrame;
class QAction;
class QtProperty;
class QListWidgetItem;
class QtVariantProperty;
class ResultsViewer;
class AssistantChatPanel;
class AssistantMcp;
class AssistantAgent;
class QDockWidget;
class QtTreePropertyBrowser;
class QtVariantEditorFactory;
class QtVariantPropertyManager;
class Substrate;

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

/*!*******************************************************************************************************************
 * \class MainWindow
 * \brief The main application window for the simulation and substrate visualization tool.
 *
 * Provides a GUI for loading GDS files, editing simulation parameters, running Python-based simulations,
 * and visualizing substrate structures. It integrates QtPropertyBrowser for simulation settings,
 * manages user preferences and run configurations, and handles various file inputs including GDS and XML.
 *
 * Responsibilities include:
 * - Managing tabbed UI sections for workflow navigation.
 * - Handling user interactions for file selection and run execution.
 * - Displaying simulation progress and messages.
 * - Saving/loading configuration states.
 **********************************************************************************************************************/
class MainWindow : public QMainWindow
{
    Q_OBJECT

    enum class ModelType { Palace, OpenEMS, Unknown };
    enum class PalacePhase { None, PythonModel, PalaceSolver };
    enum class Gds2PalaceSolverKind { Unknown, Palace, Elmer };
    enum class RequiredFolderDecision { ChooseAnotherDir, SaveAnyway, Cancel };

    /*!*******************************************************************************************************************
    * \brief PortInfo representation of a simulation_port(...) call extracted from a Python script.
    **********************************************************************************************************************/
    struct PortInfo
    {
        int         portnumber  = 0;
        double      voltage     = 0.0;
        double      z0          = 50.0;
        QString     sourceLayer;
        bool        sourceIsNumber = true;
        QString     fromLayer;
        QString     toLayer;
        QString     direction;
    };

    struct PalacePropInfo
    {
        int         propType = QVariant::String;
        QVariant    value;
        int         decimals = 12;
        double      step = 0.0;
    };

    struct PalaceRunContext
    {
        QString simKeyLower;

        QString modelWin;
        QString launcherWin;
        int     runMode = 0;

        QString baseName;
        QString runDirGuessWin;

        QString palaceRoot;
        QString distro;
        QString pythonCmd;
        QStringList pythonArgs;

        bool    useWsl = true;

        QString palaceExeLinux;
        QString modelDirLinux;
        QString modelLinux;

        QString detectedRunDirWin;
        QString searchDirWin;

        QString configPathWin;
        QString configLinux;
    };

    struct CoreCountResult
    {
        QString cores;
        QString source;  // "physical (lscpu)" / "logical (nproc)"
    };


public:
    /*! One line of keywords/<tool>.csv. */
    struct KeywordEntry
    {
        QString                     keyword;
        QString                     description;
        QString                     topic;          //!< Settings grid group; empty = "Other"
        QString                     defaultValue;   //!< Python literal the workflow uses when the key is missing
        bool                        required = false; //!< The workflow needs it (shown in bold in the grid)
    };

    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

    void                            setTopCell(const QString &cellName);
    void                            setGdsFile(const QString &filePath);
    void                            setSubstrateFile(const QString &filePath);
    void                            tryAutoLoadRecentPythonForTopCell();
    bool                            loadPythonModel(const QString &fileName);
    void                            runHeadless(const QString& simKeyLower);

signals:
    /*! File → Convert to settings dictionary finished; \a detail is the backup path or the reason. */
    void                            looseConversionFinished(bool ok, const QString &detail);

public:
#ifdef EMSTUDIO_TESTING
    friend class OpenemsGolden;

    /*! Conversion dialog answer in tests, and the gds2openEMS folder the converter checks. */
    void                            testSetConvertAnswer(bool accept, bool switchImports,
                                                         const QString &packageDir = QString());
    void                            testStartLooseConversion();
    bool                            testCanConvertLooseModel(QString *why = nullptr) const;
    QJsonObject                     testLastConversionReport() const;

    bool                            testInitDefaultPalaceModel();
    void                            testSetSimSetting(const QString& key, const QVariant& val);
    QString                         testGenerateScriptFromGuiState(QString *outError = nullptr);
    QString                         testEditorText() const;
    bool                            testSetSimToolKey(const QString& simToolKey, QString* outErr);
    void                            testSetEditorText(const QString& s);
    void                            refreshSimToolOptionsForTests();
    void                            testSetPreference(const QString& key, const QVariant& value);
    /*! Runs applyNavigationStyle() and returns the style the Layout preview now uses. */
    NavStyle                        testApplyNavigationStyle();
    QVector<PortInfo>               testParsePortsFromEditor() const;
    bool                            testInitDefaultOpenemsModel();
    int                             testPortsRowCount() const;
    /*! File → Export EM Layout without the file dialog: writes \a gdsPath (+ .simcfg, _portmap.json). */
    bool                            testExportEmLayout(const QString &gdsPath);
    void                            testSetSubLayerNamesChecked(bool on);
    QString                         testWriteEditorToTempPyFile(const QString& fileNameHint = QString()) const;
    QString                         testSimulationLogText() const;
    bool                            testIsSimulationRunning() const;
    void                            testSetRunPythonScriptPath(const QString& path);
    QString                         testResolveResultsDirectory() const { return resolveResultsDirectory(); }
    void                            testRunOpenems(bool interactive = false);
    void                            testRunPalace(bool interactive = false);
    void                            testRunHeadless(const QString& simKeyLower);
    bool                            testIsHeadless() const;
    QString                         testToLinuxPathPortable(const QString& path,
                                    const QString& distro,
                                    int timeoutMs) const;
    bool                            testPathExistsPortable(const QString& path,
                                                           const QString& distro,
                                                           int timeoutMs) const;
    void                            testImportPortsFromEditor();
    QVector<SanityFinding>          testCollectSanityFindings() const { return collectSanityFindings(); }
    /*! Editor type of a settings grid row (QVariant::Bool for a checkbox); Invalid if not in the grid. */
    int                             testSettingPropertyType(const QString &key) const;
    void                            testRefreshLayoutPreview() { refreshLayoutPreview(); }
    int                             testLayoutPreviewRefreshCount() const { return m_layoutPreviewRefreshCount; }
    static bool                     testReadGdsFileInfo(const QString &filePath, QStringList *cells,
                                                        QStringList *topCells, QSet<QPair<int, int>> *layers);
    QString                         testPortCellText(int row, int col) const;
    QString                         testPortComboText(int row, int col) const;
    void                            testClickAddPort();
    void                            testClickRemoveCurrentPort();
    void                            testRemoveAllPorts();
    void                            testSetCurrentPortRow(int row);
    QString                         testCurrentSimToolKey() const;
    void                            testTriggerSave();
    QStringList                     testRecentPythonModels() const { return recentPythonModels(); }
    void                            testSetRunPythonScriptLinePath(const QString& path);
    bool                            testBuildPalaceRunContext(QString* outError,
                                                              QString* outSimKeyLower = nullptr,
                                                              QString* outModelWin = nullptr,
                                                              QString* outLauncherWin = nullptr,
                                                              int* outRunMode = nullptr,
                                                              QString* outBaseName = nullptr,
                                                              QString* outRunDirGuessWin = nullptr,
                                                              QString* outPalaceRoot = nullptr,
                                                              QString* outDistro = nullptr,
                                                              QString* outPythonCmd = nullptr,
                                                              QString* outPalaceExeLinux = nullptr,
                                                              QString* outModelDirLinux = nullptr,
                                                              QString* outModelLinux = nullptr);
    void                            testSetSimulationLogText(const QString& text);
    QString                         testDetectRunDirFromLog() const;
    QString                         testGuessDefaultPalaceRunDir(const QString& modelFile,
                                                                 const QString& baseName) const;
    QString                         testChooseSearchDir(const QString& detectedRunDir,
                                                        const QString& defaultRunDir) const;
    QString                         testFindPalaceConfigJson(const QString& runDir) const;

    void                            testLogPalaceStartupInfo(const QString& modelPath,
                                                             int runMode,
                                                             const QString& launcherPath,
                                                             const QString& pythonCmd,
                                                             const QString& distro,
                                                             const QString& runDirGuessWin);
    bool                            testPreparePalaceSolverLaunch(const QString& configPathWin,
                                                                  const QString& palaceExeLinux,
                                                                  QString& outWorkDirLinux,
                                                                  QString& outCmd,
                                                                  QString& outCores);
    void                            testFailPalaceSolver(const QString& message, bool showDialog);
    void                            testSetPalacePhasePythonModel();
    void                            testSetPalacePhaseSolver();
    void                            testCallOnPalaceProcessFinished(int exitCode);
    void                            testAttachDummySimProcess();
    bool                            testHasSimProcess() const;
    void                            testStartPalaceSolverStage(const QString& modelPath,
                                    const QString& topCell,
                                    const QString& detectedRunDirWin,
                                    int runMode,
                                    const QString& launcherPath = QString());
    QString                         testMainLogText() const;

    // Elmer EM / Thermal helpers
    QString                         testNormalizeSimToolKey(const QString &key) const;
    /*! Runs the Elmer solver stage in \a runDir; returns the started program and arguments. */
    QStringList                     testStartElmerSolverStage(const QString &runDir);
    bool                            testIsElmerFamilyKey(const QString &key) const;
    bool                            testIsElmerEmKey(const QString &key) const;
    bool                            testIsElmerThermalKey(const QString &key) const;
    QString                         testDetectPythonModelSimKey(const QString &text) const;
    bool                            testInitDefaultElmerEmModel();
    bool                            testInitDefaultElmerThermalModel();
    void                            testEnsureThermalTableFromScript(const QString &script);
    QString                         testBuildThermalCodeFromGui() const;
    int                             testThermalRowCount() const;
    QString                         testFindThermalResultsVtu(const QString &runDir) const;
    bool                            testIsFieldMode() const;
    void                            testClickAddThermalObject();
    void                            testClickRemoveSelectedThermalObject();
    void                            testRemoveAllThermalObjects();
    void                            testSetThermalCurrentRow(int row);
    QString                         testApplyElmerThermalWorkflow(const QString &script) const;
    QString                         testReplaceOrInsertThermalSection(const QString &script,
                                                                      const QString &thermalCode) const;
    QString                         testForceStartSimulationOff(const QString &script) const;
    QString                         testMigrateFilledMetals(const QString &script) const;
    QString                         testApplyGdsAndXmlPaths(const QString &script,
                                                           const QString &simKeyLower) const;
    void                            testOpenThermalResultsInFieldView(const QString &runDir);
    QString                         testFieldSourceId() const { return fieldSourceId(); }
    QStringList                     testParseFieldChoices(const QByteArray &json);
    QStringList                     testFieldViewerArguments(const QString &script,
                                                             const QString &runDir) const
    {
        return fieldViewerArguments(script, runDir, QString());
    }
    QString                         testResolveKeywordsPath(const QString &simKeyLower) const;
    QMap<QString, QString>          testLoadKeywordTipsCsv(const QString &simKeyLower) const;
    QVector<KeywordEntry>           testLoadKeywordTable(const QString &simKeyLower) const;
    /*! Settings grid layout: one "Topic: key1, key2" line per topic group, in display order. */
    QStringList                     testSettingTopicLayout() const;
    void                            testSetSettingTopicExpanded(const QString &topic, bool expanded);
    bool                            testIsSettingTopicExpanded(const QString &topic) const;
    /*! True if the grid draws this setting as required (bold name). */
    bool                            testIsSettingShownRequired(const QString &key) const;
    void                            testRebuildSettingsGrid(const QString &script);
    /*! Sets a value through the settings grid property (as the editor does). */
    bool                            testSetGridSettingValue(const QString &key, const QVariant &value);
    /*! The Boundaries shown for the loaded model (X-, X+, Y-, Y+, Z-, Z+), as Save writes them. */
    QStringList                     testBoundaries() const;
    bool                            testValidateRequiredFolder(const QString &dir, const QString &simKey);
    QString                         testStackupDialogStartDir();
    bool                            testAddSetting(const QString &key, const QString &pyValue);
    void                            testRemoveSetting(const QString &key);
    void                            testResetSetting(const QString &key);
    /*! Context menu of the grid row named \a name (topic or setting): "text|enabled" per action. */
    QStringList                     testSettingsContextActions(const QString &name);
    QString                         testSettingToolTip(const QString &key) const;
    QString                         testReplaceThermalSection(QString script, const QString &code);
    void                            testRefreshKeywordTipsForCurrentTool();
    QMap<QString, QString>          testMergeTipsPreferModel(const QMap<QString, QString> &modelTips,
                                                            const QMap<QString, QString> &fallbackTips) const;

#ifdef Q_OS_WIN
    QString                         testParsePhysicalCoresFromLscpuCsv(const QString& out) const;
#endif
#endif

private slots:
    void                            showEvent(QShowEvent *event);
    void                            closeEvent(QCloseEvent *event);
    void                            on_lstRunControl_itemClicked(QListWidgetItem *item);
    void                            onSimulationSettingChanged(QtProperty *property, const QVariant &value);

    void                            onTopCellChanged(const QString &text);
    void                            on_actionExit_triggered();
    void                            on_actionConvertToSettings_triggered();
    void                            on_actionSave_triggered();
    void                            on_actionSave_As_triggered();
    void                            on_btnGdsFile_clicked();
    void                            on_btnShowInKlayout_clicked();
    void                            on_txtGdsFile_textEdited(const QString &arg1);

    void                            on_txtGdsFile_textChanged(const QString &arg1);
    void                            on_btnAddPort_clicked();

    void                            on_btnReomovePort_clicked();
    void                            on_btnRemovePorts_clicked();

    void                            on_btnSubstrate_clicked();
    void                            on_btnEditStackup_clicked();
    void                            on_cbShowStackupOverrides_toggled(bool checked);
    void                            onStackupEditorSaved(const QString &path);
    void                            onSubstrateLayerClicked(const QString &name, const QString &kind);
    void                            onLayoutLayerClicked(const QString &name, const QString &kind, int gdsLayer = -1);
    void                            onPortsTableSelectionChanged();
    void                            on_txtSubstrate_textEdited(const QString &arg1);
    void                            on_txtSubstrate_textChanged(const QString &arg1);

    void                            on_actionPrefernces_triggered();

    void                            on_btnRunPythonScript_clicked();
    void                            on_txtRunPythonScript_textEdited(const QString &arg1);
    void                            on_txtRunPythonScript_textChanged(const QString &arg1);

    void                            on_btnRun_clicked();
    void                            on_btnStop_clicked();

    void                            on_btnOutputRefresh_clicked();
    void                            on_btnOutputCreate_clicked();
    void                            on_btnOutputEmModel_clicked();
    void                            on_btnOutputSnp_clicked();

    void                            on_cbSubLayerNames_stateChanged(int arg1);
    void                            on_btnGenDefaultPython_clicked();
    void                            on_cbxSimTool_currentIndexChanged(int index);
    void                            on_actionOpen_Python_Model_triggered();
    void                            onOpenRecentPythonModel();
    void                            on_actionKeywords_triggered();
    void                            on_actionAbout_EMStudio_triggered();
    void                            updateBoundaryOptionsForCurrentTool();
    void                            on_actionTerminal_triggered();
    void                            on_actionKeyBindings_triggered();

private:
    void                            saveSettings();
    void                            loadSettings();
    void                            setStateSaved();
    void                            setStateChanged();
    void                            setupTabMapping();
    void                            updateGdsUserInfo();
    void                            setupSettingsPanel();
    void                            showTab(int indexToShow);
    void                            updateResultsViewerFromModel(bool force = false);
    void                            syncResultsViewerHostPython();
    QString                         resolveResultsDirectory() const;
    /*! Output page (EmModel publish): visible when layout_room / emsetup model. */
    bool                            outputPageContextAvailable() const;
    void                            updateOutputPageVisibility();
    void                            refreshOutputPage();
    QString                         resolveEmSetupCellDirectory(QString *cellNameOut = nullptr,
                                                                QString *variantOut = nullptr) const;
    void                            updateSimulationSettings();
    void                            importPortsFromEditor();
    void                            hookPortCombo(QComboBox* box);
    void                            drawSubstrate(const QString &filePath);
    QString                         openEmsThinDielectricWarning(const Substrate &substrate) const;

    void                            applyTopCellFromModel(const QString& cellName);

    void                            initRecentMenu();
    void                            updateRecentMenu();
    void                            addRecentPythonModel(const QString& filePath);
    QStringList                     recentPythonModels() const;
    void                            setRecentPythonModels(const QStringList& list);

    /*! Cells and layers of a GDS file (gdsreader.cpp); \c key identifies the file version read. */
    struct GdsFileInfo
    {
        QString                     key;
        QStringList                 cells;
        QStringList                 topCells;
        QSet<QPair<int, int>>       layers;
    };
    static QString                  gdsFileKey(const QString &filePath);
    static bool                     readGdsFileInfo(const QString &filePath, GdsFileInfo *info);

    /*! Env ROOM_TO_GDS (Door launch), else preference, else autodetection. */
    QString                         resolvedRoomToGdsExe() const;
    /*! Resolve Layout File to a GDS path (identity for .gds; room_to_gds for ROOM). */
    QString                         resolveLayoutGdsPath(const QString &layoutPath, QString *errorMsg = nullptr) const;
    /*! Companion GDS beside the model: <modelDir>/<layoutOrCellStem>.gds (not the .py stem). */
    QString                         companionLayoutGdsBesideModel() const;
    /*! Stem for that GDS: ROOM basename (strip .layout.room), else Top Cell, else model stem. */
    QString                         companionLayoutGdsStem() const;
    /*! Before Run: if Layout File is ROOM, convert to companion GDS beside the model. */
    bool                            prepareLayoutForRun(QString *errorMsg = nullptr);
    void                            restoreLayoutPathAfterRun();

    QStringList                     readSubstrateLayers(const QString &xmlFilePath);
    QHash<int, QString>             readSubstrateLayerMap(const QString &xmlFilePath);

    void                            info(const QString &msg, bool clear = false);
    void                            error(const QString &msg, bool clear = false);
    void                            fieldLog(const QByteArray &text, bool isError = false);

    void                            updateBoundaryTooltipsForCurrentTool();

    void                            loadPythonScriptToEditor(const QString &filePath);
    void                            setLineEditPalette(QLineEdit* lineEdit, const QString& path);
    void                            updateEditStackupButtonState();
    void                            applySimSettingsToScript(QString &script, const QString &simKeyLower);
    bool                            variantToPythonLiteral(const QVariant &v, QString *outLiteral);
    bool                            keyIsExcludedForEm(const QString &key);
    void                            applyOpenEmsSettings(QString &script);
    void                            applyPalaceSettings(QString &script);
    void                            applyElmerWorkflowToScript(QString &script);
    void                            applyElmerThermalWorkflowToScript(QString &script);
    void                            applyPalaceWorkflowToScript(QString &script);
    void                            syncGuiSettingsToPythonEditor();
    /*! Push current GDS/XML line-edits into the Python buffer (browse / path edits). */
    void                            syncGuiPathsToPythonEditor();
    void                            forceStartSimulationOff(QString &script) const;
    static int                      migrateFilledMetals(QString &script);
    void                            applyBoundaries(QString &script, bool alsoTopLevelAssignment);
    void                            applyGdsAndXmlPaths(QString &script, const QString &simKeyLower);
    void                            applyVariableOverridesToScript(QString &script);
    void                            loadVariableOverridesFromScript(const QString &script);
    void                            refreshStackupOverridesUi(const Substrate &substrate);
    void                            applyStackupOverridesVisibility();
    QHash<QString, QVariant>        currentStackupOverrides() const;
    void                            storeStackupOverridesFromTable();
    QString                         makeScriptPathForPython(QString nativePath, const QString &simKeyLower) const;
    void                            ensurePortsTableInitializedFromScript(const QString &script);
    void                            ensureThermalTableInitializedFromScript(const QString &script);
    QString                         buildPortCodeFromGuiTable() const;
    QString                         buildThermalCodeFromGuiTable() const;
    QVector<QPair<int,int>>         findPortBlocks(const QString &script);
    QVector<QPair<int,int>>         findThermalBlocks(const QString &script);
    void                            replaceOrInsertPortSection(QString &script, const QString &portCode);
    void                            replaceOrInsertThermalSection(QString &script, const QString &thermalCode);
    void                            setEditorScriptPreservingState(const QString &script);
    void                            setupThermalObjectsUi();
    void                            updateExcitationUiForCurrentTool();
    void                            addThermalObjectRow();
    void                            removeSelectedThermalObjectRow();
    QString                         thermalTargetOf(const QComboBox *box) const;
    void                            fillThermalTargetCombo(QComboBox *box, const QString &type,
                                                           const QString &current);
    void                            markThermalTargetCombo(QComboBox *box);
    void                            refreshThermalTargetCombos();
    void                            removeAllThermalObjectRows();
    void                            appendThermalObjectRow(const QString &type,
                                                           double value,
                                                           int sourceLayer,
                                                           const QString &targetLayer);
    QString                         findThermalResultsVtu(const QString &runDir) const;
    QString                         findFieldDumpPath(const QString &runDir = QString()) const;
    /*! One selectable result file + cycle for the Field views. */
    struct FieldChoice
    {
        QString path;       //!< Absolute result file
        int     cycle = 1;  //!< 1-based cycle within \c path
        QString label;      //!< Shown in the Layout Field picker
    };
    QString                         fieldSourceId() const;
    QString                         fieldRunDirectory() const;
    void                            refreshFieldChoices();
    void                            onFieldChoicesListFinished(int exitCode, QProcess::ExitStatus status);
    bool                            parseFieldChoices(const QByteArray &json);
    const FieldChoice              *currentFieldChoice() const;
    QString                         currentFieldDumpPath(int *cycleOut = nullptr) const;
    QStringList                     fieldViewerArguments(const QString &script,
                                                         const QString &runDir,
                                                         const QString &iconPath) const;
    void                            onLayoutFieldChoiceChanged(int index);
    QString                         resolveFieldViewerPython(QString *detailOut = nullptr) const;
    QString                         resolveFieldSliceExportScript() const;
    void                            refreshFieldOverlay(bool force = false);
    bool                            loadFieldOverlayFromCache(const QString &metaPath);
    void                            onLayoutFieldModeChanged(bool on);
    void                            openFieldVolumeExternalViewer();
    void                            onFieldVolumeViewerReadyRead();
    void                            onFieldVolumeViewerFinished(int exitCode, QProcess::ExitStatus status);
    void                            closeFieldVolumeViewerSplash();
    void                            onLayoutFieldSliceRequest(qreal zUm, bool logScale);
    void                            onLayoutFieldHotZRequest();
    void                            scheduleFieldOverlayRefresh(bool force = false);
    void                            onFieldExportFinished(int exitCode, QProcess::ExitStatus status);
    bool                            ensureFieldVolumeServe(const QString &python,
                                                           const QString &script,
                                                           const QString &dump,
                                                           const QString &outDir,
                                                           QString *errorOut);
    void                            stopFieldVolumeServe();
    void                            requestFieldVolumeRender(bool autoZ, qreal zUm, bool logScale,
                                                            qreal azimuth, qreal elevation, qreal camZoom,
                                                            int resolution);
    void                            onFieldVolumeServeReadyRead();
    void                            onFieldVolumeServeFinished(int exitCode, QProcess::ExitStatus status);
    void                            openThermalResultsInFieldView(const QString &runDir);
    bool                            isElmerFamilyKey(const QString &key) const;
    bool                            isElmerThermalKey(const QString &key) const;
    bool                            isElmerEmKey(const QString &key) const;
    QString                         normalizeSimToolKey(const QString &key) const;
    QString                         createDefaultElmerEmScript();
    QString                         createDefaultElmerThermalScript();

    void                            applyOneSettingToScript(QString &script,
                                                            const QString &key,
                                                            const QVariant &val,
                                                            const QString &simKeyLower);

    QString                         detectPythonModelSimKey(const QString &text,
                                                            const PythonParser::Result *parsed = nullptr) const;
    void                            selectSimToolByKey(const QString &simKey);
    bool                            elmerSolverConfigured() const;
    void                            warnElmerSolverNotConfigured(const QString &simKey);
    QString                         loadOrReusePythonScriptText(const QString &filePath);
    QString                         resolveKeywordsPath(const QString& simKeyLower) const;

    bool                            readTextFileUtf8(const QString &fileName, QString &outText);

    void                            updateSubLayerNamesCheckboxState();
    void                            rebuildLayerMapping();
    void                            refreshLayoutPreview();
    /*! Defers refreshLayoutPreview() calls while alive; the last one to go builds the preview once. */
    class LayoutPreviewHold
    {
    public:
        explicit                    LayoutPreviewHold(MainWindow *w);
                                    ~LayoutPreviewHold();
        void                        release();
    private:
        MainWindow                 *m_w;
    };
    void                            setupLayoutLayerPanel();
    /*!
     * \brief Brings the EM markup in line with the current model and layout.
     *
     * Loads \c <model>.markup.json when the model changed; without a sidecar, markup drawn with the
     * klayout_em_export plugin is taken from the flattened layout (not saved until edited or saved).
     */
    void                            syncMarkupWithLayout(const QStringList &metals = {});
    /*! Shows \a markup in the Markup tab and the layout overlay. */
    void                            applyMarkup(const EmMarkup &markup, bool dirty, const QString &status);
    /*! Restores Markup Preview from QSettings LayoutPreview/regionPreview (EM region stays in markup). */
    void                            restoreMarkupPreviewFromSettings();
    /*! Writes the markup sidecar of the current model; false (with a message) without a model path. */
    bool                            saveMarkup();
    /*! EM layout written by the Markup export: \c <model dir>/<model>_em.gds; empty without a model path. */
    QString                         markupExportPath() const;
    /*! New markup port for a rectangle drawn in the layout, its layers taken from the metals under it. */
    EmMarkupPort                    markupPortFromRect(const QRectF &rectUm) const;
    /*!
     * \brief Exports the markup (EmExport::run) and uses the result in the model.
     *
     * The model's Layout File becomes the exported GDS and its Ports table the exported ports; the
     * markup keeps pointing at the source layout, so the export can be repeated after edits.
     */
    /*! File → Export EM Layout…: asks for the .gds file, then exportEmLayoutTo. */
    void                            exportEmLayoutAs();
    /*! Writes the EM layout of the markup to \a gdsPath (with .simcfg and _portmap.json beside it). */
    bool                            exportEmLayoutTo(const QString &gdsPath);
    /*!
     * \brief Writes <model>_em.gds / .simcfg / _portmap.json from the markup, renumbers the markup like the
     * export and fills the Ports table from it (\a tableChanged). For a run (\a forRun) an export with the same
     * markup, layout file, cell and stackup as the last one is not repeated.
     */
    bool                            exportMarkup(bool forRun, QString *errorMsg, bool *tableChanged = nullptr,
                                                 const QString &outGds = QString());
    /*!
     * \brief Before Run: with markup ports, the run uses <model>_em.gds (exported when out of date); the
     * on-disk script points at it until restoreLayoutPathAfterRun. False (with \a errorMsg) on markup problems.
     */
    bool                            prepareMarkupLayoutForRun(QString *errorMsg);
    /*!
     * \brief Carries markup port edits into the model's Ports table (rows matched by port number).
     *
     * Changed ports update their row, new ports get a row (source layer 200 + number), ports gone since
     * \a before lose their row. With an EM region set, only ports inside the region get a row (same rule
     * as EmExport). Other rows are left alone.
     */
    void                            pushMarkupPortsToTable(const EmMarkup &before);
    /*!
     * \brief Takes direction, layers, Z0 and voltage of Ports-table rows into the markup ports with the same
     * number; true when the markup changed.
     */
    bool                            pullPortsTableIntoMarkup();
    /*!
     * \brief Ports-table rows without a markup port become markup ports, shaped like the polygons of their
     * source layer in the layout (rows whose layer has none are left out); true when ports were added.
     */
    bool                            adoptPortsTableIntoMarkup();
    /*! Lowest port number used neither by \a markup nor by a Ports-table row; 0 when all are taken. */
    int                             freeMarkupPortNumber(const EmMarkup &markup) const;
    /*! Ports-table rows removed by the user: drops the markup ports with these numbers. */
    void                            removeMarkupPorts(const QSet<int> &numbers);
    /*! Row of the Ports table with port number \a number, or -1. */
    int                             portsTableRow(int number) const;
    /*! Moves the layout + Layers pane to the Fields page (Field mode on) or back to Substrate. */
    void                            placeLayoutPane(bool fieldsPage);
    /*! Opens a run control page by its list title (selects the list item too). */
    void                            showRunControlPage(const QString &title);
    /*! F5 Run and Ctrl+1…8 page shortcuts (menu shortcuts are in mainwindow.ui). */
    void                            setupGlobalShortcuts();
    /*! Writes the Top Cell selection into the variable read_gds() uses (see pythonToEditor.cpp). */
    void                            applyTopCellToScript(QString &script, const QString &topCell);
    /*! GDS / XML path from a model script: as written (relative to the model), else the
     *  same file name next to the model when the written path does not exist. */
    QString                         resolveModelInputFile(const QString &scriptValue,
                                                          const QDir &modelDir);
    /*! Pushes preference VIEWER_NAV_STYLE to the Layout preview and an open 3D field viewer. */
    void                            applyNavigationStyle();
    QVector<SanityFinding>          collectSanityFindings() const;

    bool                            applyPythonScriptFromEditor();
    void                            applySubLayerNamesToPorts(bool toNames);
    bool                            ensurePythonScriptPathBySaveAs(bool forceDialog);

    QString                         currentPythonScriptPath() const;
    void                            initSaveAsSuggestion(const QString &currentPath,
                                                         QString &startDir,
                                                         QString &suggestedName) const;
    QString                         bestDefaultModelDirectory(const QString &prefPath) const;
    QString                         bestTopCellName() const;
    QString                         showPythonModelSaveAsDialog(const QString &startDir,
                                                                const QString &suggestedName) const;
    QString                         ensurePySuffix(QString path) const;
    QString                         requiredFolderForSim(const QString &simKeyLower) const;
    bool                            pythonHasModule(const QString &python, const QString &module) const;
    bool                            validateRequiredFolderForSim(const QString &dirPath,
                                                                 const QString &simKeyLower,
                                                                 QString *missingName) const;
    RequiredFolderDecision          askMissingFolderDecision(const QString &simKeyLower,
                                                             const QString &missingFolder) const;
    void                            commitChosenPythonModelPath(const QString &path);


    void                            updateSubLayerNamesAutoCheck();
    void                            rebuildSimulationSettingsFromPalace(const QMap<QString, QVariant>& settings,
                                                                        const QMap<QString, QString>& tips,
                                                                        const QMap<QString, QVariant>& topLevelVars);

    void                            refreshKeywordTipsForCurrentTool();
    QVector<KeywordEntry>           loadKeywordTable(const QString& simKeyLower) const;
    QVector<PythonParser::WorkflowParam> loadWorkflowSignatures() const;
    QMap<QString, QString>          loadKeywordTipsCsv(const QString& simKeyLower) const;
    QString                         settingKeyword(const QString &key) const;
    qreal                           currentViaMergeSize() const;
    /*! GDS datatypes the model's read_gds reads (purposelist); {0} when unknown. */
    QSet<int>                       currentGdsPurposes() const;
    QString                         currentGdsPurposesKey() const;
    /*! Rebuilds the layout preview if the model now reads other GDS datatypes than it was built with. */
    void                            refreshLayoutPreviewIfPurposesChanged();
    void                            applyLayoutPreviewPreferences();
    /*! File → New (one entry per tool) and the default-template helper behind it. */
    void                            setupNewModelMenu();
    void                            updateNewModelActions();
    void                            newModel(const QString &simKey);
    /*! Asks before the current model's unsaved changes are discarded (File > New, Open, Recent). */
    bool                            confirmDiscardUnsavedModel(const QString &title, const QString &question);
    /*! File → Convert to settings dictionary (convertloosemodel.cpp). */
    bool                            canConvertLooseModel(QString *why = nullptr) const;
    void                            updateConvertLooseModelAction();
    void                            startLooseConversion();
    void                            runLooseConverter(const QStringList &args,
                                                      std::function<void(const QJsonObject &,
                                                                         const QString &)> done);
    bool                            showLooseConversionDialog(const QJsonObject &report, bool *switchImports);
    void                            finishLooseConversion(const QString &model, bool switchImports);

    /*! A top-level settings statement: key and [start, end) in the script. */
    struct SettingStatement
    {
        QString                     key;
        int                         start = -1;
        int                         end = -1;
    };
    /*! Add / remove settings in the script (pythonToEditor.cpp) and from the grid (pythonToStudio.cpp). */
    QString                         settingsDictName(const QString &script) const;
    QVector<SettingStatement>       topLevelSettingStatements(const QString &script, const QString &dict) const;
    QPair<int, int>                 settingSortKey(const QString &key) const;
    bool                            insertSettingIntoScript(QString &script, const QString &key,
                                                            const QString &pyValue) const;
    bool                            canRemoveSetting(const QString &script, const QString &key,
                                                     QString *why) const;
    bool                            removeSettingFromScript(QString &script, const QString &key) const;
    void                            reparseEditorIntoGrid();
    /*! After a tool switch: re-reads the grid if a tool-dependent row (fdump) has the wrong editor type. */
    void                            retypeToolDependentSettings();
    /*! The user picked another tool while a model is open: explain what Save will (not) adapt. */
    void                            warnAboutToolSwitch();
    bool                            addSetting(const QString &key, const QString &pyValue);
    bool                            writeSettingValueToScript(QString &script, const QString &key,
                                                              const QString &pyValue) const;
    void                            fillSettingsContextMenu(QtProperty *prop, QMenu *menu);
    void                            openAddSettingDialog(const QString &presetTopic);
    void                            removeSetting(const QString &key);
    void                            resetSettingToDefault(const QString &key);
    void                            showSettingsContextMenu(const QPoint &pos);
    void                            applySettingsFilter();
    void                            updateAddSettingAvailability();
    void                            clearModelInputs();
    QString                         stackupDialogStartDir() const;
    bool                            generateDefaultModelScript(bool askReplace);
    void                            forEachSimSettingProperty(const std::function<void(QtProperty *)> &fn) const;
    QMap<QString, QString>          mergeTipsPreferModel(const QMap<QString, QString>& modelTips,
                                                         const QMap<QString, QString>& fallbackTips) const;

    void                            clearSimSettingsGroup();
    QString                         findBoundariesKeyCaseInsensitive(const QMap<QString, QVariant> &settings) const;
    QStringList                     parseBoundariesItems(const QVariant &v) const;
    void                            applyBoundariesToUiAndSettings(const QStringList &items, const QString &simTool);
    bool                            shouldSkipPalaceSettingKey(const QString &key) const;
    PalacePropInfo                  inferPalacePropertyInfo(const QString &key, const QVariant &val) const;
    bool                            shouldSkipStringSelfReference(const QString &key, const PalacePropInfo &info) const;
    void                            applyTipIfAny(QtVariantProperty *prop, const QString &key, const QMap<QString, QString> &tips) const;
    void                            setupDoubleAttributes(QtVariantProperty *prop, const PalacePropInfo &info) const;

    bool                            isStateChanged() const;

    QString                         currentSimToolKey() const;
    QString                         toWslPath(const QString &winPath) const;
    QString                         fromWslPath(const QString &wslPath) const;
    QString                         resolveModelTemplatePath(const QString &templateFile) const;
    QString                         resolveKlayoutShowGdsScript() const;
    QString                         resolveKlayoutModifyGdsScript() const;
    QString                         resolveKlayoutBatchExe() const;
    QJsonObject                     modifyGdsViaKlayout(const QJsonObject &args);
    QString                         parseKlayoutExeOnly(const QString &raw) const;
    QStringList                     parseKlayoutUserArgs(const QString &raw) const;
    QStringList                     extractLegacyKlayoutArgsFromExeField(const QString &raw) const;
    QStringList                     buildKlayoutLaunchArgs(const QString &gdsPath, const QString &topCell) const;
    bool                            startKlayoutDetached(const QString &program,
                                                         const QStringList &args,
                                                         const QString &workDir) const;

    QString                         createDefaultOpenemsScript();
    QString                         createDefaultPalaceScript();

    void                            runPalace(bool interactive = true);
    void                            runOpenEMS(bool interactive = true);

    bool                            buildPalaceRunContext(PalaceRunContext &ctx, QString &outError);
    void                            logPalaceStartupInfo(const PalaceRunContext &ctx);

    void                            startPalacePythonStage(const PalaceRunContext &ctx);
    void                            startPalaceSolverStage(PalaceRunContext &ctx);
    void                            startElmerSolverStage(PalaceRunContext &ctx);
    Gds2PalaceSolverKind            detectGds2PalaceSolverKind(const QString &runDir,
                                                               const QString &simKeyLower) const;
    QString                         resolveGds2PalaceRunDir(const PalaceRunContext &ctx) const;
    QString                         buildElmerEnvShellPrefix() const;
    void                            applyElmerHomeToProcessEnv(QProcessEnvironment &env) const;
    bool                            resolveElmerPythonLaunch(QString &outExe, QStringList &outArgs) const;
    /*! Windows-native Python for gds2palace (Palace); ignores WSL-style PALACE_PYTHON paths. */
    bool                            resolvePalacePythonLaunch(QString &outExe, QStringList &outArgs) const;
    QString                         gds2palaceVersion(const QString &simKeyLower, const QString &modelDir,
                                                      bool fresh = false) const;
    bool                            supportsConductorModel(const QString &simKeyLower, const QString &modelDir,
                                                           QString *versionOut = nullptr, bool fresh = false) const;
    void                            patchElmerSifFilesNoMumps(const QString &runDir) const;

    void                            failPalaceSolver(const QString &message, bool showDialog);

    bool                            startPalaceLauncherStage(PalaceRunContext &ctx);
    bool                            preparePalaceSolverLaunch(PalaceRunContext &ctx,
                                                              QString &outWorkDirLinux,
                                                              QString &outCmd,
                                                              QString &outCores);

    bool                            runPalaceSolverWindows(const PalaceRunContext &ctx, const QString &cmd);
    bool                            runPalaceSolverLinux(const PalaceRunContext &ctx,
                                                         const QString &workDirLinux,
                                                         const QString &cmd);

    QString                         queryWslCpuCores(const QString &distro) const;
    CoreCountResult                 detectMpiCoreCount() const;

    void                            connectPalaceProcessIo();
    void                            onPalaceProcessFinished(int exitCode);
    QString                         detectPhysicalCoreCountLinux() const;

    void                            appendToSimulationLog(const QByteArray &data);
    QString                         simulationLogFilePath(const QString &modelFile = QString()) const;
    QStringList                     simulationLogCandidates(const QString &modelFile) const;
    void                            clearSimulationLog(bool startDiskCapture);
    void                            persistSimulationLogSnapshot();
    bool                            loadSimulationLogFromDisk(const QString &modelFile);

    QString                         detectRunDirFromLog() const;

    QString                         guessDefaultPalaceRunDir(const QString &modelFile, const QString &baseName) const;
    QString                         chooseSearchDir(const QString &detectedRunDir, const QString &defaultRunDir) const;

    QString                         findPalaceConfigJson(const QString &runDir) const;

    bool                            pathExistsPortable(const QString &path, const QString &distro, int timeoutMs) const;
    bool                            pathIsExecutablePortable(const QString &path, const QString &distro, int timeoutMs) const;
    QString                         toLinuxPathPortable(const QString &path, const QString &distro, int timeoutMs) const;

#ifdef Q_OS_WIN
    bool                            ensureWslAvailable(QString &outError) const;
    QString                         wslToWinPath(const QString &p) const;
#endif

    void                            setupWindowMenuDocks();
    void                            setupAssistantChatDock();
    void                            registerAssistantMcpTools();
    void                            configureAssistantAgent();

    void                            refreshSimToolOptions();
    void                            rebuildSimToolCombo();
#ifdef Q_OS_WIN
    enum class WslCheck { Unknown, Yes, No, NoAnswer };
    WslCheck                        wslExecutableCheck(const QString &base, const QString &suffix,
                                                       QStringList &pending) const;
    void                            startWslToolProbe(const QStringList &items, const QString &distro);
    void                            stopWslToolProbe();
#endif
    bool                            pathLooksValid(const QString &path, const QString &relativeExe = QString()) const;
    bool                            fileLooksValid(const QString &path) const;

    QVector<PortInfo>               parsePortsFromScript(const QString& script);
    static bool                     portsEqual(const QVector<PortInfo> &a, const QVector<PortInfo> &b);
    void                            appendParsedPortsToTable(const QVector<PortInfo>& ports);

private:
    Ui::MainWindow                  *m_ui;

    QList<QWidget*>                 m_tabWidgets;
    QStringList                     m_tabTitles;
    QMap<QString, int>              m_tabMap;
    QString                         m_gdsTopCell;   //!< First top-level cell of the GDS (gdstk top_level()[0])
    bool                            m_looseConversionRunning = false; //!< convert_loose_to_settings.py is running
    QPointer<QProcess>              m_looseConverterProcess;   //!< The running converter, if any
    QString                         m_testConverterPackageDir; //!< --package-dir for the converter (tests only)
    QString                         m_lastConversionBackup;    //!< Backup written by the last conversion
#ifdef EMSTUDIO_TESTING
    bool                            m_testConvertAccept = true;
    bool                            m_testConvertSwitchImports = false;
    QJsonObject                     m_testLastConversionReport;
#endif
    bool                            m_importingModelGds = false; //!< loadPythonModel is reading the model's GDS

    QString                         m_modelGdsKey;
    QString                         m_modelXmlKey;
    QString                         m_palacePythonOutput;

    QStringList                     m_cells;
    QSet<QPair<int, int>>           m_layers;
    GdsFileInfo                     m_gdsInfoCache;        //!< Last GDS read by updateGdsUserInfo()
    QString                         m_flatPolysKey;        //!< GDS version + top cell of m_flatPolys
    QVector<GdsFlatPolygon>         m_flatPolys;           //!< Last flattened top cell (all datatypes)
    bool                            m_layoutPathPatchedForRun = false; //!< On-disk script GdsFile temporarily GDS
    QString                         m_layoutPathPatchedScript;         //!< Model script path that was patched
    QStringList                     m_subLayers;
    QHash<QString, QString>         m_subLayerTypes;   //!< Stackup layer name -> type (conductor, sheet, via, ...)

    QHash<int, QString>             m_gdsToSubName;
    QHash<QString, int>             m_subNameToGds;
    QMap<QString, QString>          m_keywordTips;
    QVector<KeywordEntry>           m_keywordTable;   //!< keywords/<tool>.csv in file order (topics)
    QSet<QtProperty *>              m_settingTopicGroups;     //!< Topic group properties in "Simulation Settings"
    QSet<QString>                   m_collapsedSettingTopics; //!< Topics the user collapsed
    bool                            m_rebuildingSettingsGrid = false; //!< Ignore expand/collapse signals meanwhile
    QSet<QString>                   m_gridSettingKeys;        //!< Script keys the settings grid was last built from

    QMap<QString, QVariant>         m_preferences;
    QMap<QString, QVariant>         m_simSettings;
    QMap<QString, QVariant>         m_sysSettings;
    bool                            m_stackupHasOverridableVars = false;
    /*! Overrides read unquoted from the script (e.g. a loop variable): name -> value text. */
    QHash<QString, QString>         m_stackupOverrideExpressions;
    QPointer<class StackupEditor>   m_stackupEditor;
    ResultsViewer                  *m_resultsViewer = nullptr;
    QDockWidget                    *m_assistantDock = nullptr;
    AssistantChatPanel             *m_assistantChat = nullptr;
    AssistantMcp                   *m_assistantMcp = nullptr;
    AssistantAgent                 *m_assistantAgent = nullptr;
    QAction                        *m_actionAssistant = nullptr;
    QTableWidget                   *m_tblThermalObjects = nullptr;
    class LayoutLayerPanel         *m_layoutLayerPanel = nullptr;
    class QTabWidget               *m_layoutSideTabs = nullptr;    //!< "Layers | Markup" beside the layout
    class EmMarkupPanel            *m_markupPanel = nullptr;
    EmMarkup                        m_markup;                      //!< Markup of the current model (overlay + sidecar)
    QString                         m_markupPath;                  //!< Sidecar the markup belongs to ("" = no model path)
    QString                         m_markupLayoutKey;             //!< m_flatPolysKey the layout markup scan ran for
    bool                            m_markupDirty = false;
    bool                            m_syncingMarkupPorts = false;  //!< Markup ↔ Ports table update in progress
    QByteArray                      m_markupExportKey;             //!< Inputs of the last EM export (exportMarkup)
    QString                         m_markupExportPath;            //!< EM layout that export wrote
    QSet<int>                       m_markupStackLayers;           //!< GDS layers of the stackup (last preview)
    QStringList                     m_markupMetals;                //!< Stackup metals, bottom to top
    QHash<QString, int>             m_markupMetalGds;              //!< Metal name → GDS layer
    QMenu                          *m_newModelMenu = nullptr;      //!< File → New
    class QPushButton              *m_btnAddSetting = nullptr;     //!< "+ Add setting..." above the grid
    class QLineEdit                *m_settingsFilter = nullptr;    //!< Filter field above the grid
    mutable QHash<QString, bool>    m_pythonModuleCache;            //!< "python|module" → installed
    mutable QHash<QString, QString> m_gds2palaceVersionCache;       //!< "python|args|modelDir" → version or ""
#ifdef Q_OS_WIN
    QHash<QString, WslCheck>        m_wslExecChecks;                //!< WSL probe item → test -x result
    QPointer<QProcess>              m_wslProbeProcess;              //!< Running WSL tool path probe, if any
    QString                         m_wslProbeDistro;               //!< Distro of the running / last probe
#endif
    QWidget                        *m_layoutPaneSplit = nullptr;   //!< Layout view + Layers, moved between pages
    bool                            m_layoutOnFieldsPage = false;
    bool                            m_substrateIso3d = false;       //!< Substrate's 2D/3D while on Fields
    QString                         m_fieldNoDumpLoggedKey;         //!< Run folder whose "no field dump" note was logged
    LayoutView::ViewState           m_substrateViewState;
    LayoutView::ViewState           m_fieldsViewState;
    QTimer                         *m_fieldSliceDebounce = nullptr;
    qreal                           m_pendingFieldZUm = 0.0;
    bool                            m_pendingFieldLog = false;
    bool                            m_fieldExportBusy = false;
    bool                            m_fieldPreferAutoZ = true;
    bool                            m_fieldRefreshForce = false;
    bool                            m_fieldExportRestartPending = false;
    int                             m_fieldExportToken = 0;
    QString                         m_fieldLastDumpPath;
    QString                         m_fieldExportOutDir;
    qreal                           m_fieldLastVolumeClipZUm = 0.0;
    bool                            m_fieldLastVolumeLog = false;
    QString                         m_layoutPreviewKey;
    QString                         m_simToolBeforeSwitch;   //!< Tool key before the last tool list change
    QString                         m_layoutPreviewPurposes; //!< Datatypes the preview was built with ("0,2")
    int                             m_layoutPreviewHold = 0;        //!< > 0: refreshLayoutPreview() only marks pending
    bool                            m_layoutPreviewPending = false; //!< A refresh was asked for while held
    bool                            m_regionPreviewWanted = false;  //!< QSettings LayoutPreview/regionPreview (kept if markup not ready yet)
    bool                            m_layoutPreviewLoad2d = false;  //!< Next refresh forces Top2D (model load); Ctrl+S must not
#ifdef EMSTUDIO_TESTING
    int                             m_layoutPreviewRefreshCount = 0; //!< Preview builds (test hook)
#endif
    QString                         m_fieldDumpSearchDir;
    QVector<FieldChoice>            m_fieldChoices;
    int                             m_fieldChoiceIndex = 0;
    QString                         m_fieldChoicesKey;     //!< runDir|source of m_fieldChoices
    int                             m_fieldLastCycle = 1;
    QProcess                       *m_fieldChoicesProcess = nullptr; //!< Async field_io.py --list
    bool                            m_fieldChoicesRestartPending = false;
    QProcess                       *m_fieldExportProcess = nullptr;
    QProcess                       *m_fieldVolumeViewerProcess = nullptr;
    QPointer<QFrame>                m_fieldVolumeViewerSplash;
    QByteArray                      m_fieldVolumeViewerOutput;
    QProcess                       *m_fieldVolumeServeProcess = nullptr;
    QString                         m_fieldVolumeServeDump;
    QByteArray                      m_fieldVolumeServeStdout;
    int                             m_fieldVolumeServeToken = 0;
    bool                            m_fieldVolumeServeReady = false;

    bool                            m_headless = false;
    QString                         m_simulationLogPath;
    QString                         m_thinDielectricNoted;      // last Log note of drawSubstrate, not repeated
    bool                            m_blockPortChanges;
    bool                            m_blockPortSelectSync = false;

    QProcess                        *m_simProcess = nullptr;

    QtVariantPropertyManager        *m_variantManager = nullptr;
    QtTreePropertyBrowser           *m_propertyBrowser = nullptr;
    QtVariantProperty               *m_simSettingsGroup = nullptr;

    static constexpr int            kMaxRecentPythonModels = 5;

    QMenu*                          m_menuRecent = nullptr;
    QVector<QAction*>               m_recentModelActions;

    PythonParser::Result            m_curPythonData;

    PalacePhase                     m_palacePhase = PalacePhase::None;

};

#endif // MAINWINDOW_H
