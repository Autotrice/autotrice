// review-G9: the follow-up chain of an enters-with-counters body. The links the enter batch applies itself (a tap, a
// permanent Animate, the self-exile tail) stay fields of the read; the rest of the chain is checked by the same
// replacement-body chain check the Moved follow-ups use, and the server plans it through planReplacementBody. These
// pin which chains are read and which stay manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const QString &line, const QMap<QString, QString> &svars)
{
    CardFace f;
    f.name = "Follow-up Test";
    f.types = "Creature Snake";
    f.pt = "1/1";
    f.replacements.append(ScriptAbility::parse(line));
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        f.svars.insert(it.key(), it.value());
    }
    return f;
}

ReplacementSpec parse(const CardFace &f)
{
    return ReplacementSpec::parse(f, f.replacements.at(0));
}

QString reasonOf(const ReplacementSpec &s)
{
    return s.rememberedCounters().followUpReason;
}

bool readAsEnteringCounters(const ReplacementSpec &s)
{
    return (s.kind == ReplacementSpec::SelfEntersWithCounters ||
            s.kind == ReplacementSpec::RememberedEntersWithCounters) &&
           s.isApplied();
}

const char *kSelfMoved = "Event$ Moved | ValidCard$ Card.Self+escaped | Destination$ Battlefield | ReplaceWith$ Body "
                         "| ReplacementResult$ Updated";
const char *kOthersMoved = "Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
                           "Destination$ Battlefield | ReplaceWith$ Body | ReplacementResult$ Updated";

QMap<QString, QString> reflexBody(const QString &triggerLine)
{
    return {{"Body", "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
                     "SubAbility$ DBTrigger"},
            {"DBTrigger", triggerLine},
            {"DBSac", "DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature.nonGorgon"},
            {"DBToken", "DB$ Token | TokenScript$ g_1_1_snake | TokenOwner$ You"}};
}
} // namespace

// The card's own line may end with a reflexive trigger (Pharika's Spawn): the chain is read from that link.
TEST(G9EnterFollowUps, OwnLineReflexiveTriggerIsRead)
{
    const CardFace f = face(kSelfMoved, reflexBody("DB$ ImmediateTrigger | Execute$ DBSac | TriggerDescription$ "
                                                   "each opponent sacrifices a non-Gorgon creature"));
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(s.kind, ReplacementSpec::SelfEntersWithCounters);
    EXPECT_TRUE(s.isApplied());
    EXPECT_EQ(s.rememberedCounters().followUpSvar, QStringLiteral("DBTrigger"));
    EXPECT_EQ(s.rememberedCounters().counterTypes, QStringList{"P1P1"});
    EXPECT_EQ(s.rememberedCounters().counterNum, 2);
    EXPECT_EQ(reasonOf(s), QString());
    EXPECT_FALSE(checkSupport(f).vetoed);
}

// A tap the enter batch applies may come before the reflexive trigger; both are read. (A `Card.Self+props` line that
// also taps stays manual, so this one has no property.)
TEST(G9EnterFollowUps, TapThenReflexiveTriggerIsRead)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac");
    svars.insert("Body", "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
                         "SubAbility$ DBTap");
    svars.insert("DBTap", "DB$ Tap | Defined$ Self | ETB$ True | SubAbility$ DBTrigger");
    const ReplacementSpec s = parse(face(QString(kSelfMoved).replace("Card.Self+escaped", "Card.Self"), svars));
    EXPECT_TRUE(readAsEnteringCounters(s));
    EXPECT_TRUE(s.rememberedCounters().tapAfter);
    EXPECT_EQ(s.rememberedCounters().followUpSvar, QStringLiteral("DBTrigger"));
}

// A reflexive trigger whose Execute$ names no SVar is not read: the line stays manual.
TEST(G9EnterFollowUps, ReflexiveTriggerWithMissingExecuteIsRefused)
{
    const ReplacementSpec s = parse(face(kSelfMoved, reflexBody("DB$ ImmediateTrigger | Execute$ DBNothing")));
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_TRUE(s.rememberedCounters().followUpSvar.isEmpty());
    EXPECT_EQ(reasonOf(s), QStringLiteral("followUp.ImmediateTrigger(svar-missing:DBNothing)"));
}

// A reflexive trigger followed by another link is not read.
TEST(G9EnterFollowUps, ReflexiveTriggerFollowedByTokenIsRefused)
{
    const ReplacementSpec s =
        parse(face(kSelfMoved, reflexBody("DB$ ImmediateTrigger | Execute$ DBSac | SubAbility$ DBToken")));
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_EQ(reasonOf(s), QStringLiteral("followUp.Token"));
}

// A link the enter batch does not apply and the follow-up planner is not offered (a token) is not read.
TEST(G9EnterFollowUps, TokenFollowUpIsRefused)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac");
    svars.insert("Body", "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
                         "SubAbility$ DBToken");
    const ReplacementSpec s = parse(face(kSelfMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_EQ(reasonOf(s), QStringLiteral("followUp.Token"));
}

// A permanent's line about other entering cards does not read a reflexive trigger: only the card's own line does.
TEST(G9EnterFollowUps, ReflexiveTriggerOnOthersLineIsRefused)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac");
    svars.insert("Body", "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | CounterNum$ 1 | "
                         "SubAbility$ DBTrigger");
    const ReplacementSpec s = parse(face(kOthersMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_EQ(reasonOf(s), QStringLiteral("enterFollowUp.notOwnLine"));
}

// Without the reflexive link the same line on others is read (the refusal above is about the trigger alone).
TEST(G9EnterFollowUps, OthersLineWithoutFollowUpIsRead)
{
    QMap<QString, QString> svars;
    svars.insert("Body", "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | CounterNum$ 1");
    const ReplacementSpec s = parse(face(kOthersMoved, svars));
    EXPECT_EQ(s.kind, ReplacementSpec::RememberedEntersWithCounters);
    EXPECT_TRUE(s.isApplied());
    EXPECT_TRUE(s.rememberedCounters().followUpSvar.isEmpty());
}

// ---- The reflexive trigger's keys on the enter path. The enter batch seeds only the entering card as Remembered, so
// the keys that read a number, an announced count or another link's objects are refused at the parse gate, and the
// ones that read the entering card are pinned as read. ----

namespace
{
bool triggerRead(const QString &triggerLine)
{
    return readAsEnteringCounters(parse(face(kSelfMoved, reflexBody(triggerLine))));
}

/// Why the trigger line is not read on the enter path (empty when it is).
QString triggerReason(const QString &triggerLine)
{
    return reasonOf(parse(face(kSelfMoved, reflexBody(triggerLine))));
}
} // namespace

TEST(G9EnterFollowUps, TriggerConditionsOnTheEnteringCardAreRead)
{
    EXPECT_TRUE(triggerRead("DB$ ImmediateTrigger | Execute$ DBSac | ConditionDefined$ Self | ConditionPresent$ "
                            "Creature.counters_GE1_P1P1 | ConditionCompare$ GE1"));
    EXPECT_TRUE(triggerRead("DB$ ImmediateTrigger | Execute$ DBSac | ConditionPresent$ Creature.YouCtrl | "
                            "ConditionZone$ Battlefield | ConditionCompare$ GE2"));
    EXPECT_TRUE(triggerRead("DB$ ImmediateTrigger | Execute$ DBSac | ConditionDefined$ Remembered | "
                            "ConditionPresent$ Creature | ConditionCompare$ GE1"));
}

TEST(G9EnterFollowUps, TriggerConditionWithUnreadFormIsRefused)
{
    // A condition the trigger check itself cannot read stays refused on the enter path.
    // The trigger's own check refuses them, so the reason is the body link's `followUp.ImmediateTrigger(...)`.
    for (const QString line :
         {QStringLiteral("DB$ ImmediateTrigger | Execute$ DBSac | ConditionDefined$ Self | ConditionPresent$ "
                         "Creature | ConditionCompare$ Bogus"),
          QStringLiteral("DB$ ImmediateTrigger | Execute$ DBSac | ConditionDefined$ Targeted | "
                         "ConditionPresent$ Creature | ConditionCompare$ GE1")}) {
        EXPECT_FALSE(triggerRead(line));
        EXPECT_TRUE(triggerReason(line).startsWith(QStringLiteral("followUp.ImmediateTrigger(")))
            << triggerReason(line).toStdString();
    }
}

TEST(G9EnterFollowUps, RememberObjectsOfTheEnteringCardIsRead)
{
    EXPECT_TRUE(triggerRead("DB$ ImmediateTrigger | Execute$ DBSac | RememberObjects$ Remembered"));
}

TEST(G9EnterFollowUps, RememberObjectsOfAnotherLinkIsRefused)
{
    const QString why = QStringLiteral("enterFollowUp.ImmediateTrigger.RememberObjects");
    for (const char *form : {"Targeted", "Sacrificed", "TriggeredAttacker"}) {
        const QString line = QStringLiteral("DB$ ImmediateTrigger | Execute$ DBSac | RememberObjects$ ") + form;
        EXPECT_FALSE(triggerRead(line)) << form;
        EXPECT_EQ(triggerReason(line), why) << form;
    }
}

TEST(G9EnterFollowUps, NumberKeysAreRefusedOnEnter)
{
    // No earlier link of the enter batch remembers a number, so these keys have nothing to read. Each is refused by
    // the enter gate itself (not by the trigger's own check), so the reason names the key.
    const QList<QPair<QString, QString>> cases = {
        {"DB$ ImmediateTrigger | Execute$ DBSac | TriggerAmount$ 2", "TriggerAmount"},
        {"DB$ ImmediateTrigger | Execute$ DBSac | RememberSVarAmount$ 2", "RememberSVarAmount"},
        {"DB$ ImmediateTrigger | Execute$ DBSac | RememberObjects$ Remembered | RememberEach$ True", "RememberEach"},
        {"DB$ ImmediateTrigger | Execute$ DBSac | RememberDiscarded$ True", "RememberDiscarded"},
    };
    for (const auto &[line, key] : cases) {
        EXPECT_FALSE(triggerRead(line)) << key.toStdString();
        EXPECT_EQ(triggerReason(line), QStringLiteral("enterFollowUp.ImmediateTrigger.") + key) << key.toStdString();
    }
}

TEST(G9EnterFollowUps, AnnounceIsRefusedOnEnter)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac | Announce$ NumTimes | "
                                              "AnnounceMax$ 3 | ConditionCheckSVar$ NumTimes");
    svars.insert("NumTimes", "Count$xPaid");
    const ReplacementSpec s = parse(face(kSelfMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_EQ(reasonOf(s), QStringLiteral("enterFollowUp.ImmediateTrigger.Announce"));
    // AnnounceMax$ alone is refused under its own name.
    svars.insert("DBTrigger", "DB$ ImmediateTrigger | Execute$ DBSac | AnnounceMax$ 3");
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.ImmediateTrigger.AnnounceMax"));
}

// Two reflexive triggers: the planner's order for two offers on enter is not pinned, so the chain stays manual.
TEST(G9EnterFollowUps, ImmediateTriggerChainedToImmediateTriggerIsRefused)
{
    // Over SubAbility$.
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac | SubAbility$ DBTrigger2");
    svars.insert("DBTrigger2", "DB$ ImmediateTrigger | Execute$ DBSac");
    EXPECT_FALSE(readAsEnteringCounters(parse(face(kSelfMoved, svars))));
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.ImmediateTrigger.twice"));
    // Over Execute$ (the first trigger's body is itself a reflexive trigger).
    svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBTrigger2");
    svars.insert("DBTrigger2", "DB$ ImmediateTrigger | Execute$ DBSac");
    EXPECT_FALSE(readAsEnteringCounters(parse(face(kSelfMoved, svars))));
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.ImmediateTrigger.twice"));
    // Over Execute$ then SubAbility$ (the second trigger is a later link of the first trigger's own resolve).
    svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSacThen");
    svars.insert("DBSacThen", "DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature.nonGorgon | "
                              "SubAbility$ DBTrigger2");
    svars.insert("DBTrigger2", "DB$ ImmediateTrigger | Execute$ DBSac");
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.ImmediateTrigger.twice"));
}

// The reflexive trigger resolves apart from the enter batch and keeps no remembered cards: an Execute chain that
// reads Remembered is read only when the trigger carries the entering card.
TEST(G9EnterFollowUps, ExecuteReadingRememberedNeedsRememberObjects)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBMark");
    svars.insert("DBMark", "DB$ PutCounter | Defined$ Remembered | CounterType$ CHARGE | CounterNum$ 1");
    EXPECT_FALSE(readAsEnteringCounters(parse(face(kSelfMoved, svars))));
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.ImmediateTrigger.Remembered"));
    svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBMark | RememberObjects$ Remembered");
    svars.insert("DBMark", "DB$ PutCounter | Defined$ Remembered | CounterType$ CHARGE | CounterNum$ 1");
    EXPECT_TRUE(readAsEnteringCounters(parse(face(kSelfMoved, svars))));
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QString());
}

// The Execute$ chain reads the carried objects only through an SVar it names (`LifeAmount$ X`, `X:Remembered$...`),
// and the trigger has no RememberObjects$: the shared reflexive-trigger read (the one checkImmediateTrigger judges
// RememberObjects$ against) finds it, so the line is refused before anything enters.
TEST(G9EnterFollowUps, ExecuteReadingRememberedThroughAnSvarWithoutRememberObjectsIsRefused)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBDrain");
    svars.insert("DBDrain", "DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ X");
    svars.insert("X", "Remembered$CardPower");
    const ReplacementSpec s = parse(face(kSelfMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_TRUE(s.rememberedCounters().followUpSvar.isEmpty());
    EXPECT_EQ(reasonOf(s), QStringLiteral("enterFollowUp.ImmediateTrigger.Remembered"));
    // The body's own name for the entering card (`ReplacedCard`) is read as Remembered too.
    svars.insert("DBDrain", "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ CHARGE | CounterNum$ 1");
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.ImmediateTrigger.Remembered"));
}

// The Execute$ chain reads the trigger's event amount (`TriggerCount$Amount`) and the trigger has no TriggerAmount$
// (none is read on enter): there is no amount to read, so the line is refused at the parse gate, before anything
// enters.
TEST(G9EnterFollowUps, ExecuteReadingTriggerCountAmountIsRefused)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBDrain");
    svars.insert("DBDrain", "DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ X");
    svars.insert("X", "TriggerCount$Amount");
    const ReplacementSpec s = parse(face(kSelfMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_TRUE(s.rememberedCounters().followUpSvar.isEmpty());
    EXPECT_EQ(reasonOf(s), QStringLiteral("enterFollowUp.ImmediateTrigger.TriggerCount"));
    // With RememberObjects$ Remembered the amount is still not there.
    svars.insert("DBTrigger", "DB$ ImmediateTrigger | Execute$ DBDrain | RememberObjects$ Remembered");
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.ImmediateTrigger.TriggerCount"));
}

// The links the enter batch applies itself are refused under their own names when their form is not read.
TEST(G9EnterFollowUps, AppliedLinkRefusalsNameTheLink)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac");
    svars.insert("Body", "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
                         "SubAbility$ DBTap");
    svars.insert("DBTap", "DB$ Tap | Defined$ Self | SubAbility$ DBTrigger"); // no ETB$ True
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.Tap.keys"));
    svars.insert("DBTap", "DB$ Tap | Defined$ Player | ETB$ True");
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.Tap.Defined"));
    svars.insert("DBTap", "DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Exile");
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.ChangeZone"));
    svars.insert("DBTap", "DB$ Cleanup | ClearImprinted$ True");
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.Cleanup"));
    svars.insert("DBTap", "DB$ Animate | Defined$ Self | Power$ 4 | Duration$ Permanent");
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.Animate.notGrantsOnly"));
    svars.insert("DBTap", "SP$ Draw");
    EXPECT_EQ(reasonOf(parse(face(kSelfMoved, svars))), QStringLiteral("enterFollowUp.DBTap"));
}

// ---- The refusal reason reaches the card's veto notice: a refused enter says why. ----

// The follow-up reason is the line's label, so checkSupport's veto (the notice a refused enter shows) names it.
TEST(G9EnterFollowUps, RefusalReasonIsTheVetoReason)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac | SubAbility$ DBToken");
    const CardFace f = face(kSelfMoved, svars);
    const ReplacementSpec s = parse(f);
    ASSERT_EQ(reasonOf(s), QStringLiteral("followUp.Token"));
    EXPECT_EQ(s.reason(), QStringLiteral("replacement:Moved.followUp.Token"));
    const FaceSupport support = checkSupport(f);
    EXPECT_TRUE(support.vetoed);
    EXPECT_TRUE(support.vetoReasons.contains(QStringLiteral("replacement:Moved.followUp.Token")))
        << support.vetoReasons.join(", ").toStdString();
    // A permanent's line about other entering cards names its own refusal the same way.
    svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac");
    svars.insert("Body", "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | CounterNum$ 1 | "
                         "SubAbility$ DBTrigger");
    EXPECT_EQ(parse(face(kOthersMoved, svars)).reason(), QStringLiteral("replacement:Moved.enterFollowUp.notOwnLine"));
}

// ---- The reflexive trigger's Execute$ chain on the enter path: every link of it, over SubAbility$ too, is judged by
// the same chain check a reflexive trigger's resolve gets anywhere else, so a link it refuses refuses the enter at
// the parse gate, before anything enters. ----

// A link the chain check refuses, two links deep in the Execute$ chain.
TEST(G9EnterFollowUps, RefusedLinkDeepInExecuteChainRefusesTheEnter)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSacThen");
    svars.insert("DBSacThen", "DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature.nonGorgon | "
                              "SubAbility$ DBDeep");
    svars.insert("DBDeep", "DB$ Draw | Defined$ You | NumCards$ 1 | NotARealKey$ True");
    const CardFace f = face(kSelfMoved, svars);
    const ReplacementSpec s = parse(f);
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_TRUE(s.rememberedCounters().followUpSvar.isEmpty());
    EXPECT_TRUE(reasonOf(s).startsWith(QStringLiteral("enterFollowUp.ImmediateTrigger.Execute.Draw(")))
        << reasonOf(s).toStdString();
    EXPECT_TRUE(reasonOf(s).contains(QStringLiteral("NotARealKey"))) << reasonOf(s).toStdString();
    EXPECT_TRUE(checkSupport(f).vetoed);
}

// The first Execute$ link itself refused.
TEST(G9EnterFollowUps, RefusedFirstExecuteLinkRefusesTheEnter)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBBad");
    svars.insert("DBBad", "DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature | NotARealKey$ True");
    const ReplacementSpec s = parse(face(kSelfMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_TRUE(reasonOf(s).startsWith(QStringLiteral("enterFollowUp.ImmediateTrigger.Execute.Sacrifice(")))
        << reasonOf(s).toStdString();
}

// An Execute$ chain whose every link the chain check reads is read, however deep.
TEST(G9EnterFollowUps, AcceptedDeepExecuteChainIsRead)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSacThen");
    svars.insert("DBSacThen", "DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature.nonGorgon | "
                              "SubAbility$ DBDrain");
    svars.insert("DBDrain", "DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1");
    const CardFace f = face(kSelfMoved, svars);
    const ReplacementSpec s = parse(f);
    EXPECT_TRUE(readAsEnteringCounters(s)) << reasonOf(s).toStdString();
    EXPECT_EQ(s.rememberedCounters().followUpSvar, QStringLiteral("DBTrigger"));
    EXPECT_EQ(reasonOf(s), QString());
    EXPECT_FALSE(checkSupport(f).vetoed) << checkSupport(f).vetoReasons.join(", ").toStdString();
}

// ---- review of #4416: the Execute$ chain is judged in the reflexive trigger's own scope. A trigger that carries the
// entering card (`RememberObjects$ Remembered`) hands its chain the carried card and its controller, the forms real
// Forge reflexive chains read (`TriggerRemembered$CardPower`, Viviens Invocation; `Defined$ RememberedController`).
// ----

// The chain reads the carried card's power through `TriggerRemembered$CardPower`.
TEST(G9EnterFollowUps, CarriedCardPowerInExecuteChainIsRead)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBDrain | RememberObjects$ Remembered");
    svars.insert("DBDrain", "DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ X");
    svars.insert("X", "TriggerRemembered$CardPower");
    const CardFace f = face(kSelfMoved, svars);
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(reasonOf(s), QString());
    EXPECT_TRUE(readAsEnteringCounters(s));
    EXPECT_EQ(s.rememberedCounters().followUpSvar, QStringLiteral("DBTrigger"));
    EXPECT_FALSE(checkSupport(f).vetoed) << checkSupport(f).vetoReasons.join(", ").toStdString();
}

// The chain reads the carried card's controller as a player (`Defined$ RememberedController`), one link deep too.
TEST(G9EnterFollowUps, CarriedCardControllerInExecuteChainIsRead)
{
    QMap<QString, QString> svars =
        reflexBody("DB$ ImmediateTrigger | Execute$ DBSacThen | RememberObjects$ Remembered");
    svars.insert("DBSacThen", "DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature.nonGorgon | "
                              "SubAbility$ DBDraw");
    svars.insert("DBDraw", "DB$ Draw | Defined$ RememberedController | NumCards$ 1");
    const CardFace f = face(kSelfMoved, svars);
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(reasonOf(s), QString());
    EXPECT_TRUE(readAsEnteringCounters(s));
    EXPECT_FALSE(checkSupport(f).vetoed) << checkSupport(f).vetoReasons.join(", ").toStdString();
}

// Without RememberObjects$ the trigger carries nothing, so the same read stays refused.
TEST(G9EnterFollowUps, CarriedReadWithoutRememberObjectsStaysRefused)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBDrain");
    svars.insert("DBDrain", "DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ X");
    svars.insert("X", "TriggerRemembered$CardPower");
    const ReplacementSpec s = parse(face(kSelfMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_EQ(reasonOf(s), QStringLiteral("enterFollowUp.ImmediateTrigger.Remembered"));
}

// A SubAbility$ inside the Execute$ chain that names a missing SVar refuses the enter, as a missing body link does.
TEST(G9EnterFollowUps, DanglingSubAbilityInExecuteChainRefusesTheEnter)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSacThen");
    svars.insert("DBSacThen", "DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature.nonGorgon | "
                              "SubAbility$ DBMissing");
    const CardFace f = face(kSelfMoved, svars);
    const ReplacementSpec s = parse(f);
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_EQ(reasonOf(s), QStringLiteral("followUp.DBMissing"));
    EXPECT_TRUE(checkSupport(f).vetoed);
}

// The exact reason shape of a refused Execute$ link: `enterFollowUp.ImmediateTrigger.Execute.<api>(<reasons>)`.
TEST(G9EnterFollowUps, RefusedExecuteLinkReasonShape)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBBad");
    svars.insert("DBBad", "DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature | NotARealKey$ True");
    const ReplacementSpec s = parse(face(kSelfMoved, svars));
    EXPECT_EQ(reasonOf(s),
              QStringLiteral("enterFollowUp.ImmediateTrigger.Execute.Sacrifice(param:Sacrifice.NotARealKey)"));
    EXPECT_EQ(s.reason(), QStringLiteral("replacement:Moved.enterFollowUp.ImmediateTrigger.Execute.Sacrifice("
                                         "param:Sacrifice.NotARealKey)"));
}

// followUpReason is written only by the follow-up gate of the one candidate that read the line's body, and only when
// that gate refuses it, so no reason is carried over from another candidate. A `Card.Self+props` line that also taps is
// refused after its chain was read, so it carries no reason and is not labelled for a follow-up.
TEST(G9EnterFollowUps, PropsAndTapRefusalCarriesNoFollowUpReason)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac");
    svars.insert("Body", "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
                         "SubAbility$ DBTap");
    svars.insert("DBTap", "DB$ Tap | Defined$ Self | ETB$ True | SubAbility$ DBTrigger");
    const ReplacementSpec s = parse(face(kSelfMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_EQ(reasonOf(s), QString());
    EXPECT_FALSE(s.reason().contains(QStringLiteral("followUp"))) << s.reason().toStdString();
}

// The card's own line refused for its chain is labelled with that chain's reason: the Remembered parser, tried next on
// the same struct, leaves a `Card.Self` line alone; an `Other` line, which the self parser leaves alone, gets its own.
TEST(G9EnterFollowUps, RefusedChainLabelIsTheLinesOwnReason)
{
    const QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBSac | SubAbility$ DBToken");
    const ReplacementSpec self = parse(face(kSelfMoved, svars));
    EXPECT_EQ(self.reason(), QStringLiteral("replacement:Moved.followUp.Token"));
    QMap<QString, QString> otherSvars = svars;
    otherSvars.insert("Body", "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | "
                              "CounterNum$ 1 | SubAbility$ DBToken");
    const ReplacementSpec others = parse(face(kOthersMoved, otherSvars));
    EXPECT_EQ(reasonOf(others), QStringLiteral("enterFollowUp.notOwnLine"));
    EXPECT_EQ(others.reason(), QStringLiteral("replacement:Moved.enterFollowUp.notOwnLine"));
}

// An entering reflexive trigger's offer carries no event card. The enter batch plans the trigger with the entering
// card as its spell, which is no trigger offer, and the offer keeps only the player fields of that empty record
// (immediate_trigger_handler.cpp playersOf), so `TriggeredCard` and its LKI copy name nothing when the Execute$ chain
// resolves. Both reads refuse the enter.
TEST(G9EnterFollowUps, ExecuteReadingTheTriggeredCardRefusesTheEnter)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBPump");
    svars.insert("DBPump", "DB$ Pump | Defined$ TriggeredCard | NumAtt$ +1 | NumDef$ +1");
    const CardFace f = face(kSelfMoved, svars);
    const ReplacementSpec s = parse(f);
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_EQ(reasonOf(s), QStringLiteral("enterFollowUp.ImmediateTrigger.Execute.Pump(defined:Pump.TriggeredCard)"));
    EXPECT_TRUE(checkSupport(f).vetoed);
}

TEST(G9EnterFollowUps, ExecuteDamageFromTheTriggeredCardLkiRefusesTheEnter)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBDamage");
    svars.insert("DBDamage", "DB$ DealDamage | Defined$ Player.Opponent | NumDmg$ 2 | "
                             "DamageSource$ TriggeredCardLKICopy");
    const CardFace f = face(kSelfMoved, svars);
    const ReplacementSpec s = parse(f);
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_EQ(reasonOf(s),
              QStringLiteral("enterFollowUp.ImmediateTrigger.Execute.DealDamage(param:DealDamage.DamageSource)"));
    EXPECT_TRUE(checkSupport(f).vetoed);
}

// The carried card's facts a real reflexive chain reads under `RememberObjects$ Remembered`, in Forge's own shape
// (Caldera Breaker, Cemetery Desecrator, Flamethrower Sonata: `ConditionDefined$ Remembered | ConditionPresent$ Card`).
TEST(G9EnterFollowUps, CarriedAmountInExecuteChainIsRead)
{
    QMap<QString, QString> svars =
        reflexBody("DB$ ImmediateTrigger | ConditionDefined$ Remembered | "
                   "ConditionPresent$ Card | Execute$ DBDamage | RememberObjects$ Remembered");
    svars.insert("DBDamage", "DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ X");
    svars.insert("X", "TriggerRemembered$Amount");
    const CardFace f = face(kSelfMoved, svars);
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(reasonOf(s), QString());
    EXPECT_TRUE(readAsEnteringCounters(s));
    EXPECT_FALSE(checkSupport(f).vetoed) << checkSupport(f).vetoReasons.join(", ").toStdString();
}

TEST(G9EnterFollowUps, CarriedManaValueInExecuteChainIsRead)
{
    QMap<QString, QString> svars =
        reflexBody("DB$ ImmediateTrigger | ConditionDefined$ Remembered | "
                   "ConditionPresent$ Card | Execute$ DBDamage | RememberObjects$ Remembered");
    svars.insert("DBDamage", "DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ X");
    svars.insert("X", "TriggerRemembered$CardManaCost");
    const CardFace f = face(kSelfMoved, svars);
    const ReplacementSpec s = parse(f);
    EXPECT_EQ(reasonOf(s), QString());
    EXPECT_TRUE(readAsEnteringCounters(s));
    EXPECT_FALSE(checkSupport(f).vetoed) << checkSupport(f).vetoReasons.join(", ").toStdString();
}

// Without the condition the carried set is not known to hold cards, so the general reflexive-trigger check
// (checkImmediateTrigger) does not read their mana value: the enter refuses and the card stays manual. Every Forge
// card that reads it gates on `ConditionDefined$ Remembered`.
TEST(G9EnterFollowUps, CarriedManaValueWithoutConditionRefusesTheEnter)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBDamage | RememberObjects$ Remembered");
    svars.insert("DBDamage", "DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ X");
    svars.insert("X", "TriggerRemembered$CardManaCost");
    const CardFace f = face(kSelfMoved, svars);
    const ReplacementSpec s = parse(f);
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_EQ(reasonOf(s), QStringLiteral("followUp.ImmediateTrigger(param:ImmediateTrigger.RememberObjects)"));
    EXPECT_EQ(s.reason(),
              QStringLiteral("replacement:Moved.followUp.ImmediateTrigger(param:ImmediateTrigger.RememberObjects)"));
}

// The count of carried objects needs no condition: an empty set counts zero.
TEST(G9EnterFollowUps, CarriedAmountWithoutConditionIsRead)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBDamage | RememberObjects$ Remembered");
    svars.insert("DBDamage", "DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ X");
    svars.insert("X", "TriggerRemembered$Amount");
    const ReplacementSpec s = parse(face(kSelfMoved, svars));
    EXPECT_EQ(reasonOf(s), QString());
    EXPECT_TRUE(readAsEnteringCounters(s));
}

// An Execute$ link resolves after the card has entered, so the body links' last-known-information controller check
// does not apply to it; `Defined$ RememberedLKIController` there is refused by the link check itself, since no
// resolver reads it.
TEST(G9EnterFollowUps, LkiControllerInExecuteChainRefusesTheEnter)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBDraw | RememberObjects$ Remembered");
    svars.insert("DBDraw", "DB$ Draw | Defined$ RememberedLKIController | NumCards$ 1");
    const ReplacementSpec s = parse(face(kSelfMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(s));
    EXPECT_EQ(reasonOf(s),
              QStringLiteral("enterFollowUp.ImmediateTrigger.Execute.Draw(defined:Draw.RememberedLKIController)"));
}

// The shared predicate and the enter gate agree: an unrelated SVar on the face that reads Remembered does not make
// an Execute$ chain read the carried objects, while a Remembered read through a chain SVar does.
TEST(G9EnterFollowUps, SharedPredicateAgreesWithEnterGateOnUnrelatedRememberedSVar)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ Go");
    svars.insert("Go", "DB$ GainLife | LifeAmount$ 1");
    svars.insert("Unrelated", "DB$ GainLife | LifeAmount$ X");
    svars.insert("X", "Remembered$CardPower");
    const ImmediateExecuteReads none = immediateExecuteReads("Go", svars);
    EXPECT_FALSE(none.carried);
    const ReplacementSpec uncarried = parse(face(kSelfMoved, svars));
    EXPECT_TRUE(readAsEnteringCounters(uncarried)) << reasonOf(uncarried).toStdString();
    EXPECT_EQ(reasonOf(uncarried), QString());

    svars.insert("Go", "DB$ GainLife | LifeAmount$ X");
    const ImmediateExecuteReads reads = immediateExecuteReads("Go", svars);
    EXPECT_TRUE(reads.carried);
    EXPECT_TRUE(reads.cards);
    const ReplacementSpec carried = parse(face(kSelfMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(carried));
    EXPECT_EQ(reasonOf(carried), QStringLiteral("enterFollowUp.ImmediateTrigger.Remembered"));
}

// A selector names its SVar inside the stat test (`cmcLEX` -> X): the shared predicate and the enter gate both
// follow it, so an Execute$ chain reading the carried mana value through the selector needs RememberObjects$
// Remembered.
TEST(G9EnterFollowUps, SelectorNamedSVarAgreesWithEnterGate)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBDestroy");
    svars.insert("DBDestroy", "DB$ Destroy | ValidTgts$ Permanent.nonLand+cmcLEX+OppCtrl");
    svars.insert("X", "TriggerRemembered$CardManaCost");
    const ImmediateExecuteReads reads = immediateExecuteReads("DBDestroy", svars);
    EXPECT_TRUE(reads.carried);
    EXPECT_TRUE(reads.cmc);
    const ReplacementSpec uncarried = parse(face(kSelfMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(uncarried));
    EXPECT_EQ(reasonOf(uncarried), QStringLiteral("enterFollowUp.ImmediateTrigger.Remembered"));

    svars.insert("DBTrigger", "DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                              "RememberObjects$ Remembered | Execute$ DBDestroy");
    const ReplacementSpec carried = parse(face(kSelfMoved, svars));
    EXPECT_TRUE(readAsEnteringCounters(carried)) << reasonOf(carried).toStdString();
    EXPECT_EQ(reasonOf(carried), QString());
}

// A chain reaching `DelayTriggerRememberedLKI` reads the carried objects too: on enter it needs
// `RememberObjects$ Remembered`.
TEST(G9EnterFollowUps, DelayTriggerReadInExecuteChainNeedsRememberObject)
{
    QMap<QString, QString> svars = reflexBody("DB$ ImmediateTrigger | Execute$ DBDelay");
    svars.insert("DBDelay",
                 "DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Graveyard | Destination$ Hand");
    const ReplacementSpec without = parse(face(kSelfMoved, svars));
    EXPECT_FALSE(readAsEnteringCounters(without));
    EXPECT_EQ(reasonOf(without), QStringLiteral("enterFollowUp.ImmediateTrigger.Remembered"));

    svars.insert("DBTrigger", "DB$ ImmediateTrigger | Execute$ DBDelay | RememberObjects$ Remembered");
    const ReplacementSpec with = parse(face(kSelfMoved, svars));
    EXPECT_TRUE(readAsEnteringCounters(with)) << reasonOf(with).toStdString();
    EXPECT_EQ(reasonOf(with), QString());
}
