// t8-823: a random ChooseType from the targeted player's deck (`Type$ CreatureInTargetedDeck`, `ValidTgts$`). Made-up
// scripts in Forge's syntax; the support check reads the form, the server narrows the options to the target's deck.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList faceReasons(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Cat\nPT:2/2\n") + lines;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons;
}

const QString kJaguar = QStringLiteral(
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChooseCT\n"
    "SVar:TrigChooseCT:DB$ ChooseType | ValidTgts$ Opponent | IsCurse$ True | AtRandom$ True | Type$ "
    "CreatureInTargetedDeck\n"
    "A:AB$ Destroy | Cost$ G G T | ValidTgts$ Creature.ChosenType | NoRegen$ True\n");
} // namespace

TEST(ChooseTypeTargetedDeck, RandomTypeFromAnOpponentsDeckIsRead)
{
    const ChooseSpec spec = ChooseSpec::parse(ScriptAbility::parse(
        QStringLiteral("DB$ ChooseType | ValidTgts$ Opponent | IsCurse$ True | AtRandom$ True | Type$ "
                       "CreatureInTargetedDeck")));
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.random);
    EXPECT_TRUE(spec.deckOfTarget);
}

TEST(ChooseTypeTargetedDeck, TheWholeCardLeavesTheReasonList)
{
    EXPECT_EQ(faceReasons(kJaguar), QStringList()) << faceReasons(kJaguar).join(',').toStdString();
}

TEST(ChooseTypeTargetedDeck, APickByThePlayerStaysManual)
{
    const ChooseSpec spec = ChooseSpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ ChooseType | ValidTgts$ Opponent | Type$ CreatureInTargetedDeck")));
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("choose:type-CreatureInTargetedDeck")));
}

TEST(ChooseTypeTargetedDeck, ATargetOnAnotherTypeChoiceStaysManual)
{
    const ChooseSpec spec = ChooseSpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ ChooseType | ValidTgts$ Opponent | Type$ Creature")));
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("param:ChooseType.ValidTgts")));
}

TEST(ChooseTypeTargetedDeck, ACardTargetIsNotADeck)
{
    const ChooseSpec spec = ChooseSpec::parse(ScriptAbility::parse(
        QStringLiteral("DB$ ChooseType | ValidTgts$ Creature | AtRandom$ True | Type$ CreatureInTargetedDeck")));
    EXPECT_FALSE(spec.reasons.isEmpty());
}
