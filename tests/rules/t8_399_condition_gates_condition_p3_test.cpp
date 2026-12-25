// t8-399 Condition gates (part 3): the shared gate reads `Condition$ Foretold` as a cast flag (the spell was cast
// after being foretold). `Condition$ Surge` is one too (the surge cost was paid). Paliano's draft-chosen colour stays
// manual: the server has no draft. Scripts are made-up Forge syntax, except the card shapes the coverage dump listed
// (Poison the Cup, A-Alrund's Epiphany, Crush of Tentacles, Paliano, the High City).

#include <gtest/gtest.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
LinkGate gate(const char *text)
{
    return LinkGate::parse(ScriptAbility::parse(text));
}

ScriptAbility link(const char *text)
{
    return ScriptAbility::parse(text);
}

FaceSupport support(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

/// Whether any ability reason names @p reason.
bool hasReason(const FaceSupport &support, const QString &reason)
{
    for (const AbilitySupport &ability : support.abilities) {
        for (const QString &text : ability.reasons) {
            if (text.contains(reason)) {
                return true;
            }
        }
    }
    return false;
}
} // namespace

TEST(T8_399ConditionGatesConditionP3, ForetoldIsACastFlag)
{
    const LinkGate g = gate("DB$ Scry | ScryNum$ 2 | Condition$ Foretold");
    EXPECT_TRUE(g.present);
    EXPECT_TRUE(g.isSupported()) << g.reasons.join(' ').toStdString();
    EXPECT_EQ(g.named.named, QStringLiteral("Foretold"));
    EXPECT_TRUE(StaticCondition::isCastFlag(QStringLiteral("Foretold")));
    // Fixed when the spell was cast: no earlier link of the resolve can change it.
    EXPECT_TRUE(g.reads.facts.isEmpty());
    // The resolver owns the key: the effect is judged without it.
    EXPECT_FALSE(
        LinkGate::without(link("DB$ Scry | ScryNum$ 2 | Condition$ Foretold")).has(QStringLiteral("Condition")));
}

TEST(T8_399ConditionGatesConditionP3, ForetoldReadsTheRecordedForetell)
{
    const StaticCondition condition = StaticCondition::parseParams(link("DB$ Scry | ScryNum$ 2 | Condition$ Foretold"));
    ASSERT_EQ(condition.named, QStringLiteral("Foretold"));
    BoardView board;
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::Unknown); // nothing recorded: unknown
    board.foretold = false;
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::No);
    board.foretold = true;
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::Yes);
}

TEST(T8_399ConditionGatesConditionP3, PoisonTheCupIsSupported)
{
    // Poison the Cup: "If this spell was foretold, scry 2."
    const QString text = QStringLiteral("Name:Poison the Cup\nManaCost:1 B B\nTypes:Instant\n"
                                        "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBScry\n"
                                        "SVar:DBScry:DB$ Scry | ScryNum$ 2 | Condition$ Foretold\n"
                                        "K:Foretell:1 B\n");
    const FaceSupport s = support(text);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(T8_399ConditionGatesConditionP3, AlrundsEpiphanyTokenGateIsSupported)
{
    // A-Alrund's Epiphany: "If this spell was foretold, create two ... Birds." The Token link's Condition$ Foretold
    // is read; whatever the rest of the chain still needs is not this gate's reason.
    const QString text =
        QStringLiteral("Name:Alrund's Test\nManaCost:5 U U\nTypes:Sorcery\n"
                       "A:SP$ AddTurn | NumTurns$ 1 | SubAbility$ DBToken\n"
                       "SVar:DBToken:DB$ Token | TokenAmount$ 2 | TokenScript$ u_1_1_bird_flying | TokenOwner$ You | "
                       "Condition$ Foretold | SubAbility$ DBChange\n"
                       "SVar:DBChange:DB$ ChangeZone | Origin$ Stack | Destination$ Exile\n"
                       "K:Foretell:5 U U\n");
    const FaceSupport s = support(text);
    EXPECT_FALSE(hasReason(s, QStringLiteral("param:Token.Condition")));
}

TEST(T8_399ConditionGatesConditionP3, SurgeIsACastFlag)
{
    // Crush of Tentacles: "If this spell's surge cost was paid, create ...". Surge is a cast flag the server records
    // on the card when it prices the surge alternative cost, read like Evoked: it is not a named LinkCondition.
    EXPECT_TRUE(hasSurgedCondition(link("DB$ Token | Condition$ Surge")));
    EXPECT_FALSE(LinkGate::hasNamedCondition(link("DB$ Token | Condition$ Surge")));
    const LinkGate g = gate("DB$ Token | TokenScript$ u_8_8_octopus | TokenOwner$ You | Condition$ Surge");
    EXPECT_FALSE(g.present);
}

TEST(T8_399ConditionGatesConditionP3, PalianoDraftConditionStaysManual)
{
    // Paliano, the High City: the mana ability's `Condition$` is a sentence about the colours chosen while
    // drafting, which a game cannot know. It is not a named condition, so the activation gate refuses it.
    const QString text =
        QStringLiteral("Name:Paliano Test\nManaCost:no cost\nTypes:Legendary Land\n"
                       "A:AB$ Mana | Cost$ T | Produced$ Any | "
                       "Condition$ Add one mana of any color chosen as you drafted cards named CARDNAME.\n");
    const FaceSupport s = support(text);
    EXPECT_TRUE(hasReason(s, QStringLiteral("param:Mana.Condition")));
}
