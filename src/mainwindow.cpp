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

#include <QCoreApplication>
#include <QTabWidget>
#include <QPainterPath>
#include <QMenu>
#include <QFile>
#include <QDebug>
#include <cstring>
#include <QTimer>
#include <QDateTime>
#include <QAction>
#include <QPointer>
#include <QProcess>
#include <QFileInfo>
#include <QSettings>
#include <QJsonArray>
#include <QJsonValue>
#include <QJsonObject>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QScrollBar>
#include <QFileDialog>
#include <QTextStream>
#include <QMessageBox>
#include <QCloseEvent>
#include <QSignalBlocker>
#include <QPushButton>
#include <QLineEdit>
#include <QTreeWidget>
#include <QStandardPaths>
#include <QProcessEnvironment>
#include <QApplication>
#include <QFontDatabase>
#include <QFontInfo>
#include <QDir>
#include <QDirIterator>
#include <QSplitter>
#include <QLabel>
#include <QVBoxLayout>
#include <QFrame>
#include <QDockWidget>
#include <QPixmap>
#include <QSet>
#include <QEventLoop>
#include <QShortcut>
#include <QKeySequence>
#include <algorithm>

#include "extension/variantmanager.h"
#include "appsettings.h"
#include "extension/variantfactory.h"

#include "QtPropertyBrowser/qtvariantproperty.h"
#include "QtPropertyBrowser/qttreepropertybrowser.h"

#include "about.h"
#include "wslHelper.h"
#include "toolautodetect.h"
#include "mainwindow.h"
#include "preferences.h"
#include "ui_mainwindow.h"
#include "substrateview.h"
#include "layoutview.h"
#include "layoutfile.h"
#include "layoutlayerpanel.h"
#include "emmarkuppanel.h"
#include "emexport.h"
#include "gdslayout.h"
#include "substrate.h"
#include "stackupeditor.h"
#include "resultsviewer.h"
#include "assistantchatpanel.h"
#include "assistantmcp.h"
#include "assistantagent.h"
#include "securestore.h"
#include "pythonparser.h"
#include "pythoneditor.h"
#include "keywordseditor.h"
#include "keybindingsdialog.h"
#include "sanitycheck.h"

#include <QRegularExpression>


/*!*******************************************************************************************************************
 * \brief Checks whether a string represents an integer value.
 *
 * Converts the trimmed string using QString::toInt() and returns whether the conversion
 * succeeded. Useful to distinguish between numeric GDS layer labels and named layers.
 *
 * \param s  Input string to test.
 * \return   True if \a s can be parsed as an integer (after trimming); otherwise false.
 **********************************************************************************************************************/
static bool strIsInt(const QString& s)
{
    bool ok=false; s.trimmed().toInt(&ok); return ok;
}

/*!*******************************************************************************************************************
 * \brief Adds an item to a combo box only if it does not already exist.
 *
 * This helper is similar to ensureComboHasItem() and is used when a lightweight
 * uniqueness guard is needed while building/updating the list of items.
 * No-op when \a box is nullptr.
 *
 * \param box   Target QComboBox.
 * \param text  Item text to add if missing.
 **********************************************************************************************************************/
static void addUnique(QComboBox* box, const QString& text)
{
    if (!box) return;
    if (box->findText(text) < 0) box->addItem(text);
}

/*!*******************************************************************************************************************
 * \brief Comparator that sorts numbers before non-numbers, with numeric strings
 *        sorted by value and non-numeric strings sorted lexicographically.
 *
 * Examples of the resulting order: "1", "2", "10", "TopMetal1", "Via1".
 *
 * \param a  First string.
 * \param b  Second string.
 * \return   True if \a a should come before \a b according to the described policy.
 **********************************************************************************************************************/
static bool numFirstComparator(const QString& a, const QString& b)
{
    bool oka=false, okb=false;
    const int ia = a.toInt(&oka);
    const int ib = b.toInt(&okb);
    if (oka && okb) return ia < ib;            // both numbers → numeric sort
    if (oka != okb) return oka;                // numbers before non-numbers
    return QString::localeAwareCompare(a, b) < 0;
}

/*!*******************************************************************************************************************
 * \brief Rebuilds a combo box’s items using the current layer mapping and target mode,
 *        while preserving the current selection.
 *
 * The function iterates the existing items, converts each entry using the provided
 * GDS<->Name maps depending on \a namesMode, de-duplicates entries, and then repopulates
 * the combo box with a deterministically sorted list:
 *  - Names mode: locale-aware alphabetical sort.
 *  - Numbers mode: numeric strings first (by value), then non-numeric names.
 *
 * If the current selection can be mapped to the target mode, it is converted and re-selected.
 * If it cannot be found after rebuilding, it is appended and selected as a fallback.
 *
 * \param box         Combo box to rebuild (no-op if nullptr).
 * \param gdsToName   Map from GDS layer number to substrate layer name.
 * \param nameToGds   Reverse map from substrate layer name to GDS layer number.
 * \param namesMode   True to display names, false to display numeric GDS layers.
 **********************************************************************************************************************/
static void rebuildComboWithMapping(QComboBox* box,
                                    const QHash<int, QString>& gdsToName,
                                    const QHash<QString, int>& nameToGds,
                                    bool namesMode)
{
    if (!box) return;

    QString cur = box->currentText().trimmed();

    QStringList newItems;
    QSet<QString> seen;

    const int N = box->count();
    newItems.reserve(N);
    for (int i = 0; i < N; ++i) {
        QString t = box->itemText(i).trimmed();
        bool ok=false; const int n = t.toInt(&ok);

        if (namesMode) {
            if (ok && gdsToName.contains(n)) t = gdsToName.value(n);
        } else {
            if (!ok && nameToGds.contains(t)) t = QString::number(nameToGds.value(t));
        }

        if (!seen.contains(t)) { newItems << t; seen.insert(t); }
    }

    if (namesMode) {
        std::sort(newItems.begin(), newItems.end(),
                  [](const QString& a, const QString& b){
                      return QString::localeAwareCompare(a, b) < 0;
                  });
    } else {
        std::sort(newItems.begin(), newItems.end(), numFirstComparator);
    }

    if (namesMode) {
        bool ok=false; int n = cur.toInt(&ok);
        if (ok && gdsToName.contains(n)) cur = gdsToName.value(n);
    } else {
        if (nameToGds.contains(cur)) cur = QString::number(nameToGds.value(cur));
    }

    // The selection is the same layer before and after; observers (layout preview, Save state) must
    // not see the empty selection of the intermediate clear().
    const QSignalBlocker blocker(box);
    box->clear();
    box->addItems(newItems);
    int idx = box->findText(cur);
    if (idx < 0 && !cur.isEmpty()) { box->addItem(cur); idx = box->count()-1; }
    if (idx >= 0) box->setCurrentIndex(idx);
}

/*!*******************************************************************************************************************
 * \brief Constructs the main window and initializes all components and settings.
 * \param parent Pointer to the parent widget, default is nullptr.
 **********************************************************************************************************************/
MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_ui(new Ui::MainWindow)
    , m_blockPortChanges(false)
{
    m_ui->setupUi(this);

    this->setWindowTitle("EMStudio");
    this->setWindowIcon(QIcon(":/logo"));

    connect(m_ui->tblPorts, &QTableWidget::itemChanged, this,
            [this](QTableWidgetItem*){
                if (m_blockPortChanges) return;
                setStateChanged();
                pullPortsTableIntoMarkup();
            });
    connect(m_ui->tblPorts, &QTableWidget::itemSelectionChanged,
            this, &MainWindow::onPortsTableSelectionChanged);

    if (m_ui->substrateView) {
        connect(m_ui->substrateView, &SubstrateView::layerClicked,
                this, &MainWindow::onSubstrateLayerClicked);
    }
    if (m_ui->layoutView) {
        connect(m_ui->layoutView, &LayoutView::layerClicked,
                this, &MainWindow::onLayoutLayerClicked);
        connect(m_ui->layoutView, &LayoutView::layerClicked,
                this, [this](const QString &name, const QString &, int) {
                    if (m_ui->substrateView)
                        m_ui->substrateView->setHighlightedLayer(name);
                });
        connect(m_ui->substrateView, &SubstrateView::layerClicked,
                this, [this](const QString &name, const QString &) {
                    if (m_ui->layoutView)
                        m_ui->layoutView->setHighlightedLayer(name);
                });
        connect(m_ui->substrateView, &SubstrateView::highlightCleared,
                this, [this]() {
                    if (m_ui->layoutView)
                        m_ui->layoutView->clearHighlight();
                    if (m_layoutLayerPanel)
                        m_layoutLayerPanel->clearHighlight();
                });
        connect(m_ui->layoutView, &LayoutView::highlightCleared,
                this, [this]() {
                    if (m_ui->substrateView)
                        m_ui->substrateView->clearHighlight();
                    if (m_layoutLayerPanel)
                        m_layoutLayerPanel->clearHighlight();
                });
        connect(m_ui->layoutView, &LayoutView::layerClicked,
                this, [this](const QString &name, const QString &, int) {
                    if (m_layoutLayerPanel)
                        m_layoutLayerPanel->setHighlightedName(name);
                });
        connect(m_ui->substrateView, &SubstrateView::layerClicked,
                this, [this](const QString &name, const QString &) {
                    if (m_layoutLayerPanel)
                        m_layoutLayerPanel->setHighlightedName(name);
                });
        connect(m_ui->layoutView, &LayoutView::fieldModeChanged,
                this, &MainWindow::onLayoutFieldModeChanged);
        // The Fields page owns Field mode: no toggle on the view, Shift+F switches pages.
        m_ui->layoutView->setFieldToggleVisible(false);
        connect(m_ui->layoutView, &LayoutView::fieldPageRequested,
                this, [this](bool on) {
                    showRunControlPage(on ? QStringLiteral("Fields") : QStringLiteral("Substrate"));
                });
        connect(m_ui->layoutView, &LayoutView::fieldExternalVolumeRequested,
                this, &MainWindow::openFieldVolumeExternalViewer);
        connect(m_ui->layoutView, &LayoutView::fieldSliceRequest,
                this, &MainWindow::onLayoutFieldSliceRequest);
        connect(m_ui->layoutView, &LayoutView::fieldHotZRequest,
                this, &MainWindow::onLayoutFieldHotZRequest);
        connect(m_ui->layoutView, &LayoutView::fieldChoiceChanged,
                this, &MainWindow::onLayoutFieldChoiceChanged);
        if (!m_fieldSliceDebounce) {
            m_fieldSliceDebounce = new QTimer(this);
            m_fieldSliceDebounce->setSingleShot(true);
            m_fieldSliceDebounce->setInterval(250);
            connect(m_fieldSliceDebounce, &QTimer::timeout, this, [this]() {
                const bool force = m_fieldRefreshForce;
                m_fieldRefreshForce = false;
                refreshFieldOverlay(force);
            });
        }
        if (m_ui->layoutView->isFieldMode())
            scheduleFieldOverlayRefresh(false);
    }

    setupLayoutLayerPanel();

    if (m_ui->splitterStackLayout) {
        m_ui->splitterStackLayout->setStretchFactor(0, 1);
        m_ui->splitterStackLayout->setStretchFactor(1, 1);
    }

    connect(m_ui->editRunPythonScript, &QTextEdit::textChanged,
            this, [this]() {
                setStateChanged();
            });

    addDockWidget(Qt::BottomDockWidgetArea, m_ui->dockLog);

    m_ui->btnAddPort->setEnabled(false);

    m_ui->btnShowInKlayout->setIcon(QIcon(QStringLiteral(":/klayout")));
    m_ui->btnShowInKlayout->setToolTip(tr("Show layout in KLayout"));

    setupTabMapping();
    showTab(m_tabMap.value("Main", 0));
    updateOutputPageVisibility();

    loadSettings();
    restoreMarkupPreviewFromSettings();
    initRecentMenu();
    setupSettingsPanel();
    setupGlobalShortcuts();
    setupNewModelMenu();
    applyNavigationStyle();
    applyLayoutPreviewPreferences();

    connect(m_ui->editRunPythonScript, &PythonEditor::sigFontSizeChanged,
            this, [=](qreal newSize){
                m_sysSettings["PYTHON_EDITOR_FONT_SIZE"] = newSize;
            });

    connect(m_ui->cbxTopCell, &QComboBox::currentTextChanged,
            this, &MainWindow::onTopCellChanged);

    connect(m_ui->cbxSimTool, &QComboBox::currentTextChanged,
            this, &MainWindow::updateBoundaryOptionsForCurrentTool);
    // Only a choice by the user (not File > New or a model load) warns about switching an open model.
    connect(m_ui->cbxSimTool, QOverload<int>::of(&QComboBox::activated),
            this, [this](int) { warnAboutToolSwitch(); });

    if (m_sysSettings.contains("PYTHON_EDITOR_FONT_SIZE")) {
        qreal size = m_sysSettings["PYTHON_EDITOR_FONT_SIZE"].toDouble();
        if (size > 4.0 && size < 80.0)
            m_ui->editRunPythonScript->setEditorFontSize(size);
    }

    if (m_ui->splitterStackup) {
        m_ui->splitterStackup->setStretchFactor(0, 1);
        m_ui->splitterStackup->setStretchFactor(1, 3);
        const QByteArray splitState =
            m_sysSettings.value(QStringLiteral("STACKUP_SPLITTER_STATE")).toByteArray();
        if (!splitState.isEmpty())
            m_ui->splitterStackup->restoreState(splitState);
    }

    if (m_ui->cbShowStackupOverrides) {
        const bool showOverrides =
            m_sysSettings.value(QStringLiteral("SHOW_STACKUP_OVERRIDES"), true).toBool();
        QSignalBlocker blocker(m_ui->cbShowStackupOverrides);
        m_ui->cbShowStackupOverrides->setChecked(showOverrides);
    }
    applyStackupOverridesVisibility();

    updateSubLayerNamesCheckboxState();

    updateEditStackupButtonState();

    // Fixed-pitch log font, sized in points so HiDPI scaling still applies.
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    const qreal pt = QFontInfo(QApplication::font()).pointSizeF();
    if (pt > 0.0)
        mono.setPointSizeF(pt);
    m_ui->editSimulationLog->setFont(mono);

    //hide python code button and text line
    m_ui->lblRunPythonScript->setVisible(false);
    m_ui->btnRunPythonScript->setVisible(false);
    m_ui->txtRunPythonScript->setVisible(false);

    setupAssistantChatDock();
    setupWindowMenuDocks();

    refreshKeywordTipsForCurrentTool();

    refreshSimToolOptions();

    setupThermalObjectsUi();
    updateExcitationUiForCurrentTool();

    m_resultsViewer = new ResultsViewer(m_ui->tabResults);
    m_ui->verticalLayoutResults->addWidget(m_resultsViewer);
    connect(m_resultsViewer, &ResultsViewer::logMessage, this, [this](const QString &text) {
        appendToSimulationLog(text.toUtf8());
    });
    syncResultsViewerHostPython();

    setStateSaved();
}

/*!*******************************************************************************************************************
 * \brief Destructor of the MainWindow class. Cleans up UI resources.
 **********************************************************************************************************************/
MainWindow::~MainWindow()
{
    // Child processes (converter, simulation, Field 3D viewer, field export / serve) are destroyed by
    // ~QObject after this body has deleted m_ui. ~QProcess kills a running process and emits finished(),
    // whose slots use m_ui: stop them here, without calling back into a window that is being destroyed.
    const QList<QProcess *> processes = findChildren<QProcess *>(QString(), Qt::FindDirectChildrenOnly);
    for (QProcess *proc : processes) {
        proc->disconnect();
        if (proc->state() != QProcess::NotRunning) {
            proc->kill();
            proc->waitForFinished(2000);
        }
    }
#ifdef Q_OS_WIN
    stopWslToolProbe();
#endif
    delete m_ui;
}

void MainWindow::showEvent(QShowEvent* e)
{
    QMainWindow::showEvent(e);
    static bool once = false;
    if (once) return;
    once = true;

    QTimer::singleShot(0, this, [this](){
        updateBoundaryTooltipsForCurrentTool();
    });
}

/*!*******************************************************************************************************************
 * \brief Slot: reacts to changes of the selected top cell (cbxTopCell).
 *
 * Updates the simulation state key "TopCell" (and the canonical "gds_cellname") and, if the Python editor
 * is not modified by the user, synchronizes the generated script by updating the
 * \c gds_cellname assignment via applyGdsAndXmlPaths().
 *
 * The function is intentionally conservative:
 * - If the editor contains unsaved user edits (document()->isModified()), it does not overwrite the text.
 * - It preserves cursor and scroll position when updating the editor content.
 *
 * \param text Newly selected top cell name.
 **********************************************************************************************************************/
void MainWindow::onTopCellChanged(const QString &text)
{
    const QString top = text.trimmed();
    if (top.isEmpty())
        return;

    m_simSettings[QStringLiteral("TopCell")] = top;
    m_simSettings[QStringLiteral("gds_cellname")] = top;
    m_simSettings[QStringLiteral("cellname")] = top;

    // Keep Simulation Settings properties in sync when the model exposes them.
    if (m_simSettingsGroup && m_variantManager) {
        QSignalBlocker blocker(m_variantManager);
        forEachSimSettingProperty([&](QtProperty *prop) {
            const QString name = prop->propertyName();
            if (name.compare(QLatin1String("cellname"), Qt::CaseInsensitive) == 0
                || name.compare(QLatin1String("gds_cellname"), Qt::CaseInsensitive) == 0) {
                m_variantManager->setValue(prop, top);
            }
        });
    }

    QString script = m_ui->editRunPythonScript->toPlainText();
    if (script.trimmed().isEmpty()) {
        setStateChanged();
        refreshLayoutPreview();
        return;
    }

    // Always patch cellname lines — the dropdown is the UI source of truth for GDS cell.
    const QString simKeyLower = currentSimToolKey().toLower();
    applyGdsAndXmlPaths(script, simKeyLower);
    setEditorScriptPreservingState(script);

    setStateChanged();
    refreshLayoutPreview();
}

/*!*******************************************************************************************************************
 * \brief Connects Window menu actions with dock widgets and keeps their visibility in sync.
 *
 * Binds checkable actions from the "Window" menu to their corresponding QDockWidget
 * instances (Run Control and Log). The menu reflects whether a dock is closed
 * (\c QWidget::isHidden), not momentary \c isVisible — tabbed docks and window
 * minimize emit \c visibilityChanged(false) without closing the dock.
 *
 * Bidirectional sync without a signal blocker is unsafe: \c setChecked(false) would
 * emit \c toggled(false) → \c setVisible(false) and permanently close a dock that
 * was only temporarily invisible.
 **********************************************************************************************************************/
void MainWindow::setupWindowMenuDocks()
{
    auto bind = [](QAction* act, QDockWidget* dock)
    {
        if (!act || !dock) return;

        act->setChecked(!dock->isHidden());

        QObject::connect(act, &QAction::toggled, dock, [dock](bool on) {
            dock->setVisible(on);
        });

        QObject::connect(dock, &QDockWidget::visibilityChanged, act,
                         [act, dock](bool) {
                             QSignalBlocker blocker(act);
                             act->setChecked(!dock->isHidden());
                         });
    };

    bind(m_ui->actionRun_Control, m_ui->dockRunControl);
    bind(m_ui->actionLog,         m_ui->dockLog);
    bind(m_actionAssistant,       m_assistantDock);
}

/*!*******************************************************************************************************************
 * \brief Creates the Assistant chat dock and places it beside the Log dock.
 **********************************************************************************************************************/
void MainWindow::setupAssistantChatDock()
{
    if (m_assistantDock)
        return;

    m_assistantDock = new QDockWidget(tr("Assistant"), this);
    m_assistantDock->setObjectName(QStringLiteral("dockAssistant"));
    m_assistantDock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::RightDockWidgetArea
                                     | Qt::LeftDockWidgetArea);
    m_assistantDock->setFeatures(QDockWidget::DockWidgetClosable
                                 | QDockWidget::DockWidgetMovable
                                 | QDockWidget::DockWidgetFloatable);

    m_assistantChat = new AssistantChatPanel(m_assistantDock);
    m_assistantDock->setWidget(m_assistantChat);
    m_assistantDock->setMinimumWidth(280);
    m_assistantDock->setMinimumHeight(160);

    addDockWidget(Qt::BottomDockWidgetArea, m_assistantDock);
    if (m_ui && m_ui->dockLog)
        splitDockWidget(m_ui->dockLog, m_assistantDock, Qt::Horizontal);

    m_actionAssistant = new QAction(tr("Assistant"), this);
    m_actionAssistant->setCheckable(true);
    m_actionAssistant->setChecked(true);
    if (m_ui && m_ui->menuWindow)
        m_ui->menuWindow->addAction(m_actionAssistant);

    m_assistantMcp = new AssistantMcp(this);
    registerAssistantMcpTools();
    m_assistantChat->setMcp(m_assistantMcp);

    m_assistantAgent = new AssistantAgent(this);
    m_assistantAgent->setMcp(m_assistantMcp);
    configureAssistantAgent();
    m_assistantChat->setAgent(m_assistantAgent);

    connect(m_assistantChat, &AssistantChatPanel::userMessageSubmitted, this,
            [this](const QString &text) {
                appendToSimulationLog(
                    QStringLiteral("[Assistant] user: %1\n").arg(text).toUtf8());
            });
}

void MainWindow::configureAssistantAgent()
{
    if (!m_assistantAgent)
        return;
    m_assistantAgent->configure(
        m_preferences.value(QStringLiteral("ASSISTANT_API_KEY")).toString(),
        m_preferences.value(QStringLiteral("ASSISTANT_BASE_URL"),
                            QStringLiteral("https://api.openai.com/v1")).toString(),
        m_preferences.value(QStringLiteral("ASSISTANT_MODEL"),
                            QStringLiteral("gpt-4o-mini")).toString());
    if (m_assistantChat)
        m_assistantChat->refreshModeUi();
}

/*!*******************************************************************************************************************
 * \brief Registers in-process MCP tools the Assistant chat can call.
 **********************************************************************************************************************/
void MainWindow::registerAssistantMcpTools()
{
    if (!m_assistantMcp)
        return;

    auto emptySchema = []() {
        QJsonObject s;
        s.insert(QStringLiteral("type"), QStringLiteral("object"));
        s.insert(QStringLiteral("properties"), QJsonObject());
        return s;
    };

    m_assistantMcp->registerTool(
        QStringLiteral("list_tools"),
        QStringLiteral("List registered MCP tools and descriptions."),
        emptySchema(),
        [this](const QJsonObject &) {
            QJsonObject out;
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("tools"), m_assistantMcp->toolsManifest());
            return out;
        });

    m_assistantMcp->registerTool(
        QStringLiteral("get_app_state"),
        QStringLiteral("Current simulation tool, GDS/XML paths, model file, and editor dirty flag."),
        emptySchema(),
        [this](const QJsonObject &) {
            QJsonObject out;
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("sim_tool"), currentSimToolKey());
            out.insert(QStringLiteral("gds"),
                       m_ui ? m_ui->txtGdsFile->text() : QString());
            out.insert(QStringLiteral("substrate_xml"),
                       m_ui ? m_ui->txtSubstrate->text() : QString());
            out.insert(QStringLiteral("top_cell"),
                       m_ui ? m_ui->cbxTopCell->currentText() : QString());
            out.insert(QStringLiteral("model_file"),
                       m_preferences.value(QStringLiteral("PALACE_MODEL_FILE")).toString());
            out.insert(QStringLiteral("python_script_path"),
                       m_ui ? m_ui->txtRunPythonScript->text() : QString());
            out.insert(QStringLiteral("current_tab"),
                       m_ui && m_ui->tabSettings
                           ? m_ui->tabSettings->tabText(m_ui->tabSettings->currentIndex())
                           : QString());
            out.insert(QStringLiteral("run_python_script"),
                       m_simSettings.value(QStringLiteral("RunPythonScript")).toString());
            out.insert(QStringLiteral("editor_modified"),
                       m_ui && m_ui->editRunPythonScript
                           && m_ui->editRunPythonScript->document()->isModified());
            out.insert(QStringLiteral("editor_chars"),
                       m_ui && m_ui->editRunPythonScript
                           ? m_ui->editRunPythonScript->toPlainText().size()
                           : 0);
            out.insert(QStringLiteral("editor_lines"),
                       m_ui && m_ui->editRunPythonScript
                           ? m_ui->editRunPythonScript->document()->blockCount()
                           : 0);
            return out;
        });

    {
        QJsonObject schema = emptySchema();
        QJsonObject props;
        QJsonObject gdsProp;
        gdsProp.insert(QStringLiteral("type"), QStringLiteral("string"));
        props.insert(QStringLiteral("gds"), gdsProp);
        QJsonObject xmlProp;
        xmlProp.insert(QStringLiteral("type"), QStringLiteral("string"));
        props.insert(QStringLiteral("substrate_xml"), xmlProp);
        QJsonObject cellProp;
        cellProp.insert(QStringLiteral("type"), QStringLiteral("string"));
        props.insert(QStringLiteral("top_cell"), cellProp);
        schema.insert(QStringLiteral("properties"), props);

        m_assistantMcp->registerTool(
            QStringLiteral("set_layout"),
            QStringLiteral("Set GDS path, substrate XML, and optional top cell in the Main tab."),
            schema,
            [this](const QJsonObject &args) {
                QString gds = args.value(QStringLiteral("gds")).toString().trimmed();
                QString xml =
                    args.value(QStringLiteral("substrate_xml")).toString().trimmed();
                const QString cell = args.value(QStringLiteral("top_cell")).toString().trimmed();

                QJsonObject out;
                if (gds.isEmpty() && xml.isEmpty()) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"),
                               QStringLiteral("Need at least gds or substrate_xml"));
                    return out;
                }

                // Expand truncated folder prefixes / project dirs into concrete files.
                if ((!gds.isEmpty() && !QFileInfo::exists(gds))
                    || (!xml.isEmpty() && !QFileInfo::exists(xml))
                    || (QFileInfo(gds).isDir()) || (QFileInfo(xml).isDir())) {
                    QString rgds, rxml, rcell, rpy;
                    const QString hint = !gds.isEmpty() ? gds : xml;
                    AssistantMcp::extractLayoutPaths(
                        QStringLiteral("load gds from: %1").arg(hint),
                        &rgds, &rxml, &rcell, &rpy);
                    if (!rgds.isEmpty()
                        && (gds.isEmpty() || !QFileInfo::exists(gds) || QFileInfo(gds).isDir()))
                        gds = rgds;
                    if (!rxml.isEmpty()
                        && (xml.isEmpty() || !QFileInfo::exists(xml) || QFileInfo(xml).isDir()))
                        xml = rxml;
                }

                if (!gds.isEmpty()) {
                    if (!QFileInfo::exists(gds)) {
                        out.insert(QStringLiteral("ok"), false);
                        out.insert(QStringLiteral("error"),
                                   QStringLiteral("GDS not found: %1").arg(gds));
                        return out;
                    }
                    setGdsFile(gds);
                    m_simSettings[QStringLiteral("GdsFile")] = gds;
                    m_sysSettings[QStringLiteral("GdsDir")] =
                        QFileInfo(gds).absolutePath();
                }

                if (!xml.isEmpty()) {
                    if (!QFileInfo::exists(xml)) {
                        out.insert(QStringLiteral("ok"), false);
                        out.insert(QStringLiteral("error"),
                                   QStringLiteral("Substrate XML not found: %1").arg(xml));
                        return out;
                    }
                    setSubstrateFile(xml);
                }

                if (!cell.isEmpty()) {
                    m_simSettings[QStringLiteral("TopCell")] = cell;
                    setTopCell(cell);
                    if (m_ui && m_ui->cbxTopCell->currentText() != cell) {
                        // Cell may appear after GDS reload; keep requested name in settings.
                        m_simSettings[QStringLiteral("gds_cellname")] = cell;
                    }
                }

                refreshLayoutPreview();
                updateSubLayerNamesCheckboxState();

                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("gds"),
                           m_ui ? m_ui->txtGdsFile->text() : gds);
                out.insert(QStringLiteral("substrate_xml"),
                           m_ui ? m_ui->txtSubstrate->text() : xml);
                out.insert(QStringLiteral("top_cell"),
                           m_ui ? m_ui->cbxTopCell->currentText() : cell);
                return out;
            });
    }

    {
        QJsonObject schema = emptySchema();
        QJsonObject props;
        QJsonObject pathProp;
        pathProp.insert(QStringLiteral("type"), QStringLiteral("string"));
        props.insert(QStringLiteral("path"), pathProp);
        schema.insert(QStringLiteral("properties"), props);

        m_assistantMcp->registerTool(
            QStringLiteral("load_model"),
            QStringLiteral("Load a Python model (.py) — same as File → Load Python Model "
                           "(sets GDS/XML/ports from the script). "
                           "Accepts a .py path, a project folder, or a unique truncated "
                           "folder prefix (e.g. …/palace/induc → inductor_500pH)."),
            schema,
            [this](const QJsonObject &args) {
                QString path = args.value(QStringLiteral("path")).toString().trimmed();
                QJsonObject out;
                if (path.isEmpty()) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"), QStringLiteral("Missing path"));
                    return out;
                }
                // Expand truncated folders / pick *.py from a project dir.
                if (!path.endsWith(QLatin1String(".py"), Qt::CaseInsensitive)
                    || !QFileInfo::exists(path)) {
                    QString gds, xml, cell, modelPy;
                    AssistantMcp::extractLayoutPaths(
                        QStringLiteral("load model from: %1").arg(path),
                        &gds, &xml, &cell, &modelPy);
                    if (!modelPy.isEmpty())
                        path = modelPy;
                }
                if (!QFileInfo::exists(path)) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"),
                               QStringLiteral("Model file not found: %1").arg(path));
                    return out;
                }
                if (!loadPythonModel(path)) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"),
                               QStringLiteral("Model could not be loaded: %1").arg(path));
                    return out;
                }
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("model"), path);
                out.insert(QStringLiteral("gds"),
                           m_ui ? m_ui->txtGdsFile->text() : QString());
                out.insert(QStringLiteral("substrate_xml"),
                           m_ui ? m_ui->txtSubstrate->text() : QString());
                out.insert(QStringLiteral("ports_rows"),
                           m_ui && m_ui->tblPorts ? m_ui->tblPorts->rowCount() : 0);
                out.insert(QStringLiteral("sim_tool"), currentSimToolKey());
                return out;
            });
    }

    m_assistantMcp->registerTool(
        QStringLiteral("get_preferences"),
        QStringLiteral("Read selected Preferences keys used for solvers and Python."),
        emptySchema(),
        [this](const QJsonObject &) {
            static const QStringList keys = {
                QStringLiteral("PALACE_INSTALL_PATH"),
                QStringLiteral("PALACE_RUN_SCRIPT"),
                QStringLiteral("PALACE_RUN_MODE"),
                QStringLiteral("PALACE_PYTHON"),
                QStringLiteral("PALACE_WSL_PYTHON"),
                QStringLiteral("WSL_DISTRO"),
                QStringLiteral("ELMER_SOLVER_PATH"),
                QStringLiteral("ELMER_PYTHON"),
                QStringLiteral("Python Path"),
                QStringLiteral("FIELD_VIEWER_PYTHON"),
                QStringLiteral("MODEL_TEMPLATES_DIR"),
                QStringLiteral("SIMULATION_TOOL_KEY"),
            };
            QJsonObject prefs;
            for (const QString &k : keys)
                prefs.insert(k, QJsonValue::fromVariant(m_preferences.value(k)));
            QJsonObject out;
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("preferences"), prefs);
            return out;
        });

    {
        QJsonObject schema = emptySchema();
        QJsonObject props;
        QJsonObject keyProp;
        keyProp.insert(QStringLiteral("type"), QStringLiteral("string"));
        props.insert(QStringLiteral("key"), keyProp);
        QJsonObject valProp;
        valProp.insert(QStringLiteral("type"), QStringLiteral("string"));
        props.insert(QStringLiteral("value"), valProp);
        schema.insert(QStringLiteral("properties"), props);

        m_assistantMcp->registerTool(
            QStringLiteral("set_preference"),
            QStringLiteral("Set a whitelisted preference key and save settings."),
            schema,
            [this](const QJsonObject &args) {
                const QString key = args.value(QStringLiteral("key")).toString().trimmed();
                const QString value = args.value(QStringLiteral("value")).toString();
                static const QSet<QString> allowed = {
                    QStringLiteral("PALACE_INSTALL_PATH"),
                    QStringLiteral("PALACE_RUN_SCRIPT"),
                    QStringLiteral("PALACE_RUN_MODE"),
                    QStringLiteral("PALACE_PYTHON"),
                    QStringLiteral("PALACE_WSL_PYTHON"),
                    QStringLiteral("WSL_DISTRO"),
                    QStringLiteral("ELMER_SOLVER_PATH"),
                    QStringLiteral("ELMER_PYTHON"),
                    QStringLiteral("Python Path"),
                    QStringLiteral("FIELD_VIEWER_PYTHON"),
                    QStringLiteral("MODEL_TEMPLATES_DIR"),
                };
                QJsonObject out;
                if (!allowed.contains(key)) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"),
                               QStringLiteral("Preference key not allowed: %1").arg(key));
                    return out;
                }
                if (key == QStringLiteral("PALACE_RUN_MODE")) {
                    bool ok = false;
                    const int mode = value.toInt(&ok);
                    if (!ok) {
                        out.insert(QStringLiteral("ok"), false);
                        out.insert(QStringLiteral("error"),
                                   QStringLiteral("PALACE_RUN_MODE must be an integer"));
                        return out;
                    }
                    m_preferences[key] = mode;
                } else {
                    m_preferences[key] = value;
                }
                saveSettings();
                refreshSimToolOptions();
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("key"), key);
                out.insert(QStringLiteral("value"), QJsonValue::fromVariant(m_preferences.value(key)));
                return out;
            });
    }

    {
        QJsonObject schema = emptySchema();
        QJsonObject props;
        QJsonObject applyProp;
        applyProp.insert(QStringLiteral("type"), QStringLiteral("boolean"));
        props.insert(QStringLiteral("apply"), applyProp);
        schema.insert(QStringLiteral("properties"), props);

        m_assistantMcp->registerTool(
            QStringLiteral("generate_default_model"),
            QStringLiteral("Generate the default Python model for the current sim tool; "
                           "optionally apply it to the editor."),
            schema,
            [this](const QJsonObject &args) {
                const bool apply = args.value(QStringLiteral("apply")).toBool(false);
                const QString key = normalizeSimToolKey(currentSimToolKey());
                QString script;
                QString templateName;
                if (key == QLatin1String("openems")) {
                    script = createDefaultOpenemsScript();
                    templateName = QStringLiteral("openems");
                } else if (key.contains(QLatin1String("thermal"))) {
                    script = createDefaultElmerThermalScript();
                    templateName = QStringLiteral("elmer_thermal");
                } else if (isElmerFamilyKey(key)) {
                    script = createDefaultElmerEmScript();
                    templateName = QStringLiteral("elmer_em");
                } else {
                    script = createDefaultPalaceScript();
                    templateName = QStringLiteral("palace");
                }

                QJsonObject out;
                if (script.trimmed().isEmpty()) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"),
                               QStringLiteral("Template empty or missing for tool '%1'").arg(key));
                    return out;
                }

                if (apply && m_ui && m_ui->editRunPythonScript) {
                    m_ui->editRunPythonScript->setPlainText(script);
                    m_ui->editRunPythonScript->document()->setModified(true);
                    // Template may already contain add_port lines — pull them into Ports tab.
                    if (m_ui->tblPorts)
                        m_ui->tblPorts->setRowCount(0);
                    importPortsFromEditor();
                    setStateChanged();
                }

                const int previewLen = qMin(1200, script.size());
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("tool"), key);
                out.insert(QStringLiteral("template"), templateName);
                out.insert(QStringLiteral("applied"), apply);
                out.insert(QStringLiteral("chars"), script.size());
                out.insert(QStringLiteral("ports_rows"),
                           m_ui && m_ui->tblPorts ? m_ui->tblPorts->rowCount() : 0);
                out.insert(QStringLiteral("preview"), script.left(previewLen));
                return out;
            });
    }

    m_assistantMcp->registerTool(
        QStringLiteral("import_ports"),
        QStringLiteral("Import simulation ports from the Python editor into the Ports tab."),
        emptySchema(),
        [this](const QJsonObject &) {
            QJsonObject out;
            if (!m_ui || !m_ui->tblPorts || !m_ui->editRunPythonScript) {
                out.insert(QStringLiteral("ok"), false);
                out.insert(QStringLiteral("error"), QStringLiteral("UI not ready"));
                return out;
            }
            m_ui->tblPorts->setRowCount(0);
            importPortsFromEditor();
            const int rows = m_ui->tblPorts->rowCount();
            out.insert(QStringLiteral("ok"), rows > 0);
            out.insert(QStringLiteral("ports_rows"), rows);
            if (rows == 0) {
                out.insert(QStringLiteral("error"),
                           QStringLiteral(
                               "No add_port(...) found in the editor. "
                               "Load an example .py or use add_ports_from_layout."));
            }
            return out;
        });

    m_assistantMcp->registerTool(
        QStringLiteral("add_ports_from_layout"),
        QStringLiteral("Create Ports-tab rows from GDS layers 201–299 (layout markers P1/P2/…). "
                       "from/to layers stay empty for you to set; syncs into the Python script."),
        emptySchema(),
        [this](const QJsonObject &) {
            QJsonObject out;
            if (!m_ui || !m_ui->tblPorts) {
                out.insert(QStringLiteral("ok"), false);
                out.insert(QStringLiteral("error"), QStringLiteral("UI not ready"));
                return out;
            }
            if (m_layers.isEmpty())
                updateGdsUserInfo();

            QList<int> portLayers;
            for (const auto &pair : m_layers) {
                const int gds = pair.first;
                if (gds >= 201 && gds <= 299)
                    portLayers.append(gds);
            }
            std::sort(portLayers.begin(), portLayers.end());
            portLayers.erase(std::unique(portLayers.begin(), portLayers.end()), portLayers.end());

            if (portLayers.isEmpty()) {
                out.insert(QStringLiteral("ok"), false);
                out.insert(QStringLiteral("error"),
                           QStringLiteral("No GDS layers in 201–299 (port markers) found. "
                                          "Load a GDS with P1/P2-style port layers first."));
                return out;
            }

            rebuildLayerMapping();
            QVector<PortInfo> ports;
            ports.reserve(portLayers.size());
            int n = 1;
            QJsonArray created;
            for (int gds : portLayers) {
                PortInfo p;
                p.portnumber = n++;
                p.voltage = 1.0;
                p.z0 = 50.0;
                p.sourceLayer = QString::number(gds);
                p.sourceIsNumber = true;
                p.direction = QStringLiteral("z");
                ports.append(p);

                QJsonObject row;
                row.insert(QStringLiteral("port"), p.portnumber);
                row.insert(QStringLiteral("source_layernum"), gds);
                created.append(row);
            }

            m_ui->tblPorts->setRowCount(0);
            appendParsedPortsToTable(ports);

            // Write port block into the editor when possible.
            if (m_ui->editRunPythonScript) {
                QString script = m_ui->editRunPythonScript->toPlainText();
                const QString portCode = buildPortCodeFromGuiTable();
                if (!portCode.isEmpty()) {
                    replaceOrInsertPortSection(script, portCode);
                    m_ui->editRunPythonScript->setPlainText(script);
                    m_ui->editRunPythonScript->document()->setModified(true);
                }
            }

            setStateChanged();
            refreshLayoutPreview();

            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("ports_rows"), m_ui->tblPorts->rowCount());
            out.insert(QStringLiteral("ports"), created);
            out.insert(QStringLiteral("note"),
                       QStringLiteral(
                           "Source layers set from layout. "
                           "Set From/To on the Ports tab (e.g. Metal1 → TopMetal1), "
                           "then save — markers alone do not define stack terminals."));
            return out;
        });

    m_assistantMcp->registerTool(
        QStringLiteral("run_simulation"),
        QStringLiteral("Ask for confirmation, then start the current simulation backend."),
        emptySchema(),
        [this](const QJsonObject &) {
            QJsonObject out;
            const QString key = currentSimToolKey();
            if (key.trimmed().isEmpty()) {
                out.insert(QStringLiteral("ok"), false);
                out.insert(QStringLiteral("error"), QStringLiteral("No simulation tool selected"));
                return out;
            }
#ifndef EMSTUDIO_TESTING
            const auto answer = QMessageBox::question(
                this,
                tr("Assistant — run simulation"),
                tr("Start %1 simulation now?").arg(key),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No);
            if (answer != QMessageBox::Yes) {
                out.insert(QStringLiteral("ok"), false);
                out.insert(QStringLiteral("error"), QStringLiteral("Cancelled by user"));
                return out;
            }
#endif
            on_btnRun_clicked();
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("started"), true);
            out.insert(QStringLiteral("sim_tool"), key);
            return out;
        });

    {
        QJsonObject schema = emptySchema();
        QJsonObject props;
        QJsonObject exprProp;
        exprProp.insert(QStringLiteral("type"), QStringLiteral("string"));
        exprProp.insert(QStringLiteral("description"),
                        QStringLiteral("Expression e.g. db(S21,$1), cser($1), delay($1); "
                                       "shorthand S21 / delay also accepted"));
        props.insert(QStringLiteral("expression"), exprProp);
        QJsonObject freqProp;
        freqProp.insert(QStringLiteral("type"), QStringLiteral("number"));
        freqProp.insert(QStringLiteral("description"),
                        QStringLiteral("Optional default frequency in GHz (uses calculator spinbox if omitted)"));
        props.insert(QStringLiteral("frequency_ghz"), freqProp);
        schema.insert(QStringLiteral("properties"), props);

        m_assistantMcp->registerTool(
            QStringLiteral("eval_rf"),
            QStringLiteral("Evaluate an RF Results-calculator expression on the plotted Touchstone "
                           "curve(s). Opens Results + calculator, auto-selects $1 if needed, "
                           "writes the numeric result into the Result pane. "
                           "Examples: db(S21,$1), ph(S21,$1), cser($1), lser($1), delay($1)."),
            schema,
            [this](const QJsonObject &args) {
                QJsonObject out;
                if (!m_resultsViewer) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"), QStringLiteral("Results viewer not available"));
                    return out;
                }
                const int resultsIdx = m_tabMap.value(QStringLiteral("Results"), -1);
                if (resultsIdx >= 0)
                    showTab(resultsIdx);

                const QString expr = args.value(QStringLiteral("expression")).toString();
                const double fGHz = args.contains(QStringLiteral("frequency_ghz"))
                                        ? args.value(QStringLiteral("frequency_ghz")).toDouble()
                                        : -1.0;
                const ResultsViewer::RfEvalResult r = m_resultsViewer->evaluateRf(expr, fGHz);
                out.insert(QStringLiteral("ok"), r.ok);
                out.insert(QStringLiteral("expression"), r.expression);
                if (r.ok) {
                    out.insert(QStringLiteral("value"), r.value);
                    out.insert(QStringLiteral("result_text"), r.resultText);
                } else {
                    out.insert(QStringLiteral("error"),
                               r.error.isEmpty() ? QStringLiteral("Evaluation failed") : r.error);
                    if (!r.resultText.isEmpty())
                        out.insert(QStringLiteral("result_text"), r.resultText);
                }
                if (!r.selectedLabels.isEmpty())
                    out.insert(QStringLiteral("selected"),
                               QJsonArray::fromStringList(r.selectedLabels));
                return out;
            });
    }

    m_assistantMcp->registerTool(
        QStringLiteral("open_stackup_editor"),
        QStringLiteral("Open the Edit Stackup dialog for the current substrate XML "
                       "(same as Substrate tab → Edit Stackup). Requires a loaded XML."),
        emptySchema(),
        [this](const QJsonObject &) {
            QJsonObject out;
            const QString path = m_ui ? m_ui->txtSubstrate->text().trimmed() : QString();
            if (path.isEmpty() || !QFileInfo::exists(path)) {
                out.insert(QStringLiteral("ok"), false);
                out.insert(QStringLiteral("error"),
                           QStringLiteral("No valid substrate XML — set_layout / load_model first."));
                return out;
            }
            on_btnEditStackup_clicked();
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("substrate_xml"), path);
            out.insert(QStringLiteral("editor_open"), m_stackupEditor != nullptr);
            return out;
        });

    {
        QJsonObject schema = emptySchema();
        QJsonObject props;
        QJsonObject tabProp;
        tabProp.insert(QStringLiteral("type"), QStringLiteral("string"));
        tabProp.insert(QStringLiteral("description"),
                       QStringLiteral("Tab title, e.g. Main, Substrate, Ports, Model, Simulation"));
        props.insert(QStringLiteral("tab"), tabProp);
        schema.insert(QStringLiteral("properties"), props);

        m_assistantMcp->registerTool(
            QStringLiteral("show_tab"),
            QStringLiteral("Switch the main EMStudio tab (Main / Substrate / Ports / …)."),
            schema,
            [this](const QJsonObject &args) {
                QJsonObject out;
                const QString want = args.value(QStringLiteral("tab")).toString().trimmed();
                if (want.isEmpty()) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"), QStringLiteral("Missing tab name"));
                    out.insert(QStringLiteral("tabs"), QJsonArray::fromStringList(m_tabMap.keys()));
                    return out;
                }
                int idx = m_tabMap.value(want, -1);
                if (idx < 0) {
                    // Case-insensitive / partial match
                    for (auto it = m_tabMap.constBegin(); it != m_tabMap.constEnd(); ++it) {
                        if (it.key().contains(want, Qt::CaseInsensitive)
                            || want.contains(it.key(), Qt::CaseInsensitive)) {
                            idx = it.value();
                            break;
                        }
                    }
                }
                if (idx < 0) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"),
                               QStringLiteral("Unknown tab: %1").arg(want));
                    out.insert(QStringLiteral("tabs"), QJsonArray::fromStringList(m_tabMap.keys()));
                    return out;
                }
                showTab(idx);
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("tab"), m_tabTitles.value(idx));
                out.insert(QStringLiteral("index"), idx);
                return out;
            });
    }

    {
        QJsonObject schema = emptySchema();
        QJsonObject props;
        QJsonObject findProp;
        findProp.insert(QStringLiteral("type"), QStringLiteral("string"));
        findProp.insert(QStringLiteral("description"),
                        QStringLiteral("Optional substring/regex to search; returns matching lines with numbers"));
        props.insert(QStringLiteral("find"), findProp);
        QJsonObject startProp;
        startProp.insert(QStringLiteral("type"), QStringLiteral("integer"));
        startProp.insert(QStringLiteral("description"), QStringLiteral("1-based start line (default 1)"));
        props.insert(QStringLiteral("start_line"), startProp);
        QJsonObject maxProp;
        maxProp.insert(QStringLiteral("type"), QStringLiteral("integer"));
        maxProp.insert(QStringLiteral("description"), QStringLiteral("Max lines to return (default 200, cap 800)"));
        props.insert(QStringLiteral("max_lines"), maxProp);
        schema.insert(QStringLiteral("properties"), props);

        m_assistantMcp->registerTool(
            QStringLiteral("get_model_python"),
            QStringLiteral("Read the Python model currently in the editor. "
                           "Use find= to locate parameters (e.g. diameter, fstop, GdsFile). "
                           "Prefer this before editing."),
            schema,
            [this](const QJsonObject &args) {
                QJsonObject out;
                if (!m_ui || !m_ui->editRunPythonScript) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"), QStringLiteral("Editor not ready"));
                    return out;
                }
                const QString text = m_ui->editRunPythonScript->toPlainText();
                const QStringList lines = text.split(QLatin1Char('\n'));
                const QString find = args.value(QStringLiteral("find")).toString();
                int start = args.value(QStringLiteral("start_line")).toInt(1);
                int maxLines = args.value(QStringLiteral("max_lines")).toInt(200);
                if (start < 1)
                    start = 1;
                if (maxLines < 1)
                    maxLines = 200;
                if (maxLines > 800)
                    maxLines = 800;

                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("path"),
                           m_ui->txtRunPythonScript ? m_ui->txtRunPythonScript->text() : QString());
                out.insert(QStringLiteral("chars"), text.size());
                out.insert(QStringLiteral("lines"), lines.size());
                out.insert(QStringLiteral("modified"),
                           m_ui->editRunPythonScript->document()->isModified());

                if (!find.isEmpty()) {
                    QJsonArray hits;
                    const QRegularExpression re(find, QRegularExpression::CaseInsensitiveOption);
                    const bool useRe = re.isValid();
                    for (int i = 0; i < lines.size() && hits.size() < maxLines; ++i) {
                        const QString &ln = lines.at(i);
                        const bool match = useRe ? re.match(ln).hasMatch()
                                                 : ln.contains(find, Qt::CaseInsensitive);
                        if (!match)
                            continue;
                        QJsonObject hit;
                        hit.insert(QStringLiteral("line"), i + 1);
                        hit.insert(QStringLiteral("text"), ln);
                        hits.append(hit);
                    }
                    out.insert(QStringLiteral("matches"), hits);
                    out.insert(QStringLiteral("match_count"), hits.size());
                    return out;
                }

                QStringList slice;
                const int from = start - 1;
                for (int i = from; i < lines.size() && slice.size() < maxLines; ++i)
                    slice << QStringLiteral("%1|%2").arg(i + 1, 5).arg(lines.at(i));
                out.insert(QStringLiteral("start_line"), start);
                out.insert(QStringLiteral("content"), slice.join(QLatin1Char('\n')));
                out.insert(QStringLiteral("truncated"), from + slice.size() < lines.size());
                return out;
            });
    }

    {
        QJsonObject schema = emptySchema();
        QJsonObject props;
        QJsonObject findProp;
        findProp.insert(QStringLiteral("type"), QStringLiteral("string"));
        findProp.insert(QStringLiteral("description"), QStringLiteral("Exact text to find in the editor"));
        props.insert(QStringLiteral("find"), findProp);
        QJsonObject replProp;
        replProp.insert(QStringLiteral("type"), QStringLiteral("string"));
        replProp.insert(QStringLiteral("description"), QStringLiteral("Replacement text"));
        props.insert(QStringLiteral("replace"), replProp);
        QJsonObject allProp;
        allProp.insert(QStringLiteral("type"), QStringLiteral("boolean"));
        allProp.insert(QStringLiteral("description"), QStringLiteral("Replace all occurrences (default true)"));
        props.insert(QStringLiteral("replace_all"), allProp);
        schema.insert(QStringLiteral("properties"), props);
        schema.insert(QStringLiteral("required"),
                      QJsonArray{QStringLiteral("find"), QStringLiteral("replace")});

        m_assistantMcp->registerTool(
            QStringLiteral("replace_in_model_python"),
            QStringLiteral("Search/replace in the Python model editor (undoable). "
                           "Use for parameter tweaks after get_model_python. "
                           "Does NOT edit GDS polygons — only the .py script."),
            schema,
            [this](const QJsonObject &args) {
                QJsonObject out;
                if (!m_ui || !m_ui->editRunPythonScript) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"), QStringLiteral("Editor not ready"));
                    return out;
                }
                const QString find = args.value(QStringLiteral("find")).toString();
                const QString repl = args.value(QStringLiteral("replace")).toString();
                const bool all = args.value(QStringLiteral("replace_all")).toBool(true);
                if (find.isEmpty()) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"), QStringLiteral("Missing find"));
                    return out;
                }
                QString text = m_ui->editRunPythonScript->toPlainText();
                const int before = text.count(find);
                if (before == 0) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"),
                               QStringLiteral("find text not found (exact match required)"));
                    out.insert(QStringLiteral("hint"),
                               QStringLiteral("Call get_model_python with find= first"));
                    return out;
                }
                if (all)
                    text.replace(find, repl);
                else
                    text.replace(text.indexOf(find), find.size(), repl);
                m_ui->editRunPythonScript->setPlainTextUndoable(text);
                m_ui->editRunPythonScript->document()->setModified(true);
                setStateChanged();
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("replacements"), all ? before : 1);
                out.insert(QStringLiteral("chars"), text.size());
                return out;
            });
    }

    {
        QJsonObject schema = emptySchema();
        QJsonObject props;
        QJsonObject contentProp;
        contentProp.insert(QStringLiteral("type"), QStringLiteral("string"));
        contentProp.insert(QStringLiteral("description"),
                           QStringLiteral("Full new Python script text (prefer replace_in_model_python for small edits)"));
        props.insert(QStringLiteral("content"), contentProp);
        schema.insert(QStringLiteral("properties"), props);
        schema.insert(QStringLiteral("required"), QJsonArray{QStringLiteral("content")});

        m_assistantMcp->registerTool(
            QStringLiteral("set_model_python"),
            QStringLiteral("Replace the entire Python model editor contents (undoable). "
                           "Prefer replace_in_model_python for small changes."),
            schema,
            [this](const QJsonObject &args) {
                QJsonObject out;
                if (!m_ui || !m_ui->editRunPythonScript) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"), QStringLiteral("Editor not ready"));
                    return out;
                }
                const QString content = args.value(QStringLiteral("content")).toString();
                if (content.trimmed().isEmpty()) {
                    out.insert(QStringLiteral("ok"), false);
                    out.insert(QStringLiteral("error"), QStringLiteral("Empty content refused"));
                    return out;
                }
                m_ui->editRunPythonScript->setPlainTextUndoable(content);
                m_ui->editRunPythonScript->document()->setModified(true);
                setStateChanged();
                out.insert(QStringLiteral("ok"), true);
                out.insert(QStringLiteral("chars"), content.size());
                out.insert(QStringLiteral("lines"), content.count(QLatin1Char('\n')) + 1);
                return out;
            });
    }

    m_assistantMcp->registerTool(
        QStringLiteral("save_model"),
        QStringLiteral("Save the current Python model to its path (File → Save). "
                       "Fails if no path is set — ask the user to Save As first, "
                       "or use load_model from an example folder."),
        emptySchema(),
        [this](const QJsonObject &) {
            QJsonObject out;
            if (!m_ui || !m_ui->editRunPythonScript) {
                out.insert(QStringLiteral("ok"), false);
                out.insert(QStringLiteral("error"), QStringLiteral("Editor not ready"));
                return out;
            }
            const QString path = m_ui->txtRunPythonScript->text().trimmed();
            if (path.isEmpty()) {
                out.insert(QStringLiteral("ok"), false);
                out.insert(QStringLiteral("error"),
                           QStringLiteral("No model path — load_model an example or Save As first"));
                return out;
            }
            const QFileInfo fi(path);
            if (!fi.absoluteDir().exists()) {
                out.insert(QStringLiteral("ok"), false);
                out.insert(QStringLiteral("error"),
                           QStringLiteral("Parent folder does not exist: %1").arg(fi.absolutePath()));
                return out;
            }
            on_actionSave_triggered();
            out.insert(QStringLiteral("ok"), true);
            out.insert(QStringLiteral("path"), m_ui->txtRunPythonScript->text());
            out.insert(QStringLiteral("modified"),
                       m_ui->editRunPythonScript->document()->isModified());
            return out;
        });

    {
        QJsonObject schema = emptySchema();
        QJsonObject props;
        auto num = [](const QString &desc) {
            QJsonObject o;
            o.insert(QStringLiteral("type"), QStringLiteral("number"));
            o.insert(QStringLiteral("description"), desc);
            return o;
        };
        auto str = [](const QString &desc) {
            QJsonObject o;
            o.insert(QStringLiteral("type"), QStringLiteral("string"));
            o.insert(QStringLiteral("description"), desc);
            return o;
        };
        props.insert(QStringLiteral("scale"),
                     num(QStringLiteral("XY scale about top-cell bbox centre (e.g. 1.023)")));
        props.insert(QStringLiteral("current_diameter_um"),
                     num(QStringLiteral("Known diameter [µm]; with diameter_delta_um sets scale")));
        props.insert(QStringLiteral("diameter_delta_um"),
                     num(QStringLiteral("Add this many µm to current_diameter_um via scale")));
        props.insert(QStringLiteral("dx_um"), num(QStringLiteral("Translate X [µm]")));
        props.insert(QStringLiteral("dy_um"), num(QStringLiteral("Translate Y [µm]")));
        props.insert(QStringLiteral("cell"),
                     str(QStringLiteral("Optional top cell name (default: current UI top cell)")));
        props.insert(QStringLiteral("gds"),
                     str(QStringLiteral("Optional GDS path (default: Main tab GDS)")));
        schema.insert(QStringLiteral("properties"), props);

        m_assistantMcp->registerTool(
            QStringLiteral("modify_gds"),
            QStringLiteral("Modify the current GDS via KLayout batch (creates .gds.bak once, "
                           "then overwrites). Prefer diameter_delta_um + current_diameter_um "
                           "(e.g. d=88, delta=+2 → scale 90/88), or explicit scale. "
                           "Uniform XY scale about cell centre — good for inductor size tweaks; "
                           "not a full parametric PDK redesign. Reloads layout in EMStudio."),
            schema,
            [this](const QJsonObject &args) { return modifyGdsViaKlayout(args); });
    }
}

/*!*******************************************************************************************************************
 * \brief Re-checks the configured tool paths and rebuilds the "Simulation Tool" combo box (cbxSimTool).
 *
 * Forgets earlier WSL path checks (paths or files may have changed) and calls rebuildSimToolCombo().
 **********************************************************************************************************************/
void MainWindow::refreshSimToolOptions()
{
#ifdef Q_OS_WIN
    stopWslToolProbe();
    m_wslExecChecks.clear();
#endif
    rebuildSimToolCombo();
}

/*!*******************************************************************************************************************
 * \brief Rebuilds the "Simulation Tool" combo box (cbxSimTool) based on configured install paths.
 *
 * Reads configured tool paths from \c m_preferences, validates them with
 * pathIsExecutablePortable(), and repopulates \c cbxSimTool with the available tools
 * ("OpenEMS", "Palace", "Elmer").
 * On Windows, paths inside WSL are checked by one asynchronous wsl.exe call (startWslToolProbe()), because
 * a cold WSL start can take many seconds. Until it answers, those tools are listed provisionally; the
 * probe's result rebuilds the combo again. A tool whose check WSL didn't answer stays listed, with a
 * message: the run itself is then the test.
 * If none are valid, a placeholder item is shown and the combo is disabled. Emits an info() message
 * summarizing what is enabled.
 **********************************************************************************************************************/
void MainWindow::rebuildSimToolCombo()
{
    QSignalBlocker blocker(m_ui->cbxSimTool);
    const QString previousKey = currentSimToolKey();

    const QString openemsPath      = m_preferences.value("Python Path").toString().trimmed();
    const QString palacePath       = m_preferences.value("PALACE_INSTALL_PATH").toString().trimmed();
    const QString palaceScriptPath = m_preferences.value("PALACE_RUN_SCRIPT").toString().trimmed();
    const int palaceRunMode        = m_preferences.value("PALACE_RUN_MODE", 0).toInt(); // 0=Executable, 1=Script
    const QString elmerSolverPath  = m_preferences.value("ELMER_SOLVER_PATH").toString().trimmed();

    const QString distro = m_preferences.value("WSL_DISTRO").toString().trimmed();

#ifdef Q_OS_WIN
    if (distro != m_wslProbeDistro) {
        stopWslToolProbe();
        m_wslExecChecks.clear();
    }
    QStringList wslPending;     // probe items WSL hasn't checked yet
    QStringList wslNoAnswer;    // settings whose check WSL didn't answer
    const auto isWslPath = [](const QString &p) { return p.startsWith('/') || p.startsWith('~'); };
    // Executable test: a Windows path directly, a WSL path through the probe (unknown = provisionally yes).
    const auto executable = [&](const QString &path, const QString &suffix, const QString &prefKey) {
        if (!isWslPath(path) && suffix.isEmpty())
            return QFileInfo(path).isExecutable();
        const WslCheck c = wslExecutableCheck(path, suffix, wslPending);
        if (c == WslCheck::NoAnswer)
            wslNoAnswer << prefKey;
        return c != WslCheck::No;
    };
#else
    const auto executable = [&](const QString &path, const QString &suffix, const QString &) {
        return pathIsExecutablePortable(suffix.isEmpty() ? path : QDir(path).filePath(suffix), distro, 800);
    };
#endif

    const bool hasOpenEMS = !openemsPath.isEmpty()
        && executable(openemsPath, QString(), QStringLiteral("Python Path"));

    // Executable mode: <PALACE_INSTALL_PATH>/bin/palace inside WSL on Windows (the root may be a Windows path).
    bool hasPalaceInstall = false;
    if (palaceRunMode != 1 && !palacePath.isEmpty())
        hasPalaceInstall = executable(palacePath, QStringLiteral("bin/palace"),
                                      QStringLiteral("PALACE_INSTALL_PATH"));

    const bool palaceScriptIsStub =
        palaceScriptPath.contains(QStringLiteral("palace_launcher_stub"), Qt::CaseInsensitive);

    bool hasPalaceScript = false;
    if (palaceRunMode == 1 && !palaceScriptPath.isEmpty()) {
#ifndef EMSTUDIO_TESTING
        // Production: never treat the unit-test stub as a real Palace launcher.
        if (!palaceScriptIsStub)
#endif
            hasPalaceScript = executable(palaceScriptPath, QString(), QStringLiteral("PALACE_RUN_SCRIPT"));
    }

    // Honour PALACE_RUN_MODE: Script → launcher only; Executable → install tree only.
    // Mixing them hid broken Script-mode configs when INSTALL_PATH happened to be set
    // (or vice versa), and PALACE_PYTHON alone never enables the tool.
    const bool hasPalace = (palaceRunMode == 1) ? hasPalaceScript : hasPalaceInstall;

    const bool hasElmer = !elmerSolverPath.isEmpty()
        && executable(elmerSolverPath, QString(), QStringLiteral("ELMER_SOLVER_PATH"));

#ifdef Q_OS_WIN
    const bool wslChecking = !wslPending.isEmpty();
    if (wslChecking)
        startWslToolProbe(wslPending, distro);
#else
    const bool wslChecking = false;
#endif

    m_ui->cbxSimTool->clear();

    int items = 0;
    if (hasOpenEMS) {
        m_ui->cbxSimTool->addItem(QStringLiteral("OpenEMS"), QStringLiteral("openems"));
        ++items;
    }
    if (hasPalace) {
        m_ui->cbxSimTool->addItem(QStringLiteral("Palace"), QStringLiteral("palace"));
        ++items;
    }

    // Elmer modes are always listed so thermal/EM model import can switch the UI
    // even before ELMER_SOLVER_PATH is set. Run is gated separately.
    if (hasElmer) {
        m_ui->cbxSimTool->addItem(QStringLiteral("Elmer EM"), QStringLiteral("elmer_em"));
        m_ui->cbxSimTool->addItem(QStringLiteral("Elmer Thermal"), QStringLiteral("elmer_thermal"));
    } else {
        m_ui->cbxSimTool->addItem(QStringLiteral("Elmer EM (not configured)"),
                                  QStringLiteral("elmer_em"));
        m_ui->cbxSimTool->addItem(QStringLiteral("Elmer Thermal (not configured)"),
                                  QStringLiteral("elmer_thermal"));
    }
    items += 2;

    if (items == 0) {
        m_ui->cbxSimTool->addItem(QStringLiteral("No simulation tool configured"));
        m_ui->cbxSimTool->setEnabled(false);
        info(QStringLiteral("No valid simulation tools found. Set OpenEMS Python path, "
                            "PALACE_INSTALL_PATH / PALACE_RUN_SCRIPT, and/or ELMER_SOLVER_PATH "
                            "in Preferences."));
    } else {
        m_ui->cbxSimTool->setEnabled(true);
        m_ui->cbxSimTool->setCurrentIndex(0);

        QStringList enabled;
        if (hasOpenEMS) enabled << QStringLiteral("OpenEMS");
        if (hasPalace)  enabled << QStringLiteral("Palace");
        if (hasElmer)
            enabled << QStringLiteral("Elmer EM") << QStringLiteral("Elmer Thermal");
        else
            enabled << QStringLiteral("Elmer EM/Thermal (UI only — set ELMER_SOLVER_PATH to run)");
        // While WSL checks run, the list is provisional; the probe's rebuild reports the result.
        if (wslChecking)
            info(QStringLiteral("Checking tool paths inside WSL in the background "
                                "(starting WSL may take a few seconds)..."));
        else
            info(QStringLiteral("Enabled simulation tools: %1").arg(enabled.join(QStringLiteral(", "))));

#ifdef Q_OS_WIN
        if (!wslNoAnswer.isEmpty())
            info(QStringLiteral("WSL did not answer the check of %1; listed without verification. "
                                "Use Setup > Preferences to check again.")
                     .arg(wslNoAnswer.join(QStringLiteral(", "))), false);
#endif

        if (!hasPalace) {
            if (palaceRunMode == 1) {
                if (palaceScriptPath.isEmpty())
                    info(QStringLiteral("Palace disabled: PALACE_RUN_MODE=Script but "
                                        "PALACE_RUN_SCRIPT is empty."), false);
                else if (palaceScriptIsStub)
                    info(QStringLiteral("Palace disabled: PALACE_RUN_SCRIPT points to the "
                                        "EMStudio test stub (palace_launcher_stub). "
                                        "Set a real launcher (e.g. gds2palace run_palace) "
                                        "or switch PALACE_RUN_MODE to Executable and set "
                                        "PALACE_INSTALL_PATH."), false);
                else
                    info(QStringLiteral("Palace disabled: PALACE_RUN_SCRIPT is not executable: %1")
                             .arg(palaceScriptPath), false);
            } else if (palacePath.isEmpty()) {
                info(QStringLiteral("Palace disabled: PALACE_RUN_MODE=Executable but "
                                    "PALACE_INSTALL_PATH is empty. "
                                    "PALACE_PYTHON alone is only for gds2palace preprocessing."),
                     false);
            } else {
                info(QStringLiteral("Palace disabled: no bin/palace under PALACE_INSTALL_PATH=%1")
                         .arg(palacePath), false);
            }
        }

        int restoreIdx = -1;
        QString wantedKey = normalizeSimToolKey(m_preferences.value(QStringLiteral("SIMULATION_TOOL_KEY")).toString());
        if (!wantedKey.isEmpty())
            restoreIdx = m_ui->cbxSimTool->findData(wantedKey);

        if (restoreIdx >= 0) {
            m_ui->cbxSimTool->setCurrentIndex(restoreIdx);
        } else {
            const int savedIdx = m_preferences.value(QStringLiteral("SIMULATION_TOOL_INDEX"), 0).toInt();
            if (savedIdx >= 0 && savedIdx < m_ui->cbxSimTool->count())
                m_ui->cbxSimTool->setCurrentIndex(savedIdx);
        }
    }

    // A late WSL answer can remove the selected tool: update the UI for the fallback, but keep the
    // remembered choice so the tool comes back selected once it is configured.
    const QString newKey = currentSimToolKey();
    if (!previousKey.isEmpty() && newKey != previousKey) {
        const QVariant keyPref = m_preferences.value(QStringLiteral("SIMULATION_TOOL_KEY"));
        const QVariant idxPref = m_preferences.value(QStringLiteral("SIMULATION_TOOL_INDEX"));
        blocker.unblock();
        on_cbxSimTool_currentIndexChanged(m_ui->cbxSimTool->currentIndex());
        m_preferences[QStringLiteral("SIMULATION_TOOL_KEY")]   = keyPref;
        m_preferences[QStringLiteral("SIMULATION_TOOL_INDEX")] = idxPref;
    }

    updateBoundaryOptionsForCurrentTool();
    updateExcitationUiForCurrentTool();
    updateEditStackupButtonState();
    updateNewModelActions();
}

/*!*******************************************************************************************************************
 * \brief Heuristically validates a tool installation path on Windows/WSL.
 *
 * For Windows paths, checks that the directory exists and, if \p relativeExe is provided,
 * verifies that the expected executable file also exists (e.g. "<path>/bin/palace").
 * For Linux/WSL-like paths ("/..." or "\\\\wsl$"), existence cannot be reliably checked from
 * a Windows process, so any non-empty value is accepted and the actual launch will be the truth test.
 *
 * \param path        The install root path to validate (Windows or WSL-style).
 * \param relativeExe Optional relative executable path to verify under \p path (e.g. "bin/palace").
 * \return \c true if the path looks usable according to the above rules, otherwise \c false.
 **********************************************************************************************************************/
bool MainWindow::pathLooksValid(const QString &path, const QString &relativeExe) const
{
    if (path.trimmed().isEmpty())
        return false;

    const bool looksLinux = path.startsWith('~') || path.startsWith('/') || path.startsWith("\\\\wsl$");
    if (looksLinux) {
        return true;
    }

    QFileInfo dirInfo(path);
    if (!dirInfo.exists() || !dirInfo.isDir())
        return false;

    if (!relativeExe.isEmpty()) {
        const QString exePath = QDir(path).filePath(relativeExe);
        QFileInfo exeInfo(exePath);
        return exeInfo.exists() && exeInfo.isFile();
    }

    return true;
}

/*!*******************************************************************************************************************
 * \brief Validates that a given path points to an existing regular file.
 *
 * Checks that \p path is non-empty, exists on the local filesystem, and refers to a regular file.
 * This is intended for validating script or executable file paths that must be directly accessible
 * from the current process (e.g. launcher scripts).
 *
 * \param path The file path to validate.
 * \return \c true if the path exists and refers to a regular file, otherwise \c false.
 **********************************************************************************************************************/
bool MainWindow::fileLooksValid(const QString &path) const
{
    QFileInfo fi(path.trimmed());
    return fi.exists() && fi.isExecutable();
}


/*!*******************************************************************************************************************
 * \brief Converts a Windows path (e.g. "C:\foo\bar") to a WSL path ("/mnt/c/foo/bar").
 *        If the path already looks Linux-like, returns it unchanged.
 **********************************************************************************************************************/
QString MainWindow::toWslPath(const QString &winPath) const
{
    if (winPath.startsWith('~')) return winPath;
    if (winPath.startsWith('/')) return winPath;
    if (winPath.startsWith("\\\\wsl$")) return winPath;

    QString p = winPath;
    p.replace('\\', '/');
    if (p.size() >= 2 && p[1] == ':') {
        const QChar drive = p[0].toLower();
        p.remove(0, 2); // remove "C:"
        if (!p.startsWith('/')) p.prepend('/');
        p.prepend(QString("/mnt/%1").arg(drive));
    }
    return p;
}

/*!*******************************************************************************************************************
 * \brief Converts a WSL-style Linux path to a native host path.
 *
 * On Windows, paths inside Python models may use WSL syntax such as
 * "/mnt/c/Users/...". This helper converts such paths back to Windows-native
 * form ("C:/Users/...") so the GUI and simulation settings operate on host
 * filesystem paths. On non-Windows systems, the input string is returned
 * unchanged.
 *
 * \param path The path string to convert.
 * \return A host-native filesystem path. On Windows, "/mnt/<drive>/<rest>"
 *         is mapped to "<DRIVE>:/<rest>". On other platforms, the original
 *         string is returned.
 **********************************************************************************************************************/
QString MainWindow::fromWslPath(const QString &path) const
{
#ifdef Q_OS_WIN
    QRegularExpression re(R"(^/mnt/([a-zA-Z])/(.*)$)");
    auto m = re.match(path.trimmed());
    if (!m.hasMatch())
        return path;

    const QString drive = m.captured(1).toUpper();
    QString rest = m.captured(2);

    QString winPath = drive + ":\\" + rest;
    return QDir::toNativeSeparators(winPath);
#else
    Q_UNUSED(path);
    return path;
#endif
}



/*!*******************************************************************************************************************
 * \brief This event handler is called when a close event is triggered. It checks for unsaved changes,
 * prompts the user to save them, and saves application settings if closing proceeds.
 * \param event Pointer to the QCloseEvent object.
 **********************************************************************************************************************/
void MainWindow::closeEvent(QCloseEvent *event)
{
    if (isStateChanged()) {
        QMessageBox::StandardButton reply = QMessageBox::question(
            this,
            tr("Unsaved Changes"),
            tr("The python script has been modified. Do you want to save your changes?"),
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel
            );

        if (reply == QMessageBox::Yes) {
            if (!applyPythonScriptFromEditor()) {
                event->ignore();
                return;
            }
            setStateSaved();
        } else if (reply == QMessageBox::Cancel) {
            event->ignore();
            return;
        }
    }

    saveSettings();
    QMainWindow::closeEvent(event);
}

/*!*******************************************************************************************************************
 * \brief Appends an informational message to the log window. Optionally clears the log first.
 * \param msg The message to display.
 * \param clear If true, clears the log before displaying the message.
 **********************************************************************************************************************/
void MainWindow::info(const QString &msg, bool clear)
{
    if (clear)
        m_ui->txtLog->clear();

    m_ui->txtLog->setTextColor(Qt::black);
    m_ui->txtLog->append(QString("[INFO] ") + msg);
}

/*!*******************************************************************************************************************
 * \brief Writes a Fields page / Field viewer message to the Log window (not the simulation log, which holds
 *        solver output and is saved with the run).
 * \param text    Message (leading / trailing blank lines are dropped).
 * \param isError True for failures (shown as an error).
 **********************************************************************************************************************/
void MainWindow::fieldLog(const QByteArray &text, bool isError)
{
    const QString msg = QString::fromUtf8(text).trimmed();
    if (isError)
        error(msg, false);
    else
        info(msg, false);
}

/*!*******************************************************************************************************************
 * \brief Appends an error message to the log window. Optionally clears the log first.
 * \param msg The message to display.
 * \param clear If true, clears the log before displaying the message.
 **********************************************************************************************************************/
void MainWindow::error(const QString &msg, bool clear)
{
    if (clear)
        m_ui->txtLog->clear();

    m_ui->txtLog->setTextColor(Qt::red);
    m_ui->txtLog->append(QString("[ERROR] ") + msg);
}


/*!*******************************************************************************************************************
 * \brief Initializes internal mappings of tab names to widgets and indices for tab navigation.
 **********************************************************************************************************************/
void MainWindow::setupTabMapping()
{
    m_tabMap.clear();
    m_tabWidgets.clear();
    m_tabTitles.clear();

    QTabWidget *tabs = m_ui->tabSettings;

    for (int i = 0; i < tabs->count(); ++i) {
        QString title = tabs->tabText(i);
        QWidget *widget = tabs->widget(i);

        m_tabTitles << title;
        m_tabWidgets << widget;
        m_tabMap.insert(title, i);
    }
}


/*!*******************************************************************************************************************
 * \brief Displays the requested settings tab and handles synchronization with the Python script.
 *
 * Replaces the current tab widget in tabSettings with the widget corresponding to \a indexToShow.
 * When leaving a Python-related tab with a modified script, the user is prompted to either apply
 * the changes (save and re-parse the script, updating simulation settings) or discard them.
 * When entering a Python-related tab while the simulation state has unsaved changes, the user is
 * prompted to save the state so that an up-to-date Python script can be regenerated and shown.
 *
 * \param indexToShow Index of the tab to display.
 **********************************************************************************************************************/
void MainWindow::showTab(int indexToShow)
{
    QTabWidget *tabs = m_ui->tabSettings;

    QString prevTitle;
    if (tabs->count() > 0)
        prevTitle = tabs->tabText(0);

    if (tabs->count() > 0 &&
        prevTitle.toLower().contains("python") &&
        m_ui->editRunPythonScript->document()->isModified() &&
        QFileInfo(m_ui->txtRunPythonScript->text()).exists())
    {
        QMessageBox msg(this);
        msg.setIcon(QMessageBox::Question);
        msg.setWindowTitle(tr("Apply Python changes"));
        msg.setText(tr("The Python script was modified.\n"
                       "Do you want to apply these changes to the simulation settings?"));
        QPushButton *applyBtn   = msg.addButton(tr("&Apply"),   QMessageBox::AcceptRole);
        QPushButton *discardBtn = msg.addButton(tr("&Discard"), QMessageBox::RejectRole);
        msg.setDefaultButton(applyBtn);

        msg.exec();

        if (msg.clickedButton() == applyBtn) {
            if (!applyPythonScriptFromEditor())
                return;

            saveSettings();
            setStateSaved();
            m_ui->editRunPythonScript->document()->setModified(false);
        } else if (msg.clickedButton() == discardBtn) {
            m_ui->editRunPythonScript->document()->setModified(false);
        }
    }

    tabs->clear();

    if (indexToShow >= 0 && indexToShow < m_tabWidgets.size()) {
        QWidget *w = m_tabWidgets[indexToShow];
        QString title = m_tabTitles[indexToShow];
        tabs->addTab(w, title);

        if (isStateChanged() &&
            title.toLower().contains("python") &&
            QFileInfo(m_ui->txtRunPythonScript->text()).exists())
        {
            QMessageBox msg(this);
            msg.setIcon(QMessageBox::Warning);
            msg.setWindowTitle(tr("Unsaved changes"));
            msg.setText(tr("The simulation state has been changed.\n"
                           "To see the updated Python script, please save the state first."));
            QPushButton *saveBtn   = msg.addButton(tr("&Save"),   QMessageBox::AcceptRole);
            msg.addButton(tr("&Ignore"), QMessageBox::RejectRole);
            msg.setDefaultButton(saveBtn);

            msg.exec();

            if (msg.clickedButton() == saveBtn) {
                on_actionSave_triggered();
            }
        }

        if (title.compare(QStringLiteral("Results"), Qt::CaseInsensitive) == 0)
            updateResultsViewerFromModel();
        if (title.compare(QStringLiteral("Output"), Qt::CaseInsensitive) == 0)
            refreshOutputPage();
        if (title.compare(QStringLiteral("Fields"), Qt::CaseInsensitive) == 0)
            placeLayoutPane(true);
        else if (title.compare(QStringLiteral("Substrate"), Qt::CaseInsensitive) == 0)
            placeLayoutPane(false);
    }
}

/*!*******************************************************************************************************************
 * \brief Moves the layout view + Layers panel between the Substrate and Fields pages.
 *
 * Both pages share one LayoutView. Fields turns Field mode on (2D slice, 3D button opens the
 * Field viewer); Substrate turns it off and restores its 2D/3D choice. Each page keeps its own
 * zoom / pan when the user changed it.
 *
 * \param fieldsPage True for the Fields page, false for Substrate.
 **********************************************************************************************************************/
void MainWindow::placeLayoutPane(bool fieldsPage)
{
    LayoutView *view = m_ui ? m_ui->layoutView : nullptr;
    if (!view || !m_layoutPaneSplit)
        return;
    if (fieldsPage == m_layoutOnFieldsPage) {
        if (fieldsPage && !view->isFieldMode())
            view->setFieldMode(true);
        return;
    }

    if (fieldsPage) {
        m_substrateViewState = view->viewState();
        m_substrateIso3d = view->isView3d();
        m_ui->verticalLayoutLayoutPane->removeWidget(m_layoutPaneSplit);
        m_layoutPaneSplit->setParent(m_ui->tabFields);
        m_ui->verticalLayoutFieldsPage->addWidget(m_layoutPaneSplit, 1);
        if (m_ui->lblLayoutTitle)
            m_ui->lblLayoutTitle->setText(tr("Layout Field"));
    } else {
        m_fieldsViewState = view->viewState();
        m_ui->verticalLayoutFieldsPage->removeWidget(m_layoutPaneSplit);
        m_layoutPaneSplit->setParent(m_ui->wdgLayoutPane);
        m_ui->verticalLayoutLayoutPane->addWidget(m_layoutPaneSplit, 1);
        if (m_ui->lblLayoutTitle)
            m_ui->lblLayoutTitle->setText(tr("Layout"));
    }
    m_layoutPaneSplit->show();
    m_layoutOnFieldsPage = fieldsPage;

    view->setFieldMode(fieldsPage);
    if (!fieldsPage && m_substrateIso3d)
        view->setViewMode(LayoutView::ViewMode::Iso3D);

    // After the page's layout has sized the view.
    const LayoutView::ViewState state = fieldsPage ? m_fieldsViewState : m_substrateViewState;
    QTimer::singleShot(0, this, [this, state]() {
        if (m_ui && m_ui->layoutView)
            m_ui->layoutView->restoreViewState(state);
    });
}

/*!*******************************************************************************************************************
 * \brief Opens a run control page by its list title and selects its list item.
 * \param title Page title, e.g. "Fields".
 **********************************************************************************************************************/
void MainWindow::showRunControlPage(const QString &title)
{
    const int idx = m_tabMap.value(title, -1);
    if (idx < 0)
        return;
    if (QListWidget *list = m_ui->lstRunControl) {
        const QList<QListWidgetItem *> items = list->findItems(title, Qt::MatchExactly);
        if (!items.isEmpty())
            list->setCurrentItem(items.first());
    }
    showTab(idx);
}

QString MainWindow::resolveResultsDirectory() const
{
    // Prefer an existing results root near the Python model:
    // 1) palace_model/<base>_data under the model directory
    // 2) the model directory itself (OpenEMS often writes .sNp nearby)
    // OpenEMS models never use palace_model / elmer_model: a Palace run of a model with the same name
    // would hide their results.
    const QString script = currentPythonScriptPath();
    if (script.isEmpty())
        return {};

    const QFileInfo fi(script);
    const QDir modelDir(fi.absolutePath());
    const QString base = fi.completeBaseName();

    if (currentSimToolKey() == QLatin1String("openems")) {
        // gds2openEMS writes output/<base>_data next to the script (utilities.create_sim_path)
        const QString openemsData = modelDir.filePath(QStringLiteral("output/%1_data").arg(base));
        if (QDir(openemsData).exists())
            return QDir::cleanPath(openemsData);
        const QString out = modelDir.filePath(QStringLiteral("output"));
        if (QDir(out).exists())
            return QDir::cleanPath(out);
        return QDir::cleanPath(modelDir.absolutePath());
    }

    const QString palaceData = modelDir.filePath(
        QStringLiteral("palace_model/%1_data").arg(base));
    if (QDir(palaceData).exists())
        return QDir::cleanPath(palaceData);

    const QString elmerData = modelDir.filePath(
        QStringLiteral("elmer_model/%1_data").arg(base));
    if (QDir(elmerData).exists())
        return QDir::cleanPath(elmerData);

    // Thermal scripts often use create_sim_path(..., dirname='elmer_model')
    // which may nest as elmer_model/<basename>_data under elmer_model/
    const QString elmerRoot = modelDir.filePath(QStringLiteral("elmer_model"));
    if (QDir(elmerRoot).exists()) {
        QDirIterator it(elmerRoot, QStringList{QStringLiteral("*_data")}, QDir::Dirs);
        if (it.hasNext())
            return QDir::cleanPath(it.next());
        return QDir::cleanPath(elmerRoot);
    }

    const QString palaceModel = modelDir.filePath(QStringLiteral("palace_model"));
    if (QDir(palaceModel).exists())
        return QDir::cleanPath(palaceModel);

    return QDir::cleanPath(modelDir.absolutePath());
}

/*!*******************************************************************************************************************
 * \brief Locates the newest field dump under \a runDir (or current results dir).
 *
 * Prefers thermal VTU/PVTU for Elmer/Thermal, then Palace \c .pvd, then OpenEMS/VTK
 * meshes (\c .vtr/.vtu/.vtk/.vti). For thermal, \c .pvtu wins over loose \c .vtu pieces.
 *
 * \param runDir Optional results root; empty → \c resolveResultsDirectory().
 * \return Absolute path, or empty if none found.
 **********************************************************************************************************************/
QString MainWindow::findFieldDumpPath(const QString &runDir) const
{
    QString dir = runDir;
    if (dir.isEmpty())
        dir = m_fieldDumpSearchDir;
    if (dir.isEmpty())
        dir = resolveResultsDirectory();
    if (dir.isEmpty() || !QDir(dir).exists())
        return {};

    const QString key = currentSimToolKey().toLower();

    // openEMS FD dumps: *_abs is the field; *_arg (phase) and *_p=<deg> snapshots are not.
    static const QRegularExpression openemsAux(QStringLiteral(R"(_(arg|p=\d+)\.vt[ru]$)"));
    auto newestMatch = [](const QString &root, const QStringList &filters) -> QString {
        QFileInfo best;
        QDirIterator it(root, filters, QDir::Files, QDirIterator::Subdirectories);
        int guard = 0;
        while (it.hasNext() && guard++ < 400) {
            const QFileInfo fi(it.next());
            if (openemsAux.match(fi.fileName()).hasMatch())
                continue;
            if (!best.exists() || fi.lastModified() > best.lastModified())
                best = fi;
        }
        return best.exists() ? best.absoluteFilePath() : QString();
    };

    if (isElmerFamilyKey(key) || key.contains(QLatin1String("thermal"))) {
        const QString vtu = findThermalResultsVtu(dir);
        if (!vtu.isEmpty())
            return vtu;
    }

    // Palace: prefer .pvd collections, then combined .pvtu over partition .vtu pieces
    if (const QString pvd = newestMatch(dir, {QStringLiteral("*.pvd")}); !pvd.isEmpty())
        return pvd;
    if (const QString pvtu = newestMatch(dir, {QStringLiteral("*.pvtu")}); !pvtu.isEmpty())
        return pvtu;

    // OpenEMS / VTK dumps
    if (const QString vtk = newestMatch(dir, {QStringLiteral("*.vtr"), QStringLiteral("*.vtu"),
                                               QStringLiteral("*.vtk"), QStringLiteral("*.vti")});
        !vtk.isEmpty())
        return vtk;

    return {};
}

/*!*******************************************************************************************************************
 * \brief Field source preset for \c field_io.py / \c field_viewer.py (\c --source).
 *
 * \return \c palace, \c elmer_em, \c elmer_thermal or \c openems; empty for other tools.
 **********************************************************************************************************************/
QString MainWindow::fieldSourceId() const
{
    const QString key = currentSimToolKey();
    static const QStringList known = {
        QStringLiteral("palace"), QStringLiteral("elmer_em"),
        QStringLiteral("elmer_thermal"), QStringLiteral("openems")};
    return known.contains(key) ? key : QString();
}

/*!*******************************************************************************************************************
 * \brief Run directory searched for field dumps (\c --run-path).
 *
 * Elmer Thermal's explicit search dir wins. openEMS scripts write
 * \c output/<model>_data next to the script, so the whole \c output folder is
 * searched (several runs of one model are offered side by side).
 **********************************************************************************************************************/
QString MainWindow::fieldRunDirectory() const
{
    if (!m_fieldDumpSearchDir.isEmpty())
        return m_fieldDumpSearchDir;
    if (fieldSourceId() == QLatin1String("openems")) {
        const QString script = currentPythonScriptPath();
        if (!script.isEmpty()) {
            const QDir modelDir(QFileInfo(script).absolutePath());
            const QString out = modelDir.filePath(QStringLiteral("output"));
            return QDir::cleanPath(QDir(out).exists() ? out : modelDir.absolutePath());
        }
    }
    return resolveResultsDirectory();
}

/*!*******************************************************************************************************************
 * \brief Fills \c m_fieldChoices from \c field_io.py --list JSON.
 *
 * Final-pass files only (AMR iteration copies are left to the 3D viewer),
 * one entry per cycle with field data. Returns false for unusable JSON.
 **********************************************************************************************************************/
bool MainWindow::parseFieldChoices(const QByteArray &json)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json.trimmed());
    if (!doc.isObject())
        return false;

    const FieldChoice *prev = currentFieldChoice();
    const QString prevPath = prev ? prev->path : QString();
    const int prevCycle = prev ? prev->cycle : 1;

    QJsonArray files = doc.object().value(QStringLiteral("files")).toArray();
    QJsonArray finalFiles;
    for (const QJsonValue &v : files)
        if (!v.toObject().value(QStringLiteral("amr")).toBool())
            finalFiles.append(v);
    if (!finalFiles.isEmpty())
        files = finalFiles;

    QVector<FieldChoice> choices;
    const bool multiFile = files.size() > 1;
    for (const QJsonValue &fv : files) {
        const QJsonObject f = fv.toObject();
        const QString path = f.value(QStringLiteral("path")).toString();
        const QString fileLabel = f.value(QStringLiteral("label")).toString(QFileInfo(path).fileName());
        const QJsonArray cycles = f.value(QStringLiteral("cycles")).toArray();
        QVector<QPair<int, QString>> usable;
        for (int i = 0; i < cycles.size(); ++i) {
            const QJsonObject c = cycles.at(i).toObject();
            if (c.value(QStringLiteral("geometry")).toBool(false))
                continue; // mesh only, nothing to color in a slice
            usable.append({i + 1, c.value(QStringLiteral("label")).toString()});
        }
        if (usable.isEmpty() && cycles.isEmpty())
            usable.append({1, QString()});
        for (const auto &u : usable) {
            QStringList parts;
            if (multiFile || usable.size() == 1)
                parts << fileLabel;
            if (usable.size() > 1)
                parts << u.second;
            choices.append({path, u.first, parts.join(QStringLiteral(" · "))});
        }
    }

    m_fieldChoices = choices;
    m_fieldChoiceIndex = 0;
    for (int i = 0; i < m_fieldChoices.size(); ++i) {
        if (m_fieldChoices.at(i).path == prevPath && m_fieldChoices.at(i).cycle == prevCycle) {
            m_fieldChoiceIndex = i;
            break;
        }
    }
    if (m_ui && m_ui->layoutView) {
        QStringList labels;
        for (const FieldChoice &c : std::as_const(m_fieldChoices))
            labels << c.label;
        m_ui->layoutView->setFieldChoices(labels, m_fieldChoiceIndex);
    }
    return true;
}

/*!*******************************************************************************************************************
 * \brief Re-lists field dumps for the current run via \c field_io.py (same discovery as the 3D viewer).
 *
 * Starts asynchronously so the Fields page never blocks the UI thread on a cold
 * Python start. Leaves the list empty (legacy \c findFieldDumpPath fallback) when
 * the tool, Python or script is missing.
 **********************************************************************************************************************/
void MainWindow::refreshFieldChoices()
{
    const QString source = fieldSourceId();
    const QString runDir = fieldRunDirectory();
    m_fieldChoicesKey = runDir + QLatin1Char('|') + source;
    if (source.isEmpty() || runDir.isEmpty()) {
        parseFieldChoices(QByteArrayLiteral("{\"files\":[]}"));
        return;
    }
#ifdef EMSTUDIO_TESTING
    parseFieldChoices(QByteArrayLiteral("{\"files\":[]}"));
#else
    const QString script = resolveModelTemplatePath(QStringLiteral("field_io.py"));
    const QString python = resolveFieldViewerPython();
    if (script.isEmpty() || !QFileInfo::exists(script) || python.isEmpty()) {
        parseFieldChoices(QByteArrayLiteral("{\"files\":[]}"));
        return;
    }
    if (!m_fieldChoicesProcess) {
        m_fieldChoicesProcess = new QProcess(this);
        connect(m_fieldChoicesProcess,
                QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                this, &MainWindow::onFieldChoicesListFinished);
    }
    // Supersede an in-flight list without blocking the UI (same pattern as field export).
    if (m_fieldChoicesProcess->state() != QProcess::NotRunning) {
        m_fieldChoicesRestartPending = true;
        m_fieldChoicesProcess->kill();
        return;
    }
    m_fieldChoicesRestartPending = false;
    m_fieldChoicesProcess->setProperty("fieldChoicesKey", m_fieldChoicesKey);
    m_fieldChoicesProcess->setProcessChannelMode(QProcess::SeparateChannels);
    m_fieldChoicesProcess->setProgram(python);
    m_fieldChoicesProcess->setArguments({script, QStringLiteral("--list"),
                                         QStringLiteral("--run-path"), runDir,
                                         QStringLiteral("--source"), source});
    m_fieldChoicesProcess->start();
    if (!m_fieldChoicesProcess->waitForStarted(1500)) {
        fieldLog(QByteArray("\n[Field] Failed to start field_io.py listing:\n  ")
                              + python.toUtf8() + "\n", true);
        parseFieldChoices(QByteArrayLiteral("{\"files\":[]}"));
    }
#endif
}

/*!*******************************************************************************************************************
 * \brief Slot: async \c field_io.py --list finished — fill the Field picker.
 **********************************************************************************************************************/
void MainWindow::onFieldChoicesListFinished(int exitCode, QProcess::ExitStatus status)
{
    if (m_fieldChoicesRestartPending) {
        m_fieldChoicesRestartPending = false;
        refreshFieldChoices();
        return;
    }
    if (!m_fieldChoicesProcess)
        return;
    const QString key = m_fieldChoicesProcess->property("fieldChoicesKey").toString();
    if (key != m_fieldChoicesKey)
        return;

    const QByteArray out = m_fieldChoicesProcess->readAllStandardOutput();
    const QByteArray err = m_fieldChoicesProcess->readAllStandardError();
    if (status != QProcess::NormalExit || exitCode != 0 || !parseFieldChoices(out)) {
        if (status != QProcess::CrashExit) {
            fieldLog(QByteArray("\n[Field] Listing field dumps failed:\n  ")
                                  + err.trimmed().right(600) + "\n", true);
        }
        parseFieldChoices(QByteArrayLiteral("{\"files\":[]}"));
        return;
    }
    const QString source = fieldSourceId();
    const QString runDir = fieldRunDirectory();
    fieldLog(QStringLiteral("\n[Field] %1 result choice(s) for %2 under:\n  %3\n")
                              .arg(m_fieldChoices.size()).arg(source, runDir).toUtf8());
    // Listing can change the selected dump vs. the findFieldDumpPath fallback used
    // for the immediate first paint — refresh once the picker is authoritative.
    if (m_ui && m_ui->layoutView && m_ui->layoutView->isFieldMode())
        scheduleFieldOverlayRefresh(false);
}

const MainWindow::FieldChoice *MainWindow::currentFieldChoice() const
{
    if (m_fieldChoiceIndex < 0 || m_fieldChoiceIndex >= m_fieldChoices.size())
        return nullptr;
    return &m_fieldChoices.at(m_fieldChoiceIndex);
}

/*!*******************************************************************************************************************
 * \brief Dump shown in the Field views: the picked file / cycle, else the newest dump found.
 **********************************************************************************************************************/
QString MainWindow::currentFieldDumpPath(int *cycleOut) const
{
    if (const FieldChoice *c = currentFieldChoice()) {
        if (cycleOut)
            *cycleOut = c->cycle;
        return c->path;
    }
    if (cycleOut)
        *cycleOut = 1;
    return findFieldDumpPath();
}

/*!*******************************************************************************************************************
 * \brief Command line for \c field_viewer.py: the whole run (so the viewer offers every file)
 *        with the Layout Field selection preselected, or a single dump as fallback.
 **********************************************************************************************************************/
QStringList MainWindow::fieldViewerArguments(const QString &script,
                                             const QString &runDir,
                                             const QString &iconPath) const
{
    QStringList args{script};
    const QString source = fieldSourceId();
    if (const FieldChoice *c = currentFieldChoice()) {
        args << QStringLiteral("--run-path") << runDir
             << QStringLiteral("--source") << source
             << QStringLiteral("--select-file") << c->path
             << QStringLiteral("--cycle") << QString::number(c->cycle);
    } else {
        args << findFieldDumpPath(runDir);
        if (!source.isEmpty())
            args << QStringLiteral("--source") << source;
    }
    if (!iconPath.isEmpty())
        args << QStringLiteral("--icon") << iconPath;
    args << QStringLiteral("--nav-style")
         << NavigationStyle::id(NavigationStyle::fromPreferences(m_preferences));
    args << QStringLiteral("--stdin-control");
    return args;
}

/*!*******************************************************************************************************************
 * \brief Slot: Field panel file / cycle picker — re-export the slice for the new choice.
 **********************************************************************************************************************/
void MainWindow::onLayoutFieldChoiceChanged(int index)
{
    if (index < 0 || index >= m_fieldChoices.size() || index == m_fieldChoiceIndex)
        return;
    m_fieldChoiceIndex = index;
    scheduleFieldOverlayRefresh(true);
}

/*!*******************************************************************************************************************
 * \brief Absolute path to \c scripts/field_slice_export.py next to the app / sources.
 **********************************************************************************************************************/
QString MainWindow::resolveFieldSliceExportScript() const
{
    return resolveModelTemplatePath(QStringLiteral("field_slice_export.py"));
}

/*!*******************************************************************************************************************
 * \brief Host Python for \c field_slice_export.py (PyVista/Pillow).
 *
 * Order: Preferences FIELD_VIEWER_PYTHON, then installer-bundled
 * field_viewer_python/python.exe (Windows), then the active tool Python, then
 * other configured Pythons, then PATH \c python3/\c python.
 *
 * \param[out] detailOut Optional human-readable path or error hint.
 **********************************************************************************************************************/
QString MainWindow::resolveFieldViewerPython(QString *detailOut) const
{
    QSettings settings = emstudioSettings();
    settings.beginGroup(QStringLiteral("Preferences"));
    const QString fieldPy = settings.value(QStringLiteral("FIELD_VIEWER_PYTHON")).toString().trimmed();
    const QString openemsPy = settings.value(QStringLiteral("Python Path")).toString().trimmed();
    const QString elmerPy = settings.value(QStringLiteral("ELMER_PYTHON")).toString().trimmed();
    const QString palacePy = settings.value(QStringLiteral("PALACE_PYTHON")).toString().trimmed();
    settings.endGroup();

#ifdef Q_OS_WIN
    auto usable = [](const QString &p) {
        return !p.isEmpty() && QFileInfo::exists(p) && !p.startsWith(QLatin1Char('/'));
    };
#else
    auto usable = [](const QString &p) {
        return !p.isEmpty() && QFileInfo::exists(p);
    };
#endif

    // Installer-bundled embeddable CPython + PyVista (Windows dist/field_viewer_python).
    const QString bundled = QDir(QCoreApplication::applicationDirPath())
            .filePath(QStringLiteral("field_viewer_python/python.exe"));

    const QString key = currentSimToolKey().toLower();
    QStringList ordered;
    if (usable(fieldPy))
        ordered << fieldPy;
    if (usable(bundled))
        ordered << bundled;
    if (key == QLatin1String("openems") && usable(openemsPy))
        ordered << openemsPy;
    else if (isElmerFamilyKey(key) && usable(elmerPy))
        ordered << elmerPy;
    else if (key == QLatin1String("palace") && usable(palacePy))
        ordered << palacePy;
    if (usable(openemsPy))
        ordered << openemsPy;
    if (usable(elmerPy))
        ordered << elmerPy;
    if (usable(palacePy))
        ordered << palacePy;

    const QString py3 = QStandardPaths::findExecutable(QStringLiteral("python3"));
    if (usable(py3))
        ordered << py3;
    const QString py = QStandardPaths::findExecutable(QStringLiteral("python"));
    if (usable(py))
        ordered << py;

    ordered.removeDuplicates();
    if (ordered.isEmpty()) {
        if (detailOut)
            *detailOut = QStringLiteral("No host Python found (set FIELD_VIEWER_PYTHON or tool Python paths).");
        return {};
    }
    if (detailOut)
        *detailOut = ordered.first();
    return ordered.first();
}

/*!*******************************************************************************************************************
 * \brief Slot: LayoutView Field mode toggled — clear or schedule first export.
 **********************************************************************************************************************/
void MainWindow::onLayoutFieldModeChanged(bool on)
{
    // Field and layout view keep separate layer opacities (Field: outlines first).
    if (m_layoutLayerPanel && m_ui->layoutView) {
        LayoutView *view = m_ui->layoutView;
        m_layoutLayerPanel->refreshOpacities([view](int gds) { return view->layerOpacity(gds); },
                                             view->layoutOpacity());
    }
    if (!on) {
        if (m_fieldSliceDebounce)
            m_fieldSliceDebounce->stop();
        m_fieldDumpSearchDir.clear();
        stopFieldVolumeServe();
        if (m_ui && m_ui->layoutView)
            m_ui->layoutView->clearFieldOverlay();
        return;
    }
    if (m_ui && m_ui->layoutView)
        m_ui->layoutView->setFieldProbeThermal(isElmerThermalKey(currentSimToolKey()));
    m_fieldPreferAutoZ = true;
    // List dumps in the background (never block the UI on a cold Python start).
    refreshFieldChoices();
    // Paint immediately from disk cache / findFieldDumpPath — do not wait for the
    // 250 ms Z-slider debounce or for field_io --list to finish.
    QTimer::singleShot(0, this, [this]() {
        if (m_ui && m_ui->layoutView && m_ui->layoutView->isFieldMode())
            refreshFieldOverlay(false);
    });
}

/*!*******************************************************************************************************************
 * \brief Opens the Field 3D viewer (\c field_viewer.py); the layout pane stays 2D.
 *
 * The viewer gets the whole run, so it offers every result file / cycle, with
 * the Layout Field choice preselected. If it is already open, the choice is
 * sent over its stdin and the existing window reloads / comes to the front.
 **********************************************************************************************************************/
void MainWindow::openFieldVolumeExternalViewer()
{
    refreshFieldChoices();
    int cycle = 1;
    const QString dump = currentFieldDumpPath(&cycle);
    if (dump.isEmpty()) {
        fieldLog(
            QByteArray("\n[Field 3D] No field dump found. Enable fdump / field dumps and re-run.\n"));
        if (m_ui && m_ui->layoutView) {
            LayoutView::FieldOverlay ov = m_ui->layoutView->fieldOverlay();
            ov.status = tr("No field dump for 3D viewer.");
            m_ui->layoutView->setFieldOverlay(ov);
        }
        return;
    }
    const QString runDir = fieldRunDirectory();

    if (m_fieldVolumeViewerProcess && m_fieldVolumeViewerProcess->state() == QProcess::Running) {
        QJsonObject msg;
        msg.insert(QStringLiteral("source"), fieldSourceId());
        if (currentFieldChoice()) {
            msg.insert(QStringLiteral("run_path"), runDir);
            msg.insert(QStringLiteral("select_file"), dump);
            msg.insert(QStringLiteral("cycle"), cycle);
        } else {
            msg.insert(QStringLiteral("files"), QJsonArray{dump});
        }
        m_fieldVolumeViewerProcess->write(QJsonDocument(msg).toJson(QJsonDocument::Compact) + '\n');
        fieldLog(QByteArray("\n[Field 3D] Viewer already open — bringing it to the front.\n"));
        return;
    }

    const QString script = resolveModelTemplatePath(QStringLiteral("field_viewer.py"));
    if (script.isEmpty() || !QFileInfo::exists(script)) {
        fieldLog(
            QByteArray("\n[Field 3D] Missing scripts/field_viewer.py next to EMStudio.\n"), true);
        return;
    }

    QString pyDetail;
    const QString python = resolveFieldViewerPython(&pyDetail);
    if (python.isEmpty()) {
        fieldLog(
            QByteArray("\n[Field 3D] No Python for the 3D viewer.\n  ")
            + (pyDetail.isEmpty() ? QByteArray("Set FIELD_VIEWER_PYTHON.") : pyDetail.toUtf8())
            + "\n  pip install pyvista pyvistaqt PySide6\n", true);
        return;
    }

    // Immediate feedback while PyVista starts (can take several seconds).
    // Keep the splash until the viewer prints ready / fails.
    if (m_ui && m_ui->layoutView) {
        LayoutView::FieldOverlay ov = m_ui->layoutView->fieldOverlay();
        ov.status = tr("Opening 3D viewer… (may take a few seconds)");
        m_ui->layoutView->setFieldOverlay(ov);
    }
    closeFieldVolumeViewerSplash();
    {
        auto *waitDlg = new QFrame(nullptr, Qt::SplashScreen | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        waitDlg->setAttribute(Qt::WA_DeleteOnClose);
        waitDlg->setObjectName(QStringLiteral("field3dWaitSplash"));
        waitDlg->setStyleSheet(
                QStringLiteral(
                    "QFrame#field3dWaitSplash {"
                    "  background: #ffffff;"
                    "  border: 1px solid #6a6a6a;"
                    "}"
                    "QLabel { color: #222; background: transparent; }"));
        auto *lay = new QVBoxLayout(waitDlg);
        lay->setContentsMargins(20, 16, 20, 16);
        lay->setSpacing(8);
        auto *logoLbl = new QLabel(waitDlg);
        {
            const QPixmap pm(QStringLiteral(":/logo"));
            logoLbl->setPixmap(pm.scaledToWidth(220, Qt::SmoothTransformation));
            logoLbl->setAlignment(Qt::AlignCenter);
        }
        lay->addWidget(logoLbl);
        auto *titleLbl = new QLabel(tr("EMStudio Field 3D"), waitDlg);
        titleLbl->setAlignment(Qt::AlignCenter);
        QFont tf = titleLbl->font();
        tf.setBold(true);
        tf.setPointSize(qMax(11, tf.pointSize() + 1));
        titleLbl->setFont(tf);
        lay->addWidget(titleLbl);
        auto *msgLbl = new QLabel(
                tr("Opening… PyVista may take several seconds."), waitDlg);
        msgLbl->setAlignment(Qt::AlignCenter);
        lay->addWidget(msgLbl);
        waitDlg->adjustSize();
        if (this->window()) {
            const QRect g = this->window()->frameGeometry();
            waitDlg->move(g.center() - waitDlg->rect().center());
        }
        waitDlg->show();
        waitDlg->raise();
        m_fieldVolumeViewerSplash = waitDlg;
        // Safety net only — normal close is on ready / finished.
        QTimer::singleShot(90000, this, [this]() { closeFieldVolumeViewerSplash(); });
    }

    // Window icon: the installed .ico, else the embedded logo in a temp file
    // (never written into the results folder).
    QString iconPath;
    {
        const QDir appDir(QCoreApplication::applicationDirPath());
        for (const QString &c : {appDir.filePath(QStringLiteral("appicon.ico")),
                                 appDir.filePath(QStringLiteral("icons/appicon.ico")),
                                 appDir.filePath(QStringLiteral("../appicon.ico"))}) {
            if (QFileInfo::exists(c)) {
                iconPath = QFileInfo(c).absoluteFilePath();
                break;
            }
        }
        if (iconPath.isEmpty()) {
            const QString tmpLogo = QDir(QDir::tempPath()).filePath(QStringLiteral("emstudio_field_viewer_logo.png"));
            if (QFileInfo::exists(tmpLogo) || QPixmap(QStringLiteral(":/logo")).save(tmpLogo))
                iconPath = tmpLogo;
        }
    }

    const QStringList args = fieldViewerArguments(script, runDir, iconPath);

    if (!m_fieldVolumeViewerProcess) {
        m_fieldVolumeViewerProcess = new QProcess(this);
        m_fieldVolumeViewerProcess->setProcessChannelMode(QProcess::MergedChannels);
        connect(m_fieldVolumeViewerProcess, &QProcess::readyReadStandardOutput,
                this, &MainWindow::onFieldVolumeViewerReadyRead);
        connect(m_fieldVolumeViewerProcess,
                QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                this, &MainWindow::onFieldVolumeViewerFinished);
    }
    m_fieldVolumeViewerOutput.clear();

    // Critical: do not inherit EMStudio's Qt plugin paths — they break VTK/PyVista
    // in the child (window never appears; process dies quietly).
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QStringList scrub = {
        QStringLiteral("QT_PLUGIN_PATH"),
        QStringLiteral("QT_QPA_PLATFORM_PLUGIN_PATH"),
        QStringLiteral("QT_QPA_PLATFORM"),
        QStringLiteral("QML2_IMPORT_PATH"),
        QStringLiteral("QML_IMPORT_PATH"),
        QStringLiteral("QTDIR"),
        QStringLiteral("QT_INSTALL_PREFIX"),
    };
    for (const QString &k : scrub)
        env.remove(k);
    m_fieldVolumeViewerProcess->setProcessEnvironment(env);
    m_fieldVolumeViewerProcess->setWorkingDirectory(QFileInfo(dump).absolutePath());
    m_fieldVolumeViewerProcess->start(python, args);
    if (!m_fieldVolumeViewerProcess->waitForStarted(5000)) {
        closeFieldVolumeViewerSplash();
        fieldLog(
            QByteArray("\n[Field 3D] Failed to start:\n  ")
            + python.toUtf8() + "\n  " + script.toUtf8() + "\n  "
            + m_fieldVolumeViewerProcess->errorString().toUtf8() + "\n", true);
        if (m_ui && m_ui->layoutView) {
            LayoutView::FieldOverlay ov = m_ui->layoutView->fieldOverlay();
            ov.status = tr("Failed to start 3D viewer.");
            m_ui->layoutView->setFieldOverlay(ov);
        }
        return;
    }
    fieldLog(
        QByteArray("\n[Field 3D] Starting the 3D field viewer "
                   "(first open can take several seconds)…\n  ")
        + python.toUtf8() + "\n  " + runDir.toUtf8() + "\n");
}

void MainWindow::closeFieldVolumeViewerSplash()
{
    if (m_fieldVolumeViewerSplash)
        m_fieldVolumeViewerSplash->close();
    m_fieldVolumeViewerSplash.clear();
}

void MainWindow::onFieldVolumeViewerReadyRead()
{
    if (!m_fieldVolumeViewerProcess)
        return;
    const QByteArray chunk = m_fieldVolumeViewerProcess->readAllStandardOutput();
    m_fieldVolumeViewerOutput += chunk;
    const QByteArray lower = chunk.toLower();
    if (lower.contains("field_viewer: ready")) {
        closeFieldVolumeViewerSplash();
        if (m_ui && m_ui->layoutView) {
            LayoutView::FieldOverlay ov = m_ui->layoutView->fieldOverlay();
            ov.status = tr("Field 3D window open");
            m_ui->layoutView->setFieldOverlay(ov);
        }
    }
}

void MainWindow::onFieldVolumeViewerFinished(int exitCode, QProcess::ExitStatus status)
{
    closeFieldVolumeViewerSplash();
    const QByteArray out = m_fieldVolumeViewerOutput
            + (m_fieldVolumeViewerProcess ? m_fieldVolumeViewerProcess->readAllStandardOutput()
                                         : QByteArray());
    m_fieldVolumeViewerOutput = out;
    const bool ok = (status == QProcess::NormalExit && exitCode == 0);
    if (ok) {
        if (m_ui && m_ui->layoutView && m_ui->layoutView->isFieldMode()) {
            LayoutView::FieldOverlay ov = m_ui->layoutView->fieldOverlay();
            if (ov.status.contains(QStringLiteral("Opening 3D"), Qt::CaseInsensitive)
                || ov.status.contains(QStringLiteral("Field 3D window open"), Qt::CaseInsensitive))
                ov.status.clear();
            m_ui->layoutView->setFieldOverlay(ov);
        }
        return;
    }
    QByteArray msg = out.trimmed();
    if (msg.size() > 1200)
        msg = msg.right(1200);
    fieldLog(
        QByteArray("\n[Field 3D] Viewer exited with error (code ")
        + QByteArray::number(exitCode) + ").\n"
        + (msg.isEmpty() ? QByteArray("  (no output — check FIELD_VIEWER_PYTHON / pyvista)\n")
                         : (msg + "\n")), true);
    if (m_ui && m_ui->layoutView) {
        LayoutView::FieldOverlay ov = m_ui->layoutView->fieldOverlay();
        ov.status = tr("3D viewer failed — see Simulation log");
        m_ui->layoutView->setFieldOverlay(ov);
    }
}

/*!*******************************************************************************************************************
 * \brief Slot: LayoutView Z / Log request — queue a forced re-export.
 **********************************************************************************************************************/
void MainWindow::onLayoutFieldSliceRequest(qreal zUm, bool logScale)
{
    m_pendingFieldZUm = zUm;
    m_pendingFieldLog = logScale;
    m_fieldPreferAutoZ = false; // user moved Z / options
    scheduleFieldOverlayRefresh(true);
}

/*!*******************************************************************************************************************
 * \brief Slot: jump to hottest Z (auto-Z / max temperature or |E| in layout ROI).
 **********************************************************************************************************************/
void MainWindow::onLayoutFieldHotZRequest()
{
    if (!m_ui || !m_ui->layoutView || !m_ui->layoutView->isFieldMode())
        return;
    m_pendingFieldLog = m_ui->layoutView->fieldLogScale();
    m_fieldPreferAutoZ = true;
    scheduleFieldOverlayRefresh(true);
}

/*!*******************************************************************************************************************
 * \brief Debounces Field exports so rapid UI changes coalesce into one run.
 **********************************************************************************************************************/
void MainWindow::scheduleFieldOverlayRefresh(bool force)
{
    if (!m_ui || !m_ui->layoutView || !m_ui->layoutView->isFieldMode())
        return;
    if (force)
        m_fieldRefreshForce = true;
    if (!m_fieldSliceDebounce) {
        refreshFieldOverlay(m_fieldRefreshForce);
        m_fieldRefreshForce = false;
        return;
    }
    // Coalesce rapid Z / option changes into one export.
    const int ms = 250;
    if (m_fieldSliceDebounce->interval() != ms)
        m_fieldSliceDebounce->setInterval(ms);
    m_fieldSliceDebounce->start();
}

/*!*******************************************************************************************************************
 * \brief Loads \c field_slice_meta.json + PNG into LayoutView.
 *
 * Reads the PNG via \c QImage::loadFromData so a concurrent writer cannot leave
 * a half-decoded pixmap.
 *
 * \param metaPath Absolute path to \c field_slice_meta.json.
 * \return True if an overlay was applied (valid image and/or status text).
 **********************************************************************************************************************/
bool MainWindow::loadFieldOverlayFromCache(const QString &metaPath)
{
    if (!m_ui || !m_ui->layoutView)
        return false;

    QFile f(metaPath);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    f.close();
    if (!doc.isObject())
        return false;
    const QJsonObject o = doc.object();

    LayoutView::FieldOverlay ov;
    ov.quantity = o.value(QStringLiteral("quantity")).toString();
    ov.status = o.value(QStringLiteral("status")).toString();
    ov.zUm = o.value(QStringLiteral("z_um")).toDouble();
    ov.zMinUm = o.value(QStringLiteral("zmin_um")).toDouble();
    ov.zMaxUm = o.value(QStringLiteral("zmax_um")).toDouble(ov.zMinUm + 1.0);
    ov.xminUm = o.value(QStringLiteral("xmin_um")).toDouble();
    ov.xmaxUm = o.value(QStringLiteral("xmax_um")).toDouble();
    ov.yminUm = o.value(QStringLiteral("ymin_um")).toDouble();
    ov.ymaxUm = o.value(QStringLiteral("ymax_um")).toDouble();
    ov.logScale = o.value(QStringLiteral("log_scale")).toBool();
    ov.volume = o.value(QStringLiteral("volume")).toBool(false);
    if (o.contains(QStringLiteral("clip_um")) && ov.volume)
        ov.zUm = o.value(QStringLiteral("clip_um")).toDouble(ov.zUm);

    const QString pngName = o.value(QStringLiteral("png")).toString(QStringLiteral("field_slice.png"));
    const QString pngPath = QDir(QFileInfo(metaPath).absolutePath()).filePath(pngName);
    if (QFileInfo::exists(pngPath)) {
        QFile pf(pngPath);
        if (pf.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = pf.readAll();
            pf.close();
            if (!ov.image.loadFromData(bytes))
                ov.image = QImage();
        }
    }
    if (ov.image.isNull())
        return false;

    const QString valuesName = o.value(QStringLiteral("values"))
            .toString(QStringLiteral("field_slice_values.bin"));
    const QString valuesPath = QDir(QFileInfo(metaPath).absolutePath()).filePath(valuesName);
    if (QFileInfo::exists(valuesPath)) {
        QFile vf(valuesPath);
        if (vf.open(QIODevice::ReadOnly)) {
            QByteArray magic = vf.read(4);
            if (magic == QByteArrayLiteral("EMFV")) {
                quint32 ver = 0, ny = 0, nx = 0;
                if (vf.read(reinterpret_cast<char *>(&ver), 4) == 4
                    && vf.read(reinterpret_cast<char *>(&ny), 4) == 4
                    && vf.read(reinterpret_cast<char *>(&nx), 4) == 4
                    && ver == 1 && ny > 1 && nx > 1
                    && ny < 20000 && nx < 20000) {
                    const qint64 need = qint64(ny) * qint64(nx) * 4;
                    QByteArray raw = vf.read(need);
                    if (raw.size() == need) {
                        ov.sampleNy = int(ny);
                        ov.sampleNx = int(nx);
                        ov.sampleGrid.resize(int(ny * nx));
                        memcpy(ov.sampleGrid.data(), raw.constData(), size_t(need));
                    }
                }
            }
        }
    }

    m_ui->layoutView->setFieldOverlay(ov);
    {
        const QString qty = ov.quantity.toLower();
        const bool thermalQty = qty.contains(QLatin1String("temp"))
                || qty == QLatin1String("t")
                || isElmerThermalKey(currentSimToolKey());
        m_ui->layoutView->setFieldProbeThermal(thermalQty);
    }
    return ov.valid() || !ov.status.isEmpty();
}

/*!*******************************************************************************************************************
 * \brief Starts (or reuses cache for) a Field Z-slice export into LayoutView.
 *
 * Runs asynchronously via \c QProcess; kills any in-flight export when a newer
 * request arrives. Passes layout content bounds as ROI when available.
 *
 * \param force True to ignore a still-valid on-screen overlay and re-export.
 **********************************************************************************************************************/
void MainWindow::refreshFieldOverlay(bool force)
{
    if (!m_ui || !m_ui->layoutView || !m_ui->layoutView->isFieldMode())
        return;

    LayoutView::FieldOverlay pending;
    pending.zUm = m_pendingFieldZUm;
    pending.logScale = m_pendingFieldLog;

    // The model's tool / run folder may have changed since the last listing
    // (e.g. the layout loads before the simulation tool is switched).
    if (fieldRunDirectory() + QLatin1Char('|') + fieldSourceId() != m_fieldChoicesKey)
        refreshFieldChoices();

    int cycle = 1;
    const QString dump = currentFieldDumpPath(&cycle);
    if (dump.isEmpty()) {
        pending.status = tr("No field dump found. Enable fdump / field_dumps, or open a run with .pvd/.vtk/.vtu.");
        m_ui->layoutView->setFieldOverlay(pending);
        // Once per run folder: the Fields page asks again on every visit.
        if (m_fieldChoicesKey == m_fieldNoDumpLoggedKey)
            return;
        m_fieldNoDumpLoggedKey = m_fieldChoicesKey;
        fieldLog(
            QByteArray("\n[Field] No field dump found under the current results directory.\n"
                       "  Palace: set settings['fdump'] and re-run.\n"
                       "  OpenEMS: enable field_dumps in the model.\n"
                       "  Elmer Thermal: need thermal_results*.vtu after a successful run.\n"));
        return;
    }

    const QString outDir = QFileInfo(dump).absolutePath();
    const QString metaPath = QDir(outDir).filePath(QStringLiteral("field_slice_meta.json"));

    // A cached slice is only reused for the same file and cycle.
    const bool sameDump = (dump == m_fieldLastDumpPath && cycle == m_fieldLastCycle);
    auto cacheMatches = [&]() {
        QFile mf(metaPath);
        if (!mf.open(QIODevice::ReadOnly))
            return false;
        const QJsonObject mo = QJsonDocument::fromJson(mf.readAll()).object();
        const QString src = mo.value(QStringLiteral("source")).toString();
        // Version 1 thermal slices had X/Y swapped (field_slice_export.py SLICE_META_VERSION).
        return mo.value(QStringLiteral("version")).toInt() >= 2
            && mo.value(QStringLiteral("cycle")).toInt(1) == cycle
            && (src.isEmpty() || QFileInfo(src) == QFileInfo(dump));
    };

    // Instant paint from last export while a new one is prepared (avoids UI freeze).
    // Do not keep an old overlay when the dump path changed (new model / new run).
    if (!force && m_ui->layoutView->fieldOverlay().valid()
        && sameDump
        && !m_ui->layoutView->fieldOverlay().volume) {
        return;
    }
    if (!m_ui->layoutView->fieldOverlay().valid() && QFileInfo::exists(metaPath)
        && (m_fieldLastDumpPath.isEmpty() || sameDump) && cacheMatches()) {
        if (loadFieldOverlayFromCache(metaPath)
            && !m_ui->layoutView->fieldOverlay().volume
            && !force) {
            m_fieldLastDumpPath = dump;
            m_fieldLastCycle = cycle;
            m_fieldPreferAutoZ = false;
            return;
        }
    }

    const QString script = resolveFieldSliceExportScript();
    if (script.isEmpty() || !QFileInfo::exists(script)) {
        pending.status = tr("field_slice_export.py not found next to EMStudio (scripts/).");
        m_ui->layoutView->setFieldOverlay(pending);
        fieldLog(
            QByteArray("\n[Field] Missing scripts/field_slice_export.py next to EMStudio.exe.\n"
                       "  Rebuild/copy scripts, or run from a complete install.\n"), true);
        return;
    }

    QString pyDetail;
    const QString python = resolveFieldViewerPython(&pyDetail);
    if (python.isEmpty()) {
        pending.status = pyDetail.isEmpty()
                ? tr("No Python interpreter for Field view.")
                : pyDetail;
        m_ui->layoutView->setFieldOverlay(pending);
        fieldLog(
            QByteArray("\n[Field] No host Python found for Field view.\n"
                       "  Set Preferences → Layout Field → FIELD_VIEWER_PYTHON\n"
                       "  to a Windows python.exe, then:\n"
                       "    pip install pyvista pillow\n"), true);
        return;
    }

    const qreal zUm = m_ui->layoutView->fieldClipZUm();
    const bool logScale = m_ui->layoutView->fieldLogScale();

    LayoutView::FieldOverlay busy = m_ui->layoutView->fieldOverlay();
    busy.zUm = zUm;
    busy.volume = false;
    busy.status = tr("Exporting slice…");
    busy.logScale = logScale;
    m_ui->layoutView->setFieldOverlay(busy);

    // New file: pick a fresh hot Z. Another cycle of the same file keeps Z.
    const bool dumpChanged = (dump != m_fieldLastDumpPath);
    if (dumpChanged)
        m_fieldPreferAutoZ = true;
    m_fieldLastDumpPath = dump;
    m_fieldLastCycle = cycle;
    m_fieldExportOutDir = outDir;

    QStringList args;
    args << script
         << QStringLiteral("--input") << dump
         << QStringLiteral("--outdir") << outDir
         << QStringLiteral("--resolution") << QStringLiteral("512")
         << QStringLiteral("--cycle") << QString::number(cycle);
    if (const QString source = fieldSourceId(); !source.isEmpty())
        args << QStringLiteral("--source") << source;

    if (m_fieldPreferAutoZ)
        args << QStringLiteral("--auto-z");
    else
        args << QStringLiteral("--z-um") << QString::number(zUm, 'g', 12);

    if (logScale)
        args << QStringLiteral("--log");

    const QRectF layoutBb = m_ui->layoutView->layoutContentBoundsUm();
    if (layoutBb.isValid() && layoutBb.width() > 0 && layoutBb.height() > 0) {
        args << QStringLiteral("--xmin-um") << QString::number(layoutBb.left(), 'g', 12)
             << QStringLiteral("--xmax-um") << QString::number(layoutBb.right(), 'g', 12)
             << QStringLiteral("--ymin-um") << QString::number(layoutBb.top(), 'g', 12)
             << QStringLiteral("--ymax-um") << QString::number(layoutBb.bottom(), 'g', 12);
    }

    if (!m_fieldExportProcess) {
        m_fieldExportProcess = new QProcess(this);
        connect(m_fieldExportProcess,
                QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                this, &MainWindow::onFieldExportFinished);
    }
    // Abort any in-flight export without blocking the UI thread.
    if (m_fieldExportProcess->state() != QProcess::NotRunning) {
        ++m_fieldExportToken;
        m_fieldExportRestartPending = true;
        m_fieldRefreshForce = force || m_fieldRefreshForce;
        m_fieldExportProcess->kill();
        // finished() will re-enter refreshFieldOverlay once the process exits.
        return;
    }
    m_fieldExportRestartPending = false;

    const int token = ++m_fieldExportToken;
    m_fieldExportProcess->setProperty("fieldExportToken", token);
    m_fieldExportProcess->setProperty("fieldExportVolume", false);
    m_fieldExportBusy = true;
    m_fieldExportProcess->setProgram(python);
    m_fieldExportProcess->setArguments(args);
    m_fieldExportProcess->setWorkingDirectory(outDir);
    m_fieldExportProcess->setProcessChannelMode(QProcess::MergedChannels);
    m_fieldExportProcess->start();
    if (!m_fieldExportProcess->waitForStarted(1500)) {
        m_fieldExportBusy = false;
        pending = m_ui->layoutView->fieldOverlay();
        pending.status = tr("Failed to start Python:\n%1").arg(python);
        m_ui->layoutView->setFieldOverlay(pending);
        fieldLog(
            QByteArray("\n[Field] Failed to start Python:\n  ")
            + python.toUtf8() + "\n"
            + "  Set FIELD_VIEWER_PYTHON in Preferences to a valid python.exe.\n", true);
    }
}

/*!*******************************************************************************************************************
 * \brief Starts or reuses the Field volume PyVista worker (warm Plotter for orbit).
 **********************************************************************************************************************/
bool MainWindow::ensureFieldVolumeServe(const QString &python,
                                        const QString &script,
                                        const QString &dump,
                                        const QString &outDir,
                                        QString *errorOut)
{
    const QString dumpAbs = QFileInfo(dump).absoluteFilePath();
    if (m_fieldVolumeServeProcess
        && m_fieldVolumeServeProcess->state() != QProcess::NotRunning
        && m_fieldVolumeServeReady
        && m_fieldVolumeServeDump == dumpAbs) {
        return true;
    }

    stopFieldVolumeServe();

    if (!m_fieldVolumeServeProcess) {
        m_fieldVolumeServeProcess = new QProcess(this);
        connect(m_fieldVolumeServeProcess, &QProcess::readyReadStandardOutput,
                this, &MainWindow::onFieldVolumeServeReadyRead);
        connect(m_fieldVolumeServeProcess,
                QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                this, &MainWindow::onFieldVolumeServeFinished);
    }

    m_fieldVolumeServeStdout.clear();
    m_fieldVolumeServeReady = false;
    m_fieldVolumeServeDump = dumpAbs;

    QStringList args;
    args << script
         << QStringLiteral("--volume-serve")
         << QStringLiteral("--input") << dumpAbs
         << QStringLiteral("--outdir") << outDir;

    m_fieldVolumeServeProcess->setProgram(python);
    m_fieldVolumeServeProcess->setArguments(args);
    m_fieldVolumeServeProcess->setWorkingDirectory(outDir);
    m_fieldVolumeServeProcess->setProcessChannelMode(QProcess::SeparateChannels);
    m_fieldVolumeServeProcess->start();
    if (!m_fieldVolumeServeProcess->waitForStarted(5000)) {
        if (errorOut)
            *errorOut = tr("Failed to start volume worker:\n%1").arg(python);
        stopFieldVolumeServe();
        return false;
    }

    // Wait until load+ready (first VTK import can take several seconds).
    const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + 45000;
    while (!m_fieldVolumeServeReady
           && m_fieldVolumeServeProcess->state() != QProcess::NotRunning
           && QDateTime::currentMSecsSinceEpoch() < deadline) {
        m_fieldVolumeServeProcess->waitForReadyRead(200);
        onFieldVolumeServeReadyRead();
    }
    if (!m_fieldVolumeServeReady) {
        const QByteArray err = m_fieldVolumeServeProcess->readAllStandardError();
        if (errorOut) {
            QString msg = QString::fromUtf8(err).trimmed();
            if (msg.size() > 220)
                msg = msg.right(220);
            *errorOut = msg.isEmpty()
                    ? tr("Volume worker did not become ready.")
                    : msg;
        }
        stopFieldVolumeServe();
        return false;
    }
    return true;
}

void MainWindow::stopFieldVolumeServe()
{
    m_fieldVolumeServeReady = false;
    m_fieldVolumeServeDump.clear();
    m_fieldVolumeServeStdout.clear();
    if (!m_fieldVolumeServeProcess)
        return;
    if (m_fieldVolumeServeProcess->state() != QProcess::NotRunning) {
        m_fieldVolumeServeProcess->write("{\"cmd\":\"quit\"}\n");
        m_fieldVolumeServeProcess->waitForBytesWritten(300);
        if (!m_fieldVolumeServeProcess->waitForFinished(800)) {
            m_fieldVolumeServeProcess->kill();
            m_fieldVolumeServeProcess->waitForFinished(500);
        }
    }
}

void MainWindow::requestFieldVolumeRender(bool autoZ, qreal zUm, bool logScale,
                                          qreal azimuth, qreal elevation, qreal camZoom,
                                          int resolution)
{
    if (!m_fieldVolumeServeProcess
        || m_fieldVolumeServeProcess->state() == QProcess::NotRunning
        || !m_fieldVolumeServeReady) {
        return;
    }

    QJsonObject req;
    req.insert(QStringLiteral("cmd"), QStringLiteral("render"));
    req.insert(QStringLiteral("azimuth"), azimuth);
    req.insert(QStringLiteral("elevation"), elevation);
    req.insert(QStringLiteral("zoom"), camZoom);
    req.insert(QStringLiteral("log"), logScale);
    req.insert(QStringLiteral("resolution"), resolution);
    req.insert(QStringLiteral("clip_axis"), QStringLiteral("Z"));
    req.insert(QStringLiteral("auto_z"), autoZ);
    if (!autoZ)
        req.insert(QStringLiteral("z_um"), zUm);

    const int token = ++m_fieldVolumeServeToken;
    m_fieldVolumeServeProcess->setProperty("fieldVolumeToken", token);
    m_fieldExportBusy = true;
    const QByteArray line = QJsonDocument(req).toJson(QJsonDocument::Compact) + '\n';
    m_fieldVolumeServeProcess->write(line);
}

void MainWindow::onFieldVolumeServeReadyRead()
{
    if (!m_fieldVolumeServeProcess)
        return;
    m_fieldVolumeServeStdout += m_fieldVolumeServeProcess->readAllStandardOutput();
    while (true) {
        const int nl = m_fieldVolumeServeStdout.indexOf('\n');
        if (nl < 0)
            break;
        const QByteArray line = m_fieldVolumeServeStdout.left(nl).trimmed();
        m_fieldVolumeServeStdout.remove(0, nl + 1);
        if (line.isEmpty())
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (!doc.isObject())
            continue;
        const QJsonObject o = doc.object();
        const QString cmd = o.value(QStringLiteral("cmd")).toString();
        const bool ok = o.value(QStringLiteral("ok")).toBool();

        if (cmd == QLatin1String("ready") || cmd == QLatin1String("load")) {
            if (ok)
                m_fieldVolumeServeReady = true;
            else if (m_ui && m_ui->layoutView) {
                LayoutView::FieldOverlay pending = m_ui->layoutView->fieldOverlay();
                pending.status = o.value(QStringLiteral("error")).toString(
                    tr("Volume load failed"));
                m_ui->layoutView->setFieldOverlay(pending);
            }
            continue;
        }
        if (cmd != QLatin1String("render"))
            continue;

        const int token = m_fieldVolumeServeProcess->property("fieldVolumeToken").toInt();
        if (token != m_fieldVolumeServeToken)
            continue; // superseded orbit frame
        m_fieldExportBusy = false;

        if (!m_ui || !m_ui->layoutView || !m_ui->layoutView->isFieldMode()
            || !m_ui->layoutView->isFieldVolume()) {
            continue;
        }

        if (!ok) {
            LayoutView::FieldOverlay pending = m_ui->layoutView->fieldOverlay();
            pending.status = o.value(QStringLiteral("error")).toString(
                tr("Volume render failed"));
            m_ui->layoutView->setFieldOverlay(pending);
            continue;
        }

        const QString metaPath = QDir(m_fieldExportOutDir)
                .filePath(QStringLiteral("field_volume_meta.json"));
        if (loadFieldOverlayFromCache(metaPath)) {
            m_fieldPreferAutoZ = false;
            m_fieldLastVolumeClipZUm = m_ui->layoutView->fieldOverlay().zUm;
            m_fieldLastVolumeLog = m_ui->layoutView->fieldOverlay().logScale;
        }
    }
}

void MainWindow::onFieldVolumeServeFinished(int /*exitCode*/, QProcess::ExitStatus /*status*/)
{
    m_fieldVolumeServeReady = false;
    m_fieldExportBusy = false;
}

/*!*******************************************************************************************************************
 * \brief Slot: async Field export process finished — load cache or show error.
 *
 * Ignores superseded tokens and CrashExit (killed for a newer Z).
 **********************************************************************************************************************/
void MainWindow::onFieldExportFinished(int exitCode, QProcess::ExitStatus status)
{
    const int token = m_fieldExportProcess
            ? m_fieldExportProcess->property("fieldExportToken").toInt()
            : -1;
    if (token != m_fieldExportToken) {
        // Superseded / killed — restart if a newer request was queued while busy.
        if (m_fieldExportRestartPending && m_ui && m_ui->layoutView
            && m_ui->layoutView->isFieldMode()) {
            m_fieldExportRestartPending = false;
            const bool force = m_fieldRefreshForce;
            m_fieldRefreshForce = false;
            QTimer::singleShot(0, this, [this, force]() { refreshFieldOverlay(force); });
        }
        return;
    }
    m_fieldExportBusy = false;
    m_fieldExportRestartPending = false;
    if (!m_ui || !m_ui->layoutView || !m_ui->layoutView->isFieldMode())
        return;
    if (!m_fieldExportProcess)
        return;

    const QByteArray out = m_fieldExportProcess->readAll();
    const QString outDir = m_fieldExportOutDir;
    LayoutView::FieldOverlay pending = m_ui->layoutView->fieldOverlay();

    if (status != QProcess::NormalExit || exitCode != 0) {
        // CrashExit usually means we killed the process for a newer Z — ignore.
        if (status == QProcess::CrashExit)
            return;
        QString msg = QString::fromUtf8(out).trimmed();
        const bool missingPv =
            msg.contains(QStringLiteral("No module named 'pyvista'"), Qt::CaseInsensitive)
            || msg.contains(QStringLiteral("No module named 'PIL'"), Qt::CaseInsensitive)
            || msg.contains(QStringLiteral("PyVista"), Qt::CaseInsensitive)
            || msg.contains(QStringLiteral("Pillow"), Qt::CaseInsensitive);
        if (missingPv) {
            pending.status = tr("Need: pip install pyvista pillow\n"
                                "(set FIELD_VIEWER_PYTHON in Preferences)");
            fieldLog(
                QByteArray("\n[Field] PyVista/Pillow not installed for Field view.\n"
                           "  Python used: see Preferences → FIELD_VIEWER_PYTHON\n"
                           "  Fix: python -m pip install pyvista pillow\n"), true);
        } else {
            if (msg.size() > 180)
                msg = msg.right(180);
            pending.status = tr("Field export failed: %1")
                                 .arg(msg.isEmpty() ? tr("(no output)") : msg);
            fieldLog(QByteArray("\n[Field] export failed\n") + out + '\n', true);
        }
        m_ui->layoutView->setFieldOverlay(pending);
        return;
    }

    const bool volume = m_fieldExportProcess->property("fieldExportVolume").toBool();
    const QString metaName = volume ? QStringLiteral("field_volume_meta.json")
                                    : QStringLiteral("field_slice_meta.json");
    const QString metaPath = QDir(outDir).filePath(metaName);
    if (!loadFieldOverlayFromCache(metaPath)) {
        pending.status = tr("Could not load %1").arg(metaName);
        m_ui->layoutView->setFieldOverlay(pending);
    } else {
        m_fieldPreferAutoZ = false;
        const QString qty = m_ui->layoutView->fieldOverlay().quantity.toLower();
        const bool thermalQty = qty.contains(QLatin1String("temp"))
                || qty == QLatin1String("t")
                || isElmerThermalKey(currentSimToolKey());
        m_ui->layoutView->setFieldProbeThermal(thermalQty);
        if (volume) {
            m_fieldLastVolumeClipZUm = m_ui->layoutView->fieldOverlay().zUm;
            m_fieldLastVolumeLog = m_ui->layoutView->fieldOverlay().logScale;
        }
    }
}

void MainWindow::updateResultsViewerFromModel(bool force)
{
    if (!m_resultsViewer)
        return;

    syncResultsViewerHostPython();

    const QString dir = resolveResultsDirectory();
    if (dir.isEmpty()) {
        if (force)
            m_resultsViewer->setTargetDirectory(QString());
        return;
    }

    // On model load always follow the new model. Otherwise don't clobber a folder
    // the user already browsed to unless it's empty/unset or still under this model.
    if (force
        || m_resultsViewer->targetDirectory().isEmpty()
        || QDir(m_resultsViewer->targetDirectory()) == QDir(dir)
        || m_resultsViewer->targetDirectory().startsWith(
               QFileInfo(currentPythonScriptPath()).absolutePath())) {
        m_resultsViewer->setTargetDirectory(dir);
    } else {
        m_resultsViewer->rescan();
    }

    if (m_ui && m_ui->layoutView && m_ui->layoutView->isFieldMode()
        && !m_ui->layoutView->fieldOverlay().valid())
        scheduleFieldOverlayRefresh(false);
}

void MainWindow::syncResultsViewerHostPython()
{
    if (!m_resultsViewer)
        return;

    const QString key = currentSimToolKey().toLower();
    QString pref;
    if (key == QLatin1String("openems"))
        pref = QStringLiteral("OPENEMS_PYTHON");
    else if (isElmerFamilyKey(key))
        pref = QStringLiteral("ELMER_PYTHON");
    else if (key == QLatin1String("palace"))
        pref = QStringLiteral("PALACE_PYTHON");

    m_resultsViewer->setPreferredPythonPreferenceKey(pref);
}

/*!*******************************************************************************************************************
 * \brief Saves the current application settings including geometry, state, system settings, and preferences.
 **********************************************************************************************************************/
void MainWindow::saveSettings()
{
    QSettings settings = emstudioSettings();
    settings.setValue("MainWindow/geometry", saveGeometry());
    settings.setValue("MainWindow/state", saveState());

    if (m_ui && m_ui->cbShowStackupOverrides) {
        m_sysSettings[QStringLiteral("SHOW_STACKUP_OVERRIDES")] =
            m_ui->cbShowStackupOverrides->isChecked();
    }
    if (m_ui && m_ui->splitterStackup) {
        m_sysSettings[QStringLiteral("STACKUP_SPLITTER_STATE")] =
            m_ui->splitterStackup->saveState();
    }

    settings.beginGroup("SystemSettings");
    for (auto it = m_sysSettings.constBegin(); it != m_sysSettings.constEnd(); ++it) {
        settings.setValue(it.key(), it.value());
    }
    settings.endGroup();

    settings.beginGroup("Preferences");
    for (auto it = m_preferences.constBegin(); it != m_preferences.constEnd(); ++it) {
        // Never persist the API key in cleartext — see ASSISTANT_API_KEY_DPAPI below.
        if (it.key() == QLatin1String("ASSISTANT_API_KEY")
            || it.key() == QLatin1String("ASSISTANT_API_KEY_DPAPI"))
            continue;
        settings.setValue(it.key(), it.value());
    }
    {
        const QString plainKey =
            m_preferences.value(QStringLiteral("ASSISTANT_API_KEY")).toString().trimmed();
        settings.remove(QStringLiteral("ASSISTANT_API_KEY"));
        if (plainKey.isEmpty()) {
            settings.remove(QStringLiteral("ASSISTANT_API_KEY_DPAPI"));
        } else {
            const QString enc = SecureStore::protectToBase64(plainKey);
            if (!enc.isEmpty())
                settings.setValue(QStringLiteral("ASSISTANT_API_KEY_DPAPI"), enc);
            else
                qWarning("EMStudio: failed to encrypt ASSISTANT_API_KEY (not saved)");
        }
    }
    settings.endGroup();

    if (m_layoutLayerPanel || m_markupPanel) {
        settings.beginGroup(QStringLiteral("LayoutPreview"));
        if (m_layoutLayerPanel) {
            settings.setValue(QStringLiteral("usedLayersOnly"), m_layoutLayerPanel->usedLayersOnly());
            settings.setValue(QStringLiteral("emLayersOnly"), m_layoutLayerPanel->emLayersOnly());
            settings.setValue(QStringLiteral("showCoordinates"), m_layoutLayerPanel->showCoordinates());
        }
        if (m_ui && m_ui->layoutView) {
            settings.setValue(QStringLiteral("view3d"), m_layoutOnFieldsPage
                                  ? m_substrateIso3d : m_ui->layoutView->isView3d());
            settings.remove(QStringLiteral("viewField"));
        }
        // Prefer the remembered toggle: the Preview button is off until markup/region exists,
        // and writing that temporary off would clear LayoutPreview/regionPreview on Save/exit.
        settings.setValue(QStringLiteral("regionPreview"), m_regionPreviewWanted);
        settings.endGroup();
    }
}

/*!*******************************************************************************************************************
 * \brief Loads application settings such as window geometry, state, system settings, and preferences.
 **********************************************************************************************************************/
void MainWindow::loadSettings()
{
    QSettings settings = emstudioSettings();

    const QByteArray geom  = settings.value("MainWindow/geometry").toByteArray();
    const QByteArray state = settings.value("MainWindow/state").toByteArray();

    if (!geom.isEmpty())
        restoreGeometry(geom);

    bool okState = true;
    if (!state.isEmpty())
        okState = restoreState(state);

    if (!okState) {
        settings.remove("MainWindow/state");

        if (m_ui && m_ui->dockRunControl)
            m_ui->dockRunControl->show();

        if (m_ui && m_ui->dockLog)
            m_ui->dockLog->show();
        if (m_assistantDock)
            m_assistantDock->show();
    }

    if (m_ui && m_ui->dockRunControl && m_ui->dockLog) {
        if (m_ui->dockRunControl->isHidden() && m_ui->dockLog->isHidden()) {
            m_ui->dockRunControl->show();
            m_ui->dockLog->show();
            if (m_assistantDock)
                m_assistantDock->show();
        }
    }

    settings.beginGroup("SystemSettings");
    for (const QString &key : settings.childKeys())
        m_sysSettings[key] = settings.value(key);
    settings.endGroup();

    settings.beginGroup("Preferences");
    for (const QString& key : settings.childKeys())
        m_preferences[key] = settings.value(key);
    settings.endGroup();

    // Decrypt API key into memory; strip encrypted blob from the live map.
    {
        const QString enc =
            m_preferences.take(QStringLiteral("ASSISTANT_API_KEY_DPAPI")).toString();
        if (!enc.isEmpty()) {
            const QString plain = SecureStore::unprotectFromBase64(enc);
            if (!plain.isEmpty())
                m_preferences[QStringLiteral("ASSISTANT_API_KEY")] = plain;
        }
        // Legacy cleartext key (pre-encryption builds) stays until next saveSettings().
    }
    // -------------------------------------------------------------------------------------------------------------
    // First-launch / empty-prefs tool autoload (PATH + common installs; Windows WSL for Palace).
    // Only fills empty keys — never overwrites a user-cleared or custom path.
    // -------------------------------------------------------------------------------------------------------------
    {
        const int autoFilled = ToolAutoDetect::fillEmptyPreferences(m_preferences);
        if (autoFilled > 0) {
            settings.beginGroup(QStringLiteral("Preferences"));
            const QStringList toolKeys = {
                QStringLiteral("WSL_DISTRO"),
                QStringLiteral("Python Path"),
                QStringLiteral("PALACE_PYTHON"),
                QStringLiteral("ELMER_PYTHON"),
                QStringLiteral("FIELD_VIEWER_PYTHON"),
                QStringLiteral("KLAYOUT_EXE"),
                QStringLiteral("ROOM_PATH"),
                QStringLiteral("ROOM_TO_GDS"),
                QStringLiteral("ELMER_SOLVER_PATH"),
                QStringLiteral("PALACE_INSTALL_PATH"),
                QStringLiteral("OPENEMS_INSTALL_PATH"),
            };
            for (const QString &key : toolKeys) {
                const QString v = m_preferences.value(key).toString().trimmed();
                if (!v.isEmpty())
                    settings.setValue(key, v);
            }
            settings.endGroup();
        }
    }

    // Export WSL distro (even if empty -> clears env var)
    exportWslDistroToEnv(m_preferences);

    {
        settings.beginGroup(QStringLiteral("LayoutPreview"));
        m_regionPreviewWanted = settings.value(QStringLiteral("regionPreview"), false).toBool();
        if (m_layoutLayerPanel) {
            const bool usedOnly = settings.value(QStringLiteral("usedLayersOnly"), true).toBool();
            const bool emOnly = settings.value(QStringLiteral("emLayersOnly"), false).toBool();
            const bool showCoords = settings.value(QStringLiteral("showCoordinates"), true).toBool();
            m_layoutLayerPanel->setUsedLayersOnly(usedOnly);
            m_layoutLayerPanel->setEmLayersOnly(emOnly);
            m_layoutLayerPanel->setShowCoordinates(showCoords);
            if (m_ui && m_ui->layoutView)
                m_ui->layoutView->setShowCoordinates(showCoords);
        }
        settings.endGroup();
    }
}

/*!*******************************************************************************************************************
 * \brief Sets up the simulation settings panel using QtPropertyBrowser to allow user configuration of parameters.
 **********************************************************************************************************************/
void MainWindow::setupSettingsPanel()
{
    m_propertyBrowser = new QtTreePropertyBrowser(this);
    m_variantManager  = new VariantManager(m_propertyBrowser);

    m_propertyBrowser->setResizeMode(QtTreePropertyBrowser::ResizeToContents);
    m_propertyBrowser->setPropertiesWithoutValueMarked(true);
    m_propertyBrowser->setHeaderVisible(false);

    QVBoxLayout *layout = new QVBoxLayout(m_ui->wdgSettings);
    layout->setContentsMargins(0, 0, 0, 0);

    // Above the grid: add a setting (by topic, see AddSettingDialog) and filter the grid.
    auto *strip = new QHBoxLayout;
    strip->setContentsMargins(0, 0, 0, 2);
    m_btnAddSetting = new QPushButton(tr("+ Add setting..."), m_ui->wdgSettings);
    m_btnAddSetting->setObjectName(QStringLiteral("btnAddSetting"));
    connect(m_btnAddSetting, &QPushButton::clicked, this, [this]() { openAddSettingDialog(QString()); });
    strip->addWidget(m_btnAddSetting);
    m_settingsFilter = new QLineEdit(m_ui->wdgSettings);
    m_settingsFilter->setObjectName(QStringLiteral("txtSettingsFilter"));
    m_settingsFilter->setPlaceholderText(tr("Filter settings..."));
    m_settingsFilter->setClearButtonEnabled(true);
    connect(m_settingsFilter, &QLineEdit::textChanged, this, [this]() { applySettingsFilter(); });
    strip->addWidget(m_settingsFilter, 1);
    layout->addLayout(strip);
    layout->addWidget(m_propertyBrowser);

    // Right-click: add to this topic, reset or remove a setting.
    if (auto *tree = m_propertyBrowser->findChild<QTreeWidget *>()) {
        tree->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(tree, &QWidget::customContextMenuRequested, this, &MainWindow::showSettingsContextMenu);
    }
    connect(m_ui->editRunPythonScript, &QTextEdit::textChanged,
            this, &MainWindow::updateAddSettingAvailability);

    QtVariantEditorFactory *factory = new VariantFactory();
    m_propertyBrowser->setFactoryForManager(m_variantManager, factory);

    QtVariantProperty *simGroup =
        m_variantManager->addProperty(QtVariantPropertyManager::groupTypeId(), QLatin1String("Simulation Settings"));
    m_simSettingsGroup = simGroup;

    // Remember which settings topics the user collapsed (restored after each grid rebuild).
    connect(m_propertyBrowser, &QtTreePropertyBrowser::collapsed, this, [this](QtBrowserItem *item) {
        if (!m_rebuildingSettingsGrid && item && m_settingTopicGroups.contains(item->property()))
            m_collapsedSettingTopics.insert(item->property()->propertyName());
    });
    connect(m_propertyBrowser, &QtTreePropertyBrowser::expanded, this, [this](QtBrowserItem *item) {
        if (!m_rebuildingSettingsGrid && item && m_settingTopicGroups.contains(item->property()))
            m_collapsedSettingTopics.remove(item->property()->propertyName());
    });

    const QString simTool =
        m_preferences.value(QLatin1String("SIMULATION_TOOL_KEY"), QLatin1String("OpenEMS")).toString();

    QStringList boundaryOptions;
    if (simTool.compare(QLatin1String("OpenEMS"), Qt::CaseInsensitive) == 0) {
        boundaryOptions << QLatin1String("PEC") << QLatin1String("PMC")
        << QLatin1String("MUR") << QLatin1String("PML_8");
    } else if (simTool.compare(QLatin1String("Palace"), Qt::CaseInsensitive) == 0
               || simTool.compare(QLatin1String("Elmer"), Qt::CaseInsensitive) == 0) {
        boundaryOptions << QLatin1String("PEC") << QLatin1String("PMC")
        << QLatin1String("ABC") << QLatin1String("PML");
    } else {
        boundaryOptions << QLatin1String("PEC") << QLatin1String("PMC");
    }

    QtVariantProperty *boundariesGroup =
        m_variantManager->addProperty(QtVariantPropertyManager::groupTypeId(), QLatin1String("Boundaries"));

    const QStringList boundaryNames = {
        QLatin1String("X-"), QLatin1String("X+"),
        QLatin1String("Y-"), QLatin1String("Y+"),
        QLatin1String("Z-"), QLatin1String("Z+")
    };

    const QVariantMap bndMap = m_simSettings.value(QLatin1String("Boundaries")).toMap();

    auto tipForBoundary = [&](const QString &opt) -> QString {
        if (simTool.compare(QLatin1String("OpenEMS"), Qt::CaseInsensitive) == 0) {
            if (opt == QLatin1String("PEC"))   return QLatin1String("PEC: perfect electric conductor (default)");
            if (opt == QLatin1String("PMC"))   return QLatin1String("PMC: perfect magnetic conductor (symmetry)");
            if (opt == QLatin1String("MUR"))   return QLatin1String("MUR: simple absorbing boundary condition");
            if (opt == QLatin1String("PML_8")) return QLatin1String("PML_8: absorbing boundary condition (8 layers)");
        } else if (simTool.compare(QLatin1String("Palace"), Qt::CaseInsensitive) == 0
                   || simTool.compare(QLatin1String("Elmer"), Qt::CaseInsensitive) == 0) {
            if (opt == QLatin1String("PEC")) return QLatin1String("PEC: perfect electric conductor (default)");
            if (opt == QLatin1String("PMC")) return QLatin1String("PMC: perfect magnetic conductor (symmetry)");
            if (opt == QLatin1String("ABC")) return QLatin1String("ABC: absorbing boundary condition");
            if (opt == QLatin1String("PML")) return QLatin1String("PML: currently converted to ABC internally (PML not implemented yet)");
        } else {
            if (opt == QLatin1String("PEC")) return QLatin1String("PEC: perfect electric conductor (default)");
            if (opt == QLatin1String("PMC")) return QLatin1String("PMC: perfect magnetic conductor (symmetry)");
        }
        return QString();
    };

    for (const QString &name : boundaryNames) {
        QtVariantProperty *bndProp =
            m_variantManager->addProperty(QtVariantPropertyManager::enumTypeId(), name);

        bndProp->setAttribute(QLatin1String("enumNames"), boundaryOptions);

        QStringList boundaryTips;
        boundaryTips.reserve(boundaryOptions.size());
        for (const QString& opt : boundaryOptions)
            boundaryTips << tipForBoundary(opt);

        bndProp->setAttribute(QLatin1String("enumToolTips"), boundaryTips);

        const QString savedText = bndMap.value(name, QLatin1String("PEC")).toString().trimmed();

        int idx = boundaryOptions.indexOf(savedText);
        if (idx < 0)
            idx = boundaryOptions.indexOf(QLatin1String("PEC"));
        if (idx < 0)
            idx = 0;

        bndProp->setValue(idx);
        bndProp->setToolTip(boundaryTips.value(idx));

        boundariesGroup->addSubProperty(bndProp);
    }

    QVariantMap initBndMap;
    for (QtProperty *sub : boundariesGroup->subProperties()) {
        const QString side = sub->propertyName();
        const int idx = m_variantManager->value(sub).toInt();
        const QStringList names =
            m_variantManager->attributeValue(sub, QLatin1String("enumNames")).toStringList();
        initBndMap[side] = names.value(idx, QLatin1String("PEC"));
    }
    m_simSettings[QLatin1String("Boundaries")] = initBndMap;

    m_propertyBrowser->addProperty(simGroup);
    m_propertyBrowser->addProperty(boundariesGroup);

    connect(m_variantManager, &QtVariantPropertyManager::valueChanged,
            this, &MainWindow::onSimulationSettingChanged);

    updateBoundaryTooltipsForCurrentTool();
}

/*!*******************************************************************************************************************
 * \brief Handles updates to simulation settings when a property value changes in the property browser.
 * \param property The property that was changed.
 * \param value The new value assigned to the property.
 **********************************************************************************************************************/
void MainWindow::onSimulationSettingChanged(QtProperty* property, const QVariant& value)
{
    if (!property || !m_variantManager || !m_propertyBrowser)
        return;

    // Topic groups of the settings grid carry no value.
    if (m_settingTopicGroups.contains(property))
        return;

    const QString name = property->propertyName();

    static const QSet<QString> boundarySides = {
        QLatin1String("X-"), QLatin1String("X+"),
        QLatin1String("Y-"), QLatin1String("Y+"),
        QLatin1String("Z-"), QLatin1String("Z+")
    };

    if (boundarySides.contains(name)) {
        QtProperty* boundariesGroup = nullptr;

        for (QtProperty* topProp : m_propertyBrowser->properties()) {
            if (topProp->propertyName() == QLatin1String("Boundaries")) {
                boundariesGroup = topProp;
                break;
            }
        }

        if (boundariesGroup) {
            QVariantMap bndMap;
            for (QtProperty* sub : boundariesGroup->subProperties()) {
                const QString side = sub->propertyName();
                const int idx = m_variantManager->value(sub).toInt();
                const QStringList enumNames =
                    m_variantManager->attributeValue(sub, QLatin1String("enumNames")).toStringList();
                bndMap[side] = enumNames.value(idx, QLatin1String("PEC"));
            }
            m_simSettings[QLatin1String("Boundaries")] = bndMap;
        }
    } else {
        m_simSettings[name] = value;
        // The preview shows vias merged like the workflow does.
        if (settingKeyword(name) == QLatin1String("merge_polygon_size") && m_ui->layoutView)
            m_ui->layoutView->setViaMergeSize(currentViaMergeSize());
        // ... and only the GDS datatypes it reads.
        if (settingKeyword(name) == QLatin1String("purpose"))
            refreshLayoutPreview();
    }

    updateBoundaryTooltipsForCurrentTool();
    setStateChanged();
}

/*!*******************************************************************************************************************
 * \brief Handles item clicks in the run control list, triggering tab switching based on selected item.
 * \param item The clicked list item.
 **********************************************************************************************************************/
void MainWindow::on_lstRunControl_itemClicked(QListWidgetItem *item)
{
    if (!item) {
        return;
    }

    QString tabName = item->text();
    int tabIndex = m_tabMap.value(tabName, -1);
    if (tabIndex != -1) {
        showTab(tabIndex);
        if (tabName.compare(QStringLiteral("Output"), Qt::CaseInsensitive) == 0)
            refreshOutputPage();
    }
}

/*!*******************************************************************************************************************
 * \brief Triggered when the "Exit" action is invoked. Closes the application.
 **********************************************************************************************************************/
void MainWindow::on_actionExit_triggered()
{
    close();
}

/*!*******************************************************************************************************************
 * \brief Triggered when the "Save As" action is invoked.
 *
 * Opens a file dialog to let the user choose a new file name and location
 * for the current Python model. The chosen path is stored in
 * txtRunPythonScript and PALACE_MODEL_FILE, and then the model is saved
 * via applyPythonScriptFromEditor().
 **********************************************************************************************************************/
void MainWindow::on_actionSave_As_triggered()
{
    if (!ensurePythonScriptPathBySaveAs(true))
        return;

    on_actionSave_triggered();
}

/*!*******************************************************************************************************************
 * \brief Triggered when the "Save" action is invoked.
 *
 * Behaviour depends on where Ctrl+S was pressed:
 *
 * - If the focus is inside the Python editor (editRunPythonScript or any of its children),
 *   the Python script is considered the source of truth:
 *      Python editor  -> parsed into m_simSettings / GUI.
 *
 * - If the focus is outside the Python editor (GUI widgets, tables, line edits, etc.),
 *   the GUI is considered the source of truth for the script:
 *      GUI state      -> regenerated Python script (if state changed and editor is not modified)
 *                     -> parsed back into m_simSettings.
 *
 * In both cases, after a successful applyPythonScriptFromEditor(), settings are saved and
 * the window is marked as "saved" (no '*').
 **********************************************************************************************************************/
/*void MainWindow::on_actionSave_triggered()
{
    bool pythonEditorActive = false;
    if (QWidget *fw = QApplication::focusWidget()) {
        pythonEditorActive =
            (fw == m_ui->editRunPythonScript) ||
            m_ui->editRunPythonScript->isAncestorOf(fw);
    }

    if (!pythonEditorActive) {
        const QString scriptPath = m_ui->txtRunPythonScript->text().trimmed();
        if (!scriptPath.isEmpty() && QFileInfo(scriptPath).exists()) {
            loadPythonScriptToEditor(scriptPath);
        }
    }

    if (!applyPythonScriptFromEditor())
        return;

    saveSettings();
    setStateSaved();

    info("All changes saved successfully.", true);
}*/
void MainWindow::on_actionSave_triggered()
{
    QString filePath = m_ui->txtRunPythonScript->text().trimmed();
    if (filePath.isEmpty()) {
        if (!ensurePythonScriptPathBySaveAs(false))
            return;
        filePath = m_ui->txtRunPythonScript->text().trimmed();
        if (filePath.isEmpty())
            return;
    }

    // Sync, re-parse and reload ask for several preview builds; one at the end is enough.
    LayoutPreviewHold previewHold(this);

    QString script = m_ui->editRunPythonScript->toPlainText();
    const QString simKey = currentSimToolKey().toLower();

    if (script.trimmed().isEmpty()) {
        if (simKey == QLatin1String("openems"))
            script = createDefaultOpenemsScript();
        else if (isElmerThermalKey(simKey))
            script = createDefaultElmerThermalScript();
        else if (isElmerEmKey(simKey))
            script = createDefaultElmerEmScript();
        else
            script = createDefaultPalaceScript();
        setEditorScriptPreservingState(script);
    }

    syncGuiSettingsToPythonEditor();

    if (!applyPythonScriptFromEditor())
        return;

    // Save As and the first Save of a new model create a file: list it under File > Recent.
    addRecentPythonModel(QFileInfo(QDir::fromNativeSeparators(filePath)).absoluteFilePath());

    // The markup sidecar belongs to the model: saved with it (also under a new name after Save As).
    const QString markupPath = EmMarkup::sidecarPath(currentPythonScriptPath());
    if (!markupPath.isEmpty() && (m_markupDirty || markupPath != m_markupPath)
            && (!m_markup.isEmpty() || QFileInfo::exists(markupPath))) {
        m_markupPath = markupPath;
        if (!saveMarkup())
            return;
    }

    saveSettings();
    setStateSaved();
    info("All changes saved successfully.", true);
}


/*!*******************************************************************************************************************
 * \brief Updates simulation parameters in the GUI using values stored in \c m_simSettings.
 * This includes restoring property browser values, filling in text fields, loading port table, and reading GDS/substrate data.
 **********************************************************************************************************************/
void MainWindow::updateSimulationSettings()
{
    if (!m_variantManager)
        return;

    const QList<QtProperty*> topLevelProps = m_propertyBrowser->properties();

    for (QtProperty* groupProp : topLevelProps)
    {
        const QString groupName = groupProp->propertyName();
        const QList<QtProperty*> subProps = groupProp->subProperties();

        if (groupName == "Boundaries" && m_simSettings.contains("Boundaries")) {
            QVariantMap bndMap = m_simSettings["Boundaries"].toMap();
            for (QtProperty* prop : subProps) {
                const QString side = prop->propertyName();
                if (bndMap.contains(side)) {
                    QString valueStr = bndMap.value(side).toString();
                    QStringList options = m_variantManager->attributeValue(prop, "enumNames").toStringList();
                    int idx = options.indexOf(valueStr);
                    if (idx >= 0)
                        m_variantManager->setValue(prop, idx);
                }
            }
        }
        else if (groupProp == m_simSettingsGroup) {
            forEachSimSettingProperty([&](QtProperty *prop) {
                const QString name = prop->propertyName();
                if (m_simSettings.contains(name)) {
                    QVariant val = m_simSettings.value(name);

                    if (val.isValid())
                        m_variantManager->setValue(prop, val);
                }
            });
        }
        else {
            for (QtProperty* prop : subProps) {
                const QString name = prop->propertyName();
                if (m_simSettings.contains(name)) {
                    QVariant val = m_simSettings.value(name);

                    if (val.isValid())
                        m_variantManager->setValue(prop, val);
                }
            }
        }
    }

    if (m_simSettings.contains("GdsFile"))
        m_ui->txtGdsFile->setText(m_simSettings["GdsFile"].toString());

    if (m_simSettings.contains("SubstrateFile"))
        m_ui->txtSubstrate->setText(m_simSettings["SubstrateFile"].toString());

    if (QFileInfo().exists(m_ui->txtGdsFile->text())) {
        updateGdsUserInfo();
    }

    if (m_simSettings.contains("TopCell")) {
        QSignalBlocker b(m_ui->cbxTopCell);
        const QString top = m_simSettings["TopCell"].toString().trimmed();
        const int idx = m_ui->cbxTopCell->findText(top);
        if (idx >= 0)
            m_ui->cbxTopCell->setCurrentIndex(idx);
        else if (!top.isEmpty())
            m_ui->cbxTopCell->setCurrentText(top);
    }

    if (m_simSettings.contains("RunPythonScript")) {
        m_ui->txtRunPythonScript->setText(m_simSettings["RunPythonScript"].toString());
        if(QFileInfo().exists(m_simSettings["RunPythonScript"].toString())) {
            loadPythonScriptToEditor(m_simSettings["RunPythonScript"].toString());
        }
    }

    if(QFileInfo().exists(m_ui->txtGdsFile->text())) {
        updateGdsUserInfo();
    }

    if(QFileInfo().exists(m_ui->txtSubstrate->text())) {
        m_subLayers = readSubstrateLayers(m_ui->txtSubstrate->text());
        drawSubstrate(m_ui->txtSubstrate->text());
        refreshThermalTargetCombos();
    }
    updateEditStackupButtonState();

    // Rebuild ports from the Python editor text (GUI→script is synced on Save).
    // Do not use m_simSettings["Ports"] — it is not kept up to date with the table.
    if (!isElmerThermalKey(currentSimToolKey().toLower())) {
        m_ui->tblPorts->setRowCount(0);
        rebuildLayerMapping();
        const auto parsed = parsePortsFromScript(m_ui->editRunPythonScript->toPlainText());
        if (!parsed.isEmpty())
            appendParsedPortsToTable(parsed);
        if (m_ui->cbSubLayerNames->isEnabled() && m_ui->cbSubLayerNames->isChecked())
            applySubLayerNamesToPorts(true);
    }
}


/*!*******************************************************************************************************************
 * \brief Updates the text color of a QLineEdit depending on the existence of the specified path.
 * \param lineEdit The QLineEdit to modify.
 * \param path The file or directory path to check.
 **********************************************************************************************************************/
void MainWindow::setLineEditPalette(QLineEdit* lineEdit, const QString& path)
{
    QPalette palette = lineEdit->palette();

    if (QFile::exists(path)) {
        palette.setColor(QPalette::Text, Qt::blue);
    } else {
        palette.setColor(QPalette::Text, Qt::red);
    }

    lineEdit->setPalette(palette);
}

void MainWindow::updateEditStackupButtonState()
{
    if (!m_ui || !m_ui->btnEditStackup)
        return;
    const QString path = m_ui->txtSubstrate->text().trimmed();
    m_ui->btnEditStackup->setEnabled(!path.isEmpty() && QFileInfo::exists(path));
}

/*!*******************************************************************************************************************
 * \brief Resolve Layout File to GDS for readers/solvers (ROOM → companion GDS beside model, else cache).
 **********************************************************************************************************************/
QString MainWindow::resolveLayoutGdsPath(const QString &layoutPath, QString *errorMsg) const
{
    const QString path = layoutPath.trimmed();
    if (path.isEmpty()) {
        if (errorMsg)
            *errorMsg = tr("Layout file path is empty.");
        return {};
    }
    if (!QFileInfo::exists(path)) {
        if (errorMsg)
            *errorMsg = tr("Layout file does not exist:\n%1").arg(path);
        return {};
    }
    if (!isRoomLayoutPath(path))
        return QFileInfo(path).absoluteFilePath();

    const QString exe = resolvedRoomToGdsExe();
    const QString companion = companionLayoutGdsBesideModel();
    return materializeRoomLayoutGds(path, exe, errorMsg, companion);
}

QString MainWindow::resolvedRoomToGdsExe() const
{
    // Door launches EMStudio with ROOM_TO_GDS pointing at the bundled ROOMZ-aware converter.
    const QString fromEnv = qEnvironmentVariable("ROOM_TO_GDS").trimmed();
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv))
        return QDir::fromNativeSeparators(fromEnv);

    const QString configured = m_preferences.value(QStringLiteral("ROOM_TO_GDS")).toString().trimmed();
    if (!configured.isEmpty() && QFileInfo::exists(configured))
        return QDir::fromNativeSeparators(configured);
    return ToolAutoDetect::findRoomToGds(m_preferences);
}

/*!*******************************************************************************************************************
 * \brief Basename stem for the companion GDS (layout/cell name, not the Python file stem).
 **********************************************************************************************************************/
QString MainWindow::companionLayoutGdsStem() const
{
    const QString layout = m_ui && m_ui->txtGdsFile ? m_ui->txtGdsFile->text().trimmed() : QString();
    if (isRoomLayoutPath(layout)) {
        QString name = QFileInfo(layout).fileName();
        static const QString kLayoutRoom = QStringLiteral(".layout.room");
        if (name.endsWith(kLayoutRoom, Qt::CaseInsensitive))
            return name.left(name.size() - kLayoutRoom.size());
        static const QString kRoom = QStringLiteral(".room");
        if (name.endsWith(kRoom, Qt::CaseInsensitive))
            return name.left(name.size() - kRoom.size());
        return QFileInfo(layout).completeBaseName();
    }

    QString cell = m_ui && m_ui->cbxTopCell ? m_ui->cbxTopCell->currentText().trimmed() : QString();
    if (cell.isEmpty())
        cell = m_simSettings.value(QStringLiteral("TopCell")).toString().trimmed();
    if (cell.isEmpty())
        cell = m_simSettings.value(QStringLiteral("gds_cellname")).toString().trimmed();
    if (!cell.isEmpty())
        return cell;

    const QString script = currentPythonScriptPath().trimmed();
    return script.isEmpty() ? QString() : QFileInfo(script).completeBaseName();
}

/*!*******************************************************************************************************************
 * \brief Absolute path of <layoutOrCellStem>.gds next to the open model script.
 **********************************************************************************************************************/
QString MainWindow::companionLayoutGdsBesideModel() const
{
    const QString script = currentPythonScriptPath().trimmed();
    if (script.isEmpty())
        return {};
    const QFileInfo fi(script);
    const QString stem = companionLayoutGdsStem();
    if (fi.absolutePath().isEmpty() || stem.isEmpty())
        return {};
    return fi.absoluteDir().filePath(stem + QLatin1String(".gds"));
}

/*!*******************************************************************************************************************
 * \brief Before Run: convert ROOM Layout File to ./<layoutStem>.gds beside the model (script already names it).
 **********************************************************************************************************************/
bool MainWindow::prepareLayoutForRun(QString *errorMsg)
{
    restoreLayoutPathAfterRun();

    const QString layoutPath = m_ui && m_ui->txtGdsFile ? m_ui->txtGdsFile->text().trimmed() : QString();
    if (!isRoomLayoutPath(layoutPath))
        return prepareMarkupLayoutForRun(errorMsg);

    const QString companion = companionLayoutGdsBesideModel();
    if (companion.isEmpty()) {
        if (errorMsg)
            *errorMsg = tr("Cannot derive companion GDS name (set Layout File / Top Cell).");
        return false;
    }

    const QString exe = resolvedRoomToGdsExe();
    QString err;
    const QString gdsPath = materializeRoomLayoutGds(layoutPath, exe, &err, companion);
    if (gdsPath.isEmpty()) {
        if (errorMsg)
            *errorMsg = err;
        return false;
    }

    // Script should already use the companion basename (Save / applyGdsAndXmlPaths). Ensure disk
    // matches the editor if the user still has a ROOM path in gds_filename.
    const QString scriptPath = m_simSettings.value(QStringLiteral("RunPythonScript")).toString().trimmed();
    if (!scriptPath.isEmpty() && QFileInfo::exists(scriptPath) && m_ui && m_ui->editRunPythonScript) {
        QString text = m_ui->editRunPythonScript->toPlainText();
        const QString before = text;
        applyGdsAndXmlPaths(text, currentSimToolKey().toLower());
        if (text != before) {
            QFile out(scriptPath);
            if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
                if (errorMsg)
                    *errorMsg = tr("Cannot write model script for ROOM→GDS run:\n%1").arg(scriptPath);
                return false;
            }
            out.write(text.toUtf8());
            out.close();
            {
                QSignalBlocker b(m_ui->editRunPythonScript);
                m_ui->editRunPythonScript->setPlainText(text);
            }
        }
    }

    info(tr("ROOM layout converted to GDS for this run:\n%1").arg(gdsPath));
    return prepareMarkupLayoutForRun(errorMsg);
}

/*!*******************************************************************************************************************
 * \brief Restore ROOM path in the on-disk model script after a run that used a temporary GDS.
 **********************************************************************************************************************/
void MainWindow::restoreLayoutPathAfterRun()
{
    if (!m_layoutPathPatchedForRun || m_layoutPathPatchedScript.isEmpty())
        return;

    if (m_ui && m_ui->editRunPythonScript) {
        QFile out(m_layoutPathPatchedScript);
        if (out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            out.write(m_ui->editRunPythonScript->toPlainText().toUtf8());
            out.close();
        }
    }
    m_layoutPathPatchedForRun = false;
    m_layoutPathPatchedScript.clear();
}

/*!*******************************************************************************************************************
 * \brief Updates internal layout information from the selected Layout File (GDS or ROOM).
 * This includes extracting cells and layers, updating the top cell combo box, and enabling the "Add Port" button.
 **********************************************************************************************************************/
void MainWindow::updateGdsUserInfo()
{
    const QString filePath = m_ui->txtGdsFile->text();
    if (!QFileInfo().exists(filePath))
        return;

    m_sysSettings["GdsDir"] = QFileInfo(filePath).absolutePath();
    m_ui->btnAddPort->setEnabled(true);

    QString readPath = filePath;
    if (isRoomLayoutPath(filePath)) {
        QString err;
        readPath = resolveLayoutGdsPath(filePath, &err);
        if (readPath.isEmpty()) {
            error(err);
            return;
        }
    }

    // Load and Save call this several times for the same file: read it only when it changed.
    const QString key = gdsFileKey(filePath); // key by Layout File (ROOM or GDS), not only cache GDS
    if (key.isEmpty() || key != m_gdsInfoCache.key) {
        m_gdsInfoCache.key.clear();
        if (readGdsFileInfo(readPath, &m_gdsInfoCache))
            m_gdsInfoCache.key = key;
    }
    m_cells  = m_gdsInfoCache.cells;
    m_layers = m_gdsInfoCache.layers;
    // What gds2palace / gds2openEMS load without a (valid) cell name: top_level()[0]
    // (Cadence $$$CONTEXT_INFO$$$ already filtered out in readGdsFileInfo).
    m_gdsTopCell = m_gdsInfoCache.topCells.value(0, m_cells.value(0));

    QString desired = m_simSettings.value("TopCell").toString().trimmed();
    if (desired.isEmpty())
        desired = m_simSettings.value("gds_cellname").toString().trimmed();
    if (desired.isEmpty())
        desired = m_ui->cbxTopCell->currentText().trimmed();
    // Cadence stream-out placeholder is never a useful simulation top.
    if (desired == QLatin1String("$$$CONTEXT_INFO$$$")
            && !m_gdsTopCell.isEmpty() && m_gdsTopCell != desired) {
        desired.clear();
    }

    QSignalBlocker blocker(m_ui->cbxTopCell);

    m_ui->cbxTopCell->clear();
    m_ui->cbxTopCell->addItems(m_cells);
    m_ui->cbxTopCell->setSizeAdjustPolicy(QComboBox::AdjustToContents);

    int idx = -1;
    if (!desired.isEmpty())
        idx = m_ui->cbxTopCell->findText(desired);

    bool topWasResolved = false;
    QString top;

    if (idx >= 0) {
        m_ui->cbxTopCell->setCurrentIndex(idx);
        top = desired;
        topWasResolved = true;
    } else if (!m_cells.isEmpty()) {
        // No usable cell name: show the GDS top cell, which is what the script then loads.
        m_ui->cbxTopCell->setCurrentIndex(qMax(0, m_ui->cbxTopCell->findText(m_gdsTopCell)));
        if (desired.isEmpty()) {
            top = m_ui->cbxTopCell->currentText().trimmed();
            topWasResolved = true;
        } else if (!m_importingModelGds) {
            info(QString("TopCell '%1' not found in GDS; the script falls back to the top cell '%2'.")
                     .arg(desired, m_gdsTopCell));
        }
    }

    m_simSettings["GdsFile"] = m_ui->txtGdsFile->text();

    if (topWasResolved) {
        m_simSettings["TopCell"]      = top;
        m_simSettings["gds_cellname"] = top;
        m_simSettings["cellname"]     = top;
    }

    updateSubLayerNamesCheckboxState();
    refreshLayoutPreview();
}

/*!*******************************************************************************************************************
 * \brief Opens a file dialog for selecting a layout file (GDS or ROOM) and updates UI and settings.
 **********************************************************************************************************************/
void MainWindow::on_btnGdsFile_clicked()
{
    QString defaultDir = QDir::homePath();

    if (m_sysSettings.contains("GdsDir")) {
        QString dirPath = m_sysSettings["GdsDir"].toString();
        if (QDir(dirPath).exists()) {
            defaultDir = dirPath;
        }
    }

    QString filePath = QFileDialog::getOpenFileName(this, tr("Select Layout File"), defaultDir,
                                                    layoutFileDialogFilter());
    if (!filePath.isEmpty()) {
        m_ui->txtGdsFile->setText(filePath);
        m_simSettings[QStringLiteral("GdsFile")] = filePath;
        if (!m_modelGdsKey.isEmpty())
            m_simSettings[m_modelGdsKey] = filePath;
        updateGdsUserInfo();
        syncGuiPathsToPythonEditor();
        setStateChanged();
    }
}

QString MainWindow::parseKlayoutExeOnly(const QString &raw) const
{
    QString path = raw.trimmed();
    path.remove(QLatin1Char('"'));

    const int exeIdx = path.indexOf(QStringLiteral(".exe"), 0, Qt::CaseInsensitive);
    if (exeIdx >= 0)
        path = path.left(exeIdx + 4);

    return path.trimmed();
}

QStringList MainWindow::parseKlayoutUserArgs(const QString &raw) const
{
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty())
        return {};

#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    return QProcess::splitCommand(trimmed);
#else
    return trimmed.split(QLatin1Char(' '), Qt::SkipEmptyParts);
#endif
}

QStringList MainWindow::extractLegacyKlayoutArgsFromExeField(const QString &raw) const
{
    const QString trimmed = raw.trimmed();
    const int exeIdx = trimmed.indexOf(QStringLiteral(".exe"), 0, Qt::CaseInsensitive);
    if (exeIdx < 0)
        return {};

    QString tail = trimmed.mid(exeIdx + 4).trimmed();
    tail.remove(QLatin1Char('"'));
    return parseKlayoutUserArgs(tail);
}

QStringList MainWindow::buildKlayoutLaunchArgs(const QString &gdsPath, const QString &topCell) const
{
    const QString rawExe = m_preferences.value(QStringLiteral("KLAYOUT_EXE")).toString();

    QStringList args = parseKlayoutUserArgs(
        m_preferences.value(QStringLiteral("KLAYOUT_OPTIONS")).toString());
    if (args.isEmpty())
        args = extractLegacyKlayoutArgsFromExeField(rawExe);

    auto hasFlag = [&args](const QString &flag) {
        return args.contains(flag, Qt::CaseInsensitive);
    };

    if (!hasFlag(QStringLiteral("-e")) && !hasFlag(QStringLiteral("-ne")))
        args << QStringLiteral("-e");

    
    QString tech;
    const int nIdx = args.indexOf(QStringLiteral("-n"));
    if (nIdx >= 0 && nIdx + 1 < args.size() && !args.at(nIdx + 1).startsWith(QLatin1Char('-')))
        tech = args.at(nIdx + 1).trimmed();

    const QString macroPath = QDir::toNativeSeparators(resolveKlayoutShowGdsScript());
    if (QFileInfo::exists(macroPath)) {
        args << QStringLiteral("-rm") << macroPath;
        if (!tech.isEmpty())
            args << QStringLiteral("-rd") << QStringLiteral("tech=%1").arg(tech);
        if (!topCell.isEmpty())
            args << QStringLiteral("-rd") << QStringLiteral("topcell=%1").arg(topCell);
    }

    args << QDir::toNativeSeparators(gdsPath);
    return args;
}

/*!*******************************************************************************************************************
 * \brief Opens the current GDS layout in KLayout using KLAYOUT_EXE from Preferences.
 **********************************************************************************************************************/
void MainWindow::on_btnShowInKlayout_clicked()
{
    const QString rawExe = m_preferences.value(QStringLiteral("KLAYOUT_EXE")).toString();
    const QString klayoutExe = parseKlayoutExeOnly(rawExe);
    if (klayoutExe.isEmpty() || !QFileInfo::exists(klayoutExe)) {
        error(tr("KLayout executable is not configured or not found:\n%1").arg(klayoutExe.isEmpty() ? rawExe : klayoutExe));
        return;
    }

    const QString gdsPath = m_ui->txtGdsFile->text().trimmed();
    if (gdsPath.isEmpty() || !QFileInfo::exists(gdsPath)) {
        error(tr("Layout file is not set or does not exist."));
        return;
    }

    const QString topCell = m_ui->cbxTopCell->currentText().trimmed();
    const QString workDir = QFileInfo(gdsPath).absolutePath();
    const QStringList args = buildKlayoutLaunchArgs(gdsPath, topCell);

    QString launchMsg = tr("Launching KLayout: %1 %2")
                            .arg(klayoutExe, args.join(QLatin1Char(' ')));
    if (!topCell.isEmpty())
        launchMsg += tr(" (top cell: %1)").arg(topCell);
    info(launchMsg, false);

    if (!startKlayoutDetached(klayoutExe, args, workDir)) {
        error(tr("Failed to start KLayout:\n%1 %2")
                  .arg(klayoutExe, args.join(QLatin1Char(' '))));
    }
}

/*!*******************************************************************************************************************
 * \brief Starts KLayout detached from EMStudio.
 *
 * On Windows, batch launchers (.bat/.cmd) such as the IHP PDK \c start_klayout_sg13g2.bat must be run
 * through \c cmd.exe /c so environment setup (KLAYOUT_PATH, \c -nn tech) and forwarded args (%*) work
 * the same as in an interactive terminal.
 **********************************************************************************************************************/
bool MainWindow::startKlayoutDetached(const QString &program, const QStringList &args,
                                      const QString &workDir) const
{
    const QString cwd = workDir.isEmpty() ? QDir::currentPath() : workDir;

#if defined(Q_OS_WIN)
    const QString lower = program.toLower();
    if (lower.endsWith(QStringLiteral(".bat")) || lower.endsWith(QStringLiteral(".cmd"))) {
        QStringList cmdArgs;
        cmdArgs << QStringLiteral("/c") << QDir::toNativeSeparators(program);
        cmdArgs += args;
        return QProcess::startDetached(QStringLiteral("cmd.exe"), cmdArgs, cwd);
    }
#endif

    return QProcess::startDetached(program, args, cwd);
}

/*!*******************************************************************************************************************
 * \brief Triggered when the GDS file text is edited by the user. Updates text color and simulation state.
 * \param arg1 The new path entered.
 **********************************************************************************************************************/
void MainWindow::on_txtGdsFile_textEdited(const QString &arg1)
{
    setLineEditPalette(m_ui->txtGdsFile, arg1);
    setStateChanged();
}

/*!*******************************************************************************************************************
 * \brief Triggered when the GDS file text is changed. Updates the UI and simulation state.
 * \param arg1 The new GDS file path.
 **********************************************************************************************************************/
void MainWindow::on_txtGdsFile_textChanged(const QString &arg1)
{
    setLineEditPalette(m_ui->txtGdsFile, arg1);
    updateGdsUserInfo();
    setStateChanged();
}

/*!*******************************************************************************************************************
 * \brief Opens a file dialog to select a Python script and loads it into the script editor.
 * Also updates the simulation settings accordingly.
 **********************************************************************************************************************/
void MainWindow::on_btnRunPythonScript_clicked()
{
    const bool noPortsYet = (m_ui->tblPorts->rowCount() == 0);

    const QString gdsPath = m_ui->txtGdsFile->text().trimmed();
    const QString subPath = m_ui->txtSubstrate->text().trimmed();

    const bool haveGds = !gdsPath.isEmpty() && QFileInfo().exists(gdsPath);
    const bool haveSub = !subPath.isEmpty() && QFileInfo().exists(subPath);

    if (noPortsYet && (!haveGds || !haveSub)) {
        const QString msg =
            tr("No ports are defined yet, but the GDS and/or substrate files are not set or do not exist.\n\n")
            + tr("Do you want to continue loading the Python script WITHOUT importing ports?\n\n")
            + tr("Choose \"Cancel\" to set GDS and substrate first.");

        this->raise();
        this->activateWindow();

        QMessageBox box(this);
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(tr("Import Ports From Script"));
        box.setText(msg);
        box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
        box.setDefaultButton(QMessageBox::Cancel);
        box.setWindowModality(Qt::WindowModal);

        const int ret = box.exec();

        if (ret == QMessageBox::Cancel) {
            return;
        }
    }

    QString defaultDir = QDir::homePath();

    if (m_simSettings.contains("RunPythonScript")) {
        QFileInfo fileInfo(m_simSettings["RunPythonScript"].toString());
        if (fileInfo.exists()) {
            defaultDir = fileInfo.absolutePath();
        }
    }
    else if(QFileInfo().exists(m_ui->txtGdsFile->text())) {
        defaultDir = QFileInfo(m_ui->txtGdsFile->text()).absolutePath();
    }
    else if(QFileInfo().exists(m_ui->txtSubstrate->text())) {
        defaultDir = QFileInfo(m_ui->txtSubstrate->text()).absolutePath();
    }

    QString filePath = QFileDialog::getOpenFileName(this, tr("Select Python Script"), defaultDir,
                                                    tr("Python Files (*.py);;All Files (*)"));
    if (!filePath.isEmpty()) {
        m_ui->txtRunPythonScript->setText(filePath);
        m_simSettings["RunPythonScript"] = filePath;
        loadPythonScriptToEditor(filePath);
        setStateChanged();
    }
}

/*!*******************************************************************************************************************
 * \brief Triggered when the Python script path is edited. Updates text color and marks state as changed.
 * \param arg1 The newly typed script path.
 **********************************************************************************************************************/
void MainWindow::on_txtRunPythonScript_textEdited(const QString &arg1)
{
    setLineEditPalette(m_ui->txtRunPythonScript, arg1);
    setStateChanged();
}

/*!*******************************************************************************************************************
 * \brief Triggered when the Python script path is changed. Updates line color and marks state as changed.
 * \param arg1 The new script path.
 **********************************************************************************************************************/
void MainWindow::on_txtRunPythonScript_textChanged(const QString &arg1)
{
    setLineEditPalette(m_ui->txtRunPythonScript, arg1);
    setStateChanged();
}

/*!*******************************************************************************************************************
 * \brief Adds a new port row to the port table with default values and available layers.
 **********************************************************************************************************************/
void MainWindow::on_btnAddPort_clicked()
{
    if (isElmerThermalKey(currentSimToolKey())) {
        addThermalObjectRow();
        return;
    }

    const int row = m_ui->tblPorts->rowCount();
    m_ui->tblPorts->insertRow(row);

    QList<int> gdsNums;
    gdsNums.reserve(m_layers.size());
    for (const auto& layer : m_layers)
        gdsNums.push_back(layer.first);
    std::sort(gdsNums.begin(), gdsNums.end());

    QStringList subNames = m_subLayers;
    subNames.removeDuplicates();
    std::sort(subNames.begin(), subNames.end(),
              [](const QString& a, const QString& b){
                  return QString::localeAwareCompare(a, b) < 0;
              });

    auto* sourceLayerBox = new QComboBox();
    auto* fromLayerBox   = new QComboBox();
    auto* toLayerBox     = new QComboBox();
    auto* directionBox   = new QComboBox();

    sourceLayerBox->addItem(QString());
    fromLayerBox->addItem(QString());
    toLayerBox->addItem(QString());

    for (int n : gdsNums) {
        const QString s = QString::number(n);
        sourceLayerBox->addItem(s);
        fromLayerBox->addItem(s);
        toLayerBox->addItem(s);
    }

    for (const QString& nm : subNames) {
        sourceLayerBox->addItem(nm);
        fromLayerBox->addItem(nm);
        toLayerBox->addItem(nm);
    }

    directionBox->addItems(QStringList() << "x" << "y" << "z" << "-x" << "-y" << "-z");
    directionBox->setCurrentText("z");

    m_ui->tblPorts->setItem(row, 0, new QTableWidgetItem(QString::number(row + 1)));
    m_ui->tblPorts->setItem(row, 1, new QTableWidgetItem("1"));
    m_ui->tblPorts->setItem(row, 2, new QTableWidgetItem("50"));
    m_ui->tblPorts->setCellWidget(row, 3, sourceLayerBox);
    m_ui->tblPorts->setCellWidget(row, 4, fromLayerBox);
    m_ui->tblPorts->setCellWidget(row, 5, toLayerBox);
    m_ui->tblPorts->setCellWidget(row, 6, directionBox);

    const bool namesMode = m_ui->cbSubLayerNames->isChecked();
    rebuildComboWithMapping(sourceLayerBox, m_gdsToSubName, m_subNameToGds, namesMode);
    rebuildComboWithMapping(fromLayerBox,   m_gdsToSubName, m_subNameToGds, namesMode);
    rebuildComboWithMapping(toLayerBox,     m_gdsToSubName, m_subNameToGds, namesMode);

    hookPortCombo(sourceLayerBox);
    hookPortCombo(fromLayerBox);
    hookPortCombo(toLayerBox);
    hookPortCombo(directionBox);

    setStateChanged();
    refreshLayoutPreview();
}

/*!*******************************************************************************************************************
 * \brief Removes the currently selected port from the table if any is selected.
 **********************************************************************************************************************/
void MainWindow::on_btnReomovePort_clicked()
{
    if (isElmerThermalKey(currentSimToolKey())) {
        removeSelectedThermalObjectRow();
        return;
    }

    int row = m_ui->tblPorts->currentRow();
    if (row >= 0) {
        const QTableWidgetItem *numItem = m_ui->tblPorts->item(row, 0);
        bool ok = false;
        const int number = numItem ? numItem->text().trimmed().toInt(&ok) : 0;
        m_ui->tblPorts->removeRow(row);
        if (ok)
            removeMarkupPorts({number});
        setStateChanged();
        refreshLayoutPreview();
    } else {
        error("No port selected to remove.", true);
    }
}

/*!*******************************************************************************************************************
 * \brief Removes all ports from the port table.
 **********************************************************************************************************************/
void MainWindow::on_btnRemovePorts_clicked()
{
    if (isElmerThermalKey(currentSimToolKey())) {
        removeAllThermalObjectRows();
        return;
    }

    QSet<int> numbers;
    for (int r = 0; r < m_ui->tblPorts->rowCount(); ++r) {
        bool ok = false;
        const int number = m_ui->tblPorts->item(r, 0) ? m_ui->tblPorts->item(r, 0)->text().trimmed().toInt(&ok) : 0;
        if (ok)
            numbers.insert(number);
    }
    m_ui->tblPorts->setRowCount(0);
    removeMarkupPorts(numbers);
    setStateChanged();
    refreshLayoutPreview();
}

/*!*******************************************************************************************************************
 * \brief Opens a file dialog to select a substrate XML file, updates view and settings.
 **********************************************************************************************************************/
void MainWindow::on_btnSubstrate_clicked()
{
    const QString defaultDir = stackupDialogStartDir();

    QString filePath = QFileDialog::getOpenFileName(
        this,
        tr("Select Substrate File"),
        defaultDir,
        tr("Substrate Definition (*.xml);;All Files (*)"));

    if (!filePath.isEmpty()) {
        m_ui->txtSubstrate->setText(filePath);
        setStateChanged();
        drawSubstrate(filePath);
        m_subLayers = readSubstrateLayers(m_ui->txtSubstrate->text());
        m_simSettings["SubstrateFile"] = m_ui->txtSubstrate->text();
        if (!m_modelXmlKey.isEmpty())
            m_simSettings[m_modelXmlKey] = m_ui->txtSubstrate->text();
        m_sysSettings["SubstrateDir"] = QFileInfo(filePath).absolutePath();
        syncGuiPathsToPythonEditor();
        refreshLayoutPreview();
    }

    if(QFileInfo().exists(m_ui->txtGdsFile->text())) {
        m_ui->cbSubLayerNames->setCheckState(Qt::Checked);
    }
}

/*!*******************************************************************************************************************
 * \brief Triggered when the substrate file path is manually edited. Updates line color and marks state as changed.
 * \param arg1 The new text of the substrate file path.
 **********************************************************************************************************************/
void MainWindow::on_txtSubstrate_textEdited(const QString &arg1)
{
    setLineEditPalette(m_ui->txtSubstrate, arg1);
    updateEditStackupButtonState();
    setStateChanged();
}

/*!*******************************************************************************************************************
 * \brief Triggered when the substrate file path changes. Updates substrate view and state.
 * \param arg1 The updated path to the substrate file.
 **********************************************************************************************************************/
void MainWindow::on_txtSubstrate_textChanged(const QString &arg1)
{
    setLineEditPalette(m_ui->txtSubstrate, arg1);
    updateEditStackupButtonState();

    const QFileInfo fi(arg1);
    if (fi.exists()) {
        m_simSettings["SubstrateFile"] = arg1;
        m_sysSettings["SubstrateDir"]  = fi.absolutePath();

        m_subLayers = readSubstrateLayers(arg1);
        refreshThermalTargetCombos();

        drawSubstrate(arg1);
    }

    setStateChanged();
    updateSubLayerNamesCheckboxState();
}


/*!*******************************************************************************************************************
 * \brief Marks the simulation state as changed, updates script title and reloads Python script if file exists.
 **********************************************************************************************************************/
void MainWindow::setStateChanged()
{
    QFileInfo fi(m_ui->txtRunPythonScript->text());
    QString name = fi.absoluteFilePath();
    if (name.isEmpty())
        name = "EMStudio*";
    else
        name = QString("EMStudio (%1*)").arg(name);

    setWindowTitle(name);
}

/*!*******************************************************************************************************************
 * \brief Marks the simulation state as saved, updates script title and reloads Python script if file exists.
 **********************************************************************************************************************/
void MainWindow::setStateSaved()
{
    QFileInfo fi(m_ui->txtRunPythonScript->text());
    QString name = fi.absoluteFilePath();
    if (name.isEmpty())
        name = "EMStudio";
    else
        name = QString("EMStudio (%1)").arg(name);

    if(QFileInfo().exists(m_ui->txtRunPythonScript->text())) {
        loadPythonScriptToEditor(m_ui->txtRunPythonScript->text());
    }

    setWindowTitle(name);
}

/*!*******************************************************************************************************************
 * \brief Checks whether the current simulation state is marked as changed (i.e., window title contains '*').
 * \return True if the state is changed (unsaved), false otherwise.
 **********************************************************************************************************************/
bool MainWindow::isStateChanged() const
{
    QString title = windowTitle();
    return title.contains('*');
}

/*!*******************************************************************************************************************
 * \brief Draws the substrate based on XML file definition and updates the substrate view widget.
 * \param filePath Path to the XML substrate definition file.
 **********************************************************************************************************************/
void MainWindow::drawSubstrate(const QString &filePath)
{
    if (filePath.isEmpty()) {
        error("Substrate file path is empty", false);
        return;
    }

    QFile file(filePath);
    if (!file.exists()) {
        error(QString("Substrate file not found: %1").arg(filePath), false);
        return;
    }

    Substrate substrate;
    if (!substrate.parseXmlFile(filePath)) {
        error(QString("Failed to parse substrate file: %1").arg(filePath), false);
        return;
    }

    QString err;
    substrate.resolve(currentStackupOverrides(), &err);

    if (m_ui->lblStackupDescription) {
        m_ui->lblStackupDescription->setText(substrate.description());
        m_ui->lblStackupDescription->setVisible(!substrate.description().isEmpty());
    }

    refreshStackupOverridesUi(substrate);

    const QString thinNote = openEmsThinDielectricWarning(substrate);
    if (!thinNote.isEmpty() && thinNote != m_thinDielectricNoted)
        info(thinNote, false);
    m_thinDielectricNoted = thinNote;

    if (m_ui->substrateView) {
        m_ui->substrateView->setSubstrate(substrate);
        m_ui->substrateView->update();
    } else {
        error("SubstrateView is not initialized", false);
    }

    rebuildLayerMapping();
    refreshLayoutPreview();
}

/*!*******************************************************************************************************************
 * \brief For an openEMS model: a warning when the stackup has a dielectric thinner than 0.1 µm. gds2palace stackups
 *        have one (the oxide between Metal5 and the MIM, 0.0243 µm in SG13G2); openEMS stackups model it as a
 *        0.1 µm layer of equivalent permittivity, because a thin layer forces a tiny FDTD time step.
 * \param substrate The resolved stackup.
 * \return The warning text, or an empty string (other tools, no thin dielectric).
 **********************************************************************************************************************/
QString MainWindow::openEmsThinDielectricWarning(const Substrate &substrate) const
{
    if (currentSimToolKey().toLower() != QLatin1String("openems"))
        return QString();

    const ThinDielectric thin = substrate.thinnestDielectric();
    if (thin.thicknessUm < 0.0 || thin.thicknessUm >= 0.1 - 1e-6)    // openEMS MIM_DK: 0.1 µm, as 0.0999999...
        return QString();

    const QString where = thin.above.isEmpty() ? thin.below
                                               : tr("between %1 and %2").arg(thin.below, thin.above);
    return tr("The stackup has a %1 µm dielectric (%2). This may be a Palace stackup: openEMS stackups model thin "
              "dielectrics thicker with an equivalent permittivity, because a thin layer forces a tiny FDTD time step.")
        .arg(QString::number(thin.thicknessUm, 'g', 4), where);
}

void MainWindow::on_btnEditStackup_clicked()
{
    const QString path = m_ui->txtSubstrate->text().trimmed();
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        error(tr("Set a valid substrate XML file first."), true);
        return;
    }

    storeStackupOverridesFromTable();

    Substrate substrate;
    if (!substrate.parseXmlFile(path)) {
        error(tr("Failed to parse substrate file:\n%1").arg(path), true);
        return;
    }

    if (m_stackupEditor) {
        m_stackupEditor->setFilePath(path);
        m_stackupEditor->setSubstrate(substrate);
        m_stackupEditor->raise();
        m_stackupEditor->activateWindow();
        return;
    }

    auto *editor = new StackupEditor(this);
    editor->setAttribute(Qt::WA_DeleteOnClose);
    editor->setFilePath(path);
    editor->setSubstrate(substrate);
    connect(editor, &StackupEditor::stackupSaved,
            this, &MainWindow::onStackupEditorSaved);
    connect(editor, &StackupEditor::clearStackHighlightRequested, this, [this]() {
        if (m_ui->substrateView)
            m_ui->substrateView->clearHighlight();
        if (m_ui->layoutView)
            m_ui->layoutView->clearHighlight();
    });
    if (m_ui->substrateView) {
        connect(m_ui->substrateView, &SubstrateView::highlightCleared,
                editor, &StackupEditor::clearTableSelection);
    }
    m_stackupEditor = editor;
    editor->show();
    editor->raise();
    editor->activateWindow();
}

void MainWindow::onStackupEditorSaved(const QString &path)
{
    if (path.isEmpty())
        return;
    m_ui->txtSubstrate->setText(path);
    m_simSettings[QStringLiteral("SubstrateFile")] = path;
    drawSubstrate(path);
    m_subLayers = readSubstrateLayers(path);
    refreshThermalTargetCombos();
    setStateChanged();
}

void MainWindow::onSubstrateLayerClicked(const QString &name, const QString &kind)
{
    if (m_stackupEditor)
        m_stackupEditor->selectStackItem(name, kind);
}

/*!*******************************************************************************************************************
 * \brief Handles a layer click from the Layout preview (same path as SubstrateView).
 *
 * Forwards to \c onSubstrateLayerClicked so an open StackupEditor selects the item.
 * Port picks also select the matching row in the Ports table (bidirectional with table→layout).
 *
 * \param name     Stack / layer name from the clicked polygon.
 * \param kind     Layer kind string (conductor, via, port, …).
 * \param gdsLayer GDS layer number from the layout item (-1 if unknown).
 **********************************************************************************************************************/
void MainWindow::onLayoutLayerClicked(const QString &name, const QString &kind, int gdsLayer)
{
    onSubstrateLayerClicked(name, kind);

    if (!m_ui || !m_ui->tblPorts)
        return;

    // A stackup layer on 201–299 (e.g. a ground sheet) has its own kind and is no port marker.
    const bool kindIsPort = kind.compare(QLatin1String("port"), Qt::CaseInsensitive) == 0;
    const bool markerRange = (kindIsPort || kind.isEmpty()) && gdsLayer >= 201 && gdsLayer <= 299;
    const bool looksPort = kindIsPort
            || name.startsWith(QLatin1Char('P'))
            || markerRange;
    if (!looksPort)
        return;

    // Elmer Thermal: select the Thermal table row of the marker's source layer.
    if (isElmerThermalKey(currentSimToolKey()) && m_tblThermalObjects) {
        for (int r = 0; r < m_tblThermalObjects->rowCount(); ++r) {
            const QTableWidgetItem *src = m_tblThermalObjects->item(r, 2);
            bool ok = false;
            if (src && src->text().trimmed().toInt(&ok) == gdsLayer && ok) {
                m_tblThermalObjects->selectRow(r);
                break;
            }
        }
        return;
    }

    int portNum = -1;
    if (name.startsWith(QLatin1Char('P'))) {
        bool ok = false;
        portNum = name.mid(1).toInt(&ok);
        if (!ok)
            portNum = -1;
    }

    m_blockPortSelectSync = true;
    int foundRow = -1;
    for (int r = 0; r < m_ui->tblPorts->rowCount(); ++r) {
        auto *numItem = m_ui->tblPorts->item(r, 0);
        auto *srcBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 3));
        if (portNum > 0 && numItem) {
            bool ok = false;
            if (numItem->text().trimmed().toInt(&ok) == portNum && ok) {
                foundRow = r;
                break;
            }
        }
        if (gdsLayer >= 0 && srcBox) {
            const QString src = srcBox->currentText().trimmed();
            bool okSrc = false;
            const int srcGds = src.toInt(&okSrc);
            if (okSrc && srcGds == gdsLayer) {
                foundRow = r;
                break;
            }
            if (!okSrc && m_subNameToGds.value(src, -1) == gdsLayer) {
                foundRow = r;
                break;
            }
        }
        if (srcBox && !name.isEmpty()
            && srcBox->currentText().trimmed().compare(name, Qt::CaseInsensitive) == 0) {
            foundRow = r;
            break;
        }
    }
    if (foundRow >= 0) {
        m_ui->tblPorts->setCurrentCell(foundRow, 0);
        m_ui->tblPorts->selectRow(foundRow);
        if (QTableWidgetItem *it = m_ui->tblPorts->item(foundRow, 0))
            m_ui->tblPorts->scrollToItem(it, QAbstractItemView::PositionAtCenter);
    }
    m_blockPortSelectSync = false;
}

void MainWindow::onPortsTableSelectionChanged()
{
    if (m_blockPortSelectSync || !m_ui || !m_ui->layoutView || !m_ui->tblPorts)
        return;
    const int row = m_ui->tblPorts->currentRow();
    if (row < 0)
        return;
    auto *it = m_ui->tblPorts->item(row, 0);
    if (!it)
        return;
    bool ok = false;
    const int num = it->text().trimmed().toInt(&ok);
    if (!ok || num <= 0)
        return;
    const QString pname = QStringLiteral("P%1").arg(num);
    m_ui->layoutView->setHighlightedLayer(pname);
    if (m_layoutLayerPanel)
        m_layoutLayerPanel->setHighlightedName(pname);
}

/*!*******************************************************************************************************************
 * \brief Holds the layout preview: refreshLayoutPreview() calls are deferred until the hold ends.
 *
 * Used while several inputs change in a row (model load: GDS, stackup, ports), so the preview and the Layers
 * panel are built once from the final state instead of showing each intermediate one.
 *
 * \param w Main window whose preview is held.
 **********************************************************************************************************************/
MainWindow::LayoutPreviewHold::LayoutPreviewHold(MainWindow *w)
    : m_w(w)
{
    ++m_w->m_layoutPreviewHold;
}

MainWindow::LayoutPreviewHold::~LayoutPreviewHold()
{
    release();
}

/*!*******************************************************************************************************************
 * \brief Ends the hold now; the last hold to end runs the refresh that was asked for meanwhile.
 **********************************************************************************************************************/
void MainWindow::LayoutPreviewHold::release()
{
    if (!m_w)
        return;
    MainWindow *w = m_w;
    m_w = nullptr;
    if (--w->m_layoutPreviewHold > 0 || !w->m_layoutPreviewPending)
        return;
    w->m_layoutPreviewPending = false;
    w->refreshLayoutPreview();
}

/*!*******************************************************************************************************************
 * \brief Rebuilds the Substrate-tab Layout preview from the current GDS and stackup.
 *
 * Flattens the selected top cell via GdsLayout::flattenTopCell, builds per-layer
 * colors/names from the substrate XML (and \c m_gdsToSubName fallback), then calls
 * LayoutView::setPolygons. Clears the view when GDS/top cell is missing or flatten fails.
 * While a LayoutPreviewHold is alive it only marks the refresh as pending.
 **********************************************************************************************************************/
void MainWindow::refreshLayoutPreview()
{
    if (!m_ui || !m_ui->layoutView)
        return;
    if (m_layoutPreviewHold > 0) {
        m_layoutPreviewPending = true;
        return;
    }
#ifdef EMSTUDIO_TESTING
    ++m_layoutPreviewRefreshCount;
#endif

    const QString layoutPath = m_ui->txtGdsFile->text().trimmed();
    const QString topCell = m_ui->cbxTopCell->currentText().trimmed();
    if (layoutPath.isEmpty() || !QFileInfo::exists(layoutPath) || topCell.isEmpty()) {
        m_ui->layoutView->clear();
        m_layoutPreviewKey.clear();
        m_fieldLastDumpPath.clear();
        m_flatPolysKey.clear();
        m_flatPolys.clear();
        if (m_layoutLayerPanel)
            m_layoutLayerPanel->clear();
        syncMarkupWithLayout();
        return;
    }

    QString flattenErr;
    const QString gdsPath = resolveLayoutGdsPath(layoutPath, &flattenErr);
    if (gdsPath.isEmpty()) {
        m_ui->layoutView->clear();
        m_layoutPreviewKey.clear();
        m_flatPolysKey.clear();
        m_flatPolys.clear();
        if (m_layoutLayerPanel)
            m_layoutLayerPanel->clear();
        error(flattenErr);
        return;
    }

    QApplication::setOverrideCursor(Qt::WaitCursor);
    // Keep the message pump alive so Windows does not mark us "Not Responding"
    // during flatten / Iso3D of via-dense layouts.
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);

    // Flatten only when the file or the cell changed (Save, port and setting edits rebuild the preview).
    const QString flatKey = gdsFileKey(layoutPath) + QLatin1Char('\n') + topCell;
    if (flatKey != m_flatPolysKey) {
        m_flatPolysKey.clear();
        QString err;
        if (!GdsLayout::flattenTopCell(gdsPath, topCell, &m_flatPolys, &err)) {
            m_flatPolys.clear();
            QApplication::restoreOverrideCursor();
            m_ui->layoutView->clear();
            m_layoutPreviewKey.clear();
            m_fieldLastDumpPath.clear();
            if (m_layoutLayerPanel)
                m_layoutLayerPanel->clear();
            if (!err.isEmpty())
                info(err);
            return;
        }
        m_flatPolysKey = flatKey;
        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }

    // The workflows read only the datatypes in read_gds(purposelist=...); hide the others.
    const QSet<int> purposes = currentGdsPurposes();
    m_layoutPreviewPurposes = currentGdsPurposesKey();
    const auto readByWorkflow = [&purposes](const GdsFlatPolygon &p) { return purposes.contains(p.datatype); };
    QVector<GdsFlatPolygon> polys;
    if (std::all_of(m_flatPolys.cbegin(), m_flatPolys.cend(), readByWorkflow)) {
        polys = m_flatPolys;   // shared, no copy
    } else {
        for (const GdsFlatPolygon &p : qAsConst(m_flatPolys))
            if (readByWorkflow(p))
                polys.append(p);
    }

    // Model open starts in Top2D (fast); Ctrl+S / Preview refresh must keep Iso3D if the user is there.
    if (m_layoutPreviewLoad2d) {
        m_layoutPreviewLoad2d = false;
        if (m_ui->layoutView->isView3d())
            m_ui->layoutView->setViewMode(LayoutView::ViewMode::Top2D);
    }

    // Keep stack metals + any unmapped layers (ports 201/202, etc.).
    // (No filter: LayoutView styles known layers; unmapped get a port color.)

    QHash<int, LayoutView::LayerStyle> styles;

    const QString subXml = m_ui->txtSubstrate->text().trimmed();
    Substrate substrate;
    if (!subXml.isEmpty() && QFileInfo::exists(subXml) && substrate.parseXmlFile(subXml)) {
        QString resolveErr;
        substrate.resolve(currentStackupOverrides(), &resolveErr);

        QHash<QString, QColor> matColor;
        for (const Material &m : substrate.materials())
            matColor.insert(m.name(), m.color());

        for (const Layer &L : substrate.layers()) {
            const int gds = L.layerNumber();
            if (gds < 0)
                continue;
            LayoutView::LayerStyle st;
            st.name = L.name();
            st.kind = L.type().isEmpty() ? QStringLiteral("conductor") : L.type();
            st.color = matColor.value(L.material(), QColor(120, 120, 140));
            // Draw lower metals first using zmin
            st.order = int(L.zmin() * 1000.0);
            st.zminUm = L.zmin();
            st.zmaxUm = L.zmax();
            st.hasZ = true;
            styles.insert(gds, st);
        }
    } else {
        for (auto it = m_gdsToSubName.cbegin(); it != m_gdsToSubName.cend(); ++it) {
            LayoutView::LayerStyle st;
            st.name = it.value();
            st.kind = QStringLiteral("conductor");
            st.color = QColor(100, 140, 200);
            st.order = it.key();
            styles.insert(it.key(), st);
        }
    }

    QHash<int, LayoutView::PortInfo> ports;
    if (m_ui->tblPorts) {
        auto layerZ = [&](const QString &nameOrGds, double *zmin, double *zmax) -> bool {
            const QString n = nameOrGds.trimmed();
            if (n.isEmpty())
                return false;

            // Ports table may store GDS number ("67") or stack name ("Metal5").
            bool okNum = false;
            const int gdsNum = n.toInt(&okNum);
            if (okNum && styles.contains(gdsNum) && styles.value(gdsNum).hasZ) {
                *zmin = styles.value(gdsNum).zminUm;
                *zmax = styles.value(gdsNum).zmaxUm;
                return true;
            }
            if (okNum) {
                const QString mapped = m_gdsToSubName.value(gdsNum);
                if (!mapped.isEmpty()) {
                    for (auto it = styles.cbegin(); it != styles.cend(); ++it) {
                        if (it.value().name.compare(mapped, Qt::CaseInsensitive) != 0)
                            continue;
                        if (!it.value().hasZ)
                            return false;
                        *zmin = it.value().zminUm;
                        *zmax = it.value().zmaxUm;
                        return true;
                    }
                }
            }

            for (auto it = styles.cbegin(); it != styles.cend(); ++it) {
                if (it.value().name.compare(n, Qt::CaseInsensitive) != 0)
                    continue;
                if (!it.value().hasZ)
                    return false;
                *zmin = it.value().zminUm;
                *zmax = it.value().zmaxUm;
                return true;
            }

            const int byName = m_subNameToGds.value(n, -1);
            if (byName >= 0 && styles.contains(byName) && styles.value(byName).hasZ) {
                *zmin = styles.value(byName).zminUm;
                *zmax = styles.value(byName).zmaxUm;
                return true;
            }
            return false;
        };

        // Elmer Thermal: the markers are heat sources / constant temperatures from the Thermal
        // table, drawn on the target layer as gds2palace builds them (Ports table not used).
        const bool thermal = isElmerThermalKey(currentSimToolKey()) && m_tblThermalObjects;
        for (int r = 0; thermal && r < m_tblThermalObjects->rowCount(); ++r) {
            auto *typeBox = qobject_cast<QComboBox *>(m_tblThermalObjects->cellWidget(r, 0));
            const QTableWidgetItem *valueItem = m_tblThermalObjects->item(r, 1);
            const QTableWidgetItem *srcItem = m_tblThermalObjects->item(r, 2);
            auto *tgtBox = qobject_cast<QComboBox *>(m_tblThermalObjects->cellWidget(r, 3));
            bool ok = false;
            const int gds = srcItem ? srcItem->text().trimmed().toInt(&ok) : -1;
            if (!ok || gds < 0 || ports.contains(gds))
                continue;  // gds2palace uses the first object of a source layer

            LayoutView::PortInfo pi;
            const bool heat = !typeBox || typeBox->currentText() != QLatin1String("consttemp");
            pi.thermalKind = heat ? QStringLiteral("heatsource") : QStringLiteral("consttemp");
            const QString value = valueItem ? valueItem->text().trimmed() : QString();
            pi.toLayer = thermalTargetOf(tgtBox);
            double t0 = 0, t1 = 0;
            if (!pi.toLayer.isEmpty() && layerZ(pi.toLayer, &t0, &t1)) {
                pi.toZminUm = std::min(t0, t1);
                pi.toZmaxUm = std::max(t0, t1);
                pi.zToUm = 0.5 * (t0 + t1);
                pi.hasToZ = true;
                pi.hasToRange = true;
            }
            ports.insert(gds, pi);

            LayoutView::LayerStyle tst;
            tst.name = heat ? tr("Heat %1 W").arg(value) : tr("T %1 K").arg(value);
            tst.kind = QStringLiteral("port");
            tst.color = heat ? QColor(230, 60, 30) : QColor(30, 110, 230);
            tst.order = 10000 + gds;
            styles.insert(gds, tst);
        }

        for (int r = 0; !thermal && r < m_ui->tblPorts->rowCount(); ++r) {
            auto *srcBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 3));
            auto *fromBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 4));
            auto *toBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 5));
            auto *dirBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 6));
            if (!srcBox || !dirBox)
                continue;
            const QString src = srcBox->currentText().trimmed();
            if (src.isEmpty())
                continue;
            bool ok = false;
            int gds = src.toInt(&ok);
            if (!ok)
                gds = m_subNameToGds.value(src, -1);
            if (gds < 0)
                continue;

            LayoutView::PortInfo pi;
            pi.direction = dirBox->currentText().trimmed().toLower();
            if (fromBox)
                pi.fromLayer = fromBox->currentText().trimmed();
            if (toBox)
                pi.toLayer = toBox->currentText().trimmed();

            // Z from XML: tail on From top face, tip at To mid (P1→TM1, P2→M5).
            double f0 = 0, f1 = 0, t0 = 0, t1 = 0;
            if (!pi.fromLayer.isEmpty() && layerZ(pi.fromLayer, &f0, &f1)) {
                pi.zFromUm = std::max(f0, f1); // top of Metal1
                pi.hasFromZ = true;
                pi.fromZminUm = std::min(f0, f1);
                pi.fromZmaxUm = std::max(f0, f1);
                pi.hasFromRange = true;
            }
            if (!pi.toLayer.isEmpty() && layerZ(pi.toLayer, &t0, &t1)) {
                pi.zToUm = 0.5 * (t0 + t1); // mid of destination metal
                pi.hasToZ = true;
                pi.toZminUm = std::min(t0, t1);
                pi.toZmaxUm = std::max(t0, t1);
                pi.hasToRange = true;
            }
            ports.insert(gds, pi);

            // Layout labels / highlight sync use P{n} from the Ports table number,
            // not GDS-200 (source may be any marker layer).
            if (auto *numItem = m_ui->tblPorts->item(r, 0)) {
                bool okPort = false;
                const int portNum = numItem->text().trimmed().toInt(&okPort);
                if (okPort && portNum >= 1 && portNum <= 99) {
                    LayoutView::LayerStyle pst;
                    pst.name = QStringLiteral("P%1").arg(portNum);
                    pst.kind = QStringLiteral("port");
                    pst.color = QColor(220, 40, 180);
                    pst.order = 10000 + gds;
                    styles.insert(gds, pst);
                }
            }
        }
    }

    // Ports drawn in the markup have no shapes in the GDS yet: show them on their source layer (2D and 3D)
    // as the EM layout will have them.
    if (!m_markup.ports.isEmpty() && m_ui->tblPorts && !isElmerThermalKey(currentSimToolKey())) {
        QSet<int> drawnLayers;
        for (const GdsFlatPolygon &p : qAsConst(polys))
            drawnLayers.insert(p.layer);
        for (int r = 0; r < m_ui->tblPorts->rowCount(); ++r) {
            bool ok = false;
            const int number = m_ui->tblPorts->item(r, 0) ? m_ui->tblPorts->item(r, 0)->text().trimmed().toInt(&ok) : 0;
            const EmMarkupPort *mp = ok ? m_markup.port(number) : nullptr;
            const auto *srcBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 3));
            if (!mp || !srcBox)
                continue;
            const QString src = srcBox->currentText().trimmed();
            int gds = src.toInt(&ok);
            if (!ok)
                gds = m_subNameToGds.value(src, -1);
            if (gds < 0 || drawnLayers.contains(gds))
                continue;
            for (const QPolygonF &shape : mp->shapesUm) {
                GdsFlatPolygon p;
                p.layer = gds;
                p.pointsUm = shape.size() == 2 ? QPolygonF({shape.at(0), shape.at(1), shape.at(1), shape.at(0)}) : shape;
                polys.append(p);
            }
        }
    }

    // Sidecar markup (with EM region) is needed before Preview clipping; syncMarkupWithLayout
    // normally runs after setPolygons and was too late for the first build after reopen.
    // Peek only — leave m_markupPath alone so syncMarkupWithLayout still runs its load/ports path.
    {
        const QString sidecar = EmMarkup::sidecarPath(currentPythonScriptPath());
        if (sidecar != m_markupPath) {
            if (!sidecar.isEmpty() && QFileInfo::exists(sidecar)) {
                EmMarkup loaded;
                QString err;
                if (EmMarkup::load(sidecar, &loaded, &err))
                    m_markup = loaded;
            } else {
                // Do not clip this layout with the previous model's EM region.
                m_markup = EmMarkup();
            }
        }
    }
    restoreMarkupPreviewFromSettings();

    // Markup → Preview: show only the EM region (SetupEM / Volker export view).
    if (m_markupPanel && m_markupPanel->regionPreviewOn()
        && m_markup.hasRegion && m_markup.regionUm.width() > 0.0 && m_markup.regionUm.height() > 0.0) {
        const QRectF region = m_markup.regionUm.normalized();
        QMap<QPair<int, int>, QVector<QPolygonF>> byKey;
        for (const GdsFlatPolygon &p : qAsConst(polys))
            byKey[qMakePair(p.layer, p.datatype)] << p.pointsUm;
        QVector<GdsFlatPolygon> clipped;
        clipped.reserve(polys.size());
        for (auto it = byKey.cbegin(); it != byKey.cend(); ++it) {
            // merge=false: keep shapes separate for a faithful layout preview.
            for (const QPolygonF &poly : EmExport::clipAndMerge(it.value(), region, false)) {
                GdsFlatPolygon gp;
                gp.layer = it.key().first;
                gp.datatype = it.key().second;
                gp.pointsUm = poly;
                clipped.append(gp);
            }
        }
        polys = clipped;
    }

    m_ui->layoutView->setViaMergeSize(currentViaMergeSize());
    m_ui->layoutView->setPolygons(polys, styles, ports);

    // New GDS / top cell / stackup → drop the previous Field heatmap so it cannot
    // ghost over the new layout or stretch sceneRect into a cropped strip.
    const QString previewKey = gdsPath + QLatin1Char('\n') + topCell + QLatin1Char('\n') + subXml;
    const bool modelGeomChanged = (previewKey != m_layoutPreviewKey);
    m_layoutPreviewKey = previewKey;
    if (modelGeomChanged) {
        m_ui->layoutView->clearFieldOverlay();
        m_fieldLastDumpPath.clear();
        m_fieldPreferAutoZ = true;
        if (m_ui->layoutView->isFieldMode()) {
            refreshFieldChoices();
            scheduleFieldOverlayRefresh(true);
        }
    } else if (m_ui->layoutView->isFieldMode()
               && !m_ui->layoutView->fieldOverlay().valid()) {
        scheduleFieldOverlayRefresh();
    }

    if (m_layoutLayerPanel) {
        QSet<int> usedGds;
        for (const GdsFlatPolygon &p : polys)
            usedGds.insert(p.layer);

        QVector<LayoutLayerPanel::Entry> entries;
        QSet<int> listed;

        // Port / thermal marker layers whose stackup layers are known (else: guessed position).
        QSet<int> mappedMarkers;
        for (auto it = ports.constBegin(); it != ports.constEnd(); ++it) {
            const LayoutView::PortInfo &pi = it.value();
            const bool via = pi.direction.contains(QLatin1Char('z'), Qt::CaseInsensitive);
            if (via ? (pi.hasFromRange && pi.hasToRange) : pi.hasToRange)
                mappedMarkers.insert(it.key());
        }

        auto addEntry = [&](int gds, const LayoutView::LayerStyle &st, bool used) {
            if (listed.contains(gds))
                return;
            listed.insert(gds);
            LayoutLayerPanel::Entry e;
            e.gdsLayer = gds;
            e.name = st.name;
            e.kind = st.kind;
            e.color = st.color;
            e.used = used;
            e.visible = m_ui->layoutView->isLayerVisible(gds);
            e.opacity = m_ui->layoutView->layerOpacity(gds);
            e.unmapped = used && st.kind == QLatin1String("port") && !mappedMarkers.contains(gds);
            entries.append(e);
        };

        // Stack layers from top to bottom (mid-Z, then top Z), layers without Z after them, port and
        // thermal markers last in draw order; name breaks ties.
        auto isMarker = [&](int gds) {
            return styles.value(gds).kind == QLatin1String("port")
                    || m_ui->layoutView->isPortLayerNumber(gds);
        };
        QList<int> keys = styles.keys();
        std::sort(keys.begin(), keys.end(), [&](int a, int b) {
            const auto &sa = styles.value(a);
            const auto &sb = styles.value(b);
            const int ga = isMarker(a) ? 2 : (sa.hasZ ? 0 : 1);
            const int gb = isMarker(b) ? 2 : (sb.hasZ ? 0 : 1);
            if (ga != gb)
                return ga < gb;
            if (ga == 0) {
                const double ma = 0.5 * (sa.zminUm + sa.zmaxUm);
                const double mb = 0.5 * (sb.zminUm + sb.zmaxUm);
                if (ma != mb)
                    return ma > mb;
                if (sa.zmaxUm != sb.zmaxUm)
                    return sa.zmaxUm > sb.zmaxUm;
            } else if (sa.order != sb.order) {
                return sa.order < sb.order;
            }
            return sa.name < sb.name;
        });
        for (int gds : keys)
            addEntry(gds, styles.value(gds), usedGds.contains(gds));

        for (int gds : usedGds) {
            if (listed.contains(gds))
                continue;
            LayoutView::LayerStyle st;
            // No Ports row uses this marker layer: its port number is unknown.
            st.name = QStringLiteral("L%1").arg(gds);
            st.kind = QStringLiteral("port");
            st.color = QColor(220, 40, 180);
            st.order = 10000 + gds;
            addEntry(gds, st, true);
        }

        m_layoutLayerPanel->setLayers(entries);
        LayoutView *view = m_ui->layoutView;
        m_layoutLayerPanel->refreshOpacities([view](int gds) { return view->layerOpacity(gds); },
                                             view->layoutOpacity());
    }

    m_markupStackLayers.clear();
    m_markupMetalGds.clear();
    QList<QPair<int, LayoutView::LayerStyle>> metalStyles;
    for (auto it = styles.cbegin(); it != styles.cend(); ++it) {
        const LayoutView::LayerStyle &st = it.value();
        if (st.hasZ)
            m_markupStackLayers.insert(it.key());
        if (st.hasZ && st.kind.compare(QLatin1String("conductor"), Qt::CaseInsensitive) == 0 && !st.name.isEmpty())
            metalStyles << qMakePair(it.key(), st);
    }
    std::sort(metalStyles.begin(), metalStyles.end(),
              [](const QPair<int, LayoutView::LayerStyle> &a, const QPair<int, LayoutView::LayerStyle> &b) {
                  return a.second.order < b.second.order;
              });
    QStringList metals;
    for (const auto &ms : qAsConst(metalStyles)) {
        if (!metals.contains(ms.second.name))
            metals << ms.second.name;
        m_markupMetalGds.insert(ms.second.name, ms.first);
    }
    m_markupMetals = metals;
    syncMarkupWithLayout(metals);

    QApplication::restoreOverrideCursor();
}

void MainWindow::setupLayoutLayerPanel()
{
    if (!m_ui || !m_ui->layoutView || !m_ui->verticalLayoutLayoutPane || !m_ui->wdgLayoutPane)
        return;
    if (m_layoutLayerPanel)
        return;

    auto *split = new QSplitter(Qt::Horizontal, m_ui->wdgLayoutPane);
    split->setObjectName(QStringLiteral("splitterLayoutLayers"));
    split->setChildrenCollapsible(false);

    // Pull Layout title + view out of the pane layout; rebuild as two titled columns
    // so "Layout" and "Layers" sit on one baseline (like Stack | Layout).
    if (m_ui->lblLayoutTitle)
        m_ui->verticalLayoutLayoutPane->removeWidget(m_ui->lblLayoutTitle);
    m_ui->verticalLayoutLayoutPane->removeWidget(m_ui->layoutView);

    auto *left = new QWidget(split);
    auto *leftLay = new QVBoxLayout(left);
    leftLay->setContentsMargins(0, 0, 0, 0);
    leftLay->setSpacing(2);
    if (m_ui->lblLayoutTitle) {
        m_ui->lblLayoutTitle->setParent(left);
        leftLay->addWidget(m_ui->lblLayoutTitle);
    }
    m_ui->layoutView->setParent(left);
    leftLay->addWidget(m_ui->layoutView, 1);

    m_layoutSideTabs = new QTabWidget(split);
    m_layoutSideTabs->setObjectName(QStringLiteral("tabLayoutSide"));
    m_layoutSideTabs->setDocumentMode(true);

    m_layoutLayerPanel = new LayoutLayerPanel(m_layoutSideTabs);
    m_layoutLayerPanel->setTitleVisible(false);
    m_layoutSideTabs->addTab(m_layoutLayerPanel, tr("Layers"));

    m_markupPanel = new EmMarkupPanel(m_layoutSideTabs);
    m_markupPanel->setObjectName(QStringLiteral("markupPanel"));
    m_layoutSideTabs->addTab(m_markupPanel, tr("Markup"));
    m_layoutSideTabs->setTabToolTip(1, tr("EM region and ports of the layout, kept beside the model "
                                          "(<model>.markup.json), not in the GDS."));
    applyMarkup(m_markup, false, tr("No markup yet."));

    connect(m_markupPanel, &EmMarkupPanel::markupEdited, this, [this](const EmMarkup &markup) {
        const QString layoutFile = m_markup.layoutFile;
        const QString cell = m_markup.cell;
        const EmMarkup before = m_markup;
        m_markup = markup;
        const QString current = m_ui->txtGdsFile->text().trimmed();
        const bool showingExport = !current.isEmpty()
                && QFileInfo(current).absoluteFilePath() == QFileInfo(markupExportPath()).absoluteFilePath();
        // The markup belongs to the source layout, not to the exported one the model may show.
        m_markup.layoutFile = showingExport ? layoutFile : current;
        m_markup.cell = showingExport ? cell : m_ui->cbxTopCell->currentText().trimmed();
        m_markupDirty = true;
        if (m_ui->layoutView)
            m_ui->layoutView->setMarkup(m_markup);
        m_markupPanel->setStatus(tr("Unsaved changes (Ctrl+S saves them with the model)."));
        pushMarkupPortsToTable(before);
        setStateChanged();
    });
    auto *exportEm = new QAction(tr("Export EM Layout…"), this);
    exportEm->setObjectName(QStringLiteral("actionExportEmLayout"));
    exportEm->setToolTip(tr("Write the EM layout of the markup (stackup layers clipped to the region and merged, "
                            "ports on 201..) with its .simcfg and _portmap.json to a file of your choice. "
                            "Run does this by itself."));
    m_ui->menuFile->insertAction(m_ui->actionConvertToSettings, exportEm);
    connect(exportEm, &QAction::triggered, this, &MainWindow::exportEmLayoutAs);
    connect(m_markupPanel, &EmMarkupPanel::drawToolRequested, this, [this](int tool) {
        if (m_ui->layoutView)
            m_ui->layoutView->setMarkupTool(tool == 1 ? LayoutView::MarkupTool::Region
                                            : tool == 2 ? LayoutView::MarkupTool::Port
                                                        : LayoutView::MarkupTool::None);
    });
    connect(m_ui->layoutView, &LayoutView::markupToolChanged, this, [this](LayoutView::MarkupTool tool) {
        if (m_markupPanel)
            m_markupPanel->setDrawTool(tool == LayoutView::MarkupTool::Region ? 1
                                       : tool == LayoutView::MarkupTool::Port ? 2 : 0);
    });
    connect(m_ui->layoutView, &LayoutView::markupRectDrawn, this,
            [this](LayoutView::MarkupTool tool, const QRectF &rectUm) {
        if (!m_markupPanel)
            return;
        if (m_layoutSideTabs)
            m_layoutSideTabs->setCurrentWidget(m_markupPanel);
        if (tool == LayoutView::MarkupTool::Region) {
            if (rectUm.width() <= 0.0 || rectUm.height() <= 0.0) {
                info(tr("The EM region needs an area: drag a rectangle."));
                return;
            }
            m_markupPanel->setRegion(rectUm);
        } else if (tool == LayoutView::MarkupTool::Port) {
            const EmMarkupPort port = markupPortFromRect(rectUm);
            m_markupPanel->addPort(port);
            info(tr("Markup: added %1").arg(port.summary()));
        }
    });
    connect(m_markupPanel, &EmMarkupPanel::rulerRequested, m_ui->layoutView, &LayoutView::setMeasureArmed);
    connect(m_ui->layoutView, &LayoutView::measureArmedChanged, m_markupPanel, &EmMarkupPanel::setRulerArmed);
    connect(m_ui->layoutView, &LayoutView::markupPortSelected, m_markupPanel, &EmMarkupPanel::selectPort);
    connect(m_markupPanel, &EmMarkupPanel::portSelected, m_ui->layoutView, &LayoutView::setSelectedMarkupPort);
    connect(m_ui->layoutView, &LayoutView::markupPortRemoveRequested, m_markupPanel, &EmMarkupPanel::removePort);
    connect(m_ui->layoutView, &LayoutView::markupPortReshaped, this, [this](int number, const QRectF &rectUm) {
        if (!m_markupPanel)
            return;
        const QPolygonF shape = rectUm.width() <= 0.0 || rectUm.height() <= 0.0
                ? QPolygonF(QVector<QPointF>{rectUm.topLeft(), rectUm.bottomRight()})
                : QPolygonF(rectUm);
        m_markupPanel->setPortShapes(number, {shape});
        refreshLayoutPreview();
        info(tr("Markup: P%1 is now %2 × %3 µm at (%4, %5)")
                 .arg(number).arg(rectUm.width(), 0, 'f', 3).arg(rectUm.height(), 0, 'f', 3)
                 .arg(rectUm.left(), 0, 'f', 3).arg(rectUm.top(), 0, 'f', 3));
    });
    connect(m_markupPanel, &EmMarkupPanel::importRequested, this, [this]() {
        QStringList warnings;
        EmMarkup imported = EmMarkup::fromLayout(m_flatPolys, &warnings);
        imported.layoutFile = m_ui->txtGdsFile->text().trimmed();
        imported.cell = m_ui->cbxTopCell->currentText().trimmed();
        for (const QString &w : qAsConst(warnings))
            info(tr("Markup import: %1").arg(w));
        const EmMarkup before = m_markup;
        applyMarkup(imported, true, tr("Imported from the layout (%n port(s)); not saved yet.", nullptr,
                                       imported.ports.size()));
        pushMarkupPortsToTable(before);
    });
    connect(m_markupPanel, &EmMarkupPanel::regionPreviewRequested, this, [this](bool on) {
        if (on && (!m_markup.hasRegion || m_markup.regionUm.width() <= 0.0
                   || m_markup.regionUm.height() <= 0.0)) {
            info(tr("Set an EM region first (Draw region or Fit to layout)."));
            m_markupPanel->setRegionPreviewOn(false);
            return;
        }
        m_regionPreviewWanted = on;
        {
            QSettings settings = emstudioSettings();
            settings.beginGroup(QStringLiteral("LayoutPreview"));
            settings.setValue(QStringLiteral("regionPreview"), on);
            settings.endGroup();
        }
        refreshLayoutPreview();
        if (on) {
            info(tr("Layout preview: EM region only (%1 \u00d7 %2 \u00b5m). Uncheck Preview for the full cell.")
                     .arg(m_markup.regionUm.width(), 0, 'f', 3)
                     .arg(m_markup.regionUm.height(), 0, 'f', 3));
        }
    });
    restoreMarkupPreviewFromSettings();

    split->addWidget(left);
    split->addWidget(m_layoutSideTabs);
    split->setStretchFactor(0, 5);
    split->setStretchFactor(1, 1);
    split->setSizes({700, 200});
    m_ui->verticalLayoutLayoutPane->addWidget(split, /*stretch*/ 1);
    m_layoutPaneSplit = split;

    connect(m_layoutLayerPanel, &LayoutLayerPanel::visibilityChanged,
            this, [this](int gds, bool vis) {
                if (m_ui->layoutView)
                    m_ui->layoutView->setLayerVisible(gds, vis);
            });
    connect(m_layoutLayerPanel, &LayoutLayerPanel::layersVisibilityChanged,
            this, [this](const QVector<int> &layers, bool vis) {
                if (m_ui->layoutView)
                    m_ui->layoutView->setLayersVisible(layers, vis);
            });
    connect(m_layoutLayerPanel, &LayoutLayerPanel::opacityChanged,
            this, [this](int gds, qreal op) {
                if (m_ui->layoutView)
                    m_ui->layoutView->setLayerOpacity(gds, op);
            });
    // Iso3D rebuilds are costly: apply the opacity when the slider is released.
    if (m_ui->layoutView) {
        m_layoutLayerPanel->setDeferOpacityUpdates(m_ui->layoutView->isView3d());
        connect(m_ui->layoutView, &LayoutView::viewModeChanged,
                m_layoutLayerPanel, &LayoutLayerPanel::setDeferOpacityUpdates);
    }
    connect(m_layoutLayerPanel, &LayoutLayerPanel::allOpacityChanged,
            this, [this](qreal op) {
                if (m_ui->layoutView)
                    m_ui->layoutView->setLayoutOpacity(op);
            });
    // "All layers" selected in the panel: drop the layer highlight everywhere
    // (LayoutView::highlightCleared also clears the substrate view).
    connect(m_layoutLayerPanel, &LayoutLayerPanel::layerDeactivated,
            this, [this]() {
                if (m_ui->layoutView)
                    m_ui->layoutView->clearHighlight();
            });
    connect(m_layoutLayerPanel, &LayoutLayerPanel::layerActivated,
            this, [this](const QString &name, const QString &kind) {
                if (m_ui->layoutView)
                    m_ui->layoutView->setHighlightedLayer(name);
                if (m_ui->substrateView)
                    m_ui->substrateView->setHighlightedLayer(name);
                // Same path as a click in the layout view (incl. Ports-table sync).
                int gds = -1;
                if (m_layoutLayerPanel) {
                    // Prefer numeric GDS encoded in L{n} / panel entries via sub-map.
                    if (name.startsWith(QLatin1Char('L'))) {
                        bool ok = false;
                        gds = name.mid(1).toInt(&ok);
                        if (!ok)
                            gds = -1;
                    } else if (name.startsWith(QLatin1Char('P'))) {
                        bool ok = false;
                        const int n = name.mid(1).toInt(&ok);
                        if (ok && n >= 1 && n <= 99)
                            gds = 200 + n;
                    } else {
                        gds = m_subNameToGds.value(name, -1);
                    }
                }
                onLayoutLayerClicked(name, kind, gds);
            });
    connect(m_layoutLayerPanel, &LayoutLayerPanel::showCoordinatesToggled,
            this, [this](bool on) {
                if (m_ui->layoutView)
                    m_ui->layoutView->setShowCoordinates(on);
                QSettings settings = emstudioSettings();
                settings.beginGroup(QStringLiteral("LayoutPreview"));
                settings.setValue(QStringLiteral("showCoordinates"), on);
                settings.endGroup();
            });
    connect(m_layoutLayerPanel, &LayoutLayerPanel::usedLayersOnlyToggled,
            this, [](bool on) {
                QSettings settings = emstudioSettings();
                settings.beginGroup(QStringLiteral("LayoutPreview"));
                settings.setValue(QStringLiteral("usedLayersOnly"), on);
                settings.endGroup();
            });
    connect(m_layoutLayerPanel, &LayoutLayerPanel::emLayersOnlyToggled,
            this, [](bool on) {
                QSettings settings = emstudioSettings();
                settings.beginGroup(QStringLiteral("LayoutPreview"));
                settings.setValue(QStringLiteral("emLayersOnly"), on);
                settings.endGroup();
            });
    if (m_ui->layoutView)
        m_ui->layoutView->setShowCoordinates(m_layoutLayerPanel->showCoordinates());
}

void MainWindow::applyMarkup(const EmMarkup &markup, bool dirty, const QString &status)
{
    m_markup = markup;
    m_markupDirty = dirty;
    if (m_ui && m_ui->layoutView)
        m_ui->layoutView->setMarkup(m_markup);
    if (m_markupPanel) {
        m_markupPanel->setMarkup(m_markup);
        m_markupPanel->setStatus(status);
        if (m_ui && m_ui->layoutView)
            m_markupPanel->selectPort(m_ui->layoutView->selectedMarkupPort());
    }
    restoreMarkupPreviewFromSettings();
}

void MainWindow::restoreMarkupPreviewFromSettings()
{
    if (!m_markupPanel)
        return;
    // Only light the Preview button when the EM region exists. Do not clear m_regionPreviewWanted
    // (or the button preference) while markup is still loading — that used to make Save/exit
    // persist regionPreview=false and lose Preview across reopen.
    const bool canPreview = m_markup.hasRegion && m_markup.regionUm.width() > 0.0
            && m_markup.regionUm.height() > 0.0;
    const bool on = m_regionPreviewWanted && canPreview;
    if (m_markupPanel->regionPreviewOn() != on)
        m_markupPanel->setRegionPreviewOn(on);
}

void MainWindow::syncMarkupWithLayout(const QStringList &metals)
{
    if (!m_markupPanel)
        return;
    if (!metals.isEmpty())
        m_markupPanel->setMetals(metals);
    if (m_ui->layoutView)
        m_markupPanel->setLayoutBounds(m_ui->layoutView->layoutContentBoundsUm());

    const QString layoutFile = m_ui->txtGdsFile->text().trimmed();
    const QString cell = m_ui->cbxTopCell->currentText().trimmed();
    const QString path = EmMarkup::sidecarPath(currentPythonScriptPath());
    const bool sidecarExists = !path.isEmpty() && QFileInfo::exists(path);
    if (path != m_markupPath) {
        m_markupPath = path;
        m_markupLayoutKey.clear();
        if (sidecarExists) {
            EmMarkup loaded;
            QString err;
            if (EmMarkup::load(path, &loaded, &err)) {
                const EmMarkup before = m_markup;
                applyMarkup(loaded, false, tr("Loaded from %1.").arg(QFileInfo(path).fileName()));
                // Sidecar owns port settings; pushing into the Ports table. Do not pull the table
                // back over the load (that revived stale Z0/layers from a previous model state).
                pushMarkupPortsToTable(before);
            } else {
                error(err);
                applyMarkup(EmMarkup(), false, err);
            }
        } else if (!m_markup.isEmpty() && m_markup.layoutFile == layoutFile && m_markup.cell == cell) {
            // Same layout under a new model name (Save As): the markup goes along.
            applyMarkup(m_markup, true, tr("Not saved beside this model yet."));
            pushMarkupPortsToTable(EmMarkup());
        } else {
            applyMarkup(EmMarkup(), false, tr("No markup yet."));
        }
    }

    // klayout_em_export markup in the layout: scanned once per flattened layout.
    if (m_flatPolysKey == m_markupLayoutKey) {
        adoptPortsTableIntoMarkup();
        // Model load / UI rebuild can leave the Ports table empty while markup already has ports.
        if (m_ui && m_ui->tblPorts && m_ui->tblPorts->rowCount() == 0 && !m_markup.ports.isEmpty())
            pushMarkupPortsToTable(EmMarkup());
        return;
    }
    m_markupLayoutKey = m_flatPolysKey;
    const bool layoutHasMarkup = EmMarkup::layoutHasMarkup(m_flatPolys);
    m_markupPanel->setLayoutHasMarkup(layoutHasMarkup);
    if (layoutHasMarkup && m_markup.isEmpty() && !m_markupDirty && !sidecarExists) {
        QStringList warnings;
        EmMarkup imported = EmMarkup::fromLayout(m_flatPolys, &warnings);
        imported.layoutFile = layoutFile;
        imported.cell = cell;
        for (const QString &w : qAsConst(warnings))
            info(tr("Markup import: %1").arg(w));
        const EmMarkup before = m_markup;
        applyMarkup(imported, true, tr("Taken from the klayout_em_export markup in the layout (%n port(s)); "
                                       "Save keeps it beside the model.", nullptr, imported.ports.size()));
        pushMarkupPortsToTable(before);
    }
    adoptPortsTableIntoMarkup();
    if (m_ui && m_ui->tblPorts && m_ui->tblPorts->rowCount() == 0 && !m_markup.ports.isEmpty())
        pushMarkupPortsToTable(EmMarkup());
}

bool MainWindow::saveMarkup()
{
    if (m_markupPath.isEmpty()) {
        error(tr("Save the model first: the markup is stored next to it (<model>.markup.json)."));
        return false;
    }
    EmMarkup markup = m_markup;
    markup.layoutFile = m_ui->txtGdsFile->text().trimmed();
    markup.cell = m_ui->cbxTopCell->currentText().trimmed();
    QString err;
    if (!markup.save(m_markupPath, &err)) {
        error(err);
        return false;
    }
    applyMarkup(markup, false, tr("Saved to %1.").arg(QFileInfo(m_markupPath).fileName()));
    info(tr("Markup saved to %1").arg(QDir::toNativeSeparators(m_markupPath)));
    return true;
}

QString MainWindow::markupExportPath() const
{
    const QString model = currentPythonScriptPath();
    if (model.isEmpty())
        return QString();
    const QFileInfo fi(model);
    return fi.absoluteDir().filePath(fi.completeBaseName() + QStringLiteral("_em.gds"));
}

EmMarkupPort MainWindow::markupPortFromRect(const QRectF &rectUm) const
{
    // Metals drawn under the port, bottom to top.
    const QRectF probe = rectUm.adjusted(-0.01, -0.01, 0.01, 0.01);
    QSet<QString> present;
    for (const GdsFlatPolygon &p : m_flatPolys) {
        const QString name = m_markupMetalGds.key(p.layer);
        if (name.isEmpty() || present.contains(name) || !p.pointsUm.boundingRect().intersects(probe))
            continue;
        QPainterPath path;
        path.addPolygon(p.pointsUm);
        path.closeSubpath();
        if (path.intersects(probe))
            present.insert(name);
    }
    QStringList atPort;
    for (const QString &m : m_markupMetals)
        if (present.contains(m))
            atPort << m;

    EmMarkupPort port;
    port.number = freeMarkupPortNumber(m_markup);
    port.shapesUm << QPolygonF(rectUm);
    const QString top = !atPort.isEmpty() ? atPort.last() : (m_markupMetals.isEmpty() ? QString() : m_markupMetals.last());
    if (rectUm.width() <= 0.0 || rectUm.height() <= 0.0) {
        port.direction = rectUm.width() <= 0.0 ? QStringLiteral("X") : QStringLiteral("Y");
        port.target = top;
        port.shapesUm.first() = QPolygonF(QVector<QPointF>{rectUm.topLeft(), rectUm.bottomRight()});
    } else {
        port.direction = QStringLiteral("Z");
        port.fromLayer = top;
        QString bottom = atPort.size() > 1 ? atPort.first() : (m_markupMetals.isEmpty() ? QString() : m_markupMetals.first());
        if (bottom == top && m_markupMetals.size() > 1)
            bottom = m_markupMetals.first() == top ? m_markupMetals.at(1) : m_markupMetals.first();
        port.toLayer = bottom;
    }
    return port;
}

void MainWindow::exportEmLayoutAs()
{
    if (m_markup.ports.isEmpty()) {
        error(tr("The markup has no ports: draw or import them first (Layout → Markup)."));
        return;
    }
    QString suggested = markupExportPath();
    if (suggested.isEmpty())
        suggested = QDir(QFileInfo(m_ui->txtGdsFile->text().trimmed()).absolutePath()).filePath(QStringLiteral("em.gds"));
    const QString path = QFileDialog::getSaveFileName(this, tr("Export EM Layout"), suggested,
                                                      tr("GDS files (*.gds);;All files (*)"));
    if (!path.isEmpty())
        exportEmLayoutTo(path);
}

bool MainWindow::exportEmLayoutTo(const QString &gdsPath)
{
    QString path = gdsPath;
    if (!path.endsWith(QStringLiteral(".gds"), Qt::CaseInsensitive))
        path += QStringLiteral(".gds");
    QString err;
    if (!exportMarkup(false, &err, nullptr, path)) {
        error(err);
        return false;
    }
    info(tr("Run makes its own EM layout (<model>_em.gds); the model keeps its Layout File."));
    return true;
}

bool MainWindow::prepareMarkupLayoutForRun(QString *errorMsg)
{
    if (m_markup.ports.isEmpty() || isElmerThermalKey(currentSimToolKey()))
        return true;
#ifdef EMSTUDIO_TESTING
    // Classic GDS port layers (e.g. line_simple_viaport 201/202) are auto-adopted into the
    // in-memory markup. Production Run still rewrites them via <model>_em.gds when the user has
    // a real markup sidecar; unit/E2E tests stay on the source GDS unless that sidecar exists.
    {
        const QString side = EmMarkup::sidecarPath(currentPythonScriptPath());
        if (side.isEmpty() || !QFileInfo::exists(side))
            return true;
    }
#endif
    const QStringList problems = m_markup.problems(m_markupMetals);
    if (!problems.isEmpty()) {
        if (errorMsg)
            *errorMsg = tr("The EM markup has problems (Layout → Markup):\n%1").arg(problems.join(QLatin1Char('\n')));
        return false;
    }
    bool tableChanged = false;
    if (!exportMarkup(true, errorMsg, &tableChanged))
        return false;
    if (tableChanged)
        syncGuiSettingsToPythonEditor();

    const QString scriptPath = m_simSettings.value(QStringLiteral("RunPythonScript")).toString().trimmed();
    if (scriptPath.isEmpty() || !m_ui->editRunPythonScript) {
        if (errorMsg)
            *errorMsg = tr("Save the model first: the EM layout is written next to it.");
        return false;
    }
    // The run reads <model>_em.gds; the model (editor) keeps the source layout, written back after the run.
    QString text = m_ui->editRunPythonScript->toPlainText();
    const QVariant gdsSetting = m_simSettings.value(QStringLiteral("GdsFile"));
    m_simSettings[QStringLiteral("GdsFile")] = markupExportPath();
    applyGdsAndXmlPaths(text, currentSimToolKey().toLower());
    m_simSettings[QStringLiteral("GdsFile")] = gdsSetting;
    QFile out(scriptPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        if (errorMsg)
            *errorMsg = tr("Cannot write the model script for the EM layout run:\n%1").arg(scriptPath);
        return false;
    }
    out.write(text.toUtf8());
    out.close();
    m_layoutPathPatchedForRun = true;
    m_layoutPathPatchedScript = scriptPath;
    info(tr("EM layout for this run: %1").arg(QDir::toNativeSeparators(markupExportPath())));
    return true;
}

bool MainWindow::exportMarkup(bool forRun, QString *errorMsg, bool *tableChanged, const QString &outGds)
{
    auto fail = [errorMsg](const QString &msg) {
        if (errorMsg)
            *errorMsg = msg;
        return false;
    };
    if (tableChanged)
        *tableChanged = false;
    const QString out = outGds.isEmpty() ? markupExportPath() : QFileInfo(outGds).absoluteFilePath();
    if (out.isEmpty())
        return fail(tr("Save the model first: the EM layout is written next to it (<model>_em.gds)."));
    if (m_markup.ports.isEmpty())
        return fail(tr("The markup has no ports: draw or import them first."));
    if (m_markupStackLayers.isEmpty())
        return fail(tr("Load a stackup first: only its layers go into the EM layout."));

    const QString current = m_ui->txtGdsFile->text().trimmed();
    const QString currentCell = m_ui->cbxTopCell->currentText().trimmed();
    const QString source = m_markup.layoutFile.isEmpty() ? current : m_markup.layoutFile;
    const QString cell = m_markup.cell.isEmpty() ? currentCell : m_markup.cell;
    if (QFileInfo(source).absoluteFilePath() == QFileInfo(out).absoluteFilePath()) {
        return fail(tr("The markup's layout is the EM layout itself (%1); import the markup on the source layout.")
                        .arg(QDir::toNativeSeparators(out)));
    }

    EmExport::Options opt;
    opt.outGds = out;
    opt.cell = cell;
    opt.substrateFile = m_ui->txtSubstrate->text().trimmed();
    opt.stackLayers = m_markupStackLayers;
    opt.purposes = currentGdsPurposes();
    opt.metals = m_markupMetals;

    // Same markup, layout file, cell and stackup as the last export: the EM layout on disk is still right.
    auto exportKey = [&]() {
        auto sortedText = [](const QSet<int> &set) {
            QList<int> list = set.values();
            std::sort(list.begin(), list.end());
            QByteArray text;
            for (int v : list)
                text += QByteArray::number(v) + ',';
            return text;
        };
        EmMarkup markup = m_markup;
        markup.layoutFile = source;
        markup.cell = cell;
        const QFileInfo sourceInfo(source);
        return QCryptographicHash::hash(
            QJsonDocument(markup.toJson()).toJson(QJsonDocument::Compact)
                + QByteArray::number(sourceInfo.lastModified().toMSecsSinceEpoch()) + ';'
                + QByteArray::number(sourceInfo.size()) + ';' + sortedText(opt.stackLayers) + ';'
                + sortedText(opt.purposes) + ';' + m_markupMetals.join(',').toUtf8() + ';'
                + opt.substrateFile.toUtf8(),
            QCryptographicHash::Sha1);
    };
    if (forRun && exportKey() == m_markupExportKey && QFileInfo::exists(out) && m_markupExportPath == out) {
        info(tr("EM layout is up to date: %1").arg(QDir::toNativeSeparators(out)));
        return true;
    }

    QVector<GdsFlatPolygon> polys;
    if (source == current && cell == currentCell && !m_flatPolys.isEmpty()) {
        polys = m_flatPolys;
    } else {
        QString err;
        const QString gds = resolveLayoutGdsPath(source, &err);
        if (gds.isEmpty() || !GdsLayout::flattenTopCell(gds, cell, &polys, &err))
            return fail(tr("Cannot read the markup's layout %1: %2").arg(QDir::toNativeSeparators(source), err));
    }

    QApplication::setOverrideCursor(Qt::WaitCursor);
    const EmExport::Result r = EmExport::run(polys, m_markup, opt);
    QApplication::restoreOverrideCursor();
    if (!r.ok)
        return fail(tr("EM export failed: %1").arg(r.error));

    int kept = 0;
    for (int n : r.kept)
        kept += n;
    int simPorts = 0;
    for (const EmExport::ExportedPort &ep : r.ports)
        simPorts += ep.inSimcfg ? 1 : 0;
    info(tr("EM layout: %1 (%2 polygons on %3 layers, %4 ports, %5 in the .simcfg)")
             .arg(QDir::toNativeSeparators(r.gds)).arg(kept).arg(r.kept.size()).arg(r.ports.size()).arg(simPorts));
    info(tr("  %1%2").arg(QDir::toNativeSeparators(r.simcfg),
                          r.updatedSimcfg ? tr(" (updated, setupEM settings kept)") : QString()));
    info(tr("  %1").arg(QDir::toNativeSeparators(r.portmap)));
    for (const QString &w : r.warnings)
        info(tr("  Note: %1").arg(w));
    if (!r.portWalls.isEmpty())
        info(tr("  Port walls on %1: boundary PORTWALL there (gds2palace 0.10 or newer).")
                 .arg(r.portWalls.join(QStringLiteral(", "))));

    // The markup takes the exported numbers (ports outside the region follow them), so its ports and the
    // Ports table rows keep matching by number.
    QHash<int, int> renumbered;
    for (const EmExport::ExportedPort &ep : r.ports)
        renumbered.insert(ep.port.number, ep.number);
    int next = r.ports.size();
    bool changedNumbers = false;
    for (EmMarkupPort &p : m_markup.ports) {
        const int number = renumbered.contains(p.number) ? renumbered.value(p.number) : ++next;
        changedNumbers = changedNumbers || number != p.number;
        p.number = number;
    }
    std::sort(m_markup.ports.begin(), m_markup.ports.end(),
              [](const EmMarkupPort &a, const EmMarkupPort &b) { return a.number < b.number; });
    if (changedNumbers)
        info(tr("  Markup ports renumbered 1..%1 like the EM layout.").arg(m_markup.ports.size()));

    // The markup stays with the source layout; keep it beside the model with the export.
    m_markup.layoutFile = source;
    m_markup.cell = cell;
    if (!m_markupPath.isEmpty())
        saveMarkup();
    else
        applyMarkup(m_markup, true, tr("Exported; not saved yet."));
    m_markupExportKey = exportKey();
    m_markupExportPath = out;

    if (isElmerThermalKey(currentSimToolKey())) {
        info(tr("Elmer Thermal model: the Ports table is not changed."));
    } else {
        QVector<PortInfo> ports;
        for (const EmExport::ExportedPort &ep : r.ports) {
            if (!ep.inSimcfg)
                continue;
            PortInfo pi;
            pi.portnumber = ep.number;
            pi.voltage = ep.port.voltage;
            pi.z0 = ep.port.z0;
            pi.sourceLayer = QString::number(200 + ep.number);
            pi.sourceIsNumber = true;
            pi.direction = ep.port.direction.toLower();
            if (ep.port.isVia()) {
                pi.fromLayer = ep.port.fromLayer;
                pi.toLayer = ep.port.toLayer;
            } else {
                pi.toLayer = ep.port.target;
            }
            ports << pi;
        }
        m_syncingMarkupPorts = true;
        m_ui->tblPorts->setRowCount(0);
        appendParsedPortsToTable(ports);
        m_syncingMarkupPorts = false;
        if (tableChanged)
            *tableChanged = true;
    }
    setStateChanged();
    if (!forRun)
        refreshLayoutPreview();
    return true;
}

int MainWindow::portsTableRow(int number) const
{
    if (!m_ui || !m_ui->tblPorts)
        return -1;
    for (int r = 0; r < m_ui->tblPorts->rowCount(); ++r) {
        const QTableWidgetItem *it = m_ui->tblPorts->item(r, 0);
        bool ok = false;
        if (it && it->text().trimmed().toInt(&ok) == number && ok)
            return r;
    }
    return -1;
}

void MainWindow::pushMarkupPortsToTable(const EmMarkup &before)
{
    if (!m_ui || !m_ui->tblPorts || m_syncingMarkupPorts || isElmerThermalKey(currentSimToolKey()))
        return;
    m_syncingMarkupPorts = true;
    const bool wasBlocked = m_blockPortChanges;
    m_blockPortChanges = true;
    bool changed = false;

    // Same rule as EmExport / Markup panel: with an EM region, only in-region ports get a row.
    QSet<int> want;
    for (const EmMarkupPort &p : m_markup.ports) {
        if (m_markup.portInRegion(p))
            want.insert(p.number);
    }

    QSet<int> known;
    for (const EmMarkupPort &old : before.ports)
        known.insert(old.number);
    for (const EmMarkupPort &p : m_markup.ports)
        known.insert(p.number);
    for (int number : known) {
        if (want.contains(number))
            continue;
        const int row = portsTableRow(number);
        if (row >= 0) {
            m_ui->tblPorts->removeRow(row);
            changed = true;
        }
    }

    const bool namesMode = m_ui->cbSubLayerNames->isChecked();
    auto tableLayer = [&](const QString &name) {
        return !namesMode && m_subNameToGds.contains(name) ? QString::number(m_subNameToGds.value(name)) : name;
    };
    auto setCombo = [](QComboBox *box, const QString &val) {
        if (!box)
            return;
        if (!val.isEmpty() && box->findText(val) < 0)
            box->addItem(val);
        box->setCurrentIndex(qMax(0, box->findText(val)));
    };

    QVector<PortInfo> added;
    for (const EmMarkupPort &p : m_markup.ports) {
        if (!want.contains(p.number))
            continue;
        PortInfo pi;
        pi.portnumber = p.number;
        pi.voltage = p.voltage;
        pi.z0 = p.z0;
        pi.direction = p.direction.toLower();
        pi.fromLayer = p.isVia() ? tableLayer(p.fromLayer) : QString();
        pi.toLayer = tableLayer(p.isVia() ? p.toLayer : p.target);
        const int row = portsTableRow(p.number);
        if (row < 0) {
            // Missing row must be added even when encode() matches \a before (load / empty table).
            pi.sourceLayer = QString::number(200 + p.number);
            pi.sourceIsNumber = true;
            added << pi;
            continue;
        }
        const EmMarkupPort *old = before.port(p.number);
        if (old && old->encode() == p.encode())
            continue;
        m_ui->tblPorts->item(row, 1)->setText(QString::number(pi.voltage, 'g', 12));
        m_ui->tblPorts->item(row, 2)->setText(QString::number(pi.z0, 'g', 12));
        setCombo(qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(row, 4)), pi.fromLayer);
        setCombo(qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(row, 5)), pi.toLayer);
        setCombo(qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(row, 6)), pi.direction);
        changed = true;
    }
    if (!added.isEmpty()) {
        appendParsedPortsToTable(added);
        changed = true;
    }

    m_blockPortChanges = wasBlocked;
    if (changed) {
        setStateChanged();
        refreshLayoutPreview();
    }
    m_syncingMarkupPorts = false;
}

bool MainWindow::pullPortsTableIntoMarkup()
{
    if (!m_ui || !m_ui->tblPorts || m_syncingMarkupPorts || m_markup.ports.isEmpty()
            || isElmerThermalKey(currentSimToolKey()))
        return false;
    auto markupLayer = [this](const QComboBox *box) {
        const QString text = box ? box->currentText().trimmed() : QString();
        bool ok = false;
        const int gds = text.toInt(&ok);
        return ok && m_gdsToSubName.contains(gds) ? m_gdsToSubName.value(gds) : text;
    };

    EmMarkup updated = m_markup;
    for (EmMarkupPort &p : updated.ports) {
        const int row = portsTableRow(p.number);
        if (row < 0)
            continue;
        const auto *dirBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(row, 6));
        if (dirBox && !dirBox->currentText().trimmed().isEmpty())
            p.direction = dirBox->currentText().trimmed().toUpper();
        const QString from = markupLayer(qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(row, 4)));
        const QString to = markupLayer(qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(row, 5)));
        if (p.isVia()) {
            p.fromLayer = from;
            p.toLayer = to;
            p.target.clear();
        } else {
            p.target = to.isEmpty() ? from : to;
            p.fromLayer.clear();
            p.toLayer.clear();
        }
        bool ok = false;
        const double v = m_ui->tblPorts->item(row, 1) ? m_ui->tblPorts->item(row, 1)->text().toDouble(&ok) : 0.0;
        if (ok)
            p.voltage = v;
        const double z0 = m_ui->tblPorts->item(row, 2) ? m_ui->tblPorts->item(row, 2)->text().toDouble(&ok) : 0.0;
        if (ok && z0 > 0.0)
            p.z0 = z0;
    }
    if (updated == m_markup)
        return false;
    applyMarkup(updated, true, tr("Port settings taken from the model's Ports table; not saved yet."));
    return true;
}

bool MainWindow::adoptPortsTableIntoMarkup()
{
    if (!m_ui || !m_ui->tblPorts || m_syncingMarkupPorts || m_flatPolys.isEmpty()
            || isElmerThermalKey(currentSimToolKey()))
        return false;
    auto layerName = [this](const QComboBox *box) {
        const QString text = box ? box->currentText().trimmed() : QString();
        bool ok = false;
        const int gds = text.toInt(&ok);
        return ok && m_gdsToSubName.contains(gds) ? m_gdsToSubName.value(gds) : text;
    };

    EmMarkup updated = m_markup;
    for (int r = 0; r < m_ui->tblPorts->rowCount(); ++r) {
        bool ok = false;
        const int number = m_ui->tblPorts->item(r, 0) ? m_ui->tblPorts->item(r, 0)->text().trimmed().toInt(&ok) : 0;
        if (!ok || number < 1 || number > EmMarkup::kLastPortLayer - 200)
            continue;
        const auto *srcBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 3));
        const QString src = srcBox ? srcBox->currentText().trimmed() : QString();
        int layer = src.toInt(&ok);
        if (!ok)
            layer = m_subNameToGds.value(src, -1);
        if (layer < 0)
            continue;

        // The markup wins: after an export its numbers follow the EM layout, not the source layout's layers.
        if (updated.port(number))
            continue;
        EmMarkupPort port;
        port.number = number;
        for (const GdsFlatPolygon &p : qAsConst(m_flatPolys))
            if (p.layer == layer && p.pointsUm.size() >= 2)
                port.shapesUm << p.pointsUm;
        if (port.shapesUm.isEmpty())
            continue;
        const auto *dirBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 6));
        port.direction = dirBox && !dirBox->currentText().trimmed().isEmpty()
                ? dirBox->currentText().trimmed().toUpper() : QStringLiteral("Z");
        const QString from = layerName(qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 4)));
        const QString to = layerName(qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 5)));
        if (port.isVia()) {
            port.fromLayer = from;
            port.toLayer = to;
        } else {
            port.target = to.isEmpty() ? from : to;
        }
        const double v = m_ui->tblPorts->item(r, 1) ? m_ui->tblPorts->item(r, 1)->text().toDouble(&ok) : 0.0;
        if (ok)
            port.voltage = v;
        const double z0 = m_ui->tblPorts->item(r, 2) ? m_ui->tblPorts->item(r, 2)->text().toDouble(&ok) : 0.0;
        if (ok && z0 > 0.0)
            port.z0 = z0;
        updated.ports << port;
    }
    if (updated.ports.size() == m_markup.ports.size())
        return false;
    std::sort(updated.ports.begin(), updated.ports.end(),
              [](const EmMarkupPort &a, const EmMarkupPort &b) { return a.number < b.number; });
    if (updated.layoutFile.isEmpty()) {
        updated.layoutFile = m_ui->txtGdsFile->text().trimmed();
        updated.cell = m_ui->cbxTopCell->currentText().trimmed();
    }
    const int added = updated.ports.size() - m_markup.ports.size();
    applyMarkup(updated, true, tr("%n port(s) taken from the model's Ports table; not saved yet.", nullptr, added));
    return true;
}

int MainWindow::freeMarkupPortNumber(const EmMarkup &markup) const
{
    // Layout shapes on 200+n would claim port n back as soon as the Ports table points at that layer.
    QSet<int> layoutPortLayers;
    for (const GdsFlatPolygon &p : qAsConst(m_flatPolys))
        if (p.layer > 200 && p.layer <= EmMarkup::kLastPortLayer)
            layoutPortLayers.insert(p.layer);
    for (int n = 1; n <= EmMarkup::kLastPortLayer - 200; ++n)
        if (!markup.port(n) && portsTableRow(n) < 0 && !layoutPortLayers.contains(200 + n))
            return n;
    return 0;
}

void MainWindow::removeMarkupPorts(const QSet<int> &numbers)
{
    if (m_syncingMarkupPorts || numbers.isEmpty())
        return;
    EmMarkup updated = m_markup;
    for (int i = updated.ports.size() - 1; i >= 0; --i)
        if (numbers.contains(updated.ports.at(i).number))
            updated.ports.removeAt(i);
    if (updated.ports.size() == m_markup.ports.size())
        return;
    applyMarkup(updated, true, tr("Ports removed in the model's Ports table; not saved yet."));
}

QHash<QString, QVariant> MainWindow::currentStackupOverrides() const
{
    QHash<QString, QVariant> out;
    const QVariantMap map = m_simSettings.value(QStringLiteral("StackupVariableOverrides")).toMap();
    for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
        if (!it.value().toString().trimmed().isEmpty())
            out.insert(it.key(), it.value());
    }
    return out;
}

void MainWindow::storeStackupOverridesFromTable()
{
    if (!m_ui->tblStackupOverrides)
        return;

    QVariantMap map;
    for (int r = 0; r < m_ui->tblStackupOverrides->rowCount(); ++r) {
        const auto *nameItem = m_ui->tblStackupOverrides->item(r, 0);
        const auto *ovrItem = m_ui->tblStackupOverrides->item(r, 2);
        if (!nameItem)
            continue;
        const QString name = nameItem->text().trimmed();
        const QString ovr = ovrItem ? ovrItem->text().trimmed() : QString();
        if (!name.isEmpty() && !ovr.isEmpty())
            map.insert(name, ovr);
    }
    m_simSettings[QStringLiteral("StackupVariableOverrides")] = map;
}

void MainWindow::refreshStackupOverridesUi(const Substrate &substrate)
{
    if (!m_ui->tblStackupOverrides)
        return;

    const QVariantMap saved =
        m_simSettings.value(QStringLiteral("StackupVariableOverrides")).toMap();
    const QList<StackupVariable> vars = substrate.overridableVariables();

    QSignalBlocker blocker(m_ui->tblStackupOverrides);
    m_ui->tblStackupOverrides->setRowCount(0);
    m_ui->tblStackupOverrides->setColumnCount(3);
    m_ui->tblStackupOverrides->setHorizontalHeaderLabels(
        {tr("Name"), tr("XML Value"), tr("Override")});

    for (const StackupVariable &v : vars) {
        const int r = m_ui->tblStackupOverrides->rowCount();
        m_ui->tblStackupOverrides->insertRow(r);
        auto *nameItem = new QTableWidgetItem(v.name);
        nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
        auto *xmlItem = new QTableWidgetItem(v.valueRaw);
        xmlItem->setFlags(xmlItem->flags() & ~Qt::ItemIsEditable);
        auto *ovrItem = new QTableWidgetItem(saved.value(v.name).toString());
        m_ui->tblStackupOverrides->setItem(r, 0, nameItem);
        m_ui->tblStackupOverrides->setItem(r, 1, xmlItem);
        m_ui->tblStackupOverrides->setItem(r, 2, ovrItem);
    }

    const bool hasVars = !vars.isEmpty();
    m_stackupHasOverridableVars = hasVars;
    if (m_ui->cbShowStackupOverrides)
        m_ui->cbShowStackupOverrides->setVisible(hasVars);
    if (m_ui->lblStackupOverrides)
        m_ui->lblStackupOverrides->setVisible(hasVars);

    applyStackupOverridesVisibility();
}

void MainWindow::applyStackupOverridesVisibility()
{
    if (!m_ui->wdgStackupOverrides)
        return;

    const bool wantShow = m_ui->cbShowStackupOverrides
                              ? m_ui->cbShowStackupOverrides->isChecked()
                              : true;

    m_ui->wdgStackupOverrides->setVisible(m_stackupHasOverridableVars && wantShow);
    if (m_ui->cbShowStackupOverrides)
        m_ui->cbShowStackupOverrides->setEnabled(m_stackupHasOverridableVars);
}

void MainWindow::on_cbShowStackupOverrides_toggled(bool checked)
{
    m_sysSettings[QStringLiteral("SHOW_STACKUP_OVERRIDES")] = checked;
    applyStackupOverridesVisibility();
    saveSettings();
}

/*!*******************************************************************************************************************
 * \brief Opens the preferences dialog window for modifying global application settings.
 **********************************************************************************************************************/
void MainWindow::on_actionPrefernces_triggered()
{
    Preferences dlg(m_preferences, this);
    dlg.exec();

    m_pythonModuleCache.clear();  // Python paths or installed packages may have changed
    applyLayoutPreviewPreferences();
    refreshSimToolOptions();
    refreshKeywordTipsForCurrentTool();

    updateBoundaryOptionsForCurrentTool();
    configureAssistantAgent();

    saveSettings();
}

/*!*******************************************************************************************************************
 * \brief Setup → Key Bindings: choose the viewer navigation style; shows all bindings.
 **********************************************************************************************************************/
void MainWindow::on_actionKeyBindings_triggered()
{
    KeyBindingsDialog dlg(NavigationStyle::fromPreferences(m_preferences), this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    m_preferences[NavigationStyle::preferenceKey()] = NavigationStyle::id(dlg.style());
    applyNavigationStyle();
    saveSettings();
}

/*!*******************************************************************************************************************
 * \brief Applies the navigation style preference to the Layout preview and a running 3D field viewer.
 **********************************************************************************************************************/
/*!*******************************************************************************************************************
 * \brief Applies layout preview preferences (LAYOUT_MAX_VIA_POLYGONS, default 100) to the layout view.
 **********************************************************************************************************************/
void MainWindow::applyLayoutPreviewPreferences()
{
    if (m_ui && m_ui->layoutView)
        m_ui->layoutView->setMaxViaPolygonsPerLayer(
            m_preferences.value(QStringLiteral("LAYOUT_MAX_VIA_POLYGONS"), 100).toInt());
}

void MainWindow::applyNavigationStyle()
{
    const NavStyle style = NavigationStyle::fromPreferences(m_preferences);
    if (m_ui && m_ui->layoutView)
        m_ui->layoutView->setNavigationStyle(style);
    if (m_fieldVolumeViewerProcess && m_fieldVolumeViewerProcess->state() == QProcess::Running) {
        QJsonObject msg;
        msg.insert(QStringLiteral("nav_style"), NavigationStyle::id(style));
        m_fieldVolumeViewerProcess->write(QJsonDocument(msg).toJson(QJsonDocument::Compact) + '\n');
    }
}

/*!*******************************************************************************************************************
 * \brief Creates the window-wide shortcuts that have no menu action: F5 Run, Ctrl+1…8 pages.
 *
 * Ctrl+N opens the N-th Run Control entry (Main, Substrate, Python, Ports/Thermal, Simulate,
 * Results, Fields, Output); hidden entries (Results for Elmer Thermal, Output without emsetup) are skipped.
 **********************************************************************************************************************/
void MainWindow::setupGlobalShortcuts()
{
    auto *run = new QShortcut(QKeySequence(Qt::Key_F5), this);
    connect(run, &QShortcut::activated, this, [this]() {
        // Works from any tab; runOpenEMS / runPalace refuse a second concurrent run.
        if (m_ui->btnRun->isEnabled())
            m_ui->btnRun->click();
    });

    for (int n = 1; n <= 8; ++n) {
        auto *tab = new QShortcut(QKeySequence(QStringLiteral("Ctrl+%1").arg(n)), this);
        connect(tab, &QShortcut::activated, this, [this, n]() {
            QListWidget *list = m_ui->lstRunControl;
            QListWidgetItem *item = list ? list->item(n - 1) : nullptr;
            if (!item || item->isHidden())
                return;
            list->setCurrentItem(item);
            on_lstRunControl_itemClicked(item);
        });
    }
}

/*!*******************************************************************************************************************
 * \brief Updates boundary condition options according to the currently selected simulation tool.
 *
 * Rebuilds the enum values of the "Boundaries" property group based on the
 * active simulation backend (OpenEMS or Palace). The function preserves the
 * currently selected boundary type where possible and safely falls back to
 * a default value if the previous selection is not available in the new
 * simulator context.
 *
 * This method is called after:
 *  - Changing the simulation tool in the combo box,
 *  - Closing the Preferences dialog (when tool configuration may change).
 **********************************************************************************************************************/
void MainWindow::updateBoundaryOptionsForCurrentTool()
{
    if (!m_variantManager || !m_propertyBrowser)
        return;

    const QString key = normalizeSimToolKey(
        m_preferences.value(QLatin1String("SIMULATION_TOOL_KEY"), QLatin1String("openems"))
            .toString());

    QStringList boundaryOptions;
    if (key == QLatin1String("openems")) {
        boundaryOptions << QLatin1String("PEC") << QLatin1String("PMC")
        << QLatin1String("MUR") << QLatin1String("PML_8");
    } else if (key == QLatin1String("palace") || isElmerFamilyKey(key)) {
        boundaryOptions << QLatin1String("PEC") << QLatin1String("PMC")
        << QLatin1String("ABC") << QLatin1String("PML");
    } else {
        boundaryOptions << QLatin1String("PEC") << QLatin1String("PMC");
    }

    if (boundaryOptions.isEmpty())
        return;

    QtProperty *boundariesGroup = nullptr;

    for (QtProperty *top : m_propertyBrowser->properties()) {
        if (top->propertyName() == QLatin1String("Boundaries")) {
            boundariesGroup = top;
            break;
        }
    }

    if (!boundariesGroup) {
        for (QtProperty *top : m_propertyBrowser->properties()) {
            for (QtProperty *sub : top->subProperties()) {
                if (sub->propertyName() == QLatin1String("Boundaries")) {
                    boundariesGroup = sub;
                    break;
                }
            }
            if (boundariesGroup)
                break;
        }
    }

    if (!boundariesGroup)
        return;

    QSignalBlocker blocker(m_variantManager);

    for (QtProperty *prop : boundariesGroup->subProperties()) {
        const int oldIdx = m_variantManager->value(prop).toInt();

        const QStringList oldNames =
            m_variantManager->attributeValue(prop, QLatin1String("enumNames")).toStringList();

        const QString oldText = oldNames.value(oldIdx);

        m_variantManager->setAttribute(prop, QLatin1String("enumNames"), boundaryOptions);

        int newIdx = boundaryOptions.indexOf(oldText);
        if (newIdx < 0)
            newIdx = boundaryOptions.indexOf(QLatin1String("PEC"));
        if (newIdx < 0 || newIdx >= boundaryOptions.size())
            newIdx = 0;

        m_variantManager->setValue(prop, newIdx);
    }

    updateBoundaryTooltipsForCurrentTool();
    m_propertyBrowser->update();
}

/*!*******************************************************************************************************************
 * \brief Updates tooltips for boundary enum properties based on the currently selected simulation engine.
 *
 * Uses SIMULATION_TOOL_KEY to choose the correct explanation texts for each boundary option and applies them to
 * the enum items inside the "Boundaries" group.
 **********************************************************************************************************************/
void MainWindow::updateBoundaryTooltipsForCurrentTool()
{
    if (!m_variantManager || !m_propertyBrowser)
        return;

    const QString key = normalizeSimToolKey(
        m_preferences.value("SIMULATION_TOOL_KEY", "openems").toString());

    auto tipFor = [&](const QString &opt) -> QString {
        if (key == "openems") {
            if (opt == "PEC")   return "PEC: perfect electric conductor (default)";
            if (opt == "PMC")   return "PMC: perfect magnetic conductor (symmetry)";
            if (opt == "MUR")   return "MUR: simple absorbing boundary condition";
            if (opt == "PML_8") return "PML_8: absorbing boundary condition (8 layers)";
        } else if (key == "palace" || isElmerFamilyKey(key)) {
            if (opt == "PEC") return "PEC: perfect electric conductor (default)";
            if (opt == "PMC") return "PMC: perfect magnetic conductor (symmetry)";
            if (opt == "ABC") return "ABC: absorbing boundary condition";
            if (opt == "PML") return "PML: currently converted to ABC internally (PML not implemented yet)";
        } else {
            if (opt == "PEC") return "PEC: perfect electric conductor (default)";
            if (opt == "PMC") return "PMC: perfect magnetic conductor (symmetry)";
        }
        return {};
    };

    QtProperty *boundariesGroup = nullptr;
    for (QtProperty *top : m_propertyBrowser->properties()) {
        if (top->propertyName() == "Boundaries") {
            boundariesGroup = top;
            break;
        }
    }
    if (!boundariesGroup)
        return;

    QSignalBlocker blocker(m_variantManager);

    for (QtProperty *prop : boundariesGroup->subProperties()) {
        const int idx = m_variantManager->value(prop).toInt();
        const QStringList names =
            m_variantManager->attributeValue(prop, "enumNames").toStringList();

        QStringList tips;
        tips.reserve(names.size());
        for (const QString& n : names)
            tips << tipFor(n);

        m_variantManager->setAttribute(prop, "enumToolTips", tips);

        prop->setToolTip(tips.value(idx));
    }

    m_propertyBrowser->update();
}

/*!*******************************************************************************************************************
 * \brief Starts the simulation by dispatching to the selected backend (OpenEMS, Palace, or Elmer).
 **********************************************************************************************************************/
void MainWindow::on_btnRun_clicked()
{
    const QString comboKey = currentSimToolKey();

    const QString scriptText = m_ui->editRunPythonScript->toPlainText();

    QString modelType = detectPythonModelSimKey(scriptText);
    if (modelType == QLatin1String("unknown"))
        modelType = QStringLiteral("palace");

    QString key = comboKey;
    if (key.isEmpty()) {
        if (modelType == QLatin1String("openems") || modelType == QLatin1String("palace"))
            key = modelType;
    }

    if (key.isEmpty()) {
        error("No simulation tool selected/configured.");
        return;
    }

    if (isElmerFamilyKey(key) && !elmerSolverConfigured()) {
#ifndef EMSTUDIO_TESTING
        warnElmerSolverNotConfigured(key);
#else
        error(tr("ELMER_SOLVER_PATH is not configured."));
#endif
        return;
    }

#ifndef EMSTUDIO_TESTING
    {
        const QVector<SanityFinding> findings = collectSanityFindings();
        if (!showSanityCheckDialog(this, findings))
            return;
    }
#endif

    m_ui->txtLog->clear();

    if (key == QLatin1String("openems")) {
        runOpenEMS();
    } else if (key == QLatin1String("palace") || isElmerFamilyKey(key)) {
        runPalace();
    } else {
        error(QString("Unsupported simulation tool: %1").arg(key));
    }
}

/*!*******************************************************************************************************************
 * \brief Collects pre-run sanity findings (empty top cell, ports, margin, unmapped GDS layers, …).
 **********************************************************************************************************************/
QVector<SanityFinding> MainWindow::collectSanityFindings() const
{
    QVector<SanityFinding> out;
    if (!m_ui)
        return out;

    const QString simKey = currentSimToolKey().toLower();
    const bool thermal = isElmerThermalKey(simKey);

    // --- fdump must be a list (gds2palace crashes on True / False, e.g. from an old Elmer EM checkbox) ---
    if (simKey == QLatin1String("palace") || isElmerFamilyKey(simKey)) {
        static const QRegularExpression reBoolFdump(
            QStringLiteral(R"((?m)^[ \t]*(?:\w+\s*\[\s*['"]fdump['"]\s*\]|fdump)[ \t]*=[ \t]*(True|False)\b)"));
        const QRegularExpressionMatch m = reBoolFdump.match(m_ui->editRunPythonScript->toPlainText());
        if (m.hasMatch()) {
            SanityFinding f;
            f.severity = SanityFinding::Error;
            f.code = QStringLiteral("fdump_bool");
            f.message = tr("fdump is %1, but it must be a list of frequencies, e.g. [] (no field dump) "
                           "or [settings['fstop']].").arg(m.captured(1));
            out.append(f);
        }
    }

    // --- Top cell ---
    const QString top = bestTopCellName().trimmed();
    if (top.isEmpty()) {
        SanityFinding f;
        f.severity = SanityFinding::Error;
        f.code = QStringLiteral("empty_topcell");
        f.message = tr("Top cell is empty. Select a layout top cell before running.");
        out.append(f);
    }

    // --- Layout (GDS or ROOM) ---
    const QString gdsPath = m_ui->txtGdsFile ? m_ui->txtGdsFile->text().trimmed() : QString();
    if (gdsPath.isEmpty()) {
        SanityFinding f;
        f.severity = SanityFinding::Error;
        f.code = QStringLiteral("missing_gds");
        f.message = tr("Layout file path is empty.");
        out.append(f);
    } else if (!QFileInfo::exists(gdsPath)) {
        SanityFinding f;
        f.severity = SanityFinding::Error;
        f.code = QStringLiteral("gds_not_found");
        f.message = tr("Layout file does not exist:\n%1").arg(gdsPath);
        out.append(f);
    } else if (isRoomLayoutPath(gdsPath)) {
        const QString exe = resolvedRoomToGdsExe();
        if (exe.isEmpty() || !QFileInfo::exists(exe)) {
            SanityFinding f;
            f.severity = SanityFinding::Error;
            f.code = QStringLiteral("missing_room_to_gds");
            f.message = tr("Layout File is ROOM but room_to_gds was not found.\n"
                           "Set ROOM_PATH (Room checkout) or ROOM_TO_GDS in Preferences.");
            out.append(f);
        }
    }

    // --- Substrate ---
    const QString subPath = m_ui->txtSubstrate ? m_ui->txtSubstrate->text().trimmed() : QString();
    if (subPath.isEmpty()) {
        SanityFinding f;
        f.severity = SanityFinding::Warning;
        f.code = QStringLiteral("missing_substrate");
        f.message = tr("Substrate XML path is empty. Stackup materials may be incomplete.");
        out.append(f);
    } else if (!QFileInfo::exists(subPath)) {
        SanityFinding f;
        f.severity = SanityFinding::Warning;
        f.code = QStringLiteral("substrate_not_found");
        f.message = tr("Substrate XML does not exist:\n%1").arg(subPath);
        out.append(f);
    } else if (simKey == QLatin1String("openems")) {
        Substrate substrate;
        if (substrate.parseXmlFile(subPath) && substrate.resolve(currentStackupOverrides())) {
            const QString thin = openEmsThinDielectricWarning(substrate);
            if (!thin.isEmpty()) {
                SanityFinding f;
                f.severity = SanityFinding::Warning;
                f.code = QStringLiteral("stackup_thin_dielectric");
                f.message = thin;
                out.append(f);
            }
        }
    }

    // GDS layer numbers present in file (layer only, ignore datatype for matching)
    QSet<int> gdsLayerNums;
    for (const auto &pair : m_layers)
        gdsLayerNums.insert(pair.first);

    if (!thermal) {
        // --- Ports ---
        if (!m_ui->tblPorts || m_ui->tblPorts->rowCount() == 0) {
            SanityFinding f;
            f.severity = SanityFinding::Error;
            f.code = QStringLiteral("no_ports");
            f.message = tr("No ports defined. Add ports or import them from the Python model.");
            out.append(f);
        } else {
            for (int r = 0; r < m_ui->tblPorts->rowCount(); ++r) {
                auto *numItem = m_ui->tblPorts->item(r, 0);
                bool okNum = false;
                const int portNum = numItem ? numItem->text().trimmed().toInt(&okNum) : (r + 1);
                const int displayNum = okNum ? portNum : (r + 1);

                auto *srcBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 3));
                auto *fromBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 4));
                auto *toBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 5));
                auto *dirBox = qobject_cast<QComboBox *>(m_ui->tblPorts->cellWidget(r, 6));

                const QString src = srcBox ? srcBox->currentText().trimmed() : QString();
                const QString from = fromBox ? fromBox->currentText().trimmed() : QString();
                const QString to = toBox ? toBox->currentText().trimmed() : QString();
                const QString dir = dirBox ? dirBox->currentText().trimmed() : QString();

                appendPortDirectionFindings(out, displayNum, dir, from, to);

                if (src.isEmpty()) {
                    SanityFinding f;
                    f.severity = SanityFinding::Error;
                    f.code = QStringLiteral("port_no_source");
                    f.message = tr("Port %1: Source Layer is empty.").arg(displayNum);
                    out.append(f);
                } else if (!gdsPath.isEmpty() && QFileInfo::exists(gdsPath) && !gdsLayerNums.isEmpty()) {
                    bool ok = false;
                    int gds = src.toInt(&ok);
                    if (!ok)
                        gds = m_subNameToGds.value(src, -1);
                    if (gds < 0) {
                        SanityFinding f;
                        f.severity = SanityFinding::Error;
                        f.code = QStringLiteral("port_source_unresolved");
                        f.message = tr("Port %1: cannot resolve Source Layer '%2' to a GDS number.")
                                        .arg(displayNum)
                                        .arg(src);
                        out.append(f);
                    } else if (!gdsLayerNums.contains(gds)) {
                        SanityFinding f;
                        f.severity = SanityFinding::Error;
                        f.code = QStringLiteral("port_source_not_in_gds");
                        f.message = tr("Port %1: Source Layer %2 (GDS %3) is not present in the GDS file.")
                                        .arg(displayNum)
                                        .arg(src)
                                        .arg(gds);
                        out.append(f);
                    }
                }
            }
        }

        // --- Unmapped GDS layers (skip port markers 201–299) ---
        if (!m_gdsToSubName.isEmpty() && !gdsLayerNums.isEmpty()) {
            QStringList unmapped;
            for (int gds : gdsLayerNums) {
                if (gds >= 201 && gds <= 299)
                    continue;
                if (!m_gdsToSubName.contains(gds))
                    unmapped.append(QString::number(gds));
            }
            if (!unmapped.isEmpty()) {
                SanityFinding f;
                f.severity = SanityFinding::Warning;
                f.code = QStringLiteral("unmapped_gds_layers");
                if (unmapped.size() > 12) {
                    f.message = tr("GDS layers without stackup mapping: %1 … (%2 total)")
                                    .arg(unmapped.mid(0, 12).join(QLatin1String(", ")))
                                    .arg(unmapped.size());
                } else {
                    f.message = tr("GDS layers without stackup mapping: %1")
                                    .arg(unmapped.join(QLatin1String(", ")));
                }
                out.append(f);
            }
        }

        // --- margin ---
        if (!m_simSettings.contains(QStringLiteral("margin"))) {
            SanityFinding f;
            f.severity = SanityFinding::Warning;
            f.code = QStringLiteral("margin_missing");
            f.message = tr("Simulation setting 'margin' is not set.");
            out.append(f);
        } else {
            bool ok = false;
            const qreal margin = m_simSettings.value(QStringLiteral("margin")).toDouble(&ok);
            if (ok && margin < 10.0) {
                SanityFinding f;
                f.severity = SanityFinding::Warning;
                f.code = QStringLiteral("margin_small");
                f.message = tr("margin = %1 µm is small (< 10 µm); fields may be truncated.")
                                .arg(margin, 0, 'g', 4);
                out.append(f);
            }
        }
    } else {
        // Thermal: expect at least one thermal object row
        if (!m_tblThermalObjects || m_tblThermalObjects->rowCount() == 0) {
            SanityFinding f;
            f.severity = SanityFinding::Warning;
            f.code = QStringLiteral("no_thermal_objects");
            f.message = tr("Thermal table is empty. Add heat sources or boundary conditions.");
            out.append(f);
        }
    }

    return out;
}

/*!*******************************************************************************************************************
 * \brief Returns the stable key of the currently selected sim tool ("openems"/"palace"/"elmer"), or empty if none.
 **********************************************************************************************************************/
QString MainWindow::currentSimToolKey() const
{
    const int idx = m_ui->cbxSimTool->currentIndex();
    if (idx < 0 || !m_ui->cbxSimTool->isEnabled())
        return {};

    return normalizeSimToolKey(m_ui->cbxSimTool->itemData(idx).toString());
}

/*!*******************************************************************************************************************
 * \brief Detects the simulation backend implied by a Python model script.
 **********************************************************************************************************************/
QString MainWindow::detectPythonModelSimKey(const QString &text,
                                            const PythonParser::Result *parsed) const
{
    if (text.contains(QStringLiteral("from openEMS import openEMS")))
        return QStringLiteral("openems");

    auto isTruthy = [](const QVariant &v) -> bool {
        if (!v.isValid())
            return false;
        if (v.type() == QVariant::Bool)
            return v.toBool();
        const QString s = v.toString().trimmed();
        return s.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0
            || s == QLatin1String("1");
    };

    // Thermal markers first (create_elmer also matches as substring of create_elmer_thermal)
    if (text.contains(QStringLiteral("create_elmer_thermal"))
        || text.contains(QStringLiteral("all_thermal_objects"))
        || QRegularExpression(R"(\[\s*['"]elmer_thermal['"]\s*\]\s*=\s*True)",
                              QRegularExpression::CaseInsensitiveOption)
               .match(text)
               .hasMatch()) {
        return QStringLiteral("elmer_thermal");
    }

    if (parsed) {
        for (auto it = parsed->settings.constBegin(); it != parsed->settings.constEnd(); ++it) {
            if (it.key().compare(QLatin1String("elmer_thermal"), Qt::CaseInsensitive) == 0
                && isTruthy(it.value()))
                return QStringLiteral("elmer_thermal");
        }
    }

    if (parsed) {
        for (auto it = parsed->settings.constBegin(); it != parsed->settings.constEnd(); ++it) {
            if (it.key().compare(QLatin1String("elmer"), Qt::CaseInsensitive) != 0)
                continue;
            if (it.value().type() == QVariant::Bool && !it.value().toBool())
                return QStringLiteral("palace");
            if (isTruthy(it.value()))
                return QStringLiteral("elmer_em");
        }
    }

    if (QRegularExpression(R"(\[\s*['"]elmer['"]\s*\]\s*=\s*False)", QRegularExpression::CaseInsensitiveOption)
            .match(text)
            .hasMatch())
        return QStringLiteral("palace");

    if (QRegularExpression(R"(\[\s*['"]elmer['"]\s*\]\s*=\s*True)", QRegularExpression::CaseInsensitiveOption)
            .match(text)
            .hasMatch())
        return QStringLiteral("elmer_em");

    if (text.contains(QStringLiteral("create_elmer")) ||
        text.contains(QStringLiteral("create_elmer_run_script")) ||
        text.contains(QStringLiteral("./run_elmer")))
        return QStringLiteral("elmer_em");

    QRegularExpression re(R"(\w+\s*\[\s*['"][^'"]+['"]\s*\]\s*=)");
    if (re.match(text).hasMatch())
        return QStringLiteral("palace");

    return QStringLiteral("unknown");
}

/*!*******************************************************************************************************************
 * \brief Selects a simulation tool in the combo box and persists the choice.
 **********************************************************************************************************************/
void MainWindow::selectSimToolByKey(const QString &simKey)
{
    const QString key = normalizeSimToolKey(simKey);
    if (key.isEmpty())
        return;

    const int idxSim = m_ui->cbxSimTool->findData(key);
    if (idxSim < 0 || !m_ui->cbxSimTool->isEnabled())
        return;

    {
        QSignalBlocker blocker(m_ui->cbxSimTool);
        m_ui->cbxSimTool->setCurrentIndex(idxSim);
    }

    m_preferences[QStringLiteral("SIMULATION_TOOL_KEY")]   = key;
    m_preferences[QStringLiteral("SIMULATION_TOOL_INDEX")] = idxSim;

    refreshKeywordTipsForCurrentTool();
    updateBoundaryOptionsForCurrentTool();
    updateBoundaryTooltipsForCurrentTool();
    updateExcitationUiForCurrentTool();
    syncResultsViewerHostPython();
}

bool MainWindow::elmerSolverConfigured() const
{
    const QString elmerSolverPath =
        m_preferences.value(QStringLiteral("ELMER_SOLVER_PATH")).toString().trimmed();
    if (elmerSolverPath.isEmpty())
        return false;
    const QString distro = m_preferences.value(QStringLiteral("WSL_DISTRO")).toString().trimmed();
    return pathIsExecutablePortable(elmerSolverPath, distro, 800);
}

void MainWindow::warnElmerSolverNotConfigured(const QString &simKey)
{
    const QString key = normalizeSimToolKey(simKey);
    const QString toolLabel = isElmerThermalKey(key)
        ? tr("Elmer Thermal")
        : tr("Elmer EM");

    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("Elmer solver not configured"));
    box.setText(tr("This is an %1 model, but ELMER_SOLVER_PATH is not set "
                   "(or the path is not usable).")
                    .arg(toolLabel));
    box.setInformativeText(
        tr("The model was imported and the matching UI is available.\n"
           "Set ELMER_SOLVER_PATH in Preferences before you run a simulation."));
    QPushButton *prefsBtn =
        box.addButton(tr("Open Preferences…"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Ok);
    box.exec();
    if (box.clickedButton() == prefsBtn)
        on_actionPrefernces_triggered();
}

/*!*******************************************************************************************************************
 * \brief Stops the running simulation process if active and cleans up process resources.
 **********************************************************************************************************************/
void MainWindow::on_btnStop_clicked()
{
    if (!m_simProcess || m_simProcess->state() != QProcess::Running) {
        info("No simulation is currently running.", false);
        return;
    }

    m_palacePhase = PalacePhase::None;
    info("Stopping simulation...", false);

    QPointer<QProcess> p = m_simProcess;
    p->terminate();

    auto *t = new QTimer(p);
    t->setSingleShot(true);
    connect(t, &QTimer::timeout, p, [p]() {
        if (p && p->state() != QProcess::NotRunning)
            p->kill();
    });

    t->start(1500);
}


/*!*******************************************************************************************************************
 * \brief Sets the GDS file path in the UI and updates related UI state.
 * \param filePath Full path to the GDS file to be shown in the text field.
 **********************************************************************************************************************/
void MainWindow::setGdsFile(const QString &filePath)
{
    const QString wantedTop =
        m_simSettings.value("TopCell").toString().trimmed().isEmpty()
            ? m_ui->cbxTopCell->currentText().trimmed()
            : m_simSettings.value("TopCell").toString().trimmed();

    {
        QSignalBlocker b(m_ui->txtGdsFile);
        m_ui->txtGdsFile->setText(filePath);
    }
    setLineEditPalette(m_ui->txtGdsFile, filePath);     // the blocked textChanged would have set the color

    updateGdsUserInfo();

    if (!wantedTop.isEmpty()) {
        QSignalBlocker b(m_ui->cbxTopCell);
        const int idx = m_ui->cbxTopCell->findText(wantedTop);
        if (idx >= 0)
            m_ui->cbxTopCell->setCurrentIndex(idx);
    }

    setStateSaved();
}

/*!*******************************************************************************************************************
 * \brief Sets the GDS file path in the UI and updates related UI state.
 * \param filePath Full path to the GDS file to be shown in the text field.
 **********************************************************************************************************************/
void MainWindow::setSubstrateFile(const QString &filePath)
{
    m_ui->txtSubstrate->setText(filePath);
    updateSubLayerNamesCheckboxState();
    setStateChanged();
}

/*!*******************************************************************************************************************
 * \brief Selects the given top cell name in the combo box if it exists.
 * \param cellName Name of the top cell to be selected in the UI combo box.
 **********************************************************************************************************************/
void MainWindow::setTopCell(const QString &cellName)
{
    int index = m_ui->cbxTopCell->findText(cellName);
    if (index >= 0)
        m_ui->cbxTopCell->setCurrentIndex(index);
}

/*!*******************************************************************************************************************
 * \brief Rebuilds the in-memory mapping between GDS layer numbers and substrate layer names.
 *
 * Reads the substrate XML file currently set in the UI and fills \c m_gdsToSubName
 * (GDS number → layer name). The reverse map \c m_subNameToGds is derived from it.
 * If the substrate file does not exist, the maps are left empty.
 **********************************************************************************************************************/
void MainWindow::rebuildLayerMapping()
{
    m_gdsToSubName.clear();
    m_subNameToGds.clear();

    const QString subXml = m_ui->txtSubstrate->text();
    if (!QFileInfo(subXml).exists()) return;

    m_gdsToSubName = readSubstrateLayerMap(subXml);
    for (auto it = m_gdsToSubName.cbegin(); it != m_gdsToSubName.cend(); ++it)
        m_subNameToGds.insert(it.value(), it.key());
}

/*!*******************************************************************************************************************
 * \brief Enables/disables the "Use Substrate Layer Names" checkbox and applies mapping if needed.
 *
 * The checkbox is enabled only when both a valid GDS file and substrate XML file are present.
 * When enabling, the layer maps are rebuilt. If the checkbox is already checked, the port
 * table is converted to use substrate names immediately.
 **********************************************************************************************************************/
void MainWindow::updateSubLayerNamesCheckboxState()
{
    const bool haveGds = QFileInfo(m_ui->txtGdsFile->text()).exists();
    const bool haveSub = QFileInfo(m_ui->txtSubstrate->text()).exists();
    const bool enable  = haveGds && haveSub;

    m_ui->cbSubLayerNames->setEnabled(enable);

    if (!enable) {
        if (m_ui->cbSubLayerNames->isChecked())
            m_ui->cbSubLayerNames->setChecked(false);
        return;
    }

    rebuildLayerMapping();

    if (m_ui->cbSubLayerNames->isChecked())
        applySubLayerNamesToPorts(true);
}

/*!*******************************************************************************************************************
 * \brief Converts the port table’s layer combo boxes between numeric GDS layers and substrate names.
 *
 * For each row, the Source/From/To layer combo boxes are:
 *  1) Converted in-place to the target representation (\a toNames),
 *  2) Rebuilt with a deterministic, de-duplicated item list according to the mode,
 *  3) Restored to the corresponding (converted) current selection.
 *
 * This function also marks the window state as changed.
 *
 * \param toNames  True to show substrate layer names; false to show numeric GDS layer IDs.
 **********************************************************************************************************************/
void MainWindow::applySubLayerNamesToPorts(bool toNames)
{
    const int rows = m_ui->tblPorts->rowCount();

    // Names and numbers select the same layers: no preview refresh per combo.
    const bool wasBlocked = m_blockPortChanges;
    m_blockPortChanges = true;

    for (int r = 0; r < rows; ++r) {
        auto* srcBox  = qobject_cast<QComboBox*>(m_ui->tblPorts->cellWidget(r, 3));
        auto* fromBox = qobject_cast<QComboBox*>(m_ui->tblPorts->cellWidget(r, 4));
        auto* toBox   = qobject_cast<QComboBox*>(m_ui->tblPorts->cellWidget(r, 5));
        if (!fromBox || !toBox) continue;

        auto convert = [&](QComboBox* box) {
            if (!box) return;
            const QString cur = box->currentText().trimmed();

            if (toNames) {
                bool ok=false; const int n = cur.toInt(&ok);
                if (ok && m_gdsToSubName.contains(n)) {
                    const QString nm = m_gdsToSubName.value(n);
                    addUnique(box, nm);
                    box->setCurrentText(nm);
                }
            } else {
                if (!strIsInt(cur) && m_subNameToGds.contains(cur)) {
                    const QString numStr = QString::number(m_subNameToGds.value(cur));
                    addUnique(box, numStr);
                    box->setCurrentText(numStr);
                }
            }
        };

        convert(srcBox);
        convert(fromBox);
        convert(toBox);

        rebuildComboWithMapping(srcBox,  m_gdsToSubName, m_subNameToGds, toNames);
        rebuildComboWithMapping(fromBox, m_gdsToSubName, m_subNameToGds, toNames);
        rebuildComboWithMapping(toBox,   m_gdsToSubName, m_subNameToGds, toNames);
    }
    m_blockPortChanges = wasBlocked;

    setStateChanged();
}

/*!*******************************************************************************************************************
 * \brief Slot: reacts to toggling of the "Use Substrate Layer Names" checkbox.
 *
 * Applies the requested conversion on the port table (names ↔ numbers).
 *
 * \param state  Checkbox state (Qt::Checked / Qt::Unchecked).
 **********************************************************************************************************************/
void MainWindow::on_cbSubLayerNames_stateChanged(int state)
{
    applySubLayerNamesToPorts(state == Qt::Checked);
}

/*!*******************************************************************************************************************
 * \brief Parses simulation_port(...) calls within script (multi-line safe) and extracts key arguments.
 *
 * Supported keyword arguments:
 *  - portnumber=<int>
 *  - voltage=<float>
 *  - port_Z0=<float>
 *  - source_layernum=<int>    or source_layername='<str>' / "<str>"
 *  - from_layername='<str>'   or "<str>"
 *  - to_layername  ='<str>'   or "<str>"
 *  - direction     ='<x|y|z>' or "<x|y|z>"
 *
 * The matcher tolerates arbitrary whitespace and newlines.
 *
 * \param script Full Python script text.
 * \return List of ParsedPort objects in order of appearance.
 **********************************************************************************************************************/
QVector<MainWindow::PortInfo> MainWindow::parsePortsFromScript(const QString& script)
{
    QVector<PortInfo> out;

    QRegularExpression callRe(
        R"(simulation_ports\s*\.\s*add_port\s*\(\s*simulation_setup\s*\.\s*simulation_port\s*\(\s*(.*?)\s*\)\s*\))",
        QRegularExpression::DotMatchesEverythingOption | QRegularExpression::MultilineOption
        );

    auto it = callRe.globalMatch(script);
    while (it.hasNext()) {
        auto m = it.next();
        const QString args = m.captured(1);

        PortInfo p;

        auto rxInt = [](const QString& key){
            return QRegularExpression(
                QString(R"(%1\s*=\s*([+-]?\d+))").arg(QRegularExpression::escape(key)),
                QRegularExpression::MultilineOption
                );
        };
        auto rxNum = [](const QString& key){
            return QRegularExpression(
                QString(R"(%1\s*=\s*([+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?))").arg(QRegularExpression::escape(key)),
                QRegularExpression::MultilineOption
                );
        };

        auto rxStr = [](const QString& key){
            return QRegularExpression(
                QString(R"REGEX(%1\s*=\s*(?:'([^']*)'|"([^"]*)"))REGEX")
                    .arg(QRegularExpression::escape(key)),
                QRegularExpression::MultilineOption
                );
        };

        { auto m2 = rxInt("portnumber").match(args); if (m2.hasMatch()) p.portnumber = m2.captured(1).toInt(); }
        { auto m2 = rxNum("voltage").match(args);    if (m2.hasMatch()) p.voltage    = m2.captured(1).toDouble(); }
        { auto m2 = rxNum("port_Z0").match(args);    if (m2.hasMatch()) p.z0         = m2.captured(1).toDouble(); }

        { auto m2 = rxInt("source_layernum").match(args);
            if (m2.hasMatch()) { p.sourceLayer = m2.captured(1); p.sourceIsNumber = true; } }

        if (p.sourceLayer.isEmpty()) {
            auto m2 = rxStr("source_layername").match(args);
            if (m2.hasMatch()) { p.sourceLayer = m2.captured(1).isEmpty() ? m2.captured(2) : m2.captured(1); p.sourceIsNumber = false; }
        }

        { auto m2 = rxStr("from_layername").match(args);
            if (m2.hasMatch()) p.fromLayer = m2.captured(1).isEmpty() ? m2.captured(2) : m2.captured(1); }

        { auto m2 = rxStr("to_layername").match(args);
            if (m2.hasMatch()) p.toLayer = m2.captured(1).isEmpty() ? m2.captured(2) : m2.captured(1); }

        if (p.fromLayer.isEmpty() && p.toLayer.isEmpty()) {
            auto m2 = rxStr("target_layername").match(args);
            if (m2.hasMatch()) {
                const QString t = m2.captured(1).isEmpty() ? m2.captured(2) : m2.captured(1);
                p.toLayer = t;
            }
        }

        { auto m2 = rxStr("direction").match(args);
            if (m2.hasMatch()) p.direction = m2.captured(1).isEmpty() ? m2.captured(2) : m2.captured(1); }

        if (p.portnumber > 0)
            out.push_back(p);
    }

    return out;
}

/*!*******************************************************************************************************************
 * \brief Appends parsed ports as rows to the Ports table, creating and initializing layer combo boxes.
 *
 * The function fills numeric GDS layers and substrate names similarly to on_btnAddPort(), then applies
 * current name/number display mode via rebuildComboWithMapping(). It also respects defaults if some
 * parsed fields are missing in the script.
 *
 * \param ports Parsed port list to append.
 **********************************************************************************************************************/
void MainWindow::appendParsedPortsToTable(const QVector<PortInfo>& ports)
{
    if (ports.isEmpty())
        return;

    QList<int> gdsNums; gdsNums.reserve(m_layers.size());
    for (const auto& layer : m_layers) gdsNums.push_back(layer.first);
    std::sort(gdsNums.begin(), gdsNums.end());

    QStringList subNames = m_subLayers;
    subNames.removeDuplicates();
    std::sort(subNames.begin(), subNames.end(),
              [](const QString& a, const QString& b){ return QString::localeAwareCompare(a, b) < 0; });

    const bool namesMode = m_ui->cbSubLayerNames->isChecked();

    m_blockPortChanges = true;
    for (const PortInfo& p : ports) {
        const int row = m_ui->tblPorts->rowCount();
        m_ui->tblPorts->insertRow(row);

        m_ui->tblPorts->setItem(row, 0, new QTableWidgetItem(QString::number(p.portnumber)));
        m_ui->tblPorts->setItem(row, 1, new QTableWidgetItem(QString::number(p.voltage, 'g', 12)));
        m_ui->tblPorts->setItem(row, 2, new QTableWidgetItem(QString::number(p.z0, 'g', 12)));

        auto* sourceLayerBox = new QComboBox();
        auto* fromLayerBox   = new QComboBox();
        auto* toLayerBox     = new QComboBox();
        auto* directionBox   = new QComboBox();

        sourceLayerBox->addItem(QString());
        fromLayerBox->addItem(QString());
        toLayerBox->addItem(QString());

        for (int n : gdsNums) {
            const QString s = QString::number(n);
            sourceLayerBox->addItem(s);
            fromLayerBox->addItem(s);
            toLayerBox->addItem(s);
        }

        for (const QString& nm : subNames) {
            sourceLayerBox->addItem(nm);
            fromLayerBox->addItem(nm);
            toLayerBox->addItem(nm);
        }

        directionBox->addItems(QStringList() << "x" << "y" << "z" << "-x" << "-y" << "-z");

        QString dir = p.direction.toLower();
        directionBox->setCurrentText(p.direction.isEmpty() ? "z" : dir);

        const QString srcVal = p.sourceLayer.isEmpty()
                                   ? (gdsNums.isEmpty() ? QString() : QString::number(gdsNums.first()))
                                   : p.sourceLayer;
        const QString fromVal = p.fromLayer;
        const QString toVal   = p.toLayer;

        m_ui->tblPorts->setCellWidget(row, 3, sourceLayerBox);
        m_ui->tblPorts->setCellWidget(row, 4, fromLayerBox);
        m_ui->tblPorts->setCellWidget(row, 5, toLayerBox);
        m_ui->tblPorts->setCellWidget(row, 6, directionBox);

        rebuildComboWithMapping(sourceLayerBox, m_gdsToSubName, m_subNameToGds, namesMode);
        rebuildComboWithMapping(fromLayerBox,   m_gdsToSubName, m_subNameToGds, namesMode);
        rebuildComboWithMapping(toLayerBox,     m_gdsToSubName, m_subNameToGds, namesMode);

        // Set selection after rebuild so From/To (e.g. Metal5) are not dropped.
        auto setCombo = [](QComboBox *box, const QString &val) {
            if (!box || val.isEmpty())
                return;
            int idx = box->findText(val);
            if (idx < 0) {
                box->addItem(val);
                idx = box->findText(val);
            }
            if (idx >= 0)
                box->setCurrentIndex(idx);
        };
        setCombo(sourceLayerBox, srcVal);
        setCombo(fromLayerBox, fromVal);
        setCombo(toLayerBox, toVal);

        hookPortCombo(sourceLayerBox);
        hookPortCombo(fromLayerBox);
        hookPortCombo(toLayerBox);
        hookPortCombo(directionBox);
    }
    m_blockPortChanges = false;
}

/*!*******************************************************************************************************************
 * \brief Imports port definitions from the Python editor into the Ports table.
 *
 * Reads the current script from the editor, parses simulation_port(...) calls, and appends the
 * results to the table only when it is empty. Rebuilds the GDS<->substrate layer mapping first.
 * If "Use Substrate Layer Names" is enabled and checked, converts layer combo boxes to names
 * after import.
 *
 * - Returns immediately if the editor is empty.
 * - Returns immediately if the Ports table already has rows.
 * - Calls rebuildLayerMapping() before parsing.
 * - Uses parsePortsFromScript(script) and appendParsedPortsToTable(parsed).
 * - Optionally applies applySubLayerNamesToPorts(true) depending on the checkbox.
 *
 * \sa rebuildLayerMapping(), parsePortsFromScript(), appendParsedPortsToTable(), applySubLayerNamesToPorts()
 **********************************************************************************************************************/
void MainWindow::importPortsFromEditor()
{
    const QString script = m_ui->editRunPythonScript->toPlainText();
    if (script.isEmpty()) return;
    if (m_ui->tblPorts->rowCount() > 0) return;

    rebuildLayerMapping();
    const auto parsed = parsePortsFromScript(script);
    if (!parsed.isEmpty()) {
        appendParsedPortsToTable(parsed);
        if (m_ui->cbSubLayerNames->isEnabled() && m_ui->cbSubLayerNames->isChecked())
            applySubLayerNamesToPorts(true);
        refreshLayoutPreview();
    }
}

/*!*******************************************************************************************************************
 * \brief Generates and inserts the default Python simulation script into the editor.
 *
 * If the Python editor already contains code, the user is prompted whether to replace the
 * existing content. On confirmation, the editor is cleared and the default template is inserted.
 * The editor caret is moved to the beginning and the document is marked as modified.
 **********************************************************************************************************************/
void MainWindow::on_btnGenDefaultPython_clicked()
{
    generateDefaultModelScript(true);
}

/*!*******************************************************************************************************************
 * \brief Puts the default template of the current simulation tool into the Python editor.
 *
 * \param askReplace Ask before replacing code that is already in the editor.
 * \return True if the template was inserted.
 **********************************************************************************************************************/
bool MainWindow::generateDefaultModelScript(bool askReplace)
{
    const QString simKey = currentSimToolKey().toLower();

    QString defaultScript;
    if (simKey == QLatin1String("openems")) {
        defaultScript = createDefaultOpenemsScript();
    } else if (simKey == QLatin1String("palace")) {
        defaultScript = createDefaultPalaceScript();
    } else if (isElmerThermalKey(simKey)) {
        defaultScript = createDefaultElmerThermalScript();
    } else if (isElmerEmKey(simKey) || simKey == QLatin1String("elmer")) {
        defaultScript = createDefaultElmerEmScript();
    } else {
        defaultScript = createDefaultOpenemsScript();
    }

    if (defaultScript.isEmpty())
        return false;

    const bool hasExisting = !m_ui->editRunPythonScript->toPlainText().trimmed().isEmpty();
    if (askReplace && hasExisting) {
        const auto ret = QMessageBox::question(
            this,
            tr("Replace Existing Script"),
            tr("The Python script editor already contains code.\n\n"
               "Do you want to replace it with the default template?"),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No
            );
        if (ret != QMessageBox::Yes)
            return false;
    }

    m_ui->editRunPythonScript->clear();
    m_ui->editRunPythonScript->setPlainText(defaultScript);
    m_ui->editRunPythonScript->moveCursor(QTextCursor::Start);
    m_ui->editRunPythonScript->document()->setModified(true);

    importPortsFromEditor();
    updateSubLayerNamesAutoCheck();

    setStateChanged();
    return true;
}

/*!*******************************************************************************************************************
 * \brief Adds File → New with one entry per simulation tool (Elmer EM and Elmer Thermal separate).
 **********************************************************************************************************************/
void MainWindow::setupNewModelMenu()
{
    if (!m_ui->menuFile || m_newModelMenu)
        return;
    m_newModelMenu = new QMenu(tr("&New"), this);
    m_newModelMenu->setObjectName(QStringLiteral("menuNew"));
    const QList<QPair<QString, QString>> tools = {
        {QStringLiteral("openems"), tr("OpenEMS Model")},
        {QStringLiteral("palace"), tr("Palace Model")},
        {QStringLiteral("elmer_em"), tr("Elmer EM Model")},
        {QStringLiteral("elmer_thermal"), tr("Elmer Thermal Model")}};
    for (const auto &tool : tools) {
        QAction *a = m_newModelMenu->addAction(tool.second);
        a->setObjectName(QStringLiteral("actionNew_%1").arg(tool.first));
        a->setData(tool.first);
        a->setToolTip(tr("New model from the default %1 template").arg(tool.second));
        const QString key = tool.first;
        connect(a, &QAction::triggered, this, [this, key]() { newModel(key); });
    }
    m_ui->menuFile->insertMenu(m_ui->actionOpen_Python_Model, m_newModelMenu);
    updateNewModelActions();
    connect(m_ui->menuFile, &QMenu::aboutToShow, this, &MainWindow::updateConvertLooseModelAction);
    updateConvertLooseModelAction();
}

/*!*******************************************************************************************************************
 * \brief Enables the File → New entries of the simulation tools that are offered in the tool list.
 **********************************************************************************************************************/
void MainWindow::updateNewModelActions()
{
    if (!m_newModelMenu)
        return;
    for (QAction *a : m_newModelMenu->actions()) {
        const bool available = m_ui->cbxSimTool->isEnabled()
                && m_ui->cbxSimTool->findData(a->data()) >= 0;
        a->setEnabled(available);
        a->setStatusTip(available ? QString()
                                  : tr("Not configured: set the tool's path in Setup → Preferences."));
    }
}

/*!*******************************************************************************************************************
 * \brief Folder where the XML stackup file dialog starts.
 *
 * Preference STACKUP_DIR_OPENEMS (OpenEMS, FDTD stackups) or STACKUP_DIR_FEM (Palace, Elmer EM,
 * Elmer Thermal) when it is an existing folder; else the folder of the last stackup file used
 * (SubstrateDir); else the home folder.
 *
 * \return Start folder.
 **********************************************************************************************************************/
QString MainWindow::stackupDialogStartDir() const
{
    const QString prefKey = currentSimToolKey().toLower() == QLatin1String("openems")
            ? QStringLiteral("STACKUP_DIR_OPENEMS") : QStringLiteral("STACKUP_DIR_FEM");
    const QString configured = m_preferences.value(prefKey).toString().trimmed();
    if (!configured.isEmpty() && QFileInfo(configured).isDir())
        return configured;
    const QString last = m_sysSettings.value(QStringLiteral("SubstrateDir")).toString().trimmed();
    if (!last.isEmpty() && QDir(last).exists())
        return last;
    return QDir::homePath();
}

/*!*******************************************************************************************************************
 * \brief Clears the model inputs for a new model: GDS file and cells, stackup file and its view,
 *        stackup overrides, Ports and Thermal tables, and the layout preview.
 **********************************************************************************************************************/
void MainWindow::clearModelInputs()
{
    // New / open model: always rebuild the layout in Top2D (Iso3D is slow). Ctrl+S must not.
    m_layoutPreviewLoad2d = true;
    {
        QSignalBlocker blocker(m_ui->txtGdsFile);
        m_ui->txtGdsFile->clear();
    }
    setLineEditPalette(m_ui->txtGdsFile, QString());
    m_cells.clear();
    m_layers.clear();
    m_gdsTopCell.clear();
    {
        QSignalBlocker blocker(m_ui->cbxTopCell);
        m_ui->cbxTopCell->clear();
    }

    {
        QSignalBlocker blocker(m_ui->txtSubstrate);
        m_ui->txtSubstrate->clear();
    }
    setLineEditPalette(m_ui->txtSubstrate, QString());
    m_subLayers.clear();
    if (m_ui->substrateView)
        m_ui->substrateView->setSubstrate(Substrate());
    if (m_ui->lblStackupDescription) {
        m_ui->lblStackupDescription->clear();
        m_ui->lblStackupDescription->setVisible(false);
    }
    if (m_ui->tblStackupOverrides)
        m_ui->tblStackupOverrides->setRowCount(0);

    for (const QString &key : {QStringLiteral("GdsFile"), QStringLiteral("SubstrateFile"),
                               QStringLiteral("TopCell"), QStringLiteral("gds_cellname"),
                               QStringLiteral("cellname"), QStringLiteral("StackupVariableOverrides"),
                               m_modelGdsKey, m_modelXmlKey})
        if (!key.isEmpty())
            m_simSettings.remove(key);
    m_stackupOverrideExpressions.clear();
    m_modelGdsKey.clear();
    m_modelXmlKey.clear();

    m_ui->tblPorts->setRowCount(0);
    removeAllThermalObjectRows();

    m_gdsInfoCache = GdsFileInfo{};
    m_flatPolysKey.clear();
    m_flatPolys.clear();
    m_layoutPreviewKey.clear();

    rebuildLayerMapping();
    updateEditStackupButtonState();
    updateSubLayerNamesCheckboxState();
    refreshLayoutPreview();
    updateOutputPageVisibility();
}

/*!*******************************************************************************************************************
 * \brief File → New: selects a simulation tool, puts its default template into the editor and
 *        opens the Main page.
 *
 * The new model has no file yet, so the next Save asks where to store it (it never overwrites
 * the previously loaded model). GDS, stackup and ports are cleared (clearModelInputs).
 *
 * \param simKey Tool key: openems, palace, elmer_em or elmer_thermal.
 **********************************************************************************************************************/
void MainWindow::newModel(const QString &simKey)
{
    const int idx = m_ui->cbxSimTool->findData(simKey);
    if (idx < 0 || !m_ui->cbxSimTool->isEnabled()) {
        error(tr("This simulation tool is not configured. Set its path in Setup → Preferences."));
        return;
    }

    if (!confirmDiscardUnsavedModel(tr("New Model"), tr("Discard them and start a new model?")))
        return;

    // Same as choosing the tool in the list (Ports / Thermal page, keywords, boundaries, ...).
    m_ui->cbxSimTool->setCurrentIndex(idx);

    // No file yet: Save asks for a location instead of overwriting the previous model.
    m_ui->txtRunPythonScript->clear();
    m_simSettings.remove(QStringLiteral("RunPythonScript"));
    // A new model starts without the previous model's GDS, stackup, ports and simulation log.
    clearModelInputs();
    clearSimulationLog(false);

    if (!generateDefaultModelScript(false))
        return;

    showRunControlPage(QStringLiteral("Main"));
    info(tr("New %1 model from the default template. Save (Ctrl+S) asks where to store it.")
             .arg(m_ui->cbxSimTool->itemText(idx)), false);
}

/*!*******************************************************************************************************************
 * \brief Asks before the current model's unsaved changes (GUI or editor) are discarded.
 *
 * Nothing is asked when there is no model text. Test builds never ask.
 *
 * \param title    Dialog title.
 * \param question What happens on Yes, e.g. "Discard them and open another model?".
 * \return True to go on (nothing unsaved, or the user agreed).
 **********************************************************************************************************************/
bool MainWindow::confirmDiscardUnsavedModel(const QString &title, const QString &question)
{
#ifndef EMSTUDIO_TESTING
    const bool unsaved = isStateChanged() || m_ui->editRunPythonScript->document()->isModified();
    if (unsaved && !m_ui->editRunPythonScript->toPlainText().trimmed().isEmpty()) {
        const auto ret = QMessageBox::question(
            this, title,
            tr("The current model has unsaved changes.\n\n%1").arg(question),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        return ret == QMessageBox::Yes;
    }
#else
    Q_UNUSED(title);
    Q_UNUSED(question);
#endif
    return true;
}

/*!*******************************************************************************************************************
 * \brief Reads a UTF-8 encoded text file into a string.
 *
 * Opens the specified file in text mode, reads its full contents using UTF-8 encoding,
 * and returns the data via the output parameter. In case of failure, an error message
 * is reported and the function returns \c false.
 *
 * \param fileName Path to the text file to be read.
 * \param outText  Output string receiving the file contents.
 *
 * \return \c true on success, \c false if the file could not be opened or read.
 **********************************************************************************************************************/
bool MainWindow::readTextFileUtf8(const QString &fileName, QString &outText)
{
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        error(QString("Cannot open file:\n%1\n\nReason: %2").arg(fileName, file.errorString()));
        return false;
    }

    QTextStream ts(&file);
    ts.setCodec("UTF-8");
    outText = ts.readAll();
    return true;
}

/*!*******************************************************************************************************************
 * \brief Resolves the absolute path to a Python model template file.
 *
 * Resolution order:
 *  1) Preferences["MODEL_TEMPLATES_DIR"] (if set and contains the requested file)
 *  2) Application directory: "<app>/scripts/<templateFile>"
 *
 * \param templateFile File name under scripts/ (e.g. "palace_model.py", "openems_model.py").
 * \return Absolute path to the template file (may point to a non-existing file; caller should check/read).
 **********************************************************************************************************************/
QString MainWindow::resolveModelTemplatePath(const QString &templateFile) const
{
    const QString prefDir = m_preferences.value("MODEL_TEMPLATES_DIR").toString().trimmed();
    if (!prefDir.isEmpty()) {
        const QString p = QDir(prefDir).filePath(templateFile);
        if (QFileInfo(p).exists() && QFileInfo(p).isFile()) {
            return p;
        }
    }

    const QString appLoc = QCoreApplication::applicationDirPath();

    return QDir(appLoc).filePath(QStringLiteral("scripts/%1").arg(templateFile));
}

/*!*******************************************************************************************************************
 * \brief Resolves the absolute path to the KLayout helper Ruby macro.
 **********************************************************************************************************************/
QString MainWindow::resolveKlayoutShowGdsScript() const
{
    const QString appLoc = QCoreApplication::applicationDirPath();
    return QDir(appLoc).filePath(QStringLiteral("scripts/klayout_show_gds.rb"));
}

/*!*******************************************************************************************************************
 * \brief Absolute path to the KLayout batch GDS modify script next to the app.
 **********************************************************************************************************************/
QString MainWindow::resolveKlayoutModifyGdsScript() const
{
    const QString appLoc = QCoreApplication::applicationDirPath();
    const QString nextToApp = QDir(appLoc).filePath(QStringLiteral("scripts/klayout_modify_gds.py"));
    if (QFileInfo::exists(nextToApp))
        return nextToApp;
    // Dev tree: <repo>/build/../scripts
    const QString fromBuild = QDir(appLoc).absoluteFilePath(
        QStringLiteral("../scripts/klayout_modify_gds.py"));
    if (QFileInfo::exists(fromBuild))
        return QFileInfo(fromBuild).absoluteFilePath();
    return nextToApp;
}

/*!*******************************************************************************************************************
 * \brief Resolves a real klayout binary for batch -b (unwraps .bat launchers when possible).
 **********************************************************************************************************************/
QString MainWindow::resolveKlayoutBatchExe() const
{
    const QString raw = m_preferences.value(QStringLiteral("KLAYOUT_EXE")).toString();
    const QString configured = parseKlayoutExeOnly(raw);
    if (configured.isEmpty())
        return {};

    const QFileInfo fi(configured);
    const QString suffix = fi.suffix().toLower();
    const bool isLauncher = (suffix == QLatin1String("bat") || suffix == QLatin1String("cmd")
                             || suffix == QLatin1String("sh"));
    auto existsExe = [](const QString &p) {
        return !p.isEmpty() && QFileInfo::exists(p) && QFileInfo(p).isFile();
    };
    if (!isLauncher && existsExe(configured))
        return configured;

    const QStringList names = {
        QStringLiteral("klayout_app.exe"),
        QStringLiteral("klayout.exe"),
        QStringLiteral("klayout"),
    };
    if (isLauncher) {
        const QDir dir = fi.dir();
        for (const QString &n : names) {
            const QString cand = dir.filePath(n);
            if (existsExe(cand))
                return cand;
        }
    }
#ifdef Q_OS_WIN
    const QStringList fallbacks = {
        qEnvironmentVariable("APPDATA") + QStringLiteral("/KLayout/klayout_app.exe"),
        qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/KLayout/klayout_app.exe"),
        qEnvironmentVariable("ProgramFiles") + QStringLiteral("/KLayout/klayout_app.exe"),
    };
    for (const QString &p : fallbacks) {
        if (existsExe(p))
            return p;
    }
#endif
    const QString pathHit = QStandardPaths::findExecutable(QStringLiteral("klayout"));
    if (existsExe(pathHit))
        return pathHit;
    return configured; // last resort (may be .bat)
}

/*!*******************************************************************************************************************
 * \brief Runs \c klayout_modify_gds.py in KLayout batch mode and reloads the GDS.
 **********************************************************************************************************************/
QJsonObject MainWindow::modifyGdsViaKlayout(const QJsonObject &args)
{
    QJsonObject out;
    QString gds = args.value(QStringLiteral("gds")).toString().trimmed();
    if (gds.isEmpty() && m_ui)
        gds = m_ui->txtGdsFile->text().trimmed();
    if (gds.isEmpty() || !QFileInfo::exists(gds)) {
        out.insert(QStringLiteral("ok"), false);
        out.insert(QStringLiteral("error"),
                   QStringLiteral("GDS not set or missing — load_model / set_layout first"));
        return out;
    }

    QString cell = args.value(QStringLiteral("cell")).toString().trimmed();
    if (cell.isEmpty() && m_ui)
        cell = m_ui->cbxTopCell->currentText().trimmed();

    const QString script = resolveKlayoutModifyGdsScript();
    if (!QFileInfo::exists(script)) {
        out.insert(QStringLiteral("ok"), false);
        out.insert(QStringLiteral("error"),
                   QStringLiteral("Missing scripts/klayout_modify_gds.py next to EMStudio"));
        return out;
    }

    const QString klayout = resolveKlayoutBatchExe();
    if (klayout.isEmpty() || !QFileInfo::exists(klayout)) {
        out.insert(QStringLiteral("ok"), false);
        out.insert(QStringLiteral("error"),
                   QStringLiteral("KLayout not found — set Preferences → KLAYOUT_EXE"));
        return out;
    }

    const bool hasScale = args.contains(QStringLiteral("scale"));
    const bool hasDiam = args.contains(QStringLiteral("current_diameter_um"))
            && args.contains(QStringLiteral("diameter_delta_um"));
    const bool hasShift = args.contains(QStringLiteral("dx_um"))
            || args.contains(QStringLiteral("dy_um"));
    if (!hasScale && !hasDiam && !hasShift) {
        out.insert(QStringLiteral("ok"), false);
        out.insert(QStringLiteral("error"),
                   QStringLiteral("Need scale, or current_diameter_um+diameter_delta_um, or dx_um/dy_um"));
        return out;
    }

    QStringList rd;
    rd << QStringLiteral("-rd") << QStringLiteral("input=%1").arg(QDir::toNativeSeparators(gds));
    if (!cell.isEmpty())
        rd << QStringLiteral("-rd") << QStringLiteral("cell=%1").arg(cell);
    if (hasScale)
        rd << QStringLiteral("-rd")
           << QStringLiteral("scale=%1").arg(args.value(QStringLiteral("scale")).toDouble(), 0, 'g', 12);
    if (hasDiam) {
        rd << QStringLiteral("-rd")
           << QStringLiteral("current_diameter_um=%1")
                  .arg(args.value(QStringLiteral("current_diameter_um")).toDouble(), 0, 'g', 12);
        rd << QStringLiteral("-rd")
           << QStringLiteral("diameter_delta_um=%1")
                  .arg(args.value(QStringLiteral("diameter_delta_um")).toDouble(), 0, 'g', 12);
    }
    if (args.contains(QStringLiteral("dx_um")))
        rd << QStringLiteral("-rd")
           << QStringLiteral("dx_um=%1").arg(args.value(QStringLiteral("dx_um")).toDouble(), 0, 'g', 12);
    if (args.contains(QStringLiteral("dy_um")))
        rd << QStringLiteral("-rd")
           << QStringLiteral("dy_um=%1").arg(args.value(QStringLiteral("dy_um")).toDouble(), 0, 'g', 12);
    rd << QStringLiteral("-rd") << QStringLiteral("flatten=1");

    QStringList argsKl;
    argsKl << QStringLiteral("-b")
           << QStringLiteral("-r") << QDir::toNativeSeparators(script)
           << rd;

    QProcess proc;
    proc.setProgram(klayout);
    proc.setArguments(argsKl);
    proc.setWorkingDirectory(QFileInfo(gds).absolutePath());
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start();
    if (!proc.waitForStarted(8000)) {
        out.insert(QStringLiteral("ok"), false);
        out.insert(QStringLiteral("error"),
                   QStringLiteral("Failed to start KLayout batch:\n%1").arg(klayout));
        return out;
    }
    // Geometry scripts are usually fast; avoid hanging the UI forever.
    if (!proc.waitForFinished(120000)) {
        proc.kill();
        proc.waitForFinished(2000);
        out.insert(QStringLiteral("ok"), false);
        out.insert(QStringLiteral("error"), QStringLiteral("KLayout modify timed out (120s)"));
        return out;
    }

    const QString log = QString::fromUtf8(proc.readAll()).trimmed();
    const int code = proc.exitCode();
    const QString bak = gds + QStringLiteral(".bak");
    if (code != 0 || !log.contains(QLatin1String("OK:"))) {
        out.insert(QStringLiteral("ok"), false);
        out.insert(QStringLiteral("error"),
                   log.isEmpty() ? QStringLiteral("KLayout modify failed (exit %1)").arg(code)
                                 : log.right(800));
        out.insert(QStringLiteral("exit_code"), code);
        return out;
    }

    // Reload into EMStudio layout preview
    setGdsFile(gds);
    m_simSettings[QStringLiteral("GdsFile")] = gds;
    if (!cell.isEmpty()) {
        m_simSettings[QStringLiteral("TopCell")] = cell;
        setTopCell(cell);
    }
    refreshLayoutPreview();
    updateSubLayerNamesCheckboxState();
    setStateChanged();

    out.insert(QStringLiteral("ok"), true);
    out.insert(QStringLiteral("gds"), gds);
    out.insert(QStringLiteral("bak"), QFileInfo::exists(bak) ? bak : QString());
    out.insert(QStringLiteral("cell"), cell);
    out.insert(QStringLiteral("log"), log.right(600));
    out.insert(QStringLiteral("note"),
               QStringLiteral("Uniform XY scale about bbox centre (after flatten). "
                              "Original kept as .gds.bak if it did not already exist."));
    return out;
}

/*!*******************************************************************************************************************
 * \brief Creates the default Palace/Gmsh Python simulation script.
 *
 * Loads the Palace Python model template from the application scripts directory,
 * substitutes project-specific parameters (GDS file, substrate XML file, top cell name),
 * and parses the resulting script to rebuild simulation settings in the UI.
 *
 * \return Fully expanded Python simulation script, or an empty string on failure.
 **********************************************************************************************************************/
QString MainWindow::createDefaultPalaceScript()
{
    const QString templatePath = resolveModelTemplatePath(QStringLiteral("palace_model.py"));

    QString templateText;
    if (!readTextFileUtf8(templatePath, templateText)) {
        return QString();
    }

    QString script = QString::fromUtf8("%1").arg(templateText);
    PythonParser::Result parseResult = PythonParser::parseSettingsFromText(script);
    if (parseResult.ok) {
        m_curPythonData = parseResult;
        const QString simKeyLower = QStringLiteral("palace");
        applySimSettingsToScript(script, simKeyLower);
        applyGdsAndXmlPaths(script, simKeyLower);
        applyBoundaries(script, true);
        PythonParser::Result finalResult = PythonParser::parseSettingsFromText(script);
        if (finalResult.ok) {
            m_curPythonData = finalResult;
            const auto tips = mergeTipsPreferModel(finalResult.settingTips, m_keywordTips);
            rebuildSimulationSettingsFromPalace(finalResult.settings, tips, finalResult.topLevel);
        }
    }

    return script;
}

QString MainWindow::createDefaultElmerEmScript()
{
    const QString templatePath = resolveModelTemplatePath(QStringLiteral("elmer_model.py"));

    QString templateText;
    if (!readTextFileUtf8(templatePath, templateText))
        return QString();

    QString script = templateText;
    PythonParser::Result parseResult = PythonParser::parseSettingsFromText(script);
    if (parseResult.ok) {
        m_curPythonData = parseResult;
        const QString simKeyLower = QStringLiteral("elmer_em");
        applySimSettingsToScript(script, simKeyLower);
        applyGdsAndXmlPaths(script, simKeyLower);
        applyBoundaries(script, true);
        PythonParser::Result finalResult = PythonParser::parseSettingsFromText(script);
        if (finalResult.ok) {
            m_curPythonData = finalResult;
            const auto tips = mergeTipsPreferModel(finalResult.settingTips, m_keywordTips);
            rebuildSimulationSettingsFromPalace(finalResult.settings, tips, finalResult.topLevel);
        }
    }
    return script;
}

QString MainWindow::createDefaultElmerThermalScript()
{
    const QString templatePath = resolveModelTemplatePath(QStringLiteral("elmer_thermal_model.py"));

    QString templateText;
    if (!readTextFileUtf8(templatePath, templateText))
        return QString();

    QString script = templateText;
    PythonParser::Result parseResult = PythonParser::parseSettingsFromText(script);
    if (parseResult.ok)
        m_curPythonData = parseResult;
    applySimSettingsToScript(script, QStringLiteral("elmer_thermal"));
    applyGdsAndXmlPaths(script, QStringLiteral("elmer_thermal"));

    // Same as Elmer EM: show the template's settings in the grid right away.
    PythonParser::Result finalResult = PythonParser::parseSettingsFromText(script);
    if (finalResult.ok) {
        m_curPythonData = finalResult;
        const auto tips = mergeTipsPreferModel(finalResult.settingTips, m_keywordTips);
        rebuildSimulationSettingsFromPalace(finalResult.settings, tips, finalResult.topLevel);
    }
    return script;
}

/*!*******************************************************************************************************************
 * \brief Creates the default OpenEMS Python simulation script.
 *
 * Loads the OpenEMS Python model template from the application scripts directory,
 * substitutes project-specific parameters (GDS file, substrate XML file, top cell name),
 * and parses the resulting script to rebuild simulation settings in the UI.
 *
 * \return Fully expanded Python simulation script, or an empty string on failure.
 **********************************************************************************************************************/
QString MainWindow::createDefaultOpenemsScript()
{
    const QString templatePath = resolveModelTemplatePath(QStringLiteral("openems_model.py"));

    QString templateText;
    if (!readTextFileUtf8(templatePath, templateText))
        return QString();

    QString script = QString::fromUtf8("%1").arg(templateText);

    PythonParser::Result parseResult = PythonParser::parseSettingsFromText(script);
    if (parseResult.ok) {
        m_curPythonData = parseResult;

        const QString simKeyLower = QStringLiteral("openems");

        applySimSettingsToScript(script, simKeyLower);
        applyGdsAndXmlPaths(script, simKeyLower);

        PythonParser::Result finalResult = PythonParser::parseSettingsFromText(script);
        if (finalResult.ok) {
            m_curPythonData = finalResult;
            const auto tips = mergeTipsPreferModel(finalResult.settingTips, m_keywordTips);
            rebuildSimulationSettingsFromPalace(finalResult.settings, tips, finalResult.topLevel);
        }
    }

    return script;
}

/*!*******************************************************************************************************************
 * \brief Connects a QComboBox within the Ports table to mark the simulation state as changed when edited.
 *
 * This helper function ensures that any modification of a port’s layer or direction selection
 * automatically updates the application state. It connects both the index-change and text-change
 * signals of the combo box to MainWindow::setStateChanged(), while respecting the
 * m_blockPortChanges guard to prevent unwanted triggers during table initialization.
 *
 * \param box Pointer to the QComboBox that should be monitored for user edits.
 **********************************************************************************************************************/
void MainWindow::hookPortCombo(QComboBox* box)
{
    if (!box) return;
    connect(box, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int){
                if (m_blockPortChanges) return;
                setStateChanged();
                pullPortsTableIntoMarkup();
                refreshLayoutPreview();
            });
    connect(box, &QComboBox::editTextChanged, this,
            [this](const QString&){
                if (m_blockPortChanges) return;
                setStateChanged();
                pullPortsTableIntoMarkup();
                refreshLayoutPreview();
            });
}

/*!*******************************************************************************************************************
 * \brief Handles selection changes in the "Simulation Tool" combo box.
 *
 * Persists the selected index into \c m_simSettings under "SIMULATION_TOOL_INDEX".
 * Also stores a stable key identifier ("openems"/"palace") as "SIMULATION_TOOL_KEY"
 * for robust restoration even if item order changes. Placeholder selections are ignored.
 *
 * \param index Newly selected index in \c cbxSimTool.
 **********************************************************************************************************************/
void MainWindow::on_cbxSimTool_currentIndexChanged(int index)
{
    if (index < 0 || !m_ui->cbxSimTool->isEnabled())
        return;

    const QString key  = m_ui->cbxSimTool->itemData(index).toString();
    if (key.isEmpty())
        return;

    m_simToolBeforeSwitch = normalizeSimToolKey(m_preferences.value("SIMULATION_TOOL_KEY").toString());
    m_preferences["SIMULATION_TOOL_INDEX"] = index;
    m_preferences["SIMULATION_TOOL_KEY"]   = normalizeSimToolKey(key);

    refreshKeywordTipsForCurrentTool();
    // fdump: checkbox for Elmer EM, list of frequencies otherwise.
    retypeToolDependentSettings();

    updateBoundaryOptionsForCurrentTool();
    updateExcitationUiForCurrentTool();
    syncResultsViewerHostPython();
    if (m_ui && m_ui->layoutView) {
        m_ui->layoutView->setFieldProbeThermal(isElmerThermalKey(key));
        // Other tool = other result layout: re-list on the next (debounced) export.
        if (m_ui->layoutView->isFieldMode())
            scheduleFieldOverlayRefresh(true);
    }
}

/*!*******************************************************************************************************************
 * \brief Opens a Python model via a file dialog.
 *
 * Displays a file selection dialog, remembers the last used directory in
 * \c m_preferences under "PALACE_MODEL_DIR", and if the user selects a file,
 * forwards the file path to loadPythonModel() for parsing, tool detection, and loading.
 **********************************************************************************************************************/
void MainWindow::on_actionOpen_Python_Model_triggered()
{
    const QString lastDir  = m_preferences.value("PALACE_MODEL_DIR").toString();
    const QString startDir = lastDir.isEmpty() ? QDir::homePath() : lastDir;

    const QString fileName = QFileDialog::getOpenFileName(
        this,
        tr("Load Python Model"),
        startDir,
        tr("Python files (*.py);;All files (*.*)"));

    if (fileName.isEmpty())
        return;
    if (!confirmDiscardUnsavedModel(tr("Open Model"), tr("Discard them and open %1?")
                                        .arg(QFileInfo(fileName).fileName())))
        return;

    if (!loadPythonModel(fileName))
        return;
    addRecentPythonModel(fileName);
    setStateSaved();
}

/*!*******************************************************************************************************************
 * \brief Loads a Palace/OpenEMS Python model from the given file path.
 *
 * Reads the Python script, detects the model type, parses Palace settings,
 * updates simulation parameters, GDS and substrate paths, port table,
 * run directory, and loads the script into the Python editor.
 *
 * This function performs the full model import without opening any dialogs.
 * Used by the Open Python Model action, recent files, and startup restore.
 *
 * The file is read and parsed before anything changes: a file that can't be read leaves the previous model
 * as it was (title, path, log). Otherwise the previous model's inputs are cleared first (as File > New does),
 * since Save and the editor sync write the GUI state into the script: a GDS path, top cell, stackup
 * override or port of the previous model would land in this one.
 *
 * \param fileName Absolute path to the Python model file (.py) to load.
 * \return True when the model was loaded.
 **********************************************************************************************************************/
bool MainWindow::loadPythonModel(const QString &fileName)
{
    if (fileName.isEmpty())
        return false;

    const QFileInfo fi(fileName);

    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        error(QString("Cannot open file %1").arg(fileName));
        return false;
    }

    const QString textRaw = QString::fromUtf8(file.readAll());
    file.close();

    // Parse from disk, then override start_simulation in memory (editor keeps forced False).
    PythonParser::Result res = PythonParser::parseSettingsFromText(textRaw, fi.absolutePath(),
                                                                   fi.completeBaseName());
    if (!res.ok) {
        error(tr("Failed to parse Python model file:\n%1").arg(res.error));
        return false;
    }

    QString simKey = detectPythonModelSimKey(textRaw, &res);
    if (simKey == QLatin1String("unknown"))
        simKey = QStringLiteral("palace");

    // gds2palace 0.9.0 replaced filled_metals by conductor_model: with that version, show and save the new
    // key (the file on disk changes only on Save). Older versions don't know conductor_model.
    QString textMigrated = textRaw;
    QString filledMetalsNote;
    if (simKey != QLatin1String("openems") && migrateFilledMetals(textMigrated) > 0) {
        QString version;
        if (supportsConductorModel(simKey, fi.absolutePath(), &version, true)) {
            res = PythonParser::parseSettingsFromText(textMigrated, fi.absolutePath(), fi.completeBaseName());
            filledMetalsNote = tr("filled_metals is shown as conductor_model (gds2palace %1; True = 'solve_inside', "
                                  "False = 'surface'). Save writes conductor_model.")
                                   .arg(version);
        } else {
            textMigrated = textRaw;
            filledMetalsNote = version.isEmpty()
                ? tr("filled_metals is kept: no gds2palace found to check for conductor_model (needs 0.9.0).")
                : tr("filled_metals is kept: gds2palace %1 has no conductor_model (needs 0.9.0).").arg(version);
        }
    }
    if (!res.ok) {
        error(tr("Failed to parse Python model file:\n%1").arg(res.error));
        return false;
    }

    // From here on the new model replaces the previous one. The preview is built once, when GDS, stackup
    // and ports are in: earlier builds would show the port markers without their Ports rows ("not mapped").
    LayoutPreviewHold previewHold(this);
    clearModelInputs();
    m_simSettings.remove(QStringLiteral("RunDir"));

    // Restore last run log for this model if present; otherwise clear.
    loadSimulationLogFromDisk(fileName);

    m_preferences["PALACE_MODEL_DIR"]  = fi.absolutePath();
    m_preferences["PALACE_MODEL_FILE"] = fileName;

    QString text = textMigrated;
    forceStartSimulationOff(text);
    if (!filledMetalsNote.isEmpty())
        info(filledMetalsNote, false);

    loadVariableOverridesFromScript(text);

    if (res.settings.contains(QStringLiteral("start_simulation")))
        res.settings.insert(QStringLiteral("start_simulation"), false);
    if (res.topLevel.contains(QStringLiteral("start_simulation")))
        res.topLevel.insert(QStringLiteral("start_simulation"), false);

    m_curPythonData = res;

    selectSimToolByKey(simKey);

    if (isElmerThermalKey(simKey))
        ensureThermalTableInitializedFromScript(text);

    if (isElmerFamilyKey(simKey) && !elmerSolverConfigured()) {
#ifndef EMSTUDIO_TESTING
        warnElmerSolverNotConfigured(simKey);
#else
        info(tr("Elmer model imported, but ELMER_SOLVER_PATH is not configured."), false);
#endif
    }

    const auto tips = mergeTipsPreferModel(res.settingTips, m_keywordTips);
    rebuildSimulationSettingsFromPalace(res.settings, tips, res.topLevel);

    if (m_simSettings.contains(QStringLiteral("start_simulation")))
        m_simSettings.insert(QStringLiteral("start_simulation"), false);

    const QDir modelDir(fi.absolutePath());

    m_modelGdsKey.clear();
    m_modelXmlKey.clear();

    // Layout File UI: prefer layout_room (ROOM source); solvers use gds_filename companion GDS.
    QString layoutUiPath;
    if (!res.layoutRoomFilename.isEmpty()) {
        layoutUiPath = resolveModelInputFile(res.layoutRoomFilename, modelDir);
    } else if (!res.gdsFilename.isEmpty()) {
        layoutUiPath = resolveModelInputFile(res.gdsFilename, modelDir);
    }

    if (!layoutUiPath.isEmpty())
    {
        // Reading the new GDS still sees the previous model's cell; its "not found" note would be
        // misleading. The model's own cell is set below (and reported there if it is missing).
        m_importingModelGds = true;
        m_ui->txtGdsFile->setText(layoutUiPath);
        m_importingModelGds = false;

        m_modelGdsKey = !res.gdsSettingKey.isEmpty() ? res.gdsSettingKey
                        : !res.gdsLegacyVar.isEmpty()  ? res.gdsLegacyVar
                                                      : QStringLiteral("GdsFile");

        m_simSettings[m_modelGdsKey] = layoutUiPath;
        m_simSettings[QStringLiteral("GdsFile")] = layoutUiPath; // canonical UI Layout File path
        m_sysSettings["GdsDir"] = QFileInfo(layoutUiPath).absolutePath();
    }

    // Top cell: the one the model's read_gds() uses, else the GDS top cell (what gds2palace /
    // gds2openEMS load then). Never keep the previous model's selection.
    {
        const QString wanted = res.getCellName().trimmed();
        // m_cells / m_gdsTopCell describe this model's GDS only if the model names one.
        const bool gdsFromModel = !res.gdsFilename.isEmpty();
        // A cell the GDS doesn't have: gds2palace / gds2openEMS load the top cell, so the dropdown
        // shows that (no log note on import; Save writes it into the script).
        const QString cellName = m_cells.contains(wanted) ? wanted
                               : (gdsFromModel ? m_gdsTopCell : QString());
        const int idx = cellName.isEmpty() ? -1 : m_ui->cbxTopCell->findText(cellName);
        if (idx >= 0) {
            m_ui->cbxTopCell->setCurrentIndex(idx);
            m_simSettings[QStringLiteral("gds_cellname")] = cellName;
            m_simSettings[QStringLiteral("cellname")] = cellName;
            m_simSettings[QStringLiteral("TopCell")] = cellName;
        }
    }

    if (!res.xmlFilename.isEmpty())
    {
        const QString subPath = resolveModelInputFile(res.xmlFilename, modelDir);

        m_ui->txtSubstrate->setText(subPath);

        m_modelXmlKey = !res.xmlSettingKey.isEmpty() ? res.xmlSettingKey
                        : !res.xmlLegacyVar.isEmpty()  ? res.xmlLegacyVar
                                                      : QStringLiteral("SubstrateFile");

        m_simSettings[m_modelXmlKey] = subPath;
        m_simSettings[QStringLiteral("SubstrateFile")] = subPath; // keep canonical for existing code
        m_sysSettings["SubstrateDir"] = QFileInfo(subPath).absolutePath();
    }

    updateSubLayerNamesCheckboxState();

    {
        QSignalBlocker blocker(m_ui->editRunPythonScript);
        m_ui->editRunPythonScript->setPlainText(text);
        m_ui->editRunPythonScript->document()->setModified(false);
    }

    m_ui->txtRunPythonScript->setText(fileName);
    m_simSettings["RunPythonScript"] = fileName;

    m_ui->tblPorts->setRowCount(0);
    importPortsFromEditor();
    updateSubLayerNamesAutoCheck();
    // The GDS was set before the editor held this script: rebuild with its datatypes (purposelist).
    refreshLayoutPreviewIfPurposesChanged();

    if (!res.simPath.isEmpty())
    {
        QString runDir = res.simPath;
        if (QFileInfo(runDir).isRelative())
            runDir = modelDir.filePath(runDir);

        m_simSettings["RunDir"] = fi.absolutePath();
    }

    setStateSaved();
    previewHold.release();

    // Results tab must follow the newly loaded model (not keep the previous run folder).
    updateResultsViewerFromModel(true);
    refreshOutputPage();
    return true;
}

/*!*******************************************************************************************************************
 * \brief Ensures that a valid Python model file path exists, invoking "Save As" if necessary.
 *
 * If \a forceDialog is false and a script path is already set, the function returns immediately.
 * Otherwise it prepares a suggested directory and file name, runs a Save As dialog, validates the
 * selected folder against simulation-specific requirements, and on success stores the path in UI
 * and preferences.
 *
 * \param forceDialog If true, always opens the Save As dialog even if a path is already present.
 * \return True if a valid Python script path is available after the call; false if the user cancels.
 **********************************************************************************************************************/
bool MainWindow::ensurePythonScriptPathBySaveAs(bool forceDialog)
{
    const QString currentPath = currentPythonScriptPath().trimmed();
    if (!forceDialog && !currentPath.isEmpty())
        return true;

    QString startDir;
    QString suggestedName;
    initSaveAsSuggestion(currentPath, startDir, suggestedName);

    const QString simKey = currentSimToolKey().toLower();

    while (true) {
        QString chosenPath = showPythonModelSaveAsDialog(startDir, suggestedName);
        if (chosenPath.isEmpty())
            return false;

        chosenPath = ensurePySuffix(chosenPath);

        QString missingFolder;
        if (!validateRequiredFolderForSim(QFileInfo(chosenPath).absolutePath(), simKey, &missingFolder)) {
            const RequiredFolderDecision decision =
                askMissingFolderDecision(simKey, missingFolder);

            if (decision == RequiredFolderDecision::ChooseAnotherDir) {
                startDir = QFileInfo(chosenPath).absolutePath();
                suggestedName = QFileInfo(chosenPath).fileName();
                continue;
            }
            if (decision == RequiredFolderDecision::Cancel)
                return false;
            // SaveAnyway -> continue saving
        }

        commitChosenPythonModelPath(chosenPath);
        return true;
    }
}

/*!*******************************************************************************************************************
 * \brief Returns the current Python script path from the UI (trimmed).
 * \return Current script path string (may be empty).
 **********************************************************************************************************************/
QString MainWindow::currentPythonScriptPath() const
{
    return m_ui->txtRunPythonScript ? m_ui->txtRunPythonScript->text().trimmed() : QString();
}

/*!*******************************************************************************************************************
 * \brief Initializes the starting directory and suggested file name for "Save Python Model As".
 *
 * The function chooses a sensible folder and filename suggestion based on:
 *  - current script path (if present),
 *  - last saved model path from preferences,
 *  - GDS file location (if present),
 *  - top cell name (if available),
 *  - otherwise falls back to the user home directory and "model.py".
 *
 * \param currentPath    Current script path from UI (may be empty).
 * \param[out] startDir  Output directory used as dialog стартовая папка.
 * \param[out] suggestedName Output file name suggestion (e.g. "<TopCell>.py" or "model.py").
 **********************************************************************************************************************/
void MainWindow::initSaveAsSuggestion(const QString &currentPath,
                                      QString &startDir,
                                      QString &suggestedName) const
{
    const QString prefPath = m_preferences.value("PALACE_MODEL_FILE").toString().trimmed();

    if (!currentPath.isEmpty()) {
        const QFileInfo cfi(currentPath);
        startDir = cfi.absolutePath();
        suggestedName = cfi.fileName();
        return;
    }

    // Prefer directory from GDS if possible, otherwise from prefPath, otherwise home.
    startDir = bestDefaultModelDirectory(prefPath);

    const QString topCell = bestTopCellName();
    if (!topCell.isEmpty()) {
        suggestedName = topCell + QStringLiteral(".py");
        return;
    }

    if (!prefPath.isEmpty()) {
        suggestedName = QFileInfo(prefPath).fileName();
        if (suggestedName.isEmpty())
            suggestedName = QStringLiteral("model.py");
        return;
    }

    suggestedName = QStringLiteral("model.py");
}

/*!*******************************************************************************************************************
 * \brief Chooses the best default directory for saving a Python model.
 *
 * Prefers the directory of an existing GDS file (if set), otherwise falls back to the directory of
 * \a prefPath (if non-empty), and finally to the user's home directory.
 *
 * \param prefPath Preference-stored model file path (may be empty).
 * \return Directory path to use as Save As dialog start directory.
 **********************************************************************************************************************/
QString MainWindow::bestDefaultModelDirectory(const QString &prefPath) const
{
    QString gdsPath;
    if (m_ui->txtGdsFile)
        gdsPath = m_ui->txtGdsFile->text().trimmed();

    if (!gdsPath.isEmpty() && QFileInfo::exists(gdsPath))
        return QFileInfo(gdsPath).absolutePath();

    if (!prefPath.isEmpty())
        return QFileInfo(prefPath).absolutePath();

    return QDir::homePath();
}

/*!*******************************************************************************************************************
 * \brief Returns the best available top cell name for file name suggestion.
 *
 * Uses m_simSettings["TopCell"] if set; otherwise falls back to the UI top cell combo box.
 *
 * \return Top cell name or empty string if none is available.
 **********************************************************************************************************************/
QString MainWindow::bestTopCellName() const
{
    QString topCell = m_simSettings.value("TopCell").toString().trimmed();
    if (topCell.isEmpty() && m_ui->cbxTopCell)
        topCell = m_ui->cbxTopCell->currentText().trimmed();
    return topCell;
}

/*!*******************************************************************************************************************
 * \brief Shows the "Save Python Model As" dialog.
 *
 * Builds the default dialog path from \a startDir and \a suggestedName and opens QFileDialog::getSaveFileName().
 *
 * \param startDir Starting directory for the dialog.
 * \param suggestedName Suggested file name to prefill.
 * \return Selected path or empty string if the user cancels.
 **********************************************************************************************************************/
QString MainWindow::showPythonModelSaveAsDialog(const QString &startDir,
                                                const QString &suggestedName) const
{
    const QString defaultPath = QDir(startDir).filePath(suggestedName);

    return QFileDialog::getSaveFileName(
        const_cast<MainWindow*>(this),
        tr("Save Python Model As"),
        defaultPath,
        tr("Python Files (*.py);;All Files (*)"));
}

/*!*******************************************************************************************************************
 * \brief Ensures that the given path has a ".py" suffix.
 *
 * If the user provided a file name without extension, ".py" is appended.
 *
 * \param path Chosen file path.
 * \return Path with ".py" extension enforced.
 **********************************************************************************************************************/
QString MainWindow::ensurePySuffix(QString path) const
{
    QFileInfo fi(path);
    if (fi.suffix().isEmpty())
        path += QStringLiteral(".py");
    return path;
}

/*!*******************************************************************************************************************
 * \brief Returns the required folder name for a given simulation backend key.
 *
 * OpenEMS: a script that imports the local \c modules copy needs that folder next to it, unless it
 * prefers an installed \c gds2openEMS and the OpenEMS Python has it (see validateRequiredFolderForSim).
 * Palace / Elmer use \c gds2palace as an installed Python module — no local copy required.
 *
 * \param simKeyLower Simulation key in lower case ("openems" / "palace").
 * \return Required folder name or empty string if no requirement applies.
 **********************************************************************************************************************/
QString MainWindow::requiredFolderForSim(const QString &simKeyLower) const
{
    if (simKeyLower == QLatin1String("openems"))
        return QStringLiteral("modules");
    return QString();
}

/*!*******************************************************************************************************************
 * \brief Validates that a directory contains simulation-specific required subfolder (if any).
 *
 * \param dirPath       Directory chosen by the user for saving the model.
 * \param simKeyLower   Simulation key in lower case ("openems"/"palace").
 * \param[out] missingName Receives the required folder name if missing.
 *
 * \return True if the directory is acceptable; false if a required folder is missing.
 **********************************************************************************************************************/
bool MainWindow::validateRequiredFolderForSim(const QString &dirPath,
                                              const QString &simKeyLower,
                                              QString *missingName) const
{
    const QString need = requiredFolderForSim(simKeyLower);
    if (need.isEmpty())
        return true;

    if (simKeyLower == QLatin1String("openems")) {
        // The template tries an installed gds2openEMS first and falls back to 'modules'.
        const QString script = m_ui->editRunPythonScript->toPlainText();
        static const QRegularExpression rePackage(
            QStringLiteral(R"((?m)^[ \t]*(?:from[ \t]+gds2openEMS[ \t]+import|import[ \t]+gds2openEMS\b))"));
        static const QRegularExpression reModules(
            QStringLiteral(R"((?m)^[ \t]*(?:from[ \t]+modules[ \t.]|import[ \t]+modules\b))"));
        const bool usesPackage = rePackage.match(script).hasMatch();
        const bool usesModules = reModules.match(script).hasMatch();
        if (usesPackage && !usesModules)
            return true;  // no local copy involved; the run reports a missing package
        if (usesPackage && pythonHasModule(m_preferences.value(QStringLiteral("Python Path")).toString(),
                                           QStringLiteral("gds2openEMS")))
            return true;
    }

    const bool ok = QDir(QDir(dirPath).filePath(need)).exists();
    if (!ok && missingName)
        *missingName = need;
    return ok;
}

/*!*******************************************************************************************************************
 * \brief True if \a python can import \a module (importlib.util.find_spec), cached per interpreter.
 *
 * \param python Interpreter path (e.g. preference "Python Path"); empty gives false.
 * \param module Top-level module name.
 * \return Whether the module is installed for that interpreter.
 **********************************************************************************************************************/
bool MainWindow::pythonHasModule(const QString &python, const QString &module) const
{
    const QString exe = python.trimmed();
    if (exe.isEmpty())
        return false;
    const QString key = exe + QLatin1Char('|') + module;
    const auto cached = m_pythonModuleCache.constFind(key);
    if (cached != m_pythonModuleCache.cend())
        return cached.value();

    QProcess p;
    p.start(exe, {QStringLiteral("-c"),
                  QStringLiteral("import importlib.util, sys; "
                                 "sys.exit(0 if importlib.util.find_spec('%1') else 1)").arg(module)});
    const bool ok = p.waitForFinished(8000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    if (p.state() != QProcess::NotRunning) {
        p.kill();
        p.waitForFinished(1000);
    }
    m_pythonModuleCache.insert(key, ok);
    return ok;
}

/*!*******************************************************************************************************************
 * \brief Asks the user what to do if the selected directory misses required simulation modules folder.
 *
 * \param simKeyLower Simulation key in lower case ("openems"/"palace").
 * \param missingFolder Required folder name that is missing in the selected directory.
 * \return User decision: choose another directory, save anyway, or cancel.
 **********************************************************************************************************************/
MainWindow::RequiredFolderDecision
MainWindow::askMissingFolderDecision(const QString &simKeyLower,
                                     const QString &missingFolder) const
{
    const QString simName =
        (simKeyLower == QLatin1String("openems")) ? QStringLiteral("OpenEMS") :
            (simKeyLower == QLatin1String("palace"))  ? QStringLiteral("Palace")  :
            isElmerThermalKey(simKeyLower) ? QStringLiteral("Elmer Thermal") :
            isElmerFamilyKey(simKeyLower) ? QStringLiteral("Elmer EM") :
            simKeyLower;

    QMessageBox msg(const_cast<MainWindow*>(this));
    msg.setIcon(QMessageBox::Warning);
    msg.setWindowTitle(tr("Missing simulation modules"));
    msg.setText(tr("The selected folder does not contain the required '%1' directory for %2.")
                    .arg(missingFolder, simName));
    msg.setInformativeText(simKeyLower == QLatin1String("openems")
        ? tr("Install gds2openEMS in the OpenEMS Python (pip install gds2openEMS), choose another "
             "folder, or save here anyway.")
        : tr("Choose another folder, or save here anyway."));

    QPushButton *btnChoose = msg.addButton(tr("Choose another directory"), QMessageBox::AcceptRole);
    QPushButton *btnSave   = msg.addButton(tr("Save here anyway"), QMessageBox::DestructiveRole);
    QPushButton *btnCancel = msg.addButton(QMessageBox::Cancel);

    msg.exec();

    if (msg.clickedButton() == btnChoose) return RequiredFolderDecision::ChooseAnotherDir;
    if (msg.clickedButton() == btnSave)   return RequiredFolderDecision::SaveAnyway;
    Q_UNUSED(btnCancel);
    return RequiredFolderDecision::Cancel;
}

/*!*******************************************************************************************************************
 * \brief Stores the chosen Python model path into UI and preferences and updates UI palette.
 *
 * \param path Absolute file path to the selected Python model.
 **********************************************************************************************************************/
void MainWindow::commitChosenPythonModelPath(const QString &path)
{
    const QString native = QDir::toNativeSeparators(path);

    m_ui->txtRunPythonScript->setText(native);
    m_preferences["PALACE_MODEL_FILE"] = path;

    setLineEditPalette(m_ui->txtRunPythonScript, path);
}

/*!*******************************************************************************************************************
 * \brief Returns the list of recently opened Python model files.
 *
 * Retrieves the stored list of Python model file paths from the preferences /
 * settings storage used by the application.
 *
 * \return List of file paths ordered from most recent to least recent.
 **********************************************************************************************************************/
QStringList MainWindow::recentPythonModels() const
{
    const QVariant v = m_preferences.value("RECENT_PYTHON_MODELS");
    if (v.canConvert<QStringList>())
        return v.toStringList();
    if (v.type() == QVariant::String)
        return QStringList{ v.toString() };
    return {};
}

/*!*******************************************************************************************************************
 * \brief Stores the list of recently opened Python model files.
 *
 * Writes \p list into the preferences / settings storage used by the
 * application. The list is expected to be ordered from most recent to least
 * recent.
 *
 * \param list List of Python model file paths.
 **********************************************************************************************************************/
void MainWindow::setRecentPythonModels(const QStringList& list)
{
    m_preferences["RECENT_PYTHON_MODELS"] = list;
}

/*!*******************************************************************************************************************
 * \brief Initializes the "Recent" menu for Python model files.
 *
 * Locates (or creates) the "Recent" submenu under File, creates up to five
 * placeholder actions, connects them to the open-recent handler and populates
 * the menu based on the stored list of recently opened Python model files.
 **********************************************************************************************************************/
void MainWindow::initRecentMenu()
{
    QAction* recentAct = m_ui->actionRecent;
    if (!recentAct)
        return;

    if (!m_menuRecent) {
        m_menuRecent = new QMenu(this);
        m_menuRecent->setObjectName("menuRecent");
        recentAct->setMenu(m_menuRecent);
    } else {
        m_menuRecent->clear();
        recentAct->setMenu(m_menuRecent);
    }

    m_recentModelActions.clear();

    for (int i = 0; i < kMaxRecentPythonModels; ++i) {
        QAction* a = new QAction(this);
        a->setVisible(false);
        connect(a, &QAction::triggered, this, &MainWindow::onOpenRecentPythonModel);
        m_menuRecent->addAction(a);
        m_recentModelActions.push_back(a);
    }

    QAction* clearAct = m_menuRecent->addAction(tr("Clear"));
    connect(clearAct, &QAction::triggered, this, [this]() {
        setRecentPythonModels({});
        updateRecentMenu();
        saveSettings();
    });

    updateRecentMenu();
}

/*!*******************************************************************************************************************
 * \brief Updates the "Recent" menu entries for Python model files.
 *
 * Reads the stored list of recently opened Python model files, sanitizes it
 * (keeps only unique existing *.py files) and updates the corresponding menu
 * actions (text, tooltip and action data). The menu is disabled when the list
 * is empty.
 **********************************************************************************************************************/
void MainWindow::updateRecentMenu()
{
    if (!m_menuRecent)
        return;

    QStringList files = recentPythonModels();

    QStringList cleaned;
    cleaned.reserve(files.size());

    for (const QString& p : files) {
        const QString path = QDir::fromNativeSeparators(p.trimmed());
        if (path.isEmpty())
            continue;
        if (!path.endsWith(".py", Qt::CaseInsensitive))
            continue;
        if (!QFileInfo::exists(path))
            continue;
        if (!cleaned.contains(path))
            cleaned << path;
        if (cleaned.size() >= kMaxRecentPythonModels)
            break;
    }

    if (cleaned != files) {
        setRecentPythonModels(cleaned);
    }

    const int n = cleaned.size();
    for (int i = 0; i < m_recentModelActions.size(); ++i) {
        QAction* a = m_recentModelActions[i];
        if (i < n) {
            const QString filePath = cleaned.at(i);
            const QString shown = QDir::toNativeSeparators(filePath);

            a->setText(QString("&%1  %2").arg(i + 1).arg(shown));
            a->setToolTip(shown);
            a->setData(filePath);
            a->setVisible(true);
        } else {
            a->setVisible(false);
        }
    }

    m_menuRecent->setEnabled(n > 0);
}

/*!*******************************************************************************************************************
 * \brief Adds a Python model file to the recent-files list.
 *
 * Prepends \p filePath to the recent list, removes duplicates, enforces the
 * maximum number of entries and refreshes the "Recent" menu. Non-Python files
 * are ignored.
 *
 * \param filePath Absolute path to the Python model file (*.py).
 **********************************************************************************************************************/
void MainWindow::addRecentPythonModel(const QString& filePath)
{
    QString path = QDir::fromNativeSeparators(filePath.trimmed());
    if (path.isEmpty())
        return;

    if (!path.endsWith(".py", Qt::CaseInsensitive))
        return;

    QStringList files = recentPythonModels();
    files.removeAll(path);
    files.prepend(path);

    while (files.size() > kMaxRecentPythonModels)
        files.removeLast();

    setRecentPythonModels(files);
    updateRecentMenu();
}

/*!*******************************************************************************************************************
 * \brief Opens a Python model selected from the "Recent" menu.
 *
 * Triggered by one of the recent-file actions. Loads the model referenced by
 * the triggering action, updates the recent list order and removes stale
 * entries if the file no longer exists.
 **********************************************************************************************************************/
void MainWindow::onOpenRecentPythonModel()
{
    QAction* a = qobject_cast<QAction*>(sender());
    if (!a)
        return;

    const QString filePath = a->data().toString();
    if (filePath.isEmpty())
        return;

    if (!QFileInfo::exists(filePath)) {
        QStringList files = recentPythonModels();
        files.removeAll(filePath);
        setRecentPythonModels(files);
        updateRecentMenu();
        saveSettings();
        error(tr("File not found: %1").arg(QDir::toNativeSeparators(filePath)));
        return;
    }

    if (!confirmDiscardUnsavedModel(tr("Open Model"), tr("Discard them and open %1?")
                                        .arg(QFileInfo(filePath).fileName())))
        return;
    if (!loadPythonModel(filePath))
        return;
    addRecentPythonModel(filePath);
    saveSettings();
}

/*!*******************************************************************************************************************
 * \brief Tries to auto-load a recent Python script matching the currently selected top cell.
 *
 * This is intended for KLayout integration workflow:
 * - KLayout starts EMStudio with -gdsfile and -topcell
 * - after setGdsFile()/setTopCell() we try to find a recent Python script named "<topcell>.py"
 *   (by comparing QFileInfo(path).completeBaseName() with the top cell name)
 * - if found, the script is loaded into the editor and applied to GUI settings
 *
 * The function does nothing if:
 * - top cell is empty
 * - no recent python list exists / is empty
 * - no matching script is found
 **********************************************************************************************************************/
void MainWindow::tryAutoLoadRecentPythonForTopCell()
{
    if (!m_ui || !m_ui->cbxTopCell)
        return;

    const QString top = m_ui->cbxTopCell->currentText().trimmed();
    if (top.isEmpty())
        return;

    const QStringList recentPy = m_preferences.value(QStringLiteral("RecentPythonScripts")).toStringList();
    if (recentPy.isEmpty())
        return;

    QString bestMatch;

    for (const QString &p : recentPy)
    {
        if (p.isEmpty())
            continue;

        QFileInfo fi(p);
        if (!fi.exists() || !fi.isFile())
            continue;

        if (fi.completeBaseName().compare(top, Qt::CaseInsensitive) == 0 &&
            fi.suffix().compare(QStringLiteral("py"), Qt::CaseInsensitive) == 0)
        {
            bestMatch = fi.absoluteFilePath();
            break;
        }
    }

    if (bestMatch.isEmpty())
        return;

    loadPythonScriptToEditor(bestMatch);

    applyPythonScriptFromEditor();
}

/*!*******************************************************************************************************************
 * \brief Opens the "About EMStudio" dialog.
 *
 * Triggered from the Help → About EMStudio... menu action.
 * Displays application information such as:
 *  - application name and version,
 *  - copyright notice,
 *  - license information,
 *  - build and Qt version details.
 *
 * The dialog is shown modally and does not modify any application state.
 **********************************************************************************************************************/
void MainWindow::on_actionAbout_EMStudio_triggered()
{
    AboutDialog dlg(m_preferences, this);
    dlg.exec();
}

/*!*******************************************************************************************************************
 * \brief Applies the selected top cell name coming from the model.
 *
 * This method updates the simulation settings when a top cell is selected
 * from the cell model (for example from the library/cell browser).
 *
 * The function:
 *  - trims the provided cell name,
 *  - stores it in the simulation settings under the keys
 *      - "TopCell"
 *      - "gds_cellname",
 *  - synchronizes the UI combobox (cbxTopCell) with the selected cell.
 *
 * If the combobox does not yet contain the cell entry (for example when the
 * UI model is still being populated), a delayed update is scheduled using
 * QTimer::singleShot() to retry the synchronization.
 *
 * Signals from the combobox are temporarily blocked using QSignalBlocker
 * to avoid triggering unwanted UI updates or recursive signal handling.
 *
 * \param cellName Name of the top cell selected from the model.
 **********************************************************************************************************************/
void MainWindow::applyTopCellFromModel(const QString& cellName)
{
    const QString top = cellName.trimmed();
    if (top.isEmpty() || !m_ui || !m_ui->cbxTopCell)
        return;

    m_simSettings[QStringLiteral("TopCell")]      = top;
    m_simSettings[QStringLiteral("gds_cellname")] = top;
    m_simSettings[QStringLiteral("cellname")]     = top;

    {
        QSignalBlocker b(m_ui->cbxTopCell);
        const int idx = m_ui->cbxTopCell->findText(top);
        if (idx >= 0) {
            m_ui->cbxTopCell->setCurrentIndex(idx);
            return;
        }
    }

    QTimer::singleShot(0, this, [this, top]() {
        if (!m_ui || !m_ui->cbxTopCell)
            return;

        QSignalBlocker b(m_ui->cbxTopCell);
        const int idx = m_ui->cbxTopCell->findText(top);
        if (idx >= 0)
            m_ui->cbxTopCell->setCurrentIndex(idx);
    });
}

/*!*******************************************************************************************************************
 * \brief Opens a system terminal window.
 *
 * Triggered from the Setup → Terminal menu action.
 *
 * This function launches a detached system terminal process using
 * QProcess::startDetached(). The terminal is opened in the current
 * working directory of the application.
 *
 * Platform-specific behavior:
 *
 * Windows:
 *  - Prefers launching PowerShell (powershell.exe) with the -NoExit option.
 *  - Falls back to the classic Command Prompt (cmd.exe /K) if PowerShell
 *    is not available.
 *
 * Linux:
 *  - Attempts to launch a terminal emulator from a list of common candidates:
 *        x-terminal-emulator
 *        xterm
 *        gnome-terminal
 *        konsole
 *        xfce4-terminal
 *        mate-terminal
 *        lxterminal
 *  - The first available terminal executable found in PATH is used.
 *
 * If no suitable terminal application is found or the process cannot be
 * started, a warning message is displayed to the user.
 *
 * The terminal process is started detached and does not block the GUI.
 **********************************************************************************************************************/
void MainWindow::on_actionTerminal_triggered()
{
    const QString workDir = QDir::currentPath();

#if defined(Q_OS_WIN)

    const QString cmd = QStandardPaths::findExecutable("cmd.exe");
    if (cmd.isEmpty()) {
        QMessageBox::warning(this, tr("Terminal"),
                             tr("cmd.exe was not found."));
        return;
    }

    const QString ps = QStandardPaths::findExecutable("powershell.exe");

    QStringList arguments;
    if (!ps.isEmpty()) {
        arguments << "/C"
                  << "start"
                  << ""   // empty window title is required by 'start'
                  << ps
                  << "-NoExit"
                  << "-Command"
                  << QString("Set-Location -LiteralPath '%1'")
                         .arg(QDir::toNativeSeparators(workDir).replace("'", "''"));
    } else {
        arguments << "/C"
                  << "start"
                  << ""   // empty window title
                  << "cmd.exe"
                  << "/K"
                  << QString("cd /d \"%1\"").arg(QDir::toNativeSeparators(workDir));
    }

    if (!QProcess::startDetached(cmd, arguments, workDir)) {
        QMessageBox::warning(this, tr("Terminal"),
                             tr("Failed to start terminal."));
    }

#elif defined(Q_OS_LINUX)

    struct TerminalCandidate
    {
        QString program;
        QStringList arguments;
    };

    const QList<TerminalCandidate> candidates = {
        { "x-terminal-emulator", {} },
        { "xterm", {} },
        { "gnome-terminal", { "--working-directory", workDir } },
        { "konsole", { "--workdir", workDir } },
        { "xfce4-terminal", { "--working-directory", workDir } },
        { "mate-terminal", { "--working-directory", workDir } },
        { "lxterminal", { "--working-directory", workDir } }
    };

    bool started = false;

    for (const TerminalCandidate &candidate : candidates) {
        const QString exe = QStandardPaths::findExecutable(candidate.program);
        if (exe.isEmpty())
            continue;

        if (QProcess::startDetached(exe, candidate.arguments, workDir)) {
            started = true;
            break;
        }
    }

    if (!started) {
        QMessageBox::warning(this, tr("Terminal"),
                             tr("No supported terminal emulator was found.\n"
                                "Please install xterm or another terminal."));
    }

#else

    QMessageBox::information(this, tr("Terminal"),
                             tr("Terminal launching is not implemented for this platform."));

#endif
}
