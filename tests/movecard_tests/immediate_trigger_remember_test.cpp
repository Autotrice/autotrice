/** @file immediate_trigger_remember_test.cpp
 *  @brief ImmediateTrigger `RememberObjects$ Remembered|RememberedCard`: the reflexive trigger carries the remembered
 *         cards' mana value for `TriggerRemembered$CardManaCost`, including undo. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"recycler", "Name:Test Recycler\n"
                 "ManaCost:U\n"
                 "Types:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Instant.YouOwn | "
                 "RememberChanged$ True | SubAbility$ DBImm\n"
                 "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                 "RememberObjects$ Remembered | Execute$ TrigDmg | SubAbility$ DBCleanup\n"
                 "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                 "SVar:X:TriggerRemembered$CardManaCost\n"},
    {"powerer", "Name:Test Powerer\n"
                "ManaCost:U\n"
                "Types:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Creature.YouOwn | "
                "RememberChanged$ True | SubAbility$ DBImm\n"
                "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                "RememberObjects$ Remembered | Execute$ TrigDmg | SubAbility$ DBCleanup\n"
                "SVar:TrigDmg:DB$ GainLife | LifeAmount$ X\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                "SVar:X:TriggerRemembered$CardPower\n"},
    {"returner", "Name:Test Returner\n"
                 "ManaCost:U\n"
                 "Types:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Instant.YouOwn | "
                 "RememberChanged$ True | SubAbility$ DBImm\n"
                 "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                 "RememberObjects$ Remembered | Execute$ TrigBack | SubAbility$ DBCleanup\n"
                 "SVar:TrigBack:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"target_returner", "Name:Test Target Returner\n"
                        "ManaCost:U\n"
                        "Types:Sorcery\n"
                        "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Instant.YouOwn | "
                        "SubAbility$ DBImm\n"
                        "SVar:DBImm:DB$ ImmediateTrigger | RememberObjects$ Targeted | Execute$ TrigBack\n"
                        "SVar:TrigBack:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand\n"},
    {"lki_biter", "Name:Test Lki Biter\n"
                  "ManaCost:U\n"
                  "Types:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Instant.YouOwn | "
                  "RememberChanged$ True | SubAbility$ DBImm\n"
                  "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ RememberedLKI | ConditionPresent$ Card | "
                  "RememberObjects$ RememberedLKI | Execute$ TrigGain | SubAbility$ DBCleanup\n"
                  "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                  "SVar:X:TriggerRemembered$CardManaCost\n"},
    {"cheap_bolt", "Name:Test Cheap Bolt\n"
                   "ManaCost:1 R\n"
                   "Types:Instant\n"
                   "A:SP$ GainLife | LifeAmount$ 3\n"},
    {"bear", "Name:Test Bear\n"
             "ManaCost:1 G\n"
             "Types:Creature Bear\n"
             "PT:2/2\n"},
    // DR2j: the player forms. The reflexive chain reads the carried player as `Defined$ Remembered`.
    {"player_returner", "Name:Test Player Returner\n"
                        "ManaCost:U\n"
                        "Types:Sorcery\n"
                        "A:SP$ GainLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DBImm\n"
                        "SVar:DBImm:DB$ ImmediateTrigger | RememberObjects$ TargetedPlayer | Execute$ TrigDraw\n"
                        "SVar:TrigDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\n"},
    // CR 608.2c: TargetedPlayer is the player the spell chose; a creature target is not one, so the link refuses.
    {"card_player_reader", "Name:Test Card Player Reader\n"
                           "ManaCost:U\n"
                           "Types:Sorcery\n"
                           "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | SubAbility$ DBImm\n"
                           "SVar:DBImm:DB$ ImmediateTrigger | RememberObjects$ TargetedPlayer | Execute$ TrigDraw\n"
                           "SVar:TrigDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\n"},
    // CR 608.2c: the middle link has no target of its own, so the player is read from the parent link's target.
    {"parent_player_reader", "Name:Test Parent Player Reader\n"
                             "ManaCost:U\n"
                             "Types:Sorcery\n"
                             "A:SP$ GainLife | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DBMid\n"
                             "SVar:DBMid:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ DBImm\n"
                             "SVar:DBImm:DB$ ImmediateTrigger | RememberObjects$ TargetedPlayer | Execute$ TrigDraw\n"
                             "SVar:TrigDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\n"},
    {"chosen_player", "Name:Test Chosen Player\n"
                      "ManaCost:U\n"
                      "Types:Sorcery\n"
                      "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player | SubAbility$ DBImm\n"
                      "SVar:DBImm:DB$ ImmediateTrigger | RememberObjects$ ChosenPlayer | Execute$ TrigDraw\n"
                      "SVar:TrigDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\n"},
    {"chosen_carder", "Name:Test Chosen Carder\n"
                      "ManaCost:U\n"
                      "Types:Sorcery\n"
                      "A:SP$ ChooseCard | Defined$ You | Choices$ Creature | Amount$ 1 | AtRandom$ True | "
                      "SubAbility$ DBImm\n"
                      "SVar:DBImm:DB$ ImmediateTrigger | RememberObjects$ ChosenCard | Execute$ TrigGain\n"
                      "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                      "SVar:X:TriggerRemembered$CardPower\n"},
    // The reflexive trigger's own cost records the card it sacrifices / discards.
    {"sac_imm", "Name:Test Sac Imm\n"
                "ManaCost:2\n"
                "Types:Artifact\n"
                "A:AB$ ImmediateTrigger | Cost$ Sac<1/Creature.Other> | RememberObjects$ Sacrificed | "
                "Execute$ TrigGain\n"
                "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                "SVar:X:TriggerRemembered$CardPower\n"},
    {"discard_imm", "Name:Test Discard Imm\n"
                    "ManaCost:1\n"
                    "Types:Artifact\n"
                    "A:AB$ ImmediateTrigger | Cost$ Discard<1/Card> | RememberObjects$ Discarded | "
                    "Execute$ TrigGain\n"
                    "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                    "SVar:X:TriggerRemembered$CardManaCost\n"},
    // The Execute$ chain names its mana-value SVar only through a selector (`cmcLEX`), not a whole word.
    {"selector_discard", "Name:Test Selector Discard\n"
                         "ManaCost:1\n"
                         "Types:Artifact\n"
                         "A:AB$ ImmediateTrigger | Cost$ Discard<1/Card> | RememberObjects$ Discarded | "
                         "Execute$ TrigDestroy\n"
                         "SVar:TrigDestroy:DB$ DestroyAll | ValidCards$ Permanent.nonLand+cmcLEX+OppCtrl\n"
                         "SVar:X:TriggerRemembered$CardManaCost\n"},
    // TriggerAmount$: the number the setting-up chain remembered travels to the reflexive trigger, whose Execute$
    // chain reads it as `TriggerCount$Amount`.
    {"amount_mover", "Name:Test Amount Mover\n"
                     "ManaCost:2\n"
                     "Types:Artifact Creature Construct\n"
                     "PT:1/1\n"
                     "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | ValidTgts$ Creature.Other | CounterType$ P1P1 | "
                     "CounterNum$ 2 | RememberAmount$ True | SubAbility$ DBImm\n"
                     "SVar:DBImm:DB$ ImmediateTrigger | TriggerAmount$ Count$RememberedNumber | Execute$ TrigDmg\n"
                     "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
                     "SVar:X:TriggerCount$Amount\n"},
    {"half_mover", "Name:Test Half Mover\n"
                   "ManaCost:2\n"
                   "Types:Artifact Creature Construct\n"
                   "PT:1/1\n"
                   "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | ValidTgts$ Creature.Other | CounterType$ P1P1 | "
                   "CounterNum$ 3 | RememberAmount$ True | SubAbility$ DBImm\n"
                   "SVar:DBImm:DB$ ImmediateTrigger | TriggerAmount$ Remembered$Amount/DivideEvenlyDown.2 | "
                   "Execute$ TrigDmg\n"
                   "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
                   "SVar:X:TriggerCount$Amount\n"},
    {"amount_gapper", "Name:Test Amount Gapper\n"
                      "ManaCost:U\n"
                      "Types:Sorcery\n"
                      "A:SP$ ImmediateTrigger | TriggerAmount$ Count$RememberedNumber | Execute$ TrigDmg\n"
                      "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
                      "SVar:X:TriggerCount$Amount\n"},
    // The Execute$ chain does not read the carried objects; an unrelated SVar on the face mentions Remembered.
    {"unrelated_remembered", "Name:Test Unrelated Remembered\n"
                             "ManaCost:U\n"
                             "Types:Sorcery\n"
                             "A:SP$ ImmediateTrigger | Execute$ TrigLife | RememberObjects$ Targeted\n"
                             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"
                             "SVar:Unrelated:DB$ GainLife | LifeAmount$ X\n"
                             "SVar:X:Remembered$CardPower\n"},
    // The Execute$ chain reads the carried objects through plain Remembered.
    {"carried_remembered",
     "Name:Test Carried Remembered\n"
     "ManaCost:U\n"
     "Types:Sorcery\n"
     "A:SP$ ImmediateTrigger | Execute$ TrigReturn | RememberObjects$ Targeted\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Hand\n"},
    // The Execute$ chain reaches a DelayedTrigger whose Execute$ chain reads DelayTriggerRememberedLKI.
    {"delay_remembered", "Name:Test Delay Remembered\n"
                         "ManaCost:U\n"
                         "Types:Sorcery\n"
                         "A:SP$ ImmediateTrigger | Execute$ TrigDelay | RememberObjects$ Targeted\n"
                         "SVar:TrigDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn\n"
                         "SVar:TrigReturn:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Graveyard | "
                         "Destination$ Hand\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Recycler",           "Test Returner",           "Test Powerer",
                             "Test Cheap Bolt",         "Test Target Returner",    "Test Lki Biter",
                             "Test Player Returner",    "Test Card Player Reader", "Test Parent Player Reader",
                             "Test Chosen Player",      "Test Chosen Carder",      "Test Sac Imm",
                             "Test Discard Imm",        "Test Selector Discard",   "Test Amount Mover",
                             "Test Half Mover",         "Test Amount Gapper",      "Test Unrelated Remembered",
                             "Test Carried Remembered", "Test Delay Remembered"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ImmediateTriggerRememberTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_Card *moveFromDeck(Server_Player *player, const QString &name, const QString &destZoneName)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(destZoneName);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, dest->getCards().size(), 0), Response::RespOk);
                return dest->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Card *castFromHand(Server_Player *player, Server_Card *card)
    {
        const QString name = card->getName();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        for (Server_Card *c : stack->getCards()) {
            if (c->getName() == name && !c->isOfferedTrigger()) {
                return c;
            }
        }
        return nullptr;
    }

    static int drawArrow(Server_Player *caster,
                         const Server_Card *from,
                         Server_Player *targetPlayer,
                         const QString &targetZone,
                         const Server_Card *targetCard)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        cmd.set_target_zone(targetZone.toStdString());
        cmd.set_target_card_id(targetCard->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return caster->getArrows().last()->getId();
    }

    static void clearArrows(Server_Player *caster)
    {
        QList<int> ids;
        for (Server_Arrow *a : caster->getArrows()) {
            ids.append(a->getId());
        }
        for (int id : ids) {
            Command_DeleteArrow cmd;
            cmd.set_arrow_id(id);
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(caster->cmdDeleteArrow(cmd, rc, ges), Response::RespOk);
        }
    }

    static Response::ResponseCode resolveCard(Server_Player *caster, const Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return caster->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answerPrompt(Server_Player *responder, int promptId, unsigned optionIndex, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(optionIndex);
        ResponseContainer rc(0);
        return responder->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *caster)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdUndoResolve(cmd, rc, ges);
    }

    static int lifeOf(const Server_Player *p)
    {
        return p->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int handSize(const Server_Player *p)
    {
        return p->getZones().value(ZoneNames::HAND)->getCards().size();
    }

    /// Draws an arrow from @p from to a player (no target zone: the target is the player itself).
    static int drawPlayerArrow(Server_Player *caster, const Server_Card *from, Server_Player *targetPlayer)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return caster->getArrows().last()->getId();
    }

    static Response::ResponseCode payCost(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdPayCost(cmd, rc, ges);
    }

    /// Activates ability 0 of @p source with pay_cost and returns the ability token on the stack (or null).
    static Server_Card *activate(Server_Player *player, const Server_Card *source, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        for (Server_Card *c : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (c->isOfferedAbility()) {
                return c;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode answerAltPay(Server_Game *game, Server_Player *player, int cardId)
    {
        if (!game->getPendingResolve()) {
            return Response::RespContextError;
        }
        GameEventStorage ges;
        return player->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(cardId)}, ges);
    }
};

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesRememberedManaValueAndUndoWithdraws)
{
    Server_Player *p0 = players[0];
    Server_Card *recycler = moveFromDeck(p0, QStringLiteral("Test Recycler"), ZoneNames::HAND);
    Server_Card *bolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    ASSERT_NE(recycler, nullptr);
    ASSERT_NE(bolt, nullptr);

    Server_Card *spell = castFromHand(p0, recycler);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::GRAVE, bolt);

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    EXPECT_EQ(p0->getZones().value(ZoneNames::EXILE)->getCards().size(), 1);

    Server_CardZone *stack = p0->getZones().value(ZoneNames::STACK);
    Server_Card *reflex = nullptr;
    for (Server_Card *c : stack->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            reflex = c;
        }
    }
    ASSERT_NE(reflex, nullptr);
    EXPECT_EQ(reflex->getOfferedTriggerSvar(), QLatin1String("TrigDmg"));
    EXPECT_EQ(reflex->getOfferedEventCmc(), 2);

    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_EQ(p0->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
    for (Server_Card *c : stack->getCards()) {
        EXPECT_NE(c->getOfferedTrigger(), rules::kImmediateTriggerOffer);
    }
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesTheRememberedCardToItsOwnChain)
{
    Server_Player *p0 = players[0];
    Server_Card *returner = moveFromDeck(p0, QStringLiteral("Test Returner"), ZoneNames::HAND);
    Server_Card *bolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    ASSERT_NE(returner, nullptr);
    ASSERT_NE(bolt, nullptr);
    Server_Card *spell = castFromHand(p0, returner);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::GRAVE, bolt);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);

    Server_CardZone *stack = p0->getZones().value(ZoneNames::STACK);
    Server_Card *reflex = nullptr;
    for (Server_Card *c : stack->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            reflex = c;
        }
    }
    ASSERT_NE(reflex, nullptr);
    EXPECT_TRUE(reflex->isRememberedKnown());
    ASSERT_EQ(reflex->getRememberedCards().size(), 1);
    EXPECT_EQ(reflex->getRememberedCards().first(), bolt);

    GameEventStorage ges2;
    const auto code = resolveCard(p0, reflex, ges2);
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_EQ(p0->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(p0->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerReadsTheCarriedCardsPower)
{
    Server_Player *p0 = players[0];
    Server_Card *powerer = moveFromDeck(p0, QStringLiteral("Test Powerer"), ZoneNames::HAND);
    Server_Card *bear = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(powerer, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = castFromHand(p0, powerer);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::GRAVE, bear);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);

    Server_Card *reflex = nullptr;
    for (Server_Card *c : p0->getZones().value(ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            reflex = c;
        }
    }
    ASSERT_NE(reflex, nullptr);
    const int before = p0->getLifeTotal();
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(p0->getLifeTotal(), before + 2); // the exiled bear's power, read by the reflexive trigger
}

namespace
{
Server_Card *reflexiveOnStack(Server_Player *p)
{
    for (Server_Card *c : p->getZones().value(ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            return c;
        }
    }
    return nullptr;
}
} // namespace

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesTheParentTargetAndRereadsItAtResolve)
{
    Server_Player *p0 = players[0];
    Server_Card *returner = moveFromDeck(p0, QStringLiteral("Test Target Returner"), ZoneNames::HAND);
    Server_Card *bolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    ASSERT_NE(returner, nullptr);
    ASSERT_NE(bolt, nullptr);
    Server_Card *spell = castFromHand(p0, returner);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::GRAVE, bolt);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);

    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_TRUE(reflex->isRememberedKnown());
    ASSERT_EQ(reflex->getRememberedCards().size(), 1);
    EXPECT_EQ(reflex->getRememberedCards().first(), bolt);

    // Undo withdraws the reflexive trigger with the rest of the resolve.
    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_EQ(reflexiveOnStack(p0), nullptr);
    EXPECT_EQ(p0->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerResolvesTheCarriedTarget)
{
    Server_Player *p0 = players[0];
    Server_Card *returner = moveFromDeck(p0, QStringLiteral("Test Target Returner"), ZoneNames::HAND);
    Server_Card *bolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    Server_Card *spell = castFromHand(p0, returner);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::GRAVE, bolt);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(p0->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(p0->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesRememberedLkiManaValue)
{
    Server_Player *p0 = players[0];
    Server_Card *biter = moveFromDeck(p0, QStringLiteral("Test Lki Biter"), ZoneNames::HAND);
    Server_Card *bolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    Server_Card *spell = castFromHand(p0, biter);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::GRAVE, bolt);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_EQ(reflex->getOfferedEventCmc(), 2);
    const int before = p0->getLifeTotal();
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(p0->getLifeTotal(), before + 2);
}

TEST_F(ImmediateTriggerRememberTest, SupportCheckAcceptsTheOtherCarriedForms)
{
    const auto reasons = [](const char *line, const QMap<QString, QString> &svars) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, &svars);
    };
    const QString key = QStringLiteral("param:ImmediateTrigger.RememberObjects");
    const QMap<QString, QString> reads{{"Go", "DB$ ChangeZone | Defined$ Remembered | Destination$ Hand"}};
    for (const char *rem : {"Targeted", "ParentTarget", "TriggeredAttackerLKICopy", "TriggeredAttacker"}) {
        const QByteArray line = QByteArray("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ ") + rem;
        EXPECT_FALSE(reasons(line.constData(), reads).contains(key)) << rem;
    }
    // DR2j: the card-carrying forms the server holds too (the chosen card, the paid cards).
    for (const char *rem : {"ChosenCard", "Sacrificed", "Discarded"}) {
        const QByteArray line = QByteArray("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ ") + rem;
        EXPECT_FALSE(reasons(line.constData(), reads).contains(key)) << rem;
    }
    // A carried object that the server does not hold (the trigger's card) stays manual when the chain reads it.
    for (const char *rem : {"TriggeredCard"}) {
        const QByteArray line = QByteArray("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ ") + rem;
        EXPECT_TRUE(reasons(line.constData(), reads).contains(key)) << rem;
    }
    // A player read needs a player-carrying form, a card read a card-carrying one.
    const QMap<QString, QString> draws{{"Go", "DB$ Draw | Defined$ Remembered | NumCards$ 1"}};
    for (const char *rem : {"TargetedPlayer", "ChosenPlayer", "TriggeredPlayer"}) {
        const QByteArray line = QByteArray("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ ") + rem;
        EXPECT_FALSE(reasons(line.constData(), draws).contains(key)) << rem;
        EXPECT_TRUE(reasons(line.constData(), reads).contains(key)) << rem << " carries no card";
    }
    EXPECT_TRUE(
        reasons("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ TriggeredAttacker", draws).contains(key));
    // Facts of the carried cards are read for the targeted forms as well, but only the listed ones.
    QMap<QString, QString> mana{{"Go", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ X"},
                                {"X", "TriggerRemembered$CardManaCost"}};
    EXPECT_FALSE(reasons("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ Targeted", mana).contains(key));
    mana["X"] = "TriggerRemembered$CardCounters.P1P1";
    EXPECT_TRUE(reasons("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ Targeted", mana).contains(key));
}

TEST_F(ImmediateTriggerRememberTest, SupportCheckAcceptsOnlyTheManaValueRead)
{
    const auto reasons = [](const char *line, const QMap<QString, QString> &svars) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, &svars);
    };
    const QString key = QStringLiteral("param:ImmediateTrigger.RememberObjects");
    const char *line = "DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                       "Execute$ Go | RememberObjects$ Remembered";
    QMap<QString, QString> svars{{"Go", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ X"},
                                 {"X", "TriggerRemembered$CardManaCost"}};
    EXPECT_FALSE(reasons(line, svars).contains(key));
    svars["X"] = "TriggerRemembered$CardPower";
    EXPECT_FALSE(reasons(line, svars).contains(key)); // the carried cards' facts are read from the offer
    svars["X"] = "TriggerRemembered$CardCounters.P1P1";
    EXPECT_TRUE(reasons(line, svars).contains(key));
    svars["X"] = "TriggerRemembered$CardManaCost";
    svars["Go"] = "DB$ ChangeZone | Defined$ Remembered | Destination$ Hand";
    EXPECT_FALSE(reasons(line, svars).contains(key)); // the carried cards are read back as Remembered
    EXPECT_FALSE(reasons("DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                         "Execute$ Go | RememberObjects$ RememberedLKI",
                         svars)
                     .contains(key)); // RememberedLKI is carried like Remembered (DR2j)
    svars["Go"] = "DB$ ChangeZone | Defined$ IsRemembered | Destination$ Hand";
    EXPECT_TRUE(reasons(line, svars).contains(key));
    svars["Go"] = "DB$ ChangeZone | Defined$ Remembered | Destination$ Hand";
    svars["Go"] = "DB$ DealDamage | ValidTgts$ Any | NumDmg$ X";
    EXPECT_TRUE(reasons("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ Remembered", svars).contains(key));
}

// DR2j: a condition on the carried card (ConditionDefined$ Remembered, from DelayTriggerRememberedLKI) is measured
// against the reflexive trigger's own memory.
TEST_F(ImmediateTriggerRememberTest, SupportCheckReadsAConditionOnTheCarriedSacrificedCard)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Giant\nPT:2/2\n"
                       "A:AB$ ImmediateTrigger | Cost$ Sac<1/Creature.Other/another creature> | RememberObjects$ "
                       "Sacrificed | Execute$ TrigDamage\n"
                       "SVar:TrigDamage:DB$ DealDamage | ConditionDefined$ DelayTriggerRememberedLKI | "
                       "ConditionPresent$ Giant | ConditionCompare$ EQ0 | ValidTgts$ Any | NumDmg$ X | SubAbility$ "
                       "DBGiantDamage\n"
                       "SVar:DBGiantDamage:DB$ DealDamage | ConditionDefined$ DelayTriggerRememberedLKI | "
                       "ConditionPresent$ Giant | ConditionCompare$ GE1 | Defined$ Targeted | NumDmg$ Y\n"
                       "SVar:X:TriggerRemembered$CardPower\n"
                       "SVar:Y:TriggerRemembered$CardPower/Times.2\n");
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

// DR2j: the reflexive trigger carries the remaining RememberObjects$ objects into its own memory, where its chain
// reads them as `Remembered` / `ChosenCard`. Made-up cards.
TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesTheTargetedPlayer)
{
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Card *returner = moveFromDeck(p0, QStringLiteral("Test Player Returner"), ZoneNames::HAND);
    ASSERT_NE(returner, nullptr);
    Server_Card *spell = castFromHand(p0, returner);
    ASSERT_NE(spell, nullptr);
    drawPlayerArrow(p0, spell, p1);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_TRUE(reflex->isRememberedKnown());
    EXPECT_TRUE(reflex->getRememberedPlayers().contains(p1->getPlayerId()));
    const int before = handSize(p1);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(handSize(p1), before + 1);
}

// CR 608.2c: the reflexive link reads the parent link's player target even when its own link has none.
TEST_F(ImmediateTriggerRememberTest, TargetedPlayerIsReadFromTheParentLinkWhenTheOwnLinkHasNoTarget)
{
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Card *reader = moveFromDeck(p0, QStringLiteral("Test Parent Player Reader"), ZoneNames::HAND);
    ASSERT_NE(reader, nullptr);
    Server_Card *spell = castFromHand(p0, reader);
    ASSERT_NE(spell, nullptr);
    drawPlayerArrow(p0, spell, p1);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_TRUE(reflex->getRememberedPlayers().contains(p1->getPlayerId()));
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesTheChosenPlayer)
{
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Card *chooser = moveFromDeck(p0, QStringLiteral("Test Chosen Player"), ZoneNames::HAND);
    ASSERT_NE(chooser, nullptr);
    Server_Card *spell = castFromHand(p0, chooser);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "ChoosePlayer asks";
    const int promptId = game->getPendingResolve()->promptId;
    GameEventStorage answer;
    ASSERT_EQ(answerPrompt(p0, promptId, 1, answer), Response::RespOk); // players[1]
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_TRUE(reflex->getRememberedPlayers().contains(p1->getPlayerId()));
    const int before = handSize(p1);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(handSize(p1), before + 1);
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesTheChosenCard)
{
    Server_Player *p0 = players[0];
    Server_Card *bear = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *chooser = moveFromDeck(p0, QStringLiteral("Test Chosen Carder"), ZoneNames::HAND);
    ASSERT_NE(chooser, nullptr);
    Server_Card *spell = castFromHand(p0, chooser);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_TRUE(reflex->getChosenCards().contains(bear));
    const int before = lifeOf(p0);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(lifeOf(p0), before + 2); // the chosen bear's power
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesTheSacrificedCard)
{
    Server_Player *p0 = players[0];
    Server_Card *artifact = moveFromDeck(p0, QStringLiteral("Test Sac Imm"), ZoneNames::TABLE);
    Server_Card *bear = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(artifact, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage act;
    Server_Card *token = activate(p0, artifact, act);
    ASSERT_NE(token, nullptr);
    GameEventStorage pay;
    ASSERT_EQ(payCost(p0, token, pay), Response::RespOk);
    ASSERT_EQ(answerAltPay(game, p0, bear->getId()), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, token, ges), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_TRUE(reflex->getRememberedCards().contains(bear));
    const int before = lifeOf(p0);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(lifeOf(p0), before + 2); // the sacrificed bear's power
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesTheDiscardedCard)
{
    Server_Player *p0 = players[0];
    Server_Card *artifact = moveFromDeck(p0, QStringLiteral("Test Discard Imm"), ZoneNames::TABLE);
    Server_Card *bolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::HAND);
    ASSERT_NE(artifact, nullptr);
    ASSERT_NE(bolt, nullptr);
    GameEventStorage act;
    Server_Card *token = activate(p0, artifact, act);
    ASSERT_NE(token, nullptr);
    GameEventStorage pay;
    ASSERT_EQ(payCost(p0, token, pay), Response::RespOk);
    ASSERT_EQ(answerAltPay(game, p0, bolt->getId()), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, token, ges), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_TRUE(reflex->getRememberedCards().contains(bolt));
    const int before = lifeOf(p0);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(lifeOf(p0), before + 2); // the discarded bolt's mana value
}

namespace
{
QString refusalReason(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (!event.HasExtension(Event_GameLogNotice::ext)) {
            continue;
        }
        const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
        if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
            return QString::fromStdString(notice.reason());
        }
    }
    return {};
}
} // namespace

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesTheDiscardedManaValueForASelectorNamedSVar)
{
    Server_Player *p0 = players[0];
    Server_Card *artifact = moveFromDeck(p0, QStringLiteral("Test Selector Discard"), ZoneNames::TABLE);
    Server_Card *bolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::HAND);
    ASSERT_NE(artifact, nullptr);
    ASSERT_NE(bolt, nullptr);
    GameEventStorage act;
    Server_Card *token = activate(p0, artifact, act);
    ASSERT_NE(token, nullptr);
    GameEventStorage pay;
    ASSERT_EQ(payCost(p0, token, pay), Response::RespOk);
    ASSERT_EQ(answerAltPay(game, p0, bolt->getId()), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, token, ges), Response::RespOk) << refusalReason(ges).toStdString();
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_TRUE(reflex->getRememberedCards().contains(bolt));
    EXPECT_EQ(reflex->getOfferedEventCmc(), 2); // the discarded spell's mana value, read through `cmcLEX` -> X
}

// TriggerAmount$: the setting-up chain's remembered number rides on the reflexive offer's event, where the
// Execute$ chain reads it as `TriggerCount$Amount`.
TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerCarriesTheRememberedTriggerAmount)
{
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Card *mover = moveFromDeck(p0, QStringLiteral("Test Amount Mover"), ZoneNames::TABLE);
    Server_Card *bear = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(mover, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_TRUE(mover->setCounterByType(QStringLiteral("P1P1"), 3));

    GameEventStorage act;
    Server_Card *token = activate(p0, mover, act);
    ASSERT_NE(token, nullptr);
    drawArrow(p0, token, p0, ZoneNames::TABLE, bear);

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, token, ges), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_EQ(reflex->getOfferedEventAmount(), 2); // Count$RememberedNumber, after moving 2 counters

    const int before = lifeOf(p1);
    drawPlayerArrow(p0, reflex, p1);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(lifeOf(p1), before - 2); // NumDmg$ TriggerCount$Amount
}

TEST_F(ImmediateTriggerRememberTest, ReflexiveTriggerDividesTheTriggerAmountDown)
{
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Card *mover = moveFromDeck(p0, QStringLiteral("Test Half Mover"), ZoneNames::TABLE);
    Server_Card *bear = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(mover, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_TRUE(mover->setCounterByType(QStringLiteral("P1P1"), 3));

    GameEventStorage act;
    Server_Card *token = activate(p0, mover, act);
    ASSERT_NE(token, nullptr);
    drawArrow(p0, token, p0, ZoneNames::TABLE, bear);

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, token, ges), Response::RespOk);
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    EXPECT_EQ(reflex->getOfferedEventAmount(), 1); // Remembered$Amount 3, DivideEvenlyDown.2

    const int before = lifeOf(p1);
    drawPlayerArrow(p0, reflex, p1);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk);
    EXPECT_EQ(lifeOf(p1), before - 1);
}

TEST_F(ImmediateTriggerRememberTest, UnreadableTriggerAmountStaysRefusedWithItsReason)
{
    Server_Player *p0 = players[0];
    Server_Card *gapper = moveFromDeck(p0, QStringLiteral("Test Amount Gapper"), ZoneNames::HAND);
    ASSERT_NE(gapper, nullptr);
    Server_Card *spell = castFromHand(p0, gapper);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespContextError);
    const QString reason = refusalReason(ges);
    EXPECT_TRUE(reason.contains(QStringLiteral("can't be read"))) << reason.toStdString();
    EXPECT_EQ(reflexiveOnStack(p0), nullptr);
}

// The resolve handler reads the Execute$ chain through the shared predicate: an unrelated SVar on the face that
// mentions Remembered does not refuse this resolve even though its RememberObjects$ Targeted has no parent target
// to carry.
TEST_F(ImmediateTriggerRememberTest, UnrelatedRememberedSVarDoesNotRefuseResolve)
{
    Server_Player *p0 = players[0];
    Server_Card *card = moveFromDeck(p0, QStringLiteral("Test Unrelated Remembered"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castFromHand(p0, card);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk) << refusalReason(ges).toStdString();
    EXPECT_EQ(refusalReason(ges), QString());
    Server_Card *reflex = reflexiveOnStack(p0);
    ASSERT_NE(reflex, nullptr);
    const int before = lifeOf(p0);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflex, ges2), Response::RespOk) << refusalReason(ges2).toStdString();
    EXPECT_EQ(lifeOf(p0), before + 2);
}

// A chain that reads the carried objects through Remembered still refuses the missing target record.
TEST_F(ImmediateTriggerRememberTest, CarriedRememberedReadRefusesMissingTarget)
{
    Server_Player *p0 = players[0];
    Server_Card *card = moveFromDeck(p0, QStringLiteral("Test Carried Remembered"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castFromHand(p0, card);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalReason(ges).contains(QStringLiteral("target of an earlier link")))
        << refusalReason(ges).toStdString();
    EXPECT_EQ(reflexiveOnStack(p0), nullptr);
}

// A chain that reaches DelayTriggerRememberedLKI reads the carried objects too, so the missing target record refuses.
TEST_F(ImmediateTriggerRememberTest, DelayTriggerRememberedReadRefusesMissingTarget)
{
    Server_Player *p0 = players[0];
    Server_Card *card = moveFromDeck(p0, QStringLiteral("Test Delay Remembered"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castFromHand(p0, card);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalReason(ges).contains(QStringLiteral("target of an earlier link")))
        << refusalReason(ges).toStdString();
    EXPECT_EQ(reflexiveOnStack(p0), nullptr);
}

TEST_F(ImmediateTriggerRememberTest, SupportCheckReadsTriggerAmountOnlyWhenTheLinkCarriesIt)
{
    const QString withAmount =
        QStringLiteral("Name:Test\nManaCost:U\nTypes:Sorcery\n"
                       "A:SP$ ImmediateTrigger | TriggerAmount$ Count$RememberedNumber | Execute$ TrigDmg\n"
                       "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
                       "SVar:X:TriggerCount$Amount\n");
    const rules::FaceSupport supported = rules::checkSupport(rules::CardScript::parse(withAmount).faces[0]);
    ASSERT_EQ(supported.abilities.size(), 1);
    EXPECT_TRUE(supported.abilities[0].supported) << supported.abilities[0].reasons.join(",").toStdString();

    // Without TriggerAmount$ the Execute$ chain has no event amount to read.
    const QString withoutAmount = QStringLiteral("Name:Test\nManaCost:U\nTypes:Sorcery\n"
                                                 "A:SP$ ImmediateTrigger | Execute$ TrigDmg\n"
                                                 "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
                                                 "SVar:X:TriggerCount$Amount\n");
    const rules::FaceSupport refused = rules::checkSupport(rules::CardScript::parse(withoutAmount).faces[0]);
    ASSERT_EQ(refused.abilities.size(), 1);
    EXPECT_FALSE(refused.abilities[0].supported);
    EXPECT_TRUE(refused.abilities[0].reasons.contains(QStringLiteral("expr:DealDamage.NumDmg")))
        << refused.abilities[0].reasons.join(",").toStdString();

    // An amount expression the evaluator can't parse is refused on the link itself.
    const QMap<QString, QString> svars{{"Go", "DB$ GainLife | LifeAmount$ 1"}};
    EXPECT_TRUE(rules::checkAbilityLink(
                    rules::ScriptAbility::parse("DB$ ImmediateTrigger | TriggerAmount$ Count$Bogus | Execute$ Go"),
                    false, &svars)
                    .contains(QStringLiteral("param:ImmediateTrigger.TriggerAmount")));
    EXPECT_FALSE(rules::checkAbilityLink(
                     rules::ScriptAbility::parse("DB$ ImmediateTrigger | TriggerAmount$ Count$RememberedNumber | "
                                                 "Execute$ Go"),
                     false, &svars)
                     .contains(QStringLiteral("param:ImmediateTrigger.TriggerAmount")));
}

} // namespace

// CR 608.2c: a parent that targets only a card names no player for TargetedPlayer; the link refuses instead of
// reading an unrelated player (the resolver's own TargetedPlayer rule).
TEST_F(ImmediateTriggerRememberTest, TargetedPlayerRefusesWhenTheParentTargetsOnlyACard)
{
    Server_Player *p0 = players[0];
    Server_Card *bear = moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *reader = moveFromDeck(p0, QStringLiteral("Test Card Player Reader"), ZoneNames::HAND);
    ASSERT_NE(reader, nullptr);
    Server_Card *spell = castFromHand(p0, reader);
    ASSERT_NE(spell, nullptr);
    drawArrow(p0, spell, p0, ZoneNames::TABLE, bear);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalReason(ges).contains(QStringLiteral("earlier target is a card")))
        << refusalReason(ges).toStdString();
    EXPECT_EQ(reflexiveOnStack(p0), nullptr);
}
