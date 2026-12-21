/*!*******************************************************************************************************************
 * \file variantmanager.cpp
 * \brief Implementation of VariantManager.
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

#include <cmath>

#include "variantmanager.h"

#include <QLocale>
#include <algorithm>

class FilePathPropertyType
{
};

Q_DECLARE_METATYPE(FilePathPropertyType)

/*! \brief Returns the QMetaType id of the file-path property. */
int VariantManager::filePathTypeId()
{
    return qMetaTypeId<FilePathPropertyType>();
}

/*! \brief Accepts the file-path type in addition to the base types. */
bool VariantManager::isPropertyTypeSupported(int propertyType) const
{
    if (propertyType == filePathTypeId())
        return true;
    return QtVariantPropertyManager::isPropertyTypeSupported(propertyType);
}

/*! \brief Stores file-path properties as strings. */
int VariantManager::valueType(int propertyType) const
{
    if (propertyType == filePathTypeId())
        return QVariant::String;
    return QtVariantPropertyManager::valueType(propertyType);
}

/*! \brief Returns the stored file-path string. */
QVariant VariantManager::value(const QtProperty *property) const
{
    if (theValues.contains(property))
        return theValues[property].value;
    return QtVariantPropertyManager::value(property);
}

/*! \brief Adds a filter attribute to file-path properties. */
QStringList VariantManager::attributes(int propertyType) const
{
    if (propertyType == filePathTypeId()) {
        QStringList attr;
        attr << QLatin1String("filter");
        return attr;
    }
    return QtVariantPropertyManager::attributes(propertyType);
}

/*! \brief The filter attribute is a string. */
int VariantManager::attributeType(int propertyType, const QString &attribute) const
{
    if (propertyType == filePathTypeId()) {
        if (attribute == QLatin1String("filter"))
            return QVariant::String;
        return 0;
    }
    return QtVariantPropertyManager::attributeType(propertyType, attribute);
}

/*! \brief Returns the stored filter of a file-path property. */
QVariant VariantManager::attributeValue(const QtProperty *property, const QString &attribute)
{
    if (theValues.contains(property)) {
        if (attribute == QLatin1String("filter"))
            return theValues[property].filter;
        return QVariant();
    }
    return QtVariantPropertyManager::attributeValue(property, attribute);
}

/*! \brief Formats a double as a compact mantissa and exponent. */
static inline QString formatScientificCompact(double v, int mantissaSigDigits = 2)
{
    if (v == 0.0)
        return QStringLiteral("0");

    const double av = std::abs(v);
    const int exp10 = int(std::floor(std::log10(av)));
    const double mantissa = v / std::pow(10.0, exp10);

    // 'g' => compact mantissa, no trailing zeros
    QString m = QLocale::c().toString(mantissa, 'g', mantissaSigDigits);

    // Build exponent like e+10 / e-6
    const QString e = QStringLiteral("e%1%2")
                          .arg(exp10 >= 0 ? QLatin1Char('+') : QLatin1Char('-'))
                          .arg(std::abs(exp10));

    return m + e;
}

/*! \brief Shows file paths as text and large or small doubles in compact scientific notation. */
QString VariantManager::valueText(const QtProperty *property) const
{
    if (propertyType(property) == QVariant::Double) {
        const double v = QtVariantPropertyManager::value(property).toDouble();
        const double av = std::abs(v);

        const bool useSci = (av != 0.0) && (av >= 1e6 || av < 1e-3);

        if (useSci) {
            return formatScientificCompact(v, /*mantissaSigDigits=*/2);
        }

        int decimals = QtVariantPropertyManager::attributeValue(
                           property, QLatin1String("decimals")).toInt();
        decimals = std::max(decimals, 12);

        QString s = QLocale::c().toString(v, 'f', decimals);

        while (s.contains('.') && s.endsWith('0')) s.chop(1);
        if (s.endsWith('.')) s.chop(1);
        return s;
    }

    if (propertyType(property) == filePathTypeId())
        return value(property).toString();

    return QtVariantPropertyManager::valueText(property);
}


/*! \brief Stores a file-path string, otherwise uses the base manager. */
void VariantManager::setValue(QtProperty *property, const QVariant &val)
{
    if (theValues.contains(property)) {
        if (val.type() != QVariant::String && !val.canConvert(QVariant::String))
            return;
#if QT_VERSION >= 0x050000
        QString str = val.value<QString>();
#else
        QString str = qVariantValue<QString>(val);
#endif
        Data d = theValues[property];
        if (d.value == str)
            return;
        d.value = str;
        theValues[property] = d;
        emit propertyChanged(property);
        emit valueChanged(property, str);
        return;
    }
    QtVariantPropertyManager::setValue(property, val);
}

/*! \brief Stores the filter attribute of a file-path property. */
void VariantManager::setAttribute(QtProperty *property,
                const QString &attribute, const QVariant &val)
{
    if (theValues.contains(property)) {
        if (attribute == QLatin1String("filter")) {
            if (val.type() != QVariant::String && !val.canConvert(QVariant::String))
                return;
#if QT_VERSION >= 0x050000
            QString str = val.value<QString>();
#else
            QString str = qVariantValue<QString>(val);
#endif
            Data d = theValues[property];
            if (d.filter == str)
                return;
            d.filter = str;
            theValues[property] = d;
            emit attributeChanged(property, attribute, str);
        }
        return;
    }
    QtVariantPropertyManager::setAttribute(property, attribute, val);
}

/*! \brief Creates empty file-path data for a new property. */
void VariantManager::initializeProperty(QtProperty *property)
{
    if (propertyType(property) == filePathTypeId())
        theValues[property] = Data();
    QtVariantPropertyManager::initializeProperty(property);
}

/*! \brief Drops stored file-path data for a removed property. */
void VariantManager::uninitializeProperty(QtProperty *property)
{
    theValues.remove(property);
    QtVariantPropertyManager::uninitializeProperty(property);
}

