// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "craft_spec.h"

#include <QRegularExpression>

namespace rules
{

namespace
{

/// One `ExileCtrlOrGrave<...>` material token in a Craft line.
struct MaterialToken
{
    int start = 0;
    int end = 0;
    QString inner;
};

QList<MaterialToken> materialTokens(const QString &body)
{
    // The material word has no nested angle brackets; a description after the selector may hold spaces.
    static const QRegularExpression shape(QStringLiteral("ExileCtrlOrGrave<([^>]*)>"));
    QList<MaterialToken> found;
    auto it = shape.globalMatch(body);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        found.append({int(match.capturedStart()), int(match.capturedEnd()), match.captured(1)});
    }
    return found;
}

/// Reads a `XMin<N>` token out of @p text, the Forge minimum of an X material count.
int xMinOf(const QString &text, int fallback)
{
    for (const QString &token : text.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        if (!token.startsWith(QLatin1String("XMin"))) {
            continue;
        }
        bool ok = false;
        const int value = token.mid(4).toInt(&ok);
        if (ok) {
            return value;
        }
    }
    return fallback;
}

} // namespace

int CraftSpec::minimum() const
{
    int least = 0;
    for (const Material &material : materials) {
        least += material.amountIsX ? material.xMin : material.amount;
    }
    return least;
}

CraftSpec CraftSpec::parse(const QString &text)
{
    CraftSpec spec;
    QString body = text.trimmed();
    if (body.startsWith(QLatin1String("Craft:"), Qt::CaseInsensitive)) {
        body = body.mid(6).trimmed();
    } else if (!body.contains(QLatin1String("ExileCtrlOrGrave<"))) {
        return spec; // not a Craft line
    }
    spec.present = true;
    const QList<MaterialToken> found = materialTokens(body);
    if (found.isEmpty()) {
        spec.reasons.append(QStringLiteral("material:none"));
        return spec;
    }
    // What precedes the first material is the mana cost and, possibly, its X minimum.
    QStringList costOnly;
    int xMin = 1;
    for (const QString &token : body.left(found.first().start).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        bool ok = false;
        const int value = token.startsWith(QLatin1String("XMin")) ? token.mid(4).toInt(&ok) : 0;
        if (ok) {
            xMin = value;
            continue;
        }
        costOnly.append(token);
    }
    spec.manaCost = costOnly.join(QLatin1Char(' '));
    spec.cost = Cost::parse(spec.manaCost);
    if (spec.manaCost.isEmpty()) {
        spec.reasons.append(QStringLiteral("cost:empty"));
    } else if (!spec.cost.isSupported()) {
        spec.reasons.append(QStringLiteral("cost:") + spec.manaCost);
    }
    for (int i = 0; i < found.size(); ++i) {
        if (i > 0) {
            // A XMin between two materials belongs to the one after it.
            const QString gap = body.mid(found.at(i - 1).end, found.at(i).start - found.at(i - 1).end);
            xMin = xMinOf(gap, 1);
        }
        Material material;
        material.raw = body.mid(found.at(i).start, found.at(i).end - found.at(i).start);
        const QStringList fields = found.at(i).inner.split(QLatin1Char('/'));
        material.amountText = fields.value(0).trimmed();
        if (material.amountText == QLatin1String("X")) {
            material.amountIsX = true;
            material.xMin = xMin;
        } else {
            bool ok = false;
            material.amount = material.amountText.toInt(&ok);
            if (!ok || material.amount < 1) {
                spec.reasons.append(QStringLiteral("material:amount:") + material.amountText);
            }
        }
        material.selectorText = fields.value(1).trimmed();
        material.description = fields.mid(2).join(QLatin1Char('/'));
        if (material.selectorText.isEmpty()) {
            spec.reasons.append(QStringLiteral("selector:empty"));
        } else {
            material.selector = ValidSelector::parse(material.selectorText);
            if (!material.selector.isSupported()) {
                spec.reasons.append(QStringLiteral("selector:") + material.selectorText);
            }
        }
        spec.materials.append(material);
    }
    // Forge's flavour text after the materials: `:two that share a card type:the two`.
    const QStringList trailing = body.mid(found.last().end).split(QLatin1Char(':'), Qt::KeepEmptyParts);
    spec.materialsDescription = trailing.value(1).trimmed();
    spec.countDescription = trailing.value(2).trimmed();
    return spec;
}

CraftSpec CraftSpec::parseFace(const CardFace &face)
{
    for (const QString &keyword : face.keywords) {
        CraftSpec spec = parse(keyword);
        if (spec.present) {
            return spec;
        }
    }
    return CraftSpec();
}

ScriptAbility CraftSpec::asAbility() const
{
    QStringList parts;
    parts.append(manaCost);
    for (const Material &material : materials) {
        if (material.amountIsX && material.xMin != 1) {
            parts.append(QStringLiteral("XMin%1").arg(material.xMin));
        }
        QString token = QStringLiteral("ExileCtrlOrGrave<%1/%2").arg(material.amountText, material.selectorText);
        if (!material.description.isEmpty()) {
            token += QLatin1Char('/') + material.description;
        }
        parts.append(token + QLatin1Char('>'));
    }
    const QString body = parts.join(QLatin1Char(' '));
    QString description = materialsDescription.isEmpty() ? QStringLiteral("materials") : materialsDescription;
    description.remove(QLatin1Char('|')).remove(QLatin1Char('$')); // the ability line is `|`- and `$`-separated
    const QString text = QStringLiteral("Craft with %1 (%2)").arg(description, manaCost);
    return ScriptAbility::parse(QStringLiteral("AB$ Craft | Cost$ %1 | SorcerySpeed$ True | Craft$ %2 | "
                                               "SpellDescription$ %3")
                                    .arg(manaCost, body, text));
}

} // namespace rules
