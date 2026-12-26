// t8-077: player-valued UnlessPayer forms read through PlayerSpec (the triggered card's controller, the triggering
// spell ability's controller, a remembered card's controller, the link's targeted player), and a per-counter unless
// cost repeats every part whose payment reads its amount.
// Scripts are made-up cards.

#include <QDirIterator>
#include <QFile>
#include <QSet>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
FaceSupport check(const char *ability, const char *types = "Sorcery")
{
    const QString body = QString::fromLatin1(ability);
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:%1\n%2%3\n")
                             .arg(QString::fromLatin1(types),
                                  body.startsWith(QLatin1String("T:")) ? QString() : QStringLiteral("A:"), body);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability, const char *types = "Sorcery")
{
    const FaceSupport s = check(ability, types);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

UnlessSpec parse(const char *link)
{
    return UnlessSpec::parse(ScriptAbility::parse(QString::fromLatin1(link)));
}
} // namespace

TEST(T8077ActingPlayerReaderPayer, TriggeredCardLkiControllerIsTheTriggeredCardsController)
{
    // Charismatic Conqueror: "they may tap that permanent" - the payer is the controller of the card that triggered.
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("TriggeredCardLKIController")).kind,
              PlayerSpec::Kind::TriggeredCardController);
    const UnlessSpec spec = parse("DB$ Token | UnlessCost$ 1 | UnlessPayer$ TriggeredCardLKIController");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Defined);
    EXPECT_EQ(spec.payerText, QStringLiteral("TriggeredCardLKIController"));
    EXPECT_TRUE(
        supported("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.OppCtrl | "
                  "Execute$ TrigToken | TriggerZones$ Battlefield\n"
                  "SVar:TrigToken:DB$ Token | TokenScript$ w_1_1_vampire | UnlessCost$ 1 | "
                  "UnlessPayer$ TriggeredCardLKIController",
                  "Creature"));
}

TEST(T8077ActingPlayerReaderPayer, TriggeredSpellAbilityControllerIsTheTriggeredSourcesController)
{
    // Strict Proctor: "counter that ability unless its controller pays" - the payer is the controller of the
    // triggering spell ability, which the trigger records as its source's controller.
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("TriggeredSpellAbilityController")).kind,
              PlayerSpec::Kind::TriggeredSourceController);
    const UnlessSpec spec = parse("DB$ Draw | UnlessCost$ 2 | UnlessPayer$ TriggeredSpellAbilityController");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Defined);
    // A BecomesTarget trigger records the targeting spell ability's controller.
    EXPECT_TRUE(supported("T:Mode$ BecomesTarget | ValidTarget$ Creature | Execute$ TrigCounter | "
                          "TriggerZones$ Battlefield\n"
                          "SVar:TrigCounter:DB$ Draw | UnlessCost$ 2 | UnlessPayer$ TriggeredSpellAbilityController",
                          "Creature"));
}

TEST(T8077ActingPlayerReaderPayer, RememberedControllerAndNonTriggeredCardControllerAreDefinedPayers)
{
    for (const char *payer : {"RememberedController", "NonTriggeredCardController"}) {
        const UnlessSpec spec = parse((std::string("DB$ Draw | UnlessCost$ 1 | UnlessPayer$ ") + payer).c_str());
        EXPECT_TRUE(spec.isSupported()) << payer << ": " << spec.unsupported.join(",").toStdString();
        EXPECT_EQ(spec.payer, UnlessSpec::Payer::Defined) << payer;
    }
}

TEST(T8077ActingPlayerReaderPayer, PlayerTargetedByIsTheLinksTargetedPlayer)
{
    // Kuroki, Thief of Talents: the targeted opponent may draw four cards instead.
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Player.targetedBy")).kind, PlayerSpec::Kind::TargetedPlayer);
    const UnlessSpec spec = parse("DB$ RevealHand | ValidTgts$ Opponent | UnlessCost$ Draw<4/Player.targetedBy> | "
                                  "UnlessPayer$ Player.targetedBy | UnlessSwitched$ True");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Targeted);
    // With no target of its own the link has nobody to name.
    EXPECT_FALSE(supported("SP$ Draw | UnlessCost$ 2 | UnlessPayer$ Player.targetedBy"));
    EXPECT_TRUE(supported("SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | UnlessCost$ 2 | "
                          "UnlessPayer$ Player.targetedBy"));
}

TEST(T8077ActingPlayerReaderPayer, TapTypeCostIsPaidByTheDefinedPayer)
{
    // Charismatic Conqueror: the opponent who controls the triggering permanent may tap it. The Tap link names
    // that payer, and the handler asks them (not the caster) to pick.
    const UnlessSpec spec = parse("DB$ Token | UnlessCost$ tapXType<1/Card.TriggeredCard/that card> | "
                                  "UnlessPayer$ TriggeredCardLKIController");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Defined);
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("Tap"));
    EXPECT_EQ(pay.param(QStringLiteral("Defined")), QStringLiteral("TriggeredCardLKIController"));
    EXPECT_EQ(pay.param(QStringLiteral("CardChoices")), QStringLiteral("Card.TriggeredCard.YouCtrl"));
    // At payment time the payer is the one the unless question named.
    EXPECT_EQ(spec.paymentLinks(5).first().param(QStringLiteral("Defined")), QStringLiteral("RepeatEachPlayer:5"));
    EXPECT_TRUE(supported("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                          "ValidCard$ Creature.OppCtrl+untapped | Execute$ TrigToken | TriggerZones$ Battlefield\n"
                          "SVar:TrigToken:DB$ Token | TokenScript$ w_1_1_vampire | "
                          "UnlessCost$ tapXType<1/Card.TriggeredCard/that card> | "
                          "UnlessPayer$ TriggeredCardLKIController",
                          "Creature"));
}

TEST(T8077ActingPlayerReaderPayer, PerCounterRepeatsEveryPartWhosePaymentReadsItsAmount)
{
    // A cumulative upkeep cost is owed once per age counter. The server multiplies the part's amount and the mana,
    // so every part whose payment link reads the amount can repeat.
    for (const char *cost : {"PayLife<1>", "B PayLife<1>", "Sac<1/Creature>", "Sac<1/Land>", "Draw<1/You>",
                             "Discard<1/Card>", "AddCounter<1/M1M1>", "AddCounter<1/M1M1/CARDNAME>", "Mill<1>",
                             "PutCardToLibFromSameGrave<2/-1/Card>", "AddMana<1/R>"}) {
        const UnlessSpec spec = UnlessSpec::parse(
            ScriptAbility::parse(QStringLiteral("DB$ Sacrifice | Defined$ Self | UnlessCost$ %1 | UnlessPayer$ You | "
                                                "UnlessPerCounter$ AGE")
                                     .arg(QString::fromLatin1(cost))));
        EXPECT_TRUE(spec.isSupported()) << cost << ": " << spec.unsupported.join(",").toStdString();
        EXPECT_EQ(spec.perCounter, QStringLiteral("AGE")) << cost;
    }
}

TEST(T8077ActingPlayerReaderPayer, PerCounterRefusesShapesThatCannotRepeat)
{
    // Half a life total is not linear, the source is one card, and one counter of any type is a fixed one. A counter
    // on another permanent is read since t8-644 (one pick per payment), so it is not in this list.
    for (const char *cost : {"LifeTotalHalfUp", "Sac<1/CARDNAME>", "RemoveAnyCounter<1/Any/Permanent>",
                             "ExileAnyGrave<1/Card.TriggeredCard>"}) {
        const UnlessSpec spec = UnlessSpec::parse(
            ScriptAbility::parse(QStringLiteral("DB$ Sacrifice | Defined$ Self | UnlessCost$ %1 | UnlessPayer$ You | "
                                                "UnlessPerCounter$ AGE")
                                     .arg(QString::fromLatin1(cost))));
        EXPECT_FALSE(spec.isSupported()) << cost;
        EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("unless:per-counter"))) << cost;
    }
    // Only the permanent's controller pays its upkeep.
    EXPECT_FALSE(
        UnlessSpec::parse(ScriptAbility::parse(
                              "DB$ Sacrifice | Defined$ Self | UnlessCost$ PayLife<1> | UnlessPayer$ TriggeredPlayer | "
                              "UnlessPerCounter$ AGE"))
            .isSupported());
}

// ---- #2783: every payment link must pass its own support check, or a player who chose to pay pays nothing. ----

namespace
{
/// The links the server runs for @p spec once somebody paid: a payer other than the caster is named by id (see the
/// resolve in server_card_effects.cpp).
QList<ScriptAbility> linksAsPaid(const UnlessSpec &spec)
{
    return spec.paymentLinks(spec.payer == UnlessSpec::Payer::You ? -1 : 2);
}

/// Every reason a payment link of @p spec is refused for, empty when all of them run.
std::string refusedPayments(const UnlessSpec &spec, const TriggerScope &scope)
{
    QStringList refused;
    for (const ScriptAbility &link : linksAsPaid(spec)) {
        // GainLife and PutCardToLibFromSameGrave read the player an earlier ChoosePlayer link of the payment picked.
        const QStringList reasons = checkAbilityLink(link, true, nullptr, scope);
        if (!reasons.isEmpty()) {
            refused.append(link.api + QStringLiteral(": ") + reasons.join(QLatin1Char(',')));
        }
    }
    return refused.join(QStringLiteral("; ")).toStdString();
}
} // namespace

TEST(T8077ActingPlayerReaderPayer, EveryPaymentLinkPassesItsSupportCheckForEveryPayer)
{
    TriggerScope scope;
    scope.hasTriggeredPlayer = true;
    scope.hasTriggeredCardController = true;
    scope.hasTriggeredActivator = true;
    scope.hasTriggeredSpell = true;
    scope.hasTriggeredCard = true;
    scope.hasTriggeredNewCard = true;
    scope.newCardInGraveyard = true;
    scope.hasTriggeredSource = true;
    scope.hasTriggeredSources = true;
    const char *payers[] = {"You",       "Targeted",           "TriggeredCardController", "TriggeredPlayer",
                            "Player",    "TriggeredActivator", "Player.Opponent",         "TriggeredCardLKIController",
                            "Remembered"};
    const char *costs[] = {"PayLife<2>",
                           "LifeTotalHalfUp",
                           "GainLife<1/Player.Opponent>",
                           "DamageYou<2>",
                           "PayEnergy<2>",
                           "Blight<1>",
                           "ExileAnyGrave<1/Card.TriggeredNewCard>",
                           "ExiledMoveToGrave<1/Card.OppOwn>",
                           "ExileFromHand<1/Card>",
                           "PutCardToLibFromGrave<1/-1/Card>",
                           "PutCardToLibFromHand<1/0/Card>",
                           "PutCardToLibFromSameGrave<2/-1/Card>",
                           "RemoveAnyCounter<1/Any/CARDNAME>",
                           "RemoveAnyCounter<1/Any/Permanent>",
                           "Draw<1/You>",
                           "Draw<1/Player.Activator>",
                           "Draw<1/Player.TriggeredPlayer>",
                           "Mill<1>",
                           "Reveal<1/Creature>",
                           "tapXType<1/Creature>",
                           "tapXType<2/Creature;Treasure/creatures and/or Treasures>",
                           "Sac<1/CARDNAME>",
                           "Sac<1/Card.TriggeredSource>",
                           "Sac<2/Artifact;Creature>",
                           "SubCounter<1/OIL>",
                           "AddCounter<1/M1M1>",
                           "AddCounter<1/M1M1/Creature.YouCtrl/a creature you control>",
                           "AddMana<1/R>",
                           "Behold<1/Elf>",
                           "Return<1/CARDNAME>",
                           "Return<1/Card.TriggeredSource>",
                           "Return<1/Land>",
                           "ExileFromGrave<1/CARDNAME>",
                           "ExileFromGrave<2/Card>",
                           "Discard<1/Hand>",
                           "Discard<1/Random>",
                           "Discard<1/Creature;Land>"};
    for (const char *cost : costs) {
        bool someonePays = false;
        for (const char *payer : payers) {
            const UnlessSpec spec =
                UnlessSpec::parse(ScriptAbility::parse(QStringLiteral("DB$ Draw | UnlessCost$ %1 | UnlessPayer$ %2")
                                                           .arg(QLatin1String(cost), QLatin1String(payer))));
            if (!spec.isSupported()) {
                continue; // the cost stays manual for this payer: nobody is asked
            }
            someonePays = true;
            EXPECT_FALSE(linksAsPaid(spec).isEmpty()) << cost << " by " << payer;
            EXPECT_EQ(refusedPayments(spec, scope), std::string()) << cost << " by " << payer;
        }
        EXPECT_TRUE(someonePays) << cost;
    }
}

TEST(T8077ActingPlayerReaderPayer, ATapPaymentNamesOnePlayer)
{
    const auto tap = [](const char *who) {
        return checkAbilityLink(ScriptAbility::parse(QStringLiteral("DB$ Tap | Defined$ %1 | CardChoices$ "
                                                                    "Creature.YouCtrl | AnyNumber$ True | "
                                                                    "ChoiceAmount$ 1 | ChoiceExactly$ True")
                                                         .arg(QLatin1String(who))));
    };
    EXPECT_TRUE(tap("You").isEmpty());
    EXPECT_TRUE(tap("RepeatEachPlayer:3").isEmpty());
    // Several players can't share one pick, and a card is not a player.
    for (const char *who : {"Opponent", "Player", "Self", "Enchanted"}) {
        EXPECT_EQ(tap(who), QStringList{QStringLiteral("param:Tap.Defined")}) << who;
    }
}

// Real-script census: every non-mana unless cost the support check accepts has payment links it accepts too. Skipped
// unless FORGE_CARDSFOLDER is set.
TEST(T8077ActingPlayerReaderPayer, RealScriptPaymentLinksPassTheirSupportCheck)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to read real scripts";
    }
    int checked = 0;
    QDirIterator it(folder, {"*.txt"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QString text = QString::fromUtf8(file.readAll());
        if (!text.contains(QLatin1String("UnlessCost$")) && !text.contains(QLatin1String("Cumulative upkeep")) &&
            !text.contains(QLatin1String("Cost$"))) {
            continue;
        }
        for (const CardFace &face : CardScript::parse(text).faces) {
            const auto walk = [&](ScriptAbility link, const TriggerScope &scope) {
                bool target = false;
                for (int depth = 0; link.isValid() && depth < 12; ++depth) {
                    target = target || link.has(QStringLiteral("ValidTgts"));
                    UnlessSpec spec = UnlessSpec::parse(link, &face.svars);
                    if (spec.present && spec.hasPart && spec.isSupported() &&
                        checkAbilityLink(link, true, &face.svars, scope, target).isEmpty()) {
                        // Worked out by the server when it asks. A part priced from a card's mana cost keeps no
                        // amount: it is paid as mana and has no payment link (#3759).
                        const auto fillAmount = [](CostPart &part) {
                            if (!definedCostSource(part.kind)) {
                                part.amount = qMax(1, part.amount);
                            }
                        };
                        fillAmount(spec.part);
                        for (CostPart &each : spec.extraParts) {
                            fillAmount(each);
                        }
                        ++checked;
                        EXPECT_EQ(refusedPayments(spec, scope), std::string())
                            << face.name.toStdString() << ": " << link.param(QStringLiteral("UnlessCost")).toStdString()
                            << " by " << spec.payerText.toStdString();
                    }
                    link = ScriptAbility::parse(face.svars.value(link.param(QStringLiteral("SubAbility")).trimmed()));
                }
            };
            for (const ScriptAbility &ability : face.abilities) {
                walk(ability, {});
            }
            for (const ScriptAbility &trigger : face.triggers) {
                const QString execute = trigger.param(QStringLiteral("Execute")).trimmed();
                walk(UnlessSpec::fromTriggerCost(ScriptAbility::parse(face.svars.value(execute))),
                     triggerScopeFor(trigger));
            }
        }
    }
    EXPECT_GT(checked, 100);
}

TEST(T8077ActingPlayerReaderPayer, ShelteringAncientAndAborothAreAutomated)
{
    const auto upkeep = [](const char *cost) {
        const FaceSupport s = checkSupport(CardScript::parse(QStringLiteral("Name:Test\nManaCost:1 G\nTypes:Creature\n"
                                                                            "PT:5/5\nK:Cumulative upkeep:%1\n")
                                                                 .arg(QLatin1String(cost)))
                                               .faces[0]);
        return s.abilities.size() == 1 && s.abilities[0].supported;
    };
    EXPECT_TRUE(upkeep("AddCounter<1/P1P1/Creature.OppCtrl/creature an opponent controls>:Put a counter."));
    EXPECT_TRUE(upkeep("AddCounter<1/M1M1>:Put a -1/-1 counter on CARDNAME."));
}

// The cards of #2783 and #2772, from their real scripts. Skipped unless FORGE_CARDSFOLDER is set.
TEST(T8077ActingPlayerReaderPayer, RealTapCostCardsAndShelteringAncientAreAutomated)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to read real scripts";
    }
    const auto unsupported = [&folder](const char *path) {
        QStringList out;
        QFile file(folder + QLatin1Char('/') + QLatin1String(path));
        if (!file.open(QIODevice::ReadOnly)) {
            return QStringList{QStringLiteral("missing file")};
        }
        for (const AbilitySupport &each :
             checkSupport(CardScript::parse(QString::fromUtf8(file.readAll())).faces[0]).abilities) {
            if (!each.supported) {
                out.append(each.reasons);
            }
        }
        return out;
    };
    for (const char *path :
         {"k/koskun_falls.txt", "p/public_thoroughfare.txt", "c/command_bridge.txt", "s/saheeli_filigree_master.txt",
          "r/rent_is_due.txt", "c/charismatic_conqueror.txt", "r/reservoir_kraken.txt", "a/aboroth.txt"}) {
        EXPECT_EQ(unsupported(path).join(QLatin1Char(',')).toStdString(), std::string()) << path;
    }
    EXPECT_FALSE(unsupported("s/sheltering_ancient.txt").contains(QStringLiteral("unless:per-counter")));
}
