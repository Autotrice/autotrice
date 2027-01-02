// T5B-REPL-MOVED-CHAINS: `Event$ Moved` lines whose ReplaceWith$ body is a ChangeZone plus a follow-up link
// (Effect, DelayedTrigger, GainLife, PutCounter, self-exile) and stack-origin redirects. Made-up cards only
// (Forge's syntax, no real card scripts).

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
    return parts.join(QLatin1Char(' '));
}
} // namespace

TEST(T5ReplMovedChains, ExileThenGainLifeRunsTheFollowUp)
{
    // The Darkness Crystal: "if a nontoken creature an opponent controls would die, exile it and you gain 2 life".
    const ReplacementSpec s =
        parseLine("Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
                  "Card.Creature+!token+OppCtrl | ReplaceWith$ Exile",
                  "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard | "
                  "SubAbility$ DBGainLife",
                  {{"DBGainLife", "DB$ GainLife | LifeAmount$ 2"}});
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << why(s).toStdString();
    EXPECT_TRUE(s.moveBody().supported()) << why(s).toStdString();
    EXPECT_EQ(s.moveBody().followUpSvar, "DBGainLife");
}

TEST(T5ReplMovedChains, ExileThenPutCounterRunsTheFollowUp)
{
    // A move that exiles the card and then puts a counter on it: the follow-up link is planned beside the move.
    const ReplacementSpec s =
        parseLine("Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
                  "Creature | ReplaceWith$ Exile",
                  "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard | SubAbility$ "
                  "DBPutCounter",
                  {{"DBPutCounter", "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | CounterNum$ 1"}});
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << why(s).toStdString();
    EXPECT_EQ(s.moveBody().followUpSvar, "DBPutCounter");
}

TEST(T5ReplMovedChains, ExileThenEffectRunsTheFollowUp)
{
    // A card leaving a library for exile, with an Effect remembering it: the Effect follow-up is planned.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ValidCard$ Card.OppOwn | Origin$ Library | ReplaceWith$ RepExile | ActiveZones$ Battlefield",
        "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard | SubAbility$ "
        "DBEffect",
        {{"DBEffect", "DB$ Effect | Duration$ Permanent | StaticAbilities$ MayPlay | RememberObjects$ ReplacedCard | "
                      "ForgetOnMoved$ Exile"},
         {"MayPlay", "Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
                     "MayPlayIgnoreColor$ True"}});
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << why(s).toStdString();
    EXPECT_EQ(s.moveBody().followUpSvar, "DBEffect");
}

TEST(T5ReplMovedChains, SearchOnlyLineIsReadAsAFoundCardLine)
{
    // Opposition Agent's line is about a card found while searching. The move verdict is told when a move is a
    // search's, so the line is read and carries the flag (it never matches a move whose caller did not set it).
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ValidCard$ Card.OppOwn | FoundSearchingLibrary$ True | Origin$ Library | ReplaceWith$ "
        "RepExile | ActiveZones$ Battlefield",
        "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard | SubAbility$ "
        "DBEffect",
        {{"DBEffect", "DB$ Effect | Duration$ Permanent | StaticAbilities$ MayPlay | RememberObjects$ ReplacedCard | "
                      "ForgetOnMoved$ Exile"},
         {"MayPlay", "Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
                     "MayPlayIgnoreColor$ True"}});
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << why(s).toStdString();
    EXPECT_TRUE(s.moveBody().foundSearching);
    EXPECT_TRUE(s.moveBody().ownerFilterOpponent);
}

TEST(T5ReplMovedChains, LineWithoutTheFlagIsNotAFoundCardLine)
{
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ValidCard$ Card.OppOwn | Origin$ Library | ReplaceWith$ RepExile | ActiveZones$ Battlefield",
        "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << why(s).toStdString();
    EXPECT_FALSE(s.moveBody().foundSearching);
}

TEST(T5ReplMovedChains, UnreadFoundFlagValuesStayManual)
{
    const char *body = "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard";
    EXPECT_EQ(parseLine("Event$ Moved | ValidCard$ Card.OppOwn | FoundSearchingLibrary$ False | Origin$ Library | "
                        "ReplaceWith$ RepExile | ActiveZones$ Battlefield",
                        body)
                  .kind,
              ReplacementSpec::Unsupported);
    // The flag only means something for a card leaving a library.
    EXPECT_EQ(parseLine("Event$ Moved | ValidCard$ Card.OppOwn | FoundSearchingLibrary$ True | Origin$ Graveyard | "
                        "ReplaceWith$ RepExile | ActiveZones$ Battlefield",
                        body)
                  .kind,
              ReplacementSpec::Unsupported);
}

TEST(T5ReplMovedChains, ExileThenDelayedTriggerRunsTheFollowUp)
{
    // Cosmic Intervention: exile the permanent, return it at the beginning of the next end step. #2547: the returning
    // ChangeZone moves a plain remembered card out of its listed origin (Exile), which the zone reader now reads.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ValidCard$ Permanent.YouCtrl | Origin$ Battlefield | Destination$ Graveyard | ReplaceWith$ "
        "Exile",
        "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ All | Destination$ Exile | SubAbility$ DBDelayTrigger",
        {{"DBDelayTrigger",
          "DB$ DelayedTrigger | RememberObjects$ ReplacedCard | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn "
          "| TriggerDescription$ Return it to the battlefield."},
         {"TrigReturn",
          "DB$ ChangeZone | Defined$ DelayTriggerRemembered | Origin$ Exile | Destination$ Battlefield"}});
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << why(s).toStdString();
    EXPECT_TRUE(s.moveBody().supported()) << why(s).toStdString();
    EXPECT_EQ(s.moveBody().followUpSvar, "DBDelayTrigger");
}

TEST(T5ReplMovedChains, ExileThenSelfExileStaysManual)
{
    // An Effect that exiles a card and then exiles itself. The follow-up is planned by the ChangeZone handler, which
    // can't move a card out of the command zone except onto the battlefield, so the line stays manual (#2298).
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ValidCard$ Card.IsRemembered | Origin$ Stack | Destination$ Graveyard | ReplaceWith$ DBExile",
        "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile | SubAbility$ ExileSelf",
        {{"ExileSelf", "DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self"}});
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported) << why(s).toStdString();
    EXPECT_TRUE(why(s).contains(QStringLiteral("zone:ChangeZone.Origin.Command"))) << why(s).toStdString();
}

TEST(T5ReplMovedChains, EffectHostedRememberedSpellWithExiledWithSourceStaysManual)
{
    // Rod of Absorption: the Effect remembers the spell and exiles it with the Effect's source. The exiled-with
    // record and `Fizzle$ False` are not read at a move yet, so the line stays manual.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ValidCard$ Card.IsRemembered | Origin$ Stack | Destination$ Graveyard | Fizzle$ False | "
        "ReplaceWith$ DBExile",
        "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile | ExiledWithEffectSource$ True | "
        "SubAbility$ ExileSelf",
        {{"ExileSelf", "DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self"}});
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported) << why(s).toStdString();
}

TEST(T5ReplMovedChains, RememberedSpellFromTheStackIsARedirect)
{
    // The remembered spell leaving the stack to a graveyard is redirected by the Effect holding the line.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ValidCard$ Card.IsRemembered | Origin$ Stack | Destination$ Graveyard | ReplaceWith$ DBExile",
        "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile");
    EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect) << why(s).toStdString();
    EXPECT_EQ(s.redirect().newDestination, "Exile");
}

TEST(T5ReplMovedChains, DiesReturnsToHandThenEffectIsRead)
{
    // Firestorm Phoenix: instead of dying the card returns to its owner's hand, and an Effect keeps it revealed and
    // unplayable for a turn.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
        "Card.Self | ReplaceWith$ ToHand",
        "DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ ReplacedCard | SubAbility$ DBEffect",
        {{"DBEffect",
          "DB$ Effect | RememberObjects$ ReplacedCard | Duration$ UntilYourNextTurn | StaticAbilities$ CantBeCast"},
         {"CantBeCast", "Mode$ CantBeCast | ValidCard$ Card.IsRemembered | Caster$ You"}});
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << why(s).toStdString();
    EXPECT_EQ(s.moveBody().newDestination, "Hand");
    EXPECT_EQ(s.moveBody().followUpSvar, "DBEffect");
}

TEST(T5ReplMovedChains, GainLifeFollowUpWithAnUnreadAmountStaysManual)
{
    // A follow-up whose amount the server can't work out keeps the whole line manual.
    const ReplacementSpec s =
        parseLine("Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
                  "Card.Creature+!token+OppCtrl | ReplaceWith$ Exile",
                  "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard | "
                  "SubAbility$ DBGainLife",
                  {{"DBGainLife", "DB$ GainLife | LifeAmount$ BOGUS"}});
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported) << why(s).toStdString();
}

TEST(T5ReplMovedChains, SpellCastThroughTheSourceIsRead)
{
    // Eelectrocute / Glimpse the Cosmos: `Card.CastSa Spell.MayPlaySource` names a spell cast through this
    // card's own play permission. The server keeps which permissions let a spell be cast and compares them at the move
    // (#3006).
    const ReplacementSpec s =
        parseLine("Event$ Moved | ValidLKI$ Card.CastSa Spell.MayPlaySource | Origin$ Stack | Destination$ Graveyard | "
                  "ReplaceWith$ MoveExile",
                  "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << why(s).toStdString();
    EXPECT_TRUE(s.moveBody().supported()) << why(s).toStdString();
    EXPECT_TRUE(s.moveBody().castMayPlay);
    EXPECT_EQ(s.moveBody().newDestination, QLatin1String("Exile"));
}
