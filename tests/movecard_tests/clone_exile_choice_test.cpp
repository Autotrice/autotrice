/** @file clone_exile_choice_test.cpp
 *  @brief Issue 4784 (CR 707.2, 607.2a): a Clone link copies a card in exile that its source exiled (Lazav, Wearer of
 * Faces). Uses the real Lazav script.
 *  Issue 4804 (CR 607.2a): a record names the card whose ability exiled, so what a permanent exiled as a copy and what
 * its own abilities exiled stay apart. Uses the real Cemetery Prowler script too.
 *  @ingroup Tests
 */

#include "game/copy_origin.h"
#include "game/effect_handler.h"
#include "game/effect_support_card_snapshot.h"
#include "game/effect_support_offer_lifecycle.h"
#include "game/effects/exiled_with.h"
#include "game/game_config.h"
#include "game/game_state_snapshot.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_exiled_with.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_support.h"
#include "game/server_text_box_swap.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:4 R\nTypes:Creature Giant\nPT:5/5\n"},
    {"digger", "Name:Test Digger\nManaCost:2 B\nTypes:Creature Human\nPT:1/1\n"
               "A:AB$ Dig | Cost$ 2 | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile\n"},
    {"graver", "Name:Test Graver\nManaCost:2 B\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigExile\n"
               "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card\n"},
    {"twin", "Name:Test Twin\nManaCost:2 B\nTypes:Creature Human\nPT:1/1\n"
             "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigExile\n"
             "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card\n"
             "AlternateMode:DoubleFaced\n\nALTERNATE\n\n"
             "Name:Test Twin Back\nManaCost:no cost\nTypes:Creature Horror\nPT:3/3\n"
             "A:AB$ Clone | Cost$ 2 | Choices$ Creature.ExiledWithSource | ChoiceZone$ Exile\n"},
    {"spell", "Name:Test Beast\nManaCost:3 G\nTypes:Creature Beast\nPT:4/4\n"},
    {"cemetery_prowler",
     "Name:Cemetery Prowler\n"
     "ManaCost:1 G G\n"
     "Types:Creature Wolf\n"
     "PT:3/4\n"
     "K:Vigilance\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile | "
     "TriggerDescription$ When CARDNAME enters or attacks, exile a card from a graveyard.\n"
     "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigExile | Secondary$ True | TriggerDescription$ Whenever "
     "CARDNAME enters or attacks, exile a card from a graveyard.\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
     "SelectPrompt$ Select a card in a graveyard | Mandatory$ True | Hidden$ True | AILogic$ "
     "ExilePreference:MostProminentNonLandNonExiledOwnType\n"
     "S:Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Amount$ AffectedX | Activator$ You | Description$ Spells "
     "you "
     "cast cost {1} less to cast for each card type they share with cards exiled with CARDNAME.\n"
     "SVar:AffectedX:Count$TypesSharedWith ValidExile Card.ExiledWithSource\n"},
    // A creature card the server can't copy: it enters under an opponent's control of its owner's choice.
    {"xantcha",
     "Name:Test Xantcha\nManaCost:1 B R\nTypes:Legendary Creature Phyrexian Minion\nPT:5/5\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBChooseOpp | Layer$ Control | "
     "Description$ CARDNAME enters under the control of an opponent of your choice.\n"
     "SVar:DBChooseOpp:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | ChoiceTitle$ Choose an opponent "
     "to give control to | AILogic$ Curse | SubAbility$ MoveToPlay\n"
     "SVar:MoveToPlay:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Battlefield | Defined$ ReplacedCard | "
     "GainControl$ ChosenPlayer | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearChosenPlayer$ True\n"},
    {"lazav_wearer_of_faces",
     "Name:Lazav, Wearer of Faces\n"
     "ManaCost:U B\n"
     "Types:Legendary Creature Shapeshifter Detective\n"
     "PT:2/3\n"
     "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigExile | TriggerDescription$ Whenever CARDNAME attacks, "
     "exile target card from a graveyard, then investigate.\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card | SubAbility$ "
     "DBInvestigate\n"
     "SVar:DBInvestigate:DB$ Investigate\n"
     "T:Mode$ Sacrificed | ValidPlayer$ You | ValidCard$ Clue.YouCtrl | Execute$ TrigClone | TriggerZones$ "
     "Battlefield | TriggerDescription$ Whenever you sacrifice a Clue, you may have NICKNAME become a copy of a "
     "creature card exiled with it until end of turn.\n"
     "SVar:TrigClone:DB$ Clone | Choices$ Creature.ExiledWithSource | ChoiceZone$ Exile | Optional$ True | Duration$ "
     "UntilEndOfTurn\n"
     "Oracle:Whenever Lazav attacks, exile target card from a graveyard, then investigate.\n"},
};

const QString kLazav = QStringLiteral("Lazav, Wearer of Faces");
const QString kProwler = QStringLiteral("Cemetery Prowler");

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Giant", "Lazav, Wearer of Faces", "Test Digger", "Test Graver",
                             "Test Twin", "Test Beast", "Test Xantcha"}) {
        for (int i = 0; i < 10; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class CloneExileChoiceTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
{
public:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nTypes:Artifact Clue\n"
                                                       "A:AB$ Draw | Cost$ 2 Sac<1/CARDNAME> | NumCards$ 1\n");
        MoveCardTestBase::SetUp();
    }

    void startGame(bool commander = false, bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .commander = commander, .automate = automate});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// The trigger @p index of the card @p face, put on the stack with @p source as its source, as the offers do.
    Server_Card *offer(Server_Card *source, const QString &face, int index)
    {
        GameEventStorage ges;
        return effectsupport::createAbilityOffer(players[0], zone(players[0], ZoneNames::STACK), {face}, QString(),
                                                 AbilityTokenMark{source, -1, index}, ges);
    }

    static Response::ResponseCode target(Server_Player *player, const Server_Card *spell, const Server_Card *card)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(card->getZone()->getName().toStdString());
        cmd.set_target_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// The names of the cards recorded as exiled with @p host, whichever card's ability did it.
    QStringList recordedWith(const Server_Card *host) const
    {
        QStringList names;
        for (const EffectStatic &entry : game->getEffectStatics()) {
            if (entry.exiledWith && serverrules::isEffectSource(entry, host) && !entry.remembered.isEmpty()) {
                names.append(entry.remembered.first().card->getName());
            }
        }
        names.sort();
        return names;
    }

    /// The cards whose abilities made the records of @p host.
    QStringList exiledByCards(const Server_Card *host) const
    {
        QStringList names;
        for (const EffectStatic &entry : game->getEffectStatics()) {
            if (entry.exiledWith && serverrules::isEffectSource(entry, host)) {
                names.append(entry.exiledByCard);
            }
        }
        names.sort();
        return names;
    }

    /// The names of the cards the text @p host shows now reads as exiled with it.
    QStringList readBy(const Server_Card *host) const
    {
        QStringList names;
        for (const Server_Card *card :
             serverrules::exiledWithHost(game, server.library, host).value_or(QSet<const Server_Card *>())) {
            names.append(card->getName());
        }
        names.sort();
        return names;
    }

    std::string costOf(const Server_Card *spell)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdPayCost(cmd, rc, ges), Response::RespOk);
        const auto *response = dynamic_cast<const Response_PayCost *>(rc.getResponseExtension());
        return response ? response->cost() : std::string("no response");
    }

    /// Resolves @p ability, answering each question with its first option.
    void resolveFully(Server_Card *ability)
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
        while (game->getPendingResolve()) {
            GameCommand command;
            auto *answer = command.MutableExtension(Command_PromptResponse::ext);
            answer->set_prompt_id(game->getPendingResolve()->promptId);
            answer->add_option(0);
            ResponseContainer rc(0);
            GameEventStorage answered;
            ASSERT_EQ(players[0]->processGameCommand(command, rc, answered), Response::RespOk);
        }
    }

    Server_Card *offerOnStack() const
    {
        Server_Card *found = nullptr;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            found = card->isOfferedTrigger() ? card : found;
        }
        return found;
    }

    void becomeCopy(Server_Card *card, const QString &name)
    {
        QList<ResolveUndoStep> steps;
        becomeCopy(card, name, steps);
    }

    void becomeCopy(Server_Card *card, const QString &name, QList<ResolveUndoStep> &steps)
    {
        GameEventStorage ges;
        CopyOrigin origin;
        origin.name = name;
        origin.copyOf = name;
        effecthandlers::applyCloneCopy(card, players[0], origin, ges, steps);
        ASSERT_EQ(card->getCopyOf(), name);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

/// Plans @p line (a Clone link) for the permanent @p source with the context a resolve gives it.
struct PlanFixture
{
    RememberedCards remembered;
    QMap<QString, QString> svars;
    QStringList asked;
    QStringList options;          ///< the names the last question offered
    Server_Card *spell = nullptr; ///< the ability on the stack; null: the source stands for it
    QString answer = QStringLiteral("yes");
    Server_Card *triggered = nullptr;
    bool linkFollows = false; ///< another link of the chain comes after the Clone
};

QString planClone(CloneExileChoiceTest &t, const QString &line, Server_Card *source, PlanFixture &f, EffectPlan &plan)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EXPECT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = t.game;
    ctx.caster = t.players[0];
    ctx.library = &t.server.library;
    ctx.sourcePermanent = source;
    // As for a spell on the stack: the exiled-with host is the source itself.
    ctx.spell = f.spell ? f.spell : source;
    ctx.players = {t.players[0], t.players[1], t.players[2]};
    ctx.remembered = &f.remembered;
    ctx.svars = &f.svars;
    ctx.triggeredCard = f.triggered;
    ctx.linkFollows = f.linkFollows;
    ctx.ask = [&f](const PromptSpec &spec, QStringList &keys) {
        f.asked.append(spec.text);
        f.options.clear();
        for (const PromptOption &option : spec.options) {
            f.options.append(option.label);
        }
        f.options.sort();
        keys = {f.answer};
        return true;
    };
    return handler->plan(rules::ScriptAbility::parse(line), ctx, plan);
}

void run(CloneExileChoiceTest &t, EffectPlan &plan, QList<ResolveUndoStep> &steps)
{
    GameEventStorage ges;
    for (const auto &effect : plan.effects) {
        effect->execute(ges, steps);
    }
    (void)t;
}

const char *kLazavClone =
    "DB$ Clone | Choices$ Creature.ExiledWithSource | ChoiceZone$ Exile | Optional$ True | Duration$ UntilEndOfTurn";

TEST_F(CloneExileChoiceTest, SourceBecomesACopyOfACreatureCardItExiled)
{
    startGame();
    Server_Card *lazav = put(players[0], "Lazav, Wearer of Faces");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::EXILE);
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::EXILE);
    ASSERT_NE(lazav, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(giant, nullptr);
    // The graveyard exile in Lazav's attack trigger is recorded with Lazav (CR 607.2a); the giant was exiled by
    // something else.
    effecthandlers::addExiledWithRecord(game, lazav, lazav->getZoneChanges(), kLazav, players[0], bear);

    PlanFixture f;
    f.answer = effectsupport::cardOptionKey(bear);
    EffectPlan plan;
    ASSERT_EQ(planClone(*this, kLazavClone, lazav, f, plan).toStdString(), std::string());
    ASSERT_EQ(f.asked.size(), 1) << "Optional: the only pick is offered";
    EXPECT_TRUE(f.asked.first().contains("exile")) << f.asked.first().toStdString();
    ASSERT_EQ(plan.effects.size(), 1);
    const gamestate::GameStateSnapshot before = gamestate::GameStateSnapshot::capture(game);
    QList<ResolveUndoStep> steps;
    run(*this, plan, steps);
    EXPECT_EQ(lazav->getCopyOf(), QString("Test Bear")) << "a copy of the exiled card, not of the giant";
    ASSERT_EQ(steps.size(), 1);
    EXPECT_TRUE(EffectHandlerRegistry::instance().find("Clone")->checkUndo(game, steps.first()).isEmpty());
    const gamestate::GameStateDelta delta =
        gamestate::GameStateDelta::diff(before, gamestate::GameStateSnapshot::capture(game));
    QString reason;
    ASSERT_TRUE(delta.reconcile(game, &reason)) << reason.toStdString();
    EXPECT_TRUE(lazav->getCopyOf().isEmpty());
}

/// A card exiled with the source that the server can't copy (Xantcha): with a link after the Clone (Olag's counters)
/// the plan goes on with a "copy by hand" notice (CR 608.2c); with nothing after it the Clone is refused as before
/// (Valki, Lazav), whether it is optional or not.
TEST_F(CloneExileChoiceTest, ABlockedExileCopyIsOnlyANoticeWhenALinkFollows)
{
    startGame();
    Server_Card *lazav = put(players[0], "Lazav, Wearer of Faces");
    Server_Card *xantcha = put(players[1], "Test Xantcha", ZoneNames::EXILE);
    ASSERT_NE(lazav, nullptr);
    ASSERT_NE(xantcha, nullptr);
    effecthandlers::addExiledWithRecord(game, lazav, lazav->getZoneChanges(), kLazav, players[0], xantcha);
    const QString mandatory = QStringLiteral("DB$ Clone | Choices$ Creature.ExiledWithSource | ChoiceZone$ Exile");

    for (const QString &line : {QString::fromLatin1(kLazavClone), mandatory}) {
        PlanFixture alone;
        EffectPlan refused;
        EXPECT_FALSE(planClone(*this, line, lazav, alone, refused).isEmpty())
            << "no link follows: the copy is refused, not left as a notice: " << line.toStdString();
        EXPECT_TRUE(refused.effects.isEmpty());
    }

    PlanFixture chained;
    chained.linkFollows = true;
    EffectPlan plan;
    EXPECT_EQ(planClone(*this, mandatory, lazav, chained, plan).toStdString(), std::string())
        << "a link follows: the chain goes on";
    EXPECT_EQ(plan.effects.size(), 1) << "the copy-by-hand notice";
}

/// The real route: Lazav's own graveyard exile (a ChangeZone planned the way its attack trigger plans it) records the
/// card with Lazav (zone_handler.cpp planRecordingExile), then the Clone picks it. Nothing is seeded by hand.
TEST_F(CloneExileChoiceTest, ACardLazavExiledItselfIsTheOneItCanCopyAndUndoRestores)
{
    startGame();
    Server_Card *lazav = put(players[0], "Lazav, Wearer of Faces");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::EXILE); // exiled by something else
    ASSERT_NE(lazav, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(giant, nullptr);

    // The attack trigger's exile link, with Lazav as the source on the stack and the bear as its target.
    const EffectHandler *changeZone = EffectHandlerRegistry::instance().find("ChangeZone");
    ASSERT_NE(changeZone, nullptr);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.sourcePermanent = lazav;
    ctx.spell = lazav;
    ctx.players = {players[0], players[1], players[2]};
    ctx.targeted = true;
    ctx.targetsKnown = true;
    ctx.targetCard = bear;
    ctx.targetZone = ZoneNames::GRAVE;
    ctx.targetController = players[1];
    ctx.targets = {EffectTarget{players[1], bear, players[1], ZoneNames::GRAVE}};
    ctx.chainTargets = ctx.targets;
    EffectPlan exilePlan;
    ASSERT_EQ(changeZone
                  ->plan(rules::ScriptAbility::parse(
                             "DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card"),
                         ctx, exilePlan)
                  .toStdString(),
              std::string());
    QList<ResolveUndoStep> exileSteps;
    run(*this, exilePlan, exileSteps);
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));

    PlanFixture f;
    f.answer = effectsupport::cardOptionKey(bear);
    EffectPlan plan;
    const QString line = QString::fromLatin1(kLazavClone) + QStringLiteral(" | AddColors$ Red");
    ASSERT_EQ(planClone(*this, line, lazav, f, plan).toStdString(), std::string());
    ASSERT_EQ(f.asked.size(), 1) << "the one card Lazav exiled is offered; the giant is not";
    ASSERT_EQ(plan.effects.size(), 1);
    const gamestate::GameStateSnapshot before = gamestate::GameStateSnapshot::capture(game);
    QList<ResolveUndoStep> steps;
    run(*this, plan, steps);
    EXPECT_EQ(lazav->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(lazav->getCopyMods().addColors, QStringList{"Red"});
    ASSERT_EQ(steps.size(), 1);
    EXPECT_TRUE(EffectHandlerRegistry::instance().find("Clone")->checkUndo(game, steps.first()).isEmpty());
    const gamestate::GameStateDelta delta =
        gamestate::GameStateDelta::diff(before, gamestate::GameStateSnapshot::capture(game));
    QString reason;
    ASSERT_TRUE(delta.reconcile(game, &reason)) << reason.toStdString();
    EXPECT_TRUE(lazav->getCopyOf().isEmpty());
    EXPECT_TRUE(lazav->getCopyMods().addColors.isEmpty());
}

/// CR 607.2a: the exile belongs to Lazav's attack trigger, also when he is a copy of another card by the time it
/// resolves. Once the copy ends, both cards he exiled are offered; one undo of the exile takes its record back.
TEST_F(CloneExileChoiceTest, ACardExiledWhileTheSourceIsATemporaryCopyIsRecordedToo)
{
    startGame();
    Server_Card *lazav = put(players[0], "Lazav, Wearer of Faces");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::EXILE);
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::GRAVE);
    effecthandlers::addExiledWithRecord(game, lazav, lazav->getZoneChanges(), kLazav, players[0], bear);

    Server_Card *attack = offer(lazav, "Lazav, Wearer of Faces", 0);
    ASSERT_NE(attack, nullptr);
    ASSERT_EQ(target(players[0], attack, giant), Response::RespOk);
    // In response he becomes a copy of the bear until end of turn.
    PlanFixture first;
    first.answer = effectsupport::cardOptionKey(bear);
    EffectPlan copyPlan;
    ASSERT_EQ(planClone(*this, kLazavClone, lazav, first, copyPlan).toStdString(), std::string());
    QList<ResolveUndoStep> steps;
    run(*this, copyPlan, steps);
    ASSERT_EQ(lazav->getCopyOf(), QString("Test Bear"));

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], attack, ges), Response::RespOk);
    ASSERT_EQ(giant->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_EQ(recordedWith(lazav), (QStringList{"Test Bear", "Test Giant"}));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(recordedWith(lazav), QStringList{"Test Bear"});
    Server_Card *again = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        again = card->isOfferedTrigger() ? card : again;
    }
    ASSERT_NE(again, nullptr) << "undo puts the trigger back";
    GameEventStorage redone;
    ASSERT_EQ(resolve(players[0], again, redone), Response::RespOk);

    game->turn().nextTurn();
    ASSERT_TRUE(lazav->getCopyOf().isEmpty()) << "the copy has ended";
    PlanFixture later;
    later.answer = effectsupport::cardOptionKey(giant);
    EffectPlan plan;
    ASSERT_EQ(planClone(*this, kLazavClone, lazav, later, plan).toStdString(), std::string());
    EXPECT_EQ(later.options, (QStringList{"Test Bear", "Test Giant"}));
}

/// The other way round: an ability the source had as a copy of another card is not linked to its own reader, also when
/// it resolves after the copy ended.
TEST_F(CloneExileChoiceTest, ACardExiledByAnAbilityOfTheCopiedCardIsNotRecorded)
{
    startGame();
    Server_Card *lazav = put(players[0], "Lazav, Wearer of Faces");
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::GRAVE);
    Server_Card *attack = offer(lazav, "Test Graver", 0); // a copy's trigger is offered under the copied name
    ASSERT_NE(attack, nullptr);
    ASSERT_EQ(target(players[0], attack, giant), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], attack, ges), Response::RespOk);
    ASSERT_EQ(giant->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_EQ(recordedWith(lazav), QStringList());
}

/// A second Clue: Lazav's reader resolves while he is a copy of a card that exiles in a way the server doesn't record.
/// That card's exiles are not his, so they are no reason to refuse.
TEST_F(CloneExileChoiceTest, TheReaderIsJudgedByItsOwnFaceWhileTheSourceIsACopy)
{
    startGame();
    Server_Card *lazav = put(players[0], "Lazav, Wearer of Faces");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::EXILE);
    effecthandlers::addExiledWithRecord(game, lazav, lazav->getZoneChanges(), kLazav, players[0], bear);
    PlanFixture f;
    f.spell = offer(lazav, "Lazav, Wearer of Faces", 1);
    f.answer = effectsupport::cardOptionKey(bear);
    becomeCopy(lazav, "Test Digger");
    EffectPlan plan;
    EXPECT_EQ(planClone(*this, kLazavClone, lazav, f, plan).toStdString(), std::string());
    EXPECT_EQ(f.options, QStringList{"Test Bear"});
}

/// A double-faced card whose back face reads what its front face exiled, turned into a copy before the exile resolves.
TEST_F(CloneExileChoiceTest, ADoubleFacedCardKeepsItsLinkWhileItIsACopy)
{
    startGame();
    Server_Card *twin = put(players[0], "Test Twin");
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::GRAVE);
    Server_Card *attack = offer(twin, "Test Twin", 0);
    ASSERT_NE(attack, nullptr);
    ASSERT_EQ(target(players[0], attack, giant), Response::RespOk);
    becomeCopy(twin, "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], attack, ges), Response::RespOk);
    EXPECT_EQ(recordedWith(twin), QStringList{"Test Giant"});
}

/// Issue 4804, example 1: what Lazav's own trigger exiled is not exiled with Cemetery Prowler once he is a copy of it.
TEST_F(CloneExileChoiceTest, ACopysCostReductionDoesNotCountWhatTheCardItselfExiled)
{
    startGame();
    Server_Card *lazav = put(players[0], kLazav);
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::GRAVE);
    Server_Card *beast = put(players[0], "Test Beast", ZoneNames::STACK);
    const std::string full = costOf(beast);
    Server_Card *attack = offer(lazav, kLazav, 0);
    ASSERT_EQ(target(players[0], attack, giant), Response::RespOk);
    ASSERT_NO_FATAL_FAILURE(resolveFully(attack));
    ASSERT_EQ(giant->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_EQ(exiledByCards(lazav), QStringList{kLazav});

    becomeCopy(lazav, kProwler);
    EXPECT_EQ(readBy(lazav), QStringList());
    EXPECT_EQ(costOf(beast), full) << "both are creature cards, but Prowler's ability exiled nothing";

    // Undo takes the record back with the exile; doing it again, now as a copy, still names Lazav.
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(exiledByCards(lazav), QStringList());
    Server_Card *again = offerOnStack();
    ASSERT_NE(again, nullptr);
    ASSERT_NO_FATAL_FAILURE(resolveFully(again));
    EXPECT_EQ(exiledByCards(lazav), QStringList{kLazav});
    EXPECT_EQ(costOf(beast), full);
}

/// Issue 4804, example 2: what Lazav exiled as a copy of Cemetery Prowler is counted by the copy, and is not his once
/// the copy ends.
TEST_F(CloneExileChoiceTest, ACardExiledAsACopyIsReadByTheCopyAndNotByTheCardItself)
{
    startGame();
    Server_Card *lazav = put(players[0], kLazav);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::GRAVE);
    Server_Card *beast = put(players[0], "Test Beast", ZoneNames::STACK);
    const std::string full = costOf(beast);
    const gamestate::GameStateSnapshot copyBefore = gamestate::GameStateSnapshot::capture(game);
    QList<ResolveUndoStep> copySteps;
    becomeCopy(lazav, kProwler, copySteps);
    ASSERT_EQ(copySteps.size(), 1);
    const gamestate::GameStateDelta copyDelta =
        gamestate::GameStateDelta::diff(copyBefore, gamestate::GameStateSnapshot::capture(game));
    ASSERT_NO_FATAL_FAILURE(resolveFully(offer(lazav, kProwler, 1)));
    ASSERT_EQ(giant->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_EQ(exiledByCards(lazav), QStringList{kProwler});
    EXPECT_EQ(readBy(lazav), QStringList{"Test Giant"});
    EXPECT_NE(costOf(beast), full) << "a copy has both linked abilities";

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(exiledByCards(lazav), QStringList());
    EXPECT_EQ(costOf(beast), full);
    Server_Card *again = offerOnStack();
    ASSERT_NE(again, nullptr);
    ASSERT_NO_FATAL_FAILURE(resolveFully(again));
    EXPECT_EQ(exiledByCards(lazav), QStringList{kProwler});

    EXPECT_TRUE(EffectHandlerRegistry::instance().find("Clone")->checkUndo(game, copySteps.first()).isEmpty());
    QString undoReason;
    ASSERT_TRUE(copyDelta.reconcile(game, &undoReason)) << undoReason.toStdString();
    ASSERT_TRUE(lazav->getCopyOf().isEmpty());
    PlanFixture f;
    f.spell = offer(lazav, kLazav, 1);
    EffectPlan plan;
    EXPECT_EQ(planClone(*this, kLazavClone, lazav, f, plan).toStdString(), std::string());
    EXPECT_TRUE(f.asked.isEmpty()) << "Prowler's trigger exiled it, not one of Lazav's abilities";
    EXPECT_TRUE(plan.effects.isEmpty());
    EXPECT_EQ(recordedWith(lazav), QStringList{"Test Giant"}) << "the record itself is still there";
}

/// Exchange of Words: the permanent that has Prowler's text box exiles with Prowler's trigger, and Prowler's cost
/// static on that same permanent counts it. The permanent keeps its own name throughout.
TEST_F(CloneExileChoiceTest, APermanentWithASwappedTextBoxReadsWhatThatTextExiled)
{
    startGame();
    Server_Card *lazav = put(players[0], kLazav);
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::GRAVE);
    Server_Card *beast = put(players[0], "Test Beast", ZoneNames::STACK);
    const std::string full = costOf(beast);
    const auto prowler = server.library.find(kProwler);
    const auto bearScript = server.library.find("Test Bear");
    ASSERT_TRUE(prowler && bearScript);
    TextBoxSwap swap;
    swap.id = 1;
    swap.serialA = bear->getSerial();
    swap.zoneChangesA = bear->getZoneChanges();
    swap.serialB = lazav->getSerial();
    swap.zoneChangesB = lazav->getZoneChanges();
    swap.facesForA = &prowler.script->faces.first();
    swap.facesForB = &bearScript.script->faces.first();
    game->textBoxSwaps().append(swap);

    ASSERT_NO_FATAL_FAILURE(resolveFully(offer(bear, kProwler, 1)));
    ASSERT_EQ(giant->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_EQ(exiledByCards(bear), QStringList{kProwler});
    EXPECT_EQ(readBy(bear), QStringList{"Test Giant"});
    EXPECT_NE(costOf(beast), full) << "the trigger and the static are the same card's linked abilities";

    game->textBoxSwaps().clear();
    EXPECT_EQ(readBy(bear), QStringList()) << "its own text exiled nothing";
    EXPECT_EQ(costOf(beast), full);
}

/// Both faces of a double-faced card are one card, also around a copy.
TEST_F(CloneExileChoiceTest, TheBackFaceReadsWhatTheFrontFaceExiled)
{
    startGame();
    Server_Card *twin = put(players[0], "Test Twin");
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::GRAVE);
    Server_Card *attack = offer(twin, "Test Twin", 0);
    ASSERT_EQ(target(players[0], attack, giant), Response::RespOk);
    ASSERT_NO_FATAL_FAILURE(resolveFully(attack));
    twin->setActiveFace("Test Twin Back");
    EXPECT_EQ(readBy(twin), QStringList{"Test Giant"});
    becomeCopy(twin, "Test Bear");
    EXPECT_EQ(readBy(twin), QStringList());
    EXPECT_EQ(exiledByCards(twin), QStringList{"Test Twin"});
}

/// The rules for the other kinds of text: a grant is its grantor's, a token's is its script's, and two merged cards
/// that both read what they exiled can't be told apart. A record without a card reads as before.
TEST_F(CloneExileChoiceTest, GrantedTokenMergedAndUnnamedRecords)
{
    startGame();
    Server_Card *lazav = put(players[0], kLazav);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::EXILE);
    const auto cardOf = [&](const Server_Card *spell, const Server_Card *host) {
        return serverrules::linkedCardOfAbility(server.library, spell, host).value_or("unclear").toStdString();
    };
    EXPECT_EQ(cardOf(offer(lazav, "Test Graver", rules::kGrantedTriggerOffer), lazav), "Test Graver");
    EXPECT_EQ(cardOf(offer(lazav, kLazav, 0), lazav), kLazav.toStdString());

    GameEventStorage ges;
    Server_Card *clue =
        players[0]->createTokenCard(zone(players[0], ZoneNames::TABLE),
                                    {"Clue", QString(), "c_a_clue_draw", "Artifact Clue"}, 0, 0, QString(), true, ges);
    ASSERT_NE(clue, nullptr);
    EXPECT_EQ(cardOf(nullptr, clue), "Clue Token");

    effecthandlers::addExiledWithRecord(game, lazav, lazav->getZoneChanges(), QString(), players[0], bear);
    EXPECT_EQ(readBy(lazav), QStringList{"Test Bear"});

    Server_CardZone *hand = zone(players[0], ZoneNames::DECK);
    Server_Card *twin = nullptr;
    for (Server_Card *card : hand->getCards()) {
        twin = card->getName() == QLatin1String("Test Twin") ? card : twin;
    }
    ASSERT_NE(twin, nullptr);
    hand->removeCard(twin);
    lazav->appendMergedCard(twin);
    EXPECT_EQ(cardOf(nullptr, lazav), "unclear");
    EXPECT_FALSE(serverrules::exiledWithHost(game, server.library, lazav).has_value());
    EXPECT_EQ(cardOf(offer(lazav, "Test Twin", 0), lazav), "Test Twin") << "a trigger names its own component";
}

TEST_F(CloneExileChoiceTest, NothingExiledWithTheSourceChangesNothing)
{
    startGame();
    Server_Card *lazav = put(players[0], "Lazav, Wearer of Faces");
    put(players[1], "Test Giant", ZoneNames::EXILE);
    PlanFixture f;
    EffectPlan plan;
    EXPECT_EQ(planClone(*this, kLazavClone, lazav, f, plan).toStdString(), std::string());
    EXPECT_TRUE(f.asked.isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
}

TEST_F(CloneExileChoiceTest, LazavCloneLinkIsSupportedByTheRules)
{
    const rules::ScriptAbility link = rules::ScriptAbility::parse(QString::fromLatin1(kLazavClone));
    rules::CopySpec spec;
    ASSERT_TRUE(rules::CopySpec::parse(link, {}, spec));
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.choiceZone, QString("Exile"));
    // Olag's colour exception reads two colour names.
    rules::CopySpec olag;
    ASSERT_TRUE(rules::CopySpec::parse(rules::ScriptAbility::parse(QStringLiteral(
                                           "DB$ Clone | Choices$ Creature.ExiledWithSource | ChoiceZone$ Exile | "
                                           "AddColors$ Blue,Black")),
                                       {}, olag));
    EXPECT_EQ(olag.addColors, (QStringList{"Blue", "Black"}));
}

} // namespace
