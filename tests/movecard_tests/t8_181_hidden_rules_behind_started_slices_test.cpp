/** @file t8_181_hidden_rules_behind_started_slices_test.cpp
 *  @brief t8-181-hidden-rules-behind-started-slices: every rule a probe found inside a body that an earlier slice
 *         opens is still unraised for its faces here, because the body's own refusal comes first. Pins each face's
 *         current refusal (the PR's "Next" list) and the rules it hides, so the next slice notices when a body opens.
 *  @ingroup Tests
 */

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using rules::FaceSupport;

/// The probe's groups: the slice that opens the body, its faces, and the rules the probe found inside that body.
struct Group
{
    const char *slice;
    QStringList faces;
    QStringList rules;
};

const QList<Group> &groups()
{
    static const QList<Group> all = {
        {"t8-003",
         {"Blue, Loyal Raptor", "Firestorm Phoenix", "Frankenstein's Monster", "Indominus Rex, Alpha",
          "Nephalia Academy", "River Song's Diary", "Rod of Absorption"},
         {"param:ChangeZone.ExiledWithEffectSource", "param:PutCounter.EachFromSource", "trigger:remembered",
          "param:PutCounter.SplitAmount", "param:PutCounter.SharedKeywordsDefined", "param:PutCounter.SharedKeywords",
          "param:Reveal.RevealDefined"}},
        {"t8-005",
         {"Fluros of Myra's Marvels", "Intruder's Inquisition"},
         {"choosenumber:unused", "param:Discard.ConditionCheckSVar"}},
        {"t8-006", {"Vesuvan Shapeshifter"}, {"param:Clone.AddColors", "duration:UntilFacedown"}},
        {"t8-007",
         {"Bitter Feud", "Brace for Impact", "Deflecting Palm", "Gatta and Luzzu", "Jared Carthalion",
          "New Way Forward", "Phyrexian Vindicator", "Soul-Scar Mage", "Vigor"},
         {"defined:PutCounter.You", "defined:DealDamage.ChosenCardController",
          "param:ImmediateTrigger.RememberSVarAmount", "valid:ChoosePlayer.Choices.NonChosenPlayer"}},
        {"t8-015", {"Tivit, Seller of Secrets"}, {"expr:Investigate.Num"}},
        {"t8-029", {"Gollum, Scheming Guide"}, {"defined:ChooseType.ChosenPlayer"}},
        {"t8-038",
         {"Bloodthirsty Adversary", "Hawkeye, Master Marksman", "Intrepid Adversary", "Lamplight Phoenix",
          "Primal Adversary", "Spectral Adversary", "Tainted Adversary", "Tranquil Frillback"},
         {"param:ImmediateTrigger.Announce", "param:ImmediateTrigger.ConditionCheckSVar",
          "param:ImmediateTrigger.RememberSVarAmount", "param:ImmediateTrigger.AnnounceMax",
          "defined:ChangeZone.ExiledCards"}},
        {"t8-049", {"The Ruinous Powers"}, {"defined:Dig.ChosenPlayer"}},
        {"t8-060", {"Divergent Transformations"}, {"defined:DigUntil.ImprintedController", "dig:player"}},
        {"t8-062",
         {"Kindle the Carnage", "Prisoner's Dilemma"},
         {"param:DamageAll.ConditionPresent", "defined:DealDamage.Opponent.NotedForSilence"}},
        {"t8-113",
         {"Dawnbreak Reclaimer", "Myr Welder"},
         {"defined:ChooseCard.ChosenPlayer", "param:Bookkeeping.ForgetImprinted"}},
    };
    return all;
}

/// Faces whose body is still refused as a whole, and the reason family the dump raises for them (the "Next" list).
struct RefusedBody
{
    const char *face;
    const char *family; ///< "replacement"
};

const QList<RefusedBody> &refusedBodies()
{
    static const QList<RefusedBody> all = {
        {"Blue, Loyal Raptor", "replacement"},
        {"Firestorm Phoenix", "replacement"},
        {"Frankenstein's Monster", "replacement"},
        {"Indominus Rex, Alpha", "replacement"},
        {"Bitter Feud", "replacement"},
        {"New Way Forward", "replacement"},
    };
    return all;
}

QStringList reasonsOf(const FaceSupport &support)
{
    QStringList out = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        out += ability.reasons;
    }
    out.removeDuplicates();
    return out;
}

bool haveCardsfolder()
{
    return !qEnvironmentVariable("FORGE_CARDSFOLDER").isEmpty();
}

const rules::CardScriptLibrary &cardsfolder()
{
    static rules::CardScriptLibrary library;
    static const int files = library.index(qEnvironmentVariable("FORGE_CARDSFOLDER"));
    (void)files;
    return library;
}

/// The face a name lookup lands on (a single-faced card's lookup has face -1).
const rules::CardFace *faceByName(const QString &name)
{
    const auto lookup = cardsfolder().find(name);
    if (!lookup) {
        return nullptr;
    }
    const QList<rules::CardFace> &faces = lookup.script->faces;
    const int index = lookup.face >= 0 ? lookup.face : 0;
    return index < faces.size() ? &faces[index] : nullptr;
}

} // namespace

// Each rule the probe found inside a body is still not raised for the faces of that body: the opening slice has not
// exposed the inner line yet. When one appears, this fails and names the face, the rule and the group to move it to.
TEST(T8_181, ListedRulesAreNotRaisedForTheirFaces)
{
    if (!haveCardsfolder()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to run against the Forge scripts";
    }
    for (const Group &group : groups()) {
        for (const QString &name : group.faces) {
            const rules::CardFace *face = faceByName(name);
            if (!face) {
                ADD_FAILURE() << name.toStdString() << " (from " << group.slice << ") is not in the cardsfolder";
                continue;
            }
            const QStringList reasons = reasonsOf(rules::checkSupport(*face));
            for (const QString &rule : group.rules) {
                EXPECT_FALSE(reasons.contains(rule))
                    << name.toStdString() << " (" << group.slice << ") now raises " << rule.toStdString()
                    << "; the body opened, so this rule needs a reader (or a Still manual entry)";
            }
        }
    }
}

// The faces the probe listed for a still-refused body keep that whole-body refusal: the inner rules stay hidden
// until the opening slice's own allow-list takes the body API.
TEST(T8_181, RefusedBodiesStayRefusedAsAWhole)
{
    if (!haveCardsfolder()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to run against the Forge scripts";
    }
    for (const RefusedBody &entry : refusedBodies()) {
        const rules::CardFace *face = faceByName(QString::fromLatin1(entry.face));
        if (!face) {
            ADD_FAILURE() << entry.face << " is not in the cardsfolder";
            continue;
        }
        const FaceSupport support = rules::checkSupport(*face);
        const QString prefix = QString::fromLatin1(entry.family) + QLatin1Char(':');
        bool found = false;
        for (const QString &reason : reasonsOf(support)) {
            found = found || reason.startsWith(prefix);
        }
        EXPECT_TRUE(found) << entry.face << " no longer raises a " << entry.family
                           << " reason; its body opened, move it off the Next list";
    }
}

// Faces that left the Next list: Phyrexian Vindicator's prevention line is read since #2848 and Vesuvan Shapeshifter's
// turn-face-up line since #2911. The NumTimes trigger costs are read since #3470 (trigger_cost_test pays one), and
// Deflecting Palm's shield since #3661 and Nephalia Academy's reveal and discard replacement since #3730. River Song's
// Diary and Rod of Absorption exile the spell instead since #4061. Olag, Ludevic's Hubris copies a card exiled with it
// since its transform replacement is run (Clone from exile, then PutCounter). Nothing else on these cards is refused.
TEST(T8_181, OpenedBodiesRaiseNoReason)
{
    if (!haveCardsfolder()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to run against the Forge scripts";
    }
    for (const char *name :
         {"Phyrexian Vindicator", "Vesuvan Shapeshifter", "Bloodthirsty Adversary", "Hawkeye, Master Marksman",
          "Intrepid Adversary", "Primal Adversary", "Spectral Adversary", "Tainted Adversary", "Tranquil Frillback",
          "Deflecting Palm", "Nephalia Academy", "River Song's Diary", "Rod of Absorption", "Olag, Ludevic's Hubris"}) {
        const rules::CardFace *face = faceByName(QString::fromLatin1(name));
        ASSERT_NE(face, nullptr) << name;
        const QStringList reasons = reasonsOf(rules::checkSupport(*face));
        EXPECT_TRUE(reasons.isEmpty()) << name << ": " << reasons.join(",").toStdString();
    }
}

// The hiding mechanism itself, with a made-up script: a Moved replacement body stops at the event's API allow-list,
// so the PutCounter parameters inside (the rules t8-003 was expected to expose) are never read.
TEST(T8_181, MovedBodyStopsBeforePutCounterParams)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:Test Hidden Counters\n"
        "ManaCost:2 G\n"
        "Types:Creature Dinosaur\n"
        "PT:3/3\n"
        "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBOut\n"
        "SVar:DBOut:DB$ PutCounter | Defined$ ReplacedCard | ETB$ True | CounterType$ P1P1 | EachFromSource$ True\n"));
    ASSERT_FALSE(script.faces.isEmpty());
    const FaceSupport support = rules::checkSupport(script.faces[0]);
    EXPECT_TRUE(support.vetoReasons.contains(QStringLiteral("replacement:Moved.PutCounter")))
        << support.vetoReasons.join(',').toStdString();
    EXPECT_FALSE(reasonsOf(support).contains(QStringLiteral("param:PutCounter.EachFromSource")));
}
