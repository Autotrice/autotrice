// A registered family's link accepts ConditionCheckSVar$ / ConditionSVarCompare$ (the resolver gates every link before
// its handler plans), except where the count can't be judged: an unreadable count, a Remembered count, a count an
// earlier link may change, a computed amount read after an earlier link, and Optional$ with a condition that needs
// reading again when the step runs but can't be.
#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kApis[][2] = {
    {"Mana", "DB$ Mana | Produced$ R | Amount$ 2"},
    {"MultiplyCounter", "DB$ MultiplyCounter | Defined$ Self | CounterType$ P1P1"},
    {"MakeCard", "DB$ MakeCard | Conjure$ True | Name$ Dig Up the Body | Zone$ Hand"},
    {"Investigate", "DB$ Investigate"},
    {"UntapAll", "DB$ UntapAll | ValidCards$ Creature.YouCtrl"},
    {"TapAll", "DB$ TapAll | ValidCards$ Creature.attacking"},
    {"DigUntil", "DB$ DigUntil | Valid$ Creature | FoundDestination$ Hand | RevealedDestination$ Library"},
    {"CopySpellAbility", "DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ 1"},
    {"CopyPermanent", "DB$ CopyPermanent | Defined$ Self"},
};

/// The reasons of the chain `AB$ <first> -> Gate`, where Gate is @p link with a condition on SVar X = @p count.
/// @p extra may continue the chain with `SubAbility$ Later`, an ungated draw of X cards: its amount is not a literal,
/// so it is never taken as independent of the gated link (#3210).
QStringList chain(const QString &first, const QString &link, const QString &count, const QString &extra = QString())
{
    CardFace face;
    face.svars.insert("Gate", link + " | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ3" + extra);
    face.svars.insert("X", count);
    face.svars.insert("Later", "DB$ Draw | NumCards$ X");
    return checkAbilityChain(face, ScriptAbility::parse(first));
}

QStringList alone(const QString &link, const QString &count, const QString &extra = QString())
{
    const QMap<QString, QString> svars = {{"X", count}};
    return checkAbilityLink(ScriptAbility::parse(link + " | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ3" + extra),
                            false, &svars);
}

bool hasReason(const QStringList &reasons, const QString &prefix)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(prefix)) {
            return true;
        }
    }
    return false;
}

const QString kDraw = "AB$ Draw | Cost$ T | SubAbility$ Gate";
} // namespace

TEST(RegisteredConditionSvar, EveryFamilyAcceptsAReadableCount)
{
    for (const auto &[api, link] : kApis) {
        EXPECT_EQ(alone(link, "Count$ResolvedThisTurn"), QStringList{}) << api;
        EXPECT_EQ(chain(kDraw, link, "Count$ResolvedThisTurn"), QStringList{}) << api;
    }
}

TEST(RegisteredConditionSvar, AnUnreadableCountIsRefused)
{
    for (const auto &[api, link] : kApis) {
        EXPECT_FALSE(alone(link, "Count$NoSuchThing").isEmpty()) << api;
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(QString(link) + " | ConditionCheckSVar$ X")).isEmpty())
            << api; // no SVars at all
        const QMap<QString, QString> none;
        EXPECT_FALSE(
            checkAbilityLink(ScriptAbility::parse(QString(link) + " | ConditionCheckSVar$ Missing"), false, &none)
                .isEmpty())
            << api;
    }
}

TEST(RegisteredConditionSvar, ACountAnEarlierLinkMayChangeIsReadWhenTheStepRuns)
{
    // F1-3: the resolver guards the link and reads the count again when the step runs, so it stands after any link.
    for (const auto &[api, link] : kApis) {
        EXPECT_EQ(chain(kDraw, link, "Count$ValidHand Card.YouOwn"), QStringList{}) << api;
        EXPECT_EQ(chain(kDraw, link, "Count$LifeYouGainedThisTurn"), QStringList{}) << api;
        EXPECT_EQ(chain(kDraw, link, "Count$Monarch.1.0"), QStringList{}) << api;
        EXPECT_EQ(chain(kDraw, link, "Count$PromisedGift.1.0"), QStringList{}) << api;
        EXPECT_EQ(chain(kDraw, link, "Count$ResolvedThisTurn"), QStringList{}) << api;
    }
    // The same board count is fine on the first link.
    EXPECT_EQ(alone(kApis[1][1], "Count$ValidGraveyard Card.YouOwn$CardTypes"), QStringList{});
}

TEST(RegisteredConditionSvar, APlainCounterLinkIsGuardedSinceF15)
{
    // F1-5 (#1069): the resolver wraps a plain PutCounter / RemoveCounter with a fixed counter type in a guard, so the
    // gate is read when the step is reached. link_facts_resolve_test (PlainCounterBehindACounter...) resolves it.
    CardFace face;
    face.svars.insert("Gate", "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
                              "ConditionPresent$ Creature.YouCtrl | PresentCompare$ GE3");
    const QStringList reasons = checkAbilityChain(face, ScriptAbility::parse("DB$ Token | TokenScript$ w_1_1_soldier | "
                                                                             "SubAbility$ Gate"));
    EXPECT_FALSE(hasReason(reasons, "condition:after-")) << reasons.join(' ').toStdString();
    // Still manual: a counter of any kind is not a fixed subject the guard can re-read.
    CardFace any;
    any.svars.insert("Gate", "DB$ PutCounter | Defined$ Self | CounterType$ Any | CounterNum$ 1 | "
                             "ConditionPresent$ Creature.YouCtrl | PresentCompare$ GE3");
    EXPECT_TRUE(hasReason(checkAbilityChain(any, ScriptAbility::parse("DB$ Token | TokenScript$ w_1_1_soldier | "
                                                                      "SubAbility$ Gate")),
                          "condition:after-"));
}

TEST(RegisteredConditionSvar, ARememberedCountIsRefusedUnlessItIsAProducersSize)
{
    const QString rememberDraw = "AB$ Draw | RememberDrawn$ True | SubAbility$ Gate";
    for (const auto &[api, link] : kApis) {
        // F1 (#1351): the size of what an earlier link remembered is measured when the link is planned.
        EXPECT_FALSE(hasReason(chain(rememberDraw, link, "Count$RememberedSize"), "condition:Remembered")) << api;
        // A selector over the resolve's remembered references is not handed to the guard, so it stays manual.
        EXPECT_TRUE(hasReason(chain(rememberDraw, link, "Count$Valid Card.IsRemembered"), "condition:Remembered"))
            << api;
        EXPECT_TRUE(hasReason(chain(kDraw, link, "Count$RememberedSize"), "condition:Remembered")) << api;
    }
}

TEST(RegisteredConditionSvar, AComputedAmountAfterAnEarlierLinkIsRefused)
{
    // The count is a trigger value and Amount$ reads the source's power. The server plans the source's own +1/+1
    // counters ahead of the amount (#3448; triggered_mana_spent_test resolves it) ...
    CardFace face;
    face.svars.insert("Gate", "DB$ Mana | Produced$ R | Amount$ Y | ConditionCheckSVar$ X | ConditionSVarCompare$ GE5");
    face.svars.insert("X", "TriggeredCard$CastTotalManaSpent");
    face.svars.insert("Y", "Count$CardPower");
    const QStringList reasons = checkAbilityChain(
        face, ScriptAbility::parse("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
                                   "SubAbility$ Gate"));
    EXPECT_FALSE(hasReason(reasons, "condition:after-")) << reasons.join(' ').toStdString();
    // ... but not another counter kind, another card's counters or a pump.
    for (const char *earlier :
         {"DB$ PutCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1 | SubAbility$ Gate",
          "DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | "
          "SubAbility$ Gate",
          "DB$ Pump | Defined$ Self | NumAtt$ 1 | SubAbility$ Gate"}) {
        EXPECT_TRUE(
            hasReason(checkAbilityChain(face, ScriptAbility::parse(QString::fromLatin1(earlier))), "condition:after-"))
            << earlier;
    }
    // An amount the counter can't change is the same before and after it (#2596) ...
    face.svars.insert("Y", "Count$YourLifeTotal");
    const QString counter = "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ Gate";
    EXPECT_FALSE(hasReason(checkAbilityChain(face, ScriptAbility::parse(counter)), "condition:after-"));
    // ... but not after a link that changes it.
    EXPECT_TRUE(hasReason(
        checkAbilityChain(face, ScriptAbility::parse("DB$ GainLife | Defined$ You | LifeAmount$ 2 | SubAbility$ Gate")),
        "condition:after-"));
}

TEST(RegisteredConditionSvar, OptionalWithAConditionIsRefusedOnlyWhenItCannotBeReadAgain)
{
    const QString later = " | Optional$ True | SubAbility$ Later";
    for (const auto &[api, link] : kApis) {
        // #2723: a count the draw can't change can be asked about beside the gate.
        EXPECT_EQ(chain(kDraw, link, "Count$ResolvedThisTurn", " | Optional$ True"), QStringList{}) << api;
        EXPECT_FALSE(hasReason(chain(kDraw, link, "Count$ResolvedThisTurn", later), "condition:Optional")) << api;
        // The draw changes the hand, and the ungated link after the gate keeps it from being read again.
        EXPECT_TRUE(hasReason(chain(kDraw, link, "Count$ValidHand Card.YouOwn", later), "condition:Optional")) << api;
    }
}

TEST(RegisteredConditionSvar, AManaAbilityKeepsItsCondition)
{
    // `AB$ Mana` is resolved by server_mana, which does not run the link gate.
    EXPECT_FALSE(alone("AB$ Mana | Cost$ T | Produced$ R", "Count$ResolvedThisTurn").isEmpty());
}

TEST(RegisteredConditionSvar, TheSampleCardsFollowTheirScripts)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const auto supported = [&](const QString &file) {
        QFile f(folder + "/" + file);
        EXPECT_TRUE(f.open(QIODevice::ReadOnly)) << file.toStdString();
        const CardScript script = CardScript::parse(QString::fromUtf8(f.readAll()));
        QStringList all;
        for (const CardFace &face : script.faces) {
            for (const AbilitySupport &ability : checkSupport(face).abilities) {
                all += ability.reasons;
            }
        }
        return all;
    };
    // Cards whose conditioned link must no longer be what blocks them (other links may still).
    for (const char *file :
         {"a/ashling_flame_dancer.txt", "o/omnath_locus_of_creation.txt", "s/soulbright_seeker.txt",
          "s/scythecat_cub.txt", "j/jake_sisko_war_correspondent.txt", "n/nissa_leyline_tamer.txt",
          "n/nissa_resurgent_animist.txt", "c/court_of_garenbrig.txt", "o/omnivorous_flytrap.txt",
          "s/syndicate_recruiter.txt", "d/drag_the_canal.txt", "b/betor_kin_to_all.txt", "m/motivated_pony.txt",
          "c/clinging_mists.txt", "l/lumarets_favor.txt", "c/coiling_rebirth.txt"}) {
        const QStringList reasons = supported(file);
        std::cout << "SAMPLE " << file << ": " << (reasons.isEmpty() ? "supported" : reasons.join(",").toStdString())
                  << std::endl;
        EXPECT_FALSE(hasReason(reasons, "param:Mana.Condition") || hasReason(reasons, "param:DigUntil.Condition") ||
                     hasReason(reasons, "param:MultiplyCounter.Condition") ||
                     hasReason(reasons, "param:Investigate.Condition") ||
                     hasReason(reasons, "param:MakeCard.Condition") || hasReason(reasons, "param:UntapAll.Condition") ||
                     hasReason(reasons, "param:TapAll.Condition") ||
                     hasReason(reasons, "param:CopySpellAbility.Condition") ||
                     hasReason(reasons, "param:CopyPermanent.Condition"))
            << file << ": " << reasons.join(",").toStdString();
    }
    // Supported in full; registered_condition_svar_test and triggered_mana_spent_test in movecard_tests resolve their
    // chains.
    for (const char *file : {"b/bounty_of_the_luxa.txt", "m/molten_core_maestro.txt", "s/soulbright_flamekin.txt"}) {
        const QStringList reasons = supported(file);
        EXPECT_TRUE(reasons.isEmpty()) << file << ": " << reasons.join(",").toStdString();
    }
}
