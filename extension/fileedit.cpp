/*!*******************************************************************************************************************
 * \file fileedit.cpp
 * \brief Implementation of the FileEdit property editor.
 *
 *  Property-browser editors maintained as part of EMStudio.
 *
 *  Copyright (C) 2023–2026 IHP Authors
 *
 *  SPDX-License-Identifier: BSD-3-Clause
 *
 *  Redistribution and use in source and binary forms, with or without
 *  modification, are permitted provided that the following conditions are met:
 *
 *  1. Redistributions of source code must retain the above copyright notice,
 *     this list of conditions and the following disclaimer.
 *
 *  2. Redistributions in binary form must reproduce the above copyright notice,
 *     this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *
 *  3. Neither the name of the copyright holder nor the names of its
 *     contributors may be used to endorse or promote products derived from
 *     this software without specific prior written permission.
 *
 *  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 *  AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 *  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 *  ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 *  LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 *  CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 *  SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 *  INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 *  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 *  ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 *  POSSIBILITY OF SUCH DAMAGE.
 **********************************************************************************************************************/

#include "fileedit.h"
#include "wslHelper.h"

#include <QLabel>
#include <QPalette>
#include <QPainter>
#include <QHBoxLayout>
#include <QFileDialog>
#include <QFocusEvent>
#include <QComboBox>
#include <QColorDialog>

/*! \brief Builds the line edit and browse button for the requested editor kind. */
FileEdit::FileEdit(QWidget *parent, TYPE type)
    : QWidget(parent),
      type(type)
{
    QHBoxLayout *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    theLineEdit = new QLineEditD2(this);
    theLineEdit->setSizePolicy(QSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred));

    if(type == COLOR) {
        iconBox = new QLabel(this);
        //iconBox->setMaximumHeight(17);
        //iconBox->setStyleSheet("QComboBox::drop-down { padding: 2px 1px 1px 1px; width: 0px; border-style: none}");
        iconBox->setSizePolicy(QSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred));
        //iconBox->view()->setTextElideMode(Qt::ElideRight);
        //iconBox->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        layout->addWidget(iconBox);
    }

    button = new QToolButton(this);
    button->setSizePolicy(QSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred));
    button->setText(QLatin1String("..."));
    layout->addWidget(theLineEdit);
    layout->addWidget(button);
    theLineEdit->setFocusProxy(this);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);

    if(type == PASSWORD) {
        button->setVisible(false);
        theLineEdit->setEchoMode(QLineEdit::Password);
    }

    connect(theLineEdit, SIGNAL(textEdited(const QString &)),
                this, SIGNAL(filePathChanged(const QString &)));

    connect(theLineEdit, SIGNAL(mouseDoubleClickSignal(QMouseEvent *)),
        this, SLOT(mouseDoubleClickSlot(QMouseEvent *)));

    connect(button, SIGNAL(clicked()),
                this, SLOT(buttonClicked()));
}

/*void FileEdit::~FileEdit()
{
    if(iconBox) delete iconBox;
    if(theLineEdit) delete theLineEdit;
    if(button) delete button;
}*/

/*! \brief Opens the same dialog as the browse button. */
void FileEdit::mouseDoubleClickSlot(QMouseEvent *)
{
    buttonClicked();
}

/*! \brief Paints the colour swatch beside the line edit. */
void FileEdit::setIconColor(const QColor &color)
{
    QPixmap pix = QPixmap( 17, 17 );
    pix.fill(color);
    QPainter paint(&pix);
    paint.setPen( QPen( QBrush(Qt::black), 1 ) );
    paint.drawRect( 0, 0, 16, 16 );

    iconBox->setPixmap(pix);
}

/*! \brief Returns text colour: readable paths green, missing paths red, colours as the colour value. */
QPalette FileEdit::getNetlistPalette(QString path)
{
    QPalette pal;

    if (type != COLOR && type != PASSWORD) {

#ifdef Q_OS_WIN
        const QString distro = QString::fromLocal8Bit(qgetenv("EMSTUDIO_WSL_DISTRO")).trimmed();
        const bool readable = isReadableLocalThenWsl(path, distro, 8000);
#else
        const bool readable = QFileInfo(path).isReadable();
#endif

        pal.setColor(QPalette::Text, readable ? Qt::darkGreen : Qt::red);
        return pal;
    }

    if (type != COLOR) {
        pal.setColor(QPalette::Text, QColor("black"));
        return pal;
    }

    QColor colorId = QColor(path);
    if (!colorId.isValid())
        colorId = QColor("black");

    pal.setColor(QPalette::Text, colorId);
    return pal;
}

/*! \brief Opens the file, folder or colour dialog and applies the chosen value. */
void FileEdit::buttonClicked()
{
    QString filePath;
    if( type == FOLDER )
    {
        filePath = QFileDialog::getExistingDirectory(this, tr("Choose a folder"), theLineEdit->text() );
    }
    else if( type == FILE )
    {
        filePath = QFileDialog::getOpenFileName(this, tr("Choose a file"), theLineEdit->text(), theFilter);
    }
    else if( type == COLOR )
    {
        QColor colorId = QColorDialog::getColor();
        if(colorId.isValid()) {
            setIconColor(colorId);
            filePath = colorId.name();
        }
        else {
            return;
        }
    }

    if (filePath.isNull())
        return;

    theLineEdit->setText(filePath);

    if(type != COLOR ) {
        theLineEdit->setPalette(getNetlistPalette(filePath));
    }
    else {
        QPalette pal;
        pal.setColor(QPalette::Text, QColor(filePath));
        theLineEdit->setPalette(pal);
    }
    emit filePathChanged(filePath);
}

/*! \brief Forwards focus to the line edit and selects all on Tab. */
void FileEdit::focusInEvent(QFocusEvent *e)
{
    theLineEdit->event(e);
    if (e->reason() == Qt::TabFocusReason || e->reason() == Qt::BacktabFocusReason) {
        theLineEdit->selectAll();
    }
    QWidget::focusInEvent(e);
}

/*! \brief Forwards focus loss to the line edit. */
void FileEdit::focusOutEvent(QFocusEvent *e)
{
    theLineEdit->event(e);
    QWidget::focusOutEvent(e);
}

/*! \brief Forwards key presses to the line edit. */
void FileEdit::keyPressEvent(QKeyEvent *e)
{
    theLineEdit->event(e);
}

/*! \brief Forwards key releases to the line edit. */
void FileEdit::keyReleaseEvent(QKeyEvent *e)
{
    theLineEdit->event(e);
}

/*! \brief Stores the keyword list for this editor. */
void FileEdit::setKeywords(const QString &keys)
{
    m_keywords = keys;
}



