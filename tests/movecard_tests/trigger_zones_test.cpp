/** @file trigger_zones_test.cpp
 *  @brief TriggerZones$ Graveyard / Command watchers and NoResolvingCheck$ (TRIGGER-PARAMS-REST).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"no_recheck", "Name:Test No Recheck\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                   "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                   "IsPresent$ Enchantment.YouCtrl | NoResolvingCheck$ True | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3\n"},
    {"with_recheck", "Name:Test With Recheck\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                     "IsPresent$ Enchantment.YouCtrl | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3\n"},
    // P5f: ManaNotSpent$ is the inverse of ManaSpent$: the trigger waits when that colour was not spent.
    {"mana_not_w", "Name:Test Mana Not W\nManaCost:W\nTypes:Creature Spirit\nPT:1/1\n"
                   "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                   "ManaNotSpent$ W | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3\n"},
    // P5f: FirstCardInDrawStep$ narrows a Drawn trigger to (or away from) the draw step's first card.
    {"first_draw", "Name:Test First Draw\nManaCost:1\nTypes:Enchantment\n"
                   "T:Mode$ Drawn | ValidPlayer$ You | FirstCardInDrawStep$ True | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"},
    {"not_first_draw", "Name:Test Not First Draw\nManaCost:1\nTypes:Enchantment\n"
                       "T:Mode$ Drawn | ValidPlayer$ You | FirstCardInDrawStep$ False | Execute$ TrigLife\n"
                       "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

/// EffectZone$ without TriggerZones$: a conspiracy or scheme names the zone its triggers watch from that way.
const char *kEffectZoneScripts[][2] = {
    {"perimeter", "Name:Test Perimeter\nManaCost:no cost\nTypes:Conspiracy\n"
                  "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | EffectZone$ Command | Execute$ TrigLife\n"
                  "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.Opponent | EffectZone$ Command | "
                  "Execute$ TrigMore\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"
                  "SVar:TrigMore:DB$ GainLife | LifeAmount$ 5\n"},
    // Summoner's Bond style: a Conspiracy whose trigger names no zone at all watches from the command zone.
    {"bond", "Name:Test Bond\nManaCost:no cost\nTypes:Conspiracy\n"
             "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 4\n"},
};

/// Real Forge scripts (FORGE_CARDSFOLDER), by file; the tests skip when it is unset.
const char *kRealCards[] = {"v/veilborn_ghoul.txt", "r/rofellos.txt", "s/swamp.txt", "p/pacifism.txt"};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test No Recheck", "Test With Recheck", "Test Mana Not W", "Test First Draw",
                             "Test Not First Draw", "Test Perimeter", "Test Bond"}) {
        deck.addCard(name, "main");
    }
    for (const char *name : {"Veilborn Ghoul", "Rofellos", "Pacifism", "Test Perimeter"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Swamp", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

#define NEED_FORGE()                                                                                                   \
    if (realScript(kRealCards[0]).isEmpty()) {                                                                         \
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";                                                                \
    }

class TriggerZonesTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[path, text] : kEffectZoneScripts) {
            server.library.addScript(path, text);
        }
        for (const char *file : kRealCards) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(file, text);
            }
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true, bool commander = false)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        passAsJudge(command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    Response::ResponseCode phaseCmd(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    int life(Server_Player *player) const
    {
        return player->getCounters().value(0)->getCount();
    }
};

/// Veilborn Ghoul: `TriggerZones$ Graveyard`, a Swamp entering offers a return from the graveyard.
TEST_F(TriggerZonesTest, GraveyardWatcherIsOfferedAndUndoes)
{
    NEED_FORGE();
    startGame();
    Server_Card *ghoul = place(players[0], "Veilborn Ghoul", ZoneNames::GRAVE);
    Server_Card *hands = place(players[1], "Veilborn Ghoul", ZoneNames::GRAVE);
    Server_Card *swamp = place(players[0], "Swamp", ZoneNames::HAND);
    ASSERT_NE(ghoul, nullptr);
    ASSERT_NE(hands, nullptr);
    ASSERT_NE(swamp, nullptr);
    ASSERT_EQ(moveCmd(players[0], {swamp}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the graveyard card of the Swamp's controller is offered";
    EXPECT_EQ(offers(players[0]).first()->getName(), "Veilborn Ghoul");
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "'a Swamp you control': the opponent's graveyard card is not";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(ghoul->getZone()->getName(), QString(ZoneNames::HAND)) << "returned to hand";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1) << "undo puts it back in the graveyard";
}

TEST_F(TriggerZonesTest, GraveyardWatcherNeedsTheGraveyardAndAutomation)
{
    NEED_FORGE();
    startGame();
    place(players[0], "Veilborn Ghoul", ZoneNames::HAND);
    Server_Card *swamp = place(players[0], "Swamp", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {swamp}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "in hand it watches nothing";
}

TEST_F(TriggerZonesTest, GraveyardWatcherAutomationOffOffersNothing)
{
    NEED_FORGE();
    startGame(false);
    place(players[0], "Veilborn Ghoul", ZoneNames::GRAVE);
    Server_Card *swamp = place(players[0], "Swamp", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {swamp}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

/// Rofellos (a Vanguard): `TriggerZones$ Command`, a creature you control dying draws a card.
TEST_F(TriggerZonesTest, CommandZoneWatcherIsOfferedAndUndoes)
{
    NEED_FORGE();
    startGame(true, true);
    Server_Card *rofellos = place(players[0], "Rofellos", ZoneNames::COMMAND);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(rofellos, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getName(), "Rofellos");
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(TriggerZonesTest, CommandZoneWatcherIgnoresTheOpponentsCreatures)
{
    NEED_FORGE();
    startGame(true, true);
    place(players[0], "Rofellos", ZoneNames::COMMAND);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[1], {bear}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

/// NoResolvingCheck$ True: the intervening-if is not tested again as the trigger resolves.
TEST_F(TriggerZonesTest, NoResolvingCheckSkipsTheResolveTimeRecheck)
{
    NEED_FORGE();
    startGame();
    Server_Card *pacifism = place(players[0], "Pacifism", ZoneNames::TABLE);
    Server_Card *plain = place(players[0], "Test With Recheck", ZoneNames::HAND);
    Server_Card *loose = place(players[0], "Test No Recheck", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {plain}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {loose}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 2);
    ASSERT_EQ(moveCmd(players[0], {pacifism}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    const int before = life(players[0]);
    for (Server_Card *offer : offers(players[0])) {
        if (offer->getName() == "Test With Recheck") {
            ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
            break;
        }
    }
    EXPECT_EQ(life(players[0]), before) << "603.4: the condition is false now, nothing happens";
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 3) << "NoResolvingCheck: runs anyway";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
}

/// ManaNotSpent$ W: nothing was spent, so white was not.
TEST_F(TriggerZonesTest, ManaNotSpentOffersWhenThatColourWasNotSpent)
{
    startGame();
    Server_Card *spirit = place(players[0], "Test Mana Not W", ZoneNames::STACK);
    ASSERT_NE(spirit, nullptr);
    ASSERT_EQ(moveCmd(players[0], {spirit}, ZoneNames::STACK, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 3);
}

TEST_F(TriggerZonesTest, ManaNotSpentStaysQuietWhenThatColourWasSpent)
{
    startGame();
    Server_Card *spirit = place(players[0], "Test Mana Not W", ZoneNames::STACK);
    ASSERT_NE(spirit, nullptr);
    spirit->setManaSpent({1, 0, 0, 0, 0, 0}); // one white mana (WUBRGC order)
    ASSERT_EQ(moveCmd(players[0], {spirit}, ZoneNames::STACK, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "white was spent";
}

TEST_F(TriggerZonesTest, FirstCardInDrawStepNarrowsDrawTriggers)
{
    startGame();
    place(players[0], "Test First Draw", ZoneNames::TABLE);
    place(players[0], "Test Not First Draw", ZoneNames::TABLE);
    game->setActivePhase(2);
    ASSERT_EQ(drawCmd(players[0], 2), Response::RespOk);
    int first = 0;
    int notFirst = 0;
    for (const Server_Card *offer : offers(players[0])) {
        first += offer->getName() == "Test First Draw" ? 1 : 0;
        notFirst += offer->getName() == "Test Not First Draw" ? 1 : 0;
    }
    EXPECT_EQ(first, 1) << "the draw step's first card";
    EXPECT_EQ(notFirst, 1) << "its second card";
}

TEST_F(TriggerZonesTest, FirstCardInDrawStepFalseAlsoMatchesDrawsOutsideTheStep)
{
    startGame();
    place(players[0], "Test First Draw", ZoneNames::TABLE);
    place(players[0], "Test Not First Draw", ZoneNames::TABLE);
    game->setActivePhase(3); // main phase: no card here is "the first card in the draw step"
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    int first = 0;
    int notFirst = 0;
    for (const Server_Card *offer : offers(players[0])) {
        first += offer->getName() == "Test First Draw" ? 1 : 0;
        notFirst += offer->getName() == "Test Not First Draw" ? 1 : 0;
    }
    EXPECT_EQ(first, 0);
    EXPECT_EQ(notFirst, 1);
}

/// A phase trigger with `EffectZone$ Command` and no TriggerZones$ watches from the command zone.
TEST_F(TriggerZonesTest, EffectZoneCommandPhaseTriggerIsOfferedOnOwnUpkeepAndUndoes)
{
    startGame(true, true);
    ASSERT_NE(place(players[0], "Test Perimeter", ZoneNames::COMMAND), nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "only the 'your upkeep' trigger";
    EXPECT_EQ(offers(players[0]).first()->getName(), "Test Perimeter");
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 2);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerZonesTest, EffectZoneCommandPhaseTriggerIsOfferedOnAnOpponentsUpkeep)
{
    startGame(true, true);
    ASSERT_NE(place(players[0], "Test Perimeter", ZoneNames::COMMAND), nullptr);
    // Its own upkeep first, so passing the turn leaves no offer of it behind.
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    ASSERT_EQ(phaseCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the other players' upkeep trigger";
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 5);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(TriggerZonesTest, ConspiracyTriggerNamingNoZoneWatchesFromTheCommandZone)
{
    startGame(true, true);
    ASSERT_NE(place(players[0], "Test Bond", ZoneNames::COMMAND), nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getName(), "Test Bond");
}

TEST_F(TriggerZonesTest, EffectZoneCommandPhaseTriggerIsQuietOutsideTheCommandZone)
{
    startGame(true, true);
    ASSERT_NE(place(players[0], "Test Perimeter", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Perimeter", ZoneNames::GRAVE), nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
