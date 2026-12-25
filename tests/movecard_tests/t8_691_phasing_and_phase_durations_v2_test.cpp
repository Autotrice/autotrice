/** @file t8_691_phasing_and_phase_durations_v2_test.cpp
 *  @brief "Phases out until this leaves": WontPhaseInNormal$, PhaseInOrOut$ on remembered cards and ForgetOnPhasedIn$.
 * Real Forge scripts need FORGE_CARDSFOLDER.
 */

#include "game/effect_handler.h"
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
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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

/// The real script of @p file ("d/devoted_druid.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const std::pair<const char *, const char *> kRealScripts[] = {
    {"o/oubliette.txt", "oubliette"},
    {"o/out_of_time.txt", "outoftime"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Oubliette", "main");
    deck.addCard("Out of Time", "main");
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8691Test : public ::testing::Test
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
        if (realScript("o/oubliette.txt").isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        rng = &testRng;
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        for (const auto &[file, name] : kRealScripts) {
            server.library.addScript(name, realScript(file));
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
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

    /// Resolves @p card as a whole game command, so the triggers it causes are offered at its end.
    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->processGameCommand(cmd, rc, ges);
        return code;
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

Response::ResponseCode
setAttr(Server_Player *player, int cardId, CardAttribute attr, const char *value, GameEventStorage &ges)
{
    Command_SetCardAttr cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(cardId);
    cmd.set_attribute(attr);
    cmd.set_attr_value(value);
    ResponseContainer rc(0);
    return player->cmdSetCardAttr(cmd, rc, ges);
}

Response::ResponseCode setAttr(Server_Player *player, int cardId, CardAttribute attr, const char *value)
{
    GameEventStorage ges;
    return setAttr(player, cardId, attr, value, ges);
}

Response::ResponseCode command(Server_Player *player, GameCommand &cmd)
{
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->processGameCommand(cmd, rc, ges);
}

Response::ResponseCode nextTurnOf(Server_Player *player)
{
    GameCommand cmd;
    cmd.MutableExtension(Command_NextTurn::ext);
    return command(player, cmd);
}

/// The owner moves their permanent from the battlefield to their graveyard by hand.
Response::ResponseCode bury(Server_Player *player, const Server_Card *card)
{
    GameCommand cmd;
    auto *move = cmd.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(player->getPlayerId());
    move->set_start_zone(ZoneNames::TABLE);
    move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    move->set_target_player_id(player->getPlayerId());
    move->set_target_zone(ZoneNames::GRAVE);
    move->set_x(0);
    move->set_y(0);
    return command(player, cmd);
}

Server_Card *offeredTrigger(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            return card;
        }
    }
    return nullptr;
}

TEST(T8691Support, RealCardsLoadWithoutReasons)
{
    for (const char *file : {"o/oubliette.txt", "o/out_of_time.txt", "t/the_moment.txt"}) {
        const QString text = realScript(file);
        if (text.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        const rules::CardScript script = rules::CardScript::parse(text);
        ASSERT_FALSE(script.faces.isEmpty()) << file;
        const auto support = rules::checkSupport(script.faces.first());
        EXPECT_FALSE(support.vetoed) << file;
        QStringList reasons = support.vetoReasons;
        for (const auto &ability : support.abilities) {
            reasons += ability.reasons;
        }
        EXPECT_TRUE(reasons.isEmpty()) << file << ": " << reasons.join(", ").toStdString();
    }
}

TEST_F(T8691Test, RealOubliettePhasesOutUntilItLeaves)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = put(players[0], "Oubliette", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], oubliette, cast), Response::RespOk) << refusalOf(cast).toStdString();
    Server_Card *trigger = offeredTrigger(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_TRUE(bear->getPhasedOut());
    ASSERT_EQ(game->getEffectStatics().size(), 1);

    // It doesn't phase in at its controller's untap step.
    ASSERT_EQ(nextTurnOf(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    EXPECT_TRUE(bear->getPhasedOut());

    ASSERT_EQ(bury(players[0], oubliette), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(T8691Test, TakingTheOublietteTriggerBackPhasesTheCreatureIn)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = put(players[0], "Oubliette", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], oubliette, cast), Response::RespOk);
    Server_Card *trigger = offeredTrigger(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    // Nothing is left holding it: phased out again by hand, it phases in as usual.
    ASSERT_EQ(setAttr(players[1], bear->getId(), AttrPhasedOut, "1"), Response::RespOk);
    ASSERT_EQ(nextTurnOf(players[0]), Response::RespOk);
    EXPECT_FALSE(bear->getPhasedOut());
}

TEST_F(T8691Test, PhasedInByHandTheEffectForgetsIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oubliette = put(players[0], "Oubliette", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], oubliette, cast), Response::RespOk);
    Server_Card *trigger = offeredTrigger(players[0]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // By hand, as whole game commands: in, then out again.
    for (const char *value : {"0", "1"}) {
        GameCommand toggle;
        auto *attr = toggle.MutableExtension(Command_SetCardAttr::ext);
        attr->set_zone(ZoneNames::TABLE);
        attr->set_card_id(bear->getId());
        attr->set_attribute(AttrPhasedOut);
        attr->set_attr_value(value);
        ASSERT_EQ(command(players[1], toggle), Response::RespOk);
    }
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(bury(players[0], oubliette), Response::RespOk);
    EXPECT_TRUE(bear->getPhasedOut()) << "it phased in once, so Oubliette no longer brings it back";
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(T8691Test, RealOutOfTimePhasesOutEveryCreatureUntilItLeaves)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Out of Time", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk) << refusalOf(cast).toStdString();
    Server_Card *trigger = offeredTrigger(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(mine->getPhasedOut());
    EXPECT_TRUE(theirs->getPhasedOut());
    ASSERT_EQ(nextTurnOf(players[0]), Response::RespOk);
    EXPECT_TRUE(theirs->getPhasedOut());
    ASSERT_EQ(bury(players[0], spell), Response::RespOk);
    EXPECT_FALSE(mine->getPhasedOut());
    EXPECT_FALSE(theirs->getPhasedOut());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

} // namespace
