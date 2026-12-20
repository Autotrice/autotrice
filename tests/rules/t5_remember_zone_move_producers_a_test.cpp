// t5a-remember-zone-move-producers-a: link-memory producers on ChangeZone(All) and Play.
// RememberLKI / Imprint / ForgetOtherRemembered / ForgetChanged / RememberChanged are read on the zone-move shapes
// the server already keeps the moved cards for, and Play counts its earlier producers. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        all.append(a.reasons);
    }
    return all;
}

::testing::AssertionResult noReason(const char *text, const char *reason)
{
    const QStringList r = reasonsOf(text);
    if (r.contains(QString::fromLatin1(reason))) {
        return ::testing::AssertionFailure()
               << reason << " still refused; all reasons: " << r.join(QStringLiteral(", ")).toStdString();
    }
    return ::testing::AssertionSuccess();
}
} // namespace

// --- ChangeZone RememberLKI ----------------------------------------------------------------------------------------

TEST(RememberZoneMoveProducersTest, RememberLKIOnABattlefieldPick)
{
    // Arid Archway / First Responder: a hidden pick of the caster's permanents, remembering them for later links.
    EXPECT_TRUE(noReason("Name:Test Arch\nManaCost:2\nTypes:Artifact\n"
                         "A:AB$ ChangeZone | Cost$ T | Origin$ Battlefield | Destination$ Hand | Hidden$ True | "
                         "Mandatory$ True | ChangeType$ Land.YouCtrl | RememberLKI$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:ChangeZone.RememberLKI"));
    // Abdel Adrian / Yannik: the same pick into exile, linked to the host.
    EXPECT_TRUE(noReason("Name:Test Exiler\nManaCost:3 W\nTypes:Creature Human\nPT:2/2\n"
                         "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Hidden$ True | "
                         "ChangeType$ Creature.YouCtrl+Other | Mandatory$ True | RememberLKI$ True | "
                         "Duration$ UntilHostLeavesPlay | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:ChangeZone.RememberLKI"));
}

TEST(RememberZoneMoveProducersTest, RememberLKIOnARememberedMove)
{
    // Circus of the Sun / Stitcher Geralf: the remembered cards move again and stay remembered as LKI.
    EXPECT_TRUE(noReason("Name:Test Return\nManaCost:2 U\nTypes:Sorcery\n"
                         "A:SP$ ChooseCard | Defined$ You | Choices$ Card.YouCtrl | RememberChosen$ True | "
                         "SubAbility$ DBReturn\n"
                         "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | "
                         "Destination$ Hand | RememberLKI$ True | ForgetOtherRemembered$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:ChangeZone.RememberLKI"));
    EXPECT_TRUE(noReason("Name:Test Exile Picker\nManaCost:2 U\nTypes:Sorcery\n"
                         "A:SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Library | Destination$ Graveyard | "
                         "RememberChanged$ True | SubAbility$ DBExile\n"
                         "SVar:DBExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | "
                         "ChangeType$ Creature.IsRemembered | Hidden$ True | ChangeNum$ 2 | "
                         "ForgetOtherRemembered$ True | RememberLKI$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:ChangeZone.RememberLKI"));
}

// --- ChangeZone RememberChanged / Imprint / ForgetOtherRemembered ---------------------------------------------------

TEST(RememberZoneMoveProducersTest, RememberChangedOnAStackSelfExileStaysManual)
{
    // All Hallow's Eve / Esper Origins: the spell exiles itself from the stack; a later link reading it as Remembered
    // is planned before the exile runs, so this stays manual until the resolver can carry it.
    EXPECT_TRUE(reasonsOf("Name:Test Eve\nManaCost:2 B\nTypes:Sorcery\n"
                          "A:SP$ ChangeZone | Origin$ Stack | Destination$ Exile | RememberChanged$ True | "
                          "SubAbility$ DBPutCounter\n"
                          "SVar:DBPutCounter:DB$ PutCounter | Defined$ Remembered | CounterType$ SCREAM | "
                          "CounterNum$ 2\n")
                    .contains(QStringLiteral("param:ChangeZone.RememberChanged")));
}

TEST(RememberZoneMoveProducersTest, RememberChangedOnARememberedLibraryMove)
{
    // Intrude on the Mind: a revealed card moves from the library and is remembered.
    EXPECT_TRUE(noReason("Name:Test Mind\nManaCost:3 U\nTypes:Instant\n"
                         "A:SP$ PeekAndReveal | PeekAmount$ 5 | RememberRevealed$ True | NoPeek$ True | "
                         "SubAbility$ DBPick\n"
                         "SVar:DBPick:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | "
                         "Destination$ Graveyard | RememberChanged$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:ChangeZone.RememberChanged"));
}

TEST(RememberZoneMoveProducersTest, ImprintCountsAsRememberingForForgetOtherRemembered)
{
    // Shadow Kin: the graveyard pick imprints the card and drops the earlier remembered ones.
    EXPECT_TRUE(noReason("Name:Test Kin\nManaCost:2 U\nTypes:Creature Shapeshifter\nPT:1/1\n"
                         "A:SP$ Mill | Defined$ You | NumCards$ 3 | RememberMilled$ True | SubAbility$ DBExile\n"
                         "SVar:DBExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | "
                         "ChangeType$ Creature.IsRemembered | ChangeNum$ 1 | Imprint$ True | "
                         "ForgetOtherRemembered$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:ChangeZone.ForgetOtherRemembered"));
}

TEST(RememberZoneMoveProducersTest, ImprintOnAnExilePickStaysManual)
{
    // Anzrag's Rampage: the exile pick's Imprint is not read by the server's pick path yet.
    EXPECT_TRUE(reasonsOf("Name:Test Rampage\nManaCost:3 R\nTypes:Instant\n"
                          "A:SP$ Dig | DigNum$ 3 | ChangeNum$ All | ChangeValid$ Card | "
                          "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBPick\n"
                          "SVar:DBPick:DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | Imprint$ True | "
                          "ChangeType$ Creature.IsRemembered | Hidden$ True | Optional$ True | ChangeNum$ 1\n")
                    .contains(QStringLiteral("param:ChangeZone.Imprint")));
}

// --- Play memory reads ----------------------------------------------------------------------------------------------

TEST(RememberZoneMoveProducersTest, PlayAfterARepeatThatRemembers)
{
    // Dance with Calamity's Repeat path: the subchain exiles and remembers cards; the Play after it casts them.
    EXPECT_TRUE(noReason("Name:Test Calamity\nManaCost:3 R\nTypes:Sorcery\n"
                         "A:SP$ Repeat | RepeatSubAbility$ DBDig | RepeatOptional$ True | SubAbility$ DBPlay\n"
                         "SVar:DBDig:DB$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All | ChangeValid$ Card | "
                         "DestinationZone$ Exile | RememberChanged$ True\n"
                         "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidSA$ Spell | Amount$ All | "
                         "WithoutManaCost$ True | Optional$ True\n",
                         "param:Play.nothing-remembered"));
}

TEST(RememberZoneMoveProducersTest, PlayImprintPlayedFeedsALaterGate)
{
    // Beseech the Mirror: the cast card is imprinted, and the later "if it wasn't cast" link reads Imprinted.
    EXPECT_TRUE(noReason("Name:Test Mirror Search\nManaCost:1 B\nTypes:Sorcery\n"
                         "A:SP$ ChangeZone | ChangeNum$ 1 | ChangeType$ Card | Mandatory$ True | "
                         "SubAbility$ DBPlay | Origin$ Library | Destination$ Exile | RememberChanged$ True\n"
                         "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidSA$ Spell | ImprintPlayed$ True | "
                         "Controller$ You | WithoutManaCost$ True | Optional$ True | Amount$ All | "
                         "SubAbility$ DBReturn\n"
                         "SVar:DBReturn:DB$ ChangeZone | Origin$ Exile | Destination$ Hand | Defined$ Remembered | "
                         "Hidden$ True | ConditionDefined$ Imprinted | ConditionPresent$ Card | "
                         "ConditionCompare$ EQ0\n",
                         "param:Play.ImprintPlayed"));
}

TEST(RememberZoneMoveProducersTest, PlayForgetRememberedDropsTheCastCard)
{
    // Yennett: the revealed card is cast and then forgotten, so a later link doesn't read it as Remembered.
    EXPECT_TRUE(noReason("Name:Test Sovereign\nManaCost:2 U\nTypes:Creature Sphinx\nPT:3/3\n"
                         "A:SP$ PeekAndReveal | PeekAmount$ 1 | RevealValid$ Card | RememberRevealed$ True | "
                         "SubAbility$ DBMayCast\n"
                         "SVar:DBMayCast:DB$ Play | Defined$ Remembered | ForgetRemembered$ True | ValidSA$ Spell | "
                         "WithoutManaCost$ True | Optional$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:Play.ForgetRemembered"));
}

// --- ChangeZoneAll memory producers ---------------------------------------------------------------------------------

TEST(RememberZoneMoveProducersTest, ChangeZoneAllForgetOtherRemembered)
{
    // Whirlpool Warrior: the hand is shuffled in, and only those cards stay remembered.
    EXPECT_TRUE(noReason("Name:Test Whirl\nManaCost:2 U\nTypes:Sorcery\n"
                         "A:SP$ ChangeZoneAll | Defined$ You | Origin$ Hand | Destination$ Library | "
                         "LibraryPosition$ -1 | RememberChanged$ True | ForgetOtherRemembered$ True | "
                         "Shuffle$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:ChangeZoneAll.ForgetOtherRemembered"));
}

TEST(RememberZoneMoveProducersTest, ChangeZoneAllForgetChanged)
{
    // Muse Vortex: the moved cards are remembered and then dropped again.
    EXPECT_TRUE(noReason("Name:Test Muse\nManaCost:3 U\nTypes:Sorcery\n"
                         "A:SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Battlefield | Destination$ Exile | "
                         "RememberChanged$ True | ForgetChanged$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:ChangeZoneAll.ForgetChanged"));
}

TEST(RememberZoneMoveProducersTest, ChangeZoneAllRememberLKI)
{
    // Golden Argosy: a sweep remembers the permanents it moved.
    EXPECT_TRUE(noReason("Name:Test Argosy\nManaCost:4\nTypes:Artifact\n"
                         "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | "
                         "Destination$ Graveyard | RememberLKI$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:ChangeZoneAll.RememberLKI"));
}

TEST(RememberZoneMoveProducersTest, ChangeZoneAllImprint)
{
    // Moonring Mirror: the swept cards are imprinted on the source.
    EXPECT_TRUE(noReason("Name:Test Mirror\nManaCost:3\nTypes:Artifact\n"
                         "A:SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Exile | "
                         "Imprint$ True | SubAbility$ DBDraw\n"
                         "SVar:DBDraw:DB$ Draw | NumCards$ 1\n",
                         "param:ChangeZoneAll.Imprint"));
}
