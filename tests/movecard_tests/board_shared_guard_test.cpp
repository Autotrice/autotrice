#include "game/server_turn_service.h"
/** @file board_shared_guard_test.cpp
 *  @brief Source guards: by-value buildBoard() / uncached static parses only shrink,
 *         mana-source paths route face lookups through effectiveManaFaceOf() rather than chooseFace(),
 *         autoTapSources uses cached parsers, and Plot timing uses TurnService::isMainPhase().
 *  @ingroup Tests
 */

#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

#ifndef COCKATRICE_SOURCE_DIR
#define COCKATRICE_SOURCE_DIR "."
#endif

TEST(BoardSharedGuard, ByValueBuildBoardCallsOnlyShrink)
{
    // Callers that mutate their copy (or need a fresh board mid-command) keep the by-value form; lower this
    // number when one moves to buildBoardShared(), never raise it.
    constexpr int maxByValueCalls = 32;
    const QString root = QStringLiteral(COCKATRICE_SOURCE_DIR) +
                         QStringLiteral("/libcockatrice_network/libcockatrice/network/server/remote/game");
    const QRegularExpression call(QStringLiteral("(?<![\\w])buildBoard\\("));
    int found = 0;
    QStringList sites;
    QDirIterator it(root, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::ReadOnly | QIODevice::Text)) << path.toStdString();
        QTextStream stream(&file);
        int lineNumber = 0;
        while (!stream.atEnd()) {
            const QString line = stream.readLine();
            ++lineNumber;
            const int comment = line.indexOf(QStringLiteral("//"));
            const QString code = (comment >= 0 ? line.left(comment) : line).trimmed();
            // The declaration and definition of buildBoard() itself are not callers.
            if (!code.contains(call) || code.startsWith(QStringLiteral("rules::BoardView buildBoard("))) {
                continue;
            }
            ++found;
            sites.append(QStringLiteral("%1:%2").arg(path.mid(root.size() + 1)).arg(lineNumber));
        }
    }
    EXPECT_LE(found, maxByValueCalls) << "by-value buildBoard() calls rose; use buildBoardShared():\n"
                                      << sites.join(QLatin1Char('\n')).toStdString();
    EXPECT_GE(found, 1) << "the guard no longer finds any buildBoard() call; update it";
}

// #4654: hot-loop static specs are cached in ParsedSpecs; direct ::parse() calls in server/remote/game are allowed
// only for non-face fallback/effect lines.
TEST(CachedStaticGuard, HotLoopUsesCachedSpecParsers)
{
    const QString root = QStringLiteral(COCKATRICE_SOURCE_DIR) +
                         QStringLiteral("/libcockatrice_network/libcockatrice/network/server/remote/game");
    const QRegularExpression uncached(
        QStringLiteral("\\b(?:(?:CombatRestriction|KeywordRemoval|NameStatic|GoadStatic|AddColorStatic|"
                       "CantDrawStatic|DrawFromBottomStatic|CantSacrificeStatic|CantPhaseStatic|"
                       "CantPutCounterStatic|CantBecomeMonarchStatic|CantBeCopiedStatic|CantDiscardStatic|"
                       "IgnoreLegendRuleStatic|CantModeCardStatic)::parse|parseAddColorStatic)\\("));
    const QRegularExpression cantInlineParams(QStringLiteral("\\bStaticCondition::parseParams\\("));
    // Known fallback/effect-only lines that have no backing CardFace::statics slot.
    const QHash<QString, int> maxPerFile = {
        {QStringLiteral("server_cant_actions.cpp"), 1},
        {QStringLiteral("server_combat.cpp"), 1},
        {QStringLiteral("server_keyword_statics.cpp"), 1},
        {QStringLiteral("server_combat_restrictions.cpp"), 6},
    };
    QHash<QString, QStringList> found;
    QDirIterator it(root, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QString rel = path.mid(root.size() + 1);
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::ReadOnly | QIODevice::Text)) << path.toStdString();
        QTextStream stream(&file);
        int lineNumber = 0;
        while (!stream.atEnd()) {
            const QString line = stream.readLine();
            ++lineNumber;
            const int comment = line.indexOf(QStringLiteral("//"));
            const QString code = (comment >= 0 ? line.left(comment) : line).trimmed();
            if (code.contains(uncached) ||
                (rel == QLatin1String("server_cant_actions.cpp") && code.contains(cantInlineParams))) {
                found[rel].append(QStringLiteral("%1:%2: %3").arg(rel).arg(lineNumber).arg(code));
            }
        }
    }
    QStringList unexpected;
    for (auto itFound = found.cbegin(); itFound != found.cend(); ++itFound) {
        const int cap = maxPerFile.value(itFound.key(), 0);
        if (itFound.value().size() > cap) {
            unexpected.append(itFound.value());
        }
    }
    EXPECT_TRUE(unexpected.isEmpty()) << "uncached hot-loop static parses rose; use rules::cached*():\n"
                                      << unexpected.join(QLatin1Char('\n')).toStdString();
}

namespace
{
/// Blanks comments and string/char literals while preserving newlines so line numbers stay accurate.
QString stripCommentsAndLiterals(const QString &source)
{
    QString out = source;
    const qsizetype n = source.size();
    const auto blank = [&out](qsizetype from, qsizetype to) {
        for (qsizetype k = from; k < to; ++k) {
            if (out[k] != QLatin1Char('\n')) {
                out[k] = QLatin1Char(' ');
            }
        }
    };
    for (qsizetype i = 0; i < n;) {
        const QChar c = source[i];
        if (c == QLatin1Char('/') && i + 1 < n && source[i + 1] == QLatin1Char('/')) {
            qsizetype end = source.indexOf(QLatin1Char('\n'), i);
            end = end < 0 ? n : end;
            blank(i, end);
            i = end;
        } else if (c == QLatin1Char('/') && i + 1 < n && source[i + 1] == QLatin1Char('*')) {
            qsizetype end = source.indexOf(QStringLiteral("*/"), i + 2);
            end = end < 0 ? n : end + 2;
            blank(i, end);
            i = end;
        } else if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            qsizetype k = i + 1;
            while (k < n && source[k] != c) {
                k += source[k] == QLatin1Char('\\') ? 2 : 1;
            }
            blank(i + 1, qMin(k, n));
            i = k + 1;
        } else {
            ++i;
        }
    }
    return out;
}

QString functionBodyFrom(const QString &text, const QString &signature)
{
    const qsizetype start = text.indexOf(signature);
    if (start < 0) {
        return {};
    }
    const qsizetype open = text.indexOf(QLatin1Char('{'), start);
    if (open < 0) {
        return {};
    }
    int depth = 0;
    for (qsizetype i = open; i < text.size(); ++i) {
        if (text[i] == QLatin1Char('{')) {
            ++depth;
        } else if (text[i] == QLatin1Char('}') && --depth == 0) {
            return text.mid(open, i - open + 1);
        }
    }
    return {};
}
} // namespace

// #4647: mana-source paths in server_mana.cpp must resolve faces through effectiveManaFaceOf() (textBoxFaceOf +
// faceDownBasicLand), never raw serverrules::chooseFace(). The only allowed chooseFace() before castOptionsFor /
// CostPayer is the split-card diagnostic fallback inside inspectManaSourceForTap after effectiveManaFaceOf returns
// null. Also guards autoTapSources against uncached Cost::parse / ValidSelector::parse and guards Plot/server_mana
// against hardcoded main-phase integers.
TEST(ManaFaceGuard, ManaSourcePathsUseEffectiveManaFaceOfAndCachedParsers)
{
    const QString path =
        QStringLiteral(COCKATRICE_SOURCE_DIR) +
        QStringLiteral("/libcockatrice_network/libcockatrice/network/server/remote/game/server_mana.cpp");
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly | QIODevice::Text)) << path.toStdString();
    const QString code = stripCommentsAndLiterals(QString::fromUtf8(file.readAll()));

    const QString effectiveBody = functionBodyFrom(code, QStringLiteral("effectiveManaFaceOf(Server_Game *game"));
    ASSERT_FALSE(effectiveBody.isEmpty()) << "could not locate effectiveManaFaceOf";
    EXPECT_TRUE(effectiveBody.contains(QStringLiteral("serverrules::textBoxFaceOf(library, card)")));
    EXPECT_FALSE(effectiveBody.contains(QStringLiteral("chooseFace(")));

    const QString inspectBody = functionBodyFrom(code, QStringLiteral("inspectManaSourceForTap(Server_Game *game"));
    ASSERT_FALSE(inspectBody.isEmpty()) << "could not locate inspectManaSourceForTap";
    EXPECT_TRUE(inspectBody.contains(QStringLiteral("effectiveManaFaceOf(game, library, card)")));
    EXPECT_TRUE(
        inspectBody.contains(QStringLiteral("card->getCopyOf().isEmpty() && card->getManualTypes().isEmpty()")));

    const qsizetype castStart = code.indexOf(QStringLiteral("castOptionsFor("));
    ASSERT_GT(castStart, 0) << "could not locate castOptionsFor boundary";

    const QRegularExpression chooseCall(QStringLiteral("\\bchooseFace\\s*\\("));
    QStringList allChooseSites;
    QStringList manaChooseSites;
    for (auto it = chooseCall.globalMatch(code); it.hasNext();) {
        const auto m = it.next();
        const qsizetype lineNo = code.left(m.capturedStart()).count(QLatin1Char('\n')) + 1;
        const qsizetype lineStart = code.lastIndexOf(QLatin1Char('\n'), m.capturedStart()) + 1;
        const qsizetype lineEnd = code.indexOf(QLatin1Char('\n'), m.capturedStart());
        const QString lineText = code.mid(lineStart, (lineEnd < 0 ? code.size() : lineEnd) - lineStart).trimmed();
        allChooseSites.append(QStringLiteral("%1: %2").arg(lineNo).arg(lineText));
        if (m.capturedStart() < castStart) {
            manaChooseSites.append(QStringLiteral("%1: %2").arg(lineNo).arg(lineText));
        }
    }
    EXPECT_EQ(manaChooseSites.size(), 1)
        << "mana-source paths must not call chooseFace() (only inspectManaSourceForTap's split-card fallback):\n"
        << manaChooseSites.join(QLatin1Char('\n')).toStdString();
    EXPECT_LE(allChooseSites.size(), 4) << "total chooseFace() calls in server_mana.cpp rose:\n"
                                        << allChooseSites.join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(inspectBody.count(chooseCall), 1)
        << "expected the lone mana-section chooseFace() call to be the split-card fallback in inspectManaSourceForTap";
    EXPECT_TRUE(inspectBody.contains(QStringLiteral("serverrules::chooseFace(library, card).script")));

    const QString autoTapBody = functionBodyFrom(code, QStringLiteral("ManaTapper::autoTapSources("));
    ASSERT_FALSE(autoTapBody.isEmpty()) << "could not locate ManaTapper::autoTapSources";
    EXPECT_FALSE(autoTapBody.contains(QRegularExpression(QStringLiteral("\\bCost::parse\\s*\\("))))
        << "autoTapSources must use cached ability cost / hasNonManaTapAbility helpers";
    EXPECT_FALSE(autoTapBody.contains(QRegularExpression(QStringLiteral("\\bValidSelector::parse\\s*\\("))))
        << "autoTapSources must use pre-parsed ManaAbility selectors";

    const QRegularExpression rawMainPhase(QStringLiteral("\\bphase\\s*[!=]=\\s*[39]\\b"));
    EXPECT_FALSE(rawMainPhase.match(code).hasMatch())
        << "server_mana.cpp must use TurnService::isMainPhase() instead of hardcoded phase 3/9 checks";
}
