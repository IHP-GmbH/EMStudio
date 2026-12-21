/*!*******************************************************************************************************************
 * \file fileedit.h
 * \brief Line edit with a browse button for file, folder, colour, keyword, run-mode and password properties.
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

#ifndef FILEEDIT_H
#define FILEEDIT_H

#include <QDebug>
#include <QToolButton>

#include "qlineeditd2.h"

class QLabel;

/*!*******************************************************************************************************************
 * \class FileEdit
 * \brief Line edit with a browse button for file, folder, colour, keyword, run-mode and password values.
 **********************************************************************************************************************/
class FileEdit : public QWidget
{
    Q_OBJECT
public:
    enum TYPE{FILE, FOLDER, COLOR, KEYWORDS, RUNMODE, PASSWORD};

    FileEdit(QWidget *parent = 0, TYPE type = FILE);
    //virtual ~FileEdit();

    void                    setFilePath(const QString &);
    QString                 filePath() const;
    void                    setFilter(const QString &);
    QString                 filter() const;
    QToolButton*            getButton() const;
    TYPE                    getType() const;
    void                    setDialogTitle(const QString &);
    void                    setIconColor(const QColor &color);

    QString                 getRunMode() const;
    void                    setRunMode(const QString &mode);

    void                    setKeywords(const QString &keys);
    QString                 getKeywords() const;
    void                    emitFilePathChanged(const QString &str);

signals:
    void                    filePathChanged(const QString &filePath);

protected:
    void                    focusInEvent(QFocusEvent *e);
    void                    focusOutEvent(QFocusEvent *e);
    void                    keyPressEvent(QKeyEvent *e);
    void                    keyReleaseEvent(QKeyEvent *e);

private slots:
    void                    buttonClicked();
    void                    mouseDoubleClickSlot(QMouseEvent *);

private:
    QPalette                getNetlistPalette(QString path);

private:
    QLineEditD2*            theLineEdit;
    QString                 theFilter;
    TYPE                    type;
    QToolButton*            button;
    QString                 m_title;
    QString                 m_runMode;
    QString                 m_keywords;
    QLabel*                 iconBox;    
};

/*! \brief Returns the editor kind. */
inline FileEdit::TYPE FileEdit::getType() const
{
    return type;
}

/*! \brief Sets the displayed path and updates the text colour from readability. */
inline void FileEdit::setFilePath(const QString &filePath)
{
    if(theLineEdit->text() != filePath) {
        theLineEdit->setText(filePath);
        theLineEdit->setPalette(getNetlistPalette(filePath));
    }
}

/*! \brief Stores the run mode shown by this editor. */
inline void FileEdit::setRunMode(const QString &mode)
{
    m_runMode = mode;
}

/*! \brief Returns the current line-edit text. */
inline QString FileEdit::filePath() const
{
    return theLineEdit->text();
}

/*! \brief Stores the file-dialog filter. */
inline void FileEdit::setFilter(const QString &filter)
{
    theFilter = filter;
}

/*! \brief Returns the file-dialog filter. */
inline QString FileEdit::filter() const
{
    return theFilter;
}

/*! \brief Returns the browse button. */
inline QToolButton* FileEdit::getButton() const
{
    return button;
}

/*! \brief Stores the dialog title used when browsing. */
inline void FileEdit::setDialogTitle(const QString &title)
{
    m_title = title;
}

/*! \brief Returns the stored run mode. */
inline QString FileEdit::getRunMode() const
{
    return m_runMode;
}

/*! \brief Returns the stored keyword list. */
inline QString FileEdit::getKeywords() const
{    
    return m_keywords;
}

/*! \brief Emits filePathChanged with the given text. */
inline void FileEdit::emitFilePathChanged(const QString &str)
{
    emit filePathChanged(str);
}

#endif
