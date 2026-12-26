// Magus Lucea Kane: AB$ Mana SubAbility copy rider: an Effect whose one-off SpellAbilityCast trigger copies the next
// spell or ability with {X}. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
const char *kRider =
    "SVar:DBEffect:DB$ Effect | Triggers$ CopyCast\n"
    "SVar:CopyCast:Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated,Spell | OneOff$ True | "
    "Execute$ CopyIt | HasXManaCost$ True | TriggerDescription$ When you next cast a spell with {X}.\n"
    "SVar:CopyIt:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True | AILogic$ Always\n";

CardFace faceWith(const QString &trigger)
{
    return CardScript::parse(QStringLiteral("Name:Test\nTypes:Creature Elf\nPT:1/1\n"
                                            "A:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2 | SubAbility$ DBEffect\n") +
                             trigger)
        .faces[0];
}

QString rider(const QString &cast)
{
    return QStringLiteral("SVar:DBEffect:DB$ Effect | Triggers$ CopyCast\nSVar:CopyCast:") + cast +
           QStringLiteral("\nSVar:CopyIt:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ "
                          "True\n");
}

// As an effect's trigger line (the OneOff$ is taken off before the mode judges it).
const char *kGood = "Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated,Spell | "
                    "Execute$ CopyIt | HasXManaCost$ True";

TriggerSpec specOf(const QString &line)
{
    return TriggerSpec::parse(ScriptAbility::parse(line));
}
} // namespace

TEST(ManaEffectRiderSpecTest, RealCardShapeIsAutomated)
{
    const CardFace face = faceWith(QString::fromLatin1(kRider));
    const QStringList reasons = manaAbilityReasons(face, 0);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
    const QList<ManaAbility> mana = manaAbilities(face);
    ASSERT_EQ(mana.size(), 1);
    EXPECT_EQ(mana[0].riderSvar, QStringLiteral("DBEffect"));
}

TEST(ManaEffectRiderSpecTest, ModeReadsAsCastAndActivation)
{
    const TriggerSpec s = specOf(QString::fromLatin1(kGood));
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_EQ(s.event, TriggerSpec::Event::SpellCast);
    EXPECT_TRUE(s.matches(TriggerSpec::Event::SpellCast));
    EXPECT_TRUE(s.matches(TriggerSpec::Event::AbilityActivated));
    EXPECT_TRUE(s.requiresXCost);
    EXPECT_EQ(s.activator, TriggerSpec::PlayerFilter::You);
}

TEST(ManaEffectRiderSpecTest, PlainSpellCastDoesNotMatchActivations)
{
    const TriggerSpec s = specOf(QStringLiteral("Mode$ SpellCast | ValidCard$ Card | Execute$ X"));
    EXPECT_FALSE(s.matches(TriggerSpec::Event::AbilityActivated));
}

TEST(ManaEffectRiderSpecTest, OtherShapesStayManualWithGap)
{
    const auto reasons = [](const char *line) { return specOf(QString::fromLatin1(line)).unsupported; };
    // Spells only: the activation half is missing, so it listens for spells only (the SpellCast side).
    EXPECT_TRUE(reasons("Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Spell | "
                        "Execute$ C | HasXManaCost$ True")
                    .isEmpty());
    // Without HasXManaCost the trigger listens for any matching spell or ability; the chain judges the copy.
    EXPECT_TRUE(reasons("Mode$ SpellAbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated,Spell | "
                        "Execute$ C")
                    .isEmpty());
    EXPECT_FALSE(reasons("Mode$ SpellAbilityCast | ValidActivatingPlayer$ Player.!Active | ValidSA$ Activated,Spell | "
                         "HasXManaCost$ True | Execute$ C")
                     .isEmpty());
    EXPECT_TRUE(
        reasons("Mode$ SpellAbilityCast | ValidSA$ Activated,Spell | HasXManaCost$ True | Bogus$ 1 | Execute$ C")
            .contains(QStringLiteral("trigger-param:SpellAbilityCast.Bogus")));
}

TEST(ManaEffectRiderSpecTest, CasterWordsAnActivationCannotJudgeNeedASpellsOnlyTrigger)
{
    const auto parse = [](const char *who, const char *validSa) {
        return specOf(QStringLiteral("Mode$ SpellAbilityCast | ValidActivatingPlayer$ %1 | ValidSA$ %2 | Execute$ C")
                          .arg(QString::fromLatin1(who), QString::fromLatin1(validSa)));
    };
    const QString reason = QStringLiteral("trigger-param:SpellAbilityCast.ValidActivatingPlayer");
    for (const char *who :
         {"Player.!Active", "Player.Active", "Opponent.Active", "Player.EnchantedBy", "Player.Active+!IsRemembered"}) {
        EXPECT_TRUE(parse(who, "Spell").unsupported.isEmpty()) << who;
        for (const char *validSa : {"Activated,Spell", "SpellAbility", "Activated"}) {
            EXPECT_TRUE(parse(who, validSa).unsupported.contains(reason)) << who << ' ' << validSa;
        }
    }
    for (const char *who : {"You", "Opponent", "Player"}) {
        EXPECT_TRUE(parse(who, "Activated,Spell").unsupported.isEmpty()) << who;
    }
}

TEST(ManaEffectRiderSpecTest, MissingExecuteStaysManual)
{
    const CardFace noExec = faceWith(
        rider(QString::fromLatin1(kGood)).replace(QLatin1String("Execute$ CopyIt"), QLatin1String("Execute$ Missing")));
    EXPECT_FALSE(manaAbilityReasons(noExec, 0).isEmpty());
}
