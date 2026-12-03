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

#include "stackupeditor.h"
#include "appsettings.h"

#include <QtWidgets>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace {

constexpr int kColorCol = 12; // Materials Color column (schema 3.2 materials table)
constexpr int kVarResolvedCol = 8;
constexpr int kDielRefCol = 8;
constexpr int kDielRefEdgeCol = 9;
constexpr int kLayerRefCol = 8;
constexpr int kLayerRefEdgeCol = 9;

constexpr int kNameCol = 0;

/*!*******************************************************************************************************************
 * \brief Creates an empty editable table with the given column headers.
 * \param headers Column titles for the new QTableWidget.
 * \return Owned table widget ready to insert into the tab stack.
 **********************************************************************************************************************/
QTableWidget *makeTable(const QStringList &headers)
{
    auto *t = new QTableWidget;
    t->setColumnCount(headers.size());
    t->setHorizontalHeaderLabels(headers);
    t->horizontalHeader()->setStretchLastSection(true);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setAlternatingRowColors(true);
    // Do NOT use AllEditTriggers: opening editors while setItem() fills rows
    // can commit empty combo/line-edit values and wipe the model.
    t->setEditTriggers(QAbstractItemView::DoubleClicked
                       | QAbstractItemView::EditKeyPressed
                       | QAbstractItemView::AnyKeyPressed);
    // Inherit application font (HiDPI-aware). Do not force setFont() here.
    return t;
}

/*!*******************************************************************************************************************
 * \brief Returns the text of a table cell, or an empty string when the item is missing.
 * \param t   Table widget.
 * \param row Row index.
 * \param col Column index.
 * \return Cell text.
 **********************************************************************************************************************/
QString itemText(QTableWidget *t, int row, int col)
{
    if (auto *it = t->item(row, col))
        return it->text().trimmed();
    return {};
}

/*!*******************************************************************************************************************
 * \brief Sets a table cell's text, creating the item when needed.
 * \param t        Table widget.
 * \param row      Row index.
 * \param col      Column index.
 * \param text     Cell contents.
 * \param readOnly When true, the cell is not editable.
 **********************************************************************************************************************/
void setItem(QTableWidget *t, int row, int col, const QString &text, bool readOnly = false)
{
    auto *it = new QTableWidgetItem(text);
    if (readOnly)
        it->setFlags(it->flags() & ~Qt::ItemIsEditable);
    t->setItem(row, col, it);
}

/*!*******************************************************************************************************************
 * \brief Wires item/row changes on \a t to StackupEditor::markModified.
 * \param t  Table to watch.
 * \param ed Editor that owns the modified flag.
 **********************************************************************************************************************/
void connectTableModified(QTableWidget *t, StackupEditor *ed)
{
    QObject::connect(t, &QTableWidget::itemChanged, ed, &StackupEditor::markModified);
}

} // namespace

// -------------------------------------------------------------------------------------------------
// StackupColorDelegate
// -------------------------------------------------------------------------------------------------

/*!*******************************************************************************************************************
 * \brief Constructs the Materials color-column delegate.
 * \param parent Optional QObject parent.
 **********************************************************************************************************************/
StackupColorDelegate::StackupColorDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
}

/*!*******************************************************************************************************************
 * \brief True when \a raw looks like a stackup color expression (starts with '=').
 * \param raw Color cell text.
 * \return True for expression colors that should not be parsed as hex.
 **********************************************************************************************************************/
bool StackupColorDelegate::isExpression(const QString &raw)
{
    return raw.trimmed().startsWith(QLatin1Char('='));
}

/*!*******************************************************************************************************************
 * \brief Parses a hex or named color string for the Materials Color column.
 * \param raw Color text from the table.
 * \return Valid QColor, or invalid when empty/expression/unparseable.
 **********************************************************************************************************************/
QColor StackupColorDelegate::parseColor(const QString &raw)
{
    QString h = raw.trimmed();
    if (isExpression(h) || h.isEmpty())
        return QColor();
    if (h.startsWith(QLatin1Char('#')))
        h = h.mid(1);
    if (h.size() == 6) {
        QColor c(QLatin1Char('#') + h);
        if (c.isValid())
            return c;
    }
    QColor c(raw.trimmed());
    return c.isValid() ? c : QColor();
}

/*!*******************************************************************************************************************
 * \brief Builds a small swatch icon for a material color.
 * \param c Fill color (invalid yields a placeholder swatch).
 * \return Icon for the table cell.
 **********************************************************************************************************************/
QIcon StackupColorDelegate::colorIcon(const QColor &c)
{
    QPixmap pm(14, 14);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (c.isValid()) {
        p.setBrush(c);
        p.setPen(QPen(Qt::black, 1));
    } else {
        p.setBrush(Qt::white);
        p.setPen(QPen(Qt::gray, 1, Qt::DashLine));
    }
    p.drawRoundedRect(1, 1, 12, 12, 2, 2);
    return QIcon(pm);
}

/*!*******************************************************************************************************************
 * \brief Paints the color cell with swatch styling from the item data.
 **********************************************************************************************************************/
void StackupColorDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                                 const QModelIndex &index) const
{
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);

    const QString raw = index.data(Qt::EditRole).toString();
    const QColor c = parseColor(raw);

    if (c.isValid() && !isExpression(raw)) {
        // Contrast: dark text on light colors, light text on dark colors
        const double luma = 0.299 * c.redF() + 0.587 * c.greenF() + 0.114 * c.blueF();
        opt.palette.setColor(QPalette::Text, luma > 0.55 ? QColor(20, 20, 20) : QColor(250, 250, 250));
        opt.palette.setColor(QPalette::HighlightedText,
                             luma > 0.55 ? QColor(20, 20, 20) : QColor(250, 250, 250));
        if (!(opt.state & QStyle::State_Selected))
            opt.backgroundBrush = c;
    }

    if (!opt.icon.isNull()) {
        // keep decoration from model
    } else if (c.isValid()) {
        opt.icon = colorIcon(c);
        opt.decorationSize = QSize(14, 14);
        opt.features |= QStyleOptionViewItem::HasDecoration;
    }

    QStyledItemDelegate::paint(painter, opt, index);
}

/*!*******************************************************************************************************************
 * \brief Creates a line editor for hex/expression color text.
 * \return Editor widget for the color cell.
 **********************************************************************************************************************/
QWidget *StackupColorDelegate::createEditor(QWidget *parent, const QStyleOptionViewItem &,
                                            const QModelIndex &index) const
{
    const QString raw = index.data(Qt::EditRole).toString().trimmed();
    if (isExpression(raw)) {
        auto *ed = new QLineEdit(parent);
        ed->setPlaceholderText(QStringLiteral("=variable or RRGGBB"));
        return ed;
    }

    // For hex colors: open picker immediately via editorEvent; fallback line edit
    auto *ed = new QLineEdit(parent);
    ed->setPlaceholderText(QStringLiteral("RRGGBB or =variable"));
    return ed;
}

/*!*******************************************************************************************************************
 * \brief Loads the current color string into the cell editor.
 **********************************************************************************************************************/
void StackupColorDelegate::setEditorData(QWidget *editor, const QModelIndex &index) const
{
    if (auto *ed = qobject_cast<QLineEdit *>(editor))
        ed->setText(index.data(Qt::EditRole).toString());
}

/*!*******************************************************************************************************************
 * \brief Writes the edited color string back into the model.
 **********************************************************************************************************************/
void StackupColorDelegate::setModelData(QWidget *editor, QAbstractItemModel *model,
                                        const QModelIndex &index) const
{
    if (auto *ed = qobject_cast<QLineEdit *>(editor)) {
        QString t = ed->text().trimmed();
        if (t.startsWith(QLatin1Char('#')))
            t = t.mid(1);
        model->setData(index, t, Qt::EditRole);
    }
}

/*!*******************************************************************************************************************
 * \brief Opens a color dialog on double-click / activation of the color cell.
 * \return True when the event was handled.
 **********************************************************************************************************************/
bool StackupColorDelegate::editorEvent(QEvent *event, QAbstractItemModel *model,
                                       const QStyleOptionViewItem &option,
                                       const QModelIndex &index)
{
    if (event->type() == QEvent::MouseButtonDblClick) {
        const QString raw = index.data(Qt::EditRole).toString().trimmed();
        if (!isExpression(raw)) {
            QColor initial = parseColor(raw);
            if (!initial.isValid())
                initial = Qt::white;
            const QColor chosen = QColorDialog::getColor(
                initial, qobject_cast<QWidget *>(parent()),
                tr("Select material color"),
                QColorDialog::ShowAlphaChannel);
            if (chosen.isValid()) {
                model->setData(index, chosen.name(QColor::HexRgb).mid(1), Qt::EditRole);
                return true;
            }
            return true; // consume dbl-click even if cancelled
        }
    }
    return QStyledItemDelegate::editorEvent(event, model, option, index);
}

// -------------------------------------------------------------------------------------------------
// StackupComboDelegate
// -------------------------------------------------------------------------------------------------

/*!*******************************************************************************************************************
 * \brief Constructs a combo delegate with a dynamic item list.
 * \param itemsFn    Callback that returns current combo choices.
 * \param parent     Optional QObject parent.
 * \param editable   When true, the user may type a value not in the list.
 * \param allowEmpty When true, an empty entry is offered.
 **********************************************************************************************************************/
StackupComboDelegate::StackupComboDelegate(ItemsFn itemsFn, QObject *parent,
                                           bool editable, bool allowEmpty)
    : QStyledItemDelegate(parent)
    , m_itemsFn(std::move(itemsFn))
    , m_editable(editable)
    , m_allowEmpty(allowEmpty)
{
}

/*!*******************************************************************************************************************
 * \brief Creates a QComboBox filled from the current items callback.
 * \return Combo editor for the cell.
 **********************************************************************************************************************/
QWidget *StackupComboDelegate::createEditor(QWidget *parent, const QStyleOptionViewItem &,
                                            const QModelIndex &) const
{
    auto *cb = new QComboBox(parent);
    cb->setEditable(m_editable);
    cb->setInsertPolicy(QComboBox::NoInsert);
    if (m_allowEmpty)
        cb->addItem(QString());
    if (m_itemsFn) {
        const QStringList items = m_itemsFn();
        for (const QString &s : items) {
            if (s.isEmpty())
                continue;
            if (cb->findText(s, Qt::MatchExactly) < 0)
                cb->addItem(s);
        }
    }
    return cb;
}

/*!*******************************************************************************************************************
 * \brief Selects the combo entry matching the current cell text.
 **********************************************************************************************************************/
void StackupComboDelegate::setEditorData(QWidget *editor, const QModelIndex &index) const
{
    auto *cb = qobject_cast<QComboBox *>(editor);
    if (!cb)
        return;
    const QString cur = index.data(Qt::EditRole).toString();
    int i = cb->findText(cur, Qt::MatchExactly);
    if (i < 0 && !cur.isEmpty()) {
        cb->addItem(cur);
        i = cb->findText(cur, Qt::MatchExactly);
    }
    if (i >= 0)
        cb->setCurrentIndex(i);
    else
        cb->setEditText(cur);
}

/*!*******************************************************************************************************************
 * \brief Writes the combo's current text into the model.
 **********************************************************************************************************************/
void StackupComboDelegate::setModelData(QWidget *editor, QAbstractItemModel *model,
                                        const QModelIndex &index) const
{
    auto *cb = qobject_cast<QComboBox *>(editor);
    if (!cb)
        return;
    model->setData(index, cb->currentText().trimmed(), Qt::EditRole);
}

/*!*******************************************************************************************************************
 * \brief Positions the combo editor over the cell rect.
 **********************************************************************************************************************/
void StackupComboDelegate::updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option,
                                                const QModelIndex &) const
{
    editor->setGeometry(option.rect);
}

// -------------------------------------------------------------------------------------------------
// StackupEditor
// -------------------------------------------------------------------------------------------------

/*!*******************************************************************************************************************
 * \brief Builds the Stackup Editor dialog (tabs, row buttons, Save/Close).
 * \param parent Optional parent widget.
 **********************************************************************************************************************/
StackupEditor::StackupEditor(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Stackup Editor"));
    setWindowFlag(Qt::Window);
    setModal(false);
    resize(1100, 700);
    applyUniformFonts();

    auto *root = new QVBoxLayout(this);

    auto *menuBar = new QMenuBar(this);
    auto *fileMenu = menuBar->addMenu(tr("&File"));
    auto *importMenu = fileMenu->addMenu(tr("&Import"));
    importMenu->addAction(tr("ADS Momentum (*.subst + materials.matdb)..."),
                          this, &StackupEditor::onImportAdsSubst);
    importMenu->addAction(tr("ADS Momentum (*.ltd)..."),
                          this, &StackupEditor::onImportAdsLtd);
    auto *exportMenu = fileMenu->addMenu(tr("&Export"));
    exportMenu->addAction(tr("ADS Momentum (*.subst + materials.matdb)..."),
                          this, &StackupEditor::onExportAdsSubst);
    fileMenu->addSeparator();
    fileMenu->addAction(tr("&Save"), this, &StackupEditor::onSave, QKeySequence::Save);
    fileMenu->addAction(tr("Save &As..."), this, &StackupEditor::onSaveAs, QKeySequence::SaveAs);
    root->setMenuBar(menuBar);

    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Description:")), 0, Qt::AlignTop);
    m_edDescription = new QPlainTextEdit;
    m_edDescription->setPlaceholderText(tr("Optional file description (saved as XML comment)"));
    m_edDescription->setTabChangesFocus(true);
    m_edDescription->setMinimumHeight(54);
    m_edDescription->setMaximumHeight(96);
    m_edDescription->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    top->addWidget(m_edDescription, 1);
    m_lblSchema = new QLabel;
    m_lblSchema->setAlignment(Qt::AlignTop | Qt::AlignRight);
    top->addWidget(m_lblSchema, 0, Qt::AlignTop);
    root->addLayout(top);

    m_tabs = new QTabWidget;
    m_tblVars = makeTable({tr("Name"), tr("Value"), tr("Type"), tr("Min"), tr("Max"),
                           tr("List"), tr("Step"), tr("Description"), tr("Resolved")});
    m_tblMats = makeTable({tr("Name"), tr("Type"), tr("Permittivity"), tr("LossTan"),
                           tr("Conductivity"), tr("Rs"), tr("ThermalCond"),
                           tr("κ.xy"), tr("κ.z"), tr("ThermalTable"),
                           tr("Table.xy"), tr("Table.z"), tr("Color")});
    m_tblDiels = makeTable({tr("Name"), tr("Material"), tr("Thickness"), tr("Zmin"), tr("Zmax"),
                            tr("Boundary"), tr("B.Datatype"), tr("Priority"),
                            tr("Reference"), tr("Ref. Edge"),
                            tr("Zmin (resulting)"), tr("Zmax (resulting)")});
    m_tblLayers = makeTable({tr("Name"), tr("Type"), tr("Material"), tr("GDS Layer"),
                             tr("Datatype"), tr("Zmin"), tr("Zmax"), tr("Priority"),
                             tr("Reference"), tr("Ref. Edge"),
                             tr("Zmin (resulting)"), tr("Zmax (resulting)")});
    m_tblDerived = makeTable({tr("Name"), tr("GDS Layer"), tr("Operation"),
                              tr("Operands (layer or layer/datatype)")});
    m_tblTables = makeTable({tr("Table"), tr("Temperature"), tr("Value")});

    m_colorDelegate = new StackupColorDelegate(this);
    m_tblMats->setItemDelegateForColumn(kColorCol, m_colorDelegate);
    m_tblMats->setIconSize(QSize(14, 14));
    installComboDelegates();

    m_tabs->addTab(m_tblVars, tr("Variables"));
    m_tabs->addTab(m_tblMats, tr("Materials"));
    m_tabs->addTab(m_tblDiels, tr("Dielectrics"));
    m_tabs->addTab(m_tblLayers, tr("Layers"));
    m_tabs->addTab(m_tblDerived, tr("Derived Layers"));
    m_tabs->addTab(m_tblTables, tr("Thermal Tables"));
    root->addWidget(m_tabs, 1);

    auto *rowBtns = new QHBoxLayout;
    auto *btnAdd = new QPushButton(tr("Add row"));
    auto *btnRemove = new QPushButton(tr("Remove row"));
    m_btnMoveUp = new QPushButton(tr("Move Up"));
    m_btnMoveDown = new QPushButton(tr("Move Down"));
    m_btnMoveUp->setToolTip(tr("Move the selected row one position up (XML / stack order)."));
    m_btnMoveDown->setToolTip(tr("Move the selected row one position down (XML / stack order)."));
    auto *btnRefresh = new QPushButton(tr("Recompute"));
    auto *btnPickColor = new QPushButton(tr("Pick Color..."));
    btnPickColor->setToolTip(tr("Open color selector for the selected Materials row"));
    connect(btnAdd, &QPushButton::clicked, this, &StackupEditor::onAddRow);
    connect(btnRemove, &QPushButton::clicked, this, &StackupEditor::onRemoveRow);
    connect(m_btnMoveUp, &QPushButton::clicked, this, &StackupEditor::onMoveRowUp);
    connect(m_btnMoveDown, &QPushButton::clicked, this, &StackupEditor::onMoveRowDown);
    connect(btnRefresh, &QPushButton::clicked, this, &StackupEditor::refreshResolvedColumns);
    connect(btnPickColor, &QPushButton::clicked, this, [this]() {
        if (m_tabs->currentWidget() != m_tblMats)
            m_tabs->setCurrentWidget(m_tblMats);
        const int row = m_tblMats->currentRow();
        if (row < 0) {
            QMessageBox::information(this, tr("Pick Color"),
                                     tr("Select a Materials row first."));
            return;
        }
        onColorCellActivated(m_tblMats->model()->index(row, kColorCol));
    });
    auto *btnImportSubst = new QPushButton(tr("Import ADS…"));
    btnImportSubst->setToolTip(tr("Import ADS Momentum *.subst (+ materials.matdb) or *.ltd"));
    auto *btnExportSubst = new QPushButton(tr("Export ADS…"));
    btnExportSubst->setToolTip(tr("Export current stackup to ADS *.subst + materials.matdb"));
    connect(btnImportSubst, &QPushButton::clicked, this, [this]() {
        QMessageBox box(this);
        box.setWindowTitle(tr("Import ADS"));
        box.setText(tr("Choose ADS Momentum format:"));
        auto *substBtn = box.addButton(tr("*.subst + materials.matdb"), QMessageBox::AcceptRole);
        auto *ltdBtn = box.addButton(tr("*.ltd"), QMessageBox::AcceptRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == substBtn)
            onImportAdsSubst();
        else if (box.clickedButton() == ltdBtn)
            onImportAdsLtd();
    });
    connect(btnExportSubst, &QPushButton::clicked, this, &StackupEditor::onExportAdsSubst);

    rowBtns->addWidget(btnAdd);
    rowBtns->addWidget(btnRemove);
    rowBtns->addWidget(m_btnMoveUp);
    rowBtns->addWidget(m_btnMoveDown);
    rowBtns->addWidget(btnRefresh);
    rowBtns->addWidget(btnPickColor);
    rowBtns->addStretch();
    rowBtns->addWidget(btnImportSubst);
    rowBtns->addWidget(btnExportSubst);
    root->addLayout(rowBtns);

    connect(m_tabs, &QTabWidget::currentChanged, this, &StackupEditor::updateMoveRowButtons);
    for (QTableWidget *tbl : {m_tblVars, m_tblMats, m_tblDiels, m_tblLayers, m_tblDerived, m_tblTables}) {
        connect(tbl, &QTableWidget::currentCellChanged, this, [this](int, int, int, int) {
            updateMoveRowButtons();
        });
        connect(tbl->model(), &QAbstractItemModel::rowsInserted, this, &StackupEditor::updateMoveRowButtons);
        connect(tbl->model(), &QAbstractItemModel::rowsRemoved, this, &StackupEditor::updateMoveRowButtons);
    }
    updateMoveRowButtons();

    m_buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Close);
    auto *btnSaveAs = m_buttons->addButton(tr("Save As..."), QDialogButtonBox::ActionRole);
    connect(btnSaveAs, &QPushButton::clicked, this, &StackupEditor::onSaveAs);
    connect(m_buttons->button(QDialogButtonBox::Save), &QPushButton::clicked,
            this, &StackupEditor::onSave);
    connect(m_buttons->button(QDialogButtonBox::Close), &QPushButton::clicked,
            this, &StackupEditor::close);
    m_buttons->button(QDialogButtonBox::Save)->setDefault(true);
    root->addWidget(m_buttons);

    connect(m_edDescription, &QPlainTextEdit::textChanged, this, &StackupEditor::markModified);
    connectTableModified(m_tblVars, this);
    connectTableModified(m_tblMats, this);
    connectTableModified(m_tblDiels, this);
    connectTableModified(m_tblLayers, this);
    connectTableModified(m_tblDerived, this);
    connectTableModified(m_tblTables, this);

    connect(m_tblMats, &QTableWidget::cellChanged, this, &StackupEditor::onMaterialsCellChanged);
    connect(m_tblVars, &QTableWidget::cellChanged, this, [this](int row, int column) {
        if (m_blockChangeSignals)
            return;
        if (column == 1 || column == kVarResolvedCol) {
            m_blockChangeSignals = true;
            styleVariableColorCells(row);
            m_blockChangeSignals = false;
        }
    });

    applyUniformFonts();
}

/*!*******************************************************************************************************************
 * \brief Sets the XML path shown in the window title without loading the file.
 * \param path Absolute or relative stackup XML path.
 **********************************************************************************************************************/
void StackupEditor::setFilePath(const QString &path)
{
    m_filePath = path;
    updateWindowTitle();
}

/*!*******************************************************************************************************************
 * \brief Refreshes the dialog title from the file path and modified flag.
 **********************************************************************************************************************/
void StackupEditor::updateWindowTitle()
{
    QString title = tr("Stackup Editor");
    if (!m_filePath.isEmpty())
        title += QStringLiteral(" — %1").arg(QFileInfo(m_filePath).fileName());
    if (m_modified)
        title += QStringLiteral(" *");
    setWindowTitle(title);
}

/*!*******************************************************************************************************************
 * \brief Sets the dirty flag and updates the window title.
 * \param modified True when the document has unsaved edits.
 **********************************************************************************************************************/
void StackupEditor::setModified(bool modified)
{
    if (m_modified == modified)
        return;
    m_modified = modified;
    updateWindowTitle();
}

/*!*******************************************************************************************************************
 * \brief Marks the document dirty (table/description edits).
 **********************************************************************************************************************/
void StackupEditor::markModified()
{
    if (m_blockChangeSignals)
        return;
    setModified(true);
}

/*!*******************************************************************************************************************
 * \brief Loads a Substrate into the tables and clears the modified flag.
 * \param substrate Parsed stackup model to display.
 **********************************************************************************************************************/
void StackupEditor::setSubstrate(const Substrate &substrate)
{
    m_substrate = substrate;
    m_blockChangeSignals = true;
    m_edDescription->setPlainText(m_substrate.description());
    rebuildTablesFromModel();
    m_lblSchema->setText(tr("schema %1").arg(m_substrate.computeMinimumSchemaVersion()));
    m_blockChangeSignals = false;
    setModified(false);
    focusUsefulTab();
}

/*!*******************************************************************************************************************
 * \brief Switch to the first tab that actually has rows (Layers preferred).
 *
 * Many IHP stackups have no Variables; opening on an empty Variables tab looks like
 * "nothing loaded" until the user clicks the stack cross-section.
 **********************************************************************************************************************/
void StackupEditor::focusUsefulTab()
{
    if (!m_tabs)
        return;
    if (m_tblLayers && m_tblLayers->rowCount() > 0)
        m_tabs->setCurrentWidget(m_tblLayers);
    else if (m_tblDiels && m_tblDiels->rowCount() > 0)
        m_tabs->setCurrentWidget(m_tblDiels);
    else if (m_tblMats && m_tblMats->rowCount() > 0)
        m_tabs->setCurrentWidget(m_tblMats);
    else if (m_tblVars && m_tblVars->rowCount() > 0)
        m_tabs->setCurrentWidget(m_tblVars);
    else if (m_tblDerived && m_tblDerived->rowCount() > 0)
        m_tabs->setCurrentWidget(m_tblDerived);
    else if (m_tblTables && m_tblTables->rowCount() > 0)
        m_tabs->setCurrentWidget(m_tblTables);
}

/*!*******************************************************************************************************************
 * \brief Returns a Substrate collected from the current table contents.
 * \return Model reflecting the editor tables (resolved where possible).
 **********************************************************************************************************************/
Substrate StackupEditor::substrate() const
{
    return m_substrate;
}

/*!*******************************************************************************************************************
 * \brief Applies a consistent font to all stackup tables.
 **********************************************************************************************************************/
void StackupEditor::applyUniformFonts()
{
    // Intentionally empty: widgets inherit the HiDPI-normalized application
    // font from main(). Forcing QApplication::font() onto each control can
    // lock a pixel size and leave the UI at ~100% while the native menu
    // follows Windows display scaling (e.g. 150% on 4K).
}

/*!*******************************************************************************************************************
 * \brief Lists material names from the Materials table for combo delegates.
 * \return Name column values, skipping empty rows.
 **********************************************************************************************************************/
QStringList StackupEditor::materialNames() const
{
    QStringList names;
    if (m_tblMats) {
        for (int r = 0; r < m_tblMats->rowCount(); ++r) {
            const QString n = itemText(m_tblMats, r, 0);
            if (!n.isEmpty())
                names << n;
        }
    }
    if (names.isEmpty()) {
        for (const Material &m : m_substrate.materials()) {
            if (!m.name().isEmpty())
                names << m.name();
        }
    }
    names.removeDuplicates();
    names.sort(Qt::CaseInsensitive);
    return names;
}

/*!*******************************************************************************************************************
 * \brief Lists dielectric names from the Dielectrics table for Reference combos.
 * \return Name column values, skipping empty rows.
 **********************************************************************************************************************/
QStringList StackupEditor::dielectricNames() const
{
    QStringList names;
    if (m_tblDiels) {
        for (int r = 0; r < m_tblDiels->rowCount(); ++r) {
            const QString n = itemText(m_tblDiels, r, 0);
            if (!n.isEmpty())
                names << n;
        }
    }
    if (names.isEmpty()) {
        for (const Dielectric &d : m_substrate.dielectrics()) {
            if (!d.name().isEmpty())
                names << d.name();
        }
    }
    names.removeDuplicates();
    names.sort(Qt::CaseInsensitive);
    return names;
}

/*!*******************************************************************************************************************
 * \brief Lists layer names from the Layers table for Reference combos.
 * \return Name column values, skipping empty rows.
 **********************************************************************************************************************/
QStringList StackupEditor::layerNames() const
{
    QStringList names;
    if (m_tblLayers) {
        for (int r = 0; r < m_tblLayers->rowCount(); ++r) {
            const QString n = itemText(m_tblLayers, r, 0);
            if (!n.isEmpty())
                names << n;
        }
    }
    if (names.isEmpty()) {
        for (const Layer &l : m_substrate.layers()) {
            if (!l.name().isEmpty())
                names << l.name();
        }
    }
    names.removeDuplicates();
    names.sort(Qt::CaseInsensitive);
    return names;
}

/*!*******************************************************************************************************************
 * \brief Combined dielectric and layer names usable as Reference targets.
 * \return Unique candidate names for Reference combo boxes.
 **********************************************************************************************************************/
QStringList StackupEditor::referenceCandidates() const
{
    QStringList names = dielectricNames();
    names += layerNames();
    names.removeDuplicates();
    names.sort(Qt::CaseInsensitive);
    return names;
}

/*!*******************************************************************************************************************
 * \brief Installs StackupComboDelegate editors on Materials / Dielectrics / Layers columns.
 **********************************************************************************************************************/
void StackupEditor::installComboDelegates()
{
    auto fixed = [this](const QStringList &items, bool editable = false, bool allowEmpty = true) {
        return new StackupComboDelegate([items]() { return items; }, this, editable, allowEmpty);
    };

    // Variables.Type
    m_tblVars->setItemDelegateForColumn(
        2, fixed({QStringLiteral("number"), QStringLiteral("string")}, false, true));

    // Materials.Type — EM material class (NOT layer geometry role).
    // In Volker/IHP XML, via metals are still Material Type="Conductor";
    // the via/conductor distinction lives on Layers.Type.
    auto *matTypeDelegate = fixed(
        {QStringLiteral("conductor"), QStringLiteral("dielectric"),
         QStringLiteral("semiconductor"), QStringLiteral("Conductor"),
         QStringLiteral("Dielectric"), QStringLiteral("Semiconductor")},
        true, false);
    m_tblMats->setItemDelegateForColumn(1, matTypeDelegate);
    if (auto *h = m_tblMats->horizontalHeaderItem(1)) {
        h->setToolTip(tr("Material EM class: Conductor / Dielectric / Semiconductor.\n"
                         "Via metals are still Conductor here — set via/conductor on the Layers tab."));
    }

    // Dielectrics.Material / Reference / Ref.Edge
    m_tblDiels->setItemDelegateForColumn(
        1, new StackupComboDelegate([this]() { return materialNames(); }, this, true, false));
    m_tblDiels->setItemDelegateForColumn(
        kDielRefCol, new StackupComboDelegate([this]() { return referenceCandidates(); }, this, true, true));
    m_tblDiels->setItemDelegateForColumn(
        kDielRefEdgeCol, fixed({QStringLiteral("Top"), QStringLiteral("Bottom")}, false, true));

    // Layers.Type / Material / Reference / Ref.Edge
    m_tblLayers->setItemDelegateForColumn(
        1, fixed({QStringLiteral("conductor"), QStringLiteral("via"),
                  QStringLiteral("dielectric"), QStringLiteral("sheet")}, true, false));
    if (auto *h = m_tblLayers->horizontalHeaderItem(1)) {
        h->setToolTip(tr("Layer geometry role: conductor / via / dielectric / sheet.\n"
                         "This is where vias are marked — not in Materials."));
    }
    m_tblLayers->setItemDelegateForColumn(
        2, new StackupComboDelegate([this]() { return materialNames(); }, this, true, false));
    m_tblLayers->setItemDelegateForColumn(
        kLayerRefCol, new StackupComboDelegate([this]() { return referenceCandidates(); }, this, true, true));
    m_tblLayers->setItemDelegateForColumn(
        kLayerRefEdgeCol, fixed({QStringLiteral("Top"), QStringLiteral("Bottom")}, false, true));

    // Derived.Operation
    m_tblDerived->setItemDelegateForColumn(
        2, fixed({QStringLiteral("AND"), QStringLiteral("OR"), QStringLiteral("XOR"),
                  QStringLiteral("NOT"), QStringLiteral("SIZE")}, false, false));

    // Single-click opens combo editors only (not while rebuilding rows)
    auto openComboOnClick = [](QTableWidget *table, const QSet<int> &comboCols) {
        QObject::connect(table, &QTableWidget::clicked, table,
                         [table, comboCols](const QModelIndex &idx) {
                             if (!idx.isValid() || !comboCols.contains(idx.column()))
                                 return;
                             table->edit(idx);
                         });
    };
    openComboOnClick(m_tblVars, {2});
    openComboOnClick(m_tblMats, {1});
    openComboOnClick(m_tblDiels, {1, kDielRefCol, kDielRefEdgeCol});
    openComboOnClick(m_tblLayers, {1, 2, kLayerRefCol, kLayerRefEdgeCol});
    openComboOnClick(m_tblDerived, {2});
}

/*!*******************************************************************************************************************
 * \brief Returns the QTableWidget of the currently selected tab, or nullptr.
 * \return Active table, or nullptr when the tab is not a table.
 **********************************************************************************************************************/
QTableWidget *StackupEditor::currentTable() const
{
    return qobject_cast<QTableWidget *>(m_tabs->currentWidget());
}

/*!*******************************************************************************************************************
 * \brief Updates icon, foreground and background of a Materials Color cell.
 * \param row Row in the Materials table.
 * \param raw Color text (hex or expression).
 **********************************************************************************************************************/
void StackupEditor::styleColorCell(int row, const QString &raw)
{
    auto *it = m_tblMats->item(row, kColorCol);
    if (!it)
        return;

    const QColor c = StackupColorDelegate::parseColor(raw);
    it->setText(raw.trimmed());
    if (c.isValid() && !StackupColorDelegate::isExpression(raw)) {
        it->setIcon(StackupColorDelegate::colorIcon(c));
        const double luma = 0.299 * c.redF() + 0.587 * c.greenF() + 0.114 * c.blueF();
        it->setForeground(luma > 0.55 ? QBrush(QColor(20, 20, 20)) : QBrush(QColor(250, 250, 250)));
        it->setBackground(c);
    } else {
        it->setIcon(StackupColorDelegate::colorIcon(QColor()));
        it->setForeground(palette().brush(QPalette::Text));
        it->setBackground(QBrush());
        if (StackupColorDelegate::isExpression(raw))
            it->setToolTip(tr("Expression color — edit as text, or replace with a hex value"));
    }
}

/*!*******************************************************************************************************************
 * \brief Tints the Materials name cell from the material color.
 * \param row      Materials row.
 * \param colorRaw Color string used for the swatch.
 **********************************************************************************************************************/
void StackupEditor::styleMaterialNameCell(int row, const QString &colorRaw)
{
    auto *it = m_tblMats->item(row, kNameCol);
    if (!it)
        return;
    const QColor c = StackupColorDelegate::parseColor(colorRaw);
    it->setIcon(StackupColorDelegate::colorIcon(c));
}

/*!*******************************************************************************************************************
 * \brief Styles Variables cells that hold color-typed values.
 * \param row Variables table row.
 **********************************************************************************************************************/
void StackupEditor::styleVariableColorCells(int row)
{
    auto paintIfHex = [this](QTableWidgetItem *it) {
        if (!it)
            return;
        const QString raw = it->text().trimmed();
        const QColor c = StackupColorDelegate::parseColor(raw);
        if (c.isValid() && !StackupColorDelegate::isExpression(raw)) {
            it->setForeground(QBrush(c));
            it->setToolTip(tr("Color value #%1").arg(c.name(QColor::HexRgb).mid(1)));
        } else {
            it->setData(Qt::ForegroundRole, QVariant());
            it->setToolTip(QString());
        }
    };
    paintIfHex(m_tblVars->item(row, 1));
    paintIfHex(m_tblVars->item(row, kVarResolvedCol));
}

/*!*******************************************************************************************************************
 * \brief Reacts to Materials table edits (color/name styling).
 * \param row    Changed row.
 * \param column Changed column.
 **********************************************************************************************************************/
void StackupEditor::onMaterialsCellChanged(int row, int column)
{
    if (m_blockChangeSignals)
        return;
    if (column == kColorCol) {
        m_blockChangeSignals = true;
        styleColorCell(row, itemText(m_tblMats, row, kColorCol));
        styleMaterialNameCell(row, itemText(m_tblMats, row, kColorCol));
        m_blockChangeSignals = false;
    }
    markModified();
}

/*!*******************************************************************************************************************
 * \brief Opens the color picker for the activated Materials Color cell.
 * \param index Model index of the color cell.
 **********************************************************************************************************************/
void StackupEditor::onColorCellActivated(const QModelIndex &index)
{
    if (!index.isValid() || index.column() != kColorCol)
        return;

    const QString raw = index.data(Qt::EditRole).toString().trimmed();
    if (StackupColorDelegate::isExpression(raw)) {
        m_tblMats->edit(index);
        return;
    }

    QColor initial = StackupColorDelegate::parseColor(raw);
    if (!initial.isValid())
        initial = Qt::white;

    const QColor chosen = QColorDialog::getColor(initial, this, tr("Select material color"));
    if (!chosen.isValid())
        return;

    m_blockChangeSignals = true;
    if (auto *it = m_tblMats->item(index.row(), kColorCol))
        it->setText(chosen.name(QColor::HexRgb).mid(1));
    else
        setItem(m_tblMats, index.row(), kColorCol, chosen.name(QColor::HexRgb).mid(1));
    styleColorCell(index.row(), itemText(m_tblMats, index.row(), kColorCol));
    styleMaterialNameCell(index.row(), itemText(m_tblMats, index.row(), kColorCol));
    m_blockChangeSignals = false;
    markModified();
}

/*!*******************************************************************************************************************
 * \brief Rebuilds all tables from m_substrate (after load or recompute).
 **********************************************************************************************************************/
void StackupEditor::rebuildTablesFromModel()
{
    m_blockChangeSignals = true;

    const QList<QTableWidget *> tables = {
        m_tblVars, m_tblMats, m_tblDiels, m_tblLayers, m_tblDerived, m_tblTables
    };
    QVector<QAbstractItemView::EditTriggers> savedTriggers;
    savedTriggers.reserve(tables.size());
    for (QTableWidget *t : tables) {
        savedTriggers.append(t->editTriggers());
        t->setEditTriggers(QAbstractItemView::NoEditTriggers);
        t->clearSelection();
        t->setCurrentCell(-1, -1);
    }

    m_tblVars->setRowCount(0);
    for (const StackupVariable &v : m_substrate.variables()) {
        const int r = m_tblVars->rowCount();
        m_tblVars->insertRow(r);
        setItem(m_tblVars, r, 0, v.name);
        setItem(m_tblVars, r, 1, v.valueRaw);
        setItem(m_tblVars, r, 2, v.type);
        setItem(m_tblVars, r, 3, v.minRaw);
        setItem(m_tblVars, r, 4, v.maxRaw);
        setItem(m_tblVars, r, 5, v.listRaw);
        setItem(m_tblVars, r, 6, v.stepRaw);
        setItem(m_tblVars, r, 7, v.description);
        setItem(m_tblVars, r, kVarResolvedCol, v.resolved, true);
        styleVariableColorCells(r);
    }

    m_tblMats->setRowCount(0);
    for (const Material &m : m_substrate.materials()) {
        const int r = m_tblMats->rowCount();
        m_tblMats->insertRow(r);
        setItem(m_tblMats, r, 0, m.name());
        setItem(m_tblMats, r, 1, m.type());
        setItem(m_tblMats, r, 2, m.permittivityRaw().isEmpty() && m.permittivity() != 0.0
                                      ? QString::number(m.permittivity())
                                      : m.permittivityRaw());
        setItem(m_tblMats, r, 3, m.lossTangentRaw().isEmpty() && m.lossTangent() != 0.0
                                      ? QString::number(m.lossTangent())
                                      : m.lossTangentRaw());
        setItem(m_tblMats, r, 4, m.conductivityRaw().isEmpty() && m.conductivity() != 0.0
                                      ? QString::number(m.conductivity())
                                      : m.conductivityRaw());
        setItem(m_tblMats, r, 5, m.rsRaw());
        setItem(m_tblMats, r, 6, m.thermalConductivityRaw());
        setItem(m_tblMats, r, 7, m.thermalConductivityXyRaw());
        setItem(m_tblMats, r, 8, m.thermalConductivityZRaw());
        setItem(m_tblMats, r, 9, m.thermalConductivityTable());
        setItem(m_tblMats, r, 10, m.thermalConductivityTableXy());
        setItem(m_tblMats, r, 11, m.thermalConductivityTableZ());
        setItem(m_tblMats, r, kColorCol, m.colorHex());
        styleColorCell(r, m.colorHex());
        styleMaterialNameCell(r, m.colorHex());
    }

    m_tblDiels->setRowCount(0);
    for (const Dielectric &d : m_substrate.dielectrics()) {
        const int r = m_tblDiels->rowCount();
        m_tblDiels->insertRow(r);
        setItem(m_tblDiels, r, 0, d.name());
        setItem(m_tblDiels, r, 1, d.material());
        setItem(m_tblDiels, r, 2, d.thicknessRaw().isEmpty() && !d.hasAbsoluteZ()
                                      ? QString::number(d.thickness(), 'f', 4)
                                      : d.thicknessRaw());
        setItem(m_tblDiels, r, 3, d.zminRaw());
        setItem(m_tblDiels, r, 4, d.zmaxRaw());
        setItem(m_tblDiels, r, 5, d.boundary());
        setItem(m_tblDiels, r, 6, d.boundaryDatatype());
        setItem(m_tblDiels, r, 7, d.priorityRaw());
        setItem(m_tblDiels, r, kDielRefCol, d.reference());
        setItem(m_tblDiels, r, kDielRefEdgeCol, d.referenceEdge());
        setItem(m_tblDiels, r, 10, QString::number(d.resolvedZmin(), 'f', 4), true);
        setItem(m_tblDiels, r, 11, QString::number(d.resolvedZmax(), 'f', 4), true);

        // Color icon on dielectric name from its material
        QColor c;
        for (const Material &mat : m_substrate.materials()) {
            if (mat.name() == d.material()) {
                c = mat.color();
                break;
            }
        }
        if (auto *it = m_tblDiels->item(r, 0))
            it->setIcon(StackupColorDelegate::colorIcon(c));
    }

    m_tblLayers->setRowCount(0);
    for (const Layer &l : m_substrate.layers()) {
        const int r = m_tblLayers->rowCount();
        m_tblLayers->insertRow(r);
        setItem(m_tblLayers, r, 0, l.name());
        setItem(m_tblLayers, r, 1, l.type());
        setItem(m_tblLayers, r, 2, l.material());
        setItem(m_tblLayers, r, 3, QString::number(l.layerNumber()));
        setItem(m_tblLayers, r, 4, l.datatype());
        setItem(m_tblLayers, r, 5, l.zminRaw().isEmpty() ? QString::number(l.zmin(), 'f', 4)
                                                         : l.zminRaw());
        setItem(m_tblLayers, r, 6, l.zmaxRaw().isEmpty() ? QString::number(l.zmax(), 'f', 4)
                                                         : l.zmaxRaw());
        setItem(m_tblLayers, r, 7, l.priorityRaw());
        setItem(m_tblLayers, r, kLayerRefCol, l.reference());
        setItem(m_tblLayers, r, kLayerRefEdgeCol, l.referenceEdge());
        setItem(m_tblLayers, r, 10, QString::number(l.zmin(), 'f', 4), true);
        setItem(m_tblLayers, r, 11, QString::number(l.zmax(), 'f', 4), true);

        QColor c;
        for (const Material &mat : m_substrate.materials()) {
            if (mat.name() == l.material()) {
                c = mat.color();
                break;
            }
        }
        if (auto *it = m_tblLayers->item(r, 0))
            it->setIcon(StackupColorDelegate::colorIcon(c));
    }

    m_tblDerived->setRowCount(0);
    for (const DerivedLayer &d : m_substrate.derivedLayers()) {
        const int r = m_tblDerived->rowCount();
        m_tblDerived->insertRow(r);
        setItem(m_tblDerived, r, 0, d.name);
        setItem(m_tblDerived, r, 1, QString::number(d.layerNumber));
        setItem(m_tblDerived, r, 2, d.operation);
        QStringList ops;
        for (const DerivedOperand &o : d.operands) {
            if (o.datatype.isEmpty())
                ops << QString::number(o.layer);
            else
                ops << QStringLiteral("%1/%2").arg(o.layer).arg(o.datatype);
        }
        setItem(m_tblDerived, r, 3, ops.join(QLatin1Char(',')));
    }

    m_tblTables->setRowCount(0);
    for (const ThermalTable &t : m_substrate.thermalTables()) {
        for (const ThermalTablePoint &p : t.points) {
            const int r = m_tblTables->rowCount();
            m_tblTables->insertRow(r);
            setItem(m_tblTables, r, 0, t.name);
            setItem(m_tblTables, r, 1, p.temperatureRaw);
            setItem(m_tblTables, r, 2, p.valueRaw);
        }
    }

    for (int i = 0; i < tables.size(); ++i)
        tables[i]->setEditTriggers(savedTriggers[i]);

    m_blockChangeSignals = false;
}

/*!*******************************************************************************************************************
 * \brief Reads all tables into m_substrate and resolves expressions.
 **********************************************************************************************************************/
void StackupEditor::collectModelFromTables()
{
    m_substrate.setDescription(m_edDescription->toPlainText().trimmed());

    m_substrate.variables().clear();
    for (int r = 0; r < m_tblVars->rowCount(); ++r) {
        StackupVariable v;
        v.name = itemText(m_tblVars, r, 0);
        v.valueRaw = itemText(m_tblVars, r, 1);
        v.type = itemText(m_tblVars, r, 2);
        v.minRaw = itemText(m_tblVars, r, 3);
        v.maxRaw = itemText(m_tblVars, r, 4);
        v.listRaw = itemText(m_tblVars, r, 5);
        v.stepRaw = itemText(m_tblVars, r, 6);
        v.description = itemText(m_tblVars, r, 7);
        if (!v.name.isEmpty())
            m_substrate.variables() << v;
    }

    m_substrate.materials().clear();
    for (int r = 0; r < m_tblMats->rowCount(); ++r) {
        Material m;
        m.setName(itemText(m_tblMats, r, 0));
        m.setType(itemText(m_tblMats, r, 1));
        m.setPermittivityRaw(itemText(m_tblMats, r, 2));
        m.setLossTangentRaw(itemText(m_tblMats, r, 3));
        m.setConductivityRaw(itemText(m_tblMats, r, 4));
        m.setRsRaw(itemText(m_tblMats, r, 5));
        m.setThermalConductivityRaw(itemText(m_tblMats, r, 6));
        m.setThermalConductivityXyRaw(itemText(m_tblMats, r, 7));
        m.setThermalConductivityZRaw(itemText(m_tblMats, r, 8));
        m.setThermalConductivityTable(itemText(m_tblMats, r, 9));
        m.setThermalConductivityTableXy(itemText(m_tblMats, r, 10));
        m.setThermalConductivityTableZ(itemText(m_tblMats, r, 11));
        m.setColorHex(itemText(m_tblMats, r, kColorCol));
        if (!m.name().isEmpty())
            m_substrate.materials() << m;
    }

    m_substrate.dielectrics().clear();
    for (int r = 0; r < m_tblDiels->rowCount(); ++r) {
        Dielectric d;
        d.setName(itemText(m_tblDiels, r, 0));
        d.setMaterial(itemText(m_tblDiels, r, 1));
        d.setThicknessRaw(itemText(m_tblDiels, r, 2));
        d.setZminRaw(itemText(m_tblDiels, r, 3));
        d.setZmaxRaw(itemText(m_tblDiels, r, 4));
        d.setBoundary(itemText(m_tblDiels, r, 5));
        d.setBoundaryDatatype(itemText(m_tblDiels, r, 6));
        d.setPriorityRaw(itemText(m_tblDiels, r, 7));
        d.setReference(itemText(m_tblDiels, r, kDielRefCol));
        d.setReferenceEdge(itemText(m_tblDiels, r, kDielRefEdgeCol));
        if (!d.name().isEmpty())
            m_substrate.dielectrics() << d;
    }

    m_substrate.layers().clear();
    for (int r = 0; r < m_tblLayers->rowCount(); ++r) {
        Layer l;
        l.setName(itemText(m_tblLayers, r, 0));
        l.setType(itemText(m_tblLayers, r, 1));
        l.setMaterial(itemText(m_tblLayers, r, 2));
        l.setLayerNumber(itemText(m_tblLayers, r, 3).toInt());
        l.setDatatype(itemText(m_tblLayers, r, 4));
        l.setZminRaw(itemText(m_tblLayers, r, 5));
        l.setZmaxRaw(itemText(m_tblLayers, r, 6));
        l.setPriorityRaw(itemText(m_tblLayers, r, 7));
        l.setReference(itemText(m_tblLayers, r, kLayerRefCol));
        l.setReferenceEdge(itemText(m_tblLayers, r, kLayerRefEdgeCol));
        if (!l.name().isEmpty())
            m_substrate.layers() << l;
    }

    m_substrate.derivedLayers().clear();
    for (int r = 0; r < m_tblDerived->rowCount(); ++r) {
        DerivedLayer d;
        d.name = itemText(m_tblDerived, r, 0);
        d.layerNumber = itemText(m_tblDerived, r, 1).toInt();
        d.operation = itemText(m_tblDerived, r, 2).toUpper();
        const QStringList ops = itemText(m_tblDerived, r, 3).split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (QString o : ops) {
            o = o.trimmed();
            DerivedOperand op;
            const int slash = o.indexOf(QLatin1Char('/'));
            if (slash > 0) {
                op.layer = o.left(slash).toInt();
                op.datatype = o.mid(slash + 1).trimmed();
            } else {
                op.layer = o.toInt();
            }
            d.operands << op;
        }
        if (!d.name.isEmpty())
            m_substrate.derivedLayers() << d;
    }

    m_substrate.thermalTables().clear();
    QHash<QString, int> tableIndex;
    for (int r = 0; r < m_tblTables->rowCount(); ++r) {
        const QString tname = itemText(m_tblTables, r, 0);
        if (tname.isEmpty())
            continue;
        if (!tableIndex.contains(tname)) {
            ThermalTable t;
            t.name = tname;
            tableIndex.insert(tname, m_substrate.thermalTables().size());
            m_substrate.thermalTables() << t;
        }
        ThermalTablePoint p;
        p.temperatureRaw = itemText(m_tblTables, r, 1);
        p.valueRaw = itemText(m_tblTables, r, 2);
        m_substrate.thermalTables()[tableIndex.value(tname)].points << p;
    }

    QString err;
    m_substrate.resolve({}, &err);
    m_substrate.setSchemaVersion(m_substrate.computeMinimumSchemaVersion());
    m_lblSchema->setText(tr("schema %1").arg(m_substrate.schemaVersion()));
    if (!err.isEmpty())
        QMessageBox::warning(this, tr("Resolve"), err);
}

/*!*******************************************************************************************************************
 * \brief Collects the model, resolves Z/values, and rebuilds read-only result columns.
 **********************************************************************************************************************/
void StackupEditor::refreshResolvedColumns()
{
    collectModelFromTables();
    rebuildTablesFromModel();
    markModified();
}

/*!*******************************************************************************************************************
 * \brief Appends an empty row to the current tab's table.
 **********************************************************************************************************************/
void StackupEditor::onAddRow()
{
    if (auto *t = currentTable()) {
        t->insertRow(t->rowCount());
        markModified();
        updateMoveRowButtons();
    }
}

/*!*******************************************************************************************************************
 * \brief Removes the selected row from the current tab's table.
 **********************************************************************************************************************/
void StackupEditor::onRemoveRow()
{
    if (auto *t = currentTable()) {
        const int r = t->currentRow();
        if (r >= 0) {
            t->removeRow(r);
            markModified();
            updateMoveRowButtons();
        }
    }
}

/*!*******************************************************************************************************************
 * \brief Moves the selected row one position up (legacy stack XML order).
 **********************************************************************************************************************/
void StackupEditor::onMoveRowUp()
{
    moveCurrentRow(-1);
}

/*!*******************************************************************************************************************
 * \brief Moves the selected row one position down (legacy stack XML order).
 **********************************************************************************************************************/
void StackupEditor::onMoveRowDown()
{
    moveCurrentRow(+1);
}

/*!*******************************************************************************************************************
 * \brief Swaps the selected table row with the neighbour at \a delta (-1 = up, +1 = down).
 *
 * Used for Dielectrics (and other tabs): legacy stackups without Reference place layers by
 * XML order, so a newly added row must be movable to the desired stack position.
 *
 * \param delta Row offset: -1 moves up, +1 moves down.
 **********************************************************************************************************************/
void StackupEditor::moveCurrentRow(int delta)
{
    QTableWidget *t = currentTable();
    if (!t || delta == 0)
        return;

    const int row = t->currentRow();
    if (row < 0)
        return;
    const int dest = row + delta;
    if (dest < 0 || dest >= t->rowCount())
        return;

    const int col = qMax(0, t->currentColumn());
    const int cols = t->columnCount();
    QString movedName;
    if (const QTableWidgetItem *nameItem = t->item(row, 0))
        movedName = nameItem->text().trimmed();

    m_blockChangeSignals = true;
    for (int c = 0; c < cols; ++c) {
        QTableWidgetItem *a = t->takeItem(row, c);
        QTableWidgetItem *b = t->takeItem(dest, c);
        t->setItem(row, c, b);
        t->setItem(dest, c, a);
    }
    m_blockChangeSignals = false;

    markModified();
    // Dielectrics / Layers: resulting Z depends on list order when Reference is empty.
    if (t == m_tblDiels || t == m_tblLayers) {
        refreshResolvedColumns();
        if (!movedName.isEmpty())
            selectStackItem(movedName, t == m_tblDiels ? QStringLiteral("dielectric")
                                                       : QStringLiteral("layer"));
        else {
            t->setCurrentCell(dest, col);
            t->selectRow(dest);
        }
    } else {
        t->setCurrentCell(dest, col);
        t->selectRow(dest);
    }
    updateMoveRowButtons();
}

/*!*******************************************************************************************************************
 * \brief Enables or disables Move Up / Move Down from the current selection.
 **********************************************************************************************************************/
void StackupEditor::updateMoveRowButtons()
{
    if (!m_btnMoveUp || !m_btnMoveDown)
        return;
    QTableWidget *t = currentTable();
    const int row = t ? t->currentRow() : -1;
    const int rows = t ? t->rowCount() : 0;
    m_btnMoveUp->setEnabled(t && row > 0);
    m_btnMoveDown->setEnabled(t && row >= 0 && row + 1 < rows);
}

/*!*******************************************************************************************************************
 * \brief Writes the current model to path and clears the modified flag.
 * \param path Destination XML file.
 * \return True on success.
 **********************************************************************************************************************/
bool StackupEditor::saveToPath(const QString &path)
{
    collectModelFromTables();
    if (!m_substrate.writeXmlFile(path)) {
        QMessageBox::critical(this, tr("Save"), tr("Failed to write:\n%1").arg(path));
        return false;
    }
    m_filePath = path;
    setModified(false);
    updateWindowTitle();
    emit stackupSaved(path);
    return true;
}

/*!*******************************************************************************************************************
 * \brief Saves to the current file path, or runs Save As when none is set.
 **********************************************************************************************************************/
void StackupEditor::onSave()
{
    if (m_filePath.isEmpty()) {
        onSaveAs();
        return;
    }
    saveToPath(m_filePath);
}

/*!*******************************************************************************************************************
 * \brief Asks for a path and saves the stackup XML.
 **********************************************************************************************************************/
void StackupEditor::onSaveAs()
{
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save Stackup XML"), m_filePath, tr("XML files (*.xml)"));
    if (path.isEmpty())
        return;
    saveToPath(path);
}

/*!*******************************************************************************************************************
 * \brief Prompts to save when the document is modified before close.
 * \return False when the user cancels; true otherwise.
 **********************************************************************************************************************/
bool StackupEditor::maybeSave()
{
    if (!m_modified)
        return true;

    const auto ret = QMessageBox::warning(
        this, tr("Unsaved changes"),
        tr("The stackup has been modified.\nDo you want to save your changes?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save);

    if (ret == QMessageBox::Save) {
        onSave();
        return !m_modified;
    }
    if (ret == QMessageBox::Cancel)
        return false;
    return true;
}

/*!*******************************************************************************************************************
 * \brief Offers to save unsaved changes before accepting the close.
 * \param event Close event (ignored when the user cancels).
 **********************************************************************************************************************/
void StackupEditor::closeEvent(QCloseEvent *event)
{
    if (maybeSave())
        event->accept();
    else
        event->ignore();
}

/*!*******************************************************************************************************************
 * \brief Selects a Dielectrics or Layers row by name (from SubstrateView click).
 * \param name Layer / dielectric name.
 * \param kind "dielectric" or layer kind string.
 **********************************************************************************************************************/
void StackupEditor::selectStackItem(const QString &name, const QString &kind)
{
    if (name.isEmpty())
        return;

    const QString k = kind.trimmed().toLower();
    QTableWidget *preferred = nullptr;
    if (k == QLatin1String("dielectric"))
        preferred = m_tblDiels;
    else
        preferred = m_tblLayers;

    auto selectIn = [this](QTableWidget *table, const QString &n) -> bool {
        if (!table)
            return false;
        for (int r = 0; r < table->rowCount(); ++r) {
            if (itemText(table, r, 0).compare(n, Qt::CaseInsensitive) == 0) {
                m_tabs->setCurrentWidget(table);
                table->setCurrentCell(r, 0);
                table->selectRow(r);
                if (auto *it = table->item(r, 0))
                    table->scrollToItem(it, QAbstractItemView::PositionAtCenter);
                table->setFocus(Qt::OtherFocusReason);
                return true;
            }
        }
        return false;
    };

    if (selectIn(preferred, name))
        return;
    // Fallback: name might live on the other tab (e.g. dielectric-type layer)
    if (preferred != m_tblLayers && selectIn(m_tblLayers, name))
        return;
    if (preferred != m_tblDiels && selectIn(m_tblDiels, name))
        return;
    if (selectIn(m_tblMats, name))
        return;
}

/*!*******************************************************************************************************************
 * \brief Clears selection on Dielectrics and Layers tables.
 **********************************************************************************************************************/
void StackupEditor::clearTableSelection()
{
    const QList<QTableWidget *> tables = {
        m_tblVars, m_tblMats, m_tblDiels, m_tblLayers, m_tblDerived, m_tblTables
    };
    for (QTableWidget *t : tables) {
        if (!t)
            continue;
        t->clearSelection();
        t->setCurrentCell(-1, -1);
    }
}

/*!*******************************************************************************************************************
 * \brief Esc clears stack highlight without closing; other keys use QDialog default.
 * \param event Key event.
 **********************************************************************************************************************/
void StackupEditor::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        clearTableSelection();
        emit clearStackHighlightRequested();
        event->accept();
        return; // do not close non-modal editor on Esc
    }
    QDialog::keyPressEvent(event);
}

/*!*******************************************************************************************************************
 * \brief Locates scripts/ads conversion helper next to the application.
 * \return Absolute script path, or empty when missing.
 **********************************************************************************************************************/
QString StackupEditor::resolveAdsConvertScript() const
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString nearExe = QDir(appDir).filePath(QStringLiteral("scripts/ads/ads_convert.py"));
    if (QFileInfo::exists(nearExe))
        return nearExe;

    // Shadow/build trees: walk up looking for scripts/ads/ads_convert.py
    QDir d(appDir);
    for (int i = 0; i < 6; ++i) {
        const QString p = d.filePath(QStringLiteral("scripts/ads/ads_convert.py"));
        if (QFileInfo::exists(p))
            return p;
        if (!d.cdUp())
            break;
    }
    return nearExe;
}

/*!*******************************************************************************************************************
 * \brief Returns a host Python suitable for ADS convert scripts.
 * \return Interpreter path from preferences or PATH.
 **********************************************************************************************************************/
QString StackupEditor::resolveHostPython() const
{
    QSettings settings = emstudioSettings();
    settings.beginGroup(QStringLiteral("Preferences"));
    const QString elmerPy = settings.value(QStringLiteral("ELMER_PYTHON")).toString().trimmed();
    const QString openemsPy = settings.value(QStringLiteral("OPENEMS_PYTHON")).toString().trimmed();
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

    if (usable(elmerPy))
        return elmerPy;
    if (usable(openemsPy))
        return openemsPy;

    const QString py3 = QStandardPaths::findExecutable(QStringLiteral("python3"));
    if (usable(py3))
        return py3;

    const QString fromPath = QStandardPaths::findExecutable(QStringLiteral("python"));
    if (usable(fromPath))
        return fromPath;

#ifdef Q_OS_WIN
    const QString pyLauncher = QStandardPaths::findExecutable(QStringLiteral("py"));
    if (usable(pyLauncher))
        return pyLauncher;
    return QStringLiteral("python");
#else
    return QStringLiteral("python3");
#endif
}

/*!*******************************************************************************************************************
 * \brief Runs the ADS convert script with args and captures stdout/stderr.
 * \param args       Arguments after the script path.
 * \param stdoutText Optional stdout sink.
 * \param stderrText Optional stderr sink.
 * \return True when the process exits with code 0.
 **********************************************************************************************************************/
bool StackupEditor::runAdsConvert(const QStringList &args, QString *stdoutText, QString *stderrText)
{
    const QString script = resolveAdsConvertScript();
    if (!QFileInfo::exists(script)) {
        QMessageBox::critical(this, tr("ADS convert"),
                              tr("ads_convert.py not found:\n%1\n\n"
                                 "Ensure scripts/ads/ is deployed next to EMStudio.")
                                  .arg(script));
        return false;
    }

    QString python = resolveHostPython();
    QStringList fullArgs;
    if (QFileInfo(python).fileName().compare(QStringLiteral("py"), Qt::CaseInsensitive) == 0
        || QFileInfo(python).fileName().compare(QStringLiteral("py.exe"), Qt::CaseInsensitive) == 0) {
        fullArgs << QStringLiteral("-3");
    }
    fullArgs << script << args;

    QProcess proc;
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    proc.start(python, fullArgs);
    if (!proc.waitForStarted(8000)) {
        QMessageBox::critical(this, tr("ADS convert"),
                              tr("Failed to start Python:\n%1").arg(python));
        return false;
    }
    if (!proc.waitForFinished(120000)) {
        proc.kill();
        QMessageBox::critical(this, tr("ADS convert"), tr("Conversion timed out."));
        return false;
    }

    if (stdoutText)
        *stdoutText = QString::fromUtf8(proc.readAllStandardOutput()).trimmed();
    if (stderrText)
        *stderrText = QString::fromUtf8(proc.readAllStandardError()).trimmed();

    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        QMessageBox::critical(
            this, tr("ADS convert failed"),
            tr("Command:\n%1 %2\n\n%3")
                .arg(python, fullArgs.join(QLatin1Char(' ')),
                     stderrText ? *stderrText : QString()));
        return false;
    }
    return true;
}

/*!*******************************************************************************************************************
 * \brief Loads an imported stackup XML into the editor.
 * \param xmlPath     Path to the XML file.
 * \param sourceLabel Label for error/status messages.
 * \return True on successful parse and display.
 **********************************************************************************************************************/
bool StackupEditor::loadImportedXml(const QString &xmlPath, const QString &sourceLabel)
{
    Substrate imported;
    if (!imported.parseXmlFile(xmlPath)) {
        QMessageBox::critical(this, tr("Import failed"),
                              tr("Could not parse imported XML:\n%1").arg(xmlPath));
        return false;
    }

    m_substrate = imported;
    m_filePath.clear(); // force Save As — never overwrite silently
    m_blockChangeSignals = true;
    m_edDescription->setPlainText(m_substrate.description().isEmpty()
                                 ? tr("Imported from %1").arg(sourceLabel)
                                 : m_substrate.description());
    rebuildTablesFromModel();
    m_lblSchema->setText(tr("schema %1").arg(m_substrate.computeMinimumSchemaVersion()));
    m_blockChangeSignals = false;
    setModified(true);
    setWindowTitle(tr("Stackup Editor — imported from %1 *").arg(sourceLabel));
    return true;
}

/*!*******************************************************************************************************************
 * \brief Imports ADS Momentum *.subst (+ materials.matdb) via the convert script.
 **********************************************************************************************************************/
void StackupEditor::onImportAdsSubst()
{
    // GCOVR_EXCL_START — QFileDialog / QMessageBox interactive ADS import
    if (!maybeSave())
        return;

    const QString subst = QFileDialog::getOpenFileName(
        this, tr("Import ADS Momentum Substrate"),
        QFileInfo(m_filePath).absolutePath(),
        tr("ADS substrate (*.subst);;All files (*.*)"));
    if (subst.isEmpty())
        return;

    const QString matdb = QDir(QFileInfo(subst).absolutePath()).filePath(QStringLiteral("materials.matdb"));
    if (!QFileInfo::exists(matdb)) {
        QMessageBox::critical(
            this, tr("Import"),
            tr("Could not find materials.matdb next to %1.\n\n"
               "A *.subst file always requires materials.matdb in the same folder.")
                .arg(QFileInfo(subst).fileName()));
        return;
    }

    bool ok = false;
    const double air = QInputDialog::getDouble(
        this, tr("Top Air Thickness"),
        tr("Thickness of the open-boundary AIR region above the stack (um):"),
        300.0, 0.0, 1e6, 2, &ok);
    if (!ok)
        return;

    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        QMessageBox::critical(this, tr("Import"), tr("Could not create temporary directory."));
        return;
    }
    const QString outXml = QDir(tmp.path()).filePath(QStringLiteral("imported.xml"));

    QString out, err;
    if (!runAdsConvert(QStringList()
                           << QStringLiteral("import-subst") << subst << outXml
                           << QStringLiteral("--air") << QString::number(air),
                       &out, &err))
        return;

    if (!loadImportedXml(outXml, QFileInfo(subst).fileName()))
        return;

    if (!err.trimmed().isEmpty()) {
        QMessageBox::information(this, tr("Import warnings"),
                                 tr("Imported with warnings:\n\n%1").arg(err));
    } else {
        QMessageBox::information(this, tr("Import complete"),
                                 tr("Stackup imported successfully.\nUse Save As… to store the XML."));
    }
    // GCOVR_EXCL_STOP
}

/*!*******************************************************************************************************************
 * \brief Imports ADS Momentum *.ltd via the convert script.
 **********************************************************************************************************************/
void StackupEditor::onImportAdsLtd()
{
    // GCOVR_EXCL_START — QFileDialog / QMessageBox interactive ADS import
    if (!maybeSave())
        return;

    const QString ltd = QFileDialog::getOpenFileName(
        this, tr("Import ADS Momentum Technology"),
        QFileInfo(m_filePath).absolutePath(),
        tr("ADS technology (*.ltd);;All files (*.*)"));
    if (ltd.isEmpty())
        return;

    bool ok = false;
    const double air = QInputDialog::getDouble(
        this, tr("Top Air Thickness"),
        tr("Thickness of the open-boundary AIR region above the stack (um):"),
        300.0, 0.0, 1e6, 2, &ok);
    if (!ok)
        return;

    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        QMessageBox::critical(this, tr("Import"), tr("Could not create temporary directory."));
        return;
    }
    const QString outXml = QDir(tmp.path()).filePath(QStringLiteral("imported.xml"));

    QString out, err;
    if (!runAdsConvert(QStringList()
                           << QStringLiteral("import-ltd") << ltd << outXml
                           << QStringLiteral("--air") << QString::number(air),
                       &out, &err))
        return;

    if (!loadImportedXml(outXml, QFileInfo(ltd).fileName()))
        return;

    if (!err.trimmed().isEmpty()) {
        QMessageBox::information(this, tr("Import warnings"),
                                 tr("Imported with warnings:\n\n%1").arg(err));
    } else {
        QMessageBox::information(this, tr("Import complete"),
                                 tr("Stackup imported successfully.\nUse Save As… to store the XML."));
    }
    // GCOVR_EXCL_STOP
}

/*!*******************************************************************************************************************
 * \brief Exports the current stackup to ADS *.subst + materials.matdb.
 **********************************************************************************************************************/
void StackupEditor::onExportAdsSubst()
{
    // GCOVR_EXCL_START — QFileDialog / QMessageBox interactive ADS export
    collectModelFromTables();

    QString start = m_filePath;
    if (start.isEmpty())
        start = QDir::homePath() + QStringLiteral("/stackup.subst");
    else
        start = QFileInfo(m_filePath).absolutePath() + QStringLiteral("/")
                + QFileInfo(m_filePath).completeBaseName() + QStringLiteral(".subst");

    const QString subst = QFileDialog::getSaveFileName(
        this, tr("Export ADS Momentum Substrate"), start,
        tr("ADS substrate (*.subst)"));
    if (subst.isEmpty())
        return;

    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        QMessageBox::critical(this, tr("Export"), tr("Could not create temporary directory."));
        return;
    }
    const QString tmpXml = QDir(tmp.path()).filePath(QStringLiteral("export.xml"));
    if (!m_substrate.writeXmlFile(tmpXml)) {
        QMessageBox::critical(this, tr("Export"), tr("Failed to write temporary XML."));
        return;
    }

    QString out, err;
    if (!runAdsConvert(QStringList()
                           << QStringLiteral("export-subst") << tmpXml << subst,
                       &out, &err))
        return;

    QMessageBox::information(
        this, tr("Export complete"),
        tr("Wrote:\n%1\n\n%2")
            .arg(out.isEmpty() ? subst : out,
                 err.isEmpty()
                     ? tr("Open in ADS and verify the stackup.")
                     : err));
    // GCOVR_EXCL_STOP
}
