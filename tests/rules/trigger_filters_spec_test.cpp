// F2: SpellCast ValidSA and trigger Static, IsPresent, CheckSVar.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec specOf(const char *params)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromLatin1(params)));
}

QStringList reasonsOf(const char *trigger, const char *svars = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\nT:") +
                         QString::fromLatin1(trigger) + QLatin1Char('\n') + QString::fromLatin1(svars);
    const CardFace face = CardScript::parse(text).faces[0];
    return face.triggers.isEmpty() ? QStringList{QStringLiteral("(no trigger)")}
                                   : checkTriggerLine(face, face.triggers[0]);
}

bool castMatches(const TriggerSpec &spec, const QStringList &types)
{
    const TriggerEventRule *rule = nullptr;
    for (const TriggerMode &m : TriggerModeRegistry::instance().modes()) {
        for (const TriggerEventRule &e : m.events) {
            if (e.event == TriggerSpec::Event::SpellCast) {
                rule = &e;
            }
        }
    }
    if (!rule) {
        ADD_FAILURE() << "no SpellCast rule";
        return false;
    }
    TriggerContext ctx;
    ctx.casterIsController = true;
    ctx.spell.card.typesKnown = true;
    ctx.spell.card.types = types;
    ctx.spell.colorsKnown = true;
    return rule->matches(spec, ctx);
}
} // namespace

TEST(TriggerFiltersSpecTest, SpellCastValidSaSpellIsSupported)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.hasSpellAbilityFilter);
    EXPECT_TRUE(castMatches(s, {"Instant"}));
}

TEST(TriggerFiltersSpecTest, SpellCastValidSaPropsFilterTheSpell)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.Creature | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(castMatches(s, {"Creature"}));
    EXPECT_FALSE(castMatches(s, {"Instant"}));
    const TriggerSpec alt = specOf("Mode$ SpellCast | ValidSA$ Spell.Creature,Spell.Instant | Execute$ X");
    EXPECT_EQ(alt.unsupported, QStringList{});
    EXPECT_TRUE(castMatches(alt, {"Instant"}));
    EXPECT_FALSE(castMatches(alt, {"Land"}));
}

TEST(TriggerFiltersSpecTest, SpellCastValidSaOtherFormsStayManual)
{
    const QStringList reason{"trigger-param:SpellCast.ValidSA"};
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidSA$ Activated | Execute$ X").unsupported, reason);
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidSA$ SpellAbility.Chosen | Execute$ X").unsupported, reason);
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidSA$ Spell.EquippedBy | Execute$ X").unsupported, reason);
    EXPECT_FALSE(specOf("Mode$ SpellCast | ValidSA$ Activated | Execute$ X").supported());
}

TEST(TriggerFiltersSpecTest, StaticTrueIsReadCentrallyAndNeverOffered)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | Static$ True | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.staticCleanup);
    EXPECT_FALSE(s.matches(TriggerSpec::Event::SpellCast));
    const TriggerSpec phase = specOf("Mode$ Phase | Phase$ Upkeep | Static$ True | Execute$ X");
    EXPECT_TRUE(phase.staticCleanup);
    EXPECT_FALSE(phase.matches(TriggerSpec::Event::Phase));
}

TEST(TriggerFiltersSpecTest, StaticOtherThanTrueStaysManual)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | Static$ False | Execute$ X");
    EXPECT_FALSE(s.staticCleanup);
    EXPECT_EQ(s.unsupported, (QStringList{"trigger-param:SpellCast.Static"}));
}

TEST(TriggerFiltersSpecTest, StaticTriggerChainOtherThanCleanupKeepsItsReason)
{
    const QStringList cleanup = reasonsOf("Mode$ SpellCast | ValidCard$ Card | Static$ True | Execute$ Clr",
                                          "SVar:Clr:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_EQ(cleanup, QStringList{});
    const QStringList draw =
        reasonsOf("Mode$ SpellCast | ValidCard$ Card | Static$ True | Execute$ Dr", "SVar:Dr:DB$ Draw | NumCards$ 1\n");
    EXPECT_TRUE(draw.contains(QStringLiteral("trigger-param:SpellCast.Static")));
}

TEST(TriggerFiltersSpecTest, IsPresentAndCheckSVarGateEveryModeCentrally)
{
    for (const char *mode : {"Mode$ SpellCast | ValidCard$ Card", "Mode$ Phase | Phase$ Upkeep",
                             "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self",
                             "Mode$ Attacks | ValidCard$ Creature.YouCtrl"}) {
        const QString base = QString::fromLatin1(mode);
        const TriggerSpec present = TriggerSpec::parse(
            ScriptAbility::parse(base + QStringLiteral(" | IsPresent$ Creature.YouCtrl | Execute$ X")));
        EXPECT_EQ(present.unsupported, QStringList{}) << mode;
        EXPECT_TRUE(present.gate.conditional) << mode;
        const TriggerSpec check = TriggerSpec::parse(ScriptAbility::parse(
            base + QStringLiteral(" | CheckSVar$ Count$Valid Land.YouCtrl | SVarCompare$ GE3 | Execute$ X")));
        EXPECT_EQ(check.unsupported, QStringList{}) << mode;
        EXPECT_TRUE(check.gate.conditional) << mode;
    }
}

TEST(TriggerFiltersSpecTest, AbilityCastValidSaNamedFormsAreSupportedOthersManual)
{
    EXPECT_EQ(specOf("Mode$ AbilityCast | ValidSA$ Activated.Loyalty | ValidCard$ Card | Execute$ X").unsupported,
              QStringList{});
    EXPECT_EQ(specOf("Mode$ AbilityCast | ValidSA$ Activated.Foo | ValidCard$ Card | Execute$ X").unsupported,
              (QStringList{"trigger-param:AbilityCast.ValidSA"}));
}

// CS3: cost-paid facts on the paid event.

TEST(TriggerFiltersSpecTest, FreeCastCompareIsSupportedOnThePaidEvent)
{
    for (const char *sa : {"Spell.ManaSpent EQ0", "Spell.ManaSpent LT1", "Spell.ManaSpent LE0"}) {
        const TriggerSpec s =
            specOf((std::string("Mode$ SpellCast | ValidCard$ Card | ValidSA$ ") + sa + " | Execute$ X").c_str());
        EXPECT_EQ(s.unsupported, QStringList{}) << sa;
        EXPECT_TRUE(s.needsCostFacts) << sa;
    }
    // The paid event carries no target: a TargetsValid$ trigger cannot meet it.
    EXPECT_EQ(
        specOf("Mode$ SpellCast | ValidSA$ Spell.ManaSpent EQ0 | TargetsValid$ Creature | Execute$ X").unsupported,
        (QStringList{"trigger-param:SpellCast.ValidSA"}));
}

TEST(TriggerFiltersSpecTest, FreeCastCompareIsJudgedOnZeroSpent)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.ManaSpent EQ0 | Execute$ X");
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::SpellCast);
    ASSERT_NE(rule, nullptr);
    TriggerContext ctx;
    ctx.casterIsController = true;
    ctx.spellPaidEvent = true;
    ctx.spell.card.typesKnown = true;
    ctx.spell.card.types = {"Creature"};
    ctx.spell.paidKnown = true;
    ctx.spell.manaSpent = 0;
    EXPECT_TRUE(rule->matches(s, ctx));
    ctx.spell.manaSpent = 2;
    EXPECT_FALSE(rule->matches(s, ctx));
}

TEST(TriggerFiltersSpecTest, ValidSaOnCardIsReadLikeValidSa)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | ValidSAonCard$ Spell.ManaSpent GE4 | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.hasSpellAbilityFilter);
    EXPECT_TRUE(s.needsCostFacts);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::SpellCast);
    ASSERT_NE(rule, nullptr);
    TriggerContext ctx;
    ctx.casterIsController = true;
    ctx.spellPaidEvent = true;
    ctx.spell.card.typesKnown = true;
    ctx.spell.card.types = {"Instant"};
    ctx.spell.paidKnown = true;
    ctx.spell.manaSpent = 4;
    EXPECT_TRUE(rule->matches(s, ctx));
    ctx.spell.manaSpent = 3;
    EXPECT_FALSE(rule->matches(s, ctx));
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidSAonCard$ Activated | Execute$ X").unsupported,
              (QStringList{"trigger-param:SpellCast.ValidSA"}));
    EXPECT_FALSE(specOf("Mode$ SpellCast | ValidSA$ Spell | ValidSAonCard$ Spell | Execute$ X").unsupported.isEmpty());
}

TEST(TriggerFiltersSpecTest, ChangesZoneManaSpentColourReadsTheEnteringPermanent)
{
    const TriggerSpec s = specOf("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                                 "ManaSpent$ R | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Entered);
    ASSERT_NE(rule, nullptr);
    TriggerContext ctx;
    ctx.facts.typesKnown = true;
    ctx.facts.types = {"Creature"};
    ctx.facts.isSource = true;
    EXPECT_FALSE(rule->matches(s, ctx)); // no record of any mana spent
    ctx.facts.manaSpent = {0, 0, 0, 2, 0, 0};
    EXPECT_TRUE(rule->matches(s, ctx));
    ctx.facts.manaSpent = {2, 0, 0, 0, 0, 0};
    EXPECT_FALSE(rule->matches(s, ctx));
    // A colour word the server cannot index, or a leaver (the mana record is gone), stays manual.
    EXPECT_EQ(
        specOf("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | ManaSpent$ R G | "
               "Execute$ X")
            .unsupported,
        (QStringList{"trigger-param:ChangesZone.ManaSpent"}));
    EXPECT_FALSE(specOf("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                        "ManaSpent$ R | Execute$ X")
                     .unsupported.isEmpty());
}

TEST(TriggerFiltersSpecTest, CastCostCountsAreEvaluatedFromTheRecord)
{
    const QMap<QString, QString> svars;
    const CountExpr alt = CountExpr::parseAmount("Count$AltCost.5.2", svars);
    ASSERT_TRUE(alt.isSupported());
    BoardView board;
    EXPECT_FALSE(alt.evaluate(board).has_value()); // a manual cast: unknown
    board.altCostPaid = true;
    EXPECT_EQ(alt.evaluate(board), 5);
    board.altCostPaid = false;
    EXPECT_EQ(alt.evaluate(board), 2);

    const CountExpr red = CountExpr::parseAmount("Count$EachSpentToCast.R", svars);
    const CountExpr halfBlack = CountExpr::parseAmount("Count$EachSpentToCast.B/HalfDown", svars);
    const CountExpr colours = CountExpr::parseAmount("Count$ManaColorsPaid", svars);
    ASSERT_TRUE(red.isSupported());
    ASSERT_TRUE(halfBlack.isSupported());
    ASSERT_TRUE(colours.isSupported());
    EXPECT_FALSE(red.evaluate(board).has_value());
    board.manaSpent = QList<int>({1, 0, 3, 2, 0, 1});
    EXPECT_EQ(red.evaluate(board), 2);
    EXPECT_EQ(halfBlack.evaluate(board), 1);
    EXPECT_EQ(colours.evaluate(board), 3);
    EXPECT_FALSE(CountExpr::parseAmount("Count$EachSpentToCast.Q", svars).isSupported());
}

// CS10: AbilityCast kinds. Made-up faces only.
namespace
{
bool activationMatches(const TriggerSpec &spec, const QStringList &kinds, const QString &zone = QStringLiteral("table"))
{
    const TriggerEventRule *rule = nullptr;
    for (const TriggerMode &m : TriggerModeRegistry::instance().modes()) {
        for (const TriggerEventRule &e : m.events) {
            if (e.event == TriggerSpec::Event::AbilityActivated && m.name == QLatin1String("AbilityCast")) {
                rule = &e;
            }
        }
    }
    if (!rule) {
        ADD_FAILURE() << "no AbilityActivated rule";
        return false;
    }
    TriggerContext ctx;
    ctx.activationKinds = kinds;
    ctx.originZone = zone;
    ctx.facts.youControl = true;
    return rule->matches(spec, ctx);
}
} // namespace

TEST(TriggerFiltersSpecTest, AbilityCastNotManaAbilityFromAnyZoneIsSupported)
{
    const TriggerSpec s =
        specOf("Mode$ AbilityCast | ValidActivatingPlayer$ Player | ValidSA$ SpellAbility.!ManaAbility | "
               "TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_FALSE(s.activationFromBattlefield);
    EXPECT_TRUE(activationMatches(s, {}, "hand"));
    EXPECT_TRUE(activationMatches(s, {}, "grave"));
    EXPECT_FALSE(activationMatches(s, {"ManaAbility", "TapCost"})) << "a mana ability is not heard";
}

TEST(TriggerFiltersSpecTest, AbilityCastWithoutValidSaHearsManaAbilities)
{
    const TriggerSpec s = specOf("Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidCard$ Land | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.activationIncludesMana);
    // Judged against the source's facts: a typeless context is not a Land, so only the kinds are checked here.
    const TriggerSpec any = specOf("Mode$ AbilityCast | ValidActivatingPlayer$ You | Execute$ X");
    EXPECT_EQ(any.unsupported, QStringList{});
    EXPECT_TRUE(activationMatches(any, {"ManaAbility", "TapCost"}));
    EXPECT_TRUE(activationMatches(any, {}));
}

TEST(TriggerFiltersSpecTest, AbilityCastTapCostKinds)
{
    const TriggerSpec with = specOf("Mode$ AbilityCast | ValidSA$ Activated.hasTapCost | Execute$ X");
    EXPECT_EQ(with.unsupported, QStringList{});
    EXPECT_TRUE(activationMatches(with, {"TapCost"}));
    EXPECT_TRUE(activationMatches(with, {"ManaAbility", "TapCost"})) << "a mana ability with a tap cost counts";
    EXPECT_FALSE(activationMatches(with, {}));
    // Artifact Possession / Haunting Wind: a mana ability is an activated ability (CR 605.1a), so only one without {T}
    // in its cost (a Treasure) is "without {T}"; a land's tap ability is not.
    const TriggerSpec noTap = specOf("Mode$ AbilityCast | ValidSA$ Activated.!hasTapCost | Execute$ X");
    EXPECT_EQ(noTap.unsupported, QStringList{});
    EXPECT_TRUE(activationMatches(noTap, {"ManaAbility"}));
    EXPECT_FALSE(activationMatches(noTap, {"ManaAbility", "TapCost"}));
    EXPECT_TRUE(activationMatches(noTap, {}));
    const TriggerSpec without = specOf("Mode$ AbilityCast | ValidSA$ Activated.!hasTapCost+!ManaAbility | Execute$ X");
    EXPECT_EQ(without.unsupported, QStringList{});
    EXPECT_TRUE(activationMatches(without, {}));
    EXPECT_FALSE(activationMatches(without, {"TapCost"}));
    EXPECT_FALSE(activationMatches(without, {"ManaAbility"}));
}

TEST(TriggerFiltersSpecTest, AbilityCastCostKindsAreRead)
{
    const TriggerSpec sac =
        specOf("Mode$ AbilityCast | ValidSA$ SpellAbility.!ManaAbility+SacrificedToPay | Execute$ X");
    EXPECT_EQ(sac.unsupported, QStringList{});
    EXPECT_TRUE(activationMatches(sac, {"SacrificedToPay"}));
    EXPECT_FALSE(activationMatches(sac, {"TapCost"}));
    const TriggerSpec counters =
        specOf("Mode$ AbilityCast | ValidSA$ SpellAbility.!ManaAbility+CountersRemovedToPayGE2 | Execute$ X");
    EXPECT_EQ(counters.unsupported, QStringList{});
    EXPECT_TRUE(activationMatches(counters, {"CountersRemovedToPayGE2"}));
    EXPECT_FALSE(activationMatches(counters, {}));
    const TriggerSpec exhaust = specOf("Mode$ AbilityCast | ValidSA$ Activated.Exhaust+!ManaAbility | Execute$ X");
    EXPECT_EQ(exhaust.unsupported, QStringList{});
    EXPECT_TRUE(activationMatches(exhaust, {"Exhaust"}));
    EXPECT_FALSE(activationMatches(exhaust, {}));
    // Ninjutsu is activated from the hand (#3607).
    const TriggerSpec ninjutsu = specOf("Mode$ AbilityCast | ValidSA$ Activated.Ninjutsu | Execute$ X");
    EXPECT_EQ(ninjutsu.unsupported, QStringList{});
    EXPECT_TRUE(activationMatches(ninjutsu, {"Ninjutsu"}, "hand"));
    EXPECT_FALSE(activationMatches(ninjutsu, {}, "hand"));
}

TEST(TriggerFiltersSpecTest, AbilityCastKindsTheServerDoesNotRaiseStayManual)
{
    // #2172 made bare `Activated` supported (any activated ability, as with no ValidSA$); an unknown property on it
    // still is not.
    for (const char *sa : {"Activated.Outlast", "Activated.Embalm", "SpellAbility.Bogus", "Activated.hasTapCost+Bogus",
                           "Activated.Bogus"}) {
        EXPECT_TRUE(
            specOf(QStringLiteral("Mode$ AbilityCast | ValidSA$ %1 | Execute$ X").arg(sa).toLatin1().constData())
                .unsupported.contains("trigger-param:AbilityCast.ValidSA"))
            << sa;
    }
    EXPECT_EQ(specOf("Mode$ AbilityCast | ValidSA$ Activated | Execute$ X").unsupported, QStringList{});
}
