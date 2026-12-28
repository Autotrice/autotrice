// t5_dig_destinations: where Dig and DigUntil put the cards they pick and reveal, the library positions
// they place them at, and the players whose libraries they dig. Scripts are made-up cards; the real cards
// run when FORGE_CARDSFOLDER is set.

#include <QFile>
#include <QMap>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList check(const char *line, const QMap<QString, QString> &svars = {})
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, &svars);
}

QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

/// Every blocking reason of the card at @p path, across its abilities.
QStringList reasonsOf(const QString &folder, const char *path)
{
    QFile file(QStringLiteral("%1/%2.txt").arg(folder, QString::fromLatin1(path)));
    if (!file.open(QIODevice::ReadOnly)) {
        return {QStringLiteral("missing-file")};
    }
    const FaceSupport support = checkSupport(CardScript::parse(QString::fromUtf8(file.readAll())).faces.value(0));
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}
} // namespace

TEST(DigDestinationsTest, DigUntilFoundCardMayGoToTheGraveyard)
{
    // Old Stickfingers: the revealed creature cards go to the graveyard.
    EXPECT_EQ(check("DB$ DigUntil | Valid$ Creature | FoundDestination$ Graveyard"), QStringList{});
}

TEST(DigDestinationsTest, DigUntilFoundCardMayGoToTheTopOfTheLibrary)
{
    // The server moves a found card into the library at the top, which is FoundLibraryPosition$ 0.
    EXPECT_EQ(check("DB$ DigUntil | Valid$ Creature | FoundDestination$ Library | FoundLibraryPosition$ 0"),
              QStringList{});
    EXPECT_EQ(check("DB$ DigUntil | Valid$ Creature | FoundDestination$ Library"), QStringList{});
}

TEST(DigDestinationsTest, DigUntilRevealedCardsMayGoToTheHand)
{
    // Treasure Hunt: every revealed card goes to the hand.
    EXPECT_EQ(check("DB$ DigUntil | Valid$ Card.nonLand | RevealedDestination$ Hand"), QStringList{});
}

TEST(DigDestinationsTest, DigUntilRefusesPositionsAndZonesTheServerDoesNotPlace)
{
    EXPECT_TRUE(check("DB$ DigUntil | Valid$ Creature | FoundDestination$ Library | FoundLibraryPosition$ 2")
                    .contains(QStringLiteral("param:DigUntil.FoundLibraryPosition")));
    // A position only means something when the found card goes to the library.
    EXPECT_TRUE(check("DB$ DigUntil | Valid$ Creature | FoundLibraryPosition$ 0")
                    .contains(QStringLiteral("param:DigUntil.FoundLibraryPosition")));
    EXPECT_TRUE(check("DB$ DigUntil | Valid$ Creature | FoundDestination$ Command")
                    .contains(QStringLiteral("dig:found-destination")));
    EXPECT_TRUE(check("DB$ DigUntil | Valid$ Creature | RevealedDestination$ Library | RevealedLibraryPosition$ 2")
                    .contains(QStringLiteral("dig:library-position")));
}

TEST(DigDestinationsTest, DigStillPlacesThePickedAndRestCards)
{
    EXPECT_EQ(check("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | DestinationZone$ Library | LibraryPosition$ 0"),
              QStringList{});
    EXPECT_EQ(check("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | DestinationZone2$ Hand"), QStringList{});
    EXPECT_TRUE(check("SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | LibraryPosition$ 21")
                    .contains(QStringLiteral("dig:library-position")));
}

// A Forge script's DigUntil reads the player an earlier trigger, target or replay named. This is the same
// player seam for Dig and DigUntil; the reason to clear is dig:player.
TEST(DigDestinationsTest, DigUntilReadsThePlayerAnAuraIsAttachedTo)
{
    const QString text = QStringLiteral("Name:Test Aura\nManaCost:1 U\nTypes:Enchantment Aura\n"
                                        "K:Enchant:Player\n"
                                        "A:AB$ DigUntil | Cost$ T | Defined$ Player.EnchantedBy | Valid$ Card.Land\n");
    const FaceSupport support = checkSupport(CardScript::parse(text).faces.value(0));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(", ").toStdString();
}

TEST(DigDestinationsTest, RealCardsClearTheDigReasons)
{
    const QString folder = cardsFolder();
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    struct Case
    {
        const char *path;
        QStringList absent;
    };
    const QList<Case> cases = {
        // The found card goes to the graveyard or the top of the library.
        {"o/old_stickfingers", {QStringLiteral("dig:found-destination")}},
        {"p/part_in_friendship", {QStringLiteral("dig:found-destination")}},
        {"t/tunnel_vision", {QStringLiteral("dig:found-destination")}},
        // The revealed cards go to the hand.
        {"t/treasure_hunt", {QStringLiteral("dig:revealed-destination")}},
        // The rest goes to the top of the library.
        {"m/mass_polymorph", {QStringLiteral("dig:library-position")}},
        {"s/selvalas_stampede", {QStringLiteral("dig:library-position")}},
        {"s/synthetic_destiny", {QStringLiteral("dig:library-position")}},
        // The player named is the one the trigger, target or earlier link named.
        {"b/bismuth_mindrender", {QStringLiteral("dig:player")}},
        {"b/black_widow_super_spy", {QStringLiteral("dig:player")}},
        {"c/collision_of_realms", {QStringLiteral("dig:player")}},
        {"c/curse_of_unbinding", {QStringLiteral("dig:player")}},
        {"d/dazzling_sphinx", {QStringLiteral("dig:player")}},
        {"g/grima_sarumans_footman", {QStringLiteral("dig:player")}},
        {"m/mirko_vosk_mind_drinker", {QStringLiteral("dig:player")}},
        {"m/mirror_mad_phantasm", {QStringLiteral("dig:player")}},
        {"o/oath_of_druids", {QStringLiteral("dig:player")}},
        {"p/possibility_storm", {QStringLiteral("dig:player")}},
        {"r/reweave", {QStringLiteral("dig:player")}},
        {"t/trepanation_blade", {QStringLiteral("dig:player")}},
    };
    for (const Case &c : cases) {
        const QStringList reasons = reasonsOf(folder, c.path);
        EXPECT_FALSE(reasons.contains(QStringLiteral("missing-file"))) << c.path;
        for (const QString &reason : c.absent) {
            EXPECT_FALSE(reasons.contains(reason)) << c.path << ": " << reasons.join(", ").toStdString();
        }
    }
}

TEST(DigDestinationsTest, ExilingEveryLookedCardHasNoLookCap)
{
    // #2725: nothing is chosen, so "all but the bottom N" may cover a whole library (or none of it).
    EXPECT_EQ(check("DB$ Dig | DigNum$ 54 | ChangeNum$ All | DestinationZone$ Exile"), QStringList{});
    EXPECT_EQ(check("DB$ Dig | DigNum$ 0 | ChangeNum$ All | DestinationZone$ Exile"), QStringList{});
    // A look that offers a choice keeps the cap.
    for (const char *line : {"DB$ Dig | DigNum$ 21 | ChangeNum$ 1 | DestinationZone$ Exile",
                             "DB$ Dig | DigNum$ 21 | ChangeNum$ All | ChangeValid$ Creature | DestinationZone$ Exile",
                             "DB$ Dig | DigNum$ 21 | ChangeNum$ All | DestinationZone$ Exile | Optional$ True",
                             "DB$ Dig | DigNum$ 21 | ChangeNum$ All | DestinationZone$ Hand"}) {
        EXPECT_EQ(check(line), QStringList{QStringLiteral("cap:Dig.DigNum")}) << line;
    }
}
