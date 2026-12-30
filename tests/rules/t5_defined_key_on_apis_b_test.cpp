// t5a-defined-key-on-apis-b: the player-, card- and source-valued parameters that were missing from an API's
// parameter set (DefinedPlayer, DefinedKW, RememberedOwner/Controller, ...) are read where the server resolves them,
// and stay manual where it does not. Scripts are made-up cards (Forge's own scripts are never copied here).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : s.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

QStringList spell(const char *ability, const char *extra = "")
{
    return reasonsOf(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ %1\n%2")
                         .arg(QString::fromLatin1(ability), QString::fromLatin1(extra)));
}

/// One trigger line whose Execute$ chain is @p svar.
QStringList chain(const char *trigger, const char *svar)
{
    return reasonsOf(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human\nPT:1/1\nT:Mode$ %1 | Execute$ DB\n"
                                    "SVar:DB:%2\n")
                         .arg(QString::fromLatin1(trigger), QString::fromLatin1(svar)));
}
} // namespace

// The shared seam: a player-valued key is judged by the same player reader the server resolves
// (definedresolver::resolvePlayers). DefinedPlayer$ itself is read per API by the family that lists it, which keeps
// its own richer rules; ValidPlayers$ is read straight through the shared judge.
TEST(T5DefinedKeyOnApisB, PlayerValuedKeysReadThroughTheSharedJudge)
{
    // DefinedPlayer$ You on a search is the caster searching their own library.
    EXPECT_TRUE(spell("ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | ChangeNum$ 1 | "
                      "DefinedPlayer$ You")
                    .isEmpty());
    // A player nobody can be is refused by the API's own reader.
    EXPECT_TRUE(spell("ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | ChangeNum$ 1 | "
                      "DefinedPlayer$ Nobody")
                    .contains("param:ChangeZone.DefinedPlayer"));
    // ValidPlayers$ reads through the shared branch (DamageAll is a built-in effect).
    EXPECT_TRUE(spell("DamageAll | ValidCards$ Creature | ValidPlayers$ Player | NumDmg$ 2").isEmpty());
    EXPECT_TRUE(spell("DamageAll | ValidCards$ Creature | ValidPlayers$ Nobody | NumDmg$ 2")
                    .contains("defined:DamageAll.Nobody"));
}

// DefinedKW$ only names the parameter inside the KW$ text; the server reads the parameterized keyword itself.
TEST(T5DefinedKeyOnApisB, DefinedKwIsTheHintInsideTheKeywordText)
{
    EXPECT_TRUE(spell("Pump | Defined$ Self | KW$ Hexproof:ChosenColor | DefinedKW$ ChosenColor").isEmpty());
    // A hint the keyword text does not spell may mean another keyword was intended: manual.
    EXPECT_EQ(spell("Pump | Defined$ Self | KW$ Hexproof:ChosenColor | DefinedKW$ ChosenPlayer"),
              QStringList{"param:Pump.DefinedKW"});
    EXPECT_EQ(spell("Pump | Defined$ Self | DefinedKW$ ChosenColor"), QStringList{"param:Pump.DefinedKW"});
}

// RememberedOwner$ / RememberedController$ is the owner (controller) of the cards an earlier link remembered; the
// server resolves it, but only when a link of the same chain remembered something.
TEST(T5DefinedKeyOnApisB, RememberedOwnerAndControllerNeedARememberingLink)
{
    const QString krenko = QStringLiteral(
        "Name:Test Buzzcrusher\nManaCost:2 R R\nTypes:Artifact Creature Insect\nPT:4/4\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ DBForEach\n"
        "SVar:DBForEach:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChoose | SubAbility$ DBDestroy\n"
        "SVar:DBChoose:DB$ ChooseCard | ChoiceZone$ Battlefield | Amount$ 1 | "
        "Choices$ Land.nonBasic+RememberedPlayerCtrl | Optional$ True | ImprintChosen$ True\n"
        "SVar:DBDestroy:DB$ Destroy | Defined$ Imprinted | RememberDestroyed$ True | SubAbility$ DBSearch\n"
        "SVar:DBSearch:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | Tapped$ True | "
        "ChangeType$ Land.Basic | DefinedPlayer$ RememberedController | Optional$ True | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n");
    EXPECT_TRUE(reasonsOf(krenko).isEmpty()) << reasonsOf(krenko).join(", ").toStdString();

    // No earlier link remembered anything: the resolver would have nobody to name.
    EXPECT_EQ(spell("ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land.Basic | "
                    "DefinedPlayer$ RememberedOwner"),
              QStringList{"param:ChangeZone.DefinedPlayer"});
}

// A move that names its card with Defined$ is made by the effect's controller: DefinedPlayer$ You restates it.
TEST(T5DefinedKeyOnApisB, DefinedPlayerYouRestatesTheMoverOnDefinedMoves)
{
    const QString djinn = QStringLiteral(
        "Name:Test Djinn\nManaCost:3 U U\nTypes:Creature Djinn\nPT:4/4\nK:Flying\n"
        "A:AB$ PeekAndReveal | Cost$ 2 U U | NoPeek$ True | ImprintRevealed$ True | SubAbility$ DBPlay\n"
        "SVar:DBPlay:DB$ Play | Defined$ Imprinted | Controller$ You | WithoutManaCost$ True | Optional$ True | "
        "RememberPlayed$ True | SubAbility$ DBExile\n"
        "SVar:DBExile:DB$ ChangeZone | Origin$ Library | Destination$ Exile | Defined$ Imprinted | "
        "DefinedPlayer$ You | ConditionDefined$ Remembered | ConditionPresent$ Card | ConditionCompare$ EQ0\n");
    EXPECT_TRUE(reasonsOf(djinn).isEmpty()) << reasonsOf(djinn).join(", ").toStdString();

    // Another player would mean someone else's zone or pick, which this move does not read.
    EXPECT_EQ(spell("ChangeZone | Origin$ Library | Destination$ Exile | Defined$ Imprinted | "
                    "DefinedPlayer$ Opponent"),
              QStringList{"param:ChangeZone.DefinedPlayer"});
}

// The forms the server does not read stay manual with their reason, so a later slice can pick them up.
TEST(T5DefinedKeyOnApisB, FormsTheServerDoesNotReadStayManual)
{
    // DamageSource$: the event's source needs a damage trigger, and the imprinted card needs a link that imprints one.
    EXPECT_TRUE(spell("DealDamage | ValidTgts$ Any | NumDmg$ 2 | DamageSource$ TriggeredSource", "")
                    .contains("param:DealDamage.DamageSource"));
    EXPECT_TRUE(spell("DamageAll | ValidCards$ Creature | NumDmg$ 2 | DamageSource$ Imprinted")
                    .contains("defined:DamageAll.Imprinted-without-producer"));
    // CloneTarget$: only the subject forms (beside a Defined$ card, Choices$ or a target), Targeted (with Choices$),
    // Self, ParentTarget and Valid <selector>.
    EXPECT_TRUE(spell("Clone | Defined$ ChosenCard | CloneTarget$ ReplacedCard").contains("param:Clone.CloneTarget"));
    // CopySpellAbility's own DefinedTarget$ is read only as Self (t8-746).
    EXPECT_TRUE(chain("SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You",
                      "DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | DefinedTarget$ Targeted")
                    .contains("param:CopySpellAbility.DefinedTarget"));
    // A Play of randomly copied cards from every supported card is not something the server picks.
    EXPECT_TRUE(spell("Play | Cost$ 3 Discard<1/Card> | AnySupportedCard$ Instant | RandomCopied$ True | "
                      "RandomNum$ 3 | ChoiceNum$ 1 | CopyCard$ True | WithoutManaCost$ True")
                    .contains("param:Play.source"));
    // Pump's DefinedLandwalk$ is not read. ThisDefinedAndTgts$ is read only as `Self` beside a ValidTgts$ (#2542).
    EXPECT_TRUE(spell("Pump | Cost$ T Sac<1/Land.Basic/basic land> | DefinedLandwalk$ Sacrificed | ValidTgts$ Creature")
                    .contains("param:Pump.DefinedLandwalk"));
    EXPECT_TRUE(spell("Pump | ValidTgts$ Creature.Other | ThisDefinedAndTgts$ Targeted | NumAtt$ +3")
                    .contains("param:Pump.ThisDefinedAndTgts"));
    EXPECT_TRUE(spell("Pump | Defined$ Self | ThisDefinedAndTgts$ Self | NumAtt$ +3")
                    .contains("param:Pump.ThisDefinedAndTgts"));
    // ChooseFromDefined$ is only read for forms the Defined$ resolver knows in that shape.
    EXPECT_TRUE(spell("ChangeZone | ChooseFromDefined$ TopHalfOfLibrary | Shuffle$ True | Origin$ Library | "
                      "ChangeNum$ 1 | Destination$ Hand | ChangeType$ Card")
                    .contains("param:ChangeZone.ChooseFromDefined"));
    // Manifest's DefinedPlayer$ is the caster, the opponents/every player, an earlier target's controller or (since
    // #3795) the players holding a card the source exiled, but not those holding two or more.
    EXPECT_TRUE(spell("ManifestDread | DefinedPlayer$ Player.HasCardsInExile_Card.ExiledWithSource_GE2")
                    .contains("param:ManifestDread.DefinedPlayer"));
    // #2789: or this link's own player targets, but not on ManifestDread, and not some other player beside them.
    EXPECT_EQ(spell("Manifest | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | DefinedPlayer$ Targeted"),
              QStringList{});
    EXPECT_TRUE(spell("ManifestDread | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | DefinedPlayer$ Targeted")
                    .contains("targets:ManifestDread"));
    EXPECT_TRUE(spell("Manifest | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | DefinedPlayer$ ChosenPlayer")
                    .contains("param:Manifest.DefinedPlayer"));
    // ChangeZoneAll acts on Defined$; DefinedPlayer$ is accepted only when it names the same player (#3095).
    EXPECT_TRUE(chain("LifeGained | ValidPlayer$ You",
                      "DB$ ChangeZoneAll | DefinedPlayer$ Opponent | Defined$ TriggeredPlayer | "
                      "Origin$ Hand | Destination$ Library | LibraryPosition$ -1")
                    .contains("param:ChangeZoneAll.DefinedPlayer"));
    // AddOrRemoveCounter's DefinedPlayer$ is who decides: the player the trigger names (#3200), not a remembered one.
    EXPECT_FALSE(chain("LifeGained | ValidPlayer$ You",
                       "DB$ AddOrRemoveCounter | Defined$ Self | DefinedPlayer$ TriggeredPlayer | "
                       "CounterType$ DOOM | CounterNum$ 1")
                     .contains("param:AddOrRemoveCounter.DefinedPlayer"));
    EXPECT_TRUE(chain("LifeGained | ValidPlayer$ You",
                      "DB$ AddOrRemoveCounter | Defined$ Self | DefinedPlayer$ Remembered | "
                      "CounterType$ DOOM | CounterNum$ 1")
                    .contains("param:AddOrRemoveCounter.DefinedPlayer"));
    // A move that takes another card with its targets reads `Self` and `ParentTarget` (#2795: Don & Leo, Problem
    // Solvers), but not the top card of a library (Suspend Aggression).
    EXPECT_FALSE(
        chain("Phase | Phase$ End of Turn | ValidPlayer$ You",
              "DB$ TargetOnly | ValidTgts$ Artifact.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | SubAbility$ DBMove\n"
              "SVar:DBMove:DB$ ChangeZone | ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | "
              "ThisDefinedAndTgts$ ParentTarget | Origin$ Battlefield | Destination$ Exile\n")
            .join(QLatin1Char(' '))
            .contains("ThisDefinedAndTgts"));
    EXPECT_TRUE(spell("ChangeZone | ValidTgts$ Permanent.nonLand | ThisDefinedAndTgts$ TopOfLibrary | "
                      "Origin$ Battlefield | Destination$ Exile")
                    .join(QLatin1Char(' '))
                    .contains("ThisDefinedAndTgts"));
    // A parameterized keyword grant whose parameter set is named separately is read since #3766, but not when the
    // selector that names the set is unreadable.
    {
        const FaceSupport support = checkSupport(
            CardScript::parse(QStringLiteral("Name:Test\nManaCost:2 W\nTypes:Artifact\nS:Mode$ Continuous | Affected$ "
                                             "Artifact.YouCtrl | AddKeyword$ Protection from EachCMCAmongDefined | "
                                             "KeywordDefined$ Artifact.NoSuchProperty\n"))
                .faces[0]);
        const bool named =
            std::any_of(support.abilities.cbegin(), support.abilities.cend(),
                        [](const auto &entry) {
                            return entry.reasons.join(QLatin1Char(' ')).contains(QLatin1String("KeywordDefined"));
                        }) ||
            support.vetoReasons.join(QLatin1Char(' ')).contains(QLatin1String("KeywordDefined"));
        EXPECT_TRUE(named) << support.vetoReasons.join(", ").toStdString();
    }
}
