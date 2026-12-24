// t8-300 (part 1): trigger parameters, smaller keys (part 2): SpellCast/SpellAbilityCast ValidSA cost and target
// props, SpellCast/Taps ValidActivatingPlayer through the shared player filter, Taps Teamwork$ and Scry ToBottom$.
// Scripts are made-up cards in Forge syntax; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spellcast.h>
#include <libcockatrice/rules/triggers/event_params.h>
#include <memory>

using namespace rules;

namespace
{

TriggerSpec parseTrigger(const char *line)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

QStringList reasonsFor(const QString &line, const QStringList &svars)
{
    CardFace face;
    face.name = QStringLiteral("Test");
    face.manaCost = QStringLiteral("1");
    face.types = {QStringLiteral("Creature")};
    const ScriptAbility trigger = ScriptAbility::parse(line);
    face.triggers.append(trigger);
    for (const QString &svar : svars) {
        const qsizetype colon = svar.indexOf(QLatin1Char(':'));
        face.svars.insert(svar.left(colon), svar.mid(colon + 1));
    }
    return checkTriggerLine(face, trigger);
}

SpellFacts spellOf(QStringList types)
{
    SpellFacts spell;
    spell.card.typesKnown = true;
    spell.card.types = types;
    spell.paidKnown = true;
    return spell;
}

const TriggerEventRule *ruleFor(TriggerSpec::Event event)
{
    return TriggerModeRegistry::instance().ruleFor(event);
}

} // namespace

// Agent Maria Hill: `Mode$ Taps | Teamwork$ True` stays manual (the server never offers a teamwork cost, so it could
// never fire); `Teamwork$ False` is always true today and is supported.
TEST(T8300TriggerParameters, TapsReadsTeamwork)
{
    const TriggerSpec spec = parseTrigger("Mode$ Taps | ValidCard$ Card.Self | Teamwork$ True | Execute$ X");
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger-param:Taps.Teamwork")));
    EXPECT_EQ(spec.tapTeamwork, 1);

    const TriggerSpec notTeamwork = parseTrigger("Mode$ Taps | ValidCard$ Card.Self | Teamwork$ False | Execute$ X");
    EXPECT_TRUE(notTeamwork.supported()) << joined(notTeamwork.unsupported).toStdString();
    EXPECT_EQ(notTeamwork.tapTeamwork, -1);

    const TriggerSpec bad = parseTrigger("Mode$ Taps | ValidCard$ Card.Self | Teamwork$ Maybe | Execute$ X");
    EXPECT_TRUE(bad.unsupported.contains(QStringLiteral("trigger-param:Taps.Teamwork")));

    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::Taps);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {QStringLiteral("Creature")};
    context.facts.isSource = true;
    EXPECT_FALSE(rule->matches(spec, context));
    context.tappedForTeamwork = true;
    EXPECT_TRUE(rule->matches(spec, context));
    EXPECT_FALSE(rule->matches(notTeamwork, context));
    context.tappedForTeamwork = false;
    EXPECT_TRUE(rule->matches(notTeamwork, context));
}

// Tezzeret, Betrayer of Flesh: `ValidActivatingPlayer$ You` on Taps is the same actor as ValidPlayer$ (the tapper),
// read through the shared player filter.
TEST(T8300TriggerParameters, TapsReadsValidActivatingPlayerAsTheTapper)
{
    const TriggerSpec spec =
        parseTrigger("Mode$ Taps | ValidActivatingPlayer$ You | ValidCard$ Artifact.YouCtrl | TriggerZones$ Command | "
                     "Execute$ X");
    EXPECT_TRUE(spec.supported()) << joined(spec.unsupported).toStdString();
    EXPECT_EQ(spec.player, TriggerSpec::PlayerFilter::You);

    const TriggerSpec active =
        parseTrigger("Mode$ Taps | ValidActivatingPlayer$ Player.Active | ValidCard$ Artifact | Execute$ X");
    EXPECT_TRUE(active.supported()) << joined(active.unsupported).toStdString();
    EXPECT_EQ(active.playerActive, 1);

    const TriggerSpec bad = parseTrigger("Mode$ Taps | ValidActivatingPlayer$ Nobody | Execute$ X");
    EXPECT_TRUE(bad.unsupported.contains(QStringLiteral("trigger-param:Taps.ValidActivatingPlayer")));

    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::Taps);
    ASSERT_NE(rule, nullptr);
    TriggerEventRule unused{};
    (void)unused;
    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {QStringLiteral("Artifact")};
    context.facts.youControl = true;
    context.sourceKnown = true;
    context.sourceIsController = true;
    EXPECT_TRUE(rule->matches(spec, context));
    context.sourceIsController = false;
    EXPECT_FALSE(rule->matches(spec, context));
}

// Sewer Nemesis: `ValidActivatingPlayer$ Player.Chosen` and Arboria's `Player.Active+!IsRemembered` go through
// eventparams::playerFilter, the one player reader every mode uses.
TEST(T8300TriggerParameters, SpellCastValidActivatingPlayerUsesTheSharedPlayerFilter)
{
    int active = 9;
    bool notRemembered = false;
    TriggerSpec::PlayerFilter filter = TriggerSpec::PlayerFilter::Any;
    EXPECT_TRUE(eventparams::playerFilter(QStringLiteral("Player.Active+!IsRemembered"), filter, &active, nullptr,
                                          eventparams::PlayerWords::Event, &notRemembered));
    EXPECT_EQ(filter, TriggerSpec::PlayerFilter::Any);
    EXPECT_EQ(active, 1);
    EXPECT_TRUE(notRemembered);

    const TriggerSpec chosen =
        parseTrigger("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player.Chosen | Execute$ X");
    EXPECT_TRUE(chosen.supported()) << joined(chosen.unsupported).toStdString();
    EXPECT_EQ(chosen.activator, TriggerSpec::PlayerFilter::Chosen);

    const TriggerSpec arboria = parseTrigger(
        "Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player.Active+!IsRemembered | Execute$ X");
    EXPECT_TRUE(arboria.supported()) << joined(arboria.unsupported).toStdString();
    EXPECT_TRUE(arboria.activatorActive);
    EXPECT_TRUE(arboria.activatorNotRemembered);

    // The words the hand-rolled reader took before still mean the same thing.
    const struct
    {
        const char *word;
        TriggerSpec::PlayerFilter filter;
        bool active, enchantedBy;
    } words[] = {{"Player", TriggerSpec::PlayerFilter::Any, false, false},
                 {"You", TriggerSpec::PlayerFilter::You, false, false},
                 {"Opponent", TriggerSpec::PlayerFilter::Opponent, false, false},
                 {"Player.Opponent", TriggerSpec::PlayerFilter::Opponent, false, false},
                 {"Player.Other", TriggerSpec::PlayerFilter::Opponent, false, false},
                 {"Player.Active", TriggerSpec::PlayerFilter::Any, true, false},
                 {"Player.EnchantedBy", TriggerSpec::PlayerFilter::EnchantedPlayer, false, true}};
    for (const auto &w : words) {
        const QByteArray line = QByteArray("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ ") + w.word +
                                " | Execute$ X";
        const TriggerSpec s = parseTrigger(line.constData());
        EXPECT_TRUE(s.supported()) << w.word;
        EXPECT_EQ(s.activator, w.filter) << w.word;
        EXPECT_EQ(s.activatorActive, w.active) << w.word;
        EXPECT_EQ(s.activatorEnchantedBy, w.enchantedBy) << w.word;
    }

    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::SpellCast);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.spell.card.typesKnown = true;
    context.spell.card.types = {QStringLiteral("Instant")};
    context.turnPlayerKnown = true;
    context.casterIsTurnPlayer = true;
    context.casterIsChosenPlayer = false;
    EXPECT_FALSE(rule->matches(chosen, context));
    context.casterIsChosenPlayer = true;
    EXPECT_TRUE(rule->matches(chosen, context));

    context.casterIsRemembered = false;
    EXPECT_TRUE(rule->matches(arboria, context));
    context.casterIsRemembered = true;
    EXPECT_FALSE(rule->matches(arboria, context));
}

// Ancient Cellarspawn / Tokka & Rahzar / Liberator: `Spell.ManaSpent LTX/GTX` compares against the watcher's SVar.
TEST(T8300TriggerParameters, SpellCastValidSaReadsManaSpentAgainstAnSVar)
{
    for (const char *sa : {"Spell.ManaSpent LTX", "Spell.ManaSpent GTX"}) {
        const TriggerSpec spec =
            parseTrigger(QStringLiteral("Mode$ SpellCast | ValidCard$ Card | ValidSA$ %1 | Execute$ X")
                             .arg(QString::fromLatin1(sa))
                             .toUtf8()
                             .constData());
        EXPECT_TRUE(spec.supported()) << sa << " " << joined(spec.unsupported).toStdString();
        EXPECT_TRUE(spec.hasSpellAbilityFilter) << sa;
        EXPECT_TRUE(spec.spellAbilityFilter.usesX()) << sa;
        EXPECT_EQ(spec.spellAbilityFilter.xVar(), QStringLiteral("X")) << sa;
        EXPECT_TRUE(spec.needsCostFacts) << sa;
    }

    CardFace face;
    face.name = QStringLiteral("Cellarspawn Test");
    const ScriptAbility line = ScriptAbility::parse(
        QStringLiteral("Mode$ SpellCast | ValidCard$ Card | ValidSAonCard$ Spell.ManaSpent LTX | Execute$ TrigGain"));
    face.triggers.append(line);
    face.svars.insert(QStringLiteral("X"), QStringLiteral("Count$CardManaCost"));
    face.svars.insert(QStringLiteral("TrigGain"), QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 1"));
    EXPECT_TRUE(checkTriggerLine(face, line).isEmpty()) << joined(checkTriggerLine(face, line)).toStdString();

    CardFace missing = face;
    missing.svars.remove(QStringLiteral("X"));
    EXPECT_TRUE(checkTriggerLine(missing, line).contains(QStringLiteral("trigger-param:SpellCast.ValidSA")));

    const TriggerSpec spec =
        parseTrigger("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.ManaSpent LTX | Execute$ X");
    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::SpellCast);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.spellPaidEvent = true;
    context.spell = spellOf({QStringLiteral("Instant")});
    context.spell.manaSpent = 2;
    context.spell.card.xValue = 3; // the spell's mana value, bound from SVar X
    EXPECT_TRUE(rule->matches(spec, context));
    context.spell.manaSpent = 3;
    EXPECT_FALSE(rule->matches(spec, context));
    context.spell.manaSpent = 2;
    context.spell.card.xValue.reset();
    EXPECT_FALSE(rule->matches(spec, context)) << "an unknown X never matches";
}

// Danitha, Sword of Hope: `Spell.IsTargeting Valid Creature.YouCtrl` is judged on the target event; a spell that
// also matches the plain alternative (an Equipment) is offered once, at the cast.
TEST(T8300TriggerParameters, SpellCastValidSaIsTargetingIsJudgedOnTheTargetEvent)
{
    const TriggerSpec spec =
        parseTrigger("Mode$ SpellCast | ValidSA$ Spell.Equipment,Spell.IsTargeting Valid Creature.YouCtrl | "
                     "ValidActivatingPlayer$ You | Execute$ X | ActivationLimit$ 1");
    EXPECT_TRUE(spec.supported()) << joined(spec.unsupported).toStdString();
    EXPECT_TRUE(spec.hasSpellAbilityFilter);
    EXPECT_TRUE(spec.spellAbilityFilter.usesTargeting());
    EXPECT_EQ(spec.activationLimit, 1);

    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::SpellCast);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.casterIsController = true;
    context.turnPlayerKnown = true;
    context.casterIsTurnPlayer = true;
    context.spell = spellOf({QStringLiteral("Instant")});
    // A non-Equipment spell targeting a creature you control: cast event has no match, target event does.
    EXPECT_FALSE(rule->matches(spec, context));
    context.spellTargetEvent = true;
    CardFacts creature;
    creature.typesKnown = true;
    creature.types = {QStringLiteral("Creature")};
    creature.youControl = true;
    context.spell.card.stackTargetsKnown = true;
    context.spell.card.stackCasterId = 1;
    context.spell.card.targetCardFacts.append(std::make_shared<CardFacts>(creature));
    EXPECT_TRUE(rule->matches(spec, context));
    // A prior matching target means it was already offered for this spell.
    SpellTargetFacts prior;
    prior.card = creature;
    context.priorTargets.append(prior);
    EXPECT_FALSE(rule->matches(spec, context));

    // An Equipment spell triggers at the cast; the later target event must not offer it a second time.
    TriggerContext equipment;
    equipment.casterIsController = true;
    equipment.turnPlayerKnown = true;
    equipment.casterIsTurnPlayer = true;
    equipment.spell = spellOf({QStringLiteral("Artifact"), QStringLiteral("Equipment")});
    EXPECT_TRUE(rule->matches(spec, equipment));
    equipment.spellTargetEvent = true;
    equipment.spell.card.stackTargetsKnown = true;
    equipment.spell.card.stackCasterId = 1;
    equipment.spell.card.targetCardFacts.append(std::make_shared<CardFacts>(creature));
    EXPECT_FALSE(rule->matches(spec, equipment));
}

// Vazi, Keen Negotiator: `SpellAbility.ManaFromTreasure` names both the spell half (paid event) and the ability half
// (the ability token's mana provenance).
TEST(T8300TriggerParameters, SpellAbilityCastReadsManaFromTreasureOnSpellsAndAbilities)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ SpellAbilityCast | ValidCard$ Card | ValidActivatingPlayer$ Opponent | TriggerZones$ Battlefield | "
        "ValidSA$ SpellAbility.ManaFromTreasure | Execute$ X");
    EXPECT_TRUE(spec.supported()) << joined(spec.unsupported).toStdString();
    EXPECT_TRUE(spec.needsCostFacts);
    EXPECT_EQ(spec.activationManaFrom, QStringList{QStringLiteral("ManaFromTreasure")});
    EXPECT_TRUE(spec.hasSpellAbilityFilter);

    const TriggerEventRule *castRule = ruleFor(TriggerSpec::Event::SpellCast);
    ASSERT_NE(castRule, nullptr);
    TriggerContext cast;
    cast.casterIsController = false;
    cast.turnPlayerKnown = true;
    cast.casterIsTurnPlayer = false;
    cast.spellPaidEvent = true;
    cast.spell = spellOf({QStringLiteral("Instant")});
    cast.spell.spentFrom.known = true;
    cast.spell.spentFrom.low[0] = cast.spell.spentFrom.high[0] = 1; // Treasure
    EXPECT_TRUE(castRule->matches(spec, cast));
    cast.spell.spentFrom.low[0] = cast.spell.spentFrom.high[0] = 0;
    EXPECT_FALSE(castRule->matches(spec, cast));

    const TriggerEventRule *abilityRule = ruleFor(TriggerSpec::Event::AbilityActivated);
    ASSERT_NE(abilityRule, nullptr);
    TriggerContext ability;
    ability.facts.typesKnown = true;
    ability.facts.types = {QStringLiteral("Artifact")};
    ability.facts.youControl = false; // an opponent activated it
    ability.activationPaidKnown = false;
    EXPECT_FALSE(abilityRule->matches(spec, ability));
    ability.activationPaidKnown = true;
    ability.activationSpentFrom.known = true;
    EXPECT_FALSE(abilityRule->matches(spec, ability)) << "no Treasure recorded";
    ability.activationSpentFrom.low[0] = ability.activationSpentFrom.high[0] = 1;
    EXPECT_TRUE(abilityRule->matches(spec, ability));
}

// The Temporal Anchor: `ToBottom$ True` on Scry matches only when cards went to the bottom, and the count is
// readable as `TriggerCount$ScryBottom` in the Execute$ chain.
TEST(T8300TriggerParameters, ScryReadsToBottomAndItsCount)
{
    const TriggerSpec spec =
        parseTrigger("Mode$ Scry | ValidPlayer$ You | ToBottom$ True | TriggerZones$ Battlefield | Execute$ TrigGain");
    EXPECT_TRUE(spec.supported()) << joined(spec.unsupported).toStdString();
    EXPECT_EQ(spec.lookToBottom, 1);

    const TriggerSpec bad = parseTrigger("Mode$ Scry | ToBottom$ Maybe | Execute$ X");
    EXPECT_TRUE(bad.unsupported.contains(QStringLiteral("trigger-param:Scry.ToBottom")));

    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::Scry);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.subjectIsController = true;
    context.scryBottomKnown = true;
    context.scryBottom = 0;
    EXPECT_FALSE(rule->matches(spec, context));
    context.scryBottom = 2;
    EXPECT_TRUE(rule->matches(spec, context));
    context.scryBottomKnown = false;
    EXPECT_FALSE(rule->matches(spec, context));

    const CountExpr count = CountExpr::parseAmount(QStringLiteral("TriggerCount$ScryBottom"), {});
    ASSERT_TRUE(count.isSupported());
    EXPECT_TRUE(count.usesTriggerScryBottom());
    BoardView board;
    board.triggerScryBottom = 2;
    EXPECT_EQ(count.evaluate(board), std::optional<int>(2));
    board.triggerScryBottom.reset();
    EXPECT_EQ(count.evaluate(board), std::nullopt);

    const TriggerScope scope = triggerScopeFor(TriggerSpec::Event::Scry);
    EXPECT_TRUE(scope.hasScryBottom);
    EXPECT_TRUE(triggerValuesReadable(count, scope));
    const TriggerScope other = triggerScopeFor(TriggerSpec::Event::Drawn);
    EXPECT_FALSE(triggerValuesReadable(count, other));
}
