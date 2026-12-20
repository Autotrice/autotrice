// t5a-ability-level-flags: Forge's ability-header flags (NonBasicSpell, Forecast, AlternateCost) say how a spell is
// cast or an ability is activated, not what its effect does, so they must not keep the effect manual. Forecast's
// timing (from hand, during your upkeep, once each turn) is carried by the activation keys the server already
// enforces instead of by the flag. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceOf(const QString &ability)
{
    // A bare effect line is a spell ability; an `AB$` / `SP$` prefix is kept.
    const QString line =
        ability.section(QLatin1Char('|'), 0, 0).contains(QLatin1Char('$')) ? ability : QStringLiteral("SP$ ") + ability;
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + line + QLatin1Char('\n'))
        .faces[0];
}

QStringList reasonsFor(const QString &ability)
{
    const FaceSupport support = checkSupport(faceOf(ability));
    return support.abilities.isEmpty() ? QStringList{} : support.abilities.first().reasons;
}

/// A plain effect and the same effect with one ability-header flag. The flag must change neither the reasons nor
/// the verdict; @c reason is the reason it used to report.
struct FlagCase
{
    const char *plain;
    const char *flagged;
    const char *reason;
};
} // namespace

TEST(AbilityLevelFlags, TheHeaderFlagsAddNoReason)
{
    const FlagCase cases[] = {
        // NonBasicSpell marks the alternate (cleave) line of a spell: the effect line is unchanged.
        {"ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature",
         "ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature | NonBasicSpell$ True",
         "param:ChangeZone.NonBasicSpell"},
        {"DealDamage | ValidTgts$ Creature | NumDmg$ 2",
         "DealDamage | ValidTgts$ Creature | NumDmg$ 2 | NonBasicSpell$ True", "param:DealDamage.NonBasicSpell"},
        {"Draw | NumCards$ 1", "Draw | NumCards$ 1 | NonBasicSpell$ True", "param:Draw.NonBasicSpell"},
        {"DestroyAll | ValidCards$ Creature", "DestroyAll | ValidCards$ Creature | NonBasicSpell$ True",
         "param:DestroyAll.NonBasicSpell"},
        {"Counter | TargetType$ Spell | ValidTgts$ Card",
         "Counter | TargetType$ Spell | ValidTgts$ Card | NonBasicSpell$ True", "param:Counter.NonBasicSpell"},
        {"Destroy | ValidTgts$ Creature", "Destroy | ValidTgts$ Creature | NonBasicSpell$ True",
         "param:Destroy.NonBasicSpell"},
        // Forecast marks the upkeep ability; its timing is read from explicit activation keys (see below).
        {"AB$ Draw | Cost$ 2 U Reveal<1/CARDNAME> | NumCards$ 1 | Defined$ Player",
         "AB$ Draw | Cost$ 2 U Reveal<1/CARDNAME> | NumCards$ 1 | Defined$ Player | Forecast$ True",
         "param:Draw.Forecast"},
        {"AB$ Tap | Cost$ 2 W Reveal<1/CARDNAME> | ValidTgts$ Creature.untapped",
         "AB$ Tap | Cost$ 2 W Reveal<1/CARDNAME> | ValidTgts$ Creature.untapped | Forecast$ True",
         "param:Tap.Forecast"},
        // AlternateCost is a second way to pay an activated ability's cost; the printed cost is still what is paid.
        {"ChangeZone | Cost$ 3 T | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand",
         "ChangeZone | Cost$ 3 T | AlternateCost$ U T | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand",
         "param:ChangeZone.AlternateCost"},
        {"DealDamage | Cost$ 3 T | ValidTgts$ Any | NumDmg$ 1",
         "DealDamage | Cost$ 3 T | AlternateCost$ R T | ValidTgts$ Any | NumDmg$ 1", "param:DealDamage.AlternateCost"},
        {"Pump | Cost$ 3 T | ValidTgts$ Creature | NumAtt$ +1",
         "Pump | Cost$ 3 T | AlternateCost$ 1 T | ValidTgts$ Creature | NumAtt$ +1", "param:Pump.AlternateCost"},
    };
    for (const FlagCase &c : cases) {
        const QStringList plain = reasonsFor(QString::fromLatin1(c.plain));
        const QStringList flagged = reasonsFor(QString::fromLatin1(c.flagged));
        EXPECT_FALSE(flagged.contains(QString::fromLatin1(c.reason)))
            << c.flagged << ": " << flagged.join(QStringLiteral(", ")).toStdString();
        EXPECT_EQ(flagged, plain) << c.flagged;
    }
}

TEST(AbilityLevelFlags, AFlaggedEffectStaysSupported)
{
    for (const char *ability : {
             "Draw | NumCards$ 1 | NonBasicSpell$ True",
             "ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature | NonBasicSpell$ True",
             "DealDamage | ValidTgts$ Creature | NumDmg$ 2 | NonBasicSpell$ True",
             "ChangeZone | Cost$ 3 T | AlternateCost$ U T | ValidTgts$ Creature | Origin$ Battlefield | Destination$ "
             "Hand",
             "Tap | Cost$ 2 W Reveal<1/CARDNAME> | ValidTgts$ Creature.untapped | Forecast$ True",
             // A token made by a Forecast ability keeps its token parameters judged.
             "AB$ Token | Cost$ 2 W U Reveal<1/CARDNAME> | Forecast$ True | TokenScript$ wu_1_1_bird_flying | "
             "TokenOwner$ You",
         }) {
        const QStringList reasons = reasonsFor(QString::fromLatin1(ability));
        EXPECT_TRUE(reasons.isEmpty()) << ability << ": " << reasons.join(QStringLiteral(", ")).toStdString();
    }
}

TEST(AbilityLevelFlags, ForecastKeepsItsActivationTiming)
{
    // Forecast (CR 702.56) is an ability of a card in hand, usable during its controller's upkeep only, once each
    // turn. The parser writes those as the keys the activation command enforces, so dropping the flag loses nothing.
    const CardFace face = faceOf(
        QStringLiteral("AB$ Draw | Cost$ 2 U Reveal<1/CARDNAME> | NumCards$ 1 | Defined$ Player | Forecast$ True"));
    ASSERT_EQ(face.abilities.size(), 1);
    const ScriptAbility &ability = face.abilities[0];
    EXPECT_EQ(ability.param(QStringLiteral("ActivationZone")), QStringLiteral("Hand"));
    EXPECT_EQ(ability.param(QStringLiteral("ActivationPhases")), QStringLiteral("Upkeep"));
    EXPECT_EQ(ability.param(QStringLiteral("ActivationLimit")), QStringLiteral("1"));
    EXPECT_EQ(ability.param(QStringLiteral("PlayerTurn")), QStringLiteral("True"));
}

TEST(AbilityLevelFlags, ForecastKeepsExplicitTimingKeys)
{
    const CardFace face = faceOf(QStringLiteral("AB$ Draw | Cost$ 0 | NumCards$ 1 | Forecast$ True | "
                                                "ActivationZone$ Graveyard | ActivationPhases$ Main1"));
    ASSERT_EQ(face.abilities.size(), 1);
    EXPECT_EQ(face.abilities[0].param(QStringLiteral("ActivationZone")), QStringLiteral("Graveyard"));
    EXPECT_EQ(face.abilities[0].param(QStringLiteral("ActivationPhases")), QStringLiteral("Main1"));
    EXPECT_EQ(face.abilities[0].param(QStringLiteral("ActivationLimit")), QStringLiteral("1"));
}

TEST(AbilityLevelFlags, AFlagDoesNotHideAnotherParam)
{
    const QStringList reasons = reasonsFor(QStringLiteral(
        "ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature | NonBasicSpell$ True | Bogus$ 1"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ChangeZone.Bogus")))
        << reasons.join(QStringLiteral(", ")).toStdString();
}
