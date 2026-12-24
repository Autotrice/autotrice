// t8-214: the remaining single options of the Still manual list. Scripts are made-up cards; each form is the shape a
// real card raises. A form the server reads has its behavioural test here; a form it does not is pinned to its exact
// reason so the gap cannot change silently (the reason and what is missing are named in the PR's Still manual).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}

/// Every reason a whole face raises: its static/replacement vetoes and each ability's own.
QStringList faceReasons(const FaceSupport &support)
{
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

bool allSupported(const FaceSupport &support)
{
    bool any = false;
    for (const AbilitySupport &ability : support.abilities) {
        any = true;
        if (!ability.supported) {
            return false;
        }
    }
    return any && !support.vetoed;
}

bool supported(const char *ability, const char *extra = "")
{
    return reasonsOf(ability, extra).isEmpty();
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}

} // namespace

// ---------------------------------------------------------------- Protection (Opal Titan)
// `Gains$ Defined TriggeredCard` protects from each colour of the spell the trigger is about, and
// `Duration$ Permanent` keeps the buff until the permanent leaves the battlefield.

TEST(T8_214RemainingSingleOptions, ProtectionReadsTriggeredCardForPermanent)
{
    const QString opalTitan = QStringLiteral(
        "Name:Test Opal\nManaCost:3 W\nTypes:Enchantment\n"
        "T:Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ Opponent | Execute$ TrigAnimate | "
        "TriggerZones$ Battlefield\n"
        "SVar:TrigAnimate:DB$ Animate | Defined$ Self | Types$ Creature,Giant | Power$ 4 | Toughness$ 4 | "
        "RemoveCardTypes$ True | RemoveCreatureTypes$ True | Duration$ Permanent | SubAbility$ DBProtection\n"
        "SVar:DBProtection:DB$ Protection | Gains$ Defined TriggeredCard | Duration$ Permanent | "
        "ConditionDefined$ TriggeredCard | ConditionPresent$ Card.nonColorless\n");
    EXPECT_TRUE(allSupported(checkSupport(CardScript::parse(opalTitan).faces[0])));
}

TEST(T8_214RemainingSingleOptions, ProtectionOtherDurationsStayManual)
{
    // The buff only knows the default (until end of turn) and Permanent.
    const QStringList reasons = reasonsOf("Protection | Gains$ Defined TriggeredCard | Duration$ UntilNextTurn");
    EXPECT_TRUE(has(reasons, "param:Protection.Duration")) << joined(reasons);
}

TEST(T8_214RemainingSingleOptions, ProtectionUnreadGainsStayManual)
{
    // Only the triggered card of the event is read; another defined value stays manual.
    const QStringList reasons = reasonsOf("Protection | Gains$ Defined TriggeredTarget | Duration$ Permanent");
    EXPECT_TRUE(has(reasons, "param:Protection.Gains")) << joined(reasons);
}

// ---------------------------------------------------------------- Still manual forms
// These pin the reasons the cards below still raise. Each one needs a piece the server does not have; the PR says
// which under Still manual.

TEST(T8_214RemainingSingleOptions, PutCounterChoicesWithSubjectStaysManual)
{
    // Aven Courier / Gluntch: the pick is a second subject beside the target or Defined$ (and Chooser$/Placer$ ask
    // another player). The server only picks for the link's own subject.
    const QStringList reasons =
        reasonsOf("PutCounter | ValidTgts$ Permanent.YouCtrl | CounterType$ P1P1 | Choices$ Permanent.YouCtrl | "
                  "PutOnDefined$ Targeted | OnlyNewKind$ True");
    EXPECT_TRUE(has(reasons, "param:PutCounter.Choices-with-subject")) << joined(reasons);
}

TEST(T8_214RemainingSingleOptions, DrawUptoWithRememberDrawnStaysManual)
{
    // Truce: the up-to draw is planned by the RememberDrawn draw handler, which draws the full amount.
    const QStringList reasons =
        reasonsOf("Draw | Defined$ Player | Upto$ True | NumCards$ 2 | RememberDrawn$ AllReplaced");
    EXPECT_TRUE(has(reasons, "param:Draw.Upto")) << joined(reasons);
}

TEST(T8_214RemainingSingleOptions, DrawnTriggerCardTypeStaysManual)
{
    // Darigaaz's Whelp: a Drawn trigger only reads whose card was drawn; the drawn card's type is not in the event.
    const QString script =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Dragon\n"
                       "T:Mode$ Drawn | ValidCard$ Card.YouOwn+Dragon | TriggerZones$ Battlefield | Execute$ DBPump\n"
                       "SVar:DBPump:DB$ Pump | Defined$ Self\n");
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    const QStringList reasons = support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
    EXPECT_TRUE(has(reasons, "trigger-valid:ValidCard.Card.YouOwn+Dragon")) << joined(reasons);
}

TEST(T8_214RemainingSingleOptions, CloneChoicesStaysManual)
{
    // Valki: a ChoiceZone$ pick whose selector reads the exiled set and X.
    const QStringList reasons = reasonsOf("Clone | ChoiceZone$ Exile | Choices$ Card.Creature+ExiledWithSource+cmcEQX");
    EXPECT_TRUE(has(reasons, "valid:Clone.Choices")) << joined(reasons);
}

TEST(T8_214RemainingSingleOptions, GainsAbilitiesOfTopLibraryIsRead)
{
    // Skill Borrower: the grant reads the top card of a library, so the Library zone is read from its top card.
    const QString script =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\n"
                       "S:Mode$ Continuous | AffectedDefined$ Self | GainsAbilitiesOf$ "
                       "Creature.TopLibrary+YouCtrl,Artifact.TopLibrary+YouCtrl | GainsAbilitiesOfZones$ Library\n");
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    const QStringList reasons = faceReasons(support);
    EXPECT_FALSE(has(reasons, "valid:Creature.TopLibrary+YouCtrl,Artifact.TopLibrary+YouCtrl")) << joined(reasons);
    EXPECT_FALSE(has(reasons, "zone:Library")) << joined(reasons);
}

TEST(T8_214RemainingSingleOptions, DigChoserChosenPlayerStaysManual)
{
    // Memories Returning: a Dig that chooses an opponent and a later Dig that lets that player pick.
    const QStringList reasons =
        reasonsOf("Dig | DigNum$ 2 | Choser$ ChosenPlayer | SetChosenPlayer$ True | DestinationZone$ Library");
    EXPECT_TRUE(has(reasons, "param:Dig.Choser")) << joined(reasons);
}

TEST(T8_214RemainingSingleOptions, PlayControlledByPlayerStaysManual)
{
    // Word of Command: another player plays the chosen card under the caster's control.
    const QStringList reasons = reasonsOf("Play | Defined$ ChosenCard | Controller$ TargetedPlayer | "
                                          "ControlledByPlayer$ You");
    EXPECT_TRUE(has(reasons, "param:Play.ControlledByPlayer")) << joined(reasons);
}
