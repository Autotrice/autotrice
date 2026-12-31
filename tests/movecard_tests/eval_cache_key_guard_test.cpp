/** @file eval_cache_key_guard_test.cpp
 *  @brief #4651: the board eval cache keeps a card's facts only under factsKey() (the card and the walk state it was
 *         read in), and the walk flags that state is made of are set only by guards that put them back.
 *  @ingroup Tests
 */

#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

#ifndef COCKATRICE_SOURCE_DIR
#define COCKATRICE_SOURCE_DIR "."
#endif

namespace
{
const QString kGameDir = QStringLiteral("/libcockatrice_network/libcockatrice/network/server/remote/game");

struct SourceLine
{
    QString file; ///< relative to the game directory
    int number = 0;
    QString code; ///< the line without its // comment, trimmed
};

QList<SourceLine> gameSources()
{
    const QString root = QStringLiteral(COCKATRICE_SOURCE_DIR) + kGameDir;
    QList<SourceLine> lines;
    QDirIterator it(root, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            ADD_FAILURE() << "cannot read " << path.toStdString();
            continue;
        }
        QTextStream stream(&file);
        int number = 0;
        while (!stream.atEnd()) {
            const QString line = stream.readLine();
            ++number;
            const int comment = line.indexOf(QStringLiteral("//"));
            lines.append({path.mid(root.size() + 1), number, (comment >= 0 ? line.left(comment) : line).trimmed()});
        }
    }
    return lines;
}

QString where(const SourceLine &line)
{
    return QStringLiteral("%1:%2: %3").arg(line.file).arg(line.number).arg(line.code);
}
} // namespace

// A per-card answer that hangs on the walk it was read in (a keyword walk sees printed keywords, a type walk printed
// types, a name static's match no name) must not be found by a read in another walk. So BoardEvalCache keys per-card
// facts by FactsKey, and only factsKey() builds one.
TEST(EvalCacheKeyGuard, PerCardFactsAreKeyedByFactsKey)
{
    // Card-keyed maps that hold no walk-dependent answer, each with why.
    const QSet<QString> allowed = {
        // the card's printed face and the face it is played as: what is written, read the same in every walk
        QStringLiteral("QHash<const Server_Card *, const rules::CardFace *> printedFaces;"),
        QStringLiteral("QHash<const Server_Card *, FaceChoice> defaultFaceChoices;"),
        // the name index's per-card entry, rebuilt with the index and read only to count names
        QStringLiteral("QHash<const Server_Card *, PermNameEntry> byCard;"),
    };
    const QRegularExpression cardKeyed(QStringLiteral("^(QHash|QMap|std::unordered_map)<const Server_Card \\*,"));
    QStringList found;
    int factsKeyed = 0;
    for (const SourceLine &line : gameSources()) {
        if (line.file != QLatin1String("server_eval_cache.h")) {
            continue;
        }
        if (line.code.startsWith(QStringLiteral("QHash<FactsKey,")) ||
            line.code.startsWith(QStringLiteral("WalkCache<"))) {
            ++factsKeyed;
        }
        if (line.code.contains(cardKeyed) && !allowed.contains(line.code)) {
            found.append(where(line));
        }
    }
    EXPECT_TRUE(found.isEmpty()) << "a BoardEvalCache map keyed by the card alone; key it by FactsKey:\n"
                                 << found.join(QLatin1Char('\n')).toStdString();
    EXPECT_GE(factsKeyed, 8) << "the guard no longer finds the FactsKey maps; update it";
}

TEST(EvalCacheKeyGuard, OnlyFactsKeyBuildsAKey)
{
    const QRegularExpression built(QStringLiteral("\\bFactsKey\\s*\\{"));
    QStringList found;
    for (const SourceLine &line : gameSources()) {
        if (!line.code.contains(built) || line.code.startsWith(QStringLiteral("struct FactsKey"))) {
            continue;
        }
        // factsKey() itself
        if (line.file == QLatin1String("server_rules_support.cpp") &&
            line.code == QLatin1String("return FactsKey{card, factsCacheWalk()};")) {
            continue;
        }
        found.append(where(line));
    }
    EXPECT_TRUE(found.isEmpty()) << "a FactsKey built by hand; use factsKey(card):\n"
                                 << found.join(QLatin1Char('\n')).toStdString();
}

// The walk flags are thread_local and read by every facts read below them. One left set by an early return or an
// exception marks every later read as halfway, or keys it under a walk it is not in; one cleared by a nested walk ends
// the outer walk early. So each is set only through rules::ScopedValue (or a guard class), which puts back the value
// it found.
TEST(EvalCacheKeyGuard, WalkFlagsAreSetOnlyByGuards)
{
    const QStringList flags = {
        QStringLiteral("keywordRemovalWalk"),   QStringLiteral("matchingNameStatic"),
        QStringLiteral("grantingTypes"),        QStringLiteral("judgingAbilityChanges"),
        QStringLiteral("unscopedAbilityRead"),  QStringLiteral("checkingPair"),
        QStringLiteral("goadFillActive"),       QStringLiteral("fillingScopedRefs"),
        QStringLiteral("fillingPowerExtremes"), QStringLiteral("keywordWalkDepth"),
        QStringLiteral("abilityLossWalkDepth"),
    };
    const QRegularExpression set(
        QStringLiteral("\\b(%1)\\s*(=(?!=)|\\+\\+|--)|(\\+\\+|--)\\s*(%1)\\b").arg(flags.join(QLatin1Char('|'))));
    // The guard classes themselves, each with the line that sets the flag.
    const QSet<QString> allowed = {
        // KeywordWalkGuard and AbilityLossWalkGuard: depth counters, one up in the constructor, one down in the
        // destructor
        QStringLiteral("server_keyword_statics.cpp|++keywordWalkDepth;"),
        QStringLiteral("server_keyword_statics.cpp|--keywordWalkDepth;"),
        QStringLiteral("server_lost_abilities.cpp|++abilityLossWalkDepth;"),
        QStringLiteral("server_lost_abilities.cpp|--abilityLossWalkDepth;"),
        // UnscopedReadScope: sets the flag only when no scope is open, and puts back what it found
        QStringLiteral("server_rules_support.cpp|unscopedAbilityRead = before || !evalScopeOpen(game, library);"),
        QStringLiteral("server_rules_support.cpp|unscopedAbilityRead = before;"),
    };
    QStringList found;
    int declarations = 0;
    for (const SourceLine &line : gameSources()) {
        if (!line.code.contains(set)) {
            continue;
        }
        if (line.code.contains(QStringLiteral("thread_local "))) {
            ++declarations; // the declaration's initial value
            continue;
        }
        if (allowed.contains(line.file + QLatin1Char('|') + line.code)) {
            continue;
        }
        found.append(where(line));
    }
    EXPECT_TRUE(found.isEmpty()) << "a walk flag set by hand; use rules::ScopedValue:\n"
                                 << found.join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(declarations, flags.size()) << "the guard no longer finds every walk flag's declaration; update it";
}

/// A cache of faces built from other faces is keyed by face or script addresses. It must not keep the scripts it was
/// built from (they would outlive their library) and must not outlive the faces it is keyed by: a face-keyed cache goes
/// in the per-library DerivedFaceStore, and a script-keyed one watches its sources through weak pointers.
TEST(EvalCacheKeyGuardTest, DerivedFaceCachesDoNotOutliveTheirLibrary)
{
    const QRegularExpression faceKeyedThreadCache(QStringLiteral(R"(\bthread_local\b.*\bCardFace\b)"));
    const QRegularExpression pinnedSource(
        QStringLiteral(R"(std::pair<std::shared_ptr<const rules::CardScript>|Entry\{sources,)"));
    QStringList found;
    int stores = 0;
    for (const SourceLine &line : gameSources()) {
        if (line.code.contains(QStringLiteral("thread_local std::vector<LibraryFaces>"))) {
            ++stores;
        }
        if (line.code.contains(faceKeyedThreadCache) || line.code.contains(pinnedSource)) {
            found.append(where(line));
        }
    }
    EXPECT_TRUE(found.isEmpty()) << "a derived-face cache outside DerivedFaceStore, or one that keeps its scripts:\n"
                                 << found.join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(stores, 1) << "the guard no longer finds the per-library store; update it";
}
