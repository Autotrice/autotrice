/** @file train_t8_257_amount_and_count_reader_count_forms_part_p1_test.cpp
 *  @brief Count$Devoured (with a selector and /Twice) and Count$DistinctUnlockedDoors.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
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
    {"goblin", "Name:Test Goblin\nManaCost:1 R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"skull", "Name:Test Skull\nManaCost:4 G\nTypes:Creature Elemental\nPT:3/3\nK:Devour:1\n"
              "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw | "
              "TriggerDescription$ When CARDNAME enters, draw a card for each creature it devoured.\n"
              "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ X\nSVar:X:Count$Devoured Card\n"},
    {"dragon", "Name:Test Dragon\nManaCost:3 R R\nTypes:Creature Dragon\nPT:4/4\nK:Devour:1\n"
               "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigLife | "
               "TriggerDescription$ When CARDNAME enters, you gain twice the number of Goblins devoured.\n"
               "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Count$Devoured Card.Goblin/Twice\n"},
    {"room", "Name:Test Room\nManaCost:2 W\nTypes:Enchantment Room\n"},
    {"moon", "Name:Test Moon\nManaCost:2 R\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Land | AddType$ Creature | Description$ Lands are creatures.\n"},
    {"stairs", "Name:Test Stairs\nManaCost:2 W\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigLife | "
               "TriggerDescription$ When CARDNAME enters, you gain 1 life for each different unlocked door.\n"
               "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Count$DistinctUnlockedDoors\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Bear", "Test Goblin", "Test Goblin", "Test Skull", "Test Dragon", "Test Stairs",
          "Test Stairs", "Test Stairs", "Test Room", "Test Room", "Test Room", "Test Room", "Test Moon"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8257Test : public ::testing::Test
{
public:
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
        for (int i = 0; i < 2; ++i) {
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

    void startGame(bool automate = true)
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
                          .commanderRules = false,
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    std::unique_ptr<GameEventStorage> last; ///< the events of the last send()

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        last = std::make_unique<GameEventStorage>();
        return player->processGameCommand(command, rc, *last);
    }

    /// The notices of type @p type among the events of the last send().
    QList<Event_GameLogNotice> noticesOf(Event_GameLogNotice::NoticeType type) const
    {
        QList<Event_GameLogNotice> out;
        if (!last) {
            return out;
        }
        for (const auto *item : last->getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                out.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
        return out;
    }

    /// A command that changes nothing on the board, so any notices in it come from the SBA pass.
    void say(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_GameSay::ext)->set_message("hi");
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    /// Like put(), but without a command, so the server does no SBA pass until the next command.
    Server_Card *putQuiet(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, zone(player, ZoneNames::TABLE), 0, 0),
                          Response::RespOk);
                for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
        return nullptr;
    }

    void setPt(Server_Player *player, Server_Card *card, const char *value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrPT);
        cmd->set_attr_value(value);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE);
    }

    void attach(Server_Player *owner, Server_Card *aura, Server_Card *target)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    /// Sets a named counter with a client's Command_SetCardCounter, so the server recomputes P/T afterwards.
    void counter(Server_Player *player, Server_Card *card, const char *type, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_type(type);
        cmd->set_counter_value(value);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    Response::ResponseCode phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    QList<SbaFinding> sbas()
    {
        return computeAdvisorySbas(game, server.library);
    }

    QList<SbaFinding> sbasOfKind(SbaFinding::Kind kind)
    {
        QList<SbaFinding> out;
        for (const SbaFinding &finding : sbas()) {
            if (finding.kind == kind) {
                out.append(finding);
            }
        }
        return out;
    }

    /// Answers the open prompt with @p options (empty: decline).
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }
};

/// Tries to resolve the offered trigger on the stack and returns the response (an unreadable amount is refused).
Response::ResponseCode tryResolveOffer(T8257Test &t, Server_Player *player)
{
    Server_Card *offer = nullptr;
    for (Server_Card *c : T8257Test::zone(player, ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            offer = c;
        }
    }
    if (!offer) {
        return Response::RespContextError;
    }
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(offer->getId());
    GameEventStorage ges;
    return player->cmdResolveCard(resolveCmd, t.rc, ges);
}

/// Resolves the offered trigger on the stack.
void resolveOffer(T8257Test &t, Server_Player *player)
{
    Server_Card *offer = nullptr;
    for (Server_Card *c : T8257Test::zone(player, ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            offer = c;
        }
    }
    ASSERT_NE(offer, nullptr);
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(offer->getId());
    GameEventStorage ges;
    ASSERT_EQ(player->cmdResolveCard(resolveCmd, t.rc, ges), Response::RespOk);
}

TEST_F(T8257Test, DevouredCountDrawsOneCardForEachCreatureDevoured)
{
    put(players[0], "Test Bear");
    put(players[0], "Test Goblin");
    Server_Card *skull = put(players[0], "Test Skull");
    ASSERT_NE(skull, nullptr);
    ASSERT_EQ(answer(players[0], {0, 1}), Response::RespOk);
    ASSERT_EQ(skull->getDevoured().has_value(), true);
    EXPECT_EQ(skull->getDevoured()->size(), 2);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    resolveOffer(*this, players[0]);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 2);
}

TEST_F(T8257Test, DevouringNothingCountsZero)
{
    put(players[0], "Test Bear");
    put(players[0], "Test Skull");
    ASSERT_EQ(answer(players[0], {}), Response::RespOk);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            resolveOffer(*this, players[0]);
            break;
        }
    }
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(T8257Test, AnsweringDevourWithNothingRecordsAnEmptyList)
{
    put(players[0], "Test Bear");
    Server_Card *skull = put(players[0], "Test Skull");
    ASSERT_NE(skull, nullptr);
    ASSERT_EQ(answer(players[0], {}), Response::RespOk);
    ASSERT_TRUE(skull->getDevoured().has_value()); // answered, so not left manual
    EXPECT_TRUE(skull->getDevoured()->isEmpty());
}

TEST_F(T8257Test, DistinctUnlockedDoorsSkipsPhasedOutAndFaceDownRooms)
{
    Server_Card *phased = putQuiet(players[0], "Test Room");
    Server_Card *down = putQuiet(players[0], "Test Room");
    Server_Card *live = putQuiet(players[0], "Test Room");
    ASSERT_TRUE(phased && down && live);
    phased->setUnlockedDoors({"Alpha"});
    down->setUnlockedDoors({"Beta"});
    live->setUnlockedDoors({"Gamma", "Alpha"});
    phased->setPhasedOut(true);
    down->setFaceDown(true);
    const int lifeBefore = players[0]->getLifeTotal();
    put(players[0], "Test Stairs");
    resolveOffer(*this, players[0]);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore + 2); // Gamma and Alpha (from the live Room) only
}

TEST_F(T8257Test, DistinctUnlockedDoorsStaysManualWhileATypeChangingStaticIsOut)
{
    Server_Card *room = putQuiet(players[0], "Test Room");
    ASSERT_TRUE(room);
    room->setUnlockedDoors({"Alpha", "Beta"});
    ASSERT_NE(putQuiet(players[1], "Test Moon"), nullptr);
    const int lifeBefore = players[0]->getLifeTotal();
    put(players[0], "Test Stairs");
    EXPECT_NE(tryResolveOffer(*this, players[0]), Response::RespOk); // the count is left to the player
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore); // unknown types: not read as a count of 0 or 2
}

TEST_F(T8257Test, DistinctUnlockedDoorsStaysManualForARoomCopy)
{
    Server_Card *room = putQuiet(players[0], "Test Room");
    Server_Card *copy = putQuiet(players[0], "Test Room");
    ASSERT_TRUE(room && copy);
    room->setUnlockedDoors({"Alpha"});
    copy->setCopyOf("Test Room"); // a copy's doors are never recorded
    const int lifeBefore = players[0]->getLifeTotal();
    put(players[0], "Test Stairs");
    EXPECT_NE(tryResolveOffer(*this, players[0]), Response::RespOk); // the count is left to the player
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
}

TEST_F(T8257Test, DistinctUnlockedDoorsIgnoresPermanentsThatAreNotRooms)
{
    Server_Card *notRoom = putQuiet(players[0], "Test Bear");
    Server_Card *room = putQuiet(players[0], "Test Room");
    ASSERT_TRUE(notRoom && room);
    notRoom->setUnlockedDoors({"Alpha", "Beta"});
    room->setUnlockedDoors({"Gamma"});
    const int lifeBefore = players[0]->getLifeTotal();
    put(players[0], "Test Stairs");
    resolveOffer(*this, players[0]);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore + 1); // only the Room's door
}

TEST_F(T8257Test, DevouringOntoAnEmptyBoardRecordsAnEmptyList)
{
    Server_Card *skull = put(players[0], "Test Skull");
    ASSERT_NE(skull, nullptr);
    ASSERT_TRUE(skull->getDevoured().has_value()); // nothing to sacrifice: it devoured nothing, not unrecorded
    EXPECT_TRUE(skull->getDevoured()->isEmpty());
}

TEST_F(T8257Test, DevouredSelectorAndTwiceCountOnlyTheGoblinsAndDoubleThem)
{
    put(players[0], "Test Bear");
    put(players[0], "Test Goblin");
    put(players[0], "Test Goblin");
    Server_Card *dragon = put(players[0], "Test Dragon");
    ASSERT_NE(dragon, nullptr);
    // The options are the three others; the dragon devours one goblin and the bear.
    ASSERT_EQ(answer(players[0], {0, 1}), Response::RespOk);
    const int lifeBefore = players[0]->getLifeTotal();
    resolveOffer(*this, players[0]);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore + 2);
}

TEST(T8257Parse, DevouredAndDistinctUnlockedDoorsAreCountForms)
{
    const rules::CountExpr devoured = rules::CountExpr::parseAmount("Count$Devoured Card.Goblin/Twice", {});
    ASSERT_TRUE(devoured.isSupported());
    rules::BoardView board;
    EXPECT_EQ(devoured.evaluate(board), std::nullopt); // unrecorded: manual
    rules::CardFacts goblin;
    goblin.typesKnown = true;
    goblin.types = {"Creature", "Goblin"};
    rules::CardFacts bear;
    bear.typesKnown = true;
    bear.types = {"Creature", "Bear"};
    board.devoured = QList<rules::CardFacts>{goblin, bear, goblin};
    EXPECT_EQ(devoured.evaluate(board), 4);
    board.devoured = QList<rules::CardFacts>{};
    EXPECT_EQ(devoured.evaluate(board), 0);

    const rules::CountExpr doors = rules::CountExpr::parseAmount("Count$DistinctUnlockedDoors", {});
    ASSERT_TRUE(doors.isSupported());
    rules::BoardView doorBoard;
    EXPECT_EQ(doors.evaluate(doorBoard), std::nullopt);
    doorBoard.distinctUnlockedDoors = 3;
    EXPECT_EQ(doors.evaluate(doorBoard), 3);
}

} // namespace
