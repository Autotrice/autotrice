/** @file player_word_predicate_test.cpp
 *  @brief review-G1: the player-word questions readers used to answer by hand-matching strings are asked of
 *         rules::PlayerSpec instead: "every opponent" (isOpponentsOnly) and Forge's `A & B` joiner (joinedParts).
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/life_static.h>
#include <libcockatrice/rules/paused_pick.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/protection_spec.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using rules::PlayerSpec;
using namespace rules;

namespace
{
struct Line
{
    CardFace face;
    ReplacementSpec spec;
};

/// A made-up card with @p text (an `R:` line and its SVars); the spec of its first replacement line.
Line line(const QString &text)
{
    Line out;
    out.face =
        CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human\nPT:2/2\n") + text).faces[0];
    out.spec = ReplacementSpec::parse(out.face, out.face.replacements[0]);
    return out;
}

/// @p text with every `{who}` replaced by @p who.
QString with(QString text, const QString &who)
{
    return text.replace(QStringLiteral("{who}"), who);
}

const QStringList kOpponentWords = {QStringLiteral("Opponent"), QStringLiteral("Player.Opponent"),
                                    QStringLiteral("Player.Other")};
} // namespace

TEST(PlayerWordPredicate, OpponentsOnlyIsThePlainOpponentWords)
{
    for (const char *form : {"Opponent", "Player.Opponent", " Player.Opponent ", "Player.Other"}) {
        EXPECT_TRUE(PlayerSpec::parse(form).isOpponentsOnly()) << form;
    }
    // A property on an opponent base names some opponents, not every one; the other player words are not opponents.
    for (const char *form : {"Opponent.withMoreLandsThanYou", "Opponent.IsCorrupted", "Player", "You", "Opponents",
                             "OppNonTriggeredTarget", "TriggeredCardOpponent", "Player.OppCtrl", ""}) {
        EXPECT_FALSE(PlayerSpec::parse(form).isOpponentsOnly()) << form;
    }
}

TEST(PlayerWordPredicate, PlayerYouReadsAsYou)
{
    // Forge's `Player.You` spelling is the bare `You` word (the property forms already use that base).
    for (const char *form : {"You", "Player.You", " Player.You "}) {
        EXPECT_EQ(PlayerSpec::parse(form).kind, PlayerSpec::Kind::You) << form;
        EXPECT_FALSE(PlayerSpec::parse(form).isOpponentsOnly()) << form;
    }
    // The CantTarget player-word reader reads `Player.You` as You, not None (which would report it unsupported).
    for (const char *who : {"You", "Player.You"}) {
        const CantTargetStatic cant = CantTargetStatic::parse(ScriptAbility::parse(
            QStringLiteral("Mode$ CantTarget | ValidTarget$ %1 | Activator$ %1").arg(QLatin1String(who))));
        ASSERT_TRUE(cant.present) << who;
        EXPECT_TRUE(cant.isSupported()) << who << ": " << cant.reasons.join(',').toStdString();
        EXPECT_TRUE(cant.hasPlayer) << who;
        EXPECT_EQ(cant.players, ValidSelector::PlayerWord::You) << who;
        EXPECT_EQ(cant.activator, ValidSelector::PlayerWord::You) << who;
    }
}

TEST(PlayerWordPredicate, JoinedPartsSplitsForgesJoiner)
{
    EXPECT_EQ(PlayerSpec::joinedParts(QStringLiteral("CardController & ReplacedTarget")),
              (QStringList{QStringLiteral("CardController"), QStringLiteral("ReplacedTarget")}));
    EXPECT_EQ(
        PlayerSpec::joinedParts(QStringLiteral(" You & TriggeredTarget & TriggeredPlayer ")),
        (QStringList{QStringLiteral("You"), QStringLiteral("TriggeredTarget"), QStringLiteral("TriggeredPlayer")}));
    // No joiner, or an empty side: not a joined value.
    for (const char *form : {"You", "", "You & ", " & You", "You &  & Player"}) {
        EXPECT_TRUE(PlayerSpec::joinedParts(form).isEmpty()) << form;
    }
}

TEST(PlayerWordPredicate, CombinedKindReadsThroughTheJoiner)
{
    const PlayerSpec both = PlayerSpec::parse(QStringLiteral("You & TriggeredTarget"));
    ASSERT_EQ(both.kind, PlayerSpec::Kind::Combined);
    ASSERT_EQ(both.parts.size(), 2);
    EXPECT_EQ(both.parts[0].kind, PlayerSpec::Kind::You);
    EXPECT_EQ(both.parts[1].kind, PlayerSpec::Kind::TriggeredTarget);
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("You & ")).kind, PlayerSpec::Kind::Unsupported);
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Targeted & You")).kind, PlayerSpec::Kind::Unsupported);
}

// The behaviour change: every reader that used to hand-match `Opponent || Player.Opponent` asks isOpponentsOnly, so
// `Player.Other` (Forge's other spelling of "an opponent") reads the same at each of them.

TEST(PlayerWordPredicate, EnterChoosePlayerTakesEveryOpponentSpelling)
{
    // Canker Abomination's line, with its Choices$ spelled each way. It used to take only `Player.Opponent`.
    const QString text = QStringLiteral(
        "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ChooseP | "
        "ReplacementResult$ Updated | Description$ x\n"
        "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ {who} | AILogic$ LeastCreatures | SubAbility$ Put\n"
        "SVar:Put:DB$ PutCounter | ETB$ True | Defined$ Self | CounterType$ M1M1 | CounterNum$ X\n"
        "SVar:X:Count$Valid Creature.ChosenCtrl\n");
    for (const QString &who : kOpponentWords) {
        const Line l = line(with(text, who));
        EXPECT_TRUE(l.spec.enterPrompt().choosePlayer) << who.toStdString();
        EXPECT_TRUE(l.spec.enterPrompt().reasons.isEmpty()) << who.toStdString();
        // The pick is offered to the opponents only (choose.cpp reads the same word the same way).
        const EtbChooseSpec etb = EtbChooseSpec::parse(l.face);
        EXPECT_TRUE(etb.playerChoice) << who.toStdString();
        EXPECT_TRUE(etb.opponentsOnly) << who.toStdString();
    }
    // Any player, or some opponents only, is not this prompt.
    for (const char *who : {"Player", "Opponent.withMoreLandsThanYou"}) {
        const Line l = line(with(text, QString::fromLatin1(who)));
        EXPECT_FALSE(l.spec.enterPrompt().choosePlayer) << who;
        EXPECT_TRUE(l.spec.enterPrompt().reasons.contains(QStringLiteral("etbchoose:player"))) << who;
    }
}

TEST(PlayerWordPredicate, PreventionTargetTakesEveryOpponentSpelling)
{
    const QString text =
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ {who} | Prevent$ True | "
                       "Description$ x\n");
    for (const QString &who : kOpponentWords) {
        const Line l = line(with(text, who));
        EXPECT_TRUE(l.spec.prevention().targetOpponent) << who.toStdString();
        EXPECT_TRUE(l.spec.prevention().permanentSupported()) << who.toStdString();
    }
    EXPECT_FALSE(line(with(text, QStringLiteral("Opponent.withMoreLandsThanYou"))).spec.prevention().targetOpponent);
}

TEST(PlayerWordPredicate, MillAmountTakesEveryOpponentSpelling)
{
    // Bruvac the Grandiloquent's line.
    const QString text = QStringLiteral(
        "R:Event$ Mill | ActiveZones$ Battlefield | ValidPlayer$ {who} | ReplaceWith$ MillTwice | Description$ x\n"
        "SVar:MillTwice:DB$ ReplaceEffect | VarName$ Number | VarValue$ X\n"
        "SVar:X:ReplaceCount$Number/Twice\n");
    for (const QString &who : kOpponentWords) {
        const Line l = line(with(text, who));
        EXPECT_EQ(l.spec.kind, ReplacementSpec::MillAmountLine) << who.toStdString();
        EXPECT_TRUE(l.spec.millAmount().opponent) << who.toStdString();
    }
    EXPECT_NE(line(with(text, QStringLiteral("Opponent.withMoreLandsThanYou"))).spec.kind,
              ReplacementSpec::MillAmountLine);
}

TEST(PlayerWordPredicate, DamageChainChoosePlayerTakesEveryOpponentSpelling)
{
    // Khârn the Betrayer's line.
    const QString text =
        QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Pick | "
                       "PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
                       "SVar:Pick:DB$ ChoosePlayer | Choices$ {who} | SubAbility$ Give\n"
                       "SVar:Give:DB$ GainControl | NewController$ ChosenPlayer | SubAbility$ Clear\n"
                       "SVar:Clear:DB$ Cleanup | ClearChosenPlayer$ True\n");
    for (const QString &who : kOpponentWords) {
        const Line l = line(with(text, who));
        EXPECT_TRUE(l.spec.bodySupported(l.face)) << who.toStdString();
    }
    const Line some = line(with(text, QStringLiteral("Opponent.withMoreLandsThanYou")));
    EXPECT_FALSE(some.spec.bodySupported(some.face));
}

TEST(PlayerWordPredicate, DrawChainTakesEveryOpponentSpelling)
{
    const QString text =
        QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ OppDraws | "
                       "Description$ x\n"
                       "SVar:OppDraws:DB$ Draw | Defined$ {who} | NumCards$ 1\n");
    for (const QString &who : kOpponentWords) {
        const Line l = line(with(text, who));
        EXPECT_TRUE(l.spec.bodySupported(l.face)) << who.toStdString();
    }
    const Line some = line(with(text, QStringLiteral("Opponent.withMoreLandsThanYou")));
    EXPECT_FALSE(some.spec.bodySupported(some.face));
}

TEST(PlayerWordPredicate, PlayerCounterRemovalTakesEveryOpponentSpelling)
{
    for (const QString &who : kOpponentWords) {
        const ScriptAbility line = ScriptAbility::parse(
            QStringLiteral("DB$ RemoveCounter | Defined$ %1 | CounterType$ All | CounterNum$ All").arg(who));
        EXPECT_TRUE(removesPlayerCounters(line)) << who.toStdString();
        EXPECT_EQ(checkAbilityLink(line), QStringList{}) << who.toStdString();
    }
    for (const char *who : {"Opponent.withMoreLandsThanYou", "Player", "TriggeredPlayer", "Opponents"}) {
        const ScriptAbility line =
            ScriptAbility::parse(QStringLiteral("DB$ RemoveCounter | Defined$ %1 | CounterType$ All | CounterNum$ All")
                                     .arg(QString::fromLatin1(who)));
        EXPECT_FALSE(removesPlayerCounters(line)) << who;
    }
}

TEST(PlayerWordPredicate, LibraryLookOpponentWordsTakeEverySpelling)
{
    for (const QString &who : kOpponentWords) {
        const QString scry = QStringLiteral("DB$ Scry | ScryNum$ 1 | Defined$ %1 | Optional$ True").arg(who);
        const QString surveil = QStringLiteral("DB$ Surveil | Amount$ 1 | Defined$ %1 | Optional$ True").arg(who);
        const QString dig = QStringLiteral("DB$ Dig | DigNum$ 3 | ChangeNum$ 1 | Choser$ %1 | DestinationZone$ Exile | "
                                           "DestinationZone2$ Hand")
                                .arg(who);
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(scry)), QStringList{}) << who.toStdString();
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(surveil)), QStringList{}) << who.toStdString();
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(dig)), QStringList{}) << who.toStdString();
    }
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(
                                     "DB$ Scry | ScryNum$ 1 | Defined$ Opponent.withMoreLandsThanYou | Optional$ True"))
                    .contains(QStringLiteral("param:Scry.Optional")));
    EXPECT_TRUE(
        checkAbilityLink(
            ScriptAbility::parse(
                "DB$ Dig | DigNum$ 3 | ChangeNum$ 1 | Choser$ Opponent.withMoreLandsThanYou | DestinationZone$ Exile | "
                "DestinationZone2$ Hand"))
            .contains(QStringLiteral("param:Dig.Choser")));
}

TEST(PlayerWordPredicate, ManifestDefinedPlayerTakesEveryOpponentSpelling)
{
    for (const QString &who : kOpponentWords) {
        for (const char *api : {"Manifest", "ManifestDread"}) {
            const QString line = QStringLiteral("DB$ %1 | DefinedPlayer$ %2").arg(QLatin1String(api), who);
            EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(line)), QStringList{}) << api << " / " << who.toStdString();
        }
    }
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ Manifest | DefinedPlayer$ Opponent.withMoreLandsThanYou"))
                    .contains(QStringLiteral("param:Manifest.DefinedPlayer")));
}

TEST(PlayerWordPredicate, EtbReplacementChoosePlayerTakesEveryOpponentSpelling)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nK:ETBReplacement:Other:ChooseP\n"
                                        "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ {who}\n");
    for (const QString &who : kOpponentWords) {
        const CardFace face = CardScript::parse(with(text, who)).faces[0];
        const EtbChooseSpec spec = EtbChooseSpec::parse(face);
        EXPECT_TRUE(spec.playerChoice) << who.toStdString();
        EXPECT_TRUE(spec.opponentsOnly) << who.toStdString();
        EXPECT_TRUE(spec.unsupported.isEmpty()) << who.toStdString() << " " << spec.unsupported.join(',').toStdString();
    }
    const CardFace bad = CardScript::parse(with(text, QStringLiteral("Opponent.withMoreLandsThanYou"))).faces[0];
    EXPECT_TRUE(EtbChooseSpec::parse(bad).unsupported.contains(QStringLiteral("etbchoose:player-choices")));
}

TEST(PlayerWordPredicate, LifeStaticTakesEveryOpponentSpelling)
{
    for (const QString &who : kOpponentWords) {
        const LifeStatic spec =
            LifeStatic::parse(ScriptAbility::parse(QStringLiteral("Mode$ CantGainLife | ValidPlayer$ %1").arg(who)));
        EXPECT_TRUE(spec.supported()) << who.toStdString();
        EXPECT_EQ(spec.players, LifeStatic::Opponents) << who.toStdString();
    }
    EXPECT_FALSE(
        LifeStatic::parse(ScriptAbility::parse("Mode$ CantGainLife | ValidPlayer$ Opponent.withMoreLandsThanYou"))
            .supported());
}

TEST(PlayerWordPredicate, RepeatEachPlayersTakesEveryOpponentSpelling)
{
    const QMap<QString, QString> svars{{"A", "DB$ Draw | Defined$ You | NumCards$ 1"}};
    for (const QString &who : kOpponentWords) {
        const RepeatEachPlan plan = RepeatEachPlan::parse(
            ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | RepeatPlayers$ %1 | RepeatSubAbility$ A").arg(who)),
            svars);
        EXPECT_TRUE(plan.isSupported()) << who.toStdString() << ": " << plan.reasons.join(',').toStdString();
        EXPECT_EQ(plan.who, RepeatEachPlan::Who::Opponents) << who.toStdString();
        const RepeatEachPlan clear = RepeatEachPlan::parse(
            ScriptAbility::parse(QStringLiteral("SP$ RepeatEach | RepeatPlayers$ %1 | RepeatSubAbility$ A | "
                                                "ClearRememberedBeforeLoop$ True")
                                     .arg(who)),
            svars);
        EXPECT_TRUE(clear.isSupported()) << who.toStdString() << ": " << clear.reasons.join(',').toStdString();
    }
    const RepeatEachPlan property = RepeatEachPlan::parse(
        ScriptAbility::parse("DB$ RepeatEach | RepeatPlayers$ Opponent.withMoreLandsThanYou | RepeatSubAbility$ A"),
        svars);
    EXPECT_FALSE(property.isSupported());
}

TEST(PlayerWordPredicate, AlternativeCostGainLifeReadsEveryOpponentSpelling)
{
    const auto alt = [](const QString &who) {
        return AlternativeCostStatic::parse(
            ScriptAbility::parse(QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | "
                                                "Cost$ GainLife<6/%1/*>")
                                     .arg(who)),
            {});
    };
    for (const QString &who : kOpponentWords) {
        const AlternativeCostStatic parsed = alt(who);
        ASSERT_TRUE(parsed.isSupported()) << who.toStdString() << ": " << parsed.reasons.join(',').toStdString();
        ASSERT_EQ(parsed.picks.size(), 1) << who.toStdString();
        EXPECT_EQ(parsed.picks[0].kind, AltCostPick::OpponentGainsLife) << who.toStdString();
        EXPECT_EQ(parsed.picks[0].eachOther, who == QStringLiteral("Player.Other")) << who.toStdString();
    }
    EXPECT_FALSE(alt(QStringLiteral("Opponent.withMoreLandsThanYou")).isSupported());
}

TEST(PlayerWordPredicate, CostModifierActivatorTakesEveryOpponentSpelling)
{
    for (const QString &who : kOpponentWords) {
        const CostModifier mod = CostModifier::parse(ScriptAbility::parse(
            QStringLiteral("Mode$ RaiseCost | ValidCard$ Card | Activator$ %1 | Type$ Spell | Amount$ 1").arg(who)));
        EXPECT_TRUE(mod.isSupported()) << who.toStdString() << ": " << mod.reasons.join(',').toStdString();
        EXPECT_EQ(mod.activator, CostModifier::Activator::Opponent) << who.toStdString();
    }
    const ScriptAbility badLine = ScriptAbility::parse(
        "Mode$ RaiseCost | ValidCard$ Card | Activator$ Opponent.withMoreLandsThanYou | Type$ Spell | Amount$ 1");
    EXPECT_EQ(CostModifier::parse(badLine).activator, CostModifier::Activator::Other);
    EXPECT_TRUE(
        CostModifier::staticReasons(badLine).contains(QStringLiteral("activator:Opponent.withMoreLandsThanYou")));
}

TEST(PlayerWordPredicate, PausedPickPlayerGroupsTakeEveryOpponentSpelling)
{
    for (const QString &who : kOpponentWords) {
        EXPECT_TRUE(randomSacrificeAsksNobody(ScriptAbility::parse(
            QStringLiteral("DB$ Sacrifice | Defined$ %1 | SacValid$ Creature | Random$ True").arg(who))))
            << who.toStdString();
        EXPECT_TRUE(unpromptedPick(
            ScriptAbility::parse(QStringLiteral("DB$ Discard | Mode$ Random | NumCards$ 1 | Defined$ %1").arg(who))))
            << who.toStdString();
    }
    for (const char *who : {"Opponent.withMoreLandsThanYou", "TriggeredPlayer", "Opponents"}) {
        EXPECT_FALSE(randomSacrificeAsksNobody(
            ScriptAbility::parse(QStringLiteral("DB$ Sacrifice | Defined$ %1 | SacValid$ Creature | Random$ True")
                                     .arg(QString::fromLatin1(who)))))
            << who;
        EXPECT_FALSE(unpromptedPick(ScriptAbility::parse(
            QStringLiteral("DB$ Discard | Mode$ Random | NumCards$ 1 | Defined$ %1").arg(QString::fromLatin1(who)))))
            << who;
    }
}

TEST(PlayerWordPredicate, ProtectionQualitiesReadEveryOpponentSpelling)
{
    for (const QString &who : kOpponentWords) {
        const QString keyword = QStringLiteral("Protection:%1:each opponent").arg(who);
        EXPECT_TRUE(isGrantableParamKeyword(keyword)) << keyword.toStdString();
        const ProtectionSpec spec = ProtectionSpec::parse(keyword);
        ASSERT_TRUE(spec.present) << keyword.toStdString();
        ASSERT_TRUE(spec.selector.isSupported())
            << keyword.toStdString() << ": " << spec.selector.unsupported.join(',').toStdString();
        CardFacts facts;
        facts.youControl = false;
        EXPECT_EQ(spec.matches(facts), Match::Yes) << keyword.toStdString();
        facts.youControl = true;
        EXPECT_EQ(spec.matches(facts), Match::No) << keyword.toStdString();

        const PlayerKeywordStatic statik = PlayerKeywordStatic::parse(
            ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ You | AddKeyword$ %1").arg(keyword)));
        EXPECT_TRUE(statik.supported()) << keyword.toStdString() << ": " << statik.reasons.join(',').toStdString();
        EXPECT_EQ(statik.protections.size(), 1) << keyword.toStdString();
    }
    EXPECT_FALSE(isGrantableParamKeyword(QStringLiteral("Protection:Opponent.withMoreLandsThanYou:some")));
    EXPECT_FALSE(isGrantableParamKeyword(QStringLiteral("Protection:Player.Nonsense:none")));

    for (const QString &who : kOpponentWords) {
        const CantTargetStatic cant = CantTargetStatic::parse(
            ScriptAbility::parse(QStringLiteral("Mode$ CantTarget | ValidTarget$ %1 | Activator$ %1").arg(who)));
        ASSERT_TRUE(cant.present) << who.toStdString();
        EXPECT_TRUE(cant.isSupported()) << who.toStdString() << ": " << cant.reasons.join(',').toStdString();
        EXPECT_TRUE(cant.hasPlayer) << who.toStdString();
        EXPECT_EQ(cant.players, ValidSelector::PlayerWord::Opponent) << who.toStdString();
        EXPECT_EQ(cant.activator, ValidSelector::PlayerWord::Opponent) << who.toStdString();
    }
    const CantTargetStatic property =
        CantTargetStatic::parse(ScriptAbility::parse("Mode$ CantTarget | ValidTarget$ Opponent.withMoreLandsThanYou"));
    EXPECT_FALSE(property.hasPlayer);
}

TEST(PlayerWordPredicate, EnterChoiceOpponentChooserTakesEveryOpponentSpelling)
{
    const QString text = QStringLiteral(
        "Name:Test\nManaCost:4\nTypes:Artifact Creature Shapeshifter\nPT:*/*\n"
        "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | Layer$ Copy | ReplacementResult$ Updated | "
        "ReplaceWith$ MoldChoice | Description$ x\n"
        "SVar:MoldChoice:DB$ GenericChoice | Defined$ {who} | Choices$ GroundMold,AirMold\n"
        "SVar:GroundMold:DB$ Clone | Defined$ Self | SetPower$ 3 | SetToughness$ 3 | SpellDescription$ 3/3\n"
        "SVar:AirMold:DB$ Clone | Defined$ Self | SetPower$ 2 | SetToughness$ 2 | SpellDescription$ 2/2\n");
    for (const QString &who : kOpponentWords) {
        const CardFace face = CardScript::parse(with(text, who)).faces[0];
        const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements.first());
        ASSERT_EQ(spec.kind, ReplacementSpec::EnterPromptLine) << who.toStdString();
        EXPECT_EQ(spec.enterPrompt().kind, ReplacementSpec::EnterPrompt::Kind::Choice) << who.toStdString();
        EXPECT_TRUE(spec.enterPrompt().opponentChooses) << who.toStdString();
        EXPECT_TRUE(spec.enterPrompt().reasons.isEmpty())
            << who.toStdString() << ": " << spec.enterPrompt().reasons.join(',').toStdString();
        const EtbChooseSpec choose = EtbChooseSpec::parse(face);
        EXPECT_TRUE(choose.opponentChooses()) << who.toStdString();
        EXPECT_TRUE(choose.branchSvars == (QStringList{QStringLiteral("GroundMold"), QStringLiteral("AirMold")}))
            << who.toStdString();
    }
    const CardFace property = CardScript::parse(with(text, QStringLiteral("Opponent.withMoreLandsThanYou"))).faces[0];
    const ReplacementSpec bad = ReplacementSpec::parse(property, property.replacements.first());
    EXPECT_FALSE(bad.enterPrompt().opponentChooses);
    EXPECT_TRUE(bad.enterPrompt().reasons.contains(QStringLiteral("etbchoice:shape")));
}

TEST(PlayerWordPredicate, ChooserNamesOnePlayerRefusesNarrowedOpponents)
{
    for (const QString &who : kOpponentWords) {
        EXPECT_TRUE(chooserNamesOnePlayer(who)) << who.toStdString();
    }
    for (const char *who :
         {"Opponent.withMoreLandsThanYou", "Player.Opponent+withMoreLandsThanYou", "Player.Other.withMoreLandsThanYou",
          "Opponent.IsCorrupted", "OppNonRememberedController"}) {
        EXPECT_TRUE(PlayerSpec::parse(QString::fromLatin1(who)).isNarrowedOpponents()) << who;
        EXPECT_FALSE(chooserNamesOnePlayer(QString::fromLatin1(who))) << who;
    }
    for (const char *who : {"You", "Player", "Opponent", "Player.Opponent", "Player.Other"}) {
        EXPECT_FALSE(PlayerSpec::parse(QString::fromLatin1(who)).isNarrowedOpponents()) << who;
    }
}

TEST(PlayerWordPredicate, ReplacementBodiesSplitOnForgesJoiner)
{
    // Sokrates' body joins two players with Forge's ` & `; an unspaced `&` is not Forge's joiner and stays manual.
    const QString damage = QStringLiteral("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | "
                                          "Prevent$ True | IsCombat$ True | ValidSource$ Card.Self | ReplaceWith$ Draw "
                                          "| Description$ x\n"
                                          "SVar:Draw:DB$ Draw | Defined$ {who} | NumCards$ X\n"
                                          "SVar:X:ReplaceCount$DamageAmount/HalfDown\n");
    const Line joined = line(with(damage, QStringLiteral("CardController & ReplacedTarget")));
    EXPECT_TRUE(joined.spec.bodySupported(joined.face));
    const Line unspaced = line(with(damage, QStringLiteral("CardController&ReplacedTarget")));
    EXPECT_FALSE(unspaced.spec.bodySupported(unspaced.face));

    // The draw gate's own body reads `You & ReplacedPlayer` the same way.
    const QString draw =
        QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Both | "
                       "Description$ x\n");
    const auto bodyOf = [&](const QString &who) {
        return ReplacementSpec::parseDrawBody(
            line(draw).face, ScriptAbility::parse(QStringLiteral("DB$ Draw | Defined$ ") + who + " | NumCards$ 1"));
    };
    ASSERT_TRUE(bodyOf(QStringLiteral("You & ReplacedPlayer")).has_value());
    EXPECT_EQ(bodyOf(QStringLiteral("You & ReplacedPlayer"))->order, (QList<bool>{false, true}));
    EXPECT_TRUE(bodyOf(QStringLiteral("ReplacedPlayer")).has_value());
    EXPECT_FALSE(bodyOf(QStringLiteral("You&ReplacedPlayer")).has_value());
}
