// T8-119 KEY-VALID-PARAM-ACROSS-1-EFFECTS: the `Valid$` pool of a Play effect, one case per
// example card's exact Valid$ / ValidZone$ / ValidSA$ line. A failure prints the reasons the
// card still gets, so it names what is missing.
// Forms that stay manual are asserted as such: they are carried in the PR's `## Next` /
// `## Still manual` sections.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : support.abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}
} // namespace

// Mindclaw Shaman / Sorcerous Squall / Cmdr. Troi: the pool is the targeted player's own cards.
TEST(T8KeyValidParam, TargetedPlayerCtrlPoolIsRead)
{
    const QStringList reasons = reasonsOf("Play | Valid$ Card.TargetedPlayerCtrl | ValidSA$ Instant,Sorcery | "
                                          "ValidZone$ Hand | WithoutManaCost$ True | Optional$ True");
    EXPECT_FALSE(has(reasons, "param:Play.Valid")) << reasons.join(',').toStdString();
}

// Reversal of Fortune: one alternative per card type, both of the targeted player's cards. Still
// manual: a pool without ValidZone$ names no zone (it would have to default to one).
TEST(T8KeyValidParam, TypedTargetedPlayerCtrlAlternativesStayManualWithoutAZone)
{
    const QStringList reasons = reasonsOf("Play | CopyCard$ True | Optional$ True | Valid$ "
                                          "Sorcery.TargetedPlayerCtrl,Instant.TargetedPlayerCtrl | "
                                          "WithoutManaCost$ True | ValidSA$ Spell");
    EXPECT_TRUE(has(reasons, "param:Play.Valid")) << reasons.join(',').toStdString();
}

// Silent-Blade Oni: the pool is the hand of the player the trigger targeted.
TEST(T8KeyValidParam, OwnedByATriggeredTargetPoolIsRead)
{
    const QStringList reasons = reasonsOf("Play | Valid$ Card.nonLand+OwnedBy TriggeredTarget | ValidZone$ Hand | "
                                          "ValidSA$ Spell | WithoutManaCost$ True | Optional$ True");
    EXPECT_FALSE(has(reasons, "param:Play.Valid")) << reasons.join(',').toStdString();
}

// Arcane Savant: the cards noted for a given noter, cast from exile. Still manual: `NotedForX`
// is not a selector property the server reads.
TEST(T8KeyValidParam, NotedForAPlayerPoolStaysManual)
{
    const QStringList reasons =
        reasonsOf("Play | Valid$ Card.YouOwn+NotedForArcaneSavant | ValidSA$ Spell | ValidZone$ Exile | Amount$ 1 | "
                  "WithoutManaCost$ True | Optional$ True | CopyCard$ True");
    EXPECT_TRUE(has(reasons, "param:Play.Valid")) << reasons.join(',').toStdString();
}

// Kuroki, Thief of Talents: the hand of the player this effect targeted. t8-077 reads `Player.targetedBy`
// as the link's targeted player, so the pool is one the server can name.
TEST(T8KeyValidParam, ControlledByTargetedByPoolIsRead)
{
    const QStringList reasons = reasonsOf("Play | Valid$ Card.ControlledBy Player.targetedBy | ValidZone$ Hand | "
                                          "ValidSA$ Spell | WithoutManaCost$ True | Optional$ True");
    EXPECT_FALSE(has(reasons, "param:Play.Valid")) << reasons.join(',').toStdString();
}

// Illusionary Mask: a creature you own whose mana cost the X mana could pay. Still manual:
// `CanPayManaCost` needs the mana spent on X, which the selector does not see.
TEST(T8KeyValidParam, CanPayManaCostPoolStaysManual)
{
    const QStringList reasons = reasonsOf("Play | Valid$ Card.Creature+YouOwn+CanPayManaCost | ValidZone$ Hand | "
                                          "WithoutManaCost$ True | Amount$ 1");
    EXPECT_TRUE(has(reasons, "param:Play.Valid")) << reasons.join(',').toStdString();
}

// Spawnsire of Ulamog: Eldrazi you own from outside the game. Still manual: the Play handler
// does not map ValidZone$ Sideboard.
TEST(T8KeyValidParam, SideboardPoolStaysManual)
{
    const QStringList reasons = reasonsOf("Play | Valid$ Card.Eldrazi+YouOwn | ValidZone$ Sideboard | "
                                          "WithoutManaCost$ True | Amount$ All");
    EXPECT_TRUE(has(reasons, "param:Play.Valid")) << reasons.join(',').toStdString();
}

// The Face of Boe: a spell with suspend from your hand. The pool names no owner, so it is the
// caster's own zones (the handler searches only the caster's for it).
TEST(T8KeyValidParam, UnqualifiedHandPoolIsRead)
{
    const QStringList reasons = reasonsOf("Play | Valid$ Card.withSuspend | ValidZone$ Hand | "
                                          "WithoutManaCost$ True | Optional$ True");
    EXPECT_FALSE(has(reasons, "param:Play.Valid")) << reasons.join(',').toStdString();
}

// Twinning Glass: a card in hand that shares a name with a spell cast this turn. Still manual:
// `sharesNameWith ThisTurnCast` needs the names of this turn's casts, which the facts do not keep.
TEST(T8KeyValidParam, SharesNameWithThisTurnCastPoolStaysManual)
{
    const QStringList reasons = reasonsOf("Play | Valid$ Card.nonLand+sharesNameWith ThisTurnCast | ValidZone$ Hand | "
                                          "ValidSA$ Spell | Controller$ You | WithoutManaCost$ True | Optional$ True");
    EXPECT_TRUE(has(reasons, "param:Play.Valid")) << reasons.join(',').toStdString();
}
