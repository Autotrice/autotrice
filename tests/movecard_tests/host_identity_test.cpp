/** @file host_identity_test.cpp
 *  @brief AU3: `Defined$ ExiledWith` reads the cards an earlier object of the host exiled only while the host is
 *         still that object (rule 400.7), across a blink, a control change and a leaves trigger.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"warden",
     "Name:Test Warden\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Battlefield\n"
     "A:AB$ ChangeZone | Cost$ T | Defined$ ExiledWith | Origin$ Exile | Destination$ Battlefield\n"},
    {"hunter", "Name:Test Hunter\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
               "A:AB$ ChangeZone | Cost$ T | Defined$ ExiledWith | Origin$ Exile | Destination$ Battlefield\n"
               "A:AB$ ChangeZone | Cost$ T | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl\n"},
    {"ring",
     "Name:Test Ring\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl | "
     "Duration$ UntilHostLeavesPlay\n"
     "A:AB$ ChangeZone | Cost$ T | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl | "
     "Duration$ UntilHostLeavesPlay\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Warden", "main");
        deck.addCard("Test Hunter", "main");
        deck.addCard("Test Ring", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class HostIdentityTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Enters a Jailer and resolves its exile at @p target. Returns the Jailer.
    Server_Card *jail(Server_Card *target)
    {
        Server_Card *jailer = enter(players[0], "Test Warden");
        Server_Card *offer = offerOn(players[0]);
        EXPECT_NE(offer, nullptr);
        if (!offer) {
            return jailer;
        }
        EXPECT_EQ(arrow(players[0], offer, target), Response::RespOk);
        EXPECT_EQ(resolve(players[0], offer), Response::RespOk);
        return jailer;
    }

    static void die(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::TABLE);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::GRAVE);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    /// Moves @p card with a client's move command to @p zone of @p toPlayer; returns the card now there.
    Server_Card *moveTo(Server_Player *by, Server_Card *card, Server_Player *toPlayer, const char *from, const char *zone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(by->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(toPlayer->getPlayerId());
        cmd->set_target_zone(zone);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(by->processGameCommand(command, rc, ges), Response::RespOk);
        return toPlayer->getZones().value(zone)->getCards().last();
    }

    /// Drops every offered trigger on @p player's stack (declined).
    static void dropOffers(Server_Player *player)
    {
        while (Server_Card *offer = offerOn(player)) {
            CardToMove drop;
            drop.set_card_id(offer->getId());
            GameEventStorage ges;
            player->moveCard(ges, player->getZones().value(ZoneNames::STACK), {&drop},
                             player->getZones().value(ZoneNames::GRAVE), 0, 0);
        }
    }

    /// Activates the warden's return ability and resolves it.
    Response::ResponseCode useReturn(Server_Player *by, Server_Card *warden)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(warden->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(by->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        Server_CardZone *stack = by->getZones().value(ZoneNames::STACK);
        if (stack->getCards().isEmpty()) {
            return Response::RespFunctionNotAllowed;
        }
        return resolve(by, stack->getCards().last());
    }

    /// Activates ability @p index of @p source, without its cost, at @p target; returns its token on the stack.
    Server_Card *activateAt(Server_Player *by, Server_Card *source, int index, const Server_Card *target)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(by->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        Server_CardZone *stack = by->getZones().value(ZoneNames::STACK);
        if (stack->getCards().isEmpty()) {
            return nullptr;
        }
        Server_Card *token = stack->getCards().last();
        EXPECT_EQ(arrow(by, token, target), Response::RespOk);
        return token;
    }

    /// Moves @p card off the battlefield and straight back: the same card, a new object (CR 400.7).
    Server_Card *blink(Server_Player *player, Server_Card *card)
    {
        card = moveTo(player, card, player, ZoneNames::TABLE, ZoneNames::EXILE);
        return moveTo(player, card, player, ZoneNames::EXILE, ZoneNames::TABLE);
    }

    /// The offer of trigger @p index on @p player's stack, other than @p except.
    static Server_Card *offerOf(Server_Player *player, int index, const Server_Card *except = nullptr)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card != except && card->isOfferedTrigger() && card->getOfferedTrigger() == index) {
                return card;
            }
        }
        return nullptr;
    }

    int exileLinks() const
    {
        int links = 0;
        for (const EffectStatic &entry : game->getEffectStatics()) {
            links += entry.exileLink || entry.exiledWith ? 1 : 0;
        }
        return links;
    }

    int count(int player, const char *zone) const
    {
        return players[player]->getZones().value(zone)->getCards().size();
    }
};

} // namespace

TEST_F(HostIdentityTest, ABlinkedHostReadsNothingItsEarlierObjectExiled)
{
    startGame();
    Server_Card *warden = jail(put(players[1], "Test Bear", ZoneNames::TABLE));
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    warden = moveTo(players[0], warden, players[0], ZoneNames::TABLE, ZoneNames::HAND);
    warden = moveTo(players[0], warden, players[0], ZoneNames::HAND, ZoneNames::TABLE);
    dropOffers(players[0]);
    EXPECT_NE(useReturn(players[0], warden), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 0);
}

TEST_F(HostIdentityTest, AHostThatStaysReadsItsCards)
{
    startGame();
    Server_Card *warden = jail(put(players[1], "Test Bear", ZoneNames::TABLE));
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    EXPECT_EQ(useReturn(players[0], warden), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
}

TEST_F(HostIdentityTest, AHostThatChangedControllerStillReadsItsCards)
{
    startGame();
    Server_Card *warden = jail(put(players[1], "Test Bear", ZoneNames::TABLE));
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    warden = moveTo(players[0], warden, players[2], ZoneNames::TABLE, ZoneNames::TABLE);
    ASSERT_EQ(warden->getZone()->getPlayer(), players[2]);
    EXPECT_EQ(useReturn(players[2], warden), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
}

TEST_F(HostIdentityTest, AHostThatLeftStillReadsWhatItsLastObjectExiled)
{
    startGame();
    Server_Card *warden = jail(put(players[1], "Test Bear", ZoneNames::TABLE));
    die(players[0], warden);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
}

// #4691: the exile belongs to the object whose ability it is (CR 400.7, 607.2a), not to what the card is by then.
TEST_F(HostIdentityTest, AnOldObjectsExileIsNotTheReturnedHosts)
{
    startGame();
    Server_Card *first = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *warden = enter(players[0], "Test Warden");
    Server_Card *oldTrigger = offerOf(players[0], 0);
    ASSERT_NE(oldTrigger, nullptr);
    ASSERT_EQ(arrow(players[0], oldTrigger, first), Response::RespOk);
    const int oldChanges = warden->getZoneChanges();
    warden = blink(players[0], warden);
    ASSERT_NE(warden->getZoneChanges(), oldChanges);

    Server_Card *newTrigger = offerOf(players[0], 0, oldTrigger);
    ASSERT_NE(newTrigger, nullptr);
    ASSERT_EQ(arrow(players[0], newTrigger, second), Response::RespOk);
    ASSERT_EQ(resolve(players[0], newTrigger), Response::RespOk);
    ASSERT_EQ(resolve(players[0], oldTrigger), Response::RespOk);
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    ASSERT_EQ(count(2, ZoneNames::EXILE), 1);
    ASSERT_EQ(exileLinks(), 2);
    EXPECT_EQ(game->getEffectStatics().last().sourceZoneChanges, oldChanges);
    EXPECT_EQ(game->getEffectStatics().last().sourceSerial, warden->getSerial());

    // Undo takes the old trigger's exile and its record back; it then resolves the same way again.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
    EXPECT_EQ(exileLinks(), 1);
    oldTrigger = offerOf(players[0], 0);
    ASSERT_NE(oldTrigger, nullptr);
    ASSERT_EQ(resolve(players[0], oldTrigger), Response::RespOk);
    ASSERT_EQ(exileLinks(), 2);
    EXPECT_EQ(game->getEffectStatics().last().sourceZoneChanges, oldChanges);
    EXPECT_EQ(serverrules::exiledWithHost(game, warden), QSet<const Server_Card *>{second});

    // Only the second card returns when the host leaves; the old object's stays exiled for good.
    dropOffers(players[0]);
    die(players[0], warden);
    EXPECT_EQ(serverrules::exiledWithHost(game, warden), QSet<const Server_Card *>{second});
    Server_Card *leaves = offerOf(players[0], 1);
    ASSERT_NE(leaves, nullptr);
    ASSERT_EQ(resolve(players[0], leaves), Response::RespOk);
    EXPECT_EQ(count(2, ZoneNames::TABLE), 1);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(2, ZoneNames::EXILE), 1);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
}

TEST_F(HostIdentityTest, AnOldObjectsActivatedExileIsNotTheReturnedHosts)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *hunter = enter(players[0], "Test Hunter");
    Server_Card *token = activateAt(players[0], hunter, 1, bear);
    ASSERT_NE(token, nullptr);
    hunter = blink(players[0], hunter);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    EXPECT_NE(useReturn(players[0], hunter), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
}

TEST_F(HostIdentityTest, AnActivatedExileOfAHostThatStaysIsItsOwn)
{
    startGame();
    Server_Card *hunter = enter(players[0], "Test Hunter");
    Server_Card *token = activateAt(players[0], hunter, 1, put(players[1], "Test Bear", ZoneNames::TABLE));
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    EXPECT_EQ(useReturn(players[0], hunter), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
}

// CR 610.3c: "until this leaves the battlefield" exiles nothing once the object that said it has left, back or not.
TEST_F(HostIdentityTest, UntilTheHostLeavesExilesNothingForAnObjectThatLeft)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ring = enter(players[0], "Test Ring");
    Server_Card *trigger = offerOf(players[0], 0);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, bear), Response::RespOk);
    Server_Card *token = activateAt(players[0], ring, 0, bear);
    ASSERT_NE(token, nullptr);
    ring = blink(players[0], ring);
    EXPECT_NE(resolve(players[0], token), Response::RespOk);
    EXPECT_NE(resolve(players[0], trigger), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
    EXPECT_EQ(exileLinks(), 0);

    // The new object's own ability works.
    token = activateAt(players[0], ring, 0, bear);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    EXPECT_EQ(exileLinks(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
    EXPECT_EQ(exileLinks(), 0);
}
