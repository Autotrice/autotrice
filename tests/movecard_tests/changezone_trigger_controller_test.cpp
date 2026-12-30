/** @file changezone_trigger_controller_test.cpp
 *  @brief TriggerController$ TriggeredCardController on a self-dies ChangesZone trigger: parsed, offered, resolved,
 * undone.
 *  @ingroup Tests
 */

#include "game/game_config.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every movecard test links it).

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

// "When this creature dies, return it to the battlefield tapped under its owner's control."
const char *kMoth = "Name:Test Moth\nManaCost:1 G\nTypes:Creature Insect\nPT:1/1\n"
                    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                    "TriggerController$ TriggeredCardController | Execute$ TrigReturn\n"
                    "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Defined$ "
                    "TriggeredNewCardLKICopy | Tapped$ True\n";

// An enchantment watching any opponent's creature enter; the trigger belongs to that creature's controller.
const char *kWatch = "Name:Test Watch\nManaCost:1\nTypes:Enchantment\n"
                     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.OppCtrl | "
                     "TriggerZones$ Battlefield | TriggerController$ TriggeredCardController | Execute$ TrigDraw\n"
                     "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n";

// Athreos, God of Passage: "When this dies, an opponent may pay 3 life; if they don't, return it to your hand."
// The targeted opponent only pays the unless cost; the dead card is the Defined$ card.
const char *kAthreos =
    "Name:Test Athreos\nManaCost:1 B\nTypes:Creature Spirit\nPT:1/1\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ TrigReturn\n"
    "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | Destination$ Hand | "
    "UnlessCost$ PayLife<3> | UnlessPayer$ Targeted | ValidTgts$ Opponent | IsCurse$ True | Hidden$ True | "
    "DefinedPlayer$ You\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Moth", "Test Watch", "Test Bear", "Test Athreos"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneTriggerControllerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("moth", kMoth);
        server.library.addScript("watch", kWatch);
        server.library.addScript("athreos", kAthreos);
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    void startGame()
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts @p name onto the battlefield, has it die and returns the offered dies trigger.
    Server_Card *die(const QString &name, int who = 0)
    {
        Server_Player *const owner = players[who];
        Server_Card *card = put(owner, name, ZoneNames::TABLE);
        if (!card) {
            return nullptr;
        }
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(owner->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(owner->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(owner->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *offer : zone(owner, ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger()) {
                return offer;
            }
        }
        return nullptr;
    }

    /// Puts @p name from @p owner's library onto the battlefield with a real command, so triggers are offered.
    Server_Card *enter(Server_Player *owner, const QString &name)
    {
        Server_CardZone *deck = owner->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CommandContainer container;
            container.set_game_id(1);
            Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
            cmd->set_start_player_id(owner->getPlayerId());
            cmd->set_start_zone(ZoneNames::DECK);
            cmd->mutable_cards_to_move()->add_card()->set_card_id(i); // the library addresses cards by position
            cmd->set_target_player_id(owner->getPlayerId());
            cmd->set_target_zone(ZoneNames::TABLE);
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(owner->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
            ges.sendToGame(game);
            for (Server_Card *card : owner->getZones().value(ZoneNames::TABLE)->getCards()) {
                if (card->getName() == name) {
                    return card;
                }
            }
            return nullptr;
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }
};

TEST_F(ChangeZoneTriggerControllerTest, ParsesTriggeredCardControllerForAnyCard)
{
    using rules::ScriptAbility;
    using rules::TriggerSpec;
    auto parse = [](const char *text) { return TriggerSpec::parse(ScriptAbility::parse(text)); };
    EXPECT_TRUE(parse("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                      "TriggerController$ TriggeredCardController | Execute$ X")
                    .unsupported.isEmpty());
    EXPECT_FALSE(parse("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                       "TriggerController$ You | Execute$ X")
                     .unsupported.isEmpty());
    for (const char *valid : {"Creature.YouCtrl", "Creature.Other+YouCtrl"}) {
        EXPECT_TRUE(parse(QString("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ %1 | "
                                  "TriggerController$ TriggeredCardController | Execute$ X")
                              .arg(valid)
                              .toUtf8()
                              .constData())
                        .unsupported.isEmpty())
            << valid;
    }
    for (const char *valid : {"Creature.YouCtrl,Creature.OppCtrl", "Creature.YouCtrl,Creature",
                              "Creature.YouCtrl,Card.Self", "Creature.OppCtrl"}) {
        EXPECT_TRUE(parse(QString("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ %1 | "
                                  "TriggerController$ TriggeredCardController | Execute$ X")
                              .arg(valid)
                              .toUtf8()
                              .constData())
                        .unsupported.isEmpty())
            << valid;
    }
    EXPECT_TRUE(parse("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.Other | "
                      "TriggerController$ TriggeredCardController | Execute$ X")
                    .unsupported.isEmpty());
}

TEST_F(ChangeZoneTriggerControllerTest, OpponentsMothOffersToItsOwnerOnlyThenUndoes)
{
    startGame();
    Server_Card *offer = die("Test Moth", 1);
    ASSERT_NE(offer, nullptr) << "no dies trigger offered to the opponent";
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(c->isOfferedTrigger());
    }
    ASSERT_EQ(resolve(players[1], offer), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(ChangeZoneTriggerControllerTest, OpponentsCreatureEnteringOffersToThatPlayer)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Watch", ZoneNames::TABLE), nullptr);
    const int handBefore = static_cast<int>(zone(players[1], ZoneNames::HAND)->getCards().size());
    ASSERT_NE(enter(players[1], "Test Bear"), nullptr);
    // The trigger belongs to the entering creature's controller: the offer is on their stack, not the watcher's.
    Server_Card *offer = nullptr;
    for (Server_Card *c : zone(players[1], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            offer = c;
        }
    }
    ASSERT_NE(offer, nullptr) << "no enters trigger offered to the creature's controller";
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(c->isOfferedTrigger());
    }
    // Resolving it draws for that player (the trigger's controller), not for the watcher's controller; undoing
    // takes the draw back as one unit.
    ASSERT_EQ(resolve(players[1], offer), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(ChangeZoneTriggerControllerTest, DiesAndReturnsTappedThenUndoes)
{
    startGame();
    Server_Card *offer = die("Test Moth");
    ASSERT_NE(offer, nullptr) << "no dies trigger offered";
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().first()->getTapped());
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
}

// t8-907: the targeted opponent only pays the unless cost, so a Defined$ card that already left the graveyard (CR
// 400.7) is simply not returned: resolving does nothing and is not refused as manual.
TEST_F(ChangeZoneTriggerControllerTest, UnlessPayerTargetNothingHappensWhenTheCardLeftTheGraveyard)
{
    startGame();
    Server_Card *offer = die("Test Athreos");
    ASSERT_NE(offer, nullptr) << "no dies trigger offered";
    Server_Card *dead = zone(players[0], ZoneNames::GRAVE)->getCards().first();
    {
        CardToMove move;
        move.set_card_id(dead->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&move},
                                       zone(players[0], ZoneNames::EXILE), 0, 0),
                  Response::RespOk);
    }
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(offer->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    arrow.set_target_card_id(-1);
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Command_ResolveCard cmd;
    cmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    // The targeted opponent is asked whether to pay; declining runs the move, which finds the card gone.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(game->getPendingResolve()->promptId);
        reply.add_option(1); // decline
        ResponseContainer replyRc(0);
        ASSERT_EQ(players[1]->cmdPromptResponse(reply, replyRc, ges), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (const auto *item : ges.getGameEventList()) {
        if (!item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
            continue;
        }
        const auto &notice = item->getGameEvent().GetExtension(Event_GameLogNotice::ext);
        EXPECT_NE(notice.notice_type(), Event_GameLogNotice::RESOLVE_REFUSED) << notice.reason();
        EXPECT_NE(notice.notice_type(), Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) << notice.reason();
    }
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
}

} // namespace
