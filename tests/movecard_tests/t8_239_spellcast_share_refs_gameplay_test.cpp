/** @file t8_239_spellcast_share_refs_gameplay_test.cpp
 *  @brief SpellCast ValidCard$ shares-with references judged at cast time: `Remembered.ExiledWithSource` (Circle of
 *         Confinement shape) and `SharesColorWith Valid <selector>` (Invoke Prejudice shape).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>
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
    {"test bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"test imp", "Name:Test Imp\nManaCost:1 R\nTypes:Creature Imp\nPT:1/1\n"},
    {"test warden",
     "Name:Test Warden\nManaCost:1 W\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
     "ValidTgts$ Creature.cmcLE3+OppCtrl | Duration$ UntilHostLeavesPlay\n"
     "T:Mode$ SpellCast | ValidCard$ Card.sharesNameWith Remembered.ExiledWithSource | TriggerZones$ Battlefield | "
     "Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"test prejudice", "Name:Test Prejudice\nManaCost:1 U\nTypes:Enchantment\n"
                       "T:Mode$ SpellCast | ValidCard$ Creature.OppCtrl+!SharesColorWith Valid Creature.YouCtrl | "
                       "TriggerZones$ Battlefield | Execute$ TrigGain\n"
                       "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Warden", "main");
        deck.addCard("Test Prejudice", "main");
        deck.addCard("Test Imp", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SpellCastShareRefsTest : public ::testing::Test
{
public:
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *putCard(Server_Player *player, const QString &name, const char *zone)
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

int offersOn(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}

/// Moves a card called @p name from @p caster's library to hand, then casts it onto the stack as a client would.
Server_Card *cast(Server_Player *caster, const QString &name)
{
    Server_CardZone *deck = caster->getZones().value(ZoneNames::DECK);
    Server_CardZone *hand = caster->getZones().value(ZoneNames::HAND);
    Server_Card *card = nullptr;
    const QList<Server_Card *> cards = deck->getCards();
    for (int i = 0; i < cards.size() && !card; ++i) {
        if (cards[i]->getName() == name) {
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(caster->moveCard(ges, deck, {&move}, hand, 0, 0), Response::RespOk);
            card = hand->getCards().last();
        }
    }
    EXPECT_NE(card, nullptr);
    if (!card) {
        return nullptr;
    }
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(caster->getPlayerId());
    move->set_start_zone(ZoneNames::HAND);
    move->set_target_player_id(caster->getPlayerId());
    move->set_target_zone(ZoneNames::STACK);
    move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(caster->processGameCommand(command, rc, ges), Response::RespOk);
    return card;
}

/// Enters a Warden that exiles a Test Bear player 1 controls and remembers it.
void wardenExilingBear(SpellCastShareRefsTest &t, Server_Player *me, Server_Player *other)
{
    (void)t;
    Server_Card *exiled = SpellCastShareRefsTest::putCard(other, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(exiled, nullptr);
    Server_Card *warden = SpellCastShareRefsTest::putCard(me, "Test Warden", ZoneNames::HAND);
    ASSERT_NE(warden, nullptr);
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(me->getPlayerId());
    move->set_start_zone(ZoneNames::HAND);
    move->set_target_player_id(me->getPlayerId());
    move->set_target_zone(ZoneNames::TABLE);
    move->mutable_cards_to_move()->add_card()->set_card_id(warden->getId());
    move->set_x(0);
    move->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(me->processGameCommand(command, rc, ges), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *card : me->getZones().value(ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(SpellCastShareRefsTest::arrow(me, offer, exiled), Response::RespOk);
    GameEventStorage resolveGes;
    ASSERT_EQ(SpellCastShareRefsTest::resolve(me, offer, resolveGes), Response::RespOk);
    ASSERT_EQ(exiled->getZone()->getName(), QString(ZoneNames::EXILE));
}

// Circle of Confinement: a spell sharing a name with a card the source exiled sets the trigger off at cast time.
TEST_F(SpellCastShareRefsTest, SpellSharingTheExiledCardsNameIsOffered)
{
    startGame();
    game->setActivePhase(3);
    wardenExilingBear(*this, players[0], players[1]);
    ASSERT_EQ(offersOn(players[0]), 0);
    cast(players[0], "Test Bear");
    EXPECT_EQ(offersOn(players[0]), 1);
}

TEST_F(SpellCastShareRefsTest, SpellWithAnotherNameIsNotOffered)
{
    startGame();
    game->setActivePhase(3);
    wardenExilingBear(*this, players[0], players[1]);
    cast(players[0], "Test Imp");
    EXPECT_EQ(offersOn(players[0]), 0);
}

TEST_F(SpellCastShareRefsTest, NoTriggerBeforeAnythingIsExiled)
{
    startGame();
    game->setActivePhase(3);
    Server_Card *warden = putCard(players[0], "Test Warden", ZoneNames::TABLE);
    ASSERT_NE(warden, nullptr);
    cast(players[0], "Test Bear");
    EXPECT_EQ(offersOn(players[0]), 0);
}

// Invoke Prejudice: an opposing creature spell sharing no colour with a creature its controller... the watcher
// controls is offered; one sharing a colour is not.
TEST_F(SpellCastShareRefsTest, InvokePrejudiceReadsTheWatchersCreatures)
{
    startGame();
    game->setActivePhase(3);
    ASSERT_NE(putCard(players[0], "Test Prejudice", ZoneNames::TABLE), nullptr);
    ASSERT_NE(putCard(players[0], "Test Bear", ZoneNames::TABLE), nullptr); // green
    cast(players[1], "Test Bear");
    EXPECT_EQ(offersOn(players[0]), 0) << "shares green with the watcher's creature";
    cast(players[1], "Test Imp");
    EXPECT_EQ(offersOn(players[0]), 1) << "red shares no colour with it";
}

} // namespace
