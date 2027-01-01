/** @file graveyard_pick_owner_test.cpp
 *  @brief #4829: whose graveyards an untargeted ChangeZone pick reads (rules::picksFromEveryGraveyard), and a scan of
 *         every real script with such a pick.
 *  @ingroup Tests
 */

#include <QDirIterator>
#include <QFile>
#include <QMap>
#include <QSet>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

bool everyGraveyard(const char *params, const QMap<QString, QString> &svars = {})
{
    return picksFromEveryGraveyard(
        ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Hidden$ True | ") + QString::fromLatin1(params)), &svars);
}

} // namespace

TEST(GraveyardPickOwner, NoPlayerNamedReadsEveryGraveyard)
{
    EXPECT_TRUE(everyGraveyard("Origin$ Graveyard | Destination$ Exile | ChangeType$ Card"));
    EXPECT_TRUE(everyGraveyard("Origin$ Graveyard | Destination$ Exile | ChangeType$ Card.OppCtrl"));
    EXPECT_TRUE(everyGraveyard("Origin$ Graveyard | Destination$ Exile | ChangeType$ Card.!YouOwn"));
    EXPECT_TRUE(everyGraveyard("Origin$ Graveyard | Destination$ Battlefield | GainControl$ True"));
    EXPECT_TRUE(everyGraveyard("Origin$ Graveyard,Exile | Destination$ Hand | ChangeType$ Land.IsRemembered"));
    EXPECT_TRUE(everyGraveyard("Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature.YouOwn,Land"));
}

TEST(GraveyardPickOwner, NamedOwnersKeepTheirOwnReading)
{
    EXPECT_FALSE(everyGraveyard("Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature.YouOwn,Land.YouCtrl"));
    EXPECT_FALSE(everyGraveyard("Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Creature.YouOwn | "
                                "GainControl$ True"));
    EXPECT_FALSE(everyGraveyard("Origin$ Graveyard | Destination$ Exile | ChangeType$ Card | DefinedPlayer$ You"));
    EXPECT_FALSE(everyGraveyard("Origin$ Graveyard | Destination$ Exile | ChangeType$ Card | ValidTgts$ Player"));
    EXPECT_FALSE(everyGraveyard("Origin$ Graveyard | Destination$ Hand | ChooseFromDefined$ TriggeredCards"));
    EXPECT_FALSE(everyGraveyard("Origin$ Hand,Graveyard | Destination$ Battlefield | ChangeType$ Land"));
    EXPECT_FALSE(everyGraveyard("Origin$ Library,Graveyard | Destination$ Hand | ChangeType$ Land.Basic"));
    EXPECT_FALSE(everyGraveyard("Origin$ Exile | Destination$ Graveyard | ChangeType$ Card"));
    // "a card at random from your graveyard"
    EXPECT_FALSE(everyGraveyard("Origin$ Graveyard | Destination$ Hand | AtRandom$ True"));
}

TEST(GraveyardPickOwner, TheHighestValueInYourGraveyardIsYours)
{
    const char *pick = "Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Creature.cmcEQV";
    EXPECT_FALSE(everyGraveyard(pick, {{"V", "Count$ValidGraveyard Creature.YouOwn$GreatestCardManaCost"}}));
    EXPECT_TRUE(everyGraveyard(pick, {{"V", "Count$ValidGraveyard Creature$GreatestCardManaCost"}}));
    EXPECT_TRUE(everyGraveyard(pick, {{"V", "Count$ValidGraveyard Creature.YouOwn"}})) << "a number, not a card";
    EXPECT_TRUE(everyGraveyard(pick));
}

/// Every real hidden pick from a graveyard that names no player and no "you" filter offers every graveyard, is refused
/// by the support check, or is listed here with what its card says.
TEST(GraveyardPickOwner, RealScripts)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const QMap<QString, QString> ownByText{
        {"Davriel, Soul Broker", "the highest mana value from among cards in your graveyard"},
        {"Fossil Find", "a card at random from your graveyard"},
    };
    QSet<QString> own;
    int picks = 0;
    QDirIterator it(folder, {"*.txt"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        ASSERT_TRUE(file.open(QIODevice::ReadOnly));
        const CardScript script = CardScript::parse(QString::fromUtf8(file.readAll()));
        for (const CardFace &face : script.faces) {
            QList<ScriptAbility> links = face.abilities;
            for (const QString &body : face.svars) {
                links.append(ScriptAbility::parse(body));
            }
            for (const ScriptAbility &link : std::as_const(links)) {
                const QString origin = link.param("Origin").trimmed();
                if (link.api != "ChangeZone" || link.param("Hidden").trimmed() != "True" ||
                    (origin != "Graveyard" && origin != "Graveyard,Exile" && origin != "Exile,Graveyard") ||
                    link.has("DefinedPlayer") || link.has("ValidTgts") || link.has("Defined") ||
                    link.has("ChooseFromDefined") || link.param("ChangeType").contains("YouOwn") ||
                    link.param("ChangeType").contains("YouCtrl")) {
                    continue;
                }
                ++picks;
                if (!picksFromEveryGraveyard(link, &face.svars) &&
                    checkAbilityLink(link, false, &face.svars).isEmpty()) {
                    EXPECT_TRUE(ownByText.contains(face.name)) << face.name.toStdString();
                    own.insert(face.name);
                }
            }
        }
    }
    EXPECT_GT(picks, 50);
    for (auto card = ownByText.constBegin(); card != ownByText.constEnd(); ++card) {
        EXPECT_TRUE(own.contains(card.key())) << card.key().toStdString() << " no longer needs its exception";
    }
}
