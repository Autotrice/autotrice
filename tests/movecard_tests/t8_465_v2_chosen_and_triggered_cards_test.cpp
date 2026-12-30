/** @file t8_465_v2_chosen_and_triggered_cards_test.cpp
 *  @brief t8-465 v2: cards named by later steps. Loads the real Forge scripts of Dawnbreak Reclaimer (a ChoosePlayer
 *         whose `Choices$ ChosenCardController` is the owner of the card an earlier ChooseCard chose) and Lucius the
 *         Eternal (an Effect that remembers the triggering card, the object it became in exile).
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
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

QString forgeScript(const char *file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(f.readAll());
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Dawnbreak Reclaimer", "main");
        deck.addCard("Lucius the Eternal", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChosenAndTriggeredTest : public ::testing::Test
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
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("dawnbreak_reclaimer", forgeScript("d/dawnbreak_reclaimer.txt"));
        server.library.addScript("lucius_the_eternal", forgeScript("l/lucius_the_eternal.txt"));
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

    /// The reason the last resolve was refused (the server left it for the players to do by hand), or empty.
    inline static QString lastRefusal;

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdResolveCard(cmd, rc, ges);
        lastRefusal.clear();
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                lastRefusal = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return code;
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

} // namespace

namespace
{
QStringList reasonsOf(const QString &text)
{
    QStringList reasons;
    for (const rules::CardFace &face : rules::CardScript::parse(text).faces) {
        const auto support = rules::checkSupport(face);
        reasons << support.vetoReasons;
        for (const auto &ability : support.abilities) {
            reasons << ability.reasons;
        }
    }
    return reasons;
}
} // namespace

TEST_F(ChosenAndTriggeredTest, LuciusRealScriptIsSupported)
{
    if (QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const QString text = forgeScript("l/lucius_the_eternal.txt");
    ASSERT_FALSE(text.isEmpty());
    const QStringList reasons = reasonsOf(text);
    EXPECT_EQ(reasons.join(QLatin1Char(',')).toStdString(), "");
}

// Dawnbreak Reclaimer stays manual. Its `ChoosePlayer | Choices$ ChosenCardController` is asked while the chain is
// expanded, before the ChooseCard link before it has picked anything (that pick is made when the link is planned),
// and the two ChoosePlayer links are gated on `Count$ValidGraveyard Card.ChosenCard`, which is empty at that time.
// The server has no ChoosePlayer step that runs when it is reached, so the refusal is kept.
TEST_F(ChosenAndTriggeredTest, DawnbreakReclaimerStaysManualUntilChoosePlayerRunsAtItsStep)
{
    if (QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const QString text = forgeScript("d/dawnbreak_reclaimer.txt");
    ASSERT_FALSE(text.isEmpty());
    EXPECT_TRUE(reasonsOf(text).contains(QStringLiteral("valid:ChoosePlayer.Choices.ChosenCardController")));
}

TEST_F(ChosenAndTriggeredTest, LuciusExilesItselfAndReturnsWhenTheTargetLeaves)
{
    if (QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *lucius = enter(players[0], "Lucius the Eternal");
    Server_Card *bear = enter(players[1], "Test Bear");
    ASSERT_NE(lucius, nullptr);
    ASSERT_NE(bear, nullptr);
    move(players[0], lucius, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(count(0, ZoneNames::GRAVE), 0);
    ASSERT_EQ(count(0, ZoneNames::EXILE), 1);
    EXPECT_EQ(count(0, ZoneNames::TABLE), 0);

    // The targeted creature leaves the battlefield: Lucius comes back under its owner's control.
    move(players[1], bear, ZoneNames::TABLE, players[1], ZoneNames::GRAVE);
    // The trigger's controller is the controller of the creature that left (TriggerController$
    // TriggeredCardController).
    offer = offerOn(players[1]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[1], offer), Response::RespOk);
    EXPECT_EQ(count(0, ZoneNames::EXILE), 0) << lastRefusal.toStdString();
    ASSERT_EQ(count(0, ZoneNames::TABLE), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().first()->getName(),
              QStringLiteral("Lucius the Eternal"));
}

TEST_F(ChosenAndTriggeredTest, LuciusUndoPutsItBackInTheGraveyard)
{
    if (QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *lucius = enter(players[0], "Lucius the Eternal");
    Server_Card *bear = enter(players[1], "Test Bear");
    move(players[0], lucius, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(count(0, ZoneNames::EXILE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(0, ZoneNames::EXILE), 0);
    EXPECT_EQ(count(0, ZoneNames::GRAVE), 1);
    // With the resolve undone nothing watches the bear: it leaving brings nothing back.
    move(players[1], bear, ZoneNames::TABLE, players[1], ZoneNames::GRAVE);
    EXPECT_EQ(count(0, ZoneNames::TABLE), 0);
}
