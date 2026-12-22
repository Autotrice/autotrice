// T8-107: card-valued references, Choices.
// `Choices$ <selector>` on a SetState link means "pick the permanent from this selector instead of targeting it".
// The support side reads it for Mode$ TurnFaceUp only (Bustle, Ugin's Mastery, Zimone): the server's plan asks the
// caster and turns the picked permanent face up. A transform/flip/turn-down with Choices, a selector term the
// engine does not know, or Choices next to ValidTgts$/Defined$ stays manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport checkFace(const QString &ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const FaceSupport &support)
{
    return !support.abilities.isEmpty() && support.abilities[0].supported;
}

QString reasonsOf(const FaceSupport &support)
{
    if (support.abilities.isEmpty()) {
        return QStringLiteral("<no ability>");
    }
    return support.abilities[0].reasons.join(QLatin1Char(','));
}

bool hasReason(const FaceSupport &support, const QString &reason)
{
    return !support.abilities.isEmpty() && support.abilities[0].reasons.contains(reason);
}

} // namespace

// Bustle: "Turn a face-down creature you control face up." The caster picks it; nothing is targeted.
TEST(T8_107CardValuedReferencesChoices, SetStateTurnUpAcceptsChoices)
{
    const FaceSupport s = checkFace(QStringLiteral("SetState | Choices$ Creature.faceDown+YouCtrl | "
                                                  "ChoiceTitle$ Choose a face-down creature you control | "
                                                  "Mode$ TurnFaceUp"));
    EXPECT_TRUE(supported(s)) << reasonsOf(s).toStdString();
    EXPECT_FALSE(hasReason(s, QStringLiteral("param:SetState.Choices")));
}

// Ugin's Mastery / Zimone: the same pick with a `Permanent` selector and the optional "may".
TEST(T8_107CardValuedReferencesChoices, SetStateTurnUpAcceptsOptionalChoices)
{
    const FaceSupport s = checkFace(QStringLiteral("SetState | Choices$ Permanent.faceDown+YouCtrl | Optional$ True | "
                                                  "Mode$ TurnFaceUp"));
    EXPECT_TRUE(supported(s)) << reasonsOf(s).toStdString();
}

// Only the turn-up mode has a pick in the server's plan: the other modes keep the reason.
TEST(T8_107CardValuedReferencesChoices, SetStateTransformWithChoicesStaysManual)
{
    const FaceSupport s =
        checkFace(QStringLiteral("SetState | Choices$ Creature.faceDown+YouCtrl | Mode$ Transform"));
    EXPECT_FALSE(supported(s));
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:SetState.Choices"))) << reasonsOf(s).toStdString();
}

TEST(T8_107CardValuedReferencesChoices, SetStateTurnDownWithChoicesStaysManual)
{
    const FaceSupport s =
        checkFace(QStringLiteral("SetState | Choices$ Creature.faceUp+YouCtrl | Mode$ TurnFaceDown"));
    EXPECT_FALSE(supported(s));
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:SetState.Choices"))) << reasonsOf(s).toStdString();
}

// The selector's own unsupported terms are reported as `valid:<term>`, like a target's.
TEST(T8_107CardValuedReferencesChoices, SetStateChoicesKeepsAnUnknownSelectorTermManual)
{
    const FaceSupport s = checkFace(
        QStringLiteral("SetState | Choices$ Creature.faceDown+NotARealTerm | Mode$ TurnFaceUp"));
    EXPECT_FALSE(supported(s));
    EXPECT_FALSE(reasonsOf(s).isEmpty());
    EXPECT_TRUE(reasonsOf(s).contains(QStringLiteral("valid:"))) << reasonsOf(s).toStdString();
}

// A link with both a pick and a target is ambiguous: which card would the effect act on?
TEST(T8_107CardValuedReferencesChoices, SetStateChoicesWithValidTgtsStaysManual)
{
    const FaceSupport s = checkFace(QStringLiteral("SetState | Choices$ Creature.faceDown+YouCtrl | "
                                                  "ValidTgts$ Creature | Mode$ TurnFaceUp"));
    EXPECT_FALSE(supported(s));
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:SetState.Choices"))) << reasonsOf(s).toStdString();
}

TEST(T8_107CardValuedReferencesChoices, SetStateChoicesWithDefinedStaysManual)
{
    const FaceSupport s = checkFace(QStringLiteral("SetState | Choices$ Creature.faceDown+YouCtrl | "
                                                  "Defined$ Targeted | Mode$ TurnFaceUp"));
    EXPECT_FALSE(supported(s));
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:SetState.Choices"))) << reasonsOf(s).toStdString();
}

// Without Choices a ChoiceTitle is text-only and never blocks (the server speaks its own prompts).
TEST(T8_107CardValuedReferencesChoices, ChoiceTitleAloneIsTextOnly)
{
    const FaceSupport s =
        checkFace(QStringLiteral("SetState | ChoiceTitle$ Choose something | Mode$ TurnFaceUp"));
    EXPECT_TRUE(supported(s)) << reasonsOf(s).toStdString();
}

// Curious Herd: "Target opponent ... `TargetOnly | ValidTgts$ Opponent | Choices$ Player`". The target is already
// the player and TargetOnly acts on nothing, so the Choices word changes no rule.
TEST(T8_107CardValuedReferencesChoices, TargetOnlyAcceptsPlayerChoicesWithAPlayerTarget)
{
    const FaceSupport s = checkFace(QStringLiteral("TargetOnly | ValidTgts$ Opponent | Choices$ Player"));
    EXPECT_TRUE(supported(s)) << reasonsOf(s).toStdString();
    EXPECT_FALSE(hasReason(s, QStringLiteral("param:TargetOnly.Choices")));
}

// A card Choices next to a player target names a pick nothing here makes.
TEST(T8_107CardValuedReferencesChoices, TargetOnlyKeepsACardChoicesManual)
{
    const FaceSupport s = checkFace(QStringLiteral("TargetOnly | ValidTgts$ Opponent | Choices$ Creature"));
    EXPECT_FALSE(supported(s));
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:TargetOnly.Choices"))) << reasonsOf(s).toStdString();
}

// `Choices$ Player` without a player target has no player to name.
TEST(T8_107CardValuedReferencesChoices, TargetOnlyKeepsPlayerChoicesWithoutAPlayerTargetManual)
{
    const FaceSupport s = checkFace(QStringLiteral("TargetOnly | ValidTgts$ Creature | Choices$ Player"));
    EXPECT_FALSE(supported(s));
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:TargetOnly.Choices"))) << reasonsOf(s).toStdString();
}
