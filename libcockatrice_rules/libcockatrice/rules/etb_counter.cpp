// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "etb_counter.h"

#include "animate_spec.h"
#include "card_script.h"
#include "count_expr.h"
#include "replacement_spec.h"
#include "rules_primitives.h"
#include "valid_selector.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

bool EtbCounter::compareHolds(int value) const
{
    if (compareOp == QLatin1String("EQ")) {
        return value == compareValue;
    }
    if (compareOp == QLatin1String("NE")) {
        return value != compareValue;
    }
    if (compareOp == QLatin1String("GT")) {
        return value > compareValue;
    }
    if (compareOp == QLatin1String("LE")) {
        return value <= compareValue;
    }
    if (compareOp == QLatin1String("LT")) {
        return value < compareValue;
    }
    return value >= compareValue;
}

EtbCounter EtbCounter::parse(const QString &keyword, const QMap<QString, QString> &svars)
{
    EtbCounter result;
    const QStringList parts = keyword.split(QLatin1Char(':'));
    if (parts.value(0).trimmed() != QLatin1String("etbCounter")) {
        return result;
    }
    const QString type = parts.value(1).trimmed();
    if (type.isEmpty() || type.startsWith(QLatin1String("EACH")) || type.contains(QLatin1Char(','))) {
        result.unsupported.append(QStringLiteral("keyword:etbCounter.type"));
        return result;
    }
    const QString countText = parts.value(2).trimmed();
    bool ok = false;
    const int count = countText.toInt(&ok);
    QString countExpr;
    if (ok) {
        if (count <= 0) {
            result.unsupported.append(QStringLiteral("keyword:etbCounter.count"));
            return result;
        }
    } else if (!countText.isEmpty() && CountExpr::parseAmount(countText, svars).isSupported() &&
               !CountExpr::parseAmount(countText, svars).usesLibraryCards()) {
        countExpr = countText;
    } else {
        result.unsupported.append(QStringLiteral("keyword:etbCounter.count"));
        return result;
    }
    // Anything after the count is `CONDITION:DESCRIPTION`; "no Condition" means always.
    // A fourth part with no `Key$ Value` pair in it is the reminder text of an unconditional line
    // (`K:etbCounter:P1P1:X:Elite Troops - CARDNAME enters with ...`), not a condition.
    QString condition = parts.value(3).trimmed();
    // Only a sentence (it has whitespace) or the literal `no Condition` counts as reminder text; a lone bare word with
    // no `$` is an unknown condition token and is refused below rather than silently ignored.
    if (!condition.contains(QLatin1Char('$'))) {
        static const QRegularExpression whitespace(QStringLiteral("\\s"));
        const bool reminder = condition.isEmpty() ||
                              condition.compare(QLatin1String("no Condition"), Qt::CaseInsensitive) == 0 ||
                              condition.contains(whitespace);
        if (reminder) {
            condition.clear();
        } else {
            result.unsupported.append(QStringLiteral("keyword:etbCounter.condition"));
            return result;
        }
    }
    QString checkSvar;
    QStringList selfProps;
    QString adamant;
    QString op = QStringLiteral("GE");
    int value = 1;
    if (!condition.isEmpty()) {
        bool understood = true;
        for (const QString &piece : condition.split(QLatin1Char('|'))) {
            const QString part = piece.trimmed();
            const int dollar = part.indexOf(QLatin1Char('$'));
            const QString key = part.left(dollar).trimmed();
            const QString arg = dollar < 0 ? QString() : part.mid(dollar + 1).trimmed();
            if (key == QLatin1String("CheckSVar") && checkSvar.isEmpty() && !arg.isEmpty()) {
                checkSvar = arg;
            } else if (key == QLatin1String("Revolt") && checkSvar.isEmpty() && arg == QLatin1String("True")) {
                checkSvar = QStringLiteral("Count$Revolt.1.0");
            } else if (key == QLatin1String("IsPresent") && checkSvar.isEmpty() && !arg.isEmpty()) {
                checkSvar = QStringLiteral("Count$Valid ") + arg; // PresentCompare$ defaults to "at least 1"
            } else if (key == QLatin1String("ValidCard") && arg.startsWith(QLatin1String("Card.Self"))) {
                const QStringList props = arg.mid(9).split(QLatin1Char('+'), Qt::SkipEmptyParts);
                for (const QString &prop : props) {
                    const QString name = prop.startsWith(QLatin1Char('!')) ? prop.mid(1) : prop;
                    if (name != QLatin1String("wasCastByYou") && name != QLatin1String("wasCastFromYourHandByYou") &&
                        name != QLatin1String("escaped") && name != QLatin1String("impended")) {
                        understood = false;
                    }
                    selfProps.append(prop);
                }
                if (!understood) {
                    break;
                }
            } else if (key == QLatin1String("Adamant") && adamant.isEmpty()) {
                adamant = arg == QLatin1String("Any") ? QStringLiteral("*") : wubrgLetterText(arg);
                if (adamant.isEmpty()) {
                    understood = false;
                    break;
                }
            } else if (key == QLatin1String("SVarCompare") || key == QLatin1String("PresentCompare")) {
                static const QRegularExpression compare(QStringLiteral("^(EQ|NE|GE|GT|LE|LT)(-?\\d+)$"));
                const QRegularExpressionMatch m = compare.match(arg);
                if (!m.hasMatch()) {
                    understood = false;
                    break;
                }
                op = m.captured(1);
                value = m.captured(2).toInt();
            } else {
                understood = false;
                break;
            }
        }
        if (!understood || (checkSvar.isEmpty() && selfProps.isEmpty() && adamant.isEmpty()) ||
            (!checkSvar.isEmpty() && (!CountExpr::parseAmount(checkSvar, svars).isSupported() ||
                                      CountExpr::parseAmount(checkSvar, svars).usesLibraryCards()))) {
            result.unsupported.append(QStringLiteral("keyword:etbCounter.condition"));
            return result;
        }
    }
    result.type = type;
    result.count = ok ? count : 0;
    result.countExpr = countExpr;
    result.checkSvar = checkSvar;
    result.selfProps = selfProps;
    result.adamant = adamant;
    result.compareOp = op;
    result.compareValue = value;
    return result;
}

EtbDevour EtbDevour::parse(const QString &keyword)
{
    EtbDevour result;
    const QStringList parts = keyword.split(QLatin1Char(':'));
    if (parts.value(0).trimmed() != QLatin1String("Devour")) {
        return result;
    }
    bool ok = false;
    const int n = parts.value(1).trimmed().toInt(&ok);
    if (!ok || n <= 0) {
        result.unsupported.append(QStringLiteral("keyword:Devour.count"));
        return result;
    }
    QString type = parts.size() > 2 ? parts.value(2).trimmed() : QString();
    if (type.isEmpty()) {
        type = QStringLiteral("Creature");
    } else {
        for (const QChar ch : type) {
            if (!ch.isLetter()) {
                result.unsupported.append(QStringLiteral("keyword:Devour.type"));
                return result;
            }
        }
    }
    result.perCreature = n;
    result.selector = type + QStringLiteral(".YouCtrl+Other");
    return result;
}

EtbDevour EtbDevour::parseFace(const CardFace &face)
{
    EtbDevour result;
    for (const QString &keyword : face.keywords) {
        const EtbDevour one = parse(keyword);
        if (!one.unsupported.isEmpty()) {
            result.unsupported.append(one.unsupported);
        } else if (one.isValid()) {
            if (result.isValid()) {
                result.unsupported.append(QStringLiteral("etbdevour:several"));
            } else {
                result.perCreature = one.perCreature;
                result.selector = one.selector;
            }
        }
    }
    for (const ScriptAbility &line : face.replacements) {
        const ReplacementSpec spec = ReplacementSpec::parse(face, line);
        const ReplacementSpec::EnterPrompt &prompt = spec.enterPrompt();
        if (prompt.kind != ReplacementSpec::EnterPrompt::Kind::Devour &&
            prompt.kind != ReplacementSpec::EnterPrompt::Kind::Reveal) {
            continue;
        }
        if (!prompt.reasons.isEmpty()) {
            result.unsupported.append(prompt.reasons);
            continue;
        }
        if (result.isValid()) {
            result.unsupported.append(QStringLiteral("etbdevour:several"));
            continue;
        }
        result.perCreature = prompt.perSacrifice;
        result.selector = prompt.sacrificeSelector;
        result.reveal = prompt.kind == ReplacementSpec::EnterPrompt::Kind::Reveal;
    }
    return result;
}

EtbBackup EtbBackup::parse(const QString &keyword)
{
    EtbBackup result;
    const QStringList parts = keyword.split(QLatin1Char(':'));
    if (parts.value(0).trimmed() != QLatin1String("Backup")) {
        return result;
    }
    bool ok = false;
    const int count = parts.value(1).trimmed().toInt(&ok);
    if (!ok || count <= 0) {
        result.unsupported.append(QStringLiteral("keyword:Backup.count"));
        return result;
    }
    const QString svar = parts.value(2).trimmed();
    if (svar.isEmpty()) {
        result.unsupported.append(QStringLiteral("keyword:Backup.svar"));
        return result;
    }
    if (parts.size() > 3) {
        result.unsupported.append(QStringLiteral("keyword:Backup.variant"));
        return result;
    }
    result.count = count;
    result.svar = svar;
    return result;
}

QStringList backupGrantProblems(const QString &svar, const QMap<QString, QString> &svars)
{
    QStringList problems;
    if (svar.isEmpty() || !svars.contains(svar)) {
        problems.append(QStringLiteral("keyword:Backup.svar"));
        return problems;
    }
    const ScriptAbility link = ScriptAbility::parse(svars.value(svar));
    if (!link.isValid() || link.kind != QLatin1String("DB") || link.api != QLatin1String("Animate")) {
        problems.append(QStringLiteral("keyword:Backup.grant"));
        return problems;
    }
    const AnimateSpec spec = AnimateSpec::parse(link, svars);
    if (!spec.present) {
        problems.append(QStringLiteral("keyword:Backup.grant"));
        return problems;
    }
    for (const QString &reason : spec.unsupported) {
        problems.append(QStringLiteral("keyword:Backup.") + reason);
    }
    // The grant always goes on the Backup target, for the rest of the turn, from the Backup source's script.
    if (spec.all || spec.hasTargets || spec.defineRemembered || spec.defineTriggered) {
        problems.append(QStringLiteral("keyword:Backup.target"));
    }
    if (spec.duration != AnimateSpec::EndOfTurn) {
        problems.append(QStringLiteral("keyword:Backup.duration"));
    }
    if (spec.removeThisAbility || spec.chosenType || spec.chosenColor) {
        problems.append(QStringLiteral("keyword:Backup.source-state"));
    }
    return problems;
}

} // namespace rules

namespace rules
{

namespace
{
/// Whether @p text is an amount the server can work out from the permanent with the line and the board. One that reads
/// the entering card (`ReplacedCard$...`, also through another SVar) is not, nor is one that counts what entered the
/// battlefield this turn (Bioengineered Future): the entering card is already in that record.
bool isOwnAmount(const QString &text, const QMap<QString, QString> &svars)
{
    if (text.isEmpty()) {
        return false;
    }
    QStringList open{text};
    QSet<QString> seen;
    while (!open.isEmpty()) {
        const QString part = open.takeLast();
        if (part.contains(QLatin1String("ReplacedCard")) ||
            part.contains(QLatin1String("ThisTurnEntered_Battlefield"))) {
            return false;
        }
        static const QRegularExpression word(QStringLiteral("\\w+"));
        for (auto it = word.globalMatch(part); it.hasNext();) {
            const QString name = it.next().captured();
            if (svars.contains(name) && !seen.contains(name)) {
                seen.insert(name);
                open.append(svars.value(name));
            }
        }
    }
    const auto amount = CountExpr::parseAmount(text, svars);
    return amount.isSupported() && !amount.usesLibraryCards();
}
} // namespace

EtbOtherCounter EtbOtherCounter::parse(const QString &keyword, const QMap<QString, QString> &svars)
{
    EtbOtherCounter out;
    const QStringList parts = keyword.split(QLatin1Char(':'));
    if (parts.size() < 4 || parts.value(0).trimmed() != QLatin1String("ETBReplacement") ||
        parts.value(1).trimmed() != QLatin1String("Other")) {
        return out;
    }
    const ScriptAbility link = ScriptAbility::parse(svars.value(parts.value(2).trimmed()));
    if (!link.isValid() || link.api != QLatin1String("PutCounter") ||
        link.param(QStringLiteral("Defined")).trimmed() != QLatin1String("ReplacedCard")) {
        return out;
    }
    out.present = true;
    bool ok = false;
    const QString countText = link.param(QStringLiteral("CounterNum")).trimmed();
    out.count = countText.toInt(&ok);
    if (!ok && isOwnAmount(countText, svars)) {
        out.countExpr = countText;
    }
    out.type = link.param(QStringLiteral("CounterType")).trimmed();
    if ((out.count <= 0 && out.countExpr.isEmpty()) || out.type.isEmpty() || out.type.contains(QLatin1Char(','))) {
        out.unsupported.append(QStringLiteral("keyword:ETBReplacement.counter"));
    }
    bool unexpectedParam = false;
    for (const auto &entry : link.params) {
        const QString key = entry.first.trimmed();
        if (key != QLatin1String("Defined") && key != QLatin1String("CounterType") &&
            key != QLatin1String("CounterNum") && key != QLatin1String("ETB") &&
            key != QLatin1String("SpellDescription")) { // the last one is only text
            unexpectedParam = true;
            break;
        }
    }
    if (link.param(QStringLiteral("ETB")).trimmed() != QLatin1String("True") || unexpectedParam) {
        out.unsupported.append(QStringLiteral("keyword:ETBReplacement.variant"));
    }
    if (parts.size() != 6 || parts.value(3).trimmed() != QLatin1String("Mandatory") ||
        parts.value(4).trimmed() != QLatin1String("Battlefield")) {
        out.unsupported.append(QStringLiteral("keyword:ETBReplacement.variant"));
        return out;
    }
    out.selector = parts.value(5).trimmed();
    // A creature that enters face down gets no extra counters from the server (Veiled Ascension), and how a creature
    // that was not cast got here isn't known as it enters (Venser, Visionary Traveler).
    if (!ValidSelector::parse(out.selector).isSupported() || out.selector.contains(QLatin1String("faceDown")) ||
        out.selector.contains(QLatin1String("wasCast"))) {
        out.unsupported.append(QStringLiteral("keyword:ETBReplacement.selector"));
    }
    return out;
}

} // namespace rules
