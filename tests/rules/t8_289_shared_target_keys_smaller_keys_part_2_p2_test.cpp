// t8-289 part 2 (Shared target keys: smaller keys): the shared target gate reads a Destroy's
// TargetsWithEqualToughness, an Effect's TargetsWithSameCreatureType, an ExchangeControl's shared card type
// with the triggered card, and a ChooseCard's graveyard target zone. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using namespace rules;

namespace
{

CardFace faceOf(const QString &lines)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + lines).faces[0];
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", "));
}

bool supported(const QString &ability)
{
    const FaceSupport support = checkSupport(faceOf(QStringLiteral("A:SP$ ") + ability + QLatin1Char('\n')));
    return support.abilities.size() == 1 && support.abilities[0].supported;
}

QStringList reasonsOf(const QString &ability)
{
    const FaceSupport support = checkSupport(faceOf(QStringLiteral("A:SP$ ") + ability + QLatin1Char('\n')));
    return support.abilities.isEmpty() ? support.vetoReasons : support.abilities[0].reasons;
}

/// The reasons of a link written out in full (`A:AB$ ...`, with its extra lines).
QStringList reasonsOfLine(const QString &lines)
{
    const FaceSupport support = checkSupport(faceOf(lines));
    return support.abilities.isEmpty() ? support.vetoReasons : support.abilities[0].reasons;
}

} // namespace

// V.A.T.S.: "choose any number of target creatures with equal toughness". The shared gate reads the flag; the
// server compares the drawn targets' toughness.
TEST(T8289SharedTargetKeysPart2P2, DestroyReadsTargetsWithEqualToughness)
{
    const QString vats = QStringLiteral("Destroy | ValidTgts$ Creature | TargetMin$ 0 | "
                                        "TargetMax$ Count$Valid Creature | TargetsWithEqualToughness$ True");
    EXPECT_TRUE(supported(vats)) << joined(reasonsOf(vats)).toStdString();

    // Only the True flag is a restriction the server reads.
    const QString off = QStringLiteral("Destroy | ValidTgts$ Creature | TargetsWithEqualToughness$ False");
    EXPECT_TRUE(reasonsOf(off).contains(QStringLiteral("param:Destroy.TargetsWithEqualToughness")))
        << joined(reasonsOf(off)).toStdString();

    // It constrains the link's own arrows, so a link with no ValidTgts$ keeps the reason.
    const QString noTarget = QStringLiteral("Destroy | Defined$ Self | TargetsWithEqualToughness$ True");
    EXPECT_TRUE(reasonsOf(noTarget).contains(QStringLiteral("param:Destroy.TargetsWithEqualToughness")))
        << joined(reasonsOf(noTarget)).toStdString();
}

// Secret Tunnel: "two target creatures you control that share a creature type can't be blocked this turn". The
// Effect remembers its targets and applies the static to them; the server checks the shared type.
TEST(T8289SharedTargetKeysPart2P2, EffectReadsTargetsWithSameCreatureType)
{
    const QString tunnel = QStringLiteral("A:AB$ Effect | Cost$ 4 T | ValidTgts$ Creature.YouCtrl | "
                                          "RememberObjects$ Targeted | TargetsWithSameCreatureType$ True | "
                                          "TargetMin$ 2 | TargetMax$ 2 | StaticAbilities$ Unblockable\n"
                                          "SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ Card.IsRemembered\n");
    EXPECT_TRUE(reasonsOfLine(tunnel).isEmpty()) << joined(reasonsOfLine(tunnel)).toStdString();

    // Only the True flag is a restriction the server reads.
    const QString off = QStringLiteral("A:AB$ Effect | Cost$ 4 T | ValidTgts$ Creature.YouCtrl | "
                                       "RememberObjects$ Targeted | TargetsWithSameCreatureType$ False | "
                                       "TargetMin$ 2 | TargetMax$ 2 | StaticAbilities$ Unblockable\n"
                                       "SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ Card.IsRemembered\n");
    EXPECT_TRUE(reasonsOfLine(off).contains(QStringLiteral("param:Effect.TargetsWithSameCreatureType")))
        << joined(reasonsOfLine(off)).toStdString();

    // It constrains the link's own arrows, so a link with no ValidTgts$ keeps the reason.
    const QString noTarget = QStringLiteral("A:AB$ Effect | Cost$ 4 T | RememberObjects$ Self | "
                                            "TargetsWithSameCreatureType$ True | StaticAbilities$ Unblockable\n"
                                            "SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ Card.IsRemembered\n");
    EXPECT_TRUE(reasonsOfLine(noTarget).contains(QStringLiteral("param:Effect.TargetsWithSameCreatureType")))
        << joined(reasonsOfLine(noTarget)).toStdString();

    // ChangeZone judges its own copy (zone_move_spec reads only the True flag).
    const QString changeZone = QStringLiteral("ChangeZone | ValidTgts$ Creature | TargetsWithSameCreatureType$ True | "
                                              "TargetMin$ 2 | TargetMax$ 2 | Origin$ Battlefield | Destination$ Hand");
    EXPECT_FALSE(reasonsOf(changeZone).contains(QStringLiteral("param:ChangeZone.TargetsWithSameCreatureType")))
        << joined(reasonsOf(changeZone)).toStdString();
}

// Confusion in the Ranks: the entering permanent's controller chooses a permanent another player controls
// that shares a card type with it. The exchange compares the two cards' types.
TEST(T8289SharedTargetKeysPart2P2, ExchangeControlSharesACardTypeWithTheTriggeredCard)
{
    const CardFace face =
        faceOf(QStringLiteral("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                              "ValidCard$ Artifact,Creature,Enchantment | Execute$ TrigExchange\n"
                              "SVar:TrigExchange:DB$ ExchangeControl | Defined$ TriggeredCard | "
                              "TargetingPlayer$ TriggeredCardController | "
                              "TargetsWithDefinedController$ NonTriggeredCardController | ValidTgts$ Permanent | "
                              "TargetsWithSharedCardType$ TriggeredCard\n"));
    const QStringList reasons = checkTriggerLine(face, face.triggers[0]);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

// Command the Dreadhorde: "choose any number of target creature and/or planeswalker cards in graveyards".
// ChooseCard routes its target to the graveyard and takes the targeted cards as its choice.
TEST(T8289SharedTargetKeysPart2P2, ChooseCardReadsAGraveyardTarget)
{
    EXPECT_TRUE(targetZoneRoute(QStringLiteral("ChooseCard")).contains(QStringLiteral("Graveyard")));
    const QString dreadhorde =
        QStringLiteral("ChooseCard | TargetMin$ 0 | TargetMax$ NumCreatPW | ValidTgts$ Creature,Planeswalker | "
                       "TgtZone$ Graveyard | SubAbility$ DBDamage\n"
                       "SVar:NumCreatPW:Count$ValidGraveyard Creature,Planeswalker\n"
                       "SVar:DBDamage:DB$ DealDamage | Defined$ You | NumDmg$ X\n"
                       "SVar:X:Targeted$CardManaCost");
    EXPECT_TRUE(supported(dreadhorde)) << joined(reasonsOf(dreadhorde)).toStdString();

    // A zone the ChooseCard handler doesn't read stays manual.
    const QString hand = QStringLiteral("ChooseCard | TargetMin$ 0 | TargetMax$ 1 | ValidTgts$ Creature | "
                                        "TgtZone$ Hand");
    EXPECT_TRUE(reasonsOf(hand).contains(QStringLiteral("param:ChooseCard.TgtZone")))
        << joined(reasonsOf(hand)).toStdString();
}
