// t5a-tgt-zone-b: one per-API routing list for `TgtZone$`, read by the support check and by the server's target pick.
// The list names only zones the resolve side can really pick a target in; APIs whose resolve can't act off the
// battlefield stay manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out = s.vetoReasons;
    for (const AbilitySupport &each : s.abilities) {
        out.append(each.reasons);
    }
    return out;
}

bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    if (!s.vetoReasons.isEmpty() || s.abilities.size() != 1) {
        return false;
    }
    return s.abilities[0].supported;
}

bool hasReason(const char *ability, const char *reason, const char *extra = "")
{
    return reasonsFor(ability, extra).contains(QString::fromLatin1(reason));
}

TargetZones zonesOf(const char *link)
{
    return TargetZones::parse(ScriptAbility::parse(QString::fromLatin1(link)));
}
} // namespace

// The routing list is per API: each entry is a zone its resolve picks a target in.
TEST(T5TgtZoneBTest, RoutingListIsPerApi)
{
    EXPECT_EQ(targetZoneRoute(QStringLiteral("FlipCoin")),
              (QStringList{QStringLiteral("Battlefield"), QStringLiteral("Stack")}));
    EXPECT_EQ(targetZoneRoute(QStringLiteral("Branch")),
              (QStringList{QStringLiteral("Battlefield"), QStringLiteral("Graveyard"), QStringLiteral("Stack")}));
    EXPECT_EQ(targetZoneRoute(QStringLiteral("Counter")), QStringList{QStringLiteral("Stack")});
    // Animate changes a spell on the stack ("target spell or permanent becomes red") as well as a permanent.
    EXPECT_EQ(targetZoneRoute(QStringLiteral("Animate")),
              (QStringList{QStringLiteral("Battlefield"), QStringLiteral("Stack")}));
    // #2542: a vote names the spell it votes on, on the stack (Split Decision).
    EXPECT_EQ(targetZoneRoute(QStringLiteral("Vote")), QStringList{QStringLiteral("Stack")});
    // APIs another slice owns, or no API at all, route nothing.
    EXPECT_TRUE(targetZoneRoute(QStringLiteral("Draw")).isEmpty());
    EXPECT_TRUE(targetZoneRoute(QString()).isEmpty());
}

// The shared reader says yes only for the zones of its API's route.
TEST(T5TgtZoneBTest, SharedReaderRoutesEachApisZones)
{
    EXPECT_TRUE(
        targetZonesSupported(ScriptAbility::parse(QStringLiteral("DB$ Effect | ValidTgts$ Card | TgtZone$ Stack"))));
    EXPECT_TRUE(targetZonesSupported(
        ScriptAbility::parse(QStringLiteral("DB$ Effect | ValidTgts$ Card | TgtZone$ Graveyard"))));
    EXPECT_FALSE(
        targetZonesSupported(ScriptAbility::parse(QStringLiteral("DB$ Effect | ValidTgts$ Card | TgtZone$ Exile"))));

    EXPECT_TRUE(targetZonesSupported(
        ScriptAbility::parse(QStringLiteral("DB$ Counter | ValidTgts$ Card | TgtZone$ Stack | TargetType$ Spell"))));
    EXPECT_FALSE(
        targetZonesSupported(ScriptAbility::parse(QStringLiteral("DB$ Counter | ValidTgts$ Card | TgtZone$ Stack"))));
    EXPECT_FALSE(targetZonesSupported(ScriptAbility::parse(
        QStringLiteral("DB$ Counter | ValidTgts$ Card | TgtZone$ Graveyard | TargetType$ Spell"))));

    EXPECT_TRUE(targetZonesSupported(
        ScriptAbility::parse(QStringLiteral("DB$ PutCounter | ValidTgts$ Card | TgtZone$ Battlefield,Exile"))));
    EXPECT_FALSE(targetZonesSupported(
        ScriptAbility::parse(QStringLiteral("DB$ PutCounter | ValidTgts$ Card | TgtZone$ Stack"))));
    // Without ValidTgts the counter families still read the zone of the card Defined$ names.
    EXPECT_TRUE(targetZonesSupported(
        ScriptAbility::parse(QStringLiteral("DB$ PutCounter | Defined$ Remembered | TgtZone$ Exile"))));

    EXPECT_TRUE(targetZonesSupported(
        ScriptAbility::parse(QStringLiteral("DB$ TargetOnly | ValidTgts$ Card | TgtZone$ Stack,Exile"))));
    EXPECT_FALSE(
        targetZonesSupported(ScriptAbility::parse(QStringLiteral("DB$ TargetOnly | ValidTgts$ Card | TgtZone$ Hand"))));

    EXPECT_TRUE(targetZonesSupported(
        ScriptAbility::parse(QStringLiteral("DB$ Pump | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard"))));
    EXPECT_FALSE(
        targetZonesSupported(ScriptAbility::parse(QStringLiteral("DB$ Pump | ValidTgts$ Creature | TgtZone$ Stack"))));

    EXPECT_TRUE(targetZonesSupported(
        ScriptAbility::parse(QStringLiteral("DB$ Branch | ValidTgts$ Creature | TgtZone$ Stack"))));
    EXPECT_TRUE(targetZonesSupported(
        ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | ValidTgts$ Card | TgtZone$ Stack"))));
    EXPECT_TRUE(targetZonesSupported(
        ScriptAbility::parse(QStringLiteral("DB$ GenericChoice | ValidTgts$ Card | TgtZone$ Stack,Battlefield"))));
    EXPECT_TRUE(
        targetZonesSupported(ScriptAbility::parse(QStringLiteral("DB$ FlipCoin | ValidTgts$ Card | TgtZone$ Stack"))));
    EXPECT_FALSE(targetZonesSupported(
        ScriptAbility::parse(QStringLiteral("DB$ FlipCoin | ValidTgts$ Card | TgtZone$ Graveyard"))));

    // A zone word the reader doesn't know is never routed.
    EXPECT_FALSE(
        targetZonesSupported(ScriptAbility::parse(QStringLiteral("DB$ Effect | ValidTgts$ Card | TgtZone$ Hand"))));
    EXPECT_FALSE(zonesOf("DB$ Effect | ValidTgts$ Card | TgtZone$ Hand").unsupported.isEmpty());
}

// The server's target pick reads exactly the written zones when the support check accepts them.
TEST(T5TgtZoneBTest, WrittenZonesAreWhatThePickerReads)
{
    EXPECT_EQ(
        targetZoneNames(ScriptAbility::parse(QStringLiteral("DB$ Branch | ValidTgts$ Creature | TgtZone$ Graveyard"))),
        QStringList{QStringLiteral("Graveyard")});
    EXPECT_EQ(targetZoneNames(ScriptAbility::parse(
                  QStringLiteral("DB$ GenericChoice | ValidTgts$ Card | TgtZone$ Stack,Battlefield"))),
              (QStringList{QStringLiteral("Stack"), QStringLiteral("Battlefield")}));
    // Animate is routed to the stack too ("target spell or permanent becomes red").
    EXPECT_EQ(targetZoneNames(ScriptAbility::parse(QStringLiteral("DB$ Animate | ValidTgts$ Card | TgtZone$ Stack"))),
              QStringList{QStringLiteral("Stack")});
    // Not routed: the family keeps its own answer.
    EXPECT_TRUE(targetZoneNames(ScriptAbility::parse(QStringLiteral("DB$ Animate | ValidTgts$ Card | TgtZone$ Exile")))
                    .isEmpty());
    // No ValidTgts: the parameter names no target.
    EXPECT_TRUE(targetZoneNames(ScriptAbility::parse(QStringLiteral("DB$ Effect | TgtZone$ Graveyard"))).isEmpty());
}

// Branch hands its target to a carrier TargetOnly link, which reads the zone itself.
TEST(T5TgtZoneBTest, BranchCarriesItsTargetZone)
{
    const char *extra = "SVar:X:Count$Valid Card.Self\n"
                        "SVar:DBTrue:DB$ Draw | NumCards$ 1\n"
                        "SVar:DBFalse:DB$ Draw | NumCards$ 1\n";
    EXPECT_TRUE(supported("Branch | ValidTgts$ Instant.YouCtrl | TgtZone$ Graveyard | BranchConditionSVar$ X | "
                          "TrueSubAbility$ DBTrue | FalseSubAbility$ DBFalse",
                          extra));
    EXPECT_TRUE(supported("Branch | ValidTgts$ Card | TgtZone$ Stack | BranchConditionSVar$ X | "
                          "TrueSubAbility$ DBTrue | FalseSubAbility$ DBFalse",
                          extra));
    EXPECT_TRUE(hasReason("Branch | ValidTgts$ Card | TgtZone$ Hand | BranchConditionSVar$ X | "
                          "TrueSubAbility$ DBTrue | FalseSubAbility$ DBFalse",
                          "param:Branch.TgtZone", extra));
}

// A Pump that grants a keyword to a graveyard card picks its target there (PumpZone$ applies it in that zone).
TEST(T5TgtZoneBTest, PumpReadsAGraveyardTarget)
{
    EXPECT_FALSE(hasReason("Pump | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | PumpZone$ Graveyard | "
                           "KW$ Encore:CardManaCost",
                           "param:Pump.TgtZone"));
    EXPECT_TRUE(hasReason("Pump | ValidTgts$ Creature | TgtZone$ Stack | KW$ Flying", "param:Pump.TgtZone"));
}

TEST(T5TgtZoneBTest, EffectReadsItsRoutedZones)
{
    EXPECT_FALSE(
        hasReason("Effect | ValidTgts$ Card | TgtZone$ Graveyard | RememberObjects$ Targeted", "param:Effect.TgtZone"));
    EXPECT_FALSE(
        hasReason("Effect | ValidTgts$ Card | TgtZone$ Stack | RememberObjects$ Targeted", "param:Effect.TgtZone"));
    EXPECT_TRUE(
        hasReason("Effect | ValidTgts$ Card | TgtZone$ Hand | RememberObjects$ Targeted", "param:Effect.TgtZone"));
    // No target at all: the zone names nothing the link reads.
    EXPECT_TRUE(hasReason("Effect | TgtZone$ Graveyard", "param:Effect.TgtZone"));
}

TEST(T5TgtZoneBTest, FlipCoinReadsAStackTarget)
{
    const char *extra = "SVar:DBWin:DB$ Draw | NumCards$ 1\nSVar:DBLose:DB$ Draw | NumCards$ 1\n";
    EXPECT_FALSE(
        hasReason("FlipCoin | ValidTgts$ Card | TgtZone$ Stack | WinSubAbility$ DBWin | LoseSubAbility$ DBLose",
                  "param:FlipCoin.TgtZone", extra));
    EXPECT_TRUE(
        hasReason("FlipCoin | ValidTgts$ Card | TgtZone$ Graveyard | WinSubAbility$ DBWin | LoseSubAbility$ DBLose",
                  "param:FlipCoin.TgtZone", extra));
}

TEST(T5TgtZoneBTest, GenericChoiceReadsStackOrBattlefield)
{
    const char *extra = "SVar:DBOne:DB$ Draw | NumCards$ 1\nSVar:DBTwo:DB$ Draw | NumCards$ 1\n";
    EXPECT_FALSE(hasReason("GenericChoice | ValidTgts$ Card | TgtZone$ Stack,Battlefield | Defined$ You | "
                           "Choices$ DBOne,DBTwo",
                           "param:GenericChoice.TgtZone", extra));
    EXPECT_TRUE(hasReason("GenericChoice | ValidTgts$ Card | TgtZone$ Graveyard | Defined$ You | Choices$ DBOne,DBTwo",
                          "param:GenericChoice.TgtZone", extra));
}

TEST(T5TgtZoneBTest, RepeatEachReadsAStackTarget)
{
    const char *extra = "SVar:DBSub:DB$ Draw | NumCards$ 1\n";
    EXPECT_FALSE(hasReason("RepeatEach | ValidTgts$ Card | TgtZone$ Stack | RepeatPlayers$ Player.Opponent | "
                           "RepeatSubAbility$ DBSub",
                           "param:RepeatEach.TgtZone", extra));
    EXPECT_TRUE(hasReason("RepeatEach | ValidTgts$ Card | TgtZone$ Graveyard | RepeatPlayers$ Player.Opponent | "
                          "RepeatSubAbility$ DBSub",
                          "param:RepeatEach.TgtZone", extra));
}
