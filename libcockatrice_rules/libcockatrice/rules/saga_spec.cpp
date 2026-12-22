// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "saga_spec.h"

namespace rules
{

SagaSpec SagaSpec::parse(const CardFace &face, const QStringList &grantedKeywords)
{
    SagaSpec spec;
    int chapterLines = 0;
    QString chapterValue;
    for (const QString &keyword : face.keywords) {
        const QString trimmed = keyword.trimmed();
        if (trimmed.compare(QLatin1String("Read ahead"), Qt::CaseInsensitive) == 0) {
            spec.readAhead = true;
        } else if (trimmed.startsWith(QLatin1String("Chapter:"))) {
            ++chapterLines;
            chapterValue = trimmed.mid(int(QStringLiteral("Chapter:").size()));
        }
    }
    for (const QString &keyword : grantedKeywords) {
        if (keyword.trimmed().compare(QLatin1String("Read ahead"), Qt::CaseInsensitive) == 0) {
            spec.readAhead = true;
        }
    }
    if (chapterLines == 0) {
        spec.readAhead = false;
        return spec;
    }
    spec.present = true;
    if (chapterLines > 1) {
        spec.unsupported.append(QStringLiteral("keyword:Chapter.duplicate"));
        return spec;
    }

    const int colon = chapterValue.indexOf(QLatin1Char(':'));
    bool ok = false;
    const int count = colon < 0 ? 0 : chapterValue.left(colon).trimmed().toInt(&ok);
    if (colon < 0 || !ok || count <= 0) {
        spec.unsupported.append(QStringLiteral("keyword:Chapter.count"));
        return spec;
    }
    spec.chapterCount = count;

    QStringList names;
    for (const QString &name : chapterValue.mid(colon + 1).split(QLatin1Char(','))) {
        names.append(name.trimmed());
    }
    if (names.size() != count || names.contains(QString())) {
        spec.unsupported.append(QStringLiteral("keyword:Chapter.svars"));
        return spec;
    }
    spec.chapterSVars = names;
    for (const QString &name : names) {
        if (!face.svars.contains(name)) {
            spec.unsupported.append(QStringLiteral("keyword:Chapter.svar-missing"));
            break;
        }
    }
    return spec;
}

} // namespace rules
