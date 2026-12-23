// t8-065: the shared acting-player reader for Controller values. Player-valued keys go through PlayerSpec, so a
// new controller form is added once instead of per effect. These scripts are made-up cards in Forge's syntax,
// copied from the shape the example cards use; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList faceReasons(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + lines;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons;
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

} // namespace

// Archfiend of Depravity: at each opponent's end step that player sacrifices the creatures they did not keep.
TEST(T8065ActingPlayerReader, SacrificeAllForTheTriggeredPlayer)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ Opponent | TriggerZones$ Battlefield | "
                       "Execute$ TrigChoose | TriggerDescription$ At the beginning of each opponent's end step, "
                       "that player chooses up to two creatures they control, then sacrifices the rest.\n"
                       "SVar:TrigChoose:DB$ ChooseCard | Defined$ TriggeredPlayer | MinAmount$ 0 | Amount$ 2 | "
                       "ControlledByPlayer$ Chooser | Choices$ Creature | ChoiceTitle$ Choose up to two creatures to "
                       "keep | Reveal$ True | SubAbility$ DBSacrificeAll\n"
                       "SVar:DBSacrificeAll:DB$ SacrificeAll | ValidCards$ Creature.nonChosenCard | "
                       "Controller$ TriggeredPlayer | SubAbility$ DBCleanup\n"
                       "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n"));
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("TriggeredPlayer")).kind, PlayerSpec::Kind::TriggeredPlayer);
}

// The Chain cycle: the spell's copy is made by the player the parent spell targeted (or the targeted permanent's
// controller). Each entry is the real script's copy line.
TEST(T8065ActingPlayerReader, CopySpellForTheParentTargetsController)
{
    struct Sample
    {
        const char *name;
        const char *script;
    };
    const Sample samples[] = {
        {"chain lightning",
         "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3 | SubAbility$ DBCopy1\n"
         "SVar:DBCopy1:DB$ CopySpellAbility | Defined$ Parent | Controller$ TargetedOrController | "
         "UnlessPayer$ TargetedOrController | UnlessCost$ R R | UnlessSwitched$ True | MayChooseTarget$ True | "
         "AILogic$ Always | StackDescription$ None\n"},
        {"chain stasis",
         "A:SP$ TapOrUntap | ValidTgts$ Creature | SubAbility$ DBCopy\n"
         "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Parent | Controller$ TargetedController | "
         "UnlessPayer$ TargetedController | UnlessCost$ 2 U | UnlessSwitched$ True | MayChooseTarget$ True\n"},
        {"chain of acid",
         "A:SP$ Destroy | ValidTgts$ Permanent.nonCreature | SubAbility$ DBCopy\n"
         "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Parent | Controller$ TargetedController | Optional$ True | "
         "AILogic$ ChainOfAcid | MayChooseTarget$ True\n"},
        {"chain of plasma",
         "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3 | SubAbility$ DBCopy1\n"
         "SVar:DBCopy1:DB$ CopySpellAbility | Defined$ Parent | Controller$ TargetedOrController | "
         "UnlessPayer$ TargetedOrController | UnlessCost$ Discard<1/Card> | UnlessSwitched$ True | "
         "MayChooseTarget$ True\n"},
        {"chain of silence",
         "A:SP$ Pump | ValidTgts$ Creature | KW$ Prevent all damage that would be dealt by CARDNAME. | "
         "IsCurse$ True | SubAbility$ DBCopy\n"
         "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Parent | Controller$ TargetedController | Optional$ True | "
         "UnlessPayer$ TargetedController | UnlessCost$ Sac<1/Land> | UnlessSwitched$ True | UnlessAI$ Never | "
         "MayChooseTarget$ True\n"},
        {"chain of smog",
         "A:SP$ Discard | ValidTgts$ Player | NumCards$ 2 | Mode$ TgtChoose | SubAbility$ DBCopy\n"
         "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Parent | Controller$ TargetedPlayer | Optional$ True | "
         "AILogic$ ChainOfSmog | MayChooseTarget$ True\n"},
        {"chain of vapor",
         "A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand | Origin$ Battlefield | Destination$ Hand | "
         "SubAbility$ DBCopy\n"
         "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Parent | Controller$ TargetedController | "
         "UnlessPayer$ TargetedController | UnlessCost$ Sac<1/Land> | UnlessSwitched$ True | UnlessAI$ ChainOfVapor | "
         "MayChooseTarget$ True\n"},
    };
    for (const Sample &sample : samples) {
        SCOPED_TRACE(sample.name);
        const QStringList sampleReasons = faceReasons(QString::fromLatin1(sample.script));
        EXPECT_TRUE(sampleReasons.isEmpty()) << joined(sampleReasons).toStdString();
    }
}

// Barroom Brawl: the opponent to your left copies the spell. The copy's Controller$ is read; the target filter
// `Creature.ControlledBy NextOpponentToYourLeft` is still a separate selector gap (the card facts carry no seat-to-
// your-left player), so the card as a whole stays manual.
TEST(T8065ActingPlayerReader, CopySpellForTheNextOpponentToYourLeft)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | AILogic$ Fight | SubAbility$ DBFight\n"
                       "SVar:DBFight:DB$ Fight | Defined$ ParentTarget | ValidTgts$ Creature.ControlledBy "
                       "NextOpponentToYourLeft | SubAbility$ DBCopy\n"
                       "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Parent | Controller$ NextOpponentToYourLeft | "
                       "Optional$ True | AILogic$ ChainOfAcid | MayChooseTarget$ True\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:CopySpellAbility.Controller")))
        << joined(reasons).toStdString();
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("NextOpponentToYourLeft")).kind,
              PlayerSpec::Kind::NextOpponentToYourLeft);
}

// Curse of Echoes: each other player copies the enchanted player's spell.
TEST(T8065ActingPlayerReader, CopySpellForEveryOtherPlayer)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("K:Enchant:Player\n"
                       "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ Player.EnchantedBy | "
                       "Execute$ TrigCopy | TriggerZones$ Battlefield\n"
                       "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | "
                       "Controller$ NonTriggeredCardController | Optional$ True | MayChooseTarget$ True\n"));
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

// Fractured Identity: every player other than the exiled permanent's controller creates a copy token.
TEST(T8065ActingPlayerReader, CopyPermanentForEveryPlayerButTheTargetsController)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand | Origin$ Battlefield | Destination$ Exile | "
                       "SubAbility$ DBClone\n"
                       "SVar:DBClone:DB$ CopyPermanent | Defined$ Targeted | Controller$ NonTargetedController\n"));
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}
