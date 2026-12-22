// t8-120 (Shared target keys: targettype): the shared TargetType$ reader (target_spec.h) and the two stack-object
// families that use it, ChangeTargets and CopySpellAbility. Scripts are made-up cards.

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

StackTargetFacts spellFacts(const QStringList &types = {}, int targets = 0)
{
    StackTargetFacts facts;
    facts.kind = QStringLiteral("Spell");
    facts.cardTypes = types;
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
                                QStringLiteral("Activated,Triggered,Instant,Sorcery")};
    for (const QString &shape : shapes) {
        const TargetTypeSpec spec = TargetTypeSpec::parse(shape);
        EXPECT_TRUE(spec.isSupported()) << shape.toStdString() << ": " << spec.unsupported.join(",").toStdString();
        EXPECT_FALSE(spec.terms.isEmpty()) << shape.toStdString();
    }
}

TEST(SharedTargetTypeTest, KeepsUnknownWordsRaw)
{
    const TargetTypeSpec unknown = TargetTypeSpec::parse(QStringLiteral("Everything"));
    EXPECT_FALSE(unknown.isSupported());
    EXPECT_EQ(unknown.unsupported, QStringList{QStringLiteral("Everything")});

    const TargetTypeSpec badFilter = TargetTypeSpec::parse(QStringLiteral("Spell+IsTargeting Bogus"));
    EXPECT_FALSE(badFilter.isSupported());
    EXPECT_EQ(badFilter.unsupported, QStringList{QStringLiteral("Spell+IsTargeting Bogus")});

    // A family that cannot enforce a form leaves it refused.
    TargetTypeSpec::Options noTargeting;
    noTargeting.isTargeting = false;
    EXPECT_FALSE(TargetTypeSpec::parse(QStringLiteral("Spell+IsTargeting You"), noTargeting).isSupported());
    EXPECT_TRUE(TargetTypeSpec::parse(QStringLiteral("Spell.singleTarget"), noTargeting).isSupported());
}

TEST(SharedTargetTypeTest, KindAndController)
{
    const TargetTypeSpec spell = TargetTypeSpec::parse(QStringLiteral("Spell"));
    EXPECT_TRUE(spell.allowsKind(QStringLiteral("Spell"), true));
    EXPECT_FALSE(spell.allowsKind(QStringLiteral("Activated"), true));

    const TargetTypeSpec any = TargetTypeSpec::parse(QStringLiteral("SpellAbility"));
    EXPECT_TRUE(any.allowsKind(QStringLiteral("Spell"), false));
    EXPECT_TRUE(any.allowsKind(QStringLiteral("Activated"), false));
    EXPECT_TRUE(any.allowsKind(QStringLiteral("Triggered"), false));

    const TargetTypeSpec opponents = TargetTypeSpec::parse(QStringLiteral("Spell.OppCtrl"));
    EXPECT_FALSE(opponents.allowsKind(QStringLiteral("Spell"), true));
    EXPECT_TRUE(opponents.allowsKind(QStringLiteral("Spell"), false));

    // No TargetType$ is the plain Spell default.
    EXPECT_TRUE(TargetTypeSpec().allowsKind(QStringLiteral("Spell"), true));
    EXPECT_FALSE(TargetTypeSpec().allowsKind(QStringLiteral("Triggered"), true));
}

TEST(SharedTargetTypeTest, MatchesCardWordsAndTargetCount)
{
    const TargetTypeSpec one = TargetTypeSpec::parse(QStringLiteral("Instant.singleTarget,Sorcery.singleTarget"));
    EXPECT_TRUE(targetTypeMatches(one, spellFacts({QStringLiteral("Instant")}, 1)));
    EXPECT_TRUE(targetTypeMatches(one, spellFacts({QStringLiteral("Sorcery")}, 1)));
    EXPECT_FALSE(targetTypeMatches(one, spellFacts({QStringLiteral("Creature")}, 1)));
    EXPECT_FALSE(targetTypeMatches(one, spellFacts({QStringLiteral("Instant")}, 2)));

    // A card word describes a spell: an ability made by an instant card is not an instant spell.
    StackTargetFacts ability;
    ability.kind = QStringLiteral("Activated");
    ability.cardTypes = {QStringLiteral("Instant")};
    ability.targetCount = 1;
    EXPECT_FALSE(targetTypeMatches(one, ability));

    // Each alternative is judged on its own: this spell with two targets still matches `Activated`.
    const TargetTypeSpec mixed = TargetTypeSpec::parse(QStringLiteral("Spell.singleTarget,Activated"));
    EXPECT_FALSE(targetTypeMatches(mixed, spellFacts({}, 2)));
    StackTargetFacts activated;
    activated.kind = QStringLiteral("Activated");
    activated.targetCount = 2;
    EXPECT_TRUE(targetTypeMatches(mixed, activated));
}

TEST(SharedTargetTypeTest, MatchesIsTargetingFilters)
{
    const TargetTypeSpec self = TargetTypeSpec::parse(QStringLiteral("Spell.numTargets EQ1+IsTargeting Self"));
    StackTargetFacts facts = spellFacts({}, 1);
    EXPECT_FALSE(targetTypeMatches(self, facts));
    facts.targetsSelf = true;
    EXPECT_TRUE(targetTypeMatches(self, facts));

    const TargetTypeSpec you = TargetTypeSpec::parse(QStringLiteral("Spell.singleTarget+IsTargeting You"));
    facts = spellFacts({}, 1);
    facts.targetsYou = true;
    EXPECT_TRUE(targetTypeMatches(you, facts));
    facts.targetCount = 2;
    EXPECT_FALSE(targetTypeMatches(you, facts));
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

    // The copy handler cannot judge +IsTargeting, so it stays manual.
    const CopySpec targeting =
        parseCopy("DB$ CopySpellAbility | TargetType$ Spell.singleTarget+IsTargeting You | ValidTgts$ Card");
    EXPECT_FALSE(targeting.isSupported());
    EXPECT_EQ(targeting.unsupported, QStringList{QStringLiteral("targettype:Spell.singleTarget+IsTargeting You")});

    const CopySpec unknown = parseCopy("DB$ CopySpellAbility | TargetType$ Everything | ValidTgts$ Card");
    EXPECT_FALSE(unknown.isSupported());
    EXPECT_EQ(unknown.unsupported, QStringList{QStringLiteral("targettype:Everything")});
}
