// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "class_spec.h"

#include "attach_spec.h"

#include <QList>

namespace rules
{

namespace
{

struct ClassLevel
{
    int level = 0;
    QString cost;
    QStringList triggers; ///< SVar names
    QStringList statics;  ///< SVar names
};

/// Splits `K:Class:2:BG:AddTrigger$ X | AddStaticAbility$ Y` (the part after `K:`). False when it isn't that shape.
bool parseLine(const QString &line, ClassLevel &out, QStringList &reasons)
{
    const QStringList head = line.split(QLatin1Char(':'));
    if (head.size() < 4 || head[0].trimmed() != QLatin1String("Class")) {
        reasons.append(QStringLiteral("keyword:Class.shape"));
        return false;
    }
    bool ok = false;
    out.level = head[1].trimmed().toInt(&ok);
    out.cost = head[2].trimmed();
    if (!ok || out.level < 2 || out.cost.isEmpty()) {
        reasons.append(QStringLiteral("keyword:Class.shape"));
        return false;
    }
    const QString rest = head.mid(3).join(QLatin1Char(':'));
    for (const QString &part : rest.split(QLatin1Char('|'))) {
        const QString piece = part.trimmed();
        const qsizetype dollar = piece.indexOf(QLatin1Char('$'));
        if (dollar <= 0) {
            reasons.append(QStringLiteral("keyword:Class.shape"));
            return false;
        }
        const QString key = piece.left(dollar).trimmed();
        const QString value = piece.mid(dollar + 1).trimmed();
        if (key == QLatin1String("AddTrigger")) {
            out.triggers.append(value);
        } else if (key == QLatin1String("AddStaticAbility")) {
            out.statics.append(value);
        } else {
            reasons.append(QStringLiteral("keyword:Class.") + (key == QLatin1String("AddReplacementEffect")
                                                                   ? QStringLiteral("replacement")
                                                                   : QStringLiteral("param")));
            return false;
        }
    }
    return true;
}

bool hasGate(const ScriptAbility &line)
{
    for (const char *key : {"IsPresent", "CheckSVar", "Condition", "PresentCompare"}) {
        if (line.has(QString::fromLatin1(key))) {
            return true;
        }
    }
    return false;
}

/// `Mode$ ClassLevelGained | ClassLevel$ N | ValidCard$ Card.Self | ...` as the equivalent CounterAdded trigger: level
/// N is reached when the Nth-1 LEVEL counter lands (CounterAmount compares the running LEVEL total, see
/// server_mutators.cpp). Empty when the line names another level, or any card but Card.Self (an absent ValidCard stays
/// manual: it may mean any Class).
QString levelTrigger(const ScriptAbility &line, int level)
{
    if (line.param(QStringLiteral("ClassLevel")).trimmed().toInt() != level) {
        return {};
    }
    if (line.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self")) {
        return {};
    }
    QStringList parts = {QStringLiteral("Mode$ CounterAdded"), QStringLiteral("ValidCard$ Card.Self"),
                         QStringLiteral("CounterType$ ") + ClassSpec::levelCounter(),
                         QStringLiteral("CounterAmount$ EQ%1").arg(level - 1)};
    for (const auto &pair : line.params) {
        if (pair.first == QLatin1String("Mode") || pair.first == QLatin1String("ClassLevel") ||
            pair.first == QLatin1String("ValidCard")) {
            continue;
        }
        parts.append(pair.first + QStringLiteral("$ ") + pair.second);
    }
    return parts.join(QLatin1String(" | "));
}

QList<ClassLevel> analyse(const CardFace &face, QStringList &reasons)
{
    QList<ClassLevel> levels;
    for (const QString &keyword : face.keywords) {
        if (!keyword.trimmed().startsWith(QLatin1String("Class:"))) {
            continue;
        }
        ClassLevel level;
        if (!parseLine(keyword.trimmed(), level, reasons)) {
            continue;
        }
        levels.append(level);
    }
    int expected = 2;
    for (const ClassLevel &level : std::as_const(levels)) {
        if (level.level != expected) {
            reasons.append(QStringLiteral("keyword:Class.levels"));
            break;
        }
        ++expected;
        for (const QString &name : level.triggers) {
            const ScriptAbility line = ScriptAbility::parse(face.svars.value(name));
            if (!line.isValid() || line.kind != QLatin1String("Mode")) {
                reasons.append(QStringLiteral("keyword:Class.svar-missing"));
            } else if (line.api == QLatin1String("ClassLevelGained")) {
                if (levelTrigger(line, level.level).isEmpty()) {
                    reasons.append(QStringLiteral("keyword:Class.level-trigger"));
                }
            } else if (hasGate(line)) {
                reasons.append(QStringLiteral("keyword:Class.gated"));
            }
        }
        for (const QString &name : level.statics) {
            const ScriptAbility line = ScriptAbility::parse(face.svars.value(name));
            if (!line.isValid() || line.kind != QLatin1String("Mode")) {
                reasons.append(QStringLiteral("keyword:Class.svar-missing"));
            } else if (hasGate(line)) {
                reasons.append(QStringLiteral("keyword:Class.gated"));
            }
        }
    }
    reasons.removeDuplicates();
    return levels;
}

} // namespace

QString ClassSpec::levelCounter()
{
    return QStringLiteral("LEVEL");
}

bool ClassSpec::present(const CardFace &face)
{
    for (const QString &keyword : face.keywords) {
        if (keyword.trimmed().startsWith(QLatin1String("Class:"))) {
            return true;
        }
    }
    return false;
}

QStringList ClassSpec::problems(const CardFace &face)
{
    QStringList reasons;
    analyse(face, reasons);
    return reasons;
}

void ClassSpec::synthesize(CardFace &face)
{
    // KW-RECONFIGURE: CardScript::parse calls this once per face, so the Reconfigure expansion rides along here.
    AttachSpec::synthesizeReconfigure(face);
    AttachSpec::synthesizeAlternateCosts(face);
    if (!present(face)) {
        return;
    }
    QStringList reasons;
    const QList<ClassLevel> levels = analyse(face, reasons);
    if (!reasons.isEmpty() || levels.isEmpty()) {
        return;
    }
    for (const ClassLevel &level : levels) {
        face.abilities.append(ScriptAbility::parse(
            QStringLiteral("AB$ PutCounter | Cost$ %1 | Defined$ Self | CounterType$ %2 | CounterNum$ 1 | "
                           "SorcerySpeed$ True | IsPresent$ Card.Self+counters_EQ%3_%2 | SpellDescription$ Level %4")
                .arg(level.cost, levelCounter())
                .arg(level.level - 2)
                .arg(level.level)));
        const QString gate =
            QStringLiteral(" | IsPresent$ Card.Self+counters_GE%1_%2").arg(level.level - 1).arg(levelCounter());
        for (const QString &name : level.triggers) {
            const ScriptAbility line = ScriptAbility::parse(face.svars.value(name));
            if (line.api == QLatin1String("ClassLevelGained")) {
                const QString trigger = levelTrigger(line, level.level);
                if (!trigger.isEmpty()) {
                    face.triggers.append(ScriptAbility::parse(trigger));
                }
                continue;
            }
            face.triggers.append(ScriptAbility::parse(face.svars.value(name) + gate));
        }
        for (const QString &name : level.statics) {
            face.statics.append(ScriptAbility::parse(face.svars.value(name) + gate));
        }
    }
}

} // namespace rules
