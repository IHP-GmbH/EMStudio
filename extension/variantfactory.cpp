/*!*******************************************************************************************************************
 * \file variantfactory.cpp
 * \brief Implementation of VariantFactory.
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

#include <QDebug>
    #include <QComboBox>
    #include <QFileInfo>
    #include <QMessageBox>

    #include "variantfactory.h"
    #include "variantmanager.h"
    #include "fileedit.h"

    #include "QtPropertyBrowser/SciDoubleSpinBox.h"

    /*! \brief Deletes the FileEdit widgets created by this factory. */
    VariantFactory::~VariantFactory()
    {
        QList<FileEdit *> editors = theEditorToProperty.keys();
        QListIterator<FileEdit *> it(editors);
        while (it.hasNext())
            delete it.next();
    }

    /*! \brief Connects value and attribute changes, then the base factory. */
    void VariantFactory::connectPropertyManager(QtVariantPropertyManager *manager)
    {
        connect(manager, SIGNAL(valueChanged(QtProperty *, const QVariant &)),
                    this, SLOT(slotPropertyChanged(QtProperty *, const QVariant &)));
        connect(manager, SIGNAL(attributeChanged(QtProperty *, const QString &, const QVariant &)),
                    this, SLOT(slotPropertyAttributeChanged(QtProperty *, const QString &, const QVariant &)));
        QtVariantEditorFactory::connectPropertyManager(manager);
    }

    /*! \brief Creates a FileEdit or SciDoubleSpinBox for the property type. */
    QWidget *VariantFactory::createEditor(QtVariantPropertyManager *manager,
                                          QtProperty *property,
                                          QWidget *parent)
    {
        if (manager->propertyType(property) == QVariant::Double) {
            auto *w = new SciDoubleSpinBox(parent);

            applyDoubleAttributes(w, manager, property);
            w->setValue(manager->value(property).toDouble());

            theCreatedDoubleEditors[property].append(w);
            theDoubleEditorToProperty[w] = property;

            connect(w, SIGNAL(valueChanged(double)),
                    this, SLOT(slotSetDoubleValue(double)));
            connect(w, SIGNAL(destroyed(QObject*)),
                    this, SLOT(slotDoubleEditorDestroyed(QObject*)));

            return w;
        }

        if (manager->propertyType(property) == VariantManager::filePathTypeId()) {
            FileEdit *editor = nullptr;

            if (property->whatsThis() == QLatin1String("folder")) {
                editor = new FileEdit(parent, FileEdit::FOLDER);
            } else if (property->whatsThis() == QLatin1String("color")) {
                editor = new FileEdit(parent, FileEdit::COLOR);
                editor->setIconColor(property->valueColor());
            } else if (property->whatsThis() == QLatin1String("keywords")) {
                editor = new FileEdit(parent, FileEdit::KEYWORDS);
                editor->setKeywords(property->toolTip());
            } else if (property->whatsThis() == QLatin1String("runmode")) {
                editor = new FileEdit(parent, FileEdit::RUNMODE);
            } else if (property->whatsThis() == QLatin1String("password")) {
                editor = new FileEdit(parent, FileEdit::PASSWORD);
            } else {
                editor = new FileEdit(parent, FileEdit::FILE);
            }

            QPalette pal;
            if (property->whatsThis() != QLatin1String("color") &&
                property->whatsThis() != QLatin1String("keywords"))
            {
                if (QFileInfo(manager->value(property).toString()).isReadable())
                    pal.setColor(QPalette::Text, Qt::blue);
                else
                    pal.setColor(QPalette::Text, Qt::red);
            } else {
                QColor colorId = QColor(manager->value(property).toString());
                pal.setColor(QPalette::Text, colorId.isValid() ? colorId : Qt::black);
            }

            editor->setPalette(pal);

            editor->setDialogTitle(property->statusTip());
            editor->setFilePath(manager->value(property).toString());
            editor->setFilter(manager->attributeValue(property, QLatin1String("filter")).toString());

            theCreatedEditors[property].append(editor);
            theEditorToProperty[editor] = property;

            connect(editor, SIGNAL(filePathChanged(const QString &)),
                    this, SLOT(slotSetValue(const QString &)));
            connect(editor, SIGNAL(destroyed(QObject *)),
                    this, SLOT(slotEditorDestroyed(QObject *)));

            return editor;
        }

        return QtVariantEditorFactory::createEditor(manager, property, parent);
    }

    /*! \brief Disconnects the manager from this factory. */
    void VariantFactory::disconnectPropertyManager(QtVariantPropertyManager *manager)
    {
        disconnect(manager, SIGNAL(valueChanged(QtProperty *, const QVariant &)),
                    this, SLOT(slotPropertyChanged(QtProperty *, const QVariant &)));
        disconnect(manager, SIGNAL(attributeChanged(QtProperty *, const QString &, const QVariant &)),
                    this, SLOT(slotPropertyAttributeChanged(QtProperty *, const QString &, const QVariant &)));
        QtVariantEditorFactory::disconnectPropertyManager(manager);
    }

    /*! \brief Pushes the new value into the open editors. */
    void VariantFactory::slotPropertyChanged(QtProperty *property,
                    const QVariant &value)
    {
        if (theCreatedDoubleEditors.contains(property)) {
            const QList<SciDoubleSpinBox*> editors = theCreatedDoubleEditors[property];
            for (SciDoubleSpinBox* ed : editors) {
                QSignalBlocker guard(ed);
                ed->setValue(value.toDouble());
            }
        }

        if (!theCreatedEditors.contains(property))
            return;

        QList<FileEdit *> editors = theCreatedEditors[property];
        QListIterator<FileEdit *> itEditor(editors);
        while (itEditor.hasNext())
            itEditor.next()->setFilePath(value.toString());
    }

    /*! \brief Applies double attributes or the file filter to open editors. */
    void VariantFactory::slotPropertyAttributeChanged(QtProperty *property,
                const QString &attribute, const QVariant &value)
    {
        if (theCreatedDoubleEditors.contains(property)) {
            QtVariantPropertyManager *mgr = propertyManager(property);
            const QList<SciDoubleSpinBox*> editors = theCreatedDoubleEditors[property];
            for (SciDoubleSpinBox* ed : editors) {
                QSignalBlocker guard(ed);
                applyDoubleAttributes(ed, mgr, property);
            }
        }

        if (!theCreatedEditors.contains(property))
            return;

        if (attribute != QLatin1String("filter"))
            return;

        QList<FileEdit *> editors = theCreatedEditors[property];
        QListIterator<FileEdit *> itEditor(editors);
        while (itEditor.hasNext())
            itEditor.next()->setFilter(value.toString());
    }

    /*! \brief Writes the FileEdit value back into the property. */
    void VariantFactory::slotSetValue(const QString &value)
    {
        QObject *object = sender();
        QMap<FileEdit *, QtProperty *>::ConstIterator itEditor =
                    theEditorToProperty.constBegin();
        while (itEditor != theEditorToProperty.constEnd()) {
            if (itEditor.key() == object) {
                QtProperty *property = itEditor.value();
                QtVariantPropertyManager *manager = propertyManager(property);
                if (!manager)
                    return;

                FileEdit *editor = static_cast<FileEdit*> (object);

                QPalette pal;
                FileEdit::TYPE type = editor->getType();
                if(type != FileEdit::COLOR && type != FileEdit::KEYWORDS) {
                    if(QFileInfo(value).isReadable()) {
                        pal.setColor(QPalette::Text, Qt::blue);
                    }
                    else {
                        pal.setColor(QPalette::Text, Qt::red);
                    }
                }
                else if(type != FileEdit::KEYWORDS) {
                    pal.setColor(QPalette::Text, QColor(value));
                    editor->setIconColor(value);
                    property->setColor(QColor(value));
                }

                editor->setPalette(pal);
                object = static_cast<QObject*> (editor);

                if(type != FileEdit::KEYWORDS) {
                    manager->setValue(property, value);
                }
                else {
                    QString keywords = editor->getKeywords();
                    property->setToolTip(keywords);
                }

                return;
            }
            itEditor++;
        }
    }

    /*! \brief Drops a destroyed FileEdit from the factory maps. */
    void VariantFactory::slotEditorDestroyed(QObject *object)
    {
        QMap<FileEdit *, QtProperty *>::ConstIterator itEditor =
                    theEditorToProperty.constBegin();
        while (itEditor != theEditorToProperty.constEnd()) {
            if (itEditor.key() == object) {
                FileEdit *editor = itEditor.key();
                QtProperty *property = itEditor.value();
                theEditorToProperty.remove(editor);
                theCreatedEditors[property].removeAll(editor);
                if (theCreatedEditors[property].isEmpty())
                    theCreatedEditors.remove(property);
                return;
            }
            itEditor++;
        }
    }

    /*! \brief Copies decimals, range and step onto a SciDoubleSpinBox. */
    void VariantFactory::applyDoubleAttributes(SciDoubleSpinBox* w,
                                               QtVariantPropertyManager* mgr,
                                               QtProperty* prop)
    {
        // decimals (enforce at least 12)
        int decimals = mgr->attributeValue(prop, QLatin1String("decimals")).toInt();
        if (decimals < 12) decimals = 12;

        // read attributes defensively (attributeValue() can be invalid → 0.0)
        const QVariant minAttr = mgr->attributeValue(prop, QLatin1String("minimum"));
        const QVariant maxAttr = mgr->attributeValue(prop, QLatin1String("maximum"));

        bool minOk = minAttr.isValid();
        bool maxOk = maxAttr.isValid();

        double minimum = minOk ? minAttr.toDouble() : -std::numeric_limits<double>::max();
        double maximum = maxOk ? maxAttr.toDouble() :  std::numeric_limits<double>::max();

        // if either missing or degenerate, use full range
        if (!(minOk && maxOk) || minimum >= maximum) {
            minimum = -std::numeric_limits<double>::max();
            maximum =  std::numeric_limits<double>::max();
        }

        const QVariant stepAttr = mgr->attributeValue(prop, QLatin1String("singleStep"));
        const double step = stepAttr.isValid() ? stepAttr.toDouble() : 0.0;

        w->setDecimals(decimals);
        w->setRange(minimum, maximum);
        if (step > 0.0) w->setSingleStep(step);

        // Optional debug to confirm:
        // qDebug() << prop->propertyName() << "dec" << decimals << "min" << minimum << "max" << maximum;
    }

    /*! \brief Writes the spin-box value back into the property. */
    void VariantFactory::slotSetDoubleValue(double v)
    {
        QObject *object = sender();
        auto it = theDoubleEditorToProperty.constFind(static_cast<SciDoubleSpinBox*>(object));
        if (it == theDoubleEditorToProperty.constEnd())
            return;

        QtProperty *property = it.value();
        QtVariantPropertyManager *mgr = propertyManager(property);
        if (!mgr) return;

        mgr->setValue(property, v);
    }

    /*! \brief Drops a destroyed spin box from the factory maps. */
    void VariantFactory::slotDoubleEditorDestroyed(QObject *object)
    {
        SciDoubleSpinBox *editor = static_cast<SciDoubleSpinBox*>(object);
        auto it = theDoubleEditorToProperty.find(editor);
        if (it == theDoubleEditorToProperty.end())
            return;

        QtProperty *property = it.value();
        theDoubleEditorToProperty.erase(it);
        theCreatedDoubleEditors[property].removeAll(editor);
        if (theCreatedDoubleEditors[property].isEmpty())
            theCreatedDoubleEditors.remove(property);
    }

