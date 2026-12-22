// t8-341-replacement-bodies-draw-p3: Replacement bodies: Draw (part 3 of 3). What the readers make of the Draw
// replacement lines of the cards this part names: a granted "draw two instead" (Vnwxt, Verbose Host) and a
// remembered-player draw replacement (Plagiarize) are read; the rest stay manual for the reason named in each test.
// Real card lines are quoted; every other script is made up.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const QString &text)
{
    return CardScript::parse(text).faces[0];
}

/// The replacement line a face holds, parsed the way the coverage check reads it.
ReplacementSpec replacement(const CardFace &card, const ScriptAbility &line)
{
    return ReplacementSpec::parse(card, line);
}

ReplacementSpec replacement(const CardFace &card, const QString &text)
{
    return ReplacementSpec::parse(card, ScriptAbility::parse(text));
}
} // namespace

TEST(T8341ReplacementBodiesDrawP3, GrantedDrawTwoReplacementIsApplied)
{
    // Vnwxt, Verbose Host, verbatim: "Max speed - If you would draw a card, draw two cards instead."
    const CardFace card = face(QStringLiteral(
        "Name:Vnwxt, Verbose Host\nManaCost:1 U\nTypes:Legendary Creature Homunculus\nPT:0/4\nK:Start your engines\n"
        "S:Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited | Description$ You have no maximum hand size.\n"
        "S:Mode$ Continuous | AffectedDefined$ Self | Condition$ MaxSpeed | AddReplacementEffect$ RepDraw | "
        "Description$ Max speed - If you would draw a card, draw two cards instead.\n"
        "SVar:RepDraw:Event$ Draw | Secondary$ True | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ "
        "DrawTwo | Description$ Max speed - If you would draw a card, draw two cards instead.\n"
        "SVar:DrawTwo:DB$ Draw | Defined$ You | NumCards$ 2\n"));
    // `Secondary$ True` only says the text is printed on the static: it is a marker, not a rule, so the line is read.
    const ReplacementSpec spec = replacement(card, card.svars.value(QStringLiteral("RepDraw")));
    EXPECT_TRUE(spec.bodySupported(card)) << spec.reason().toStdString();
    // The grant is a replacement the server applies: the static is not reported as manual any more.
    ASSERT_EQ(card.statics.size(), 2);
    const AbilityGrant grant = AbilityGrant::parse(card.statics[1], card);
    EXPECT_TRUE(grant.present);
    EXPECT_TRUE(grant.unsupported.isEmpty()) << grant.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(grant.replacementStatics);
    EXPECT_TRUE(grant.runs);
    EXPECT_TRUE(checkSupport(card).vetoReasons.isEmpty())
        << checkSupport(card).vetoReasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8341ReplacementBodiesDrawP3, RememberedPlayerDrawBodyIsReadButTheEffectStaysManual)
{
    // Plagiarize, verbatim: "Until end of turn, if target player would draw a card, instead that player skips that draw
    // and you draw a card." The body is a plain draw for the Effect's controller, so the draw gate can run it; the
    // Effect line itself stays manual because the remembered read is in `ValidPlayer$`, a place the Effect reader
    // does not know yet (its file is another slice's).
    const CardFace card = face(QStringLiteral(
        "Name:Plagiarize\nManaCost:3 U\nTypes:Instant\n"
        "A:SP$ Effect | ReplacementEffects$ EventDraw | RememberObjects$ Targeted | ValidTgts$ Player | IsCurse$ True "
        "| SpellDescription$ Until end of turn, if target player would draw a card, instead that player skips that "
        "draw and you draw a card.\n"
        "SVar:EventDraw:Event$ Draw | ValidPlayer$ Player.IsRemembered | ReplaceWith$ ABDraw | Description$ If the "
        "targeted player would draw a card, that player skips that draw and you draw a card.\n"
        "SVar:ABDraw:DB$ Draw | Defined$ You | NumCards$ 1 | SpellDescription$ You draw a card.\n"));
    const ReplacementSpec spec = replacement(card, card.svars.value(QStringLiteral("EventDraw")));
    EXPECT_TRUE(spec.bodySupported(card)) << spec.reason().toStdString();
    const EffectStaticSpec held = EffectStaticSpec::parse(card.abilities[0], card.svars);
    EXPECT_FALSE(held.supported());
    EXPECT_TRUE(held.reasons.contains(QStringLiteral("replacement:remembered")))
        << held.reasons.join(QLatin1Char(',')).toStdString();
    const FaceSupport support = checkSupport(card);
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities[0].reasons.contains(QStringLiteral("replacement:Draw.ABDraw")))
        << support.abilities[0].reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8341ReplacementBodiesDrawP3, DigThenDrawStaysManual)
{
    // Aladdin's Lamp: the Dig takes its count from `Count$ChosenNumber`, puts the rest back on top in a random order,
    // and the draw that follows ends the Effect two links down. The draw gate refuses a Dig that looks at a library a
    // later link of the same body draws from, and the tail is only stripped after the first link, so the body stays
    // manual.
    const CardFace card = face(QStringLiteral(
        "Name:Aladdin's Lamp\nManaCost:10\nTypes:Artifact\n"
        "A:AB$ Effect | Cost$ XMin1 X T | Name$ Aladdin's Wish | ReplacementEffects$ DrawReplace | SetChosenNumber$ X "
        "| SpellDescription$ x\n"
        "SVar:DrawReplace:Event$ Draw | ValidPlayer$ You | ReplaceWith$ AladdinDraw | Description$ x\n"
        "SVar:AladdinDraw:DB$ Dig | DigNum$ Count$ChosenNumber | ChangeNum$ 1 | RestRandomOrder$ True | "
        "DestinationZone$ Library | LibraryPosition$ 0 | SubAbility$ DBDraw\n"
        "SVar:DBDraw:DB$ Draw | SubAbility$ ExileEffect\n"
        "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
        "SVar:X:Count$xPaid\n"));
    const ReplacementSpec spec = replacement(card, card.svars.value(QStringLiteral("DrawReplace")));
    EXPECT_FALSE(spec.bodySupported(card));
    EXPECT_STREQ(spec.reason().toStdString().c_str(), "replacement:Draw.AladdinDraw");
}

TEST(T8341ReplacementBodiesDrawP3, GrantedFirstDrawEachTurnStaysManual)
{
    // Scion of Halaster: the granted line is gated on `Count$YouDrewThisTurn` being 0 (the first draw each turn), and
    // its Dig is followed by a draw. The draw gate does not read that gate and refuses the Dig, so the grant stays
    // manual.
    const CardFace card = face(QStringLiteral(
        "Name:Scion of Halaster\nManaCost:1 B\nTypes:Legendary Enchantment Background\n"
        "S:Mode$ Continuous | Affected$ Creature.IsCommander+YouOwn | AddReplacementEffect$ Draw | Description$ x\n"
        "SVar:Draw:Event$ Draw | ValidPlayer$ You | ReplaceWith$ DBDig | CheckSVar$ X | SVarCompare$ EQ0 | "
        "Description$ x\n"
        "SVar:DBDig:DB$ Dig | DigNum$ 2 | DestinationZone$ Graveyard | NoReveal$ True | LibraryPosition2$ 0 | "
        "SubAbility$ DBDraw\n"
        "SVar:DBDraw:DB$ Draw\n"
        "SVar:X:Count$YouDrewThisTurn\n"));
    const ReplacementSpec spec = replacement(card, card.svars.value(QStringLiteral("Draw")));
    EXPECT_FALSE(spec.bodySupported(card));
    const AbilityGrant grant = AbilityGrant::parse(card.statics[0], card);
    EXPECT_FALSE(grant.replacementStatics);
    EXPECT_TRUE(grant.unsupported.contains(QStringLiteral("granted:") + spec.reason()))
        << grant.unsupported.join(QLatin1Char(',')).toStdString();
}

TEST(T8341ReplacementBodiesDrawP3, FirstExtraDrawStaysManual)
{
    // Reed Richards, Smartest Man: the line names a draw this turn beyond the draw step's own card, which the draw
    // gate does not count as a line key.
    const CardFace card = face(QStringLiteral(
        "Name:Reed Richards, Smartest Man\nManaCost:2 U\nTypes:Legendary Creature\nPT:2/2\n"
        "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | FirstExtraCardDrawnThisTurn$ True | "
        "ReplaceWith$ DrawFour | Description$ x\n"
        "SVar:DrawFour:DB$ Draw | Defined$ You | NumCards$ 4\n"));
    const ReplacementSpec spec = replacement(card, card.replacements[0]);
    EXPECT_FALSE(spec.bodySupported(card));
    EXPECT_STREQ(spec.reason().toStdString().c_str(), "replacement:Draw.DrawFour");
}

TEST(T8341ReplacementBodiesDrawP3, BounceAllStaysManual)
{
    // Words of Wind: the body makes every player return a permanent, which the replacement body planner does not run.
    const CardFace card = face(QStringLiteral(
        "Name:Words of Wind\nManaCost:1 U\nTypes:Enchantment\n"
        "A:AB$ Effect | Cost$ 1 | ReplacementEffects$ DrawReplace | SpellDescription$ x\n"
        "SVar:DrawReplace:Event$ Draw | ValidPlayer$ You | ReplaceWith$ BounceAll | Description$ x\n"
        "SVar:BounceAll:DB$ ChangeZone | DefinedPlayer$ Player | Origin$ Battlefield | Destination$ Hand | "
        "Mandatory$ True | Hidden$ True | SubAbility$ ExileEffect\n"
        "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"));
    const ReplacementSpec spec = replacement(card, card.svars.value(QStringLiteral("DrawReplace")));
    EXPECT_FALSE(spec.bodySupported(card));
    EXPECT_STREQ(spec.reason().toStdString().c_str(), "replacement:Draw.BounceAll");
}

TEST(T8341ReplacementBodiesDrawP3, RememberedExileDigStaysManual)
{
    // Urabrask, Heretic Praetor: the Dig reads the remembered card in exile and remembers what it exiled.
    const CardFace card = face(QStringLiteral(
        "Name:Urabrask, Heretic Praetor\nManaCost:3 R R\nTypes:Legendary Creature Praetor\nPT:4/4\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Opponent | Execute$ TrigEffect | TriggerZones$ Battlefield | "
        "TriggerDescription$ x\n"
        "SVar:TrigEffect:DB$ Effect | RememberObjects$ TriggeredPlayer | ReplacementEffects$ DrawReplace | "
        "StaticAbilities$ PlayOpp | ExileOnMoved$ Exile\n"
        "SVar:DrawReplace:Event$ Draw | ValidPlayer$ Player.IsRemembered | ReplaceWith$ Dig | IsPresent$ "
        "Card.IsRemembered | PresentZone$ Exile | PresentCompare$ EQ0 | Description$ x\n"
        "SVar:Dig:DB$ Dig | ConditionDefined$ Remembered | Defined$ ReplacedPlayer | DigNum$ 1 | ChangeNum$ All | "
        "DestinationZone$ Exile | RememberChanged$ True\n"
        "SVar:PlayOpp:Mode$ Continuous | MayPlay$ True | MayPlayPlayer$ CardOwner | Affected$ Card.IsRemembered | "
        "AffectedZone$ Exile\n"));
    const ReplacementSpec spec = replacement(card, card.svars.value(QStringLiteral("DrawReplace")));
    EXPECT_FALSE(spec.bodySupported(card));
    EXPECT_STREQ(spec.reason().toStdString().c_str(), "replacement:Draw.Dig");
}

TEST(T8341ReplacementBodiesDrawP3, RememberedFirstChangeZoneStaysManual)
{
    // Parallel Thoughts: the body names the first card of the pile the Effect remembered, which no defined word reads.
    const CardFace card = face(QStringLiteral(
        "Name:Parallel Thoughts\nManaCost:3 U U\nTypes:Enchantment\n"
        "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ RepParallelThoughts | Optional$ "
        "True | OptionalDecider$ You | Description$ x\n"
        "SVar:RepParallelThoughts:DB$ ChangeZone | Defined$ RememberedFirst | Origin$ Exile | Destination$ Hand\n"));
    const ReplacementSpec spec = replacement(card, card.replacements[0]);
    EXPECT_FALSE(spec.bodySupported(card));
    EXPECT_STREQ(spec.reason().toStdString().c_str(), "replacement:Draw.RepParallelThoughts");
}
