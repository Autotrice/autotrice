/** @file fully_unlock_test.cpp
 *  @brief W20-14 CRIME-UNLOCK: Mode$ FullyUnlock is offered once, when a Room's second door is unlocked.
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/spell_ability_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"lobby", "Name:Test Lobby\nManaCost:1 W\nTypes:Enchantment Room\n"
              "T:Mode$ UnlockDoor | ValidPlayer$ You | ValidCard$ Card.Self | ThisDoor$ True | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
              "AlternateMode:Split\n\nALTERNATE\n\nName:Test Cellar\nManaCost:2 B\nTypes:Enchantment Room\n"
              "T:Mode$ UnlockDoor | ValidPlayer$ You | ValidCard$ Card.Self | ThisDoor$ True | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"},
    {"chapel", "Name:Test Chapel\nManaCost:1 W\nTypes:Enchantment Room\n"
               "AlternateMode:Split\n\nALTERNATE\n\nName:Test Vestry\nManaCost:W\nTypes:Enchantment Room\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ FullyUnlock | ValidCard$ Card.Room | ValidPlayer$ You | Secondary$ True | "
                "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 5\n"},
    {"graveyard", "Name:Test Graveyard\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ FullyUnlock | ValidCard$ Card.Room | ValidPlayer$ You | Secondary$ True | "
                  "TriggerZones$ Graveyard | OptionalDecider$ You | Execute$ TrigLife\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 7\n"},
    {"rival", "Name:Test Rival\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ FullyUnlock | ValidCard$ Card.Room | ValidPlayer$ Opponent | TriggerZones$ Battlefield | "
              "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"glimmer", "Name:Test Glimmer\nManaCost:1 W\nTypes:Enchantment Creature Fox\nPT:2/3\n"
                "S:Mode$ ReduceCost | ValidSpell$ Static.Unlock | Activator$ You | Amount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"key", "Name:Test Key\nManaCost:0\nTypes:Artifact\n"
            "A:AB$ UnlockDoor | Cost$ 0 | Mode$ Unlock | ValidTgts$ Room.YouCtrl | TargetMin$ 1 | TargetMax$ 1\n"},
    {"skeleton_key", "Name:Test Skeleton Key\nManaCost:0\nTypes:Artifact\n"
                     "A:AB$ UnlockDoor | Cost$ 0 | Mode$ Lock | ValidTgts$ Room.YouCtrl | TargetMin$ 1 | "
                     "TargetMax$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Chapel", "Test Lobby", "Test Watcher", "Test Graveyard", "Test Rival", "Test Key",
                             "Test Skeleton Key"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Glimmer", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FullyUnlockTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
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

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to, int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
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

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Puts @p name on player 0's battlefield and declares it against @p defender.
    Server_Card *attacker(const QString &name, int defender = 1, int defenderCard = -1)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        EXPECT_EQ(declare(players[0], card, defender, defenderCard), Response::RespOk);
        return card;
    }
};

/// Helpers for the Room tests.
class RoomTest : public FullyUnlockTest
{
protected:
    /// Casts "Test Lobby" as @p face (stack, then resolve) and returns the permanent on the battlefield.
    Server_Card *castRoom(const char *face, const char *name = "Test Lobby")
    {
        Server_Card *card = place(players[0], name, ZoneNames::HAND);
        GameCommand cast;
        auto *move = cast.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(players[0]->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        CardToMove *item = move->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        item->set_active_face(face); // the client names the half it casts
        move->set_target_player_id(players[0]->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        GameEventStorage castGes;
        EXPECT_EQ(players[0]->processGameCommand(cast, rc, castGes), Response::RespOk);
        castGes.sendToGame(game);
        GameCommand resolve;
        auto *cmd = resolve.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        cmd->set_face_name(face);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(resolve, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return zone(players[0], ZoneNames::TABLE)->getCards().isEmpty()
                   ? nullptr
                   : zone(players[0], ZoneNames::TABLE)->getCards().last();
    }

    Response::ResponseCode setFace(Server_Card *card, const char *face)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrActiveFace);
        cmd->set_attr_value(face);
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoCmd()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Activates ability @p index of @p source, aims it at @p target and resolves it.
    Response::ResponseCode useKey(Server_Card *source, int index, Server_Card *target)
    {
        Command_ActivateAbility activate;
        activate.set_card_id(source->getId());
        activate.set_ability_index(index);
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdActivateAbility(activate, rc, ges);
        ges.sendToGame(game);
        if (response != Response::RespOk) {
            return response;
        }
        Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ability->getZone()->getName().toStdString());
        arrow.set_start_card_id(ability->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        GameEventStorage aimed;
        if (players[0]->cmdCreateArrow(arrow, rc, aimed) != Response::RespOk) {
            return Response::RespContextError;
        }
        GameCommand resolve;
        resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(ability->getId());
        GameEventStorage resolved;
        const Response::ResponseCode resolveResponse = players[0]->processGameCommand(resolve, rc, resolved);
        resolved.sendToGame(game);
        return resolveResponse;
    }

    Response::ResponseCode resolveOffer(Server_Card *offer)
    {
        Command_ResolveCard resolve;
        resolve.set_card_id(offer->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdResolveCard(resolve, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static QStringList infoDoors(Server_Card *card)
    {
        ServerInfo_Card info;
        card->getInfo(&info);
        QStringList doors;
        for (const std::string &door : info.unlocked_doors()) {
            doors.append(QString::fromStdString(door));
        }
        return doors;
    }

    /// The offers on player 0's stack whose trigger sits on a card called @p name.
    int offersFrom(const char *name)
    {
        int count = 0;
        for (Server_Card *offer : offers(players[0])) {
            const Server_Card *source = offer->getOfferedTriggerSource();
            count += source && source->getName() == name ? 1 : 0;
        }
        return count;
    }

    int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

TEST_F(RoomTest, TheFirstDoorDoesNotFullyUnlock)
{
    startGame();
    place(players[0], "Test Watcher", ZoneNames::TABLE);
    ASSERT_NE(castRoom("Test Lobby"), nullptr);
    EXPECT_EQ(offers(players[0]).size(), 1) << "only the first door's own trigger";
    EXPECT_EQ(offersFrom("Test Watcher"), 0);
}

TEST_F(RoomTest, TheSecondDoorFullyUnlocksOnceAndTheDoorTriggerStillFires)
{
    startGame();
    place(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *door = castRoom("Test Lobby");
    ASSERT_NE(door, nullptr);
    ASSERT_EQ(setFace(door, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(offersFrom("Test Watcher"), 1);
    EXPECT_EQ(offersFrom("Test Lobby"), 2) << "the Room's own door triggers: one per door";
    EXPECT_EQ(offers(players[0]).size(), 3);
    ASSERT_EQ(setFace(door, "Test Lobby"), Response::RespOk);
    ASSERT_EQ(setFace(door, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(offersFrom("Test Watcher"), 1) << "an already unlocked door is not unlocked again";
}

TEST_F(RoomTest, AWatcherInTheGraveyardIsOfferedToo)
{
    startGame();
    place(players[0], "Test Graveyard", ZoneNames::GRAVE);
    Server_Card *door = castRoom("Test Lobby");
    ASSERT_NE(door, nullptr);
    ASSERT_EQ(setFace(door, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(offersFrom("Test Graveyard"), 1);
}

TEST_F(RoomTest, ValidPlayerYouIsOnlyTheUnlockingPlayersTrigger)
{
    startGame();
    place(players[1], "Test Watcher", ZoneNames::TABLE);
    Server_Card *door = castRoom("Test Lobby");
    ASSERT_NE(door, nullptr);
    ASSERT_EQ(setFace(door, "Test Cellar"), Response::RespOk);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(RoomTest, ANonSupportedPlayerFilterStaysManual)
{
    startGame();
    place(players[0], "Test Rival", ZoneNames::TABLE);
    Server_Card *door = castRoom("Test Lobby");
    ASSERT_NE(door, nullptr);
    ASSERT_EQ(setFace(door, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(offersFrom("Test Rival"), 0);
}

TEST_F(RoomTest, ResolvingTheFullyUnlockOfferRunsItAndUndoRestoresIt)
{
    startGame();
    place(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *door = castRoom("Test Lobby");
    ASSERT_NE(door, nullptr);
    ASSERT_EQ(setFace(door, "Test Cellar"), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *candidate : offers(players[0])) {
        const Server_Card *source = candidate->getOfferedTriggerSource();
        offer = source && source->getName() == "Test Watcher" ? candidate : offer;
    }
    ASSERT_NE(offer, nullptr);
    const int before = life(players[0]);
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(life(players[0]), before + 5);
    ASSERT_EQ(undoCmd(), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(RoomTest, AutomationOffOffersNothing)
{
    startGame(false);
    place(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *door = place(players[0], "Test Lobby", ZoneNames::TABLE);
    ASSERT_NE(door, nullptr);
    ASSERT_EQ(setFace(door, "Test Lobby"), Response::RespOk);
    ASSERT_EQ(setFace(door, "Test Cellar"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(RoomTest, UnlockingADoorShowsThatHalfAndOffersItsTrigger)
{
    startGame();
    Server_Card *room = castRoom("Test Lobby");
    ASSERT_NE(room, nullptr);
    const int lifeBefore = life(players[0]);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the door the Room entered through";
    Server_Card *key = place(players[0], "Test Key", ZoneNames::TABLE);
    ASSERT_NE(key, nullptr);
    ASSERT_EQ(useKey(key, 0, room), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors(), (QStringList{"Test Lobby", "Test Cellar"}));
    EXPECT_EQ(room->getActiveFace(), QString("Test Cellar")) << "the newly unlocked half is the one evaluated";
    ASSERT_EQ(offers(players[0]).size(), 2) << "one door trigger per half";
    ASSERT_EQ(resolveOffer(offers(players[0]).last()), Response::RespOk);
    EXPECT_EQ(life(players[0]), lifeBefore + 2) << "the newly unlocked half's trigger, not the first half's again";
}

TEST_F(RoomTest, LockingADoorShowsTheHalfThatStaysUnlockedAndUndoes)
{
    startGame();
    Server_Card *room = castRoom("Test Lobby");
    ASSERT_NE(room, nullptr);
    ASSERT_EQ(setFace(room, "Test Cellar"), Response::RespOk);
    ASSERT_EQ(room->getUnlockedDoors(), (QStringList{"Test Lobby", "Test Cellar"}));
    ASSERT_EQ(room->getActiveFace(), QString("Test Cellar"));
    Server_Card *key = place(players[0], "Test Skeleton Key", ZoneNames::TABLE);
    ASSERT_NE(key, nullptr);
    ASSERT_EQ(useKey(key, 0, room), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors(), QStringList{"Test Lobby"});
    EXPECT_EQ(room->getActiveFace(), QString("Test Lobby")) << "the locked half is no longer evaluated";
    ASSERT_EQ(undoCmd(), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors(), (QStringList{"Test Lobby", "Test Cellar"}));
    EXPECT_EQ(room->getActiveFace(), QString("Test Cellar"));
}

/// ROOM-UNLOCK: Command_ActivateAbility.unlock_door is the paid special action.
class RoomUnlockTest : public RoomTest
{
protected:
    static int pool(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c->getCount();
            }
        }
        return -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                c->setCount(value);
                return;
            }
        }
        ADD_FAILURE() << "no pool counter " << name.toStdString();
    }

    int totalPool(Server_Player *player) const
    {
        int total = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            total += pool(player, name);
        }
        return total;
    }

    Response::ResponseCode unlock(Server_Player *player, Server_Card *card, const char *door, bool pay = true)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_unlock_door(door);
        cmd->set_pay_cost(pay);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoMana(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A Room with its first door unlocked, in player 0's precombat main phase with an empty stack.
    Server_Card *readyRoom()
    {
        startGame();
        place(players[0], "Test Watcher", ZoneNames::TABLE);
        Server_Card *room = castRoom("Test Lobby");
        game->setActivePhase(3);
        for (Server_Card *offer : offers(players[0])) {
            resolveOffer(offer);
        }
        setPool(players[0], "b", 1);
        setPool(players[0], "x", 2);
        return room;
    }
};

TEST_F(RoomUnlockTest, PayingForTheSecondDoorUnlocksItAndFullyUnlocks)
{
    Server_Card *room = readyRoom();
    ASSERT_NE(room, nullptr);
    setPool(players[0], "x", 5); // more than the {2}{B} the door costs
    ASSERT_EQ(unlock(players[0], room, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors(), (QStringList{"Test Lobby", "Test Cellar"}));
    EXPECT_EQ(room->getActiveFace(), QString("Test Cellar"));
    EXPECT_EQ(pool(players[0], "b"), 0);
    EXPECT_EQ(pool(players[0], "x"), 3) << "exactly the door's cost is spent";
    EXPECT_EQ(offersFrom("Test Watcher"), 1) << "FullyUnlock fires once " << offers(players[0]).size();
    EXPECT_EQ(offersFrom("Test Lobby"), 1) << "the new door's own trigger";
}

TEST_F(RoomUnlockTest, UndoManaRefundsAndLocksTheDoorAgain)
{
    Server_Card *room = readyRoom();
    ASSERT_NE(room, nullptr);
    ASSERT_EQ(unlock(players[0], room, "Test Cellar"), Response::RespOk);
    ASSERT_EQ(totalPool(players[0]), 0);
    EXPECT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 1) << pool(players[0], "x");
    EXPECT_EQ(pool(players[0], "x"), 2);
    EXPECT_EQ(room->getUnlockedDoors(), QStringList{"Test Lobby"});
    EXPECT_EQ(room->getActiveFace(), QString("Test Lobby"));
}

TEST_F(RoomUnlockTest, GlimmerTakesOneOffTheDoorsGenericCostAndUndoRefundsIt)
{
    Server_Card *room = readyRoom(); // Test Cellar costs {2}{B}; the pool holds {B} and two colorless
    ASSERT_NE(room, nullptr);
    place(players[0], "Test Glimmer", ZoneNames::TABLE);
    ASSERT_EQ(unlock(players[0], room, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors().size(), 2);
    EXPECT_EQ(pool(players[0], "b"), 0);
    EXPECT_EQ(pool(players[0], "x"), 1) << "{1}{B}: only one colorless is spent";
    EXPECT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 1);
    EXPECT_EQ(pool(players[0], "x"), 2);
    EXPECT_EQ(room->getUnlockedDoors(), QStringList{"Test Lobby"});
}

TEST_F(RoomUnlockTest, ThreeGlimmersTakeTwoOffAndMoreNeverGoBelowZeroGeneric)
{
    Server_Card *room = readyRoom();
    ASSERT_NE(room, nullptr);
    for (int i = 0; i < 3; ++i) {
        place(players[0], "Test Glimmer", ZoneNames::TABLE);
    }
    ASSERT_EQ(unlock(players[0], room, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 0) << "the {B} is never reduced";
    EXPECT_EQ(pool(players[0], "x"), 2) << "three Glimmers: the generic floors at {0}";
}

TEST_F(RoomUnlockTest, AGlimmerThatChangesNothingIsNotNamedInTheNotice)
{
    startGame();
    place(players[0], "Test Glimmer", ZoneNames::TABLE);
    Server_Card *room = castRoom("Test Chapel", "Test Chapel");
    ASSERT_NE(room, nullptr);
    game->setActivePhase(3);
    setPool(players[0], "w", 1);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(room->getId());
    cmd->set_unlock_door("Test Vestry"); // {W}: no generic for the Glimmer to take
    cmd->set_pay_cost(true);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    int paidNotices = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::COST_PAID) {
            ++paidNotices;
            EXPECT_EQ(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason())
                          .indexOf(QStringLiteral("Test Glimmer")),
                      -1);
        }
    }
    EXPECT_EQ(paidNotices, 1);
    ges.sendToGame(game);
}

TEST_F(RoomUnlockTest, TwoGlimmersLeaveJustTheColoredPart)
{
    Server_Card *room = readyRoom();
    ASSERT_NE(room, nullptr);
    for (int i = 0; i < 2; ++i) {
        place(players[0], "Test Glimmer", ZoneNames::TABLE);
    }
    setPool(players[0], "x", 0);
    ASSERT_EQ(unlock(players[0], room, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(RoomUnlockTest, AnOpponentsGlimmerDoesNothing)
{
    Server_Card *room = readyRoom();
    ASSERT_NE(room, nullptr);
    place(players[1], "Test Glimmer", ZoneNames::TABLE);
    ASSERT_EQ(unlock(players[0], room, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0) << "the full {2}{B} was spent";
}

TEST_F(RoomUnlockTest, GlimmerDoesNotPriceCastingTheRoomAsASpell)
{
    startGame();
    place(players[0], "Test Glimmer", ZoneNames::TABLE);
    Server_Card *room = place(players[0], "Test Lobby", ZoneNames::HAND); // {1}{W}
    ASSERT_NE(room, nullptr);
    // The real spell-side pricing (the server's own cost planner) runs with the Glimmer in play: the unlock line is
    // not a spell modifier, so it neither reduces the cost nor shows up as an adjustment.
    Command_PayCost pay;
    pay.set_card_id(room->getId());
    pay.set_preview(true);
    pay.set_zone(ZoneNames::HAND);
    pay.set_active_face("Test Lobby");
    ResponseContainer response(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPayCost(pay, response, ges), Response::RespOk);
    auto *re = dynamic_cast<Response_PayCost *>(response.getResponseExtension());
    ASSERT_NE(re, nullptr);
    EXPECT_EQ(rules::Cost::parse(QString::fromStdString(re->cost())).mana.manaValue(), 2) << re->cost();
    EXPECT_EQ(re->adjustments_size(), 0);
    ges.sendToGame(game);
}

/// #4245 item 1: unlocking another door by hand since the payment stays unlocked when Undo mana locks the paid one.
TEST_F(RoomUnlockTest, UndoManaLocksOnlyTheDoorItOpened)
{
    startGame();
    Server_Card *room = place(players[0], "Test Lobby", ZoneNames::TABLE);
    ASSERT_NE(room, nullptr);
    ASSERT_TRUE(room->getUnlockedDoors().isEmpty());
    game->setActivePhase(3);
    setPool(players[0], "w", 1);
    setPool(players[0], "x", 1);
    ASSERT_EQ(unlock(players[0], room, "Test Lobby"), Response::RespOk);
    ASSERT_EQ(room->getUnlockedDoors(), QStringList{"Test Lobby"});
    ASSERT_EQ(unlock(players[0], room, "Test Cellar", false), Response::RespOk);
    ASSERT_EQ(room->getUnlockedDoors(), (QStringList{"Test Lobby", "Test Cellar"}));
    ASSERT_EQ(room->getActiveFace(), QString("Test Cellar"));

    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors(), QStringList{"Test Cellar"});
    EXPECT_EQ(room->getActiveFace(), QString("Test Cellar"));
}

/// #4245 item 2: with no door open before, the undo shows the empty face and tells the clients so.
TEST_F(RoomUnlockTest, UndoManaOfTheFirstDoorSendsAnEmptyFace)
{
    startGame();
    Server_Card *room = place(players[0], "Test Lobby", ZoneNames::TABLE);
    ASSERT_NE(room, nullptr);
    ASSERT_TRUE(room->getUnlockedDoors().isEmpty());
    game->setActivePhase(3);
    setPool(players[0], "w", 1);
    setPool(players[0], "x", 1);
    ASSERT_EQ(unlock(players[0], room, "Test Lobby"), Response::RespOk);
    ASSERT_EQ(room->getUnlockedDoors(), QStringList{"Test Lobby"});

    Command_UndoMana cmd;
    ResponseContainer undoC(0);
    GameEventStorage uges;
    ASSERT_EQ(players[0]->cmdUndoMana(cmd, undoC, uges), Response::RespOk);
    EXPECT_TRUE(room->getUnlockedDoors().isEmpty());
    EXPECT_TRUE(room->getActiveFace().isEmpty());
    bool sent = false;
    for (const GameEventStorageItem *item : uges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (!event.HasExtension(Event_SetCardAttr::ext)) {
            continue;
        }
        const Event_SetCardAttr &attr = event.GetExtension(Event_SetCardAttr::ext);
        if (attr.card_id() == room->getId() && attr.attribute() == AttrActiveFace) {
            sent = true;
            EXPECT_EQ(attr.attr_value(), std::string());
        }
    }
    EXPECT_TRUE(sent);
}

/// A door the payment opened that is no longer open blocks the undo and changes nothing.
TEST_F(RoomUnlockTest, UndoManaIsRefusedWhenTheDoorIsNoLongerOpen)
{
    startGame();
    Server_Card *room = place(players[0], "Test Lobby", ZoneNames::TABLE);
    ASSERT_NE(room, nullptr);
    game->setActivePhase(3);
    setPool(players[0], "w", 1);
    setPool(players[0], "x", 1);
    ASSERT_EQ(unlock(players[0], room, "Test Lobby"), Response::RespOk);
    room->setUnlockedDoors({});
    ASSERT_NE(undoMana(players[0]), Response::RespOk);
    EXPECT_TRUE(room->getUnlockedDoors().isEmpty());
    EXPECT_EQ(pool(players[0], "w"), 0);
}

TEST_F(RoomUnlockTest, GlimmerLeavesAColoredOnlyDoorUnchanged)
{
    startGame();
    place(players[0], "Test Glimmer", ZoneNames::TABLE);
    Server_Card *room = castRoom("Test Chapel", "Test Chapel");
    ASSERT_NE(room, nullptr);
    game->setActivePhase(3);
    for (Server_Card *offer : offers(players[0])) {
        resolveOffer(offer);
    }
    setPool(players[0], "w", 1);
    setPool(players[0], "x", 2);
    ASSERT_EQ(unlock(players[0], room, "Test Vestry"), Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 0) << "{W} is still paid";
    EXPECT_EQ(pool(players[0], "x"), 2) << "no generic to reduce, and nothing is refunded";
}

TEST_F(RoomUnlockTest, WithoutPayCostTheDoorOpensForFree)
{
    Server_Card *room = readyRoom();
    ASSERT_NE(room, nullptr);
    ASSERT_EQ(unlock(players[0], room, "Test Cellar", false), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors(), (QStringList{"Test Lobby", "Test Cellar"}));
    EXPECT_EQ(totalPool(players[0]), 3);
}

TEST_F(RoomUnlockTest, RefusedOnTheOpponentsTurnAndNothingIsPaid)
{
    Server_Card *room = readyRoom();
    ASSERT_NE(room, nullptr);
    game->setActivePlayer(1);
    setPool(players[0], "b", 1);
    setPool(players[0], "x", 2);
    EXPECT_NE(unlock(players[0], room, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors(), QStringList{"Test Lobby"});
    EXPECT_EQ(totalPool(players[0]), 3);
}

TEST_F(RoomUnlockTest, RefusedOutsideAMainPhase)
{
    Server_Card *room = readyRoom();
    ASSERT_NE(room, nullptr);
    game->setActivePhase(5);
    setPool(players[0], "b", 1);
    setPool(players[0], "x", 2);
    EXPECT_NE(unlock(players[0], room, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 3) << "phase " << game->getActivePhase();
}

TEST_F(RoomUnlockTest, RefusedWithAnythingOnTheStack)
{
    Server_Card *room = readyRoom();
    ASSERT_NE(room, nullptr);
    ASSERT_EQ(cast(players[0], "Test Bear"), Response::RespOk);
    ASSERT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_NE(unlock(players[0], room, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors(), QStringList{"Test Lobby"});
    EXPECT_EQ(totalPool(players[0]), 3);
}

TEST_F(RoomUnlockTest, RefusedForAnAlreadyUnlockedDoorAndForANameThatIsNoDoor)
{
    Server_Card *room = readyRoom();
    ASSERT_NE(room, nullptr);
    EXPECT_NE(unlock(players[0], room, "Test Lobby"), Response::RespOk);
    EXPECT_NE(unlock(players[0], room, "Nonsense"), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 3);
}

TEST_F(RoomUnlockTest, RefusedForAnOpponentsRoom)
{
    Server_Card *room = readyRoom();
    ASSERT_NE(room, nullptr);
    setPool(players[1], "b", 1);
    setPool(players[1], "x", 2);
    EXPECT_NE(unlock(players[1], room, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors(), QStringList{"Test Lobby"});
    EXPECT_EQ(totalPool(players[1]), 3);
}

TEST_F(RoomUnlockTest, RefusedWhenTheManaIsShortAndNothingIsPaid)
{
    Server_Card *room = readyRoom();
    ASSERT_NE(room, nullptr);
    setPool(players[0], "x", 1);
    EXPECT_NE(unlock(players[0], room, "Test Cellar"), Response::RespOk);
    EXPECT_EQ(room->getUnlockedDoors(), QStringList{"Test Lobby"});
    EXPECT_EQ(pool(players[0], "b"), 1);
    EXPECT_EQ(pool(players[0], "x"), 1);
}

TEST(StaticUnlockSelectorRules, SelectorMatchesOnlyAnUnlockSpecialAction)
{
    const auto selector = rules::SpellAbilitySelector::parse(QStringLiteral("Static.Unlock"));
    EXPECT_TRUE(selector.isSupported());
    rules::SpellAbilityFacts facts;
    facts.isSpecialAction = true;
    facts.specialAction = rules::SpellAbilityFacts::SpecialAction::Unlock;
    EXPECT_EQ(selector.matches(facts), rules::Match::Yes);
    for (const auto other :
         {rules::SpellAbilityFacts::SpecialAction::Plot, rules::SpellAbilityFacts::SpecialAction::Foretell,
          rules::SpellAbilityFacts::SpecialAction::TurnFaceUp}) {
        facts.specialAction = other;
        EXPECT_EQ(selector.matches(facts), rules::Match::No);
    }
    rules::SpellAbilityFacts spell;
    EXPECT_NE(selector.matches(spell), rules::Match::Yes);
    rules::SpellAbilityFacts morph;
    morph.isSpecialAction = true;
    morph.isTurnFaceUp = true;
    morph.turnUpKeyword = QStringLiteral("Morph");
    EXPECT_EQ(selector.matches(morph), rules::Match::No);
    // The other special-action words do not match an unlock.
    facts.specialAction = rules::SpellAbilityFacts::SpecialAction::Unlock;
    EXPECT_EQ(rules::SpellAbilitySelector::parse(QStringLiteral("Static.Plotting")).matches(facts), rules::Match::No);
}

TEST(StaticUnlockSelectorRules, ReduceCostParsesAsUnlockAndIsPriced)
{
    const auto ability = rules::ScriptAbility::parse(
        QStringLiteral("Mode$ ReduceCost | ValidSpell$ Static.Unlock | Activator$ You | Amount$ 1"));
    const rules::CostModifier mod = rules::CostModifier::parse(ability);
    EXPECT_EQ(mod.applies, rules::CostModifier::Applies::SpecialAction);
    EXPECT_EQ(mod.specialActionKind, rules::CostModifier::SpecialActionKind::Unlock);
    EXPECT_EQ(mod.activator, rules::CostModifier::Activator::You);
    EXPECT_TRUE(rules::CostModifier::staticReasons(ability).isEmpty());
}

TEST(StaticUnlockSelectorRules, TheUnlockLineDoesNotPriceCastingTheRoomAsASpell)
{
    const auto ability = rules::ScriptAbility::parse(
        QStringLiteral("Mode$ ReduceCost | ValidSpell$ Static.Unlock | Activator$ You | Amount$ 1"));
    const rules::CostModifier mod = rules::CostModifier::parse(ability);
    rules::SpellAbilityFacts cast;
    cast.isSpell = true;
    // The spell-side filter: only mods whose selector matches the cast are applied to the Room's cost.
    QList<rules::CostModifier> applying;
    if (mod.validSpellSelector.matches(cast) == rules::Match::Yes) {
        applying.append(mod);
    }
    const rules::Cost base = rules::Cost::parse(QStringLiteral("1 W"));
    EXPECT_EQ(rules::applyCostModifiers(base, applying).mana.manaValue(), 2) << "casting the Room is still {1}{W}";
    // The same line does price the unlock special action.
    rules::SpellAbilityFacts unlocking;
    unlocking.isSpecialAction = true;
    unlocking.specialAction = rules::SpellAbilityFacts::SpecialAction::Unlock;
    EXPECT_EQ(mod.validSpellSelector.matches(unlocking), rules::Match::Yes);
    EXPECT_EQ(rules::applyCostModifiers(base, {mod}).mana.manaValue(), 1);
}

} // namespace
