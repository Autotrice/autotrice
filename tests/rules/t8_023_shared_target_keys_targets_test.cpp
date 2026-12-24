// t8-023-shared-target-keys-targets: the shared target reader judges a link's target shape once for every API.
// The player terms a mass effect may target are the ones the shared picker enforces (whose turn it is, more lands),
// an effect whose handler acts on each arrow may take several targets, and `Defined$ Targeted` beside `ValidTgts$`
// names the same arrow. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const char *ability, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + extra;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}

bool supported(const char *ability, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + extra;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

bool hasReason(const char *ability, const char *reason, const QString &extra = QString())
{
    return reasonsFor(ability, extra).contains(QString::fromLatin1(reason));
}
} // namespace

TEST(T8_023SharedTargetKeysTargetsTest, MassEffectTargetsThePlayersThePickerRestricts)
{
    // server_card_effects playerTargetLegality enforces activeOnly and moreLandsThanYou for every arrowed link, so
    // the shared target reader accepts those player terms on the mass effects too.
    EXPECT_TRUE(supported("DestroyAll | ValidTgts$ Player.Opponent+Active | ValidCards$ Creature"));
    EXPECT_TRUE(supported("DamageAll | ValidTgts$ Player.withMoreLandsThanYou | ValidCards$ Creature | NumDmg$ 1"));
    EXPECT_TRUE(supported("PumpAll | ValidTgts$ Player.Opponent+Active | ValidCards$ Creature | NumAtt$ 1"));
    // #2759: DestroyAll takes one card target too (Strip Bare), but not a list naming both kinds.
    EXPECT_FALSE(hasReason("DestroyAll | ValidTgts$ Creature | ValidCards$ Creature", "targets:DestroyAll"));
    EXPECT_TRUE(hasReason("DestroyAll | ValidTgts$ Creature,Player | ValidCards$ Creature", "targets:DestroyAll"));
    // On the other mass effects a card target is still something else: they act on the targeted player's permanents.
    EXPECT_TRUE(hasReason("DamageAll | ValidTgts$ Creature | ValidCards$ Creature | NumDmg$ 1", "targets:DamageAll"));
}

TEST(T8_023SharedTargetKeysTargetsTest, SeveralTargetsTableMatchesTheHandlers)
{
    // each_damage_handler declares multipleTargets: it plans one damage batch per arrow.
    EXPECT_TRUE(supported("EachDamage | ValidTgts$ Creature | DefinedDamagers$ Valid Creature.YouCtrl | NumDmg$ 1 | "
                          "TargetMax$ 2"));
    // connive_handler does not: a Connive still acts on one target.
    EXPECT_TRUE(hasReason("Connive | ValidTgts$ Creature.YouCtrl | TargetMax$ 2", "targets:many"));
}

TEST(T8_023SharedTargetKeysTargetsTest, EffectKeepsTheParentTargetItImprints)
{
    // effect_static_handler reads ImprintCards$ Targeted from the parent link's target, like RememberObjects$.
    const QString unblockable =
        QStringLiteral("SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ Card.IsImprinted | Description$ x\n");
    const QStringList chainReasons = reasonsFor(
        "TargetOnly | ValidTgts$ Creature | SubAbility$ DBEffect",
        QStringLiteral("SVar:DBEffect:DB$ Effect | ImprintCards$ Targeted | StaticAbilities$ Unblockable\n") +
            unblockable);
    EXPECT_TRUE(chainReasons.isEmpty()) << chainReasons.join(QStringLiteral("|")).toStdString();
    // With no earlier target there is nothing to keep.
    EXPECT_TRUE(
        hasReason("Effect | ImprintCards$ Targeted | StaticAbilities$ Unblockable", "targets:none", unblockable));
}

TEST(T8_023SharedTargetKeysTargetsTest, PlayActsOnEachArrowItPlans)
{
    // play_handler plans one play per arrowed card (its multipleTargets() says so), so a TargetMax$ that is an
    // amount the server can count is read instead of refused as targets:many.
    EXPECT_TRUE(supported("Play | ValidTgts$ Instant.OppCtrl,Sorcery.OppCtrl | TgtZone$ Graveyard | TargetMin$ 0 | "
                          "TargetMax$ OneEach | TargetsForEachPlayer$ True | Amount$ All | ValidSA$ Spell | "
                          "WithoutManaCost$ True | Optional$ True | ReplaceGraveyard$ Exile",
                          QStringLiteral("SVar:OneEach:PlayerCountOpponents$Amount\n")));
    // An amount the server can't count is named as the expression it can't read, not as a target count.
    EXPECT_TRUE(
        hasReason("Play | ValidTgts$ Instant.OppCtrl | TgtZone$ Graveyard | TargetMax$ NoSuchSVar | Amount$ All",
                  "expr:Play.TargetMax"));
}

TEST(T8_023SharedTargetKeysTargetsTest, ChangeZoneAllTargetsEachPlayerThroughTheSharedBounds)
{
    // zone_all_handler declares multipleTargets: it acts on each targeted player's graveyard in turn. The shared
    // target planner judges the bounds, so an amount the server works out at resolve is read.
    EXPECT_TRUE(supported("ChangeZoneAll | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Player | TargetMin$ 0 | "
                          "TargetMax$ MaxTgt | ChangeType$ Card",
                          QStringLiteral("SVar:MaxTgt:PlayerCountPlayers$Amount\n")));
    // An amount the server can't count keeps it manual.
    EXPECT_TRUE(hasReason("ChangeZoneAll | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Player | "
                          "TargetMax$ NoSuchSVar | ChangeType$ Card",
                          "targets:ChangeZoneAll"));
    // An impossible pair is still refused.
    EXPECT_TRUE(hasReason("ChangeZoneAll | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Player | TargetMin$ 3 | "
                          "TargetMax$ 2 | ChangeType$ Card",
                          "targets:many"));
}

TEST(T8_023SharedTargetKeysTargetsTest, EachDamageReadsDefinedTargetedBesideItsArrow)
{
    // Defined$ Targeted names the very card ValidTgts$ chose (each_damage_handler reads ctx.targets).
    EXPECT_TRUE(supported("EachDamage | ValidTgts$ Creature | DefinedDamagers$ Valid Creature.YouCtrl | "
                          "Defined$ Targeted | NumDmg$ 1"));
    // Any other Defined$ beside ValidTgts$ names a second subject the handler would ignore.
    EXPECT_TRUE(hasReason("EachDamage | ValidTgts$ Creature | DefinedDamagers$ Valid Creature.YouCtrl | "
                          "Defined$ Remembered | NumDmg$ 1",
                          "targets:EachDamage.defined"));
}
