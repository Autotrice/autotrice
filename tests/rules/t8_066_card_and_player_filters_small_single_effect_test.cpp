// t8-066: card and player filters, small single-effect pieces 1 of 2 (a filter passed to an effect,
// combat relationships, history this turn). One test per coverage reason this slice is measured on: the
// form the server reads, or the exact reason that keeps it manual. Scripts are made-up cards in Forge's
// syntax; no card names are branched on.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{

QStringList linkReasons(const QString &link, const QMap<QString, QString> *svars = nullptr)
{
    return checkAbilityLink(ScriptAbility::parse(link), false, svars);
}

/// Every reason one made-up face raises, comma joined: the abilities' own and the static/replacement vetoes.
QStringList faceReasons(const QString &body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + body;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons;
}

/// The reasons one IsPresent gate raises on an Always trigger.
QStringList presenceReasons(const QString &present, bool withX)
{
    return faceReasons(QStringLiteral("T:Mode$ Always | TriggerZones$ Battlefield | IsPresent$ %1 | Execute$ TrigWin\n"
                                      "SVar:TrigWin:DB$ Draw | NumCards$ 1\n")
                           .arg(present) +
                       (withX ? QStringLiteral("SVar:X:Number$20\n") : QString()));
}

} // namespace

// History this turn: a card that dealt damage to you. The turn history tallies damage per source but keeps no
// recipient, so the selector can only answer the any-target form.
TEST(T8_066Filters, DealtDamageToYouThisTurnStaysManual)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Creature.dealtDamageToYouThisTurn"));
    EXPECT_TRUE(sel.unsupported.contains(QStringLiteral("dealtDamageToYouThisTurn")))
        << sel.unsupported.join(",").toStdString();
}

// Compare with X: `counters_GEX_CHARGE` reads the face's SVar X on a trigger gate (Darksteel Reactor).
TEST(T8_066Filters, CounterTestAgainstXOnATriggerGateIsRead)
{
    const QStringList reasons = presenceReasons(QStringLiteral("Card.Self+counters_GEX_CHARGE+YouCtrl"), true);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
    // Without the SVar the count cannot be measured, so the gate stays manual.
    EXPECT_FALSE(presenceReasons(QStringLiteral("Card.Self+counters_GEX_CHARGE+YouCtrl"), false).isEmpty());
}

// The selector itself reads a bound X: at least X counters of the named kind.
TEST(T8_066Filters, CounterTestAgainstXMatchesTheBoundValue)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Card.Self+counters_GEX_CHARGE"), true);
    ASSERT_TRUE(sel.isSupported()) << sel.unsupported.join(",").toStdString();
    EXPECT_TRUE(sel.usesX());
    EXPECT_EQ(sel.xVar, QStringLiteral("X"));

    CardFacts card;
    card.isSource = true;
    card.countersKnown = true;
    card.counters.insert(QStringLiteral("CHARGE"), 2);
    ValidSelector bound = sel;
    bound.bindX(2);
    EXPECT_EQ(bound.matches(card), Match::Yes);
    bound.bindX(3);
    EXPECT_EQ(bound.matches(card), Match::No);
}

// Filter passed to an effect: Pump with a card filter instead of a target or Defined$.
TEST(T8_066Filters, PumpWithACardFilterIsRead)
{
    const QStringList reasons = linkReasons(QStringLiteral("AB$ Pump | ValidCard$ Card.Self | NumAtt$ +1"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// Combat relationships: who dealt combat damage this turn. The history keeps a per-source total, not whether it
// was combat damage, and no per-source combat record per player.
TEST(T8_066Filters, CombatDamageSelectorsStayManual)
{
    const ValidSelector dealt = ValidSelector::parse(QStringLiteral("Creature.!dealtCombatDamageThisTurn"));
    EXPECT_TRUE(dealt.unsupported.contains(QStringLiteral("!dealtCombatDamageThisTurn")))
        << dealt.unsupported.join(",").toStdString();
    const ValidSelector any = ValidSelector::parse(QStringLiteral("Card.!dealtCombatDamagetoAny"));
    EXPECT_TRUE(any.unsupported.contains(QStringLiteral("!dealtCombatDamagetoAny")))
        << any.unsupported.join(",").toStdString();
    const ValidSelector player =
        ValidSelector::parse(QStringLiteral("Player.wasDealtCombatDamageThisTurnBy Creature.Pirate GE3"));
    EXPECT_FALSE(player.unsupported.isEmpty());
}

// Filter passed to an effect: a counter move whose source is a selector. ValidSource$ moves every counter of
// one fixed kind from each matching permanent, so a per-source amount stays manual.
TEST(T8_066Filters, MoveCounterWithASelectorSourceStaysManual)
{
    const QStringList reasons = linkReasons(
        QStringLiteral("DB$ MoveCounter | ValidSource$ Creature.YouCtrl | Defined$ Self | CounterType$ P1P1 | "
                       "CounterNum$ Any"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("targets:MoveCounter"))) << reasons.join(",").toStdString();
}

// Filter passed to an effect: Play casts a card chosen by ValidSA$, where the mana-value limit is an SVar.
TEST(T8_066Filters, PlayValidSAWithASVarLimitStaysManual)
{
    const QMap<QString, QString> svars = {{"X", QStringLiteral("SpellTargeted$CardManaCostLKI")},
                                          {"Y", QStringLiteral("Targeted$CardManaCostLKI")},
                                          {"Z", QStringLiteral("SVar$X/Plus.Y")}};
    const QStringList reasons =
        linkReasons(QStringLiteral("DB$ Play | Valid$ Card.YouOwn | ValidZone$ Hand | "
                                   "ValidSA$ Instant.cmcLEZ,Sorcery.cmcLEZ | WithoutManaCost$ True | Optional$ True"),
                    &svars);
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Play.ValidSA"))) << reasons.join(",").toStdString();
}

// Filter passed to an effect: `PlayerChoices$` on PreventDamage, a key the allowed-key table does not know and
// the prevention handler does not pick for.
TEST(T8_066Filters, PreventDamagePlayerChoicesStaysManual)
{
    const QStringList reasons = linkReasons(QStringLiteral("DB$ PreventDamage | Amount$ 3 | PlayerChoices$ Player"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:PreventDamage.PlayerChoices")))
        << reasons.join(",").toStdString();
}

// Filter passed to an effect: DealDamage choosing among cards or players has no handler branch.
TEST(T8_066Filters, DealDamageCardAndPlayerChoicesStayManual)
{
    const QStringList reasons =
        linkReasons(QStringLiteral("DB$ DealDamage | NumDmg$ 1 | CardChoices$ Creature | PlayerChoices$ Player"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:DealDamage.CardChoices"))) << reasons.join(",").toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:DealDamage.PlayerChoices"))) << reasons.join(",").toStdString();
}
