// t8-120 (Shared target keys: targettype): the shared TargetType$ reader (target_spec.h) and the stack-object
// families that use it, Counter, ChangeTargets and CopySpellAbility. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/change_targets.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using namespace rules;

namespace
{

ChangeTargetsSpec parseChangeTargets(const char *line)
{
    ChangeTargetsSpec spec;
    EXPECT_TRUE(ChangeTargetsSpec::parse(ScriptAbility::parse(QString::fromLatin1(line)), spec));
    return spec;
}

CopySpec parseCopy(const char *line)
{
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(ScriptAbility::parse(QString::fromLatin1(line)), {}, spec));
    return spec;
}

/// What ChangeTargets lets the shared reader accept: the whole TargetType$ shape.
StackTargetKinds::Options fullOptions()
{
    StackTargetKinds::Options options;
    options.spellAbilityBase = true;
    options.singleTarget = true;
    options.isTargeting = true;
    return options;
}

StackTargetFacts spellFacts(const QStringList &types = {}, int targets = 0)
{
    StackTargetFacts facts;
    facts.kind = QStringLiteral("Spell");
    facts.card.typesKnown = true;
    facts.card.types = types;
    facts.targetCount = targets;
    return facts;
}

} // namespace

TEST(SharedTargetTypeTest, ReadsEveryListedShape)
{
    const QStringList shapes = {QStringLiteral("Instant.singleTarget"),
                                QStringLiteral("Sorcery.singleTarget"),
                                QStringLiteral("Spell.numTargets EQ1+IsTargeting Self"),
                                QStringLiteral("Spell.singleTarget+IsTargeting You"),
                                QStringLiteral("SpellAbility.numTargets EQ1"),
                                QStringLiteral("SpellAbility.numTargets EQ1+IsTargeting Self"),
                                QStringLiteral("Activated,Triggered,Instant,Sorcery"),
                                // The Counter reader's card words go through the same selector.
                                QStringLiteral("Spell.nonCreature")};
    for (const QString &shape : shapes) {
        const StackTargetKinds spec = StackTargetKinds::parse(shape, fullOptions());
        EXPECT_TRUE(spec.isSupported()) << shape.toStdString() << ": " << spec.unsupported.join(",").toStdString();
        EXPECT_FALSE(spec.terms.isEmpty()) << shape.toStdString();
    }
}

TEST(SharedTargetTypeTest, KeepsUnknownWordsRaw)
{
    const StackTargetKinds unknown = StackTargetKinds::parse(QStringLiteral("Everything"));
    EXPECT_FALSE(unknown.isSupported());
    EXPECT_EQ(unknown.unsupported, QStringList{QStringLiteral("Everything")});

    const StackTargetKinds badFilter =
        StackTargetKinds::parse(QStringLiteral("Spell+IsTargeting Bogus"), fullOptions());
    EXPECT_FALSE(badFilter.isSupported());
    EXPECT_EQ(badFilter.unsupported, QStringList{QStringLiteral("Spell+IsTargeting Bogus")});

    // A family that cannot enforce a form leaves it refused.
    EXPECT_FALSE(StackTargetKinds::parse(QStringLiteral("Spell+IsTargeting You")).isSupported());
    EXPECT_FALSE(StackTargetKinds::parse(QStringLiteral("Spell.singleTarget")).isSupported());
    StackTargetKinds::Options single;
    single.singleTarget = true;
    EXPECT_TRUE(StackTargetKinds::parse(QStringLiteral("Spell.singleTarget"), single).isSupported());
}

TEST(SharedTargetTypeTest, KindAndController)
{
    const StackTargetKinds spell = StackTargetKinds::parse(QStringLiteral("Spell"));
    EXPECT_TRUE(spell.allowsKind(QStringLiteral("Spell"), true));
    EXPECT_FALSE(spell.allowsKind(QStringLiteral("Activated"), true));

    StackTargetKinds::Options anyKind;
    anyKind.spellAbilityBase = true;
    const StackTargetKinds any = StackTargetKinds::parse(QStringLiteral("SpellAbility"), anyKind);
    EXPECT_TRUE(any.allowsKind(QStringLiteral("Spell"), false));
    EXPECT_TRUE(any.allowsKind(QStringLiteral("Activated"), false));
    EXPECT_TRUE(any.allowsKind(QStringLiteral("Triggered"), false));

    const StackTargetKinds opponents = StackTargetKinds::parse(QStringLiteral("Spell.OppCtrl"));
    EXPECT_FALSE(opponents.allowsKind(QStringLiteral("Spell"), true));
    EXPECT_TRUE(opponents.allowsKind(QStringLiteral("Spell"), false));

    // No TargetType$ is the plain Spell default.
    EXPECT_TRUE(StackTargetKinds().allowsKind(QStringLiteral("Spell"), true));
    EXPECT_FALSE(StackTargetKinds().allowsKind(QStringLiteral("Triggered"), true));
}

TEST(SharedTargetTypeTest, MatchesCardWordsAndTargetCount)
{
    const StackTargetKinds one = StackTargetKinds::parse(
        QStringLiteral("Instant.singleTarget,Sorcery.singleTarget"), fullOptions());
    EXPECT_TRUE(targetTypeMatches(one, spellFacts({QStringLiteral("Instant")}, 1)));
    EXPECT_TRUE(targetTypeMatches(one, spellFacts({QStringLiteral("Sorcery")}, 1)));
    EXPECT_FALSE(targetTypeMatches(one, spellFacts({QStringLiteral("Creature")}, 1)));
    EXPECT_FALSE(targetTypeMatches(one, spellFacts({QStringLiteral("Instant")}, 2)));

    // A card word describes a spell: an ability made by an instant card is not an instant spell.
    StackTargetFacts ability;
    ability.kind = QStringLiteral("Activated");
    ability.card.typesKnown = true;
    ability.card.types = {QStringLiteral("Instant")};
    ability.targetCount = 1;
    EXPECT_FALSE(targetTypeMatches(one, ability));

    // Each alternative is judged on its own: this spell with two targets still matches `Activated`.
    const StackTargetKinds mixed =
        StackTargetKinds::parse(QStringLiteral("Spell.singleTarget,Activated"), fullOptions());
    EXPECT_FALSE(targetTypeMatches(mixed, spellFacts({}, 2)));
    StackTargetFacts activated;
    activated.kind = QStringLiteral("Activated");
    activated.targetCount = 2;
    EXPECT_TRUE(targetTypeMatches(mixed, activated));
}

TEST(SharedTargetTypeTest, MatchesIsTargetingFilters)
{
    const StackTargetKinds self =
        StackTargetKinds::parse(QStringLiteral("Spell.numTargets EQ1+IsTargeting Self"), fullOptions());
    StackTargetFacts facts = spellFacts({}, 1);
    EXPECT_FALSE(targetTypeMatches(self, facts));
    facts.targetsSelf = true;
    EXPECT_TRUE(targetTypeMatches(self, facts));

    const StackTargetKinds you =
        StackTargetKinds::parse(QStringLiteral("Spell.singleTarget+IsTargeting You"), fullOptions());
    facts = spellFacts({}, 1);
    facts.targetsYou = true;
    EXPECT_TRUE(targetTypeMatches(you, facts));
    facts.targetCount = 2;
    EXPECT_FALSE(targetTypeMatches(you, facts));
}

// One reader: the Counter family's card words and the ChangeTargets/Copy ones answer the same way.
TEST(SharedTargetTypeTest, CounterAndChangeTargetsShareTheReader)
{
    const StackTargetKinds nonCreature = CounterKinds::parse(QStringLiteral("Spell.nonCreature"));
    EXPECT_TRUE(nonCreature.isSupported());
    StackTargetFacts facts = spellFacts({QStringLiteral("Instant")});
    EXPECT_TRUE(targetTypeMatches(nonCreature, facts));
    facts.card.types = {QStringLiteral("Creature")};
    EXPECT_FALSE(targetTypeMatches(nonCreature, facts));

    const StackTargetKinds instant = StackTargetKinds::parse(QStringLiteral("Instant"), fullOptions());
    EXPECT_TRUE(instant.isSupported());
    EXPECT_TRUE(targetTypeMatches(instant, spellFacts({QStringLiteral("Instant")})));
}

TEST(SharedTargetTypeTest, ChangeTargetsReadsTheCardShapes)
{
    EXPECT_TRUE(parseChangeTargets("AB$ ChangeTargets | Cost$ X T | TargetType$ Spell.singleTarget+IsTargeting You | "
                                   "ValidTgts$ Card | TargetRestriction$ Player")
                    .isSupported());
    EXPECT_TRUE(parseChangeTargets("AB$ ChangeTargets | Cost$ U | "
                                   "TargetType$ SpellAbility.numTargets EQ1+IsTargeting Self | ValidTgts$ Card,Emblem")
                    .isSupported());
    EXPECT_TRUE(parseChangeTargets("AB$ ChangeTargets | Cost$ R | "
                                   "TargetType$ Spell.numTargets EQ1+IsTargeting Self | ValidTgts$ Card")
                    .isSupported());
    EXPECT_TRUE(parseChangeTargets("DB$ ChangeTargets | TargetType$ Instant.singleTarget,Sorcery.singleTarget | "
                                   "ValidTgts$ Card | DefinedMagnet$ Self | ChangeSingleTarget$ True")
                    .isSupported());
    // Card words the shared selector reads are read here too.
    EXPECT_TRUE(
        parseChangeTargets("DB$ ChangeTargets | TargetType$ Spell.nonCreature | Defined$ TriggeredSpellAbility")
            .isSupported());

    const ChangeTargetsSpec refused =
        parseChangeTargets("DB$ ChangeTargets | TargetType$ Spell.Frobnicated | Defined$ Targeted");
    EXPECT_FALSE(refused.isSupported());
    EXPECT_EQ(refused.unsupported, QStringList{QStringLiteral("targettype:Spell.Frobnicated")});
}

TEST(SharedTargetTypeTest, CopySpellAbilityReadsTheCardShapes)
{
    EXPECT_TRUE(parseCopy("DB$ CopySpellAbility | TargetType$ Activated,Triggered,Instant,Sorcery | "
                          "ValidTgts$ Card,Emblem | MayChooseTarget$ True")
                    .isSupported());
    EXPECT_TRUE(
        parseCopy("DB$ CopySpellAbility | TargetType$ SpellAbility.numTargets EQ1 | ValidTgts$ Card").isSupported());
    EXPECT_TRUE(parseCopy("SP$ CopySpellAbility | TargetType$ Spell.numTargets EQ1 | ValidTgts$ Instant,Sorcery")
                    .isSupported());
    EXPECT_TRUE(parseCopy("DB$ CopySpellAbility | TargetType$ Spell.nonCreature | ValidTgts$ Card").isSupported());

    // The copy handler cannot judge +IsTargeting, so it stays manual.
    const CopySpec targeting =
        parseCopy("DB$ CopySpellAbility | TargetType$ Spell.singleTarget+IsTargeting You | ValidTgts$ Card");
    EXPECT_FALSE(targeting.isSupported());
    EXPECT_EQ(targeting.unsupported, QStringList{QStringLiteral("targettype:Spell.singleTarget+IsTargeting You")});

    const CopySpec unknown = parseCopy("DB$ CopySpellAbility | TargetType$ Everything | ValidTgts$ Card");
    EXPECT_FALSE(unknown.isSupported());
    EXPECT_EQ(unknown.unsupported, QStringList{QStringLiteral("targettype:Everything")});
}
