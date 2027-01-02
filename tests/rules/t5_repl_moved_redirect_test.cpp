// T5B-REPL-MOVED-REDIRECT: `Event$ Moved` lines whose ReplaceWith$ body is a single
// `DB$ ChangeZone | Defined$ ReplacedCard` redirect, plus the `Layer$ CantHappen` move restriction.
// Made-up cards only (Forge's syntax, no real card scripts).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec
parseLine(const QString &line, const QString &body = QString(), const QMap<QString, QString> &extraSvars = {})
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    const QString name = f.replacements[0].param(QStringLiteral("ReplaceWith")).trimmed();
    if (!body.isEmpty()) {
        f.svars.insert(name.isEmpty() ? QStringLiteral("X") : name, body);
    }
    for (auto it = extraSvars.cbegin(); it != extraSvars.cend(); ++it) {
        f.svars.insert(it.key(), it.value());
    }
    return ReplacementSpec::parse(f, f.replacements[0]);
}

QString why(const ReplacementSpec &s)
{
    QStringList parts;
    parts << QStringLiteral("kind=%1").arg(int(s.kind)) << QStringLiteral("label=%1").arg(s.label);
    if (!s.moveBody().reasons.isEmpty()) {
        parts << QStringLiteral("moveBody=%1").arg(s.moveBody().reasons.join(QLatin1Char(',')));
    }
    if (!s.redirect().reasons.isEmpty()) {
        parts << QStringLiteral("redirect=%1").arg(s.redirect().reasons.join(QLatin1Char(',')));
    }
    if (!s.prevention().reasons.isEmpty()) {
        parts << QStringLiteral("prevention=%1").arg(s.prevention().reasons.join(QLatin1Char(',')));
    }
    return parts.join(QLatin1Char(' '));
}
} // namespace

TEST(T5ReplMovedRedirect, DamagedByDyingCreatureIsExiled)
{
    // Frostwielder / Incendiary Oracle / Kumano: "if a creature dealt damage by CARDNAME would die, exile it".
    const ReplacementSpec s =
        parseLine("Event$ Moved | ValidLKI$ Creature.DamagedBy | Destination$ Graveyard | ActiveZones$ Battlefield | "
                  "ReplaceWith$ DBExile",
                  "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Battlefield | Destination$ Exile");
    EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect) << why(s).toStdString();
    EXPECT_TRUE(s.redirect().validCard.isSupported());
    EXPECT_TRUE(s.redirect().validCard.readsDamagedBy());
    EXPECT_EQ(s.redirect().newDestination, "Exile");
}

TEST(T5ReplMovedRedirect, DamagedByRememberedSource)
{
    // Runesword: the Effect remembers the creature it pumped; victims damaged by it are exiled.
    const ReplacementSpec s =
        parseLine("Event$ Moved | ValidLKI$ Creature.DamagedBy Remembered | Destination$ Graveyard | ReplaceWith$ "
                  "RuneswordExile",
                  "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Battlefield | Destination$ Exile");
    EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect) << why(s).toStdString();
    EXPECT_TRUE(s.redirect().validCard.isSupported());
    EXPECT_TRUE(s.redirect().validCard.readsDamagedBy());
}

TEST(T5ReplMovedRedirect, EnteringCreatureIsExiledInstead)
{
    // Containment Priest: "if a nontoken creature would enter and it wasn't cast, exile it instead".
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ActiveZones$ Battlefield | Destination$ Battlefield | ValidCard$ Creature.!token+!wasCast | "
        "ReplaceWith$ Exile",
        "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << why(s).toStdString();
    EXPECT_EQ(s.moveBody().newDestination, "Exile");
}

TEST(T5ReplMovedRedirect, EffectHeldEnteringExileLineIsRead)
{
    // Hallowed Moonlight / Mistcaller: the Effect sits in the command zone.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ActiveZones$ Command | Destination$ Battlefield | ValidCard$ Creature.!wasCast | ReplaceWith$ "
        "DBExile",
        "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << why(s).toStdString();
}

TEST(T5ReplMovedRedirect, DiscardedToLibraryIsAnOptionalRedirect)
{
    // Library of Leng: no Destination$; the line replaces a discard into the graveyard with the library top.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.YouCtrl | Discard$ True | EffectOnly$ True | "
        "ReplaceWith$ DiscardToLibrary | Optional$ True",
        "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Library | NoShuffle$ True | Defined$ ReplacedCard");
    EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect) << why(s).toStdString();
    EXPECT_TRUE(s.redirect().optional);
    EXPECT_TRUE(s.redirect().effectDiscardOnly);
    EXPECT_EQ(s.redirect().newDestination, "Library");
    // It is a discard replacement only: another move of a card you control is untouched.
    EXPECT_TRUE(s.matchesMove("Hand", "Graveyard"));
    EXPECT_FALSE(s.matchesMove("Battlefield", "Graveyard"));
    EXPECT_FALSE(s.matchesMove("Hand", "Exile"));
}

TEST(T5ReplMovedRedirect, CantHappenMovePrevention)
{
    // Kunoros / Grafdigger's Cage / Worms of the Earth: "cards in graveyards can't enter the battlefield".
    const ReplacementSpec s =
        parseLine("Event$ Moved | ActiveZones$ Battlefield | Origin$ Graveyard | Destination$ Battlefield | ValidLKI$ "
                  "Creature.Other | Prevent$ True | Layer$ CantHappen");
    EXPECT_EQ(s.kind, ReplacementSpec::MovePreventionLine) << why(s).toStdString();
    EXPECT_TRUE(s.movePrevention().present);
    EXPECT_TRUE(s.movePrevention().excludeHolder);
    EXPECT_TRUE(s.matchesMove("Graveyard", "Battlefield"));
    EXPECT_FALSE(s.matchesMove("Hand", "Battlefield"));
}

TEST(T5ReplMovedRedirect, CantHappenWithoutPreventStaysManual)
{
    const ReplacementSpec s =
        parseLine("Event$ Moved | ActiveZones$ Battlefield | Origin$ Graveyard | Destination$ Battlefield | ValidLKI$ "
                  "Creature.Other | Layer$ CantHappen");
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported) << why(s).toStdString();
}

TEST(T5ReplMovedRedirect, ExiledWithCountersIsRead)
{
    // The counters a card is exiled with are carried through a Moved redirect (T8-003).
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidLKI$ "
        "Creature.!token+OppCtrl | ReplaceWith$ DBExile",
        "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard | WithCountersType$ EGG | "
        "WithCountersAmount$ 3");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << why(s).toStdString();
    EXPECT_EQ(s.moveBody().counterType, "EGG");
    EXPECT_EQ(s.moveBody().counterAmount, 3);
}

TEST(T5ReplMovedRedirect, DiscardedToBattlefieldIsRead)
{
    // Loxodon Smiter / Nullhide Ferox / Obstinate Baloth / Wilt-Leaf Liege: an opponent's effect discard puts the card
    // onto the battlefield instead.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ActiveZones$ Hand | ValidCard$ Card.Self | ValidCause$ SpellAbility.OppCtrl | Discard$ True | "
        "EffectOnly$ True | ReplaceWith$ SurpriseETB",
        "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Hand | Destination$ Battlefield");
    EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect) << why(s).toStdString();
    EXPECT_TRUE(s.redirect().enterBattlefield);
    EXPECT_TRUE(s.redirect().activeInHand);
    EXPECT_TRUE(s.redirect().opponentCauseOnly);
    EXPECT_TRUE(s.redirect().counterType.isEmpty());
    // Only a discard into the graveyard: a hand-to-exile move is untouched.
    EXPECT_TRUE(s.matchesMove("Hand", "Graveyard"));
    EXPECT_FALSE(s.matchesMove("Hand", "Exile"));
    EXPECT_FALSE(s.matchesMove("Battlefield", "Graveyard"));
}

TEST(T5ReplMovedRedirect, DodecapodEntersWithTwoCounters)
{
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ActiveZones$ Hand | ValidCard$ Card.Self | ValidCause$ SpellAbility.OppCtrl | Discard$ True | "
        "EffectOnly$ True | ReplaceWith$ SurpriseETB",
        "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Hand | Destination$ Battlefield | WithCountersType$ P1P1 | "
        "WithCountersAmount$ 2");
    EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect) << why(s).toStdString();
    EXPECT_EQ(s.redirect().counterType, "P1P1");
    EXPECT_EQ(s.redirect().counterAmount, 2);
}

TEST(T5ReplMovedRedirect, DiscardedToBattlefieldStaysManualOutsideTheOwnHandLine)
{
    // Any cause, a cost discard, or a global line: not the card's own opponent-caused effect discard.
    const QString body = "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Hand | Destination$ Battlefield";
    EXPECT_EQ(parseLine("Event$ Moved | ActiveZones$ Hand | ValidCard$ Card.Self | Discard$ True | EffectOnly$ True | "
                        "ReplaceWith$ X",
                        body)
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parseLine("Event$ Moved | ActiveZones$ Hand | ValidCard$ Card.Self | ValidCause$ SpellAbility.OppCtrl | "
                        "ReplaceWith$ X | Destination$ Graveyard",
                        body)
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parseLine("Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.Self | ValidCause$ "
                        "SpellAbility.OppCtrl | Discard$ True | EffectOnly$ True | ReplaceWith$ X",
                        body)
                  .kind,
              ReplacementSpec::Unsupported);
}

TEST(T5ReplMovedRedirect, GraveyardToLibraryReadsTheEnchantedOwnersCards)
{
    // Wheel of Sun and Moon: `OwnedBy Player.EnchantedBy` is a selector the rules read now (the owner is the
    // player the Aura enchants), so the redirect body is automated.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Card.!token+OwnedBy "
        "Player.EnchantedBy | ReplaceWith$ Reveal",
        "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Library | Defined$ ReplacedCard | LibraryPosition$ "
        "-1 | Reveal$ True | Shuffle$ False");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << why(s).toStdString();
    EXPECT_TRUE(s.moveBody().validCard.isSupported());
}

TEST(T5ReplMovedRedirect, StackSpellExiledWithSourceStaysManual)
{
    // Rod of Absorption: `Fizzle$ False` and the exiled-with-source link are not read yet.
    const ReplacementSpec s =
        parseLine("Event$ Moved | ValidCard$ Card.IsRemembered | Origin$ Stack | Destination$ Graveyard | Fizzle$ "
                  "False | ReplaceWith$ DBExile",
                  "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile | "
                  "ExiledWithEffectSource$ True | SubAbility$ ExileSelf",
                  {{"ExileSelf", "DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self"}});
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported) << why(s).toStdString();
}

TEST(T5ReplMovedRedirect, EnteringUnderYourControlStaysManual)
{
    // Gather Specimens: entering under another player's control needs the enter path, not a zone redirect.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | Destination$ Battlefield | ValidCard$ Creature.OppCtrl | ReplaceWith$ ETBYourCtrl | Layer$ "
        "Control",
        "DB$ ChangeZone | Origin$ All | Destination$ Battlefield | Defined$ ReplacedCard | GainControl$ True");
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported) << why(s).toStdString();
}

TEST(T5ReplMovedRedirect, EnteringTappedAndAttackingStaysManual)
{
    // Kira Nerys: enters tapped and attacking, which a plain ChangeZone redirect does not carry.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ActiveZones$ Battlefield | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
        "ReplaceWith$ MoveToBattlefield | IsPresent$ Creature.attacking+YouCtrl",
        "DB$ ChangeZone | Origin$ All | Destination$ Battlefield | Defined$ ReplacedCard | Tapped$ True | Attacking$ "
        "True");
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported) << why(s).toStdString();
}
