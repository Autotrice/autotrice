#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/trigger_spellcast.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

SpellFacts spell(const QStringList &types, const QStringList &colors, bool youControl = true, bool isSource = false)
{
    SpellFacts facts;
    facts.card.typesKnown = true;
    facts.card.types = types;
    facts.card.youControl = youControl;
    facts.card.isSource = isSource;
    facts.colorsKnown = true;
    facts.colors = colors;
    return facts;
}

} // namespace

TEST(TriggerSpellCast, WatcherParsesAndIsSupported)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | "
                                 "TriggerZones$ Battlefield | Execute$ TrigGrow | TriggerDescription$ Whenever...");
    EXPECT_EQ(s.event, TriggerSpec::Event::SpellCast);
    EXPECT_EQ(s.activator, TriggerSpec::PlayerFilter::You);
    EXPECT_EQ(s.execute, QStringLiteral("TrigGrow"));
    EXPECT_FALSE(s.optional);
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.supported());
    EXPECT_EQ(s.spellFilter.matches(spell({"Instant"}, {"Red"})), Match::Yes);
    EXPECT_EQ(s.spellFilter.matches(spell({"Sorcery"}, {})), Match::Yes);
    EXPECT_EQ(s.spellFilter.matches(spell({"Creature"}, {"Red"})), Match::No);
}

TEST(TriggerSpellCast, SelfTrigger)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigStorm");
    EXPECT_TRUE(s.selfOnly);
    EXPECT_EQ(s.activator, TriggerSpec::PlayerFilter::Any);
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_EQ(s.spellFilter.matches(spell({"Instant"}, {"Blue"}, true, true)), Match::Yes);
    EXPECT_EQ(s.spellFilter.matches(spell({"Instant"}, {"Blue"}, true, false)), Match::No);
}

TEST(TriggerSpellCast, ColourFilters)
{
    const TriggerSpec red = specOf("Mode$ SpellCast | ValidCard$ Card.Red+YouCtrl | Execute$ X");
    EXPECT_EQ(red.unsupported, QStringList{});
    EXPECT_EQ(red.spellFilter.matches(spell({"Creature"}, {"Red", "Green"})), Match::Yes);
    EXPECT_EQ(red.spellFilter.matches(spell({"Creature"}, {"Green"})), Match::No);
    EXPECT_EQ(red.spellFilter.matches(spell({"Creature"}, {"Red"}, false)), Match::No) << "YouCtrl still applies";

    SpellFacts unknown = spell({"Creature"}, {});
    unknown.colorsKnown = false;
    EXPECT_EQ(red.spellFilter.matches(unknown), Match::Unknown);

    const TriggerSpec colorless = specOf("Mode$ SpellCast | ValidCard$ Card.Colorless | Execute$ X");
    EXPECT_EQ(colorless.spellFilter.matches(spell({"Artifact"}, {})), Match::Yes);
    EXPECT_EQ(colorless.spellFilter.matches(spell({"Artifact"}, {"Blue"})), Match::No);

    const TriggerSpec multi = specOf("Mode$ SpellCast | ValidCard$ Card.MultiColor | Execute$ X");
    EXPECT_EQ(multi.spellFilter.matches(spell({"Creature"}, {"Red", "White"})), Match::Yes);
    EXPECT_EQ(multi.spellFilter.matches(spell({"Creature"}, {"Red"})), Match::No);

    const TriggerSpec nonBlack = specOf("Mode$ SpellCast | ValidCard$ Creature.nonBlack,Instant.Blue | Execute$ X");
    EXPECT_EQ(nonBlack.unsupported, QStringList{});
    EXPECT_EQ(nonBlack.spellFilter.matches(spell({"Creature"}, {"Black"})), Match::No);
    EXPECT_EQ(nonBlack.spellFilter.matches(spell({"Creature"}, {"Green"})), Match::Yes);
    EXPECT_EQ(nonBlack.spellFilter.matches(spell({"Instant"}, {"Blue"})), Match::Yes);
}

TEST(TriggerSpellCast, ActivatingPlayerAndOptional)
{
    const TriggerSpec opp = specOf("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Opponent | "
                                   "OptionalDecider$ You | Execute$ X");
    EXPECT_EQ(opp.activator, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_TRUE(opp.optional);
    EXPECT_EQ(opp.unsupported, QStringList{});
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player | Execute$ X").activator,
              TriggerSpec::PlayerFilter::Any);
    const TriggerSpec playerOpp =
        specOf("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player.Opponent | Execute$ X");
    EXPECT_EQ(playerOpp.activator, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_EQ(playerOpp.unsupported, QStringList{});
    // #1929 reads Player.Other as an opponent: no team formats are modelled, so every other player is an opponent.
    const TriggerSpec playerOther =
        specOf("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player.Other | Execute$ X");
    EXPECT_EQ(playerOther.activator, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_EQ(playerOther.unsupported, QStringList{});
    // #3870 reads Player.Chosen: the player the watcher chose.
    const TriggerSpec playerChosen =
        specOf("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player.Chosen | Execute$ X");
    EXPECT_EQ(playerChosen.activator, TriggerSpec::PlayerFilter::Chosen);
    EXPECT_EQ(playerChosen.unsupported, QStringList{});
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidCard$ Card | OptionalDecider$ Opponent | Execute$ X").unsupported,
              (QStringList{"trigger-param:SpellCast.OptionalDecider"}));
}

TEST(TriggerSpellCast, TurnFilters)
{
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidCard$ Card | Execute$ X").turn, TriggerSpec::TurnFilter::Any);
    const TriggerSpec mine = specOf("Mode$ SpellCast | ValidCard$ Card | PlayerTurn$ True | Execute$ X");
    EXPECT_EQ(mine.turn, TriggerSpec::TurnFilter::YourTurn);
    EXPECT_EQ(mine.unsupported, QStringList{});
    const TriggerSpec theirs = specOf("Mode$ SpellCast | ValidCard$ Card | OpponentTurn$ True | Execute$ X");
    EXPECT_EQ(theirs.turn, TriggerSpec::TurnFilter::OpponentTurn);
    EXPECT_EQ(theirs.unsupported, QStringList{});
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidCard$ Card | PlayerTurn$ False | Execute$ X").unsupported,
              (QStringList{"trigger-param:SpellCast.Turn"}));
}

TEST(TriggerSpellCast, OmittedValidCardMatchesAnySpell)
{
    const TriggerSpec s =
        specOf("Mode$ SpellCast | ValidActivatingPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.supported());
    EXPECT_FALSE(s.selfOnly);
    EXPECT_EQ(s.spellFilter.matches(spell({"Instant"}, {"Blue"}, false)), Match::Yes);
    EXPECT_EQ(s.spellFilter.matches(spell({"Creature"}, {"Green"}, true)), Match::Yes);
}

TEST(TriggerSpellCast, ActivatorThisTurnCastParsesAndMatches)
{
    const TriggerSpec eq2 = specOf("Mode$ SpellCast | ValidCard$ Card.YouCtrl | ValidActivatingPlayer$ You | "
                                   "ActivatorThisTurnCast$ EQ2 | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(eq2.unsupported, QStringList{});
    EXPECT_TRUE(eq2.hasCastCount);
    EXPECT_EQ(eq2.castCountCompare.op, ConditionCompare::EQ);
    EXPECT_EQ(eq2.castCountCompare.value, 2);

    const TriggerSpec gt1 = specOf("Mode$ SpellCast | ValidCard$ Instant | ValidActivatingPlayer$ Opponent | "
                                   "ActivatorThisTurnCast$ GT1 | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_EQ(gt1.unsupported, QStringList{});
    EXPECT_TRUE(gt1.hasCastCount);
    EXPECT_EQ(gt1.castCountCompare.op, ConditionCompare::GT);
    EXPECT_EQ(gt1.castCountCompare.value, 1);

    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::SpellCast);
    ASSERT_NE(rule, nullptr);

    const SpellFacts bear = spell({"Creature"}, {"Green"}, true);
    const SpellFacts bolt = spell({"Instant"}, {"Red"}, true);
    SpellFacts unscripted;
    unscripted.card.youControl = true;

    TriggerContext ctx;
    ctx.casterIsController = true;
    ctx.spell = bolt;
    ctx.castHistory = {bolt};
    EXPECT_FALSE(rule->matches(eq2, ctx));
    ctx.castHistory = {bear, bolt};
    EXPECT_TRUE(rule->matches(eq2, ctx));
    ctx.castHistory = {bear, bolt, bolt};
    EXPECT_FALSE(rule->matches(eq2, ctx));

    // Typed filter only counts matching spells, and stays manual if an earlier spell's types are unknown.
    const TriggerSpec firstInstant = specOf("Mode$ SpellCast | ValidCard$ Instant | ValidActivatingPlayer$ You | "
                                            "ActivatorThisTurnCast$ EQ1 | TriggerZones$ Battlefield | Execute$ X");
    ctx.castHistory = {bear, bolt};
    EXPECT_TRUE(rule->matches(firstInstant, ctx)) << "an earlier creature does not consume the first instant";
    ctx.castHistory = {unscripted, bolt};
    EXPECT_FALSE(rule->matches(firstInstant, ctx)) << "unknown earlier spell keeps typed count manual";
}

TEST(TriggerSpellCast, UnsupportedShapesNameTheirReason)
{
    EXPECT_TRUE(specOf("Mode$ SpellCast | ValidCard$ Card.wasCastFromExile | Execute$ X").unsupported.isEmpty());
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidCard$ Card.notARealProperty | Execute$ X").unsupported,
              (QStringList{"trigger-valid:Card.notARealProperty"}));
    // Exile watchers are automated by #1929 and hand watchers by #2721; an ante watcher stays manual.
    EXPECT_TRUE(specOf("Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Exile | Execute$ X").unsupported.isEmpty());
    EXPECT_TRUE(specOf("Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Hand | Execute$ X").unsupported.isEmpty());
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Ante | Execute$ X").unsupported,
              (QStringList{"trigger-zone:TriggerZones.Ante"}));
    EXPECT_TRUE(
        specOf("Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Graveyard | Execute$ X").unsupported.isEmpty());
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidCard$ Card | ActivatorThisTurnCast$ EQX | Execute$ X").unsupported,
              (QStringList{"trigger-param:SpellCast.ActivatorThisTurnCast"}));
    EXPECT_EQ(
        specOf("Mode$ SpellCast | ValidCard$ Card | TargetsValid$ Creature | ActivatorThisTurnCast$ EQ2 | Execute$ X")
            .unsupported,
        (QStringList{"trigger-param:SpellCast.TargetsValid"}));
}

TEST(TriggerSpellCast, ExecuteLookup)
{
    CardFace face;
    face.svars.insert(QStringLiteral("TrigDraw"), QStringLiteral("DB$ Draw | NumCards$ 1"));
    const ScriptAbility trigger = ScriptAbility::parse("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigDraw");
    const TriggerSpec found = parseSpellCastTrigger(face, trigger);
    EXPECT_EQ(found.unsupported, QStringList{});
    EXPECT_EQ(found.executeAbility.api, QStringLiteral("Draw"));
    EXPECT_EQ(found.executeAbility.param(QStringLiteral("NumCards")), QStringLiteral("1"));

    const TriggerSpec missing =
        parseSpellCastTrigger(face, ScriptAbility::parse("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ Nope"));
    EXPECT_EQ(missing.unsupported, (QStringList{"svar-missing:Nope"}));
    EXPECT_FALSE(missing.executeAbility.isValid());
}

TEST(TriggerSpellCast, MayPlaySourceParsesFromBothForms)
{
    for (const char *line :
         {"Mode$ SpellCast | ValidCard$ Card.CastSa Spell.MayPlaySource | Execute$ X | TriggerZones$ Battlefield",
          "Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.MayPlaySource | Execute$ X | TriggerZones$ Battlefield",
          "Mode$ SpellCast | ValidCard$ Creature | ValidSA$ Spell.MayPlaySource | ValidActivatingPlayer$ You | "
          "Execute$ X"}) {
        const TriggerSpec s = specOf(line);
        EXPECT_EQ(s.unsupported, QStringList{}) << line;
        EXPECT_TRUE(s.spellFilter.usesSource() || s.spellAbilityFilter.usesSource()) << line;
    }
}

TEST(TriggerSpellCast, MayPlaySourceJudgesTheWatchersOwnPermission)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card.CastSa Spell.MayPlaySource | Execute$ X");
    SpellFacts facts = spell({"Creature"}, {"Green"});
    EXPECT_EQ(s.spellFilter.matches(facts), Match::Unknown) << "unjudged: stays manual";
    facts.sourceKnown = true;
    EXPECT_EQ(s.spellFilter.matches(facts), Match::No);
    facts.throughSource = true;
    EXPECT_EQ(s.spellFilter.matches(facts), Match::Yes);

    const TriggerSpec viaSa =
        specOf("Mode$ SpellCast | ValidCard$ Creature | ValidSA$ Spell.MayPlaySource | Execute$ X");
    facts.card.types = {"Instant"};
    EXPECT_EQ(viaSa.spellFilter.matches(facts), Match::No) << "ValidCard$ still applies";
    facts.card.types = {"Creature"};
    EXPECT_EQ(viaSa.spellFilter.matches(facts), Match::Yes);
    EXPECT_EQ(viaSa.spellAbilityFilter.matches(facts), Match::Yes);
    facts.throughSource = false;
    EXPECT_EQ(viaSa.spellAbilityFilter.matches(facts), Match::No);
}

TEST(TriggerSpellCast, OtherCastSaFormsStayManual)
{
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidCard$ Card.CastSa Activated | Execute$ X").unsupported,
              (QStringList{"trigger-valid:Card.CastSa Activated"}));
}
