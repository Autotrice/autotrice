// T8-105: an Animate's `staticAbilities$` grants. Scripts are made-up cards.

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *svars)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Creature Bear\nPT:1/1\nA:") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(svars);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
bool grantRefused(const QStringList &reasons)
{
    for (const QString &r : reasons) {
        if (r.startsWith(QLatin1String("grants:staticAbilities"))) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(T8105, CantSacrificeGrantedToTheReceiverIsRead)
{
    EXPECT_FALSE(
        grantRefused(reasonsOf("SP$ Animate | ValidTgts$ Creature | staticAbilities$ SCantSac | Duration$ Permanent",
                               "SVar:SCantSac:Mode$ CantSacrifice | ValidCard$ Card.Self | Description$ x\n")));
    EXPECT_FALSE(grantRefused(
        reasonsOf("SP$ Animate | ValidTgts$ Creature | staticAbilities$ SCantSac | Duration$ UntilTheEndOfYourNextTurn",
                  "SVar:SCantSac:Mode$ CantSacrifice | ValidCard$ Card.Self | Description$ x\n")));
}

TEST(T8105, CantSacrificeOfOtherCardsStaysManual)
{
    EXPECT_TRUE(grantRefused(reasonsOf("SP$ Animate | ValidTgts$ Creature | staticAbilities$ SCantSac",
                                       "SVar:SCantSac:Mode$ CantSacrifice | ValidCause$ Triggered.YouCtrl\n")));
    EXPECT_TRUE(grantRefused(reasonsOf("SP$ Animate | ValidTgts$ Creature | staticAbilities$ SCantSac",
                                       "SVar:SCantSac:Mode$ CantSacrifice | ValidCard$ Creature.YouCtrl\n")));
}

TEST(T8105, ConditionedAndLandPlayGrantsStayManual)
{
    // Restless Spire: "during your turn" would apply on the opponent's turn too if read as a plain buff.
    EXPECT_TRUE(grantRefused(
        reasonsOf("AB$ Animate | Cost$ U R | Defined$ Self | Power$ 2 | Toughness$ 1 | staticAbilities$ STFirstStrike",
                  "SVar:STFirstStrike:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ First Strike | Condition$ "
                  "PlayerTurn\n")));
}

namespace
{
QStringList allReasons(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList out = s.vetoReasons;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

TEST(T8105, SelfLiveCountBuffIsReadAndPlayPermissionGrantsStayManual)
{
    // Iron Man Armor: a live `AddPower$ X` on the receiver itself is read.
    EXPECT_FALSE(allReasons("Name:T\nManaCost:3\nTypes:Artifact Equipment\n"
                            "A:AB$ Animate | Cost$ 2 | Defined$ Self.nonCreature | Power$ 0 | Toughness$ 0 | Types$ "
                            "Creature,Artifact | staticAbilities$ Static\n"
                            "SVar:Static:Mode$ Continuous | AffectedDefined$ Self | AddPower$ X | AddToughness$ X\n"
                            "SVar:X:Count$Valid Artifact.YouCtrl\n")
                     .join(QLatin1Char(','))
                     .contains(QLatin1String("grants:staticAbilities")));
    // Nog: a graveyard land-play permission the buff would host: the server does not read MayPlay from a buff.
    EXPECT_TRUE(grantRefused(
        reasonsOf("AB$ Animate | Cost$ 3 | Defined$ Self | staticAbilities$ PlayLands | Duration$ Permanent",
                  "SVar:PlayLands:Mode$ Continuous | Affected$ Land.YouOwn | MayPlay$ True | AffectedZone$ Graveyard | "
                  "EffectZone$ Battlefield\n")));
    // Monk Class: a MayPlay on the exiled card itself, gated by a count.
    EXPECT_TRUE(grantRefused(reasonsOf(
        "AB$ Animate | Defined$ Remembered | staticAbilities$ StPlay | Duration$ Permanent",
        "SVar:StPlay:Mode$ Continuous | MayPlay$ True | EffectZone$ Exile | Affected$ Card.Self+nonLand | "
        "AffectedZone$ Exile | CheckSVar$ YouCastThisTurn\nSVar:YouCastThisTurn:Count$ThisTurnCast_Card.YouCtrl\n")));
}

TEST(T8105, CatchAllGrantNamesItsRealBlocker)
{
    const QStringList play = reasonsOf(
        "AB$ Animate | Cost$ 3 | Defined$ Self | staticAbilities$ PlayLands | Duration$ Permanent",
        "SVar:PlayLands:Mode$ Continuous | Affected$ Land.YouOwn | MayPlay$ True | AffectedZone$ Graveyard\n");
    EXPECT_TRUE(play.contains(QStringLiteral("grants:staticAbilities")));
    EXPECT_TRUE(play.contains(QStringLiteral("granted:MayPlay")));
    const QStringList gated = reasonsOf(
        "AB$ Animate | Defined$ Self | Power$ 2 | Toughness$ 1 | staticAbilities$ St",
        "SVar:St:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ First Strike | Condition$ PlayerTurn\n");
    EXPECT_TRUE(gated.contains(QStringLiteral("grants:staticAbilities")));
    EXPECT_TRUE(gated.contains(QStringLiteral("granted:Condition")));
}
