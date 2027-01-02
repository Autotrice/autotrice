#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const QString &line, const QString &svar = {})
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    if (!svar.isEmpty()) {
        f.svars.insert("Redir", svar);
    }
    return f;
}

ReplacementSpec parse(const CardFace &f)
{
    return ReplacementSpec::parse(f, f.replacements[0]);
}

/// A supported redirect is the GraveyardRedirect kind (applied by the server's replacement layer); anything the
/// parser described but could not support stays Unsupported and manual.
void expectStillManual(const ReplacementSpec &s)
{
    if (s.redirect().supported()) {
        EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect);
        EXPECT_TRUE(s.isApplied());
    } else {
        EXPECT_EQ(s.kind, ReplacementSpec::Unsupported);
        EXPECT_FALSE(s.isApplied());
    }
    EXPECT_FALSE(s.isInert());
}

const char *kSelf = "Event$ Moved | ValidCard$ Card.Self | Destination$ Graveyard | ReplaceWith$ Redir";
} // namespace

TEST(ReplacementRedirect, SelfDiesToExile)
{
    const CardFace f =
        face(kSelf, "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard");
    const ReplacementSpec s = parse(f);
    expectStillManual(s);
    EXPECT_TRUE(s.redirect().present);
    EXPECT_TRUE(s.redirect().selfOnly);
    EXPECT_EQ(s.redirect().newDestination, "Exile");
    EXPECT_TRUE(s.redirect().supported()) << s.redirect().reasons.join(",").toStdString();
    EXPECT_EQ(s.label, "Moved.Redir");
    EXPECT_EQ(s.reason(), "replacement:Moved.Redir");
    EXPECT_EQ(s.events, int(ReplacementSpec::MoveEvent));
    EXPECT_TRUE(s.selfOnly);
}

TEST(ReplacementRedirect, SelfDiesToHandAndLibrary)
{
    const ReplacementSpec hand = parse(face(kSelf, "DB$ ChangeZone | Destination$ Hand | Defined$ ReplacedCard"));
    expectStillManual(hand);
    EXPECT_TRUE(hand.redirect().supported());
    EXPECT_EQ(hand.redirect().newDestination, "Hand");

    const ReplacementSpec top = parse(face(kSelf, "DB$ ChangeZone | Destination$ Library | Defined$ ReplacedCard"));
    expectStillManual(top);
    EXPECT_TRUE(top.redirect().supported());
    EXPECT_EQ(top.redirect().newDestination, "Library");
    EXPECT_EQ(top.redirect().libraryPosition, 0);

    const ReplacementSpec bottom =
        parse(face(kSelf, "DB$ ChangeZone | Destination$ Library | LibraryPosition$ -1 | Defined$ ReplacedCard"));
    expectStillManual(bottom);
    EXPECT_TRUE(bottom.redirect().supported());
    EXPECT_EQ(bottom.redirect().libraryPosition, -1);

    const ReplacementSpec odd =
        parse(face(kSelf, "DB$ ChangeZone | Destination$ Library | LibraryPosition$ 3 | Defined$ ReplacedCard"));
    EXPECT_TRUE(odd.redirect().present);
    EXPECT_FALSE(odd.redirect().supported());
}

TEST(ReplacementRedirect, GlobalGraveyardToExile)
{
    const CardFace f =
        face("Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Card | ReplaceWith$ Redir",
             "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard");
    const ReplacementSpec s = parse(f);
    expectStillManual(s);
    EXPECT_TRUE(s.redirect().present);
    EXPECT_FALSE(s.redirect().selfOnly);
    EXPECT_FALSE(s.redirect().ownerFilterOpponent);
    EXPECT_TRUE(s.redirect().validCard.isSupported());
    EXPECT_TRUE(s.redirect().supported()) << s.redirect().reasons.join(",").toStdString();

    const CardFace graveyardZone =
        face("Event$ Moved | ActiveZones$ Graveyard | Destination$ Graveyard | ValidCard$ Card | ReplaceWith$ Redir",
             "DB$ ChangeZone | Destination$ Exile | Defined$ ReplacedCard");
    EXPECT_FALSE(parse(graveyardZone).redirect().supported());

    const CardFace plain = face("Event$ Moved | Destination$ Graveyard | ValidCard$ Card | ReplaceWith$ Redir",
                                "DB$ ChangeZone | Destination$ Exile | Defined$ ReplacedCard");
    const ReplacementSpec p = parse(plain);
    expectStillManual(p);
    EXPECT_TRUE(p.redirect().supported());
    EXPECT_EQ(p.redirect().validCard.matches(CardFacts{}), Match::Yes);
}

TEST(ReplacementRedirect, OpponentOnlyVariant)
{
    const CardFace f = face("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.OppOwn | ReplaceWith$ Redir",
                            "DB$ ChangeZone | Destination$ Exile | Defined$ ReplacedCard");
    const ReplacementSpec s = parse(f);
    expectStillManual(s);
    EXPECT_TRUE(s.redirect().present);
    EXPECT_TRUE(s.redirect().ownerFilterOpponent);
    EXPECT_TRUE(s.redirect().supported());
    CardFacts mine;
    mine.ownerKnown = true;
    mine.youOwn = true;
    EXPECT_EQ(s.redirect().validCard.matches(mine), Match::No);
    mine.youOwn = false;
    EXPECT_EQ(s.redirect().validCard.matches(mine), Match::Yes);

    // Leyline of the Void's `!token` is now evaluated by ValidSelector.
    const CardFace leyline =
        face("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.!token+OppOwn | ReplaceWith$ Redir",
             "DB$ ChangeZone | Destination$ Exile | Defined$ ReplacedCard");
    const ReplacementSpec l = parse(leyline);
    expectStillManual(l);
    EXPECT_TRUE(l.redirect().ownerFilterOpponent);
    EXPECT_TRUE(l.redirect().supported());
    CardFacts oppCard;
    oppCard.ownerKnown = true;
    oppCard.youOwn = false;
    oppCard.tokenKnown = true;
    oppCard.isToken = false;
    EXPECT_EQ(l.redirect().validCard.matches(oppCard), Match::Yes);
    oppCard.isToken = true;
    EXPECT_EQ(l.redirect().validCard.matches(oppCard), Match::No);

    // Color properties are supported; unknown selector properties stay manual.
    const CardFace colored =
        face("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.Green+OppOwn | ReplaceWith$ Redir",
             "DB$ ChangeZone | Destination$ Exile | Defined$ ReplacedCard");
    const ReplacementSpec c = parse(colored);
    EXPECT_TRUE(c.redirect().ownerFilterOpponent);
    EXPECT_TRUE(c.redirect().supported());

    const CardFace oddProp =
        face("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.nonPurple+OppOwn | ReplaceWith$ Redir",
             "DB$ ChangeZone | Destination$ Exile | Defined$ ReplacedCard");
    const ReplacementSpec o = parse(oddProp);
    expectStillManual(o);
    EXPECT_TRUE(o.redirect().ownerFilterOpponent);
    EXPECT_FALSE(o.redirect().supported());
}

TEST(ReplacementRedirect, ExtrasGoIntoReasons)
{
    const QString body = "DB$ ChangeZone | Destination$ Exile | Defined$ ReplacedCard";
    const ReplacementSpec cond = parse(face(QString(kSelf) + " | ConditionPresent$ Card.Self+counters_GE1_P1P1", body));
    expectStillManual(cond);
    EXPECT_TRUE(cond.redirect().present);
    EXPECT_FALSE(cond.redirect().supported());
    EXPECT_TRUE(cond.redirect().reasons.contains("param.ConditionPresent"));

    const ReplacementSpec optional = parse(face(QString(kSelf) + " | Optional$ True", body));
    EXPECT_FALSE(optional.redirect().supported());
    EXPECT_TRUE(optional.redirect().reasons.contains("param.Optional"));

    const ReplacementSpec lki = parse(face(QString(kSelf) + " | ValidLKI$ Creature.counters_GE1_P1P1", body));
    EXPECT_FALSE(lki.redirect().supported());
    EXPECT_TRUE(lki.redirect().reasons.contains("param.ValidLKI"));

    const ReplacementSpec shuffle =
        parse(face(kSelf, "DB$ ChangeZone | Destination$ Library | Defined$ ReplacedCard | Shuffle$ True"));
    EXPECT_TRUE(shuffle.redirect().present);
    EXPECT_FALSE(shuffle.redirect().supported());
    EXPECT_TRUE(shuffle.redirect().reasons.contains("body.Shuffle"));

    const ReplacementSpec battlefield =
        parse(face(kSelf, "DB$ ChangeZone | Destination$ Battlefield | Defined$ ReplacedCard"));
    EXPECT_FALSE(battlefield.redirect().supported());
    EXPECT_TRUE(battlefield.redirect().reasons.contains("destination.Battlefield"));

    const ReplacementSpec colour =
        parse(face("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.Red | ReplaceWith$ Redir", body));
    EXPECT_TRUE(colour.redirect().present);
    EXPECT_TRUE(colour.redirect().supported());

    const ReplacementSpec oddSelector =
        parse(face("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.nonPurple | ReplaceWith$ Redir", body));
    EXPECT_TRUE(oddSelector.redirect().present);
    EXPECT_FALSE(oddSelector.redirect().supported());
    expectStillManual(oddSelector);
}

TEST(ReplacementRedirect, OtherLinesHaveNoRedirect)
{
    const CardFace tapped = face("Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ Redir",
                                 "DB$ Tap | Defined$ Self | ETB$ True");
    const ReplacementSpec t = parse(tapped);
    EXPECT_FALSE(t.redirect().present);
    EXPECT_EQ(t.kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_TRUE(t.isApplied());

    // A battlefield-destination ChangeZone is not a graveyard redirect. The plain exile body is read as a
    // MoveBodyLine (Containment Priest), but not about the entering card itself (nothing applies that one); a body
    // payload the move verdict does not model (face-down) stays manual too.
    const ReplacementSpec bfExile =
        parse(face("Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ Redir",
                   "DB$ ChangeZone | Destination$ Exile | Defined$ ReplacedCard"));
    EXPECT_FALSE(bfExile.redirect().present);
    expectStillManual(bfExile);
    const ReplacementSpec bf =
        parse(face("Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ Redir",
                   "DB$ ChangeZone | Destination$ Exile | Defined$ ReplacedCard | FaceDown$ True"));
    EXPECT_FALSE(bf.redirect().present);
    expectStillManual(bf);

    const ReplacementSpec damage = parse(face("Event$ DamageDone | ValidTarget$ Card.Self | Prevent$ True"));
    EXPECT_FALSE(damage.redirect().present);
    EXPECT_EQ(damage.kind, ReplacementSpec::DamagePrevention); // Applied, not manual
    EXPECT_TRUE(damage.isApplied());

    const ReplacementSpec noBody = parse(face(kSelf));
    EXPECT_FALSE(noBody.redirect().present);
    expectStillManual(noBody);

    const ReplacementSpec otherDefined = parse(face(kSelf, "DB$ ChangeZone | Destination$ Exile | Defined$ Self"));
    EXPECT_FALSE(otherDefined.redirect().present);

    EXPECT_FALSE(ReplacementSpec::parse(CardFace(), ScriptAbility()).redirect().present);
}

TEST(ReplacementUntap, AddSVarIsIgnored)
{
    const ReplacementSpec s = parse(face("Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Creature.EnchantedBy | "
                                         "ValidStepTurnToController$ You | Layer$ CantHappen | AddSVar$ Hint"));
    EXPECT_EQ(s.kind, ReplacementSpec::UntapPrevention);
}

TEST(ReplacementRedirect, ExistingFieldsUnchanged)
{
    const CardFace f =
        face("Event$ Moved | ValidCard$ Card.Self | Origin$ Battlefield | Destination$ Graveyard | ReplaceWith$ Redir",
             "DB$ ChangeZone | Destination$ Exile | Defined$ ReplacedCard");
    const ReplacementSpec s = parse(f);
    expectStillManual(s);
    EXPECT_EQ(s.event, "Moved");
    EXPECT_EQ(s.label, "Moved.Redir");
    EXPECT_EQ(s.events, int(ReplacementSpec::MoveEvent));
    EXPECT_EQ(s.origins, QStringList{"Battlefield"});
    EXPECT_EQ(s.destinations, QStringList{"Graveyard"});
    EXPECT_TRUE(s.redirect().supported());
    EXPECT_TRUE(s.matchesMove("Battlefield", "Graveyard"));
    EXPECT_FALSE(s.matchesMove("Battlefield", "Exile"));
    EXPECT_FALSE(s.matchesMove("Hand", "Graveyard"));
    EXPECT_TRUE(s.matchesMove(QString(), "Graveyard"));
}

TEST(ReplacementEnterTapped, ConditionalAndPayLifeModes)
{
    const QString rLine =
        "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
        "ReplaceWith$ LandTapped";

    // Checkland / fastland / slowland: ConditionPresent$ + ConditionCompare$.
    {
        CardFace f;
        f.replacements.append(ScriptAbility::parse(rLine));
        f.svars.insert("LandTapped",
                       "DB$ Tap | Defined$ Self | ETB$ True | ConditionPresent$ Island.YouCtrl,Swamp.YouCtrl | "
                       "ConditionCompare$ EQ0");
        const ReplacementSpec s = parse(f);
        EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersTapped);
        EXPECT_EQ(s.enterTapped().mode, ReplacementSpec::EnterTapped::ConditionPresent);
        EXPECT_TRUE(s.enterTapped().selector.isSupported());
        EXPECT_EQ(s.enterTapped().compare.op, ConditionCompare::EQ);
        EXPECT_EQ(s.enterTapped().compare.value, 0);
    }

    // Crowdland: PlayerCountOpponents$Amount.
    {
        CardFace f;
        f.replacements.append(ScriptAbility::parse(rLine));
        f.svars.insert(
            "LandTapped",
            "DB$ Tap | Defined$ Self | ETB$ True | ConditionCheckSVar$ ETBCheck | ConditionSVarCompare$ LT2");
        f.svars.insert("ETBCheck", "PlayerCountOpponents$Amount");
        const ReplacementSpec s = parse(f);
        EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersTapped);
        EXPECT_EQ(s.enterTapped().mode, ReplacementSpec::EnterTapped::ConditionOpponents);
        EXPECT_EQ(s.enterTapped().compare.op, ConditionCompare::LT);
        EXPECT_EQ(s.enterTapped().compare.value, 2);
    }

    // Lowest life total land: PlayerCountPlayers$LowestLifeTotal.
    {
        CardFace f;
        f.replacements.append(ScriptAbility::parse(rLine));
        f.svars.insert("LandTapped",
                       "DB$ Tap | Defined$ Self | ETB$ True | ConditionCheckSVar$ X | ConditionSVarCompare$ GT13");
        f.svars.insert("X", "PlayerCountPlayers$LowestLifeTotal");
        const ReplacementSpec s = parse(f);
        EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersTapped);
        EXPECT_EQ(s.enterTapped().mode, ReplacementSpec::EnterTapped::ConditionLowestLife);
        EXPECT_EQ(s.enterTapped().compare.op, ConditionCompare::GT);
        EXPECT_EQ(s.enterTapped().compare.value, 13);
    }

    // Shockland / bolt-land MDFC: UnlessCost$ PayLife<N> | UnlessPayer$ You.
    {
        CardFace f;
        f.replacements.append(ScriptAbility::parse(rLine));
        f.svars.insert("LandTapped",
                       "DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You | "
                       "StackDescription$ enters tapped.");
        const ReplacementSpec s = parse(f);
        EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersTapped);
        EXPECT_EQ(s.enterTapped().mode, ReplacementSpec::EnterTapped::UnlessPayLife);
        EXPECT_EQ(s.enterTapped().payLife, 2);
    }

    // SNARL: UnlessCost$ Reveal<1/Type;Type/description>.
    {
        CardFace f;
        f.replacements.append(ScriptAbility::parse(rLine));
        f.svars.insert("LandTapped",
                       "DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ Reveal<1/Plains;Swamp/Plains or "
                       "Swamp> | UnlessPayer$ You | StackDescription$ enters tapped.");
        const ReplacementSpec s = parse(f);
        EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersTapped);
        EXPECT_EQ(s.enterTapped().mode, ReplacementSpec::EnterTapped::UnlessReveal);
        CardFacts swamp;
        swamp.typesKnown = true;
        swamp.types = {"Basic", "Land", "Swamp"};
        EXPECT_EQ(s.enterTapped().selector.matches(swamp), Match::Yes);
        swamp.types = {"Basic", "Land", "Island"};
        EXPECT_EQ(s.enterTapped().selector.matches(swamp), Match::No);
    }

    // Unsupported variants stay manual.
    {
        CardFace reveal;
        reveal.replacements.append(ScriptAbility::parse(rLine));
        // Behold<1/Type> is the reveal-or-control question; beholding more than one card is not read.
        reveal.svars.insert("LandTapped",
                            "DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ Behold<2/Island> | UnlessPayer$ You");
        EXPECT_EQ(parse(reveal).kind, ReplacementSpec::Unsupported);

        CardFace badPayer;
        badPayer.replacements.append(ScriptAbility::parse(rLine));
        badPayer.svars.insert("LandTapped",
                              "DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ Opponent");
        EXPECT_EQ(parse(badPayer).kind, ReplacementSpec::Unsupported);

        CardFace unknownSvar;
        unknownSvar.replacements.append(ScriptAbility::parse(rLine));
        unknownSvar.svars.insert(
            "LandTapped", "DB$ Tap | Defined$ Self | ETB$ True | ConditionCheckSVar$ X | ConditionSVarCompare$ LT1");
        unknownSvar.svars.insert("X", "Count$ValidHand Card.YouOwn");
        EXPECT_EQ(parse(unknownSvar).kind, ReplacementSpec::Unsupported);
    }
}

namespace
{
ReplacementSpec counterLine(const QString &line, const QString &amountSvar, const QString &svarBody = {})
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    f.svars.insert("Rep",
                   QStringLiteral("DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ ") +
                       amountSvar);
    if (!svarBody.isEmpty()) {
        f.svars.insert("X", svarBody);
    }
    return ReplacementSpec::parse(f, f.replacements[0]);
}
const char *kCounters =
    "Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
    "ValidCounterType$ P1P1 | ReplaceWith$ Rep | Description$ x";
} // namespace

TEST(ReplacementCounterAmount, PlusOneDoubleAndOneFewer)
{
    ReplacementSpec s = counterLine(kCounters, "X", "ReplaceCount$CounterNum/Plus.1");
    EXPECT_EQ(s.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_TRUE(s.isApplied());
    EXPECT_EQ(s.events, int(ReplacementSpec::AddCounterEvent));
    EXPECT_EQ(s.counterAmount().apply(2), 3);
    EXPECT_EQ(s.filters().counterType, "P1P1");
    s = counterLine(kCounters, "ReplaceCount$CounterNum/Twice");
    EXPECT_EQ(s.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_EQ(s.counterAmount().apply(3), 6);
    s = counterLine(kCounters, "X", "ReplaceCount$CounterNum/Minus.1");
    EXPECT_EQ(s.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_EQ(s.counterAmount().apply(1), 0);
    EXPECT_EQ(s.counterAmount().apply(0), 0);
}

TEST(ReplacementCounterAmount, UnreadableLinesStayManual)
{
    // an amount the layer does not read (three times), other players' counters and the Command zone
    EXPECT_EQ(counterLine(kCounters, "ReplaceCount$CounterNum/Thrice").kind, ReplacementSpec::Unsupported);
    // automated: half, rounded down (Vorinclex, Halving Season).
    const ReplacementSpec half = counterLine(kCounters, "ReplaceCount$CounterNum/HalfDown");
    EXPECT_EQ(half.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_EQ(half.counterAmount().apply(5), 2);
    EXPECT_EQ(counterLine("Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ValidCounterType$ "
                          "P1P1 | ReplaceWith$ Rep",
                          "ReplaceCount$CounterNum/Twice")
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(counterLine("Event$ AddCounter | ActiveZones$ Command | ValidCard$ Permanent.inZoneBattlefield | "
                          "ValidCounterType$ P1P1 | "
                          "ReplaceWith$ Rep",
                          "ReplaceCount$CounterNum/Twice")
                  .kind,
              ReplacementSpec::Unsupported);
}

TEST(ReplacementCounterAmount, YourTeamIsYouAndNoTypeMeansEveryKind)
{
    // Pir, Imaginative Rascal (real script lines). No teams in commander-rules: YourTeamCtrl reads as
    // YouCtrl.
    CardFace f;
    f.replacements.append(ScriptAbility::parse(
        "Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YourTeamCtrl+inZoneBattlefield | "
        "ReplaceWith$ AddOneMoreCounters | Description$ x"));
    f.svars.insert("AddOneMoreCounters", "DB$ ReplaceCounter | ChooseCounter$ True | Amount$ X");
    f.svars.insert("X", "ReplaceCount$CounterNum/Plus.1");
    const ReplacementSpec s = ReplacementSpec::parse(f, f.replacements[0]);
    EXPECT_EQ(s.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_TRUE(s.filters().counterType.isEmpty());
    EXPECT_EQ(s.counterAmount().apply(1), 2);
    EXPECT_TRUE(s.filters().validCard.isSupported());
}

namespace
{
ReplacementSpec oneMoreLine(const QString &line)
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    f.svars.insert("AddOneMoreCounters", "DB$ ReplaceCounter | ChooseCounter$ True | Amount$ X");
    f.svars.insert("X", "ReplaceCount$CounterNum/Plus.1");
    return ReplacementSpec::parse(f, f.replacements[0]);
}
} // namespace

TEST(ReplacementCounterAmount, SourceYouAndPlayerYouLines)
{
    // Real lines. Doc Samson, Super Psychiatrist: counters you put on your permanents.
    ReplacementSpec s =
        oneMoreLine("Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ You | "
                    "ValidObject$ Permanent.YouCtrl+inZoneBattlefield | ReplaceWith$ AddOneMoreCounters");
    EXPECT_EQ(s.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_EQ(s.filters().sources, QStringList{"You"});
    EXPECT_TRUE(s.filters().cards);
    EXPECT_TRUE(s.filters().players.isEmpty());
    // Lae'zel, Vlaakith's Champion: your creatures and planeswalkers, and you.
    s = oneMoreLine("Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ You | ValidObject$ "
                    "Creature.YouCtrl+inZoneBattlefield,Planeswalker.YouCtrl+inZoneBattlefield,You | "
                    "ReplaceWith$ AddOneMoreCounters");
    EXPECT_EQ(s.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_EQ(s.filters().sources, QStringList{"You"});
    EXPECT_TRUE(s.filters().cards);
    EXPECT_EQ(s.filters().players, QStringList{"You"});
    EXPECT_TRUE(s.filters().validCard.isSupported());
    // Winding Constrictor: any player's counters on your artifacts and creatures; and counters on you.
    s = oneMoreLine(
        "Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ "
        "Artifact.YouCtrl+inZoneBattlefield,Creature.YouCtrl+inZoneBattlefield | ReplaceWith$ AddOneMoreCounters");
    EXPECT_EQ(s.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_TRUE(s.filters().sources.isEmpty());
    s = oneMoreLine(
        "Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ AddOneMoreCounters");
    EXPECT_EQ(s.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_EQ(s.filters().players, QStringList{"You"});
    EXPECT_FALSE(s.filters().cards);
    EXPECT_EQ(s.counterAmount().apply(1), 2);

    // ValidSource$ Opponent is read too (Vorinclex, Halving Season): the server passes who puts the counters.
    s = oneMoreLine("Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ Opponent | "
                    "ValidCard$ Permanent.YouCtrl+inZoneBattlefield | ReplaceWith$ AddOneMoreCounters");
    EXPECT_EQ(s.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_EQ(s.filters().sources, QStringList{"Opponent"});

    // Sources and players the layer doesn't read stay manual.
    EXPECT_EQ(oneMoreLine("Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ Card.Creature | "
                          "ValidCard$ Permanent.YouCtrl+inZoneBattlefield | ReplaceWith$ AddOneMoreCounters")
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(oneMoreLine("Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl | "
                          "ValidPlayer$ You | ReplaceWith$ AddOneMoreCounters")
                  .kind,
              ReplacementSpec::Unsupported);
}

TEST(ReplacementUntapPrevent, UntapLinesOnPermanents)
{
    const ReplacementSpec aura =
        parse(face("Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Creature.EnchantedBy | "
                   "ValidStepTurnToController$ You | Layer$ CantHappen | Description$ x"));
    EXPECT_EQ(aura.kind, ReplacementSpec::UntapPrevention);
    EXPECT_TRUE(aura.isApplied());
    CardFacts enchanted;
    enchanted.typesKnown = true;
    enchanted.types = {"Creature"};
    EXPECT_EQ(aura.untapBlock().validCard.matches(enchanted), Match::No);
    enchanted.sourceAttachedTo = true;
    EXPECT_EQ(aura.untapBlock().validCard.matches(enchanted), Match::Yes);

    // The plain self line keeps its own kind.
    EXPECT_EQ(
        parse(face("Event$ Untap | ValidCard$ Card.Self | ValidStepTurnToController$ You | Layer$ CantHappen")).kind,
        ReplacementSpec::SelfDoesntUntap);
    // A line that replaces the untap with something else, an unreadable selector or the Command zone stays manual.
    EXPECT_EQ(parse(face("Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Permanent.counters_GE1_WIND | "
                         "ValidStepTurnToController$ You | ReplaceWith$ RepRemoveCounter"))
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(face("Event$ Untap | ActiveZones$ Command | ValidCard$ Permanent.ChosenCtrl | "
                         "ValidStepTurnToController$ You | Layer$ CantHappen"))
                  .kind,
              ReplacementSpec::Unsupported);
}

TEST(ReplacementUntapPrevent, DamagePreventionDamageParams2Shapes)
{
    const ReplacementSpec lancer = parse(face(
        "Event$ DamageDone | Prevent$ True | ValidSource$ Creature.inZoneBattlefield | ValidTarget$ Creature.Self"));
    EXPECT_EQ(lancer.kind, ReplacementSpec::DamagePrevention);
    const ReplacementSpec field =
        parse(face("Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ You | "
                   "ValidSource$ Card.YouDontCtrl,Emblem.YouDontCtrl"));
    EXPECT_EQ(field.kind, ReplacementSpec::DamagePrevention);
    const ReplacementSpec giant = parse(face(
        "Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ Card.Self | DamageAmount$ LE3"));
    EXPECT_EQ(giant.kind, ReplacementSpec::DamagePrevention);
    EXPECT_EQ(giant.prevention().amountOp, QStringLiteral("LE"));
    EXPECT_EQ(giant.prevention().amountN, 3);
    EXPECT_FALSE(giant.prevention().supported()); // an Effect's line does not read the amount
    const ReplacementSpec sanctuary = parse(
        face("Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ You | PlayerTurn$ True"));
    EXPECT_EQ(sanctuary.kind, ReplacementSpec::DamagePrevention);
    EXPECT_TRUE(sanctuary.prevention().playerTurn);
    const ReplacementSpec armor = parse(face("Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | "
                                             "ValidTarget$ Creature.EnchantedBy | ValidSource$ Card.ChosenColor"));
    EXPECT_EQ(armor.kind, ReplacementSpec::DamagePrevention);
    // Stays manual: an emblem alone, and a condition the server does not read.
    EXPECT_EQ(parse(face("Event$ DamageDone | Prevent$ True | ValidTarget$ You | PlayerTurn$ False")).kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(face("Event$ DamageDone | Prevent$ True | ValidTarget$ Card.Self | DamageAmount$ LTX")).kind,
              ReplacementSpec::Unsupported);
}

TEST(ReplacementUntapPrevent, DamagePreventionOnPermanents)
{
    const ReplacementSpec desert =
        parse(face("Event$ DamageDone | Prevent$ True | ValidSource$ Desert | ValidTarget$ Creature.Self"));
    EXPECT_EQ(desert.kind, ReplacementSpec::DamagePrevention);
    EXPECT_TRUE(desert.prevention().permanentSupported());
    // automated: on an Effect's line `Self` is the Effect's holder card, which the server passes as the
    // line's holder, so the Effect form is read too.
    EXPECT_TRUE(desert.prevention().supported());

    const ReplacementSpec you = parse(
        face("Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ You | IsCombat$ False"));
    EXPECT_EQ(you.kind, ReplacementSpec::DamagePrevention);
    EXPECT_TRUE(you.prevention().nonCombatOnly);
    EXPECT_TRUE(you.prevention().targetYou);

    // Conditional or unreadable shields stay manual.
    for (const char *line :
         {"Event$ DamageDone | Prevent$ True | ValidTarget$ Card.Self | PlayerTurn$ False",
          "Event$ DamageDone | ActiveZones$ Graveyard | Prevent$ True | ValidTarget$ Creature.YouCtrl"}) {
        const ReplacementSpec s = parse(face(line));
        EXPECT_EQ(s.kind, ReplacementSpec::Unsupported) << line;
    }
    // automated (Command-zone holders).
    EXPECT_EQ(
        parse(face("Event$ DamageDone | ActiveZones$ Command | Prevent$ True | ValidTarget$ Creature.YouCtrl")).kind,
        ReplacementSpec::DamagePrevention);
    // An IsPresent$ gate on the shield's own permanent is read by the selector code now (it is no longer manual).
    const ReplacementSpec present = parse(face("Event$ DamageDone | Prevent$ True | ValidTarget$ Creature.Self | "
                                               "IsPresent$ Artifact.Creature+YouCtrl+attacking"));
    EXPECT_EQ(present.kind, ReplacementSpec::DamagePrevention);
}

TEST(ReplacementRedirect, ValidLkiNamesTheDyingCard)
{
    const char *exile = "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard";
    const CardFace opp =
        face("Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | "
             "ValidLKI$ Creature.OppCtrl | ReplaceWith$ Redir",
             exile);
    const ReplacementSpec s = parse(opp);
    EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect);
    EXPECT_TRUE(s.redirect().supported()) << s.redirect().reasons.join(",").toStdString();
    EXPECT_FALSE(s.redirect().selfOnly);

    // "Another creature" is the global line minus its holder: the server skips the holder.
    const CardFace other =
        face("Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | "
             "ValidLKI$ Creature.Other | ReplaceWith$ Redir",
             exile);
    EXPECT_EQ(parse(other).kind, ReplacementSpec::GraveyardRedirect);
    EXPECT_TRUE(parse(other).redirect().excludeHolder);

    // ValidCard$ and ValidLKI$ together are ambiguous.
    const CardFace both = face("Event$ Moved | Destination$ Graveyard | ValidCard$ Card | ValidLKI$ Card.Black | "
                               "ReplaceWith$ Redir",
                               exile);
    EXPECT_EQ(parse(both).kind, ReplacementSpec::Unsupported);
}

TEST(ReplacementUntapPrevent, ConditionalUntapAndRelationalSourceFilters)
{
    const QString untap = "Event$ Untap | ValidCard$ Creature.EnchantedBy | ValidStepTurnToController$ You | "
                          "Layer$ CantHappen | IsPresent$ Reflection.YouCtrl";
    const ReplacementSpec held = parse(face(untap + " | PresentCompare$ GE2"));
    EXPECT_EQ(held.kind, ReplacementSpec::UntapPrevention);
    EXPECT_TRUE(held.untapBlock().condition.hasPresence);
    EXPECT_EQ(held.untapBlock().condition.presentCompare.value, 2);
    EXPECT_EQ(parse(face(untap + " | PresentCompare$ Foo")).kind, ReplacementSpec::Unsupported);

    const QString prevent = "Event$ DamageDone | Prevent$ True | ValidSource$ ";
    const ReplacementSpec wall = parse(face(prevent + "Creature.blockedBySource | ValidTarget$ Creature.Self"));
    EXPECT_EQ(wall.kind, ReplacementSpec::DamagePrevention);
    EXPECT_TRUE(wall.prevention().blockedByHolder);
    EXPECT_FALSE(wall.prevention().supported()); // an Effect has no holder to be in combat
    EXPECT_TRUE(parse(face(prevent + "Card.YouDontCtrl,Emblem.YouDontCtrl")).prevention().supported());
    EXPECT_FALSE(parse(face(prevent + "You")).prevention().supported());
}

TEST(ReplacementEnterTapped, LiteralEntryCounters)
{
    const char *line = "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ Redir";
    CardFace f = face(line, "DB$ Tap | Defined$ Self | ETB$ True | SubAbility$ Put");
    f.svars.insert("Put", "DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ CHARGE | CounterNum$ 2");
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_EQ(s.enterTapped().counterType, "CHARGE");
    EXPECT_EQ(s.enterTapped().counterCount, 2);

    // Stun counters are entry counters too (the server applies the stun untap rule); computed amounts stay manual.
    f.svars.insert("Put", "DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ STUN | CounterNum$ 2");
    const ReplacementSpec stun = parse(f);
    EXPECT_EQ(stun.kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_EQ(stun.enterTapped().counterType, "STUN");
    f.svars.insert("Put", "DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ CHARGE | CounterNum$ X");
    expectStillManual(parse(f));
}

namespace
{
ReplacementSpec doubler(const QString &line)
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line + " | ReplaceWith$ DmgTwice"));
    f.svars.insert("DmgTwice", "DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X");
    f.svars.insert("X", "ReplaceCount$DamageAmount/Twice");
    return parse(f);
}
} // namespace

TEST(ReplacementDamageDoublers, HellbentDoublerIsAPermanentLine)
{
    const ReplacementSpec anthem = doubler("Event$ DamageDone | ActiveZones$ Battlefield | "
                                           "ValidSource$ Card.YouCtrl,Emblem.YouCtrl | ValidTarget$ Permanent,Player | "
                                           "Hellbent$ True");
    EXPECT_EQ(anthem.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_TRUE(anthem.damageAmount().filter.hellbent);
    EXPECT_EQ(anthem.damageAmount().mode, ReplacementSpec::DamageAmount::Double);
    const ReplacementSpec bad = doubler("Event$ DamageDone | ActiveZones$ Battlefield | Hellbent$ False");
    EXPECT_NE(bad.kind, ReplacementSpec::DamageAmountLine);
}

TEST(ReplacementDamageDoublers, EnchantedPlayerAndChosenPlayerLinesAreRead)
{
    // The player an Aura enchants is read (Curse of Bloodletting).
    EXPECT_EQ(doubler("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player.EnchantedBy").kind,
              ReplacementSpec::DamageAmountLine);
    // The player the permanent's controller chose is read (Sawhorn Nemesis).
    const ReplacementSpec chosen =
        doubler("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Permanent.ChosenCtrl,Player.Chosen");
    EXPECT_EQ(chosen.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_TRUE(chosen.damageAmount().filter.targetChosenPlayer);
    EXPECT_TRUE(chosen.damageAmount().filter.targetChosenCtrl);
}

// RunChain side field on Draw lines with a `ReplaceWith$ <DB$>` body.
namespace
{
CardFace drawFace(const QString &line, const QString &body = QStringLiteral("DB$ MadeUpApi | Defined$ You"))
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    f.svars.insert("Body", body);
    f.svars.insert("Next", "DB$ MadeUpApi | Defined$ You");
    return f;
}
} // namespace

TEST(ReplacementRunChain, PlainDrawLineFillsField)
{
    const CardFace f = drawFace("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body | "
                                "Description$ made up");
    const ReplacementSpec s = parse(f);
    ASSERT_TRUE(s.runChain() != nullptr);
    EXPECT_EQ(s.runChain()->svar, "Body");
    EXPECT_EQ(s.runChain()->body.api, "MadeUpApi");
    EXPECT_FALSE(s.runChain()->optional);
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(s.label, "Draw.MadeUpApi");
    EXPECT_FALSE(s.isApplied());
    EXPECT_FALSE(s.bodySupported(f)); // the allow-list starts empty
}

TEST(ReplacementRunChain, OptionalAndDrawCardsAndEmptyLibraryTriple)
{
    const ReplacementSpec s = parse(drawFace("Event$ DrawCards | ActiveZones$ Battlefield | ValidPlayer$ You | "
                                             "Optional$ True | OptionalDecider$ You | Number$ GE2 | Hellbent$ True | "
                                             "ValidCause$ Card | ActivePhases$ Draw | PlayerTurn$ True | "
                                             "IsPresent$ Card.YouOwn | PresentZone$ Library | PresentCompare$ EQ0 | "
                                             "ReplaceWith$ Body"));
    ASSERT_TRUE(s.runChain() != nullptr);
    EXPECT_TRUE(s.runChain()->optional);
}

TEST(ReplacementRunChain, UnlistedParameterLeavesFieldEmpty)
{
    // Secondary$ is a listed text marker, so it does not belong here.
    for (const char *extra :
         {"NotFirstCardInDrawStep$ False", "CheckSVar$ X", "ValidCard$ Card.Self", "ReplacementResult$ Updated"}) {
        const ReplacementSpec s = parse(drawFace(
            QStringLiteral("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body | ") + QString::fromLatin1(extra)));
        EXPECT_FALSE(s.runChain() != nullptr) << extra;
        EXPECT_EQ(s.kind, ReplacementSpec::Unsupported) << extra;
        EXPECT_EQ(s.label, "Draw.MadeUpApi") << extra;
    }
}

TEST(ReplacementRunChain, PartialOrWrongEmptyLibraryTripleLeavesFieldEmpty)
{
    EXPECT_FALSE(parse(drawFace("Event$ Draw | IsPresent$ Card.YouOwn | ReplaceWith$ Body")).runChain() != nullptr);
    EXPECT_FALSE(parse(drawFace("Event$ Draw | IsPresent$ Card.YouOwn | PresentZone$ Graveyard | "
                                "PresentCompare$ EQ0 | ReplaceWith$ Body"))
                     .runChain() != nullptr);
}

TEST(ReplacementRunChain, OtherEventsReadTheSharedBodyButStayUnsupported)
{
    // The shared reader reads any event's `ReplaceWith$` body; the event-keyed allow-list keeps it unsupported.
    const CardFace gainLife = drawFace("Event$ GainLife | ValidPlayer$ You | ReplaceWith$ Body");
    const ReplacementSpec other = parse(gainLife);
    ASSERT_TRUE(other.runChain() != nullptr);
    EXPECT_FALSE(other.bodySupported(gainLife));
    EXPECT_EQ(other.label, "GainLife.MadeUpApi");
    EXPECT_FALSE(parse(drawFace("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Missing")).runChain() != nullptr);
    EXPECT_FALSE(parse(drawFace("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body", "Not a DB ability")).runChain() !=
                 nullptr);
    EXPECT_FALSE(parse(drawFace("Event$ Draw | ValidPlayer$ You")).runChain() != nullptr);
}

// Only a draw (and a damage chain) has a path that runs a body. The same bodies on any other event would never
// run, so the line is vetoed and names the body.
TEST(ReplacementRunChain, ABodyOnAnEventThatRunsNoneStaysManual)
{
    const QList<QPair<QString, QString>> bodies = {
        {"WinsGame", "DB$ WinsGame"},
        {"Dig", "DB$ Dig | DigNum$ 3"},
        {"DigUntil", "DB$ DigUntil | Valid$ Card.Creature | FoundDestination$ Hand | RevealedDestination$ Library | "
                     "RevealedLibraryPosition$ -1"},
        {"GenericChoice", "DB$ GenericChoice | Choices$ Three,Four"},
    };
    const auto card = [](const QString &line, const QString &body) {
        CardFace f = drawFace(line, body);
        f.svars.insert("Three", "DB$ Dig | DigNum$ 3 | SpellDescription$ Three");
        f.svars.insert("Four", "DB$ Dig | DigNum$ 4 | SpellDescription$ Four");
        return f;
    };
    for (const auto &[api, body] : bodies) {
        const CardFace draw = card("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body", body);
        EXPECT_TRUE(parse(draw).bodySupported(draw)) << api.toStdString();
        for (const char *line : {"Event$ Moved | ValidCard$ Card.Self | Destination$ Graveyard | ReplaceWith$ Body",
                                 "Event$ Scry | ValidPlayer$ You | IsPresent$ Creature.YouCtrl | ReplaceWith$ Body",
                                 "Event$ Planeswalk | ValidPlayer$ You | ReplaceWith$ Body",
                                 "Event$ CreateToken | ValidPlayer$ You | Optional$ True | ReplaceWith$ Body"}) {
            const CardFace f = card(line, body);
            const ReplacementSpec s = parse(f);
            EXPECT_FALSE(s.bodySupported(f)) << line << api.toStdString();
            const FaceSupport support = checkSupport(f);
            EXPECT_TRUE(support.vetoed) << line << api.toStdString();
            EXPECT_EQ(support.vetoReasons, QStringList{QStringLiteral("replacement:%1.%2").arg(s.event, api)});
            EXPECT_FALSE(support.anythingAutomated(f)) << line << api.toStdString();
        }
    }
}

// A damage line whose chain the parser refused (here for its chosen source) has no other path.
TEST(ReplacementRunChain, ARefusedDamageChainStaysManual)
{
    const QString line = "Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | %1ReplaceWith$ Body";
    const QString body = "DB$ GainLife | Defined$ You | LifeAmount$ 1";
    const CardFace read = drawFace(line.arg(QString()), body);
    EXPECT_TRUE(parse(read).bodySupported(read));
    const CardFace refused = drawFace(line.arg("ValidSource$ Card.ChosenCardStrict | "), body);
    EXPECT_FALSE(parse(refused).bodySupported(refused));
    EXPECT_TRUE(checkSupport(refused).vetoed);
}

TEST(ReplacementRunChain, ExistingParserWinsAndFieldStaysEmpty)
{
    CardFace f;
    f.replacements.append(
        ScriptAbility::parse("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body"));
    f.svars.insert("Body", "DB$ Draw | Defined$ You | NumCards$ 2");
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::DrawAmountLine);
    EXPECT_FALSE(s.runChain() != nullptr);
}

TEST(ReplacementRunChain, BodySupportedWalksSubAbilityAndStopsOnCycles)
{
    CardFace f = drawFace("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body", "DB$ MadeUpApi | SubAbility$ Next");
    const ReplacementSpec s = parse(f);
    ASSERT_TRUE(s.runChain() != nullptr);
    EXPECT_FALSE(s.bodySupported(f));
    f.svars.insert("Next", "DB$ MadeUpApi | SubAbility$ Next");
    EXPECT_FALSE(s.bodySupported(f));
    EXPECT_FALSE(ReplacementSpec().bodySupported(f)); // no runChain
}

TEST(ReplacementRunChain, WinsGameBodyIsSupportedAndNotVetoed)
{
    for (const char *body : {"DB$ WinsGame | Defined$ You", "DB$ WinsGame", "DB$ WinsGame | Defined$ ReplacedPlayer"}) {
        CardFace f = drawFace("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.YouOwn | "
                              "PresentZone$ Library | PresentCompare$ EQ0 | ReplaceWith$ Body",
                              body);
        const ReplacementSpec s = parse(f);
        ASSERT_TRUE(s.runChain() != nullptr) << body;
        EXPECT_EQ(s.kind, ReplacementSpec::Unsupported) << body;
        EXPECT_TRUE(s.bodySupported(f)) << body;
        const FaceSupport support = checkSupport(f);
        EXPECT_FALSE(support.vetoed) << body;
        EXPECT_TRUE(support.anythingAutomated(f)) << body;
    }
}

TEST(ReplacementRunChain, OtherBodiesAndUnreadableWinsGameStayRefusedAndVeto)
{
    for (const char *body : {"DB$ MadeUpApi", "DB$ WinsGame | Defined$ MadeUpWord", "DB$ WinsGame | ValidTgts$ Player",
                             "DB$ WinsGame | Defined$ You | SubAbility$ Next"}) {
        CardFace f = drawFace("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body", body);
        f.svars.insert("Next", "DB$ MadeUpApi");
        const ReplacementSpec s = parse(f);
        EXPECT_FALSE(s.bodySupported(f)) << body;
        EXPECT_TRUE(checkSupport(f).vetoed) << body;
    }
    // LosesGame is one of the links a draw body may run (Out of the Tombs).
    const CardFace loses =
        drawFace("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body", "DB$ LosesGame | Defined$ You");
    EXPECT_TRUE(parse(loses).bodySupported(loses));
}

TEST(ReplacementRunChain, ReplacedPlayerIsOnlyReadableInsideABody)
{
    const ScriptAbility link = ScriptAbility::parse("DB$ WinsGame | Defined$ ReplacedPlayer");
    EXPECT_FALSE(checkAbilityLink(link).isEmpty());
    TriggerScope scope;
    scope.replacementBody = true;
    EXPECT_TRUE(checkAbilityLink(link, false, nullptr, scope).isEmpty());
}

namespace
{
CardFace gatedWinFace(const QString &winLine)
{
    CardFace f;
    f.svars.insert("Ult", "DB$ Draw | NumCards$ 7 | SubAbility$ WinGame");
    f.svars.insert("WinGame", winLine);
    f.svars.insert("X", "Count$ValidLibrary Card.YouOwn");
    f.svars.insert("Later", "DB$ Draw | NumCards$ X");
    f.abilities.append(
        ScriptAbility::parse("AB$ Draw | Cost$ SubCounter<8/LOYALTY> | Planeswalker$ True | NumCards$ 7 | "
                             "SubAbility$ WinGame"));
    return f;
}

bool abilityVetoed(const CardFace &f)
{
    const FaceSupport support = checkSupport(f);
    return support.abilities.isEmpty() || !support.abilities.first().supported;
}
} // namespace

// "draw seven, then if your library has no cards in it, you win" reads its gate when the step runs.
TEST(ReplacementRunChain, GatedWinsGameAfterADrawIsSupported)
{
    const CardFace f = gatedWinFace("DB$ WinsGame | Defined$ You | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0");
    EXPECT_FALSE(abilityVetoed(f));
    // "you may" beside the gate is asked too.
    EXPECT_FALSE(abilityVetoed(gatedWinFace("DB$ WinsGame | Defined$ You | Optional$ True | ConditionCheckSVar$ X | "
                                            "ConditionSVarCompare$ EQ0")));
}

TEST(ReplacementRunChain, GatedWinsGameWithUnreadableConditionStaysRefused)
{
    // The last one: an ungated link after the win whose amount is a count (a literal one would not) keeps the
    // optional gate from being read again after the draw.
    for (const char *line : {"DB$ WinsGame | Defined$ You | ConditionCheckSVar$ Missing | ConditionSVarCompare$ EQ0",
                             "DB$ WinsGame | Defined$ You | ConditionCheckSVar$ X | ConditionSVarCompare$ Nonsense",
                             "DB$ WinsGame | Defined$ You | Optional$ True | ConditionCheckSVar$ X | "
                             "ConditionSVarCompare$ EQ0 | SubAbility$ Later"}) {
        EXPECT_TRUE(abilityVetoed(gatedWinFace(QString::fromLatin1(line)))) << line;
    }
}

namespace
{
CardFace highestLifeWinFace(const QString &winLine,
                            const QString &tiedText = QStringLiteral("PlayerCountPlayers$TiedForHighestLife"))
{
    CardFace f;
    f.svars.insert("Win", winLine);
    f.svars.insert("X", "PlayerCountPlayers$HighestLifeTotal");
    f.svars.insert("NumHighest", tiedText);
    f.abilities.append(ScriptAbility::parse("SP$ WinsGame | Defined$ Player.lifeEQX | ConditionCheckSVar$ NumHighest | "
                                            "ConditionSVarCompare$ LT2"));
    return f;
}
} // namespace

// "the player with the highest life total wins; a tie wins nothing" reads both life counts from the board.
TEST(ReplacementRunChain, HighestLifeWinnerGatedByTieCountIsSupported)
{
    const CardFace f = highestLifeWinFace("unused");
    EXPECT_FALSE(abilityVetoed(f));
}

TEST(ReplacementRunChain, HighestLifeWinnerWithUnreadableTieCountStaysRefused)
{
    EXPECT_TRUE(abilityVetoed(highestLifeWinFace("unused", "PlayerCountPlayers$MadeUpCount")));
}

TEST(ReplacementRunChain, HighestAndTiedLifeCountsReadTheBoard)
{
    const QMap<QString, QString> svars{{"X", "PlayerCountPlayers$HighestLifeTotal"},
                                       {"T", "PlayerCountPlayers$TiedForHighestLife"}};
    const CountExpr highest = CountExpr::parseAmount("X", svars);
    const CountExpr tied = CountExpr::parseAmount("T", svars);
    ASSERT_TRUE(highest.isSupported());
    ASSERT_TRUE(tied.isSupported());
    BoardView board;
    EXPECT_EQ(highest.evaluate(board), std::nullopt);
    EXPECT_EQ(tied.evaluate(board), std::nullopt);
    board.highestLife = 31;
    board.tiedForHighestLife = 2;
    EXPECT_EQ(highest.evaluate(board), 31);
    EXPECT_EQ(tied.evaluate(board), 2);
}

TEST(ReplacementPreventChosen, EmblemWithExtraPropertiesIsRefused)
{
    auto chosen = [](const QString &source) {
        CardFace f;
        f.replacements.append(ScriptAbility::parse("Event$ DamageDone | ActiveZones$ Command | ValidTarget$ You | "
                                                   "PreventionEffect$ True | ReplaceWith$ Done | "
                                                   "ValidSource$ " +
                                                   source));
        f.svars.insert("Done", "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile");
        return ReplacementSpec::parse(f, f.replacements[0]);
    };
    const ReplacementSpec plain = chosen("Card.ChosenCardStrict,Emblem.ChosenCard");
    EXPECT_TRUE(plain.prevention().present);
    EXPECT_TRUE(plain.prevention().reasons.isEmpty()) << plain.prevention().reasons.join(",").toStdString();
    const ReplacementSpec narrowed = chosen("Emblem.ChosenCard+Red");
    EXPECT_TRUE(narrowed.prevention().present);
    EXPECT_FALSE(narrowed.prevention().reasons.isEmpty());
    EXPECT_FALSE(narrowed.prevention().supported());
}

// Dig bodies on a draw line.
TEST(ReplacementRunChain, DigBodiesAreSupportedAndNotVetoed)
{
    for (const char *body :
         {"DB$ Dig | DigNum$ 3 | Reveal$ True | ChangeNum$ All | ChangeValid$ Creature", "DB$ Dig | DigNum$ 3",
          "DB$ Dig | DigNum$ 3 | ChangeNum$ 1 | ChangeValid$ Card | DestinationZone2$ Graveyard | "
          "NoReveal$ True"}) {
        CardFace f = drawFace("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body", body);
        const ReplacementSpec s = parse(f);
        ASSERT_TRUE(s.runChain() != nullptr) << body;
        EXPECT_TRUE(s.bodySupported(f)) << body;
        const FaceSupport support = checkSupport(f);
        EXPECT_FALSE(support.vetoed) << body;
        EXPECT_TRUE(support.anythingAutomated(f)) << body;
    }
}

TEST(ReplacementRunChain, UnreadableDigBodiesStayRefused)
{
    for (const char *body :
         {"DB$ Dig | ChangeNum$ All", "DB$ Dig | DigNum$ 3 | DestinationZone2$ Exile",
          "DB$ Dig | DigNum$ 3 | ChangeNum$ Any", "DB$ Dig | DigNum$ 3 | Optional$ True",
          "DB$ Dig | DigNum$ 3 | DestinationZone$ Battlefield | Tapped$ True", "DB$ Dig | DigNum$ 3 | SubAbility$ Next",
          "DB$ Dig | DigNum$ 3 | ValidTgts$ Player", "DB$ Dig | DigNum$ 3 | RememberChanged$ True"}) {
        CardFace f = drawFace("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body", body);
        const ReplacementSpec s = parse(f);
        EXPECT_FALSE(s.bodySupported(f)) << body;
    }
    // automated: DestinationZone$ is read (the registry's Dig handler puts the picks onto the battlefield).
    CardFace bf = drawFace("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body",
                           "DB$ Dig | DigNum$ 3 | DestinationZone$ Battlefield");
    EXPECT_TRUE(parse(bf).bodySupported(bf));
}

// `Optional$ True` on a body line, and who decides.
TEST(ReplacementRunChain, OptionalDigBodyIsSupportedWithTheControllerAsDecider)
{
    const char *body = "DB$ Dig | DigNum$ 3 | ChangeNum$ All | ChangeValid$ Creature";
    for (const char *line :
         {"Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Optional$ True | ReplaceWith$ Body",
          "Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Optional$ True | "
          "OptionalDecider$ You | ReplaceWith$ Body"}) {
        CardFace f = drawFace(line, body);
        const ReplacementSpec s = parse(f);
        ASSERT_TRUE(s.runChain() != nullptr) << line;
        EXPECT_TRUE(s.runChain()->optional) << line;
        EXPECT_TRUE(s.bodySupported(f)) << line;
        EXPECT_FALSE(checkSupport(f).vetoed) << line;
    }
}

TEST(ReplacementRunChain, OtherOptionalDecidersStayRefused)
{
    const char *body = "DB$ Dig | DigNum$ 3 | ChangeNum$ All | ChangeValid$ Creature";
    for (const char *decider : {"Opponent", "Player", "TriggeredPlayer", "Targeted"}) {
        CardFace f = drawFace(QStringLiteral("Event$ Draw | ValidPlayer$ You | Optional$ True | OptionalDecider$ %1 | "
                                             "ReplaceWith$ Body")
                                  .arg(decider),
                              body);
        const ReplacementSpec s = parse(f);
        ASSERT_TRUE(s.runChain() != nullptr) << decider;
        EXPECT_EQ(s.runChain()->optionalDecider, decider);
        EXPECT_FALSE(s.bodySupported(f)) << decider;
    }
    // A decider without Optional$ is not something the server reads either.
    CardFace f = drawFace("Event$ Draw | ValidPlayer$ You | OptionalDecider$ You | ReplaceWith$ Body", body);
    EXPECT_FALSE(parse(f).bodySupported(f));
}

TEST(ReplacementRunChain, OptionalBodiesWithoutAHandlerStayRefused)
{
    // A Pump link is not one a draw body may run: the body stays refused.
    CardFace f = drawFace("Event$ Draw | ValidPlayer$ You | Optional$ True | ReplaceWith$ Body",
                          "DB$ Pump | Defined$ Self | NumAtt$ +1 | NumDef$ +1");
    EXPECT_FALSE(parse(f).bodySupported(f));
    // automated: an optional PutCounter on the permanent itself runs (DrawBodyTest.OptionalPutCounter*).
    CardFace counter = drawFace("Event$ Draw | ValidPlayer$ You | Optional$ True | ReplaceWith$ Body",
                                "DB$ PutCounter | Defined$ Self | CounterType$ STUDY | CounterNum$ 1");
    EXPECT_TRUE(parse(counter).bodySupported(counter));
}

// GenericChoice between supported branches (Abundance), DigUntil in the forms the server runs.
namespace
{
CardFace choiceFace(const QString &choice, const QString &a, const QString &b)
{
    CardFace f = drawFace("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Optional$ True | "
                          "ReplaceWith$ Body",
                          choice);
    f.svars.insert("A", a);
    f.svars.insert("B", b);
    return f;
}
const char *kUntilLand = "DB$ DigUntil | Valid$ Card.Land | ValidDescription$ land | FoundDestination$ Hand | "
                         "RevealedDestination$ Library | RevealedLibraryPosition$ -1 | SpellDescription$ Land";
const char *kUntilNonland = "DB$ DigUntil | Valid$ Card.nonLand | ValidDescription$ nonland | FoundDestination$ Hand | "
                            "RevealedDestination$ Library | RevealedLibraryPosition$ -1 | SpellDescription$ Nonland";
} // namespace

TEST(ReplacementRunChain, ChoiceBetweenDigUntilBranchesIsSupported)
{
    CardFace f = choiceFace("DB$ GenericChoice | Choices$ A,B | Defined$ You", kUntilLand, kUntilNonland);
    const ReplacementSpec s = parse(f);
    ASSERT_TRUE(s.runChain() != nullptr);
    EXPECT_TRUE(s.bodySupported(f));
    EXPECT_FALSE(checkSupport(f).vetoed);
    // Defined$ is optional.
    f.svars.insert("Body", "DB$ GenericChoice | Choices$ A,B");
    EXPECT_TRUE(parse(f).bodySupported(f));
}

TEST(ReplacementRunChain, DigUntilAloneIsSupportedInItsHandForm)
{
    CardFace f = drawFace("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body", kUntilLand);
    EXPECT_TRUE(parse(f).bodySupported(f));
}

TEST(ReplacementRunChain, ChoicesWithAnUnsupportedBranchOrShapeStayRefused)
{
    const char *choice = "DB$ GenericChoice | Choices$ A,B | Defined$ You";
    // A branch with no handler, a branch that is not a DigUntil in the supported form, and a branch that is missing.
    CardFace f = choiceFace(choice, kUntilLand, "DB$ MadeUpApi | Defined$ You | SpellDescription$ Other");
    EXPECT_FALSE(parse(f).bodySupported(f));
    f = choiceFace(choice, kUntilLand,
                   "DB$ DigUntil | Valid$ Card | FoundDestination$ Battlefield | RevealedDestination$ Library | "
                   "RevealedLibraryPosition$ -1 | SpellDescription$ Nonland");
    EXPECT_FALSE(parse(f).bodySupported(f));
    f = choiceFace(choice, kUntilLand,
                   "DB$ DigUntil | Valid$ Card | FoundDestination$ Hand | RevealedDestination$ Graveyard | "
                   "SpellDescription$ Nonland");
    EXPECT_FALSE(parse(f).bodySupported(f));
    f = choiceFace("DB$ GenericChoice | Choices$ A,Missing", kUntilLand, kUntilNonland);
    EXPECT_FALSE(parse(f).bodySupported(f));
    // Fewer than two choices, an unnamed branch description, another chooser, an unread key, a chained branch.
    f = choiceFace("DB$ GenericChoice | Choices$ A", kUntilLand, kUntilNonland);
    EXPECT_FALSE(parse(f).bodySupported(f));
    f = choiceFace(choice, kUntilLand,
                   "DB$ DigUntil | Valid$ Card.nonLand | FoundDestination$ Hand | RevealedDestination$ Library | "
                   "RevealedLibraryPosition$ -1");
    EXPECT_FALSE(parse(f).bodySupported(f));
    for (const char *odd :
         {"DB$ GenericChoice | Choices$ A,B | Defined$ Opponent", "DB$ GenericChoice | Choices$ A,B | AtRandom$ True",
          "DB$ GenericChoice | Choices$ A,B | ValidTgts$ Player",
          "DB$ GenericChoice | Choices$ A,B | SetChosenMode$ True",
          "DB$ GenericChoice | Choices$ A,B | SubAbility$ Next"}) {
        f = choiceFace(odd, kUntilLand, kUntilNonland);
        EXPECT_FALSE(parse(f).bodySupported(f)) << odd;
    }
    f = choiceFace(choice, kUntilLand, QString(kUntilNonland) + " | SubAbility$ Next");
    EXPECT_FALSE(parse(f).bodySupported(f));
    // A choice inside a choice.
    f = choiceFace(choice, kUntilLand, "DB$ GenericChoice | Choices$ A,B | SpellDescription$ Nested");
    EXPECT_FALSE(parse(f).bodySupported(f));
}

// A body that draws, by the replacing permanent's controller and/or the replaced player.
TEST(ReplacementRunChain, DrawBodiesForAnotherPlayerAreSupported)
{
    for (const char *body :
         {"DB$ Draw | Defined$ You | NumCards$ 1", "DB$ Draw | Defined$ You & ReplacedPlayer",
          "DB$ Draw | Defined$ ReplacedPlayer | NumCards$ 2", "DB$ Draw | NumCards$ ReplaceCount$Number/Plus.1"}) {
        CardFace f = drawFace("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Opponent | "
                              "NotFirstCardInDrawStep$ True | ReplaceWith$ Body",
                              body);
        const ReplacementSpec s = parse(f);
        ASSERT_TRUE(s.runChain() != nullptr) << body;
        EXPECT_TRUE(s.runChain()->notFirstInDrawStep) << body;
        EXPECT_TRUE(s.bodySupported(f)) << body;
        EXPECT_FALSE(checkSupport(f).vetoed) << body;
    }
    CardFace gated = drawFace("Event$ DrawCards | ActiveZones$ Battlefield | ValidPlayer$ Player.Opponent | "
                              "Number$ GE2 | ReplaceWith$ Body",
                              "DB$ Draw | Defined$ You & ReplacedPlayer");
    EXPECT_TRUE(parse(gated).bodySupported(gated));
}

TEST(ReplacementRunChain, HandSizeConditionIsReadForOneOrFewer)
{
    CardFace f = drawFace("Event$ DrawCards | ActiveZones$ Battlefield | ValidPlayer$ You | CheckSVar$ X | "
                          "SVarCompare$ LE1 | ReplaceWith$ Body",
                          "DB$ Draw | NumCards$ ReplaceCount$Number/Plus.1");
    f.svars.insert("X", "Count$ValidHand Card.YouOwn");
    ReplacementSpec s = parse(f);
    ASSERT_TRUE(s.runChain() != nullptr);
    EXPECT_EQ(s.runChain()->handMax, 1);
    EXPECT_TRUE(s.bodySupported(f));
    EXPECT_FALSE(checkSupport(f).vetoed);
    // Any other count or comparison is not read.
    f.svars.insert("X", "Count$ValidBattlefield Creature.YouCtrl");
    EXPECT_FALSE(parse(f).runChain() != nullptr);
    f.svars.insert("X", "Count$ValidHand Card.YouOwn");
    CardFace gt = drawFace("Event$ DrawCards | ValidPlayer$ You | CheckSVar$ X | SVarCompare$ GE3 | ReplaceWith$ Body",
                           "DB$ Draw | NumCards$ ReplaceCount$Number/Plus.1");
    gt.svars.insert("X", "Count$ValidHand Card.YouOwn");
    EXPECT_FALSE(parse(gt).runChain() != nullptr);
}

TEST(ReplacementRunChain, UnreadableDrawBodiesStayRefused)
{
    for (const char *body :
         {"DB$ Draw | Defined$ TriggeredPlayer", "DB$ Draw | Defined$ You | NumCards$ X",
          "DB$ Draw | Defined$ You | SubAbility$ Next", "DB$ Draw | Defined$ You | ValidTgts$ Player",
          "DB$ Draw | Defined$ You & You", "DB$ Draw | Defined$ You | UnlessCost$ 1",
          "DB$ Draw | NumCards$ ReplaceCount$Number/Times.2", "DB$ Draw | NumCards$ 1 | Optional$ True"}) {
        CardFace f =
            drawFace("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ Body", body);
        EXPECT_FALSE(parse(f).bodySupported(f)) << body;
    }
    // automated: a Draw link the fast draw body does not read runs link by link through the body planner
    // (an opponent word, Mandatory$, a zero count).
    for (const char *body :
         {"DB$ Draw | Defined$ Opponent", "DB$ Draw | Defined$ You | Mandatory$ True", "DB$ Draw | NumCards$ 0"}) {
        CardFace f =
            drawFace("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ Body", body);
        EXPECT_TRUE(parse(f).bodySupported(f)) << body;
    }
    // "May" draws are asked per draw by a handler; a draw body has none.
    CardFace opt =
        drawFace("Event$ Draw | ValidPlayer$ Opponent | Optional$ True | ReplaceWith$ Body", "DB$ Draw | Defined$ You");
    EXPECT_FALSE(parse(opt).bodySupported(opt));
    // Only the first link may draw; a draw after another link has no handler.
    CardFace later =
        drawFace("Event$ Draw | ValidPlayer$ You | ReplaceWith$ Body", "DB$ Dig | DigNum$ 1 | SubAbility$ Next");
    later.svars.insert("Next", "DB$ Draw | Defined$ You");
    EXPECT_FALSE(parse(later).bodySupported(later));
    // A Number$ other than GE2 is not read.
    CardFace number = drawFace("Event$ DrawCards | ValidPlayer$ Opponent | Number$ GE3 | ReplaceWith$ Body",
                               "DB$ Draw | Defined$ You");
    EXPECT_FALSE(parse(number).bodySupported(number));
}

// An enter-tapped line held by an Effect (no ActiveZones$) or active from the command zone.
TEST(ReplacementEnterTappedStructural, EffectHeldAndCommandZoneLines)
{
    const ReplacementSpec due =
        parse(face("Event$ Moved | ValidCard$ Permanent | Destination$ Battlefield | ReplaceWith$ Redir | "
                   "ReplacementResult$ Updated",
                   "DB$ Tap | ETB$ True | Defined$ ReplacedCard"));
    EXPECT_EQ(due.kind, ReplacementSpec::EntersTappedLine);
    EXPECT_TRUE(due.isApplied());
    EXPECT_TRUE(due.activeZones.isEmpty());
    rules::CardFacts creature;
    creature.typesKnown = true;
    creature.types = {"Creature"};
    EXPECT_EQ(due.entersTappedValid().matches(creature), Match::Yes);

    CardFace barn;
    barn.replacements.append(ScriptAbility::parse(
        "Event$ Moved | ValidCard$ Creature | Destination$ Battlefield | ReplaceWith$ Redir | ReplacementResult$ "
        "Updated | ActiveZones$ Command"));
    barn.svars.insert("Redir", "DB$ Tap | ETB$ True | Defined$ ReplacedCard");
    const ReplacementSpec command = ReplacementSpec::parse(barn, barn.replacements[0]);
    EXPECT_EQ(command.kind, ReplacementSpec::EntersTappedLine);
    EXPECT_EQ(command.activeZones, QStringList{"Command"});

    // ValidCause$ on a self enters-tapped line is read and judged from the move; a cause the server does not
    // track (MayPlaySource) is Unknown there, which keeps that move manual.
    const ReplacementSpec cause =
        parse(face("Event$ Moved | ValidCard$ Card.Self | ValidCause$ LandAbility.YouCtrl | Origin$ Hand | "
                   "Destination$ Battlefield | ReplaceWith$ Redir",
                   "DB$ Tap | Defined$ Self | ETB$ True"));
    EXPECT_EQ(cause.kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_EQ(cause.enterCauses(), QStringList{"LandAbility.YouCtrl"});
    EXPECT_EQ(ReplacementSpec::matchEnterCause({QStringLiteral("MayPlaySource")}, QStringLiteral("Hand"), true, true),
              Match::Unknown);
    // A line that still needs something the server does not read stays manual.
    const ReplacementSpec tail =
        parse(face("Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ Redir",
                   "DB$ Tap | ETB$ True | Defined$ ReplacedCard | SubAbility$ RemoveSelf"));
    EXPECT_EQ(tail.kind, ReplacementSpec::Unsupported);
    // With the self-exile tail defined, the line is understood and the Effect is used up once it applies.
    CardFace withTail;
    withTail.replacements.append(ScriptAbility::parse(
        "Event$ Moved | ValidCard$ Creature | Destination$ Battlefield | ReplaceWith$ Redir | ReplacementResult$ "
        "Updated"));
    withTail.svars.insert("Redir", "DB$ Tap | ETB$ True | Defined$ ReplacedCard | SubAbility$ RemoveSelf");
    withTail.svars.insert("RemoveSelf", "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile");
    const ReplacementSpec once = ReplacementSpec::parse(withTail, withTail.replacements[0]);
    EXPECT_EQ(once.kind, ReplacementSpec::EntersTappedLine);
    EXPECT_TRUE(once.entersTappedSelfExile());
    // A tail that does something else stays manual.
    withTail.svars.insert("RemoveSelf", "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Graveyard");
    EXPECT_EQ(ReplacementSpec::parse(withTail, withTail.replacements[0]).kind, ReplacementSpec::Unsupported);

    // An Effect may hold the line too (Edgar, Master Machinist; Loch Larent's boon): the server applies it.
    CardFace held;
    held.abilities.append(ScriptAbility::parse("SP$ Effect | ReplacementEffects$ ETBCreat"));
    held.svars.insert("ETBCreat", "Event$ Moved | ValidCard$ Creature.YouCtrl | Destination$ Battlefield | "
                                  "ReplaceWith$ Redir | ReplacementResult$ Updated");
    held.svars.insert("Redir", "DB$ Tap | ETB$ True | Defined$ ReplacedCard");
    const EffectStaticSpec heldSpec = EffectStaticSpec::parse(held.abilities[0], held.svars);
    EXPECT_TRUE(heldSpec.supported()) << heldSpec.reasons.join(",").toStdString();
    EXPECT_EQ(heldSpec.replacements, QStringList{"ETBCreat"});
}

// Counter bodies on entering, held by an Effect that remembers a card, is the card's own source, or just
// controls it, with amounts the count expressions read.
TEST(ReplacementEnterCounters, EffectHeldSubjectsAndComputedAmounts)
{
    auto counterFace = [](const QString &line, const QString &body, const QMap<QString, QString> &extra = {}) {
        CardFace f;
        f.replacements.append(ScriptAbility::parse(line));
        f.svars.insert("Rep", body);
        for (auto it = extra.begin(); it != extra.end(); ++it) {
            f.svars.insert(it.key(), it.value());
        }
        return ReplacementSpec::parse(f, f.replacements[0]);
    };
    const QString line = "Event$ Moved | ValidCard$ %1 | Destination$ Battlefield | ReplaceWith$ Rep | "
                         "ReplacementResult$ Updated";

    const ReplacementSpec remembered =
        counterFace(line.arg("Card.IsRemembered"),
                    "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | CounterNum$ X",
                    {{"X", "Count$ChosenNumber"}});
    EXPECT_EQ(remembered.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_TRUE(remembered.rememberedCounters().needsRemembered);
    EXPECT_FALSE(remembered.rememberedCounters().effectSource);
    EXPECT_EQ(remembered.rememberedCounters().counterExpr, "X");

    const ReplacementSpec source =
        counterFace(line.arg("Card.EffectSource"), "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | "
                                                   "ETB$ True | CounterNum$ 2 | SubAbility$ RemoveSelf");
    // The self-exile tail needs its SVar; without it the body is refused.
    EXPECT_EQ(source.kind, ReplacementSpec::Unsupported);

    CardFace withTail;
    withTail.replacements.append(ScriptAbility::parse(line.arg("Card.EffectSource")));
    withTail.svars.insert("Rep", "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | "
                                 "CounterNum$ 2 | SubAbility$ RemoveSelf");
    withTail.svars.insert("RemoveSelf", "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile");
    const ReplacementSpec held = ReplacementSpec::parse(withTail, withTail.replacements[0]);
    EXPECT_EQ(held.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_FALSE(held.rememberedCounters().needsRemembered);
    EXPECT_TRUE(held.rememberedCounters().effectSource);
    EXPECT_EQ(held.rememberedCounters().counterNum, 2);
    EXPECT_TRUE(held.rememberedCounters().afterSelfExile);

    const ReplacementSpec controls =
        counterFace(line.arg("Creature.YouCtrl"), "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | "
                                                  "ETB$ True | CounterNum$ 1");
    EXPECT_EQ(controls.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_FALSE(controls.rememberedCounters().needsRemembered);
    EXPECT_TRUE(controls.rememberedCounters().validCard.isSupported());

    // An amount only a spell's cost can give: the card's own line reads the creature its cast returned, which the
    // server records (t8_913d_web_slinging_returned_mv_test; with no record it refuses the whole enter by hand).
    const ReplacementSpec castAmount = counterFace(line.arg("Card.Self+wasCast"),
                                                   "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | "
                                                   "CounterNum$ X",
                                                   {{"X", "CastSA>Returned$CardManaCost"}});
    EXPECT_EQ(castAmount.kind, ReplacementSpec::SelfEntersWithCounters);
    EXPECT_TRUE(castAmount.rememberedCounters().counterReturnedMv);
    // On an Effect's line about another entering card, `CastSA` is the Effect host's cast: it stays manual.
    const ReplacementSpec heldCastAmount =
        counterFace(line.arg("Creature.YouCtrl"),
                    "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | CounterNum$ X",
                    {{"X", "CastSA>Returned$CardManaCost"}});
    EXPECT_EQ(heldCastAmount.kind, ReplacementSpec::Unsupported);
    // Other cost reads still stay manual.
    const ReplacementSpec otherCast = counterFace(line.arg("Card.Self+wasCast"),
                                                  "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | "
                                                  "CounterNum$ X",
                                                  {{"X", "CastSA>Collected$Amount"}});
    EXPECT_EQ(otherCast.kind, ReplacementSpec::Unsupported);

    // An Effect link holding the counter line (a literal amount) is automated whole.
    CardFace effect;
    effect.abilities.append(ScriptAbility::parse("SP$ Effect | ReplacementEffects$ ETBCreat"));
    effect.svars.insert("ETBCreat", "Event$ Moved | ValidCard$ Creature.YouCtrl | Destination$ Battlefield | "
                                    "ReplaceWith$ Rep | ReplacementResult$ Updated");
    effect.svars.insert("Rep", "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | "
                               "CounterNum$ 2");
    const FaceSupport support = checkSupport(effect);
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(";").toStdString();
}

// `DayTime$ Neither` enter lines become day (or night) as the card enters.
TEST(ReplacementEnterDayTime, NeitherBecomesDayOrNight)
{
    const QString line = "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | DayTime$ Neither | "
                         "ReplaceWith$ Redir | ReplacementResult$ Updated";
    const ReplacementSpec day = parse(face(line, "DB$ DayTime | Value$ Day"));
    EXPECT_EQ(day.kind, ReplacementSpec::EnterDayTimeLine);
    EXPECT_TRUE(day.isApplied());
    EXPECT_TRUE(day.enterDayTime().present);
    EXPECT_EQ(day.enterDayTime().value, ReplacementSpec::EnterDayTime::Day);

    const ReplacementSpec night = parse(face(line, "DB$ DayTime | Value$ Night"));
    EXPECT_EQ(night.kind, ReplacementSpec::EnterDayTimeLine);
    EXPECT_EQ(night.enterDayTime().value, ReplacementSpec::EnterDayTime::Night);

    // Only "neither" is read: a line that only works while it is day or night stays manual.
    EXPECT_EQ(parse(face("Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | DayTime$ Day | "
                         "ReplaceWith$ Redir",
                         "DB$ DayTime | Value$ Day"))
                  .kind,
              ReplacementSpec::Unsupported);
    // Only the card's own enter is read, and only the plain DayTime body.
    EXPECT_EQ(parse(face("Event$ Moved | ValidCard$ Creature | Destination$ Battlefield | DayTime$ Neither | "
                         "ReplaceWith$ Redir",
                         "DB$ DayTime | Value$ Day"))
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(face(line, "DB$ DayTime | Value$ Day | SubAbility$ Next")).kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(face(line, "DB$ DayTime | Value$ Twilight")).kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parse(face(line)).kind, ReplacementSpec::Unsupported);
}

// `SetChosenNumber$` read by the Effect's own replacement (an enter-with-counters body).
TEST(ReplacementEnterCounters, EffectChosenNumberIsReadByItsReplacement)
{
    const QMap<QString, QString> svars{
        {"ETBCreat", "Event$ Moved | ValidCard$ Creature.YouCtrl | Destination$ Battlefield | ReplaceWith$ Rep | "
                     "ReplacementResult$ Updated"},
        {"Rep",
         "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | CounterNum$ Count$ChosenNumber"},
        {"X", "Count$Valid Creature.YouCtrl"}};
    const EffectStaticSpec read = EffectStaticSpec::parse(
        ScriptAbility::parse("DB$ Effect | ReplacementEffects$ ETBCreat | SetChosenNumber$ X"), svars);
    EXPECT_TRUE(read.supported()) << read.reasons.join(",").toStdString();
    EXPECT_EQ(read.chosenNumber, "X");

    // Nothing reads the number, or only a trigger does, or it is not computable: still manual.
    QMap<QString, QString> unread = svars;
    unread.insert("Rep", "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True");
    EXPECT_FALSE(EffectStaticSpec::parse(ScriptAbility::parse("DB$ Effect | ReplacementEffects$ ETBCreat | "
                                                              "SetChosenNumber$ X"),
                                         unread)
                     .supported());

    QMap<QString, QString> triggerOnly = svars;
    triggerOnly.insert("TrigRead", "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | Execute$ Rep | "
                                   "TriggerDescription$ x");
    EXPECT_FALSE(EffectStaticSpec::parse(ScriptAbility::parse("DB$ Effect | Triggers$ TrigRead | SetChosenNumber$ X"),
                                         triggerOnly)
                     .supported());

    QMap<QString, QString> unreadable = svars;
    unreadable.insert("X", "Count$MadeUpCount");
    EXPECT_FALSE(EffectStaticSpec::parse(ScriptAbility::parse("DB$ Effect | ReplacementEffects$ ETBCreat | "
                                                              "SetChosenNumber$ X"),
                                         unreadable)
                     .supported());
}

// starting-player / turn-count enter-tapped conditions (Captivating Crossroads, Desert Cenote).
TEST(ReplacementEnterTapped, StartingPlayerAndTurnCountConditions)
{
    const QString line = "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ LandTapped | "
                         "ReplacementResult$ Updated";
    auto parseTapped = [&](const QString &svar, const QString &compare) {
        CardFace f;
        f.replacements.append(ScriptAbility::parse(line));
        f.svars.insert("LandTapped", "DB$ Tap | Defined$ Self | ETB$ True | ConditionCheckSVar$ X | "
                                     "ConditionSVarCompare$ " +
                                         compare);
        f.svars.insert("X", svar);
        return ReplacementSpec::parse(f, f.replacements[0]);
    };
    ReplacementSpec s = parseTapped("Count$StartingPlayer.0.1", "LT1");
    EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_EQ(s.enterTapped().mode, ReplacementSpec::EnterTapped::ConditionStartingPlayerTurns);
    EXPECT_FALSE(s.enterTapped().usesYourTurns);
    EXPECT_EQ(s.enterTapped().startingValue, 0);
    EXPECT_EQ(s.enterTapped().otherwiseValue, 1);
    EXPECT_EQ(s.enterTapped().compare.op, ConditionCompare::LT);
    EXPECT_EQ(s.enterTapped().compare.value, 1);

    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    f.svars.insert("LandTapped",
                   "DB$ Tap | Defined$ Self | ETB$ True | ConditionCheckSVar$ Y | ConditionSVarCompare$ LT3");
    f.svars.insert("Y", "Count$YourTurns/Plus.X");
    f.svars.insert("X", "Count$StartingPlayer.0.3");
    s = ReplacementSpec::parse(f, f.replacements[0]);
    EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_EQ(s.enterTapped().mode, ReplacementSpec::EnterTapped::ConditionStartingPlayerTurns);
    EXPECT_TRUE(s.enterTapped().usesYourTurns);
    EXPECT_EQ(s.enterTapped().startingValue, 0);
    EXPECT_EQ(s.enterTapped().otherwiseValue, 3);

    // A count that is not this shape stays manual.
    EXPECT_EQ(parseTapped("Count$StartingPlayer.0", "LT1").kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parseTapped("Count$StartingPlayer.x.1", "LT1").kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parseTapped("Count$ChosenNumber", "LT1").kind, ReplacementSpec::Unsupported);
}

TEST(ReplacementSpec, VariantPayloadIsCompactAndPreservesDefaultAccessors)
{
    static_assert(sizeof(ReplacementSpec) <= 576);
    const ReplacementSpec empty;
    EXPECT_EQ(empty.kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(empty.runChain(), nullptr);
    EXPECT_EQ(empty.repeatTimes(), 1);
    EXPECT_EQ(empty.eventBonus(), 0);
    EXPECT_FALSE(empty.redirect().present);
    EXPECT_FALSE(empty.moveBody().present);
    EXPECT_FALSE(empty.enterPrompt().kind != ReplacementSpec::EnterPrompt::Kind::None);
    EXPECT_TRUE(empty.enterCauses().isEmpty());

    ReplacementSpec withChain;
    withChain.setRunChain(
        ReplacementSpec::RunChain{QStringLiteral("Body"), ScriptAbility::parse("DB$ Draw | NumCards$ 1"), false});
    ASSERT_NE(withChain.runChain(), nullptr);
    EXPECT_EQ(withChain.runChain()->svar, QStringLiteral("Body"));
    EXPECT_EQ(withChain.runChain()->body.api, QStringLiteral("Draw"));

    const ReplacementSpec copied = withChain;
    ASSERT_NE(copied.runChain(), nullptr);
    EXPECT_EQ(copied.runChain()->svar, QStringLiteral("Body"));
}

TEST(ReplacementSpec, FiltersArePopulatedForAppliedKinds)
{
    auto parseFace = [](const QString &line, const QMap<QString, QString> &svars = {}) {
        CardFace f;
        f.replacements.append(ScriptAbility::parse(line));
        f.svars = svars;
        return ReplacementSpec::parse(f, f.replacements[0]);
    };

    // MovePreventionLine (Grafdigger's Cage shape)
    const ReplacementSpec cage =
        parseFace(QStringLiteral("Event$ Moved | ActiveZones$ Battlefield | Origin$ Graveyard | "
                                 "Destination$ Battlefield | ValidCard$ Creature | Prevent$ True | Layer$ CantHappen"));
    EXPECT_EQ(cage.kind, ReplacementSpec::MovePreventionLine);
    EXPECT_EQ(cage.filters().zones, QStringList{QStringLiteral("Battlefield")});
    EXPECT_TRUE(cage.filters().cards);
    EXPECT_TRUE(cage.filters().validCard.isSupported());

    // GraveyardRedirect (Rest in Peace shape)
    const ReplacementSpec rip = parseFace(
        QStringLiteral("Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | "
                       "ValidCard$ Card | ReplaceWith$ Exile"),
        {{QStringLiteral("Exile"), QStringLiteral("DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Exile")}});
    EXPECT_EQ(rip.kind, ReplacementSpec::GraveyardRedirect);
    EXPECT_EQ(rip.filters().zones, QStringList{QStringLiteral("Battlefield")});
    EXPECT_TRUE(rip.filters().cards);

    // MoveBodyLine (spell/library redirect shape)
    const ReplacementSpec moveBody =
        parseFace(QStringLiteral("Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | "
                                 "ValidCard$ Card.Self | ReplaceWith$ ToLib"),
                  {{QStringLiteral("ToLib"),
                    QStringLiteral("DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Library | "
                                   "Reveal$ True | LibraryPosition$ -1")}});
    EXPECT_EQ(moveBody.kind, ReplacementSpec::MoveBodyLine);
    EXPECT_EQ(moveBody.filters().zones, QStringList{QStringLiteral("Battlefield")});
    EXPECT_TRUE(moveBody.filters().cards);

    // DamagePrevention
    const ReplacementSpec dmgPrev = parseFace(
        QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Red | ValidTarget$ Creature.Self | "
                       "Prevent$ True"));
    EXPECT_EQ(dmgPrev.kind, ReplacementSpec::DamagePrevention);
    EXPECT_TRUE(dmgPrev.filters().damage);
    EXPECT_EQ(dmgPrev.filters().zones, QStringList{QStringLiteral("Battlefield")});
    EXPECT_EQ(dmgPrev.filters().damageSources, QStringLiteral("Red"));

    // DamageAmountLine
    const ReplacementSpec dmgAmt = parseFace(
        QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl | "
                       "ValidTarget$ Player.Opponent | ReplaceWith$ Double"),
        {{QStringLiteral("Double"), QStringLiteral("DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X")},
         {QStringLiteral("X"), QStringLiteral("ReplaceCount$DamageAmount/Twice")}});
    EXPECT_EQ(dmgAmt.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_TRUE(dmgAmt.filters().damage);
    EXPECT_EQ(dmgAmt.filters().damageSources, QStringLiteral("Card.YouCtrl"));

    // DamageRedirectLine
    const ReplacementSpec dmgRedir =
        parseFace(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                 "DamageTarget$ Self | ReplaceWith$ Redir"),
                  {{QStringLiteral("Redir"), QStringLiteral("DB$ ReplaceEffect | VarName$ Affected | "
                                                            "VarValue$ Self | VarType$ Card")}});
    EXPECT_EQ(dmgRedir.kind, ReplacementSpec::DamageRedirectLine);
    EXPECT_TRUE(dmgRedir.filters().damage);
    EXPECT_EQ(dmgRedir.filters().zones, QStringList{QStringLiteral("Battlefield")});

    // DamageBodyLine
    const ReplacementSpec dmgBody =
        parseFace(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player.Opponent | "
                                 "ReplaceWith$ Hit"),
                  {{QStringLiteral("Hit"), QStringLiteral("DB$ Mill | Defined$ Opponent | NumCards$ 3")}});
    EXPECT_EQ(dmgBody.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(dmgBody.filters().damage);
    EXPECT_EQ(dmgBody.filters().zones, QStringList{QStringLiteral("Battlefield")});

    // Inert / GameLossShieldLine return before parse() builds filters.
    const ReplacementSpec winShield =
        parseFace(QStringLiteral("Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ You | Layer$ CantHappen"));
    EXPECT_EQ(winShield.kind, ReplacementSpec::GameLossShieldLine);
    EXPECT_TRUE(winShield.filters().zones.isEmpty());

    // Unsupported AddCounter lines keep EffectOnly$ so game-rule placements ignore them.
    const ReplacementSpec oddSeason = parseFace(
        QStringLiteral("Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield "
                       "| EffectOnly$ True | ReplaceWith$ Odd"),
        {{QStringLiteral("Odd"), QStringLiteral("DB$ Draw | NumCards$ 1")}});
    EXPECT_EQ(oddSeason.kind, ReplacementSpec::Unsupported);
    EXPECT_TRUE(oddSeason.counterAmount().effectOnly);

    const ReplacementSpec oddTide = parseFace(
        QStringLiteral("Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield "
                       "| ReplaceWith$ Odd"),
        {{QStringLiteral("Odd"), QStringLiteral("DB$ Draw | NumCards$ 1")}});
    EXPECT_EQ(oddTide.kind, ReplacementSpec::Unsupported);
    EXPECT_FALSE(oddTide.counterAmount().effectOnly);
}
