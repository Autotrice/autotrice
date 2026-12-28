// t6-sel-spell-base: the `Spell` base at every call site, and the parameter named for a refused target.
//
// `Spell` used to need a stack-aware caller. A card spell on the stack is judged exactly by the facts
// (`onStackZone` / `abilityOnStack`), and away from the stack Forge writes `Spell` for an instant or sorcery card
// (Explore the Vastlands reveals "a land card and/or an instant or sorcery card" with `ChangeValid$ Land,Spell.!Aura`),
// so every caller reads it now. A `ValidTgts$` part the selector can't read is blamed on the parameter, like the
// player forms. Scripts are made-up cards unless a test says otherwise.

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts cardWith(const QStringList &types)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = types;
    return facts;
}

/// The reasons the support checker gives one effect line.
QStringList reasons(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, nullptr, {}, false);
}

/// Every reason the support checker gives a made-up face: its vetoed static/replacement lines and its abilities.
QStringList faceReasons(const char *lines)
{
    const QString text = QStringLiteral("Name:Test Probe\nManaCost:1\nTypes:Artifact\n") + QString::fromLatin1(lines);
    const CardScript script = CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("parse")};
    }
    const FaceSupport support = checkSupport(script.faces[0]);
    QStringList all = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        all << ability.reasons;
    }
    return all;
}
} // namespace

TEST(T6SelSpellBase, SpellBaseIsReadWithoutAStackAwareCaller)
{
    // Every caller reads it: the plain form and the property forms.
    EXPECT_TRUE(ValidSelector::parse(QStringLiteral("Spell")).isSupported());
    EXPECT_TRUE(ValidSelector::parse(QStringLiteral("Spell.Blue")).isSupported());
    EXPECT_TRUE(ValidSelector::parse(QStringLiteral("Spell.!Aura")).isSupported());
}

TEST(T6SelSpellBase, SpellBaseMatchesACardSpellOnTheStack)
{
    const ValidSelector spell = ValidSelector::parse(QStringLiteral("Spell"));
    CardFacts stackCard = cardWith({QStringLiteral("Artifact")});
    stackCard.onStackZone = true;
    EXPECT_EQ(spell.matches(stackCard), Match::Yes);
    // An ability token on the stack is not a spell, and neither is an emblem.
    stackCard.abilityOnStack = true;
    EXPECT_EQ(spell.matches(stackCard), Match::No);
    CardFacts emblem;
    emblem.isEmblem = true;
    emblem.onStackZone = true;
    EXPECT_EQ(spell.matches(emblem), Match::No);
}

TEST(T6SelSpellBase, SpellBaseAwayFromTheStackIsAnInstantOrSorceryCard)
{
    const ValidSelector spell = ValidSelector::parse(QStringLiteral("Spell"));
    // In a library, hand or graveyard Forge writes `Spell` for an instant or sorcery card.
    EXPECT_EQ(spell.matches(cardWith({QStringLiteral("Instant")})), Match::Yes);
    EXPECT_EQ(spell.matches(cardWith({QStringLiteral("Sorcery")})), Match::Yes);
    EXPECT_EQ(spell.matches(cardWith({QStringLiteral("Creature")})), Match::No);
    EXPECT_EQ(spell.matches(cardWith({QStringLiteral("Land")})), Match::No);
    // No readable type line: the card may still be one.
    CardFacts noScript;
    noScript.typesKnown = false;
    EXPECT_EQ(spell.matches(noScript), Match::Unknown);
}

TEST(T6SelSpellBase, SpellBaseKeepsItsProperties)
{
    const ValidSelector notAura = ValidSelector::parse(QStringLiteral("Spell.!Aura"));
    EXPECT_EQ(notAura.matches(cardWith({QStringLiteral("Instant")})), Match::Yes);
    EXPECT_EQ(notAura.matches(cardWith({QStringLiteral("Sorcery")})), Match::Yes);
    EXPECT_EQ(notAura.matches(cardWith({QStringLiteral("Enchantment"), QStringLiteral("Aura")})), Match::No);
}

TEST(T6SelSpellBase, TargetSpecBlamesTheValidTgtsParameter)
{
    // A card-selector part the reader refuses is named with the parameter that sent it, never bare.
    EXPECT_EQ(TargetSpec::parse(QStringLiteral("Creature.Unreadable")).unsupported,
              QStringList{QStringLiteral("ValidTgts.Unreadable")});
    const TargetSpec ability = TargetSpec::parse(QStringLiteral("Creature.!Frobnicated"));
    EXPECT_FALSE(ability.isSupported());
    EXPECT_EQ(ability.unsupported, QStringList{QStringLiteral("ValidTgts.!Frobnicated")});
    // The player forms keep their own single reason (the whole form, not just its property).
    // `Player.!CardOwner` is enforced now (Crown of Doom); a property the target reader can't judge is still named.
    const TargetSpec notOwner = TargetSpec::parse(QStringLiteral("Player.!CardOwner"));
    EXPECT_TRUE(notOwner.isSupported());
    EXPECT_TRUE(notOwner.notCardOwner);
    // `Player.LostLifeThisTurn` is read from the turn history now; the opponent form isn't.
    EXPECT_TRUE(TargetSpec::parse(QStringLiteral("Player.LostLifeThisTurn")).isSupported());
    EXPECT_EQ(TargetSpec::parse(QStringLiteral("Opponent.LostLifeThisTurn")).unsupported,
              QStringList{QStringLiteral("ValidTgts.Opponent.LostLifeThisTurn")});
    EXPECT_EQ(TargetSpec::parse(QStringLiteral("Player.Bogus")).unsupported,
              QStringList{QStringLiteral("ValidTgts.Player.Bogus")});
}

TEST(T6SelSpellBase, SpellTargetIsACardTarget)
{
    const TargetSpec spec = TargetSpec::parse(QStringLiteral("Spell"));
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.hasCards);
    EXPECT_EQ(spec.cardTerms, QStringList{QStringLiteral("Spell")});
    // On the stack it is a spell; a creature card in a hand is not.
    CardFacts stackCard = cardWith({QStringLiteral("Creature")});
    stackCard.onStackZone = true;
    EXPECT_EQ(spec.cards.matches(stackCard), Match::Yes);
    EXPECT_EQ(spec.cards.matches(cardWith({QStringLiteral("Creature")})), Match::No);
}

TEST(T6SelSpellBase, CounterTargetTypeReadsACardTypeAsASpellKind)
{
    // Spider-Sense: `TargetType$ Instant,Sorcery,Triggered` counters an instant or sorcery spell, or a triggered
    // ability. A card word is a spell kind narrowed by that card type.
    const CounterKinds kinds = CounterKinds::parse(QStringLiteral("Instant,Sorcery,Triggered"));
    EXPECT_TRUE(kinds.isSupported()) << kinds.unsupported.join(',').toStdString();
    EXPECT_TRUE(kinds.spell);
    EXPECT_TRUE(kinds.triggered);
    ASSERT_EQ(kinds.terms.size(), 3);
    EXPECT_TRUE(kinds.terms[0].hasSelector);
    EXPECT_EQ(kinds.terms[0].selector.matches(cardWith({QStringLiteral("Instant")})), Match::Yes);
    EXPECT_EQ(kinds.terms[0].selector.matches(cardWith({QStringLiteral("Creature")})), Match::No);
    // A word no selector reads is still refused.
    EXPECT_FALSE(CounterKinds::parse(QStringLiteral("Spell.Frobnicated")).isSupported());
}

TEST(T6SelSpellBase, CardShapesReadSpell)
{
    // Explore the Vastlands: DigMultiple reveals a land and/or an instant or sorcery card from a library.
    EXPECT_TRUE(reasons("DB$ DigMultiple | Defined$ Player | DigNum$ 5 | Optional$ True | ChangeValid$ "
                        "Land,Spell.!Aura")
                    .isEmpty());
    // Surrak, Elusive Hunter: "this spell can't be countered".
    EXPECT_TRUE(faceReasons("R:Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen\n").isEmpty());
    // Goblin Artisans: `ValidTarget$ Spell` is read, and so is the named ability source (#3757).
    const QStringList artisans =
        faceReasons("T:Mode$ BecomesTarget | ValidSource$ Activated.Creature+Other+namedGoblin Artisans | ValidTarget$ "
                    "Spell | Execute$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ You\n");
    EXPECT_FALSE(artisans.contains(QStringLiteral("valid:Spell"))) << artisans.join(',').toStdString();
    EXPECT_FALSE(artisans.join(',').contains(QStringLiteral("trigger-valid:ValidSource.")))
        << artisans.join(',').toStdString();
    // An artifact-spell target is an ordinary target.
    EXPECT_TRUE(
        reasons("DB$ FlipCoin | Cost$ T | TgtZone$ Stack | TargetType$ Spell | ValidTgts$ Artifact.YouCtrl").isEmpty());
}
