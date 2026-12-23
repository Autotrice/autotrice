// C3b: DamageDone RunChain: `Event$ DamageDone | ReplaceWith$ <Mill/GainLife>` bodies that read the damage amount.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line, const QString &svars)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\nR:") + line + QLatin1Char('\n') + svars;
    const CardScript script = CardScript::parse(text);
    const CardFace &face = script.faces[0];
    return ReplacementSpec::parse(face, face.replacements.first());
}

const QString kMill =
    QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl | ValidTarget$ Opponent | "
                   "ReplaceWith$ Hit | PreventionEffect$ True | AlwaysReplace$ True | ExecuteMode$ PerSource");
const QString kMillSvars =
    QStringLiteral("SVar:Hit:DB$ Mill | Defined$ Opponent | NumCards$ X\nSVar:X:ReplaceCount$DamageAmount");
} // namespace

TEST(DamageRunchainSpecTest, MillEachOpponentIsAppliedAndReadsTheAmount)
{
    const ReplacementSpec spec = parseLine(kMill, kMillSvars);
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_EQ(spec.damageBody.api, ReplacementSpec::DamageBody::Mill);
    EXPECT_EQ(spec.damageBody.who, ReplacementSpec::DamageBody::Opponents);
    EXPECT_EQ(spec.damageBody.multiplier, 1);
    EXPECT_TRUE(spec.damageBody.prevention);
    EXPECT_TRUE(spec.damageBody.alwaysReplace);
}

TEST(DamageRunchainSpecTest, TwiceTheAmountDoublesIt)
{
    const ReplacementSpec spec = parseLine(kMill, QStringLiteral("SVar:Hit:DB$ Mill | Defined$ Opponent | NumCards$ X\n"
                                                                 "SVar:X:ReplaceCount$DamageAmount/Twice"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody.multiplier, 2);
}

TEST(DamageRunchainSpecTest, GainLifeForTheVictimIsApplied)
{
    const ReplacementSpec spec =
        parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
                                 "PreventionEffect$ True | IsCombat$ False"),
                  QStringLiteral("SVar:Hit:DB$ GainLife | Defined$ ReplacedTarget | LifeAmount$ X\n"
                                 "SVar:X:ReplaceCount$DamageAmount"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody.api, ReplacementSpec::DamageBody::GainLife);
    EXPECT_EQ(spec.damageBody.who, ReplacementSpec::DamageBody::Victim);
    EXPECT_FALSE(spec.damageBody.alwaysReplace);
}

TEST(DamageRunchainSpecTest, UnsupportedBodiesStayUnsupported)
{
    // A fixed amount is not "that many" for the Mill body, but the run chain reads it as an ordinary amount.
    const ReplacementSpec fixed =
        parseLine(kMill, QStringLiteral("SVar:Hit:DB$ Mill | Defined$ Opponent | NumCards$ 3"));
    EXPECT_EQ(fixed.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(fixed.damageBody.api, ReplacementSpec::DamageBody::Chain);
    // A body with a further link is a run chain now (t5b): both links are planned in order.
    const ReplacementSpec chained = parseLine(kMill, QStringLiteral("SVar:Hit:DB$ Mill | Defined$ Opponent | "
                                                                    "NumCards$ X | SubAbility$ Next\n"
                                                                    "SVar:X:ReplaceCount$DamageAmount\n"
                                                                    "SVar:Next:DB$ Draw | Defined$ You | NumCards$ 1"));
    EXPECT_EQ(chained.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(chained.damageBody.api, ReplacementSpec::DamageBody::Chain);
    // A reflected damage link that names no player the body can read.
    EXPECT_EQ(parseLine(kMill, QStringLiteral("SVar:Hit:DB$ DealDamage | Defined$ Targeted | NumDmg$ X\n"
                                              "SVar:X:ReplaceCount$DamageAmount"))
                  .kind,
              ReplacementSpec::Unsupported);
    // A body that mills a chosen or unknown player.
    EXPECT_EQ(parseLine(kMill, QStringLiteral("SVar:Hit:DB$ Mill | Defined$ Targeted | NumCards$ X\n"
                                              "SVar:X:ReplaceCount$DamageAmount"))
                  .kind,
              ReplacementSpec::Unsupported);
    // Damage to a creature runs its body as a chain since #2810 (Weeping Angel). A filter nobody can read stays
    // manual.
    const ReplacementSpec creature =
        parseLine(QStringLiteral("Event$ DamageDone | ValidTarget$ Creature | ReplaceWith$ Hit"), kMillSvars);
    EXPECT_EQ(creature.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(creature.damageBody.api, ReplacementSpec::DamageBody::Chain);
    EXPECT_EQ(parseLine(QStringLiteral("Event$ DamageDone | ValidTarget$ Creature.noSuchFilter | ReplaceWith$ Hit"),
                        kMillSvars)
                  .kind,
              ReplacementSpec::Unsupported);
}

TEST(DamageRunchainSpecTest, PutCountersOnTheHolderForTheAmountIsApplied)
{
    const ReplacementSpec spec =
        parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit"),
                  QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ DEPLETION | CounterNum$ X\n"
                                 "SVar:X:ReplaceCount$DamageAmount"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_EQ(spec.damageBody.api, ReplacementSpec::DamageBody::PutCounter);
    EXPECT_EQ(spec.damageBody.counterType, QStringLiteral("DEPLETION"));
    EXPECT_EQ(spec.damageBody.fixedCount, 0);
    EXPECT_EQ(spec.damageBody.multiplier, 1);
    EXPECT_FALSE(spec.damageBody.prevention);
}

TEST(DamageRunchainSpecTest, PutOneCounterPerHitIsApplied)
{
    const ReplacementSpec spec =
        parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
                                 "PreventionEffect$ True | AlwaysReplace$ True | ExecuteMode$ PerSource"),
                  QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ INCARNATION | CounterNum$ 1"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody.api, ReplacementSpec::DamageBody::PutCounter);
    EXPECT_EQ(spec.damageBody.fixedCount, 1);
    EXPECT_TRUE(spec.damageBody.prevention);
}

TEST(DamageRunchainSpecTest, PutCounterUnsupportedForms)
{
    const QString line =
        QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit");
    // Counters on someone else, or on a chosen permanent.
    EXPECT_EQ(parseLine(line, QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ You | CounterType$ OIL | "
                                             "CounterNum$ 1"))
                  .kind,
              ReplacementSpec::Unsupported);
    // A further link is a run chain now (t5b).
    EXPECT_EQ(parseLine(line, QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ OIL | "
                                             "CounterNum$ 1 | SubAbility$ Next\nSVar:Next:DB$ Draw"))
                  .kind,
              ReplacementSpec::DamageBodyLine);
    // No counter type, or zero counters.
    EXPECT_EQ(parseLine(line, QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ Self | CounterNum$ 1")).kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parseLine(line, QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ OIL | "
                                             "CounterNum$ 0"))
                  .kind,
              ReplacementSpec::Unsupported);
}

// RX2: an Effect's once-only line with a GainLife body then the self-exile tail is judged as a plain prevention.
namespace
{
const QString kOnceLine =
    QStringLiteral("Event$ DamageDone | ValidSource$ Card.IsRemembered | ReplaceWith$ Gain | PreventionEffect$ True");
QMap<QString, QString> onceSvars(const QString &gain)
{
    return {{"Gain", gain},
            {"Exile", QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile")},
            {"X", QStringLiteral("ReplaceCount$DamageAmount")}};
}
} // namespace

TEST(DamageRunchainSpecTest, OnceEffectLineWithGainLifeBodyRetiresAndGainsLife)
{
    const EffectReplacementLine read = effectReplacementLine(
        kOnceLine, onceSvars(QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ Exile")));
    EXPECT_TRUE(read.retiresEffect);
    EXPECT_TRUE(read.gainsLife);
    EXPECT_TRUE(read.sourceRemembered);
    CardFace face;
    const ReplacementSpec spec = ReplacementSpec::parse(face, read.line);
    ASSERT_TRUE(spec.prevention.present);
    EXPECT_TRUE(spec.prevention.supported()) << spec.prevention.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.prevention.retiresEffect);
    EXPECT_TRUE(spec.prevention.gainsLife);
}

TEST(DamageRunchainSpecTest, OnceEffectLineOtherBodiesStayUnread)
{
    // A fixed amount, another player and another API are not read.
    for (const QString &gain : {QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 3 | SubAbility$ Exile"),
                                QStringLiteral("DB$ GainLife | Defined$ Opponent | LifeAmount$ X | SubAbility$ Exile"),
                                QStringLiteral("DB$ LoseLife | Defined$ You | LifeAmount$ X | SubAbility$ Exile")}) {
        const EffectReplacementLine read = effectReplacementLine(kOnceLine, onceSvars(gain));
        EXPECT_FALSE(read.gainsLife) << gain.toStdString();
        EXPECT_FALSE(read.retiresEffect) << gain.toStdString();
    }
}

TEST(DamageRunchainSpecTest, GainLifeBodyWithNoTailGainsLifeAndDoesNotRetire)
{
    // Chant of Vitu-Ghazi (#2780): with no self-exile tail the shield lasts the turn.
    const EffectReplacementLine read =
        effectReplacementLine(kOnceLine, onceSvars(QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ X")));
    EXPECT_TRUE(read.gainsLife);
    EXPECT_FALSE(read.retiresEffect);
    // A tail that is not the self-exile is still not read.
    auto drawTail = onceSvars(QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ Other"));
    drawTail.insert(QStringLiteral("Other"), QStringLiteral("DB$ Draw | NumCards$ 1"));
    const EffectReplacementLine other = effectReplacementLine(kOnceLine, drawTail);
    EXPECT_FALSE(other.gainsLife);
    EXPECT_FALSE(other.retiresEffect);
}

TEST(DamageRunchainSpecTest, GainsLifeOnAPermanentsOwnLineIsRefused)
{
    const ReplacementSpec spec = parseLine(
        QStringLiteral("Event$ DamageDone | Prevent$ True | GainsLife$ True | RetiresEffect$ True"), QString());
    ASSERT_TRUE(spec.prevention.present);
    EXPECT_FALSE(spec.prevention.permanentSupported());
}

// S2b: `ReplaceEffect | VarName$ Affected` sends the damage elsewhere; the destination is read from VarValue$.
namespace
{
ReplacementSpec redirect(const QString &line, const QString &body)
{
    return parseLine(line, QStringLiteral("SVar:Send:") + body);
}
const QString kRedirectLine = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                             "ReplaceWith$ Send | DamageTarget$ Remembered");
} // namespace

TEST(DamageRunchainSpecTest, RedirectBodiesNameWhereTheDamageGoes)
{
    for (const auto &[value, type, expected] :
         {std::tuple{"Remembered", "Card", ReplacementSpec::DamageBody::Remembered},
          {"Remembered", "Player", ReplacementSpec::DamageBody::Remembered},
          {"You", "Player", ReplacementSpec::DamageBody::Controller},
          {"ReplacedSourceController", "Player", ReplacementSpec::DamageBody::SourceController},
          {"EffectSource", "Card", ReplacementSpec::DamageBody::Holder}}) {
        const QString line =
            QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Send | "
                           "DamageTarget$ %1")
                .arg(QString::fromLatin1(value));
        const ReplacementSpec spec =
            redirect(line, QStringLiteral("DB$ ReplaceEffect | VarName$ Affected | VarValue$ %1 | VarType$ %2")
                               .arg(QString::fromLatin1(value), QString::fromLatin1(type)));
        EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine) << value;
        EXPECT_TRUE(spec.isApplied()) << value;
        ASSERT_TRUE(spec.runChain.has_value()) << value;
        EXPECT_EQ(spec.damageBody.api, ReplacementSpec::DamageBody::Redirect) << value;
        EXPECT_EQ(spec.damageBody.redirectTo, expected) << value;
        EXPECT_EQ(spec.damageBody.split, 0) << value;
    }
}

TEST(DamageRunchainSpecTest, SplitDamageRedirectsAtMostOne)
{
    const ReplacementSpec spec =
        redirect(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Send | "
                                "DamageTarget$ Remembered | Amount$ 1"),
                 QStringLiteral("DB$ ReplaceSplitDamage | DamageTarget$ Remembered"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody.api, ReplacementSpec::DamageBody::Redirect);
    EXPECT_EQ(spec.damageBody.redirectTo, ReplacementSpec::DamageBody::Remembered);
    EXPECT_EQ(spec.damageBody.split, 1);
}

TEST(DamageRunchainSpecTest, PlainRedirectToTheHolderStaysWithTheOlderRedirectLine)
{
    // C3a already reads this shape; parseDamageBody leaves it alone so nothing changes for it.
    const ReplacementSpec spec =
        redirect(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Send | "
                                "DamageTarget$ Self"),
                 QStringLiteral("DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageRedirectLine);
}

TEST(DamageRunchainSpecTest, UnsupportedRedirectBodiesStayUnsupported)
{
    const QString line = kRedirectLine;
    // A further link the planner would have to run.
    EXPECT_EQ(redirect(line, QStringLiteral("DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | "
                                            "VarType$ Card | SubAbility$ Next\nSVar:Next:DB$ Draw"))
                  .kind,
              ReplacementSpec::Unsupported);
    // A name nothing reads, a var type nothing reads, and the wrong VarName.
    EXPECT_EQ(redirect(line, QStringLiteral("DB$ ReplaceEffect | VarName$ Affected | VarValue$ Targeted | "
                                            "VarType$ Card"))
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(redirect(line, QStringLiteral("DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | "
                                            "VarType$ Bogus"))
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(redirect(line, QStringLiteral("DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ Remembered | "
                                            "VarType$ Card"))
                  .kind,
              ReplacementSpec::Unsupported);
    // A split of more than one is not read.
    EXPECT_EQ(redirect(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                      "ReplaceWith$ Send | DamageTarget$ Remembered | Amount$ 2"),
                       QStringLiteral("DB$ ReplaceSplitDamage | DamageTarget$ Remembered"))
                  .kind,
              ReplacementSpec::Unsupported);
    // The damage destination and DamageTarget$ disagree.
    EXPECT_EQ(redirect(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                      "ReplaceWith$ Send | DamageTarget$ You"),
                       QStringLiteral("DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card"))
                  .kind,
              ReplacementSpec::Unsupported);
}

TEST(DamageRunchainSpecTest, DoublingBodyIsAlreadyADamageAmountLine)
{
    // F2-3 reads `ReplaceEffect | VarName$ DamageAmount | VarValue$ X` with X = ReplaceCount$DamageAmount/Twice.
    const ReplacementSpec spec =
        parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl | "
                                 "ValidTarget$ Permanent,Player | ReplaceWith$ DmgTwice"),
                  QStringLiteral("SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                                 "SVar:X:ReplaceCount$DamageAmount/Twice"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(spec.damageAmount.mode, ReplacementSpec::DamageAmount::Double);
}

// S2b: DmgTwice is one body with many filters. The shapes below are the real cards' filters, split into what the
// damage check reads and what it doesn't (the rest stays manual).
namespace
{
ReplacementSpec twice(const QString &filters)
{
    return parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ") + filters +
                         QStringLiteral(" | ReplaceWith$ DmgTwice"),
                     QStringLiteral("SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                                    "SVar:X:ReplaceCount$DamageAmount/Twice"));
}
} // namespace

TEST(DamageRunchainSpecTest, DoublingBodyReadsEveryBodyForm)
{
    // The amount is named directly, or through one or two SVars (The Sound of Drums, Goblin Goliath).
    for (const QString &svars :
         {QStringLiteral("SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                         "SVar:X:ReplaceCount$DamageAmount/Twice"),
          QStringLiteral("SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | "
                         "VarValue$ ReplaceCount$DamageAmount/Twice"),
          QStringLiteral("SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ Y\n"
                         "SVar:Y:ReplaceCount$DamageAmount/Twice")}) {
        const ReplacementSpec spec = parseLine(
            QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgTwice"),
            svars);
        EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << svars.toStdString();
        EXPECT_EQ(spec.damageAmount.mode, ReplacementSpec::DamageAmount::Double) << svars.toStdString();
    }
}

TEST(DamageRunchainSpecTest, DoublingBodyReadsTheFilterShapesTheServerEvaluates)
{
    for (const char *filters : {
             "ValidSource$ Card,Emblem | ValidTarget$ Permanent,Player",         // Furnace of Rath
             "ValidSource$ Creature.YouCtrl | ValidTarget$ Permanent,Player",    // Absorbing Man and Titania
             "ValidSource$ Card.YouCtrl,Emblem.YouCtrl | ValidTarget$ Opponent", // Fiendish Duo
             "ValidSource$ Card,Emblem | ValidTarget$ You",                      // Goldnight Castigator
             "ValidSource$ Card,Emblem | ValidTarget$ Card.Self",                // Goldnight Castigator (itself)
             "ValidSource$ Card.YouCtrl,Emblem.YouCtrl | ValidTarget$ Permanent.OppCtrl,Opponent | IsCombat$ False",
             // Solphim, Mayhem Dominus
             "ValidSource$ Card.YouCtrl,Emblem.YouCtrl | ValidTarget$ Permanent,Player | Hellbent$ True",
             // Anthem of Rakdos
             "ValidSource$ Creature.YouCtrl+counters_GE1_P1P1 | ValidTarget$ Permanent,Player", // Uncivil Unrest
             "ValidSource$ Creature.EquippedBy",                                                // Mjölnir
             "ValidSource$ Instant.YouCtrl,Sorcery.YouCtrl",                                    // Fire Servant
         }) {
        const ReplacementSpec spec = twice(QString::fromLatin1(filters));
        EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << filters;
        EXPECT_TRUE(spec.isApplied()) << filters;
        EXPECT_EQ(spec.damageAmount.mode, ReplacementSpec::DamageAmount::Double) << filters;
        EXPECT_TRUE(spec.damageAmount.filter.permanentSupported()) << filters;
    }
}

TEST(DamageRunchainSpecTest, DoublingBodyStaysRefusedWhereTheServerCantReadTheFilter)
{
    // Curse of Bloodletting: the player the Aura enchants is no target form the damage check reads.
    EXPECT_EQ(twice(QStringLiteral("ValidTarget$ Player.EnchantedBy")).kind, ReplacementSpec::Unsupported);
    // Bitter Feud: a source controlled by a chosen or remembered player, and the other chosen player.
    EXPECT_EQ(twice(QStringLiteral("ValidSource$ Card.RememberedPlayerCtrl,Emblem.RememberedPlayerCtrl | "
                                   "ValidTarget$ Permanent.ChosenCtrl,Player.Chosen"))
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(twice(QStringLiteral("ValidSource$ Card.ChosenCtrl,Emblem.ChosenCtrl | "
                                   "ValidTarget$ Permanent.RememberedPlayerCtrl,Player.IsRemembered"))
                  .kind,
              ReplacementSpec::Unsupported);
    // Sawhorn Nemesis, The Countdown Is at One, Lightning, Army of One.
    EXPECT_EQ(twice(QStringLiteral("ValidSource$ Card,Emblem | ValidTarget$ Permanent.ChosenCtrl,Player.Chosen")).kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(twice(QStringLiteral("ValidTarget$ Player.IsRemembered")).kind, ReplacementSpec::Unsupported);
    // Obosh, the Preypiercer: the CMC filter is read now.
    EXPECT_EQ(twice(QStringLiteral("ValidSource$ Card.YouCtrl+cmcM21 | ValidTarget$ Permanent,Player")).kind,
              ReplacementSpec::DamageAmountLine);
}

TEST(DamageRunchainSpecTest, DoublingBodyHeldInTheCommandZoneIsRead)
{
    // Approach My Molten Realm, Goblin Goliath, Mishra, Stronghold Furnace: the doubling sits on a Command-zone
    // holder (an Effect, or a Vanguard / Plane card), which the server's damage scan reads now.
    for (const char *filters :
         {"ValidSource$ Card,Emblem | ValidTarget$ Permanent,Player",
          "ValidSource$ Card.YouCtrl,Emblem.YouCtrl | ValidTarget$ Opponent", "ValidSource$ Creature.YouCtrl"}) {
        const ReplacementSpec spec =
            parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Command | ") + QString::fromLatin1(filters) +
                          QStringLiteral(" | ReplaceWith$ DmgTwice"),
                      QStringLiteral("SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                                     "SVar:X:ReplaceCount$DamageAmount/Twice"));
        EXPECT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << filters;
        EXPECT_EQ(spec.damageAmount.mode, ReplacementSpec::DamageAmount::Double) << filters;
    }
    // Lines whose ActiveZones name another zone stay out of scope (manual).
    const ReplacementSpec elsewhere =
        parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Graveyard | ValidSource$ Card | ValidTarget$ Player "
                                 "| ReplaceWith$ DmgTwice"),
                  QStringLiteral("SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                                 "SVar:X:ReplaceCount$DamageAmount/Twice"));
    EXPECT_EQ(elsewhere.kind, ReplacementSpec::Unsupported);
}

TEST(DamageRunchainSpecTest, DoublingBodyWithAFollowUpLinkStaysUnsupported)
{
    // Desperate Gambit / Impulsive Maneuvers: the doubling is followed by exiling the Effect.
    const ReplacementSpec spec =
        parseLine(QStringLiteral("Event$ DamageDone | ValidSource$ Card.IsRemembered,Emblem.IsRemembered | "
                                 "ReplaceWith$ DmgTwice"),
                  QStringLiteral("SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ WinX | "
                                 "SubAbility$ ExileEffect\n"
                                 "SVar:WinX:ReplaceCount$DamageAmount/Twice\n"
                                 "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | "
                                 "Destination$ Exile"));
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
}
