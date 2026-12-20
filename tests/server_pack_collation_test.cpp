/** @file server_pack_collation_test.cpp
 *  @brief Server-owned packs: recipe loading and deterministic kit/pack collation.
 *  @ingroup Tests
 */

#include "server_pack_collation.h"
#include "server_pack_recipes.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QStringList>
#include <QTemporaryDir>
#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/command_prerelease_pool.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <memory>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *TEST_SET = R"({
 "code": "TST",
 "name": "Test Set",
 "releasedAt": "2026-01-02",
 "cards": [
  {"name": "Common A", "set": "TST", "number": "1", "providerId": "id-1"},
  {"name": "Common B", "set": "TST", "number": "2", "providerId": "id-2"},
  {"name": "Common C", "set": "TST", "number": "3", "providerId": "id-3"},
  {"name": "Rare A", "set": "TST", "number": "10", "providerId": "id-10"},
  {"name": "Rare B", "set": "TST", "number": "11", "providerId": "id-11"},
  {"name": "Forest", "set": "TST", "number": "20", "providerId": "id-20"},
  {"name": "Foil A", "set": "TST", "number": "30", "providerId": "id-30"},
  {"name": "Foil B", "set": "TST", "number": "31", "providerId": "id-31"},
  {"name": "Promo Dragon", "set": "PTST", "number": "1", "providerId": "id-p1"},
  {"name": "Legend Guy", "set": "TST", "number": "40", "providerId": "id-40"}
 ],
 "boosters": {
  "play": {
   "variants": [
    {"weight": 3, "picks": {"common": 2, "rare": 1, "basic": 1}},
    {"weight": 1, "picks": {"common": 2, "rare": 1, "foil": 1}}
   ],
   "sheets": {
    "common": {"foil": false, "cards": [[0, 1], [1, 1], [2, 1]]},
    "rare": {"foil": false, "cards": [[3, 1], [4, 1]]},
    "basic": {"foil": false, "cards": [[5, 1]]},
    "foil": {"foil": true, "cards": [[6, 1], [7, 1]]}
   }
  },
  "prerelease": {
   "variants": [
    {"weight": 1, "picks": {"promo": 1}}
   ],
   "sheets": {
    "promo": {"foil": true, "cards": [[8, 1]]}
   }
  },
  "commander": {
   "variants": [
    {"weight": 1, "picks": {"legend": 1, "common": 1}}
   ],
   "sheets": {
    "common": {"foil": false, "cards": [[0, 1], [1, 1]]},
    "legend": {"foil": false, "cards": [[9, 1]]}
   }
  }
 }
})";

const char *DRAFT_ONLY_SET = R"({
 "code": "DRF",
 "name": "Draft Only",
 "releasedAt": "1996-10-08",
 "cards": [
  {"name": "Old Card", "set": "DRF", "number": "1", "providerId": "id-o1"}
 ],
 "boosters": {
  "draft": {
   "variants": [
    {"weight": 1, "picks": {"common": 1}}
   ],
   "sheets": {
    "common": {"foil": false, "cards": [[0, 1]]}
   }
  }
 }
})";

QString describe(const PrereleasePoolCard &card)
{
    return QString::fromStdString(card.name()) + QLatin1Char('|') + QString::fromStdString(card.set()) +
           QLatin1Char('|') + QString::fromStdString(card.collector_number()) + QLatin1Char('|') +
           (card.foil() ? QStringLiteral("foil") : QStringLiteral("plain"));
}

QStringList describeAll(const QList<PrereleasePoolCard> &cards)
{
    QStringList out;
    for (const PrereleasePoolCard &card : cards) {
        out.append(describe(card));
    }
    return out;
}

class PackCollationTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite()
    {
        directory = std::make_unique<QTemporaryDir>();
        ASSERT_TRUE(directory->isValid());
        writeFile(QStringLiteral("TST.json"), TEST_SET);
        writeFile(QStringLiteral("DRF.json"), DRAFT_ONLY_SET);
        ASSERT_TRUE(recipes.loadDirectory(directory->path(), &error)) << error.toStdString();
    }

    static void writeFile(const QString &name, const char *contents)
    {
        QFile file(QDir(directory->path()).filePath(name));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }

    static std::unique_ptr<QTemporaryDir> directory;
    static Server_PackRecipes recipes;
    static QString error;

    Server_PackCollation collation{recipes};
};

std::unique_ptr<QTemporaryDir> PackCollationTest::directory;
Server_PackRecipes PackCollationTest::recipes;
QString PackCollationTest::error;

TEST_F(PackCollationTest, LoadsEverySetFileAndPrefersPlay)
{
    EXPECT_EQ(recipes.setCount(), 2);
    EXPECT_EQ(recipes.setCodes(), (QStringList{QStringLiteral("DRF"), QStringLiteral("TST")}));
    EXPECT_EQ(collation.limitedBooster(QStringLiteral("TST")), QStringLiteral("play"));
    EXPECT_EQ(collation.limitedBooster(QStringLiteral("drf")), QStringLiteral("draft"));
    EXPECT_TRUE(collation.limitedBooster(QStringLiteral("NOPE")).isEmpty());
}

TEST_F(PackCollationTest, RejectsMalformedRecipes)
{
    QTemporaryDir bad;
    ASSERT_TRUE(bad.isValid());
    QFile file(QDir(bad.path()).filePath(QStringLiteral("BAD.json")));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write("{\"code\":\"BAD\"}");
    file.close();

    Server_PackRecipes other;
    QString message;
    EXPECT_FALSE(other.loadDirectory(bad.path(), &message));
    EXPECT_FALSE(message.isEmpty());
    EXPECT_EQ(other.setCount(), 0);

    EXPECT_FALSE(other.loadFile(QDir(bad.path()).filePath(QStringLiteral("missing.json")), &message));
}

TEST_F(PackCollationTest, AFailedDirectoryLoadKeepsTheLoadedSets)
{
    Server_PackRecipes loaded;
    QString message;
    ASSERT_TRUE(loaded.loadDirectory(directory->path(), &message)) << message.toStdString();
    const int before = loaded.setCount();

    QTemporaryDir bad;
    ASSERT_TRUE(bad.isValid());
    QFile file(QDir(bad.path()).filePath(QStringLiteral("BAD.json")));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write("{\"code\":\"BAD\"}");
    file.close();

    EXPECT_FALSE(loaded.loadDirectory(bad.path(), &message));
    EXPECT_EQ(loaded.setCount(), before);
}

TEST_F(PackCollationTest, KitIsSixPacksPlusThePromo)
{
    QString message;
    const QList<PrereleasePoolCard> kit = collation.openKit(QStringLiteral("TST"), 42, 6, &message);
    EXPECT_TRUE(message.isEmpty()) << message.toStdString();
    // Each pack is 4 cards (2 common, 1 rare, 1 basic or foil); the promo pack adds 1.
    EXPECT_EQ(kit.size(), 6 * 4 + 1);
    EXPECT_EQ(describe(kit.last()), QStringLiteral("Promo Dragon|PTST|1|foil"));
}

TEST_F(PackCollationTest, KitIsDeterministicForOneSeed)
{
    const QStringList first = describeAll(collation.openKit(QStringLiteral("TST"), 7));
    const QStringList second = describeAll(collation.openKit(QStringLiteral("TST"), 7));
    EXPECT_EQ(first, second);

    bool differs = false;
    for (quint64 seed = 1; seed <= 10 && !differs; ++seed) {
        differs = describeAll(collation.openKit(QStringLiteral("TST"), seed)) != first;
    }
    EXPECT_TRUE(differs);
}

TEST_F(PackCollationTest, APackDoesNotRepeatACardFromOneSheet)
{
    for (quint64 seed = 1; seed <= 100; ++seed) {
        const QList<QList<PrereleasePoolCard>> packs = collation.openPacks(QStringLiteral("TST"), 3, seed);
        ASSERT_EQ(packs.size(), 3);
        for (const QList<PrereleasePoolCard> &pack : packs) {
            QStringList commons;
            for (const PrereleasePoolCard &card : pack) {
                const QString key = describe(card);
                if (key.startsWith(QStringLiteral("Common"))) {
                    EXPECT_FALSE(commons.contains(key)) << key.toStdString();
                    commons.append(key);
                }
            }
        }
    }
}

TEST_F(PackCollationTest, FoilSheetsMarkTheirCardsFoil)
{
    bool sawFoil = false;
    for (quint64 seed = 1; seed <= 100 && !sawFoil; ++seed) {
        for (const QList<PrereleasePoolCard> &pack : collation.openPacks(QStringLiteral("TST"), 3, seed)) {
            for (const PrereleasePoolCard &card : pack) {
                if (QString::fromStdString(card.name()).startsWith(QStringLiteral("Foil"))) {
                    EXPECT_TRUE(card.foil());
                    sawFoil = true;
                }
            }
        }
    }
    EXPECT_TRUE(sawFoil);
}

TEST_F(PackCollationTest, CommanderPacksUseTheCommanderBooster)
{
    QString message;
    const QList<QList<PrereleasePoolCard>> packs = collation.openCommanderPacks(QStringLiteral("TST"), 2, 5, &message);
    EXPECT_TRUE(message.isEmpty()) << message.toStdString();
    ASSERT_EQ(packs.size(), 2);
    for (const QList<PrereleasePoolCard> &pack : packs) {
        ASSERT_EQ(pack.size(), 2);
        EXPECT_TRUE(describeAll(pack).contains(QStringLiteral("Legend Guy|TST|40|plain")));
    }

    EXPECT_TRUE(collation.openCommanderPacks(QStringLiteral("DRF"), 1, 5, &message).isEmpty());
    EXPECT_FALSE(message.isEmpty());
}

TEST_F(PackCollationTest, UnknownSetIsAnError)
{
    QString message;
    EXPECT_TRUE(collation.openKit(QStringLiteral("NOPE"), 1, 6, &message).isEmpty());
    EXPECT_FALSE(message.isEmpty());
}

// The shipped recipes are generated data: every Commander variant must be a whole 20-card pack,
// including sets with no legendary creature (there the pack is padded from the existing sheets).
// Read as JSON so unrelated recipe limits (e.g. oversized sheet weights) cannot mask this check.
TEST(PackRecipeDataTest, EveryCommanderBoosterVariantIsTwentyCards)
{
#ifdef COCKATRICE_SOURCE_DIR
    const QDir directory(QDir(QString::fromUtf8(COCKATRICE_SOURCE_DIR))
                             .absoluteFilePath(QStringLiteral("servatrice/data/pack-recipes")));
    const QStringList files = directory.entryList(QStringList{QStringLiteral("*.json")}, QDir::Files);
    EXPECT_FALSE(files.isEmpty());

    int variants = 0;
    for (const QString &name : files) {
        QFile file(directory.filePath(name));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << name.toStdString();
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
        ASSERT_EQ(parseError.error, QJsonParseError::NoError)
            << name.toStdString() << ": " << parseError.errorString().toStdString();
        const QJsonObject commander = document.object()
                                          .value(QStringLiteral("boosters"))
                                          .toObject()
                                          .value(QStringLiteral("commander"))
                                          .toObject();
        if (commander.isEmpty()) {
            continue;
        }
        const QJsonObject sheets = commander.value(QStringLiteral("sheets")).toObject();
        for (const QJsonValue &value : commander.value(QStringLiteral("variants")).toArray()) {
            ++variants;
            const QJsonObject picks = value.toObject().value(QStringLiteral("picks")).toObject();
            int cards = 0;
            for (auto pick = picks.constBegin(); pick != picks.constEnd(); ++pick) {
                cards += pick.value().toInt();
                EXPECT_TRUE(sheets.contains(pick.key()))
                    << name.toStdString() << " picks missing sheet " << pick.key().toStdString();
            }
            EXPECT_EQ(cards, 20) << name.toStdString();
        }
    }
    EXPECT_GT(variants, 0);
#else
    GTEST_SKIP() << "COCKATRICE_SOURCE_DIR is not defined";
#endif
}
// The shipped recipes must also load through the real loader: sheet weights are print-run
// numbers and some sheets (FIN wildcard, MSH foil) run past 32 bits.
TEST(PackRecipeDataTest, TheShippedRecipesLoadAndOpen)
{
#ifdef COCKATRICE_SOURCE_DIR
    const QDir directory(QDir(QString::fromUtf8(COCKATRICE_SOURCE_DIR))
                             .absoluteFilePath(QStringLiteral("servatrice/data/pack-recipes")));
    Server_PackRecipes shipped;
    QString message;
    ASSERT_TRUE(shipped.loadDirectory(directory.path(), &message)) << message.toStdString();
    ASSERT_GT(shipped.setCount(), 0);
    const Server_PackCollation shippedCollation(shipped);
    for (const QString &code : shipped.setCodes()) {
        EXPECT_FALSE(shippedCollation.openKit(code, 1).isEmpty()) << code.toStdString();
    }
#else
    GTEST_SKIP() << "COCKATRICE_SOURCE_DIR is not defined";
#endif
}
} // namespace
