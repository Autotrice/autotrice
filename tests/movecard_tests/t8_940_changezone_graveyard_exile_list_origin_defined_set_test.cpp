/** @file t8_940_changezone_graveyard_exile_list_origin_defined_set_test.cpp
 *  @brief t8-940: `Origin$ Graveyard,Exile` on a delayed-remembered or imprinted set (The Guardian of Forever, Queen
 *         Kayla bin-Kroog). Made-up scripts in the Forge shape.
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
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"guard",
     "Name:Test Guard\nManaCost:R\nTypes:Creature Human\nPT:2/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDie\n"
     "SVar:TrigDie:DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Graveyard | RememberChanged$ "
     "True | SubAbility$ DelTrig\n"
     "SVar:DelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn | "
     "ConditionDefined$ Remembered | ConditionPresent$ Card | RememberObjects$ Remembered\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Graveyard,Exile | "
     "Destination$ Battlefield\n"},
    {"kayla",
     "Name:Test Kayla\nManaCost:2 W\nTypes:Legendary Creature Human\nPT:2/2\n"
     "A:AB$ ChooseCard | Cost$ T | Defined$ You | Choices$ Card | ChoiceZone$ Graveyard,Exile | Amount$ 2 | "
     "Mandatory$ True | ImprintChosen$ True | SubAbility$ DBChangeZoneAll\n"
     "SVar:DBChangeZoneAll:DB$ ChangeZone | Defined$ Imprinted | Origin$ Graveyard,Exile | "
     "Destination$ Battlefield\n"},
};

const char *kKayla = kScripts[2][1];

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Guard", "main");
        deck.addCard("Test Guard", "main");
    }
    deck.addCard("Test Kayla", "main");
    for (int i = 0; i < 29; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DelayedReturnTest : public ::testing::Test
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

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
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

    static void
    move(Server_Player *player, const Server_Card *card, const char *from, Server_Player *to, const char *zone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(zone);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    int count(int player, const char *zone) const
    {
        return players[player]->getZones().value(zone)->getCards().size();
    }
};

QStringList reasonsOf(const char *text)
{
    QStringList reasons;
    for (const rules::CardFace &face : rules::CardScript::parse(QString::fromUtf8(text)).faces) {
        const auto support = rules::checkSupport(face);
        reasons << support.vetoReasons;
        for (const auto &ability : support.abilities) {
            reasons << ability.reasons;
        }
    }
    return reasons;
}
} // namespace

TEST_F(DelayedReturnTest, TheGraveyardExileListOnADelayedSetIsNoLongerARefusal)
{
    const QStringList reasons = reasonsOf(kScripts[1][1]);
    EXPECT_FALSE(reasons.contains(QStringLiteral("zone:ChangeZone.Origin.Graveyard,Exile")));
    EXPECT_EQ(reasons, QStringList()) << reasons.join(",").toStdString();
}

TEST_F(DelayedReturnTest, TheGraveyardExileListOnAnImprintedSetIsNoLongerARefusal)
{
    const QStringList reasons = reasonsOf(kKayla);
    EXPECT_EQ(reasons, QStringList()) << reasons.join(",").toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("zone:ChangeZone.Origin.Graveyard")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("zone:ChangeZone.Origin.Exile")));
}

TEST_F(DelayedReturnTest, ACardInTheGraveyardReturnsAtTheEndStep)
{
    startGame();
    enter(players[0], "Test Guard");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(count(0, ZoneNames::GRAVE), 1);
    game->setActivePhase(10);
    offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(count(0, ZoneNames::GRAVE), 0);
    EXPECT_EQ(count(0, ZoneNames::TABLE), 1);
}

TEST_F(DelayedReturnTest, ACardExiledAfterItDiedIsAnotherObjectAndStaysPut)
{
    // Known gap (listed under Next in the PR): Forge's Guardian of Forever text would also return a creature that
    // went graveyard -> exile before the end step. This pins the current CR 400.7 behaviour: the delayed set drops a
    // card that moved off the battlefield again (delayed_trigger_handler.cpp). Change both together if that is built.
    startGame();
    enter(players[0], "Test Guard");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    Server_Card *dead = players[0]->getZones().value(ZoneNames::GRAVE)->getCards().first();
    move(players[0], dead, ZoneNames::GRAVE, players[0], ZoneNames::EXILE);
    ASSERT_EQ(count(0, ZoneNames::EXILE), 1);
    game->setActivePhase(10);
    offer = offerOn(players[0]);
    if (offer) {
        (void)resolve(players[0], offer);
    }
    EXPECT_EQ(count(0, ZoneNames::EXILE), 1);
    EXPECT_EQ(count(0, ZoneNames::TABLE), 0);
}

TEST_F(DelayedReturnTest, ACardThatMovedElsewhereIsNotReturned)
{
    startGame();
    enter(players[0], "Test Guard");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    Server_Card *dead = players[0]->getZones().value(ZoneNames::GRAVE)->getCards().first();
    move(players[0], dead, ZoneNames::GRAVE, players[0], ZoneNames::HAND);
    ASSERT_GT(count(0, ZoneNames::HAND), 0);
    const int hand = count(0, ZoneNames::HAND);
    game->setActivePhase(10);
    offer = offerOn(players[0]);
    if (offer) {
        (void)resolve(players[0], offer);
    }
    EXPECT_EQ(count(0, ZoneNames::TABLE), 0);
    EXPECT_EQ(count(0, ZoneNames::HAND), hand);
}

TEST_F(DelayedReturnTest, KaylaReturnsTheChosenCardsFromGraveyardAndExileTogether)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *kayla = enter(p, "Test Kayla");
    ASSERT_NE(kayla, nullptr);
    put(p, "Test Bear", ZoneNames::GRAVE);
    put(p, "Test Bear", ZoneNames::EXILE);
    const int table = count(0, ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activate(p, kayla, ges), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : p->getZones().value(ZoneNames::STACK)->getCards()) {
        token = card;
    }
    ASSERT_NE(token, nullptr);
    Command_ResolveCard rcmd;
    rcmd.set_card_id(token->getId());
    ResponseContainer rrc(0);
    GameEventStorage rges;
    const auto code = p->cmdResolveCard(rcmd, rrc, rges);
    std::string why;
    for (const auto *item : rges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
            why += item->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason() + "; ";
        }
    }
    ASSERT_EQ(code, Response::RespOk) << "error: " << why;
    EXPECT_EQ(count(0, ZoneNames::GRAVE), 0);
    EXPECT_EQ(count(0, ZoneNames::EXILE), 0);
    EXPECT_EQ(count(0, ZoneNames::TABLE), table + 2);
    EXPECT_EQ(kayla->getImprintedCards().size(), 2);
}
