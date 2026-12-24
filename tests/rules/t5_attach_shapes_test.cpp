// Attach shapes: the Attach IsCurse hint, the Unattach Defined$ forms, and the GainControl targetAndDefined shape.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/control_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)));
}

ControlSpec control(const char *line)
{
    return ControlSpec::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(AttachShapesTest, CurseHintDoesNotBlockACardHost)
{
    // IsCurse$ is a goal hint for the AI: an Equipment attaching to a creature is an ordinary attach.
    EXPECT_EQ(reasons("AB$ Attach | Cost$ 1 | ValidTgts$ Creature.OppCtrl | IsCurse$ True | SorcerySpeed$ True"),
              QStringList{});
    // A curse spell that targets a player without naming its host stays manual.
    EXPECT_EQ(reasons("SP$ Attach | ValidTgts$ Player | IsCurse$ True"), QStringList{"attach:curse"});
}

TEST(AttachShapesTest, UnattachDefinedCardForms)
{
    // An activated Unattach detaches the source permanent (Reconfigure).
    EXPECT_EQ(reasons("AB$ Unattach | Cost$ 1 | Defined$ Self | SorcerySpeed$ True"), QStringList{});
    // A sub-step detaches the host (an Aura's enchanted Equipment) or the card an earlier link chose.
    EXPECT_EQ(reasons("DB$ Unattach | Defined$ Enchanted"), QStringList{});
    EXPECT_EQ(reasons("DB$ Unattach | Defined$ ChosenCard"), QStringList{});
    // An activated ability only detaches its own source, and a form the handler can't find stays manual. #2207 reads
    // every DefinedSpec card form (Disarm's `Valid` selector); an unreadable selector property still is not.
    EXPECT_FALSE(reasons("AB$ Unattach | Cost$ 1 | Defined$ Enchanted").isEmpty());
    EXPECT_EQ(reasons("DB$ Unattach | Defined$ Valid Equipment.AttachedTo Card.targetedBy"), QStringList{});
    EXPECT_FALSE(reasons("DB$ Unattach | Defined$ Valid Equipment.NoSuchProperty").isEmpty());
    // Unattach is only read as an ability a chain runs.
    EXPECT_FALSE(reasons("A$ Unattach | Defined$ Self").isEmpty());
}

TEST(AttachShapesTest, GainControlDonateShape)
{
    // Donate: the permanent target is the subject and the player an earlier link targeted takes it.
    const ControlSpec donate =
        control("DB$ GainControl | ValidTgts$ Permanent.YouCtrl | Defined$ Targeted | NewController$ ParentTarget");
    EXPECT_TRUE(donate.isSupported()) << donate.reasons.join(',').toStdString();
    // A card target beside a Defined$ that isn't the chain's targets stays manual.
    EXPECT_TRUE(
        control("DB$ GainControl | ValidTgts$ Creature | Defined$ Self").reasons.contains("shape:targetAndDefined"));
}
