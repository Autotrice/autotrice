// t5a-text-only-params: Forge's prompt and title parameters (ChoiceTitle, AnnounceTitle, PrimaryPrompt,
// ShowCurrentCard, ...) name what a chooser, target prompt or reveal shows. The server speaks its own prompts,
// so the values change no rule and must not keep an effect manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}

/// A plain effect and the same effect with one text-only parameter. The parameter must change neither the
/// reasons nor the verdict; @c reason is the reason it used to report.
struct TextParamCase
{
    const char *plain;
    const char *withText;
    const char *reason;
};
} // namespace

TEST(TextOnlyParams, ThePromptAndTitleKeysAreIgnored)
{
    for (const char *key : {"TgtPrompt", "ChoiceTitle", "AnnounceTitle", "PrimaryPrompt", "ShowCurrentCard",
                            "OptionQuestion", "OptionPrompt", "OrString", "RevealTitle", "SelectPrompt",
                            "RepeatOptionalMessage", "OptionalAbilityPrompt"}) {
        EXPECT_TRUE(isIgnoredParam(QString::fromLatin1(key))) << key;
    }
    // A real parameter that merely looks like a prompt is still judged.
    EXPECT_FALSE(isIgnoredParam(QStringLiteral("Choices")));
    EXPECT_FALSE(isIgnoredParam(QStringLiteral("Defined")));
    EXPECT_FALSE(isIgnoredParam(QStringLiteral("Option")));
}

TEST(TextOnlyParams, APromptKeyChangesNeitherTheVerdictNorTheReasons)
{
    const TextParamCase cases[] = {
        // ChangeZone: the pick and search prompts and the announce line.
        {"ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature",
         "ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature | SelectPrompt$ Choose a card",
         "param:ChangeZone.SelectPrompt"},
        {"ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature",
         "ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature | AnnounceTitle$ Move it",
         "param:ChangeZone.AnnounceTitle"},
        {"ChangeZoneAll | ChangeType$ Creature | Origin$ Graveyard | Destination$ Exile",
         "ChangeZoneAll | ChangeType$ Creature | Origin$ Graveyard | Destination$ Exile | OptionQuestion$ Move all?",
         "param:ChangeZoneAll.OptionQuestion"},
        // Dig: the look prompt, an optional take and the announce line.
        {"Dig | DigNum$ 1 | ChangeNum$ 1", "Dig | DigNum$ 1 | ChangeNum$ 1 | PrimaryPrompt$ Look at the top card",
         "param:Dig.PrimaryPrompt"},
        {"Dig | DigNum$ 1 | ChangeNum$ 1", "Dig | DigNum$ 1 | ChangeNum$ 1 | OptionalAbilityPrompt$ Take it?",
         "param:Dig.OptionalAbilityPrompt"},
        {"Dig | DigNum$ 1 | ChangeNum$ 1", "Dig | DigNum$ 1 | ChangeNum$ 1 | AnnounceTitle$ Digging",
         "param:Dig.AnnounceTitle"},
        // Copy effects: the choice title of a clone / copy / state change.
        {"Clone | ValidTgts$ Creature", "Clone | ValidTgts$ Creature | ChoiceTitle$ Choose a creature to copy",
         "param:Clone.ChoiceTitle"},
        {"CopyPermanent | ValidTgts$ Creature", "CopyPermanent | ValidTgts$ Creature | ChoiceTitle$ Copy it",
         "param:CopyPermanent.ChoiceTitle"},
        {"SetState | Defined$ Self | Mode$ Transform", "SetState | Defined$ Self | Mode$ Transform | ChoiceTitle$ Flip",
         "param:SetState.ChoiceTitle"},
        // ChooseCard: the heading of the revealed cards.
        {"ChooseCard | Defined$ You | Choices$ Card.YouOwn | ChoiceZone$ Graveyard | Amount$ 1",
         "ChooseCard | Defined$ You | Choices$ Card.YouOwn | ChoiceZone$ Graveyard | Amount$ 1 | "
         "RevealTitle$ Choose a card",
         "param:ChooseCard.RevealTitle"},
        // Plain single-target effects: the announce line, the optional question and an "or" wording.
        {"DealDamage | ValidTgts$ Creature | NumDmg$ 2",
         "DealDamage | ValidTgts$ Creature | NumDmg$ 2 | AnnounceTitle$ Deal damage", "param:DealDamage.AnnounceTitle"},
        {"Destroy | ValidTgts$ Creature", "Destroy | ValidTgts$ Creature | AnnounceTitle$ Destroy it",
         "param:Destroy.AnnounceTitle"},
        {"Draw | NumCards$ 1", "Draw | NumCards$ 1 | OrString$ draw a card", "param:Draw.OrString"},
        {"Phases | ValidTgts$ Creature", "Phases | ValidTgts$ Creature | AnnounceTitle$ Phase it",
         "param:Phases.AnnounceTitle"},
        {"Pump | ValidTgts$ Creature | NumAtt$ +1", "Pump | ValidTgts$ Creature | NumAtt$ +1 | OptionQuestion$ Pump?",
         "param:Pump.OptionQuestion"},
        {"Sacrifice | Defined$ Player.Opponent | SacValid$ Creature | Amount$ 1",
         "Sacrifice | Defined$ Player.Opponent | SacValid$ Creature | Amount$ 1 | OrString$ or sacrifice",
         "param:Sacrifice.OrString"},
        {"Tap | ValidTgts$ Creature", "Tap | ValidTgts$ Creature | AnnounceTitle$ Tap it", "param:Tap.AnnounceTitle"},
        {"TargetOnly | TargetMin$ 0 | TargetMax$ 2 | ValidTgts$ Creature.YouCtrl",
         "TargetOnly | TargetMin$ 0 | TargetMax$ 2 | ValidTgts$ Creature.YouCtrl | AnnounceTitle$ Target them",
         "param:TargetOnly.AnnounceTitle"},
    };
    for (const TextParamCase &c : cases) {
        const QStringList plain = reasonsFor(c.plain);
        const QStringList withText = reasonsFor(c.withText);
        EXPECT_FALSE(withText.contains(QString::fromLatin1(c.reason)))
            << c.withText << ": " << withText.join(", ").toStdString();
        EXPECT_EQ(withText, plain) << c.withText;
    }
}

TEST(TextOnlyParams, ASupportedEffectStaysSupportedWithItsPromptText)
{
    for (const char *ability : {
             "Draw | NumCards$ 1 | OrString$ draw a card",
             "Tap | ValidTgts$ Creature | AnnounceTitle$ Tap it",
             "Destroy | ValidTgts$ Creature | AnnounceTitle$ Destroy it",
             "DealDamage | ValidTgts$ Creature | NumDmg$ 2 | AnnounceTitle$ Deal 2 damage",
             "Pump | ValidTgts$ Creature | NumAtt$ +1 | OptionQuestion$ Give +1/+1?",
             "Sacrifice | Defined$ Player.Opponent | SacValid$ Creature | Amount$ 1 | OrString$ or sacrifice",
             "ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature | SelectPrompt$ Choose",
             "Dig | DigNum$ 1 | ChangeNum$ 1 | PrimaryPrompt$ Look | AnnounceTitle$ Dig",
             "Clone | ValidTgts$ Creature | ChoiceTitle$ Choose a creature",
             "CopyPermanent | ValidTgts$ Creature | ChoiceTitle$ Copy it",
             "ChooseCard | Defined$ You | Choices$ Card.YouOwn | ChoiceZone$ Graveyard | Amount$ 1 | "
             "RevealTitle$ Choose a card",
         }) {
        const QStringList reasons = reasonsFor(ability);
        EXPECT_TRUE(reasons.isEmpty()) << ability << ": " << reasons.join(", ").toStdString();
    }
}
