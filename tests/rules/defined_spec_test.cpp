#include <gtest/gtest.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effect_registry.h>

using rules::DefinedSpec;

TEST(DefinedSpecTest, ReadsTheCommonForms)
{
    EXPECT_EQ(DefinedSpec::parse("Self").kind, DefinedSpec::Self);
    EXPECT_EQ(DefinedSpec::parse("Targeted").kind, DefinedSpec::Targeted);
    EXPECT_EQ(DefinedSpec::parse("ParentTarget").kind, DefinedSpec::Targeted);
    EXPECT_EQ(DefinedSpec::parse("Enchanted").kind, DefinedSpec::Enchanted);
    EXPECT_EQ(DefinedSpec::parse("Equipped").kind, DefinedSpec::Equipped);
    EXPECT_EQ(DefinedSpec::parse("Remembered").kind, DefinedSpec::Remembered);
    const DefinedSpec valid = DefinedSpec::parse("Valid Creature.YouCtrl");
    EXPECT_EQ(valid.kind, DefinedSpec::ValidCards);
    EXPECT_TRUE(valid.isSupported());
}

TEST(DefinedSpecTest, UnreadableFormsNameThemselves)
{
    // ChosenCard and Imprinted are readable since CHOSEN-STATE (#232), so they left this list.
    for (const char *form : {"You", "ImprintedController"}) {
        const DefinedSpec spec = DefinedSpec::parse(form);
        EXPECT_FALSE(spec.isSupported()) << form;
        EXPECT_EQ(spec.reasons("Pump", true), QStringList{QStringLiteral("defined:Pump.") + form}) << form;
    }
    EXPECT_EQ(DefinedSpec::parse("Valid Creature").reasons("ChangeZone", false),
              QStringList{QStringLiteral("defined:ChangeZone.Valid Creature")});
}

TEST(DefinedSpecTest, ReadsTriggeredAndCombinedForms)
{
    EXPECT_EQ(DefinedSpec::parse("TriggeredCard").kind, DefinedSpec::Triggered);
    EXPECT_EQ(DefinedSpec::parse("TriggeredCardLKICopy").kind, DefinedSpec::Triggered);
    EXPECT_EQ(DefinedSpec::parse("TriggeredNewCard").kind, DefinedSpec::TriggeredNew);
    EXPECT_EQ(DefinedSpec::parse("TriggeredNewCardLKICopy").kind, DefinedSpec::TriggeredNew);
    EXPECT_EQ(DefinedSpec::parse("TriggeredAttackerLKICopy").kind, DefinedSpec::TriggeredAttacker);
    EXPECT_TRUE(DefinedSpec::parse("TriggeredCard").usesTriggered());
    const DefinedSpec both = DefinedSpec::parse("Self & TriggeredCard");
    EXPECT_EQ(both.kind, DefinedSpec::Combined);
    ASSERT_EQ(both.parts.size(), 2);
    EXPECT_EQ(both.parts[0].kind, DefinedSpec::Self);
    EXPECT_EQ(both.parts[1].kind, DefinedSpec::Triggered);
    EXPECT_TRUE(both.isSupported());
    EXPECT_TRUE(both.usesTriggered());
    EXPECT_FALSE(both.needsTarget());
    const DefinedSpec three = DefinedSpec::parse("Targeted & Remembered & Self");
    EXPECT_EQ(three.parts.size(), 3);
    EXPECT_TRUE(three.needsTarget());
    EXPECT_TRUE(three.needsRemembered());
    EXPECT_TRUE(DefinedSpec::parse("Self & Valid Creature.YouCtrl").isSupported());
    EXPECT_FALSE(DefinedSpec::parse("Self & Valid Creature.YouCtrl").reasons("Fight", false).isEmpty());
    EXPECT_TRUE(DefinedSpec::parse("Self & Valid Creature.YouCtrl").reasons("Pump", true).isEmpty());
    // Imprinted is readable since CHOSEN-STATE (#232), so the combination is too.
    EXPECT_TRUE(DefinedSpec::parse("Self & Imprinted").isSupported());
    // A player part (Dawn's Truce: `You & Valid Permanent.YouCtrl`) is read for Pump only.
    const DefinedSpec withPlayer = DefinedSpec::parse("You & Valid Permanent.YouCtrl");
    EXPECT_TRUE(withPlayer.isSupported());
    EXPECT_TRUE(withPlayer.hasPlayerPart());
    EXPECT_TRUE(withPlayer.reasons("Pump", true).isEmpty());
    EXPECT_FALSE(withPlayer.reasons("Destroy", true).isEmpty());
    EXPECT_FALSE(DefinedSpec::parse("You & Mystery").isSupported());
}

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            out << a.reasons;
        }
    }
    return out;
}
bool supported(const char *ability, const char *extra = "")
{
    return reasonsOf(ability, extra).isEmpty();
}
} // namespace

// H10a: a Draw naming the chain's targeted player reads the same target the life links do.
TEST(DefinedSpecTest, TargetedPlayerDrawFollowsAnEarlierTarget)
{
    EXPECT_TRUE(supported("GainLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ D",
                          "SVar:D:DB$ Draw | Defined$ Targeted | NumCards$ 1"));
    // Targeted-without-target stays refused: nothing supplies the player.
    EXPECT_FALSE(supported("Draw | Defined$ Targeted | NumCards$ 1"));
    // A link's own ValidTgts$ supplies the player to a later Targeted (#1902).
    EXPECT_TRUE(supported("Draw | Defined$ Targeted | ValidTgts$ Player | NumCards$ 1 | SubAbility$ D",
                          "SVar:D:DB$ Draw | Defined$ Targeted"));
}

TEST(DefinedSpecTest, ParentTargetPlayerNeedsALoneTargetingParent)
{
    for (const char *api : {"LoseLife | LifeAmount$ 2", "GainLife | LifeAmount$ 2", "Draw | NumCards$ 1"}) {
        const QByteArray sub = QByteArray("SVar:D:DB$ ") + api + " | Defined$ ParentTarget";
        EXPECT_TRUE(supported("GainLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ D", sub.constData())) << api;
        // No earlier target at all.
        EXPECT_FALSE(supported("Draw | NumCards$ 1 | SubAbility$ D", sub.constData())) << api;
        // ParentTarget follows the latest targeted link across untargeted links (#1902).
        EXPECT_TRUE(supported("GainLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ M",
                              (QByteArray("SVar:M:DB$ Draw | NumCards$ 1 | SubAbility$ D\n") + sub).constData()))
            << api;
    }
    // Reason names the form.
    EXPECT_TRUE(reasonsOf("Draw | NumCards$ 1 | SubAbility$ D", "SVar:D:DB$ LoseLife | Defined$ ParentTarget")
                    .contains(QStringLiteral("defined:LoseLife.ParentTarget")));
}

// H10a: DealDamage, Discard and Sacrifice read `ParentTarget` the same way, behind a lone targeting parent.
TEST(DefinedSpecTest, ParentTargetOnDealDamageDiscardSacrifice)
{
    for (const char *api :
         {"DealDamage | NumDmg$ 2", "Discard | NumCards$ 1 | Mode$ TgtChoose", "Sacrifice | SacValid$ Creature"}) {
        const QByteArray sub = QByteArray("SVar:D:DB$ ") + api + " | Defined$ ParentTarget";
        EXPECT_TRUE(supported("GainLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ D", sub.constData()))
            << api
            << reasonsOf("GainLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ D", sub.constData())
                   .join(",")
                   .toStdString();
        EXPECT_FALSE(supported("Draw | NumCards$ 1 | SubAbility$ D", sub.constData())) << api;
        // ParentTarget follows the latest targeted link across untargeted links (#1902).
        EXPECT_TRUE(supported("GainLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ M",
                              (QByteArray("SVar:M:DB$ Draw | NumCards$ 1 | SubAbility$ D\n") + sub).constData()))
            << api;
    }
}

// H10b DRAW-UPTO: `Upto$ True` on a plain Draw is read (the drawer picks 0..NumCards); other forms stay manual.
TEST(DefinedSpecTest, DrawUptoPlainFormSupported)
{
    EXPECT_TRUE(supported("Draw | Defined$ Player | NumCards$ 7 | Upto$ True | AILogic$ OptionalDraw"));
    EXPECT_TRUE(supported("Draw | Defined$ You | NumCards$ 4 | Upto$ True"));
    EXPECT_FALSE(supported("Draw | Defined$ You | NumCards$ 4 | Upto$ Maybe"));
    EXPECT_FALSE(supported("Draw | Defined$ You | NumCards$ 4 | Upto$ True | RememberDrawn$ True"));
    EXPECT_TRUE(
        reasonsOf("Draw | Defined$ You | NumCards$ 4 | Upto$ Maybe").contains(QStringLiteral("param:Draw.Upto")));
}

// DR2a: TriggeredCard on a Discarded / Sacrificed trigger names the card in its new zone (the graveyard).
namespace
{
QStringList triggerReasons(const char *trigger, const char *svar)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nT:") + QString::fromLatin1(trigger) +
                         QStringLiteral(" | Execute$ Trig | TriggerZones$ Battlefield\nSVar:Trig:") +
                         QString::fromLatin1(svar) + QLatin1Char('\n');
    const CardScript script = CardScript::parse(text);
    return checkTriggerLine(script.faces[0], script.faces[0].triggers[0]);
}
} // namespace

TEST(DefinedSpecTest, DiscardedTriggerNamesTheCardInTheGraveyard)
{
    const char *exile = "DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Graveyard | Destination$ Exile";
    EXPECT_TRUE(triggerReasons("Mode$ Discarded | ValidCard$ Card.YouCtrl", exile).isEmpty());
    EXPECT_TRUE(triggerReasons("Mode$ Discarded | ValidCard$ Card.YouCtrl",
                               "DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Graveyard | Destination$ Hand")
                    .isEmpty());
    // Origin$ Hand is not where the discarded card is: since #2547 a named card's origin list is read, and the move
    // finds nothing in the hand and does nothing (as in Forge), so the line runs.
    EXPECT_EQ(triggerReasons("Mode$ Discarded | ValidCard$ Card.YouCtrl",
                             "DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Hand | Destination$ Exile"),
              QStringList{});
    // An origin the named-card reader does not list (the library) still stays manual.
    EXPECT_TRUE(triggerReasons("Mode$ Discarded | ValidCard$ Card.YouCtrl",
                               "DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Library | Destination$ Exile")
                    .contains(QStringLiteral("zone:ChangeZone.Origin.Library")));
}

TEST(DefinedSpecTest, SacrificedTriggerNamesTheCardInTheGraveyard)
{
    const char *exile = "DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Graveyard | Destination$ Exile";
    EXPECT_TRUE(triggerReasons("Mode$ Sacrificed | ValidCard$ Creature.Other | ValidPlayer$ You", exile).isEmpty());
    EXPECT_TRUE(triggerReasons("Mode$ Sacrificed | ValidCard$ Permanent.!token+OppCtrl",
                               "DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True | "
                               "Defined$ TriggeredCard")
                    .isEmpty());
    // The offer record hands the sacrificed card over in its new zone, so the link's Origin is not judged here;
    // a graveyard origin is what the resolver reads.
    EXPECT_TRUE(triggerReasons("Mode$ Sacrificed | ValidCard$ Creature.Other",
                               "DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Battlefield | Destination$ Exile")
                    .isEmpty());
}

TEST(DefinedSpecTest, CycledAndOtherEventsStillHaveNoNewCard)
{
    const char *exile = "DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Graveyard | Destination$ Exile";
    EXPECT_FALSE(triggerReasons("Mode$ Cycled | ValidCard$ Card.YouCtrl", exile).isEmpty());
}

// The other readers of the discarded / sacrificed card: an optional put-back, a paid copy, a paid return.
TEST(DefinedSpecTest, DiscardedAndSacrificedCardReadersBeyondExile)
{
    EXPECT_TRUE(triggerReasons("Mode$ Discarded | ValidCard$ Permanent.!token+OppCtrl | OptionalDecider$ You",
                               "DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True | "
                               "Defined$ TriggeredCard")
                    .isEmpty());
    EXPECT_TRUE(triggerReasons("Mode$ Discarded | ValidCard$ Card.YouCtrl",
                               "AB$ ChangeZone | Cost$ Sac<1/CARDNAME> | Defined$ TriggeredCard | Origin$ Graveyard | "
                               "Destination$ Hand")
                    .isEmpty());
    EXPECT_TRUE(triggerReasons("Mode$ Discarded | ValidCard$ Creature.YouOwn",
                               "AB$ CopyPermanent | Cost$ 2 U | Defined$ TriggeredCard | SetPower$ 4 | "
                               "SetToughness$ 4 | SetColor$ Black | SetCreatureTypes$ Zombie | TokenTapped$ True")
                    .isEmpty());
}

// DR2c: the player APIs of playerDefinedApis read Targeted / ParentTarget / TargetedController the same way.
namespace
{
struct PlayerApi
{
    const char *name;
    const char *params;
};
const PlayerApi kPlayerApis[] = {
    {"Mill", "NumCards$ 2"},
    {"Poison", "Num$ 1"},
    {"Shuffle", ""},
    {"Seek", "Num$ 1 | Type$ Creature"},
    {"Investigate", "Num$ 1"},
    {"SkipTurn", "NumTurns$ 1"},
    {"Discard", "NumCards$ 1 | Mode$ TgtChoose"},
    {"Sacrifice", "SacValid$ Creature"},
    {"LoseLife", "LifeAmount$ 2"},
    {"GainLife", "LifeAmount$ 2"},
    {"DealDamage", "NumDmg$ 2"},
};
QByteArray subLink(const PlayerApi &api, const char *form)
{
    return QByteArray("SVar:D:DB$ ") + api.name + " | " + api.params + " | Defined$ " + form;
}
const char *kPlayerParent = "GainLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ D";
const char *kCardParent = "Destroy | ValidTgts$ Creature | SubAbility$ D";
} // namespace

TEST(DefinedSpecTest, PlayerTableIsOneListForTheRulesAndTheResolver)
{
    for (const PlayerApi &api : kPlayerApis) {
        EXPECT_TRUE(playerDefinedApis().contains(QString::fromLatin1(api.name))) << api.name;
    }
    // Effects that read a card or an amount, not the chain's player, are not in it.
    for (const char *api : {"Pump", "Destroy", "Mana", "TapOrUntap", "Connive"}) {
        EXPECT_FALSE(playerDefinedApis().contains(QString::fromLatin1(api))) << api;
    }
}

TEST(DefinedSpecTest, TargetedAndParentTargetNameTheEarlierPlayerOnEveryPlayerApi)
{
    for (const PlayerApi &api : kPlayerApis) {
        for (const char *form : {"Targeted", "ParentTarget"}) {
            const QByteArray sub = subLink(api, form);
            EXPECT_TRUE(supported(kPlayerParent, sub.constData()))
                << api.name << " " << form << reasonsOf(kPlayerParent, sub.constData()).join(",").toStdString();
            // No earlier target: nothing supplies the player.
            EXPECT_FALSE(supported("Draw | NumCards$ 1 | SubAbility$ D", sub.constData())) << api.name << " " << form;
        }
        // ParentTarget follows the latest targeted link across untargeted links (#1902).
        const QByteArray parent = subLink(api, "ParentTarget");
        EXPECT_TRUE(supported("GainLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ M",
                              (QByteArray("SVar:M:DB$ Draw | NumCards$ 1 | SubAbility$ D\n") + parent).constData()))
            << api.name;
    }
}

TEST(DefinedSpecTest, TargetedControllerNamesTheEarlierCardsControllerOnEveryPlayerApi)
{
    for (const PlayerApi &api : kPlayerApis) {
        const QByteArray sub = subLink(api, "TargetedController");
        EXPECT_TRUE(supported(kCardParent, sub.constData()))
            << api.name << reasonsOf(kCardParent, sub.constData()).join(",").toStdString();
        EXPECT_FALSE(supported("Draw | NumCards$ 1 | SubAbility$ D", sub.constData())) << api.name;
    }
}

TEST(DefinedSpecTest, PlayerFormsOnOtherEffectsStayManualWithAReason)
{
    // Mana reads the chain's target as the player (#1902); DamageAll's Defined$ is still not a player API.
    EXPECT_TRUE(supported(kPlayerParent, "SVar:D:DB$ Mana | Produced$ C | Defined$ Targeted"));
    EXPECT_FALSE(
        supported(kPlayerParent, "SVar:D:DB$ DamageAll | NumDmg$ 2 | ValidCards$ Creature | Defined$ Targeted"));
    // With nothing targeted before, the form stays manual and the reason names the API.
    EXPECT_FALSE(supported("Draw | NumCards$ 1 | SubAbility$ D", "SVar:D:DB$ Mana | Produced$ C | Defined$ Targeted"));
    EXPECT_TRUE(reasonsOf("Draw | NumCards$ 1 | SubAbility$ D", "SVar:D:DB$ Mana | Produced$ C | Defined$ Targeted")
                    .contains(QStringLiteral("defined:Mana.Targeted")));
}

// DR2d: Defined$ TriggeredCard[LKICopy] on an Entered / TapsForMana trigger.
namespace
{
const char *kEntered = "Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature.YouCtrl";
const char *kTapsForMana = "Mode$ TapsForMana | ValidCard$ Land.YouCtrl";

struct TriggeredForm
{
    const char *api;
    const char *params;
};
const TriggeredForm kTriggeredForms[] = {
    {"Animate", "Types$ Creature | Power$ 2 | Toughness$ 2 | Duration$ Permanent"},
    {"GainControl", "NewController$ You"},
    {"Connive", "ConniveNum$ 1"},
    {"Endure", "Num$ 2"},
    {"PutCounter", "CounterType$ P1P1 | CounterNum$ 1"},
};

QByteArray triggeredLink(const TriggeredForm &form, const char *defined)
{
    return QByteArray("DB$ ") + form.api + " | Defined$ " + defined + " | " + form.params;
}
} // namespace

TEST(DefinedSpecTest, TriggeredCardFormsAreReadOnEnteredAndTapsForMana)
{
    for (const char *trigger : {kEntered, kTapsForMana}) {
        for (const TriggeredForm &form : kTriggeredForms) {
            for (const char *defined : {"TriggeredCard", "TriggeredCardLKICopy"}) {
                const QByteArray link = triggeredLink(form, defined);
                EXPECT_TRUE(triggerReasons(trigger, link.constData()).isEmpty())
                    << trigger << " " << link.constData() << " "
                    << triggerReasons(trigger, link.constData()).join(",").toStdString();
            }
        }
    }
}

TEST(DefinedSpecTest, TriggeredCardFormsNeedATriggerThatNamesACard)
{
    // A life-gain trigger names no card.
    for (const TriggeredForm &form : kTriggeredForms) {
        const QByteArray link = triggeredLink(form, "TriggeredCardLKICopy");
        EXPECT_FALSE(triggerReasons("Mode$ LifeGained | ValidPlayer$ You", link.constData()).isEmpty()) << form.api;
    }
    // A spell trigger names the spell on the stack: a reader that can act on it reads the form, the others stay
    // manual (the handler decides what it can do with a stack card).
    for (const TriggeredForm &form : kTriggeredForms) {
        const QByteArray link = triggeredLink(form, "TriggeredCardLKICopy");
        const bool manual = QString::fromLatin1(form.api) == QLatin1String("Connive") ||
                            QString::fromLatin1(form.api) == QLatin1String("Endure");
        EXPECT_EQ(triggerReasons("Mode$ SpellCast | ValidCard$ Card", link.constData()).isEmpty(), !manual) << form.api;
    }
    // Outside a trigger at all (a spell) the card is nowhere.
    EXPECT_FALSE(supported("Connive | Defined$ TriggeredCardLKICopy"));
    EXPECT_FALSE(supported("Endure | Defined$ TriggeredCardLKICopy | Num$ 1"));
}

TEST(DefinedSpecTest, TriggeredCardReasonNamesTheForm)
{
    const QStringList reasons =
        triggerReasons("Mode$ LifeGained | ValidPlayer$ You", "DB$ Connive | Defined$ TriggeredCardLKICopy");
    EXPECT_TRUE(reasons.join(",").contains(QStringLiteral("TriggeredCardLKICopy"))) << reasons.join(",").toStdString();
}

// DR2e: trigger player forms on GenericChoice, LosesGame and the reveal APIs.
namespace
{
const char *kUpkeep = "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player";
const char *kDamaged = "Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | CombatDamage$ True";
const char *kGenericChoice = "DB$ GenericChoice | Defined$ %1 | Choices$ A,B\n"
                             "SVar:A:DB$ LoseLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ Lose 1.\n"
                             "SVar:B:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ Gain 1.";

QStringList choiceReasons(const char *trigger, const char *who)
{
    const QString text = QString::fromLatin1(kGenericChoice).arg(QString::fromLatin1(who));
    const int split = text.indexOf(QLatin1Char('\n'));
    const QString svars = text.mid(split + 1);
    const QString link = text.left(split);
    const QString full = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nT:") + QString::fromLatin1(trigger) +
                         QStringLiteral(" | Execute$ Trig | TriggerZones$ Battlefield\nSVar:Trig:") + link +
                         QLatin1Char('\n') + svars + QLatin1Char('\n');
    const CardScript script = CardScript::parse(full);
    return checkTriggerLine(script.faces[0], script.faces[0].triggers[0]);
}
} // namespace

TEST(DefinedSpecTest, GenericChoiceNamesTheTriggeredPlayerWhereTheTriggerFillsIt)
{
    EXPECT_TRUE(choiceReasons(kUpkeep, "TriggeredPlayer").isEmpty())
        << choiceReasons(kUpkeep, "TriggeredPlayer").join(",").toStdString();
    EXPECT_TRUE(choiceReasons(kDamaged, "TriggeredTarget").isEmpty())
        << choiceReasons(kDamaged, "TriggeredTarget").join(",").toStdString();
    // A trigger that does not fill the field keeps the form manual, with the reason naming it.
    EXPECT_FALSE(choiceReasons("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature", "TriggeredPlayer")
                     .isEmpty());
    EXPECT_FALSE(choiceReasons(kUpkeep, "TriggeredTarget").isEmpty());
    EXPECT_TRUE(choiceReasons(kUpkeep, "Bogus").join(",").contains(QStringLiteral("defined:GenericChoice.Bogus")));
}

TEST(DefinedSpecTest, GenericChoiceTriggeredFormIsRefusedOutsideATrigger)
{
    EXPECT_FALSE(supported("GenericChoice | Defined$ TriggeredPlayer | Choices$ A,B",
                           "SVar:A:DB$ LoseLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ x\n"
                           "SVar:B:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ y"));
}

TEST(DefinedSpecTest, LosesGameNamesTheTriggeredTargetOrTheEarlierTarget)
{
    EXPECT_TRUE(triggerReasons(kDamaged, "DB$ LosesGame | Defined$ TriggeredTarget").isEmpty())
        << triggerReasons(kDamaged, "DB$ LosesGame | Defined$ TriggeredTarget").join(",").toStdString();
    EXPECT_FALSE(triggerReasons(kUpkeep, "DB$ LosesGame | Defined$ TriggeredTarget").isEmpty());
    EXPECT_TRUE(supported("Destroy | ValidTgts$ Creature | SubAbility$ D",
                          "SVar:D:DB$ LosesGame | Defined$ TargetedController"));
    EXPECT_TRUE(supported("GainLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ D",
                          "SVar:D:DB$ LosesGame | Defined$ Targeted"));
    EXPECT_FALSE(supported("LosesGame | Defined$ Targeted"));
}

TEST(DefinedSpecTest, RevealApisNameTheTriggeredPlayer)
{
    for (const char *link : {"DB$ Reveal | Defined$ TriggeredPlayer | NumCards$ 1",
                             "DB$ PeekAndReveal | Defined$ TriggeredPlayer | PeekAmount$ 1 | NoPeek$ True",
                             "DB$ SkipPhase | Defined$ TriggeredPlayer | Step$ Draw"}) {
        EXPECT_TRUE(triggerReasons(kUpkeep, link).isEmpty())
            << link << " " << triggerReasons(kUpkeep, link).join(",").toStdString();
        EXPECT_FALSE(
            triggerReasons("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature", link).isEmpty())
            << link;
    }
}

// DR2h: GenericChoice TempRemember$ Chooser hands the chooser to the picked branch as `Defined$ Remembered`, and
// FallbackAbility$ runs when no branch can be paid.
namespace
{
const char *kChooserBranches =
    "SVar:Sac:DB$ LoseLife | Defined$ Remembered | LifeAmount$ 3 | UnlessCost$ Sac<1/Permanent.nonLand> | "
    "UnlessPayer$ Remembered | SpellDescription$ a\n"
    "SVar:Disc:DB$ LoseLife | Defined$ Remembered | LifeAmount$ 3 | UnlessCost$ Discard<1/Card> | "
    "UnlessPayer$ Remembered | SpellDescription$ b\n"
    "SVar:Fall:DB$ LoseLife | Defined$ Remembered | LifeAmount$ 3\n";
}

TEST(DefinedSpecTest, TempRememberChooserLetsTheBranchesNameTheChooser)
{
    EXPECT_TRUE(
        supported("GenericChoice | Defined$ Opponent | TempRemember$ Chooser | Choices$ Sac,Disc", kChooserBranches))
        << reasonsOf("GenericChoice | Defined$ Opponent | TempRemember$ Chooser | Choices$ Sac,Disc", kChooserBranches)
               .join(",")
               .toStdString();
    EXPECT_TRUE(supported("GenericChoice | Defined$ Opponent | TempRemember$ Chooser | Choices$ Sac,Disc | "
                          "FallbackAbility$ Fall",
                          kChooserBranches));
}

TEST(DefinedSpecTest, RememberedInABranchStillNeedsTheTempRemember)
{
    // Without TempRemember nothing is remembered, so the branch's Remembered has no player.
    EXPECT_FALSE(supported("GenericChoice | Defined$ Opponent | Choices$ Sac,Disc", kChooserBranches));
}

TEST(DefinedSpecTest, TempRememberOtherThanChooserStaysManual)
{
    const QStringList why =
        reasonsOf("GenericChoice | Defined$ Opponent | TempRemember$ Chosen | Choices$ Sac,Disc", kChooserBranches);
    EXPECT_FALSE(why.isEmpty());
    EXPECT_TRUE(why.contains(QStringLiteral("param:GenericChoice.TempRemember")));
}

TEST(DefinedSpecTest, FallbackAbilityNeedsARealSVarAndOnlyBindsAChooserWithTempRemember)
{
    EXPECT_FALSE(supported("GenericChoice | Defined$ Opponent | TempRemember$ Chooser | Choices$ Sac,Disc | "
                           "FallbackAbility$ Missing",
                           kChooserBranches));
    // No TempRemember: the fallback is still read, it just has no chooser to bind.
    EXPECT_TRUE(supported("GenericChoice | Defined$ Opponent | Choices$ Sac,Disc | FallbackAbility$ Fall",
                          "SVar:Sac:DB$ LoseLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ a\n"
                          "SVar:Disc:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ b\n"
                          "SVar:Fall:DB$ LoseLife | Defined$ You | LifeAmount$ 3\n"));
    // Without TempRemember nothing is remembered, so a fallback that reads `Remembered` has no player.
    EXPECT_FALSE(supported("GenericChoice | Defined$ Opponent | Choices$ Sac,Disc | FallbackAbility$ Fall",
                           "SVar:Sac:DB$ LoseLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ a\n"
                           "SVar:Disc:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ b\n"
                           "SVar:Fall:DB$ LoseLife | Defined$ Remembered | LifeAmount$ 3\n"));
}

// DR2j: the reflexive trigger of an ImmediateTrigger carries the objects RememberObjects$ names, so a chain that reads
// them as Remembered is supported where those objects exist. Scripts are made-up cards.
namespace
{
bool reflexiveSupported(const char *carried, const char *trigger, const char *head)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:W\nTypes:Enchantment\n") + QString::fromLatin1(trigger) +
                         QStringLiteral("\nSVar:Imm:") + QString::fromLatin1(head) +
                         QStringLiteral(" | RememberObjects$ ") + QString::fromLatin1(carried) +
                         QStringLiteral(" | Execute$ Go\nSVar:Go:DB$ PutCounter | Defined$ Remembered | "
                                        "CounterType$ P1P1 | CounterNum$ 1\n");
    const rules::CardFace face = rules::CardScript::parse(text).faces[0];
    return face.triggers.size() == 1 && rules::checkTriggerLine(face, face.triggers[0]).isEmpty();
}
const char *kAttackTrigger =
    "T:Mode$ Attacks | ValidCard$ Creature | TriggerZones$ Battlefield | Execute$ Imm | TriggerDescription$ x";
const char *kEnterTrigger =
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ Imm | "
    "TriggerDescription$ x";
} // namespace

TEST(DefinedSpecTest, ReflexiveTriggerCarriesTheTriggeringAttacker)
{
    EXPECT_TRUE(reflexiveSupported("TriggeredAttackerLKICopy", kAttackTrigger, "DB$ ImmediateTrigger"));
    EXPECT_TRUE(reflexiveSupported("TriggeredAttacker", kAttackTrigger, "DB$ ImmediateTrigger"));
    // No attacker exists for a trigger of another event, so the chain's read of it stays manual.
    EXPECT_FALSE(reflexiveSupported("TriggeredAttackerLKICopy", kEnterTrigger, "DB$ ImmediateTrigger"));
}

// DR2j: the reflexive trigger also carries named players (TargetedPlayer, TriggeredPlayer, ChosenPlayer) and the
// card an earlier link chose (ChosenCard), read back as `Remembered` / `ChosenCard`.
namespace
{
QStringList reflexChain(const QString &body,
                        const char *trigger = "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                              "ValidCard$ Card.Self")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:W\nTypes:Enchantment\nT:") + QString::fromLatin1(trigger) +
                         QStringLiteral(" | Execute$ Start | TriggerDescription$ x\n") + body;
    const rules::CardFace face = rules::CardScript::parse(text).faces[0];
    return face.triggers.size() == 1 ? rules::checkTriggerLine(face, face.triggers[0]) : QStringList{"no trigger"};
}
} // namespace

TEST(DefinedSpecTest, ReflexiveTriggerCarriesTheTargetedPlayer)
{
    const QStringList reasons =
        reflexChain(QStringLiteral("SVar:Start:DB$ GainLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ Imm\n"
                                   "SVar:Imm:DB$ ImmediateTrigger | RememberObjects$ TargetedPlayer | Execute$ Go\n"
                                   "SVar:Go:DB$ Draw | Defined$ Remembered | NumCards$ 1\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(DefinedSpecTest, ReflexiveTriggerCarriesTheTriggeredPlayer)
{
    const QStringList reasons = reflexChain(
        QStringLiteral("SVar:Start:DB$ GainLife | Defined$ TriggeredPlayer | LifeAmount$ 1 | SubAbility$ Imm\n"
                       "SVar:Imm:DB$ ImmediateTrigger | RememberObjects$ TriggeredPlayer | Execute$ Go\n"
                       "SVar:Go:DB$ Draw | Defined$ Remembered | NumCards$ 1\n"),
        "Mode$ Phase | Phase$ Upkeep");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(DefinedSpecTest, ReflexiveTriggerCarriesTheChosenPlayer)
{
    const QStringList reasons =
        reflexChain(QStringLiteral("SVar:Start:DB$ ChoosePlayer | Defined$ You | Choices$ Player | SubAbility$ Imm\n"
                                   "SVar:Imm:DB$ ImmediateTrigger | RememberObjects$ ChosenPlayer | Execute$ Go\n"
                                   "SVar:Go:DB$ Draw | Defined$ Remembered | NumCards$ 1\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(DefinedSpecTest, ReflexiveTriggerCarriesTheChosenCard)
{
    const QStringList reasons = reflexChain(
        QStringLiteral("SVar:Start:DB$ ChooseCard | Defined$ You | Choices$ Creature | Amount$ 1 | SubAbility$ Imm\n"
                       "SVar:Imm:DB$ ImmediateTrigger | RememberObjects$ ChosenCard | Execute$ Go\n"
                       "SVar:Go:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(DefinedSpecTest, ReflexiveTriggerCarriesTheSacrificedOrDiscardedCard)
{
    const auto abilitySupported = [](const QString &line) {
        const QString text =
            QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact\nA:") + line + QLatin1Char('\n') +
            QStringLiteral("SVar:Go:DB$ GainLife | LifeAmount$ X\nSVar:X:TriggerRemembered$CardPower\n");
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        return s.abilities.size() == 1 && s.abilities[0].supported;
    };
    EXPECT_TRUE(abilitySupported(QStringLiteral(
        "AB$ ImmediateTrigger | Cost$ Sac<1/Creature.Other> | RememberObjects$ Sacrificed | Execute$ Go")))
        << "sacrificed";
    EXPECT_TRUE(abilitySupported(
        QStringLiteral("AB$ ImmediateTrigger | Cost$ Discard<1/Card> | RememberObjects$ Discarded | Execute$ Go")))
        << "discarded";
}

TEST(DefinedSpecTest, ReflexiveTriggerCarriesTheParentTargetOnlyAfterATargetingLink)
{
    const auto card = [](const char *first) {
        const QString text = QStringLiteral("Name:Test\nManaCost:W\nTypes:Sorcery\nA:SP$ ") +
                             QString::fromLatin1(first) +
                             QStringLiteral(" | SubAbility$ Imm\n"
                                            "SVar:Imm:DB$ ImmediateTrigger | RememberObjects$ Targeted | Execute$ Go\n"
                                            "SVar:Go:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | "
                                            "CounterNum$ 1\n");
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        return s.abilities.size() == 1 && s.abilities[0].supported;
    };
    EXPECT_TRUE(card("Pump | ValidTgts$ Creature | NumAtt$ 1"));
    EXPECT_FALSE(card("Pump | Defined$ Self | NumAtt$ 1")); // nothing was targeted: the chain reads nothing
}

// P4a: a branch spliced in after a link (GenericChoice choice, RollDice result, Clash arm) reads `Defined$ Targeted`
// from the targeted link before the branching link. Made-up scripts.
TEST(DefinedSpecTest, GenericChoiceBranchReadsTheEarlierTarget)
{
    const char *branches = "SVar:Pick:DB$ GenericChoice | Choices$ A,B\n"
                           "SVar:A:DB$ Animate | Defined$ Targeted | Types$ Plains | RemoveLandTypes$ True | "
                           "SpellDescription$ a\n"
                           "SVar:B:DB$ Animate | Defined$ Targeted | Types$ Island | RemoveLandTypes$ True | "
                           "SpellDescription$ b\n";
    EXPECT_TRUE(supported("TargetOnly | ValidTgts$ Land | SubAbility$ Pick", branches))
        << reasonsOf("TargetOnly | ValidTgts$ Land | SubAbility$ Pick", branches).join(",").toStdString();
    // Nothing targeted before the choice: the branches name no target.
    EXPECT_FALSE(supported("Draw | NumCards$ 1 | SubAbility$ Pick", branches));
}

TEST(DefinedSpecTest, RollDiceBranchReadsTheEarlierTarget)
{
    const char *branches = "SVar:Roll:DB$ RollDice | Sides$ 20 | ResultSubAbilities$ 1-9:Lib,10-20:Hand\n"
                           "SVar:Lib:DB$ ChangeZone | Defined$ Targeted | Origin$ Graveyard | Destination$ Hand\n"
                           "SVar:Hand:DB$ ChangeZone | Defined$ Targeted | Origin$ Graveyard | Destination$ Hand\n";
    EXPECT_TRUE(supported("TargetOnly | ValidTgts$ Instant.YouOwn | TgtZone$ Graveyard | SubAbility$ Roll", branches))
        << reasonsOf("TargetOnly | ValidTgts$ Instant.YouOwn | TgtZone$ Graveyard | SubAbility$ Roll", branches)
               .join(",")
               .toStdString();
    EXPECT_FALSE(supported("Draw | NumCards$ 1 | SubAbility$ Roll", branches));
}

TEST(DefinedSpecTest, ClashArmReadsTheEarlierTarget)
{
    const char *arms = "SVar:Clash:DB$ Clash | WinSubAbility$ More\n"
                       "SVar:More:DB$ Pump | Defined$ Targeted | NumAtt$ +2 | NumDef$ +2\n";
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | NumAtt$ +1 | SubAbility$ Clash", arms))
        << reasonsOf("Pump | ValidTgts$ Creature | NumAtt$ +1 | SubAbility$ Clash", arms).join(",").toStdString();
    EXPECT_FALSE(supported("Draw | NumCards$ 1 | SubAbility$ Clash", arms));
}

// P4b: `Defined$ ValidGraveyard <selector>` names every matching graveyard card; only ChangeZone from a graveyard reads
// it.
TEST(DefinedSpecTest, ValidGraveyardParsesAndIsReadByChangeZoneOnly)
{
    const DefinedSpec spec = DefinedSpec::parse("ValidGraveyard Creature.YouOwn+ThisTurnEnteredFrom_Battlefield");
    EXPECT_EQ(spec.kind, DefinedSpec::ValidGraveyard);
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.reasons("ChangeZone", false).isEmpty());
    EXPECT_EQ(spec.reasons("Pump", true), QStringList{QStringLiteral("defined:Pump.") + spec.form});
    EXPECT_FALSE(DefinedSpec::parse("ValidGraveyard Creature.Bogus$Prop").isSupported());
    EXPECT_FALSE(DefinedSpec::parse("ValidGraveyard ").isSupported());
    // A part of a combined value: judged per API (ChangeZone reads it, Pump refuses the whole form).
    const DefinedSpec both = DefinedSpec::parse("Self & ValidGraveyard Creature");
    EXPECT_EQ(both.kind, DefinedSpec::Combined);
    EXPECT_TRUE(both.reasons("ChangeZone", false).isEmpty());
    EXPECT_EQ(both.reasons("Pump", true), QStringList{QStringLiteral("defined:Pump.Self & ValidGraveyard Creature")});
}

TEST(DefinedSpecTest, ChangeZoneValidGraveyardSupportCheck)
{
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                          "Defined$ ValidGraveyard Creature.YouOwn+ThisTurnEnteredFrom_Battlefield"));
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True | "
                          "Defined$ ValidGraveyard Creature.ThisTurnEntered"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Hand | Destination$ Battlefield | Defined$ ValidGraveyard Creature"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ Creature | "
                           "Defined$ ValidGraveyard Aura.YouOwn"));
    EXPECT_FALSE(supported("Pump | NumAtt$ 1 | Defined$ ValidGraveyard Creature"));
    EXPECT_FALSE(supported("Destroy | Defined$ ValidGraveyard Creature"));
}

// P4b: CopyPermanent `Defined$ Valid <selector>` copies every battlefield permanent the selector names.
TEST(DefinedSpecTest, CopyPermanentValidSelectorSupportCheck)
{
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Valid Creature.YouCtrl+token+ThisTurnEntered"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Valid Artifact.YouCtrl | TokenTapped$ True"));
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Valid Creature.Bogus$Prop"));
    // #2637: the selector's copies can enter attacking, but only for the caster.
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Valid Creature.YouCtrl | TokenAttacking$ True"));
    EXPECT_TRUE(
        reasonsOf("CopyPermanent | Defined$ Valid Creature.YouCtrl | TokenAttacking$ True | Controller$ Opponent")
            .contains("param:CopyPermanent.TokenAttacking"));
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Valid Creature.YouCtrl | Controller$ Opponent"));
    // #2508: the CopyPermanent handler copies the zone-scoped subjects too. Clone's Valid subject is read since #2222.
    EXPECT_TRUE(supported("CopyPermanent | Defined$ ValidExile Card.YouOwn"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ ValidGraveyard Creature"));
    EXPECT_FALSE(supported("CopyPermanent | Defined$ ValidSideboard Creature"));
    // t8-183: the handler plans the host of the source's attachment.
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Enchanted"));
    // #2415 made Defined$ Imprinted supported (the handler copies the imprinted cards), and #2508 Sacrificed.
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Imprinted"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Sacrificed"));
    EXPECT_TRUE(supported("Clone | Defined$ Valid Creature.YouCtrl"));
}
